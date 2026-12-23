#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Card settings file writer: the Python twin of the site's components/ic705/wizard/cfgwrite.ts (same rules, same
bytes; tests/cfgschema/test_cfgwrite.py compares them). Spec section 3.

    python3 tools/cfgwrite.py PROFILE.json OUTDIR [FILE ...]    write the files of a SETUP.JSON profile

A profile is what the wizard saves as SETUP.JSON:
    {"version": 1, "release": "...", "date": "YYYY-MM-DD", "firmware": "E140", "apps": [...],
     "files": {"BICAT.CFG": {"mycall": "N0TEST", ...}, ...}}
Values the profile does not give take the schema's card value; a key with a link always takes the linked value.
A profile key the file does not have, and a date that is not YYYY-MM-DD (or none), are refused (CfgError)."""
import json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cfgschema as S                                      # noqa: E402


class CfgError(ValueError):
    pass


def value(profile, fname, k):
    """the value the file gets for key k (dict from the schema); a key of class auto takes its start value while
    "Apps may transmit" (S.TX_GATE) is off"""
    if k['link']:
        lf, lk = k['link']
        return value(profile, lf, S.key(lf, lk))
    if k['cls'] == 'auto' and not tx_on(profile): return k['card']
    return profile.get('files', {}).get(fname, {}).get(k['key'], k['card'])


def tx_on(profile):
    """BICAT.CFG tx=1 (Apps may transmit) in the profile, or its start value"""
    gf, gk, on = S.TX_GATE
    return value(profile, gf, S.key(gf, gk)) == on


def lines(profile, fname):
    """[(key, value)] in schema order: the keys this file gets"""
    d = S.FILES[fname]
    out = []
    for k in d['keys']:
        if k['fw'] and profile.get('firmware') not in k['fw']: continue
        v = value(profile, fname, k)
        if v == '' and k['default'] == '': continue                    # nothing to say: the code's default is empty
        if d['write'] == 'changed' and v == k['default'] and k['cls'] != 'id': continue
        out.append((k['key'], v))
    return out


def check_profile(profile, fname):
    """refusals of the profile itself for file fname: the date (it goes into the header line) and keys the file does
    not have (a misspelt key would be lost without a word)"""
    bad = []
    date = profile.get('date')
    if not isinstance(date, str) or not re.fullmatch(r'[0-9]{4}-[0-9]{2}-[0-9]{2}', date):
        bad.append('date: not YYYY-MM-DD')
    have = {k['key'] for k in S.FILES[fname]['keys']}
    given = (profile.get('files') or {}).get(fname) or {}
    bad += [f'{fname} {k}: not a key of this file' for k in given if k not in have]
    return bad


def check_cross(profile, fname):
    """the file's rules on a key of another file (BEAST ssid= needs a BICAT mycall without /; a rule with no key a
    holds whenever the file is written: BEAST keeps 9 characters of mycall); the refusals"""
    bad = []
    for a, when, f2, b, must, msg in S.FILES[fname]['cross']:
        va, vb = value(profile, fname, S.key(fname, a)) if a else '', value(profile, f2, S.key(f2, b))
        if isinstance(va, str) and isinstance(vb, str) and re.search(when, va) and not re.search(must, vb):
            bad.append(f'{fname} {a}: {msg}' if a else f'{fname}: {msg}')
    return bad


def render(profile, fname):
    """the bytes of file fname for the profile; CfgError when a value is invalid or the file is over its limit"""
    d = S.FILES[fname]
    bad = check_profile(profile, fname)
    if bad: raise CfgError('; '.join(bad))
    got = lines(profile, fname)
    bad = [f'{fname} {k}: {why}' for k, v in got for why in [S.check_value(S.key(fname, k), v)] if why]
    rule = S.check_rules(fname, dict(got))
    if rule: bad.append(f'{fname}: {rule}')
    bad += check_cross(profile, fname)
    if bad: raise CfgError('; '.join(bad))
    text = ''
    if d['header']: text += S.HEADER.format(file=fname, date=profile['date']) + S.EOL
    text += ''.join(f'{k}={v}{S.EOL}' for k, v in got)
    b = text.encode('ascii')
    if len(b) > d['limit']: raise CfgError(f'{fname} is {len(b)} B; the app reads only {d["limit"]} B')
    w = window_bad(fname, text)
    if w: raise CfgError(f'{fname} {w["key"]}: past the first {w["window"]} B its reader reads')
    return b


def keep_values(profile, fname):
    """keep-my-settings: the values set into the user's own copy of file fname. Only what the wizard asked in steps 3
    and 5: an identity key (step 3; a linked key by its source) when the user entered a non-blank value (a blank ID
    leaves the kept value as it is), and every key of step 5 (BICAT.CFG's transmit keys, the keys that make an app
    transmit by itself) with exactly the value shown there. Every other line of the kept file stays as it is."""
    bad = [b for b in check_profile(profile, fname) if not b.startswith('date')]
    out = {}
    for k in S.FILES[fname]['keys']:
        if k['fw'] and profile.get('firmware') not in k['fw']: continue
        src = S.key(*k['link']) if k['link'] else k
        lf, lk = k['link'] or (fname, k['key'])
        if src['step'] == 3 and k['cls'] == 'id':
            given = (profile.get('files') or {}).get(lf, {}).get(lk)
            if given is None or given == '': continue
        elif k['step'] != 5: continue
        v = value(profile, fname, k)
        why = S.check_value(k, v)
        if why: bad.append(f'{fname} {k["key"]}: {why}')
        out[k['key']] = v
    bad += check_cross(profile, fname)
    if bad: raise CfgError('; '.join(bad))
    return out


def _lines(text):
    """the lines of text, each with its own line ending: CR LF, LF or a lone CR (cfg.c ends a line at either; the
    last line may have none)"""
    return re.findall(r'[^\r\n]*(?:\r\n|\r|\n)|[^\r\n]+\Z', text)


def _body(line):
    return line.rstrip('\r\n')


def _key_re(k):
    """a line any reader may take as key k: leading spaces and tabs (cfg.c, digi4.c skip them), the key in either case
    (digi4.c), spaces before = (digi4.c). Wider than each reader, so keep my settings never misses a copy"""
    return re.compile('^[ \t]*' + ''.join(f'[{c.upper()}{c.lower()}]' if c.isalpha() else re.escape(c) for c in k) + ' *=')


def set_keys(text, kv):
    """every line any reader may take as one of the keys (_key_re) set to key=value (the line keeps its own line
    ending); a missing key goes right after the leading comment lines (the header), before the old body, with the
    file's line ending (its first one, else the schema's). Every other line, and every byte of it, stays."""
    ls = _lines(text)
    m = re.search(r'\r\n|\r|\n', text)
    eol = m.group(0) if m else S.EOL
    add = []
    for k, v in kv.items():
        hit, kr = False, _key_re(k)
        for i, l in enumerate(ls):
            b = _body(l)
            if kr.match(b): ls[i] = f'{k}={v}' + l[len(b):]; hit = True
        if not hit: add.append(f'{k}={v}{eol}')
    h = 0
    while h < len(ls) and _body(ls[h]).lstrip(' \t').startswith('#'): h += 1
    if add and h and _body(ls[h - 1]) == ls[h - 1]: ls[h - 1] += eol
    return ''.join(ls[:h] + add + ls[h:])


def window_bad(fname, text):
    """the first key whose line (any line _key_re takes as it) ends past the window its own reader reads, or None"""
    for k in S.FILES[fname]['keys']:
        if k['window'] is None: continue
        kr, pos = _key_re(k['key']), 0
        for l in _lines(text):
            b = _body(l)
            if kr.match(b) and pos + len(b) > k['window']: return k
            pos += len(l)
    return None


def keep_file(profile, fname, old):
    """keep my settings: the user's file (bytes, read as latin1 so no byte changes) with keep_values set in it; None
    when the result cannot be kept: over the reader's limit, a key line past its reader's window, or a lone CR where
    the reader ends lines at LF only (it would not see the lines this sees). The wizard then writes the new file and
    saves the user's as <name>.OLD."""
    d, kv, text = S.FILES[fname], keep_values(profile, fname), old.decode('latin1')
    if not d['cr_eol'] and re.search(r'\r(?!\n)', text): return None
    t = set_keys(text, kv)
    if window_bad(fname, t): return None
    b = t.encode('latin1')
    return b if len(b) <= d['limit'] else None


def main(argv):
    if len(argv) < 2: sys.exit(__doc__)
    profile = json.load(open(argv[0], encoding='utf-8'))
    os.makedirs(argv[1], exist_ok=True)
    for f in argv[2:] or list(profile.get('files', {})):
        b = render(profile, f)
        with open(os.path.join(argv[1], f), 'wb') as fp: fp.write(b)
        print(f'{f}: {len(b)} B')


if __name__ == '__main__':
    main(sys.argv[1:])
