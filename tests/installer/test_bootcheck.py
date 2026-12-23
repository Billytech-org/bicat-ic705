#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Negative and positive tests of installer/bootcheck.js (the boot-loop check of the install page and
tools/mksite_ic705.py): every fault it exists for must fail the right check, and a good file must pass.

    BICATPATCH_DAT=<work>/firmware/705E140.dat python3 tests/installer/test_bootcheck.py

Files are built from the official .dat (read in place) into a temporary folder under <work>/emufarm (never
in the repo) and deleted. Faults made here: the original packed stream rebuilt with
  good       Icom's main program + the frozen boot-key block (the factorykey choice, Icom's own stream)
  unknown    a boot block with one fill byte changed (not Icom's, not the frozen block)         -> F3
  notag      the A/B tag changed (the updater would overwrite slot A)                          -> F1 (does not open) / F4
  digest     one stored byte flipped (Icom's updater refuses it; so must we)                   -> F1 (does not open)
  resource   one byte of the fixed region changed                                              -> F2
  wrongmain  patch says another tested main MD5                                                -> F5 F7
  bicat without a gate record / with a failed fill / record of another file                   -> R1
"""
import hashlib, json, os, subprocess, sys, tempfile

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, 'tools'))
from bicatpatch import container as C          # noqa: E402

DAT = os.environ.get('BICATPATCH_DAT', '<work>/firmware/705E140.dat')
if not os.path.exists(DAT):
    print(f'SKIP test_bootcheck.py: no official file ({DAT}); set BICATPATCH_DAT to your own 705E140.dat'); sys.exit(0)
FW_TMP = os.environ.get('BICAT_FW_TMP') or ('<work>/emufarm' if os.path.isdir('<work>/emufarm') else None)
KEY = os.path.join(REPO, 'bicat', 'bootkey')
md5 = lambda b: hashlib.md5(b).hexdigest()

JS = r'''
const fs = require('fs'), bp = require(process.argv[1] + '/bicatpatch.js'), bc = require(process.argv[1] + '/bootcheck.js');
const a = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'));
const input = new Uint8Array(fs.readFileSync(a.input)), output = new Uint8Array(fs.readFileSync(a.output));
const patch = bp.parsePatch(JSON.stringify(a.patch));
console.log(JSON.stringify(bc.check(bp, {input, output, patch, gate: a.gate, kind: a.kind})));'''


def frozen_boot(official_boot):
    """The frozen boot-key block: Icom's block with the release patch's bootstrap ops (from a release patch)."""
    rel = os.path.join(REPO, 'release', 'patches')
    for f in sorted(os.listdir(rel), reverse=True):
        p = json.load(open(os.path.join(rel, f)))
        b = p.get('bootstrap')
        if f.startswith('705E140') and b and b['output_md5'] == '6057284ea9d7959f78a21f358e1a6db5':
            boot = bytearray(official_boot)
            for op in b['ops']:
                at = int(op['at'], 16); d = bytes.fromhex(op['hex']); boot[at:at + len(d)] = d
            assert md5(bytes(boot)) == b['output_md5']
            return bytes(boot)
    sys.exit('no release patch with the frozen boot-key section')


def run_check(tmp, inp, out_bytes, patch, gate=None, kind='factorykey'):
    op = os.path.join(tmp, 'out.dat'); open(op, 'wb').write(out_bytes)
    ap = os.path.join(tmp, 'args.json')
    json.dump({'input': inp, 'output': op, 'patch': patch, 'gate': gate, 'kind': kind}, open(ap, 'w'))
    r = subprocess.run(['node', '-e', JS, os.path.join(REPO, 'installer'), ap], capture_output=True, text=True)
    os.remove(op)
    if r.returncode: raise SystemExit(r.stderr)
    res = json.loads(r.stdout)
    return res['ok'], {c['id'] for c in res['checks'] if not c['ok']}


def main():
    data = open(DAT, 'rb').read()
    cont = C.open_container(data)
    main_img_md5 = None
    off = C.MAIN_AT if hasattr(C, 'MAIN_AT') else 0x10000
    boot0 = cont.bootstrap
    key = frozen_boot(boot0)
    # the decoded official main image MD5: from the release patch (input.main_md5)
    p0 = json.load(open(os.path.join(REPO, 'release', 'patches', sorted(f for f in os.listdir(os.path.join(REPO, 'release', 'patches')) if f.startswith('705E140'))[-1])))
    main_img_md5 = p0['input']['main_md5']

    def build(boot, stream=None, fixed_flip=False, tag=None):
        c = cont
        if fixed_flip:
            body = bytearray(cont.body); body[C.SLOT_END + 0x1000] ^= 0x01
            c = C.Container(cont.data, bytes(body), cont.packed_len, cont.image_len, cont.init)
        b = bytearray(boot)
        if tag is not None: b[C.TAG_AT:C.TAG_AT + 16] = tag
        out, _, _ = C.rebuild(c, bytes(b), stream or cont.stream, cont.image_len)
        return out

    def patch_for(out, boot, main=main_img_md5):
        return {'input': {'md5': md5(data), 'main_md5': main_img_md5}, 'output': {'md5': md5(out), 'main_md5': main},
                'ops': [], 'bootstrap': {'input_md5': md5(boot0), 'output_md5': md5(boot), 'ops': []}}

    fails = 0
    def expect(name, got, want_ok, want_ids=()):
        nonlocal fails
        ok, bad = got
        good = ok == want_ok and set(want_ids) <= bad
        fails += not good
        print(f'{"PASS" if good else "FAIL"}  {name:44s} ok={ok} failed={sorted(bad)}')

    with tempfile.TemporaryDirectory(dir=FW_TMP) as tmp:
        inp = os.path.join(tmp, 'in.dat'); os.symlink(DAT, inp)
        good = build(key)
        expect('good: Icom main + frozen boot-key block', run_check(tmp, inp, good, patch_for(good, key)), True)

        ub = bytearray(key); ub[0x8000] ^= 0x55; ub = bytes(ub)
        out = build(ub)
        expect('unknown boot block', run_check(tmp, inp, out, patch_for(out, ub)), False, ['F3', 'K1'])

        bad_tag = b'SX4075 V0.11-000'
        out = build(key, tag=bad_tag)
        tb = bytearray(key); tb[C.TAG_AT:C.TAG_AT + 16] = bad_tag
        expect('A/B tag changed', run_check(tmp, inp, out, patch_for(out, bytes(tb))), False, ['F1'])

        out = bytearray(good); out[0x200] ^= 0x01; out = bytes(out)
        expect('one stored byte flipped (digest)', run_check(tmp, inp, out, patch_for(good, key)), False, ['F1'])

        out = build(key, fixed_flip=True)
        expect('resource region changed', run_check(tmp, inp, out, patch_for(out, key)), False, ['F2'])

        expect('patch names another tested main program', run_check(tmp, inp, good, patch_for(good, key, main='0' * 32)), False, ['F5'])

        out = build(boot0)
        expect('Icom block, no boot key', run_check(tmp, inp, out, patch_for(out, boot0)), False, ['K1'])

        pg = patch_for(good, key, main='1' * 32)   # a "bicat" file: main differs from Icom's
        gate_ok = {'output_md5': md5(good), 'result': 'PASSED', 'date': 'test',
                   'runs': [{'fill': f, 'pass': True} for f in ('seed1', 'seed2', 'seed3', 'ff')]}
        pg['output']['main_md5'] = main_img_md5     # keep F5 passing; R1 decides on the gate record only for bicat
        expect('bicat, gate record passed', run_check(tmp, inp, good, pg, gate_ok, 'bicat'), True)
        expect('bicat, no gate record', run_check(tmp, inp, good, pg, None, 'bicat'), False, ['R1'])
        g = dict(gate_ok, runs=gate_ok['runs'][:3] + [{'fill': 'ff', 'pass': False}], result='FAILED')
        expect('bicat, one fill failed', run_check(tmp, inp, good, pg, g, 'bicat'), False, ['R1'])
        g = dict(gate_ok, runs=gate_ok['runs'][:2])
        expect('bicat, only two fills', run_check(tmp, inp, good, pg, g, 'bicat'), False, ['R1'])
        g = dict(gate_ok, output_md5='2' * 32)
        expect('bicat, record of another file', run_check(tmp, inp, good, pg, g, 'bicat'), False, ['R1'])
        pf = patch_for(good, key, main='3' * 32)
        expect('factorykey whose main is not Icom\'s', run_check(tmp, inp, good, pf), False, ['R1', 'F5'])
    print('bootcheck tests:', 'ALL PASS' if not fails else f'{fails} FAILED')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
