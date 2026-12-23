#!/usr/bin/env python3
"""Golden-vector checker for an IC-705 firmware patcher (B-ICAT SD builder).

Compares a candidate patcher's results with vectors.json: output MD5 and size for every accepted case, refusal
class for every refused case, and (optionally) the named intermediate values of SPEC.md section 12.
Data comparison only.  No patcher code is in here.  It never prints firmware bytes, only sizes and MD5s.

  python3 check.py --dat 705E140.dat --cmd 'mypatcher {patch} {input} {output} --report {report}'
  python3 check.py --list
  options: --vectors FILE   (default: vectors.json next to this file)
           --only ID[,ID..] --level core|compat|all (default all)  -j N (parallel cases, default 4)
           --sq6emm-dir DIR   folder holding SQ6EMM's published patch JSONs (compat vectors; skipped without it)
           --tmp DIR          where derived input files are made (default: system temp; removed afterwards)
           --timeout S        per case (default 600)

The command template is run once per vector.  Placeholders: {patch} {input} {output} {report} (all paths).
Candidate contract (SPEC.md section 13):
  * exit status 0 and the output file written  = accepted;
  * exit status != 0 and NO output file         = refused; one line "REFUSED <CLASS>" on stdout or stderr;
  * {report}, if the candidate writes it: a JSON object with any of the intermediate names (missing ones are
    not an error, wrong ones are).
Derived input files (truncated / altered copies of the official file) live only in --tmp while a case runs.
Exit status of check.py: 0 = every selected vector passed (skips allowed), 1 = a failure, 2 = setup error.
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary   (c) 2026 Billy G. Alexander"""
import argparse, concurrent.futures as cf, copy, hashlib, json, os, re, shlex, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
REFUSED_RE = re.compile(r'^\s*REFUSED[:\s]+([A-Z][A-Z0-9_]*)\s*$', re.M)


def md5_bytes(b):
    return hashlib.md5(b).hexdigest()


def md5_file(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        for blk in iter(lambda: f.read(1 << 20), b''):
            h.update(blk)
    return h.hexdigest()


def seeded_bytes(seed, n):
    """Deterministic filler: SHA-256(seed || 4-byte big-endian counter), counter 0, 1, ..., cut to n bytes."""
    out, ctr = bytearray(), 0
    while len(out) < n:
        out += hashlib.sha256(seed.encode() + ctr.to_bytes(4, 'big')).digest()
        ctr += 1
    return bytes(out[:n])


# ------------------------------------------------------------------ derived inputs and patches
def make_input(recipe, official, path):
    """Write the case's input file.  recipe: {"base": "official"} plus at most these, applied in this order:
    "truncate": N (keep the first N bytes), "xor": [[offset, mask], ...], "append_hex": "..", or {"empty": true}."""
    if recipe.get('empty'):
        data = b''
    else:
        with open(official, 'rb') as f:
            data = bytearray(f.read())
        if 'truncate' in recipe:
            del data[recipe['truncate']:]
        for off, mask in recipe.get('xor', []):
            data[off] ^= mask
        if 'append_hex' in recipe:
            data += bytes.fromhex(recipe['append_hex'])
        data = bytes(data)
    with open(path, 'wb') as f:
        f.write(data)
    return md5_bytes(data), len(data)


def _walk(obj, dotted, create=False):
    parts = dotted.split('.')
    for p in parts[:-1]:
        if create and p not in obj:
            obj[p] = {}
        obj = obj[p]
    return obj, parts[-1]


def load_base_patch(spec, sq6emm_dir):
    """Return (patch object or raw text, None) or (None, skip reason)."""
    if 'inline' in spec:
        return copy.deepcopy(spec['inline']), None
    if 'raw_text' in spec:
        return spec['raw_text'], None
    if 'file' in spec:
        path = os.path.join(REPO, spec['file'])
    elif 'sq6emm' in spec:
        if not sq6emm_dir:
            return None, 'needs --sq6emm-dir'
        path = os.path.join(sq6emm_dir, spec['sq6emm'])
    else:
        raise ValueError('patch spec without a base')
    if not os.path.exists(path):
        return None, 'missing %s' % path
    if spec.get('md5') and md5_file(path) != spec['md5']:
        return None, 'base patch %s has another MD5 than the vector names' % os.path.basename(path)
    with open(path) as f:
        return json.load(f), None


def make_patch(spec, input_md5, sq6emm_dir, path):
    """Write the case's patch file.  Modifiers (applied in this order): "unset": [dotted], "set": {dotted: value},
    "input_md5_from_input": true, "flip_op": [section, index] (low bit of the op's first data byte),
    "odd_hex_op": [section, index] (one extra hex digit), "append_ops": [[section, op], ...],
    "append_seeded_op": {"section", "at", "len", "seed"}.  section = "main" (top-level ops) or "bootstrap"."""
    patch, why = load_base_patch(spec, sq6emm_dir)
    if why:
        return why
    if isinstance(patch, str):
        with open(path, 'w') as f:
            f.write(patch)
        return None

    def ops_of(section):
        return patch['ops'] if section == 'main' else patch['bootstrap']['ops']

    for dotted in spec.get('unset', []):
        obj, k = _walk(patch, dotted)
        del obj[k]
    for dotted, val in spec.get('set', {}).items():
        obj, k = _walk(patch, dotted, create=True)
        obj[k] = val
    if spec.get('input_md5_from_input'):
        patch['input']['md5'] = input_md5
    if 'flip_op' in spec:
        op = ops_of(spec['flip_op'][0])[spec['flip_op'][1]]
        b = bytearray.fromhex(op['hex'])
        b[0] ^= 1
        op['hex'] = b.hex()
    if 'odd_hex_op' in spec:
        op = ops_of(spec['odd_hex_op'][0])[spec['odd_hex_op'][1]]
        op['hex'] += '0'
    for section, op in spec.get('append_ops', []):
        ops_of(section).append(dict(op))
    if 'append_seeded_op' in spec:
        s = spec['append_seeded_op']
        ops_of(s['section']).append({'at': s['at'], 'hex': seeded_bytes(s['seed'], s['len']).hex()})
    with open(path, 'w') as f:
        json.dump(patch, f)
    return None


# ------------------------------------------------------------------ running one case
def run_case(vec, args):
    res = {'id': vec['id'], 'level': vec.get('level', 'core')}
    work = tempfile.mkdtemp(prefix='patcher_check_', dir=args.tmp)
    try:
        inp, pat = os.path.join(work, 'input.dat'), os.path.join(work, 'patch.json')
        outp, rep = os.path.join(work, 'output.dat'), os.path.join(work, 'report.json')
        in_md5, in_size = make_input(vec['input'], args.dat, inp)
        if vec.get('input_md5') and in_md5 != vec['input_md5']:
            res.update(status='ERROR', why='derived input MD5 %s, vector says %s' % (in_md5, vec['input_md5']))
            return res
        why = make_patch(vec['patch'], in_md5, args.sq6emm_dir, pat)
        if why:
            res.update(status='SKIP', why=why)
            return res
        cmd = [part.format(patch=pat, input=inp, output=outp, report=rep) for part in shlex.split(args.cmd)]
        try:
            p = subprocess.run(cmd, capture_output=True, text=True, errors='replace', timeout=args.timeout)
        except subprocess.TimeoutExpired:
            res.update(status='FAIL', why='timeout after %d s' % args.timeout)
            return res
        out_exists = os.path.exists(outp)
        found = REFUSED_RE.findall(p.stdout + '\n' + p.stderr)
        exp = vec['expect']
        fails = []
        if exp['result'] == 'ok':
            if p.returncode != 0:
                fails.append('refused (exit %d%s), expected an output' % (p.returncode, ', ' + found[0] if found else ''))
            elif not out_exists:
                fails.append('exit 0 but no output file')
            else:
                got_md5, got_size = md5_file(outp), os.path.getsize(outp)
                res.update(output_md5=got_md5, output_size=got_size)
                if got_md5 != exp['output_md5']:
                    fails.append('output MD5 %s, expected %s' % (got_md5, exp['output_md5']))
                if got_size != exp['output_size']:
                    fails.append('output size %d, expected %d' % (got_size, exp['output_size']))
        else:
            allowed = exp['class'] if isinstance(exp['class'], list) else [exp['class']]
            if p.returncode == 0:
                fails.append('accepted (exit 0), expected refusal %s' % '/'.join(allowed))
            if out_exists:
                fails.append('an output file exists after a refusal')
            got = found[0] if found else None
            res['class'] = got
            if got not in allowed:
                fails.append('refusal class %s, expected %s' % (got, '/'.join(allowed)))
        # intermediates: compare what the candidate reported against the vector's values
        notes = []
        if os.path.exists(rep) and exp.get('intermediates'):
            try:
                with open(rep) as f:
                    got_im = json.load(f)
            except (ValueError, OSError) as e:
                got_im = {}
                notes.append('report unreadable: %s' % e)
            matched = 0
            for k, v in exp['intermediates'].items():
                if k in got_im:
                    if str(got_im[k]).lower() != str(v).lower():
                        fails.append('intermediate %s = %s, expected %s' % (k, got_im[k], v))
                    else:
                        matched += 1
            res['intermediates_matched'] = matched
        res.update(status='FAIL' if fails else 'PASS', why='; '.join(fails + notes))
        if fails and args.verbose:
            res['stdout_tail'] = p.stdout[-400:]
            res['stderr_tail'] = p.stderr[-400:]
        return res
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dat', help="the official 705E140.dat (the user's own copy)")
    ap.add_argument('--cmd', help='candidate command template')
    ap.add_argument('--vectors', default=os.path.join(HERE, 'vectors.json'))
    ap.add_argument('--only')
    ap.add_argument('--level', default='all', choices=['core', 'compat', 'all'])
    ap.add_argument('--sq6emm-dir')
    ap.add_argument('--tmp')
    ap.add_argument('--timeout', type=int, default=600)
    ap.add_argument('-j', type=int, default=4)
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--json', help='also write the per-case results here')
    ap.add_argument('-v', '--verbose', action='store_true')
    args = ap.parse_args()

    with open(args.vectors) as f:
        V = json.load(f)
    vecs = V['vectors']
    if args.only:
        want = set(args.only.split(','))
        vecs = [v for v in vecs if v['id'] in want]
    if args.level != 'all':
        vecs = [v for v in vecs if v.get('level', 'core') == args.level]
    if args.list:
        for v in vecs:
            e = v['expect']
            print('%-34s %-6s %s' % (v['id'], v.get('level', 'core'),
                                     e['output_md5'] if e['result'] == 'ok' else 'REFUSED ' + '/'.join(
                                         e['class'] if isinstance(e['class'], list) else [e['class']])))
        return 0
    if not args.dat or not args.cmd:
        ap.error('--dat and --cmd are required (or --list)')
    off = V['official']
    got = md5_file(args.dat)
    if got != off['md5'] or os.path.getsize(args.dat) != off['size']:
        print('setup: %s is not the official %s (MD5 %s, size %d; expected %s, %d)'
              % (args.dat, off['file'], got, os.path.getsize(args.dat), off['md5'], off['size']))
        return 2

    with cf.ThreadPoolExecutor(max_workers=max(1, args.j)) as ex:
        results = list(ex.map(lambda v: run_case(v, args), vecs))
    n = {'PASS': 0, 'FAIL': 0, 'SKIP': 0, 'ERROR': 0}
    for r in results:
        n[r['status']] += 1
        extra = r.get('output_md5') or (('REFUSED ' + r['class']) if r.get('class') else '')
        print('%-5s %-34s %-6s %-40s %s' % (r['status'], r['id'], r['level'], extra, r.get('why', '')))
        for k in ('stdout_tail', 'stderr_tail'):
            if r.get(k):
                print('      %s: %s' % (k, r[k].strip().replace('\n', ' | ')))
    print('-- %d PASS, %d FAIL, %d SKIP, %d ERROR of %d' % (n['PASS'], n['FAIL'], n['SKIP'], n['ERROR'], len(results)))
    if args.json:
        with open(args.json, 'w') as f:
            json.dump(results, f, indent=1)
    return 0 if n['FAIL'] == 0 and n['ERROR'] == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
