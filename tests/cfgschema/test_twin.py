#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The site's cfgwrite.ts against tools/cfgwrite.py, byte for byte (spec section 3 and 6): every file of the test,
J140, empty, no-files and worst-case profiles, every refusal message (same text), the crashes (both writers must
crash on the same input), and keep-my-settings.

    python3 tests/cfgschema/test_twin.py [--site DIR]       (default: installer/site in this tree if present, else <site>; node 23.6+)

A case may carry 'patch': [file, key or None, field, value]: both writers then run on a schema with that one field
changed (the only way to reach 'unknown type', a link to a missing key, and the size limit with valid values)."""
import argparse, copy, json, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, HERE)
import cfgschema as S, cfgwrite as W, profiles as P   # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('--site', default=None)
a = ap.parse_args()
IN_TREE = os.path.join(REPO, 'installer', 'site')      # the public tree carries the wizard sources (plan Task 6)
site = a.site or (IN_TREE if os.path.isdir(IN_TREE) else '<site>')
ts = os.path.join(site, 'components', 'ic705', 'wizard', 'cfgwrite.ts')
if not os.path.exists(ts): sys.exit(f'{ts}: missing')
print(f'cfgwrite.ts: {ts}')

bad = copy.deepcopy(P.TEST)
bad['files']['BICAT.CFG']['txmax'] = '601'; bad['files']['FRNK.CFG']['dmrid'] = '1234567'
bad['files']['FT8.CFG']['hzhi'] = '550'; bad['files']['BEAST.CFG']['home'] = '91.0,10.0'
bad['files']['CWDX.CFG']['eng'] = 'SKIM'; bad['files']['NIXIE.CFG']['custom_bg'] = '12345G'
NOFILES = {k: v for k, v in P.TEST.items() if k != 'files'}
cases = [{'profile': p, 'file': f} for p in (P.TEST, P.J140, P.EMPTY, NOFILES, P.worst(S), bad) for f in S.FILES]
cases += [{'profile': P.worst(S, 'BEAST.CFG'), 'file': 'BEAST.CFG'}]   # worst with mycall cut to BEAST's 9
old = '# my own\r\nmycall=N0OLD\r\nlocator=EM73\r\ntx=0\r\nfoo=kept\r\nmycall=N0OLD\r\n'
cases += [{'profile': P.TEST, 'file': f, 'keep': old} for f in ('BICAT.CFG', 'FRNK.CFG', 'BEAST.CFG', 'FT8.CFG')]
cases += [{'profile': NOFILES, 'file': 'BICAT.CFG', 'keep': old}]
# keep my settings: only the IDs entered and the keys step 5 showed; the user's other values stay
old_f = '# mine\r\ncall=N0OLD\r\ndmrid=3100001\r\ntxlevel=140\r\ndmradj=-35\r\nvoicetx=1\r\nmodes=9\r\n'
old_b = 'freq=144.800\r\ndigi=1\r\nbeacon=2\r\npath=WIDE2-2\r\n'
noid = copy.deepcopy(P.TEST); noid['files']['FRNK.CFG']['dmrid'] = ''; noid['files']['BICAT.CFG']['mycall'] = ''
badkeep = copy.deepcopy(P.TEST); badkeep['files']['BEAST.CFG']['comment'] = 'x\r\ndigi=1'; badkeep['files']['BEAST.CFG']['nokey'] = '1'
cases += [{'profile': P.TEST, 'file': 'FRNK.CFG', 'keep': old_f}, {'profile': noid, 'file': 'FRNK.CFG', 'keep': old_f},
          {'profile': P.TEST, 'file': 'BEAST.CFG', 'keep': old_b}, {'profile': noid, 'file': 'BICAT.CFG', 'keep': old},
          {'profile': P.J140, 'file': 'BICAT.CFG', 'keep': 'region=eu\r\nrxwide=2\r\ntx=1\r\n'},
          {'profile': badkeep, 'file': 'BEAST.CFG', 'keep': old_b},
          {'profile': dict(P.TEST, date='bad'), 'file': 'Q65.CFG', 'keep': 'marker=2000\r\nauto=2\r\n'}]


def one(f, kv, **top):
    """P.TEST with the values kv set in file f (and top-level fields top)"""
    p = copy.deepcopy(P.TEST); p['files'][f].update(kv); p.update(top)
    return {'profile': p, 'file': f}


# one case per refusal message of cfgschema.check_value / check_rules / cfgwrite.render (the value is what breaks it)
cases += [
    one('BICAT.CFG', {'txmax': 120}),                    # not text (a JSON number)
    one('BICAT.CFG', {'txmax': None}),                   # not text (JSON null)
    one('BEAST.CFG', {'symbol': ''}),                    # needed
    one('BICAT.CFG', {'mycall': 'N0CALL'}),              # N0CALL is a placeholder
    one('BEAST.CFG', {'comment': 'two\r\nlines'}),       # no line breaks or =
    one('BEAST.CFG', {'comment': 'a=b'}),                # no line breaks or =
    one('BEAST.CFG', {'comment': 'café'}),          # plain ASCII only
    one('BEAST.CFG', {'comment': 'tab\there'}),          # plain ASCII only (control character)
    one('BICAT.CFG', {'locator': 'EM73ABCD'}),           # at most 6 characters (text)
    one('FRNK.CFG', {'dmrid': '123456789'}),             # at most 8 characters (digits)
    one('BEAST.CFG', {'symbol': '/'}),                   # at least 2 characters
    one('BICAT.CFG', {'mycall': 'n0test'}),              # A-Z, 0-9 and / only
    one('BICAT.CFG', {'mycall': 'N0TEST-7'}),            # A-Z, 0-9 and / only
    one('BICAT.CFG', {'txmax': '090'}),                  # a whole number (leading zero)
    one('BICAT.CFG', {'txmax': '9x'}),                   # a whole number
    one('BICAT.CFG', {'txmax': '-0'}),                   # a whole number (minus zero)
    one('BICAT.CFG', {'txmax': '4'}),                    # 5 to 600
    one('BICAT.CFG', {'tx': '2'}),                       # one of the choices (bool)
    one('BEAST.CFG', {'comment': ' lead'}),              # no space at the start or end
    one('BEAST.CFG', {'comment': 'trail '}),             # no space at the start or end
    one('FRNK.CFG', {'p25nac': '2G3'}),                  # hex digits only
    one('FRNK.CFG', {'tg': '9a'}),                       # digits only
    one('FRNK.CFG', {'tg': '-9'}),                       # digits only
    one('BEAST.CFG', {'ssid': '16'}),                    # 0 to 15 (digits)
    one('BEAST.CFG', {'home': 'here'}),                  # latitude,longitude in degrees ...
    one('BEAST.CFG', {'home': '34.7300,-186.5861'}),     # out of range (longitude)
    one('BEAST.CFG', {'freq': '144.390;145.825'}),       # MHz values, comma separated
    one('BEAST.CFG', {'freq': '144.3901234'}),           # MHz values, comma separated (7 decimals)
    one('BEAST.CFG', {'isserver': 'rotate.aprs2.net'}),  # host:port (no port)
    one('BEAST.CFG', {'isserver': 'rotate.aprs2.net:70000'}),  # host:port (port out of range)
    one('BEAST.CFG', {'isserver': 'rotate.aprs2.net:0'}),      # host:port (port 0)
    one('CWDX.CFG', {'lo': '1200', 'hi': '1250'}),       # hi must be at least lo + 100
    one('BBIT.CFG', {'hzlo': '400', 'hzhi': '699'}),     # hzhi must be at least hzlo + 300
    one('BICAT.CFG', {'locator': 'EM73ABCD', 'txmax': '601', 'mycall': 'x'}),  # three messages joined, schema order
    one('FT8.CFG', {'hzhi': '550', 'cqw': ' POTA'}),     # a value message and the rule message joined
    one('WSPR.CFG', {}, date='2026-12-21' + ' ' * 60),   # date: not YYYY-MM-DD (a long date)
    one('WSPR.CFG', {}, date='2026-12-2é'),         # date: not YYYY-MM-DD (non-ASCII; was a crash)
    one('FT8.CFG', {}, date='2026-12-21\r\nauto=2\r\nsched=10'),  # date: injected key lines refused
    one('FT8.CFG', {}, date='2026-12-21\n'),             # date: a trailing line break (Python $ would allow it)
    one('FT8.CFG', {}, date='٢٠٢٦-12-21'),                # date: Arabic-Indic digits (Python \d would allow them)
    one('FT8.CFG', {}, date=20261221),                   # date: a JSON number
    one('FT8.CFG', {}, date=None),                       # date: JSON null
    {'profile': {k: v for k, v in P.TEST.items() if k != 'date'}, 'file': 'BICAT.CFG'},   # date missing
    {'profile': {k: v for k, v in P.TEST.items() if k != 'date'}, 'file': 'LAUNCH.CFG'},  # date missing, no header
    one('BEAST.CFG', {'frequency': '144.800'}),          # not a key of this file
    one('BICAT.CFG', {'locator': 'em73ab'}),             # 4 or 6 characters, like EM73 or EM73AB (lower case)
    one('BICAT.CFG', {'locator': 'EM7 AB'}),             # the same (a space: digi.c would cut it)
    one('BICAT.CFG', {'run': 'FT8.APP X'}),              # an app file name (cfg.c stops at the space)
    one('BICAT.CFG', {'run': 'ft8.app'}),                # an app file name (lower case)
    one('BEAST.CFG', {'path': 'wide1-1'}),               # A-Z, 0-9, - and , only (cfg_load takes it raw)
    one('FT8.CFG', {'slot2': 'tnx 73'}),                 # FT slot: lower case
    one('FT8.CFG', {'slot2': 'CQ POTAS'}),               # FT slot: a CQ word of 5 letters
    one('Q65.CFG', {'slot2': 'TNX_73'}),                 # FT slot: a character FT cannot send
    one('FT4.CFG', {'slot2': 'TNX 73 GL DE N0TEST'}),    # FT slot: at most 13 characters
    one('JT4.CFG', {'slot2': 'CQ DX'}),                  # JT4 slot: no CQ words
    one('JS8.CFG', {'slot2': 'CQ POTA'}),                # JS8 slot: a CQ form this build does not know
    one('JS8.CFG', {'slot2': 'HAPPY'}),                  # JS8 slot: P and Y have no code
    one('JS8.CFG', {'slot2': '@FOO HI'}),                # JS8 slot: @ only as @ALLCALL / @APRSIS
    one('JS8.CFG', {'slot2': '@ALLCALL QRV 73 GL', 'slot3': 'CQ DX'}),   # JS8 slots that are fine
    one('FT8.CFG', {'slot2': 'CQ 145', 'slot3': 'TU FER QSO 73'}),       # FT slots that are fine
    one('FRNK.CFG', {'dmrid': '01234567'}),              # no leading zero (01234567 would pass the placeholder test)
    one('FRNK.CFG', {'modes': '0'}),                     # 1 to 31 (0 runs no receiver)
    one('Q65.CFG', {'q65mode': '2', 'marker': '1767'}),  # marker must be at most 1766 with q65mode=2
    one('Q65.CFG', {'q65mode': '2', 'marker': '1766'}),  # the highest marker of 15C
    one('BEAST.CFG', {'ssid': '05'}),                    # no leading zero (ssid)
    one('BEAST.CFG', {'ssid': '0'}),                     # ssid 0 is fine (no SSID)
]
slash = copy.deepcopy(P.TEST); slash['files']['BICAT.CFG']['mycall'] = 'N0TEST/P'
slash0 = copy.deepcopy(slash); slash0['files']['BEAST.CFG']['ssid'] = '0'
long10 = copy.deepcopy(slash0); long10['files']['BICAT.CFG']['mycall'] = 'VE3/N0TEST'   # BEAST keeps 9 characters
long9 = copy.deepcopy(slash0); long9['files']['BICAT.CFG']['mycall'] = 'VE3/N0TES'
# keep my settings on the bytes: keys after the header, LF files, latin1 bytes, over the reader's limit (NOKEEP)
fill = ''.join('zz%02d=an old line of the owner that fills the file up\r\n' % i for i in range(17))
cases += [{'profile': P.TEST, 'file': f, 'keep': k} for f, k in (
    ('BEAST.CFG', '# mine\r\nfreq=144.800\r\ndigi=1\r\n'), ('BEAST.CFG', '# mine\r\n' + fill),
    ('BEAST.CFG', '# mine\r\n' + fill[:600]), ('LAUNCH.CFG', 'sort=name\n'), ('BICAT.CFG', '# mine\nmycall=N0OLD\nrxwide=2\n'),
    ('BICAT.CFG', '# caf\u00e9 \u00ff\r\nmycall=N0OLD\r\nrxwide=2\r\n'), ('BICAT.CFG', 'rxwide=1\r\nmycall=N0OLD'),
    ('FT8.CFG', '# mine'), ('FT8.CFG', ''), ('LAUNCH.CFG', 'sort=name\r\n' + '#' * 60 + '\r\n'),
    ('BICAT.CFG', '#' * 500 + '\r\nmycall=N0OLD\r\n'), ('FREEDV.CFG', 'mode=1600\r\n'), ('BEAST.CFG', '# a\n# b\r\n\nfreq=1\r\n'))]
# every copy a reader may take (indented, other case, spaces before =), CR-only files, lone CRs, the JT4 sub= window
tx0 = copy.deepcopy(P.TEST); tx0['files']['BICAT.CFG']['tx'] = '0'
cases += [{'profile': tx0, 'file': f, 'keep': k} for f, k in (
    ('BICAT.CFG', '# mine\r\n  tx=1\r\n'), ('BICAT.CFG', '# mine\r\n\ttx=1\r\n\t txmax=600\r\n  txgain=5\r\n \tt2exec=0\r\n'),
    ('BICAT.CFG', 'tx=1\rrun=FT8.APP\rrxwide=2\r'), ('BICAT.CFG', 'TX=1\r\ntx = 1\r\n  tx=1'), ('BICAT.CFG', '\n\n  tx=1\n'),
    ('BICAT.CFG', '  # c\r\n\r\ntx=1\r'), ('FT8.CFG', '# mine\r\n  auto=2\r\nauto=2\r\n'), ('FT8.CFG', 'auto=2\rsched=30\r\n'),
    ('FT8.CFG', 'auto=2\r\nAUTO=2\r\n  sched=30\r\n'), ('BEAST.CFG', '  beacon=2\r\nbeacon=1\r\ntxmax=1\r\n'),
    ('FRNK.CFG', 'Call=N0OLD\n  voicetx=1\n'), ('JT4.CFG', '# ' + 'x' * 494 + '\r\nsub=B\r\n'), ('JT4.CFG', '# mine\r\nsub=B\r\n'),
    ('JT4.CFG', '# mine\r\nzz=' + 'q' * 480 + '\r\n  sub=B\r\n'), ('BBIT.CFG', 'cqn=9\r\n\tcqn=9\r\n'))]
txoff = copy.deepcopy(P.TEST); txoff['files']['BICAT.CFG']['tx'] = '0'; txoff['files']['BBIT.CFG'].update(sched='10', eid='1')
txnum = copy.deepcopy(P.TEST); txnum['files']['BICAT.CFG']['tx'] = 1      # not text: the gate is off (and BICAT refuses)
cases += [{'profile': txoff, 'file': f} for f in ('FT8.CFG', 'BEAST.CFG', 'BBIT.CFG', 'FRNK.CFG', 'BICAT.CFG')]
cases += [{'profile': txoff, 'file': 'FT8.CFG', 'keep': 'auto=2\r\nsched=30\r\n'}, {'profile': txnum, 'file': 'FT8.CFG'}]
cases += [
    {'profile': slash, 'file': 'BEAST.CFG'},              # a call sign with / takes no SSID (cross rule on BICAT mycall)
    {'profile': slash, 'file': 'BEAST.CFG', 'keep': old_b},   # the same refusal on keep my settings
    {'profile': slash0, 'file': 'BEAST.CFG'},             # ssid 0 with N0TEST/P: written
    {'profile': slash, 'file': 'BICAT.CFG'},              # the call itself is fine
    {'profile': long10, 'file': 'BEAST.CFG'},             # 10 characters: BEAST would cut it (cross rule, always)
    {'profile': long10, 'file': 'BEAST.CFG', 'keep': old_b},  # the same refusal on keep my settings
    {'profile': long10, 'file': 'BICAT.CFG'},             # BICAT.CFG alone takes 10
    {'profile': long9, 'file': 'BEAST.CFG'},              # 9: written
    {**one('WSPR.CFG', {}), 'patch': ['WSPR.CFG', 'dbm', 'type', 'bogus']},    # unknown type
    {**one('BICAT.CFG', {}), 'patch': ['BICAT.CFG', None, 'limit', 150]},      # size limit with valid values only
    {**one('JT4.CFG', {}), 'patch': ['JT4.CFG', 'sub', 'window', 40]},         # a key past its reader's window
    {**one('FT8.CFG', {}), 'keep': 'auto=2\rx=1\r', 'patch': ['FT8.CFG', None, 'cr_eol', True]},  # lone CR read as a line end
    {**one('FRNK.CFG', {}), 'patch': ['FRNK.CFG', 'call', 'link', ['BICAT.CFG', 'nokey']]},  # link to no key: CRASH
]
# every refusal text the writers can produce; each must come out of at least one case (the coverage check)
MESSAGES = ['not text', 'needed', 'is a placeholder', 'no line breaks or =', 'plain ASCII only', 'at most ',
            'at least ', 'A-Z, 0-9 and / only', 'a whole number', '5 to 600', 'one of the choices',
            'no space at the start or end', 'hex digits only', 'digits only', '0 to 15', 'latitude,longitude',
            'out of range', 'MHz values, comma separated', 'host:port', 'unknown type', 'must be at least',
            'B; the app reads only', '; ', 'date: not YYYY-MM-DD', 'not a key of this file', 'like EM73 or EM73AB',
            'an app file name', 'A-Z, 0-9, - and , only', '"CQ" and one word', 'and no "CQ "', 'JS8 can send',
            'no leading zero', 'must be at most 1766 with q65mode=2', 'takes no SSID', 'its reader reads',
            'keeps only the first 9 characters']


def patched(c):
    """the schema files of case c (S.FILES or a copy with the patch applied)"""
    if 'patch' not in c: return S.FILES
    f, k, field, v = c['patch']
    files = copy.deepcopy(S.FILES)
    (files[f] if k is None else next(x for x in files[f]['keys'] if x['key'] == k))[field] = v
    return files


def python_out(c):
    """what cfgwrite.py makes of case c: the bytes, 'ERROR <msg>' or 'CRASH' (any exception but CfgError)"""
    orig = S.FILES
    S.FILES = patched(c)                  # cfgwrite and cfgschema look FILES up at call time
    try:
        if 'keep' in c:                   # the old file's bytes are the latin1 code points of the case text
            r = W.keep_file(c['profile'], c['file'], c['keep'].encode('latin1'))
            return b'NOKEEP' if r is None else r
        return W.render(c['profile'], c['file'])
    except W.CfgError as e: return ('ERROR ' + str(e)).encode('latin1')
    except Exception: return b'CRASH'
    finally: S.FILES = orig


with tempfile.TemporaryDirectory(prefix='twin_') as tmp:
    settings = os.path.join(tmp, 'settings.json')
    with open(settings, 'w') as fp: json.dump(S.as_json(), fp, indent=1)
    with open(os.path.join(tmp, 'cases.json'), 'w') as fp: json.dump(cases, fp)
    r = subprocess.run(['node', os.path.join(HERE, 'twin.mjs'), ts, settings, os.path.join(tmp, 'cases.json'), tmp],
                       capture_output=True, text=True)
    if r.returncode: sys.exit('node failed:\n' + r.stderr[-2000:])
    fails, seen, kinds = 0, b'', {'file': 0, 'ERROR': 0, 'CRASH': 0}
    for n, c in enumerate(cases):
        want = python_out(c)
        with open(os.path.join(tmp, f'{n}.out'), 'rb') as fp: got = fp.read()
        kinds['ERROR' if want.startswith(b'ERROR ') else 'CRASH' if want == b'CRASH' else 'file'] += 1
        if want.startswith(b'ERROR '): seen += want + b'\n'
        if got != want:
            fails += 1
            print(f'FAIL  case {n} {c["file"]}{" keep" if "keep" in c else ""}:\n  ts: {got[:300]!r}\n  py: {want[:300]!r}')
missing = [m for m in MESSAGES if m.encode() not in seen]
for m in missing: print(f'FAIL  no case produces the refusal {m!r}')
fails += len(missing)
print(f'test_twin.py: {len(cases)} cases ({kinds["file"]} files, {kinds["ERROR"]} refusals, {kinds["CRASH"]} crashes), '
      f'{len(MESSAGES)} refusal texts covered, ' + ('ALL PASS' if not fails else f'{fails} FAILED'))
sys.exit(1 if fails else 0)
