#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""tools/cfgwrite.py: file format, refusals, the size guarantee, and round trips through the apps' own readers built
for the PC (spec sections 3 and 6).

    python3 tests/cfgschema/test_cfgwrite.py [TEST ...]

Readers built from the unchanged C: BICAT.CFG (bicat/runtime/cfg.c, E140 and J140), FT8 / FT4 / Q65 / JT4 / JS8
.CFG (apps/common/autoseq.h), FRNK.CFG (apps/franken2/franken2.c), BEAST.CFG (apps/beast/beastcfg.h, after the BEAST
task). The other readers are static functions inside app files that need the radio (LAUNCH, WSPR, B-BIT 2, CWDX,
NIXIE, SSTV, FreeDV, JT4 sub=): for them the test checks the line rules those readers rely on."""
import re, copy, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, HERE)
import cfgschema as S, cfgwrite as W, profiles as P   # noqa: E402

TMP = tempfile.mkdtemp(prefix='cfgwrite_')


def eq(name, got, want):
    assert got == want, f'{name}: got {got!r}, want {want!r}'


def build(name, srcfile, *flags):
    exe = os.path.join(TMP, name)
    if not os.path.exists(exe):
        subprocess.run(['gcc', '-O1', '-w', *flags, '-o', exe, os.path.join(HERE, 'host', srcfile), '-lm'],
                       check=True, cwd=os.path.join(HERE, 'host'))
    return exe


def read_back(exe, fname, data):
    path = os.path.join(TMP, fname)
    with open(path, 'wb') as fp: fp.write(data)
    out = subprocess.run([exe, path], check=True, capture_output=True, text=True).stdout
    return dict(l.split('=', 1) for l in out.splitlines())


def written(data):
    """{key: value} of the key lines of a written file"""
    return dict(l.split('=', 1) for l in data.decode('ascii').split('\r\n') if l and not l.startswith('#'))


# ---------------------------------------------------------------- format
def test_header_crlf_order():
    b = W.render(P.TEST, 'BICAT.CFG')
    t = b.decode('ascii')
    eq('header line', t.split('\r\n')[0], '# BICAT.CFG made by the billytech.org setup wizard 2026-12-21; see the manual')
    eq('ends with CRLF', t.endswith('\r\n'), True)
    eq('no bare LF', t.replace('\r\n', '').count('\n'), 0)
    order = [k['key'] for k in S.FILES['BICAT.CFG']['keys']]
    got = list(written(b))
    eq('schema order', got, [k for k in order if k in got])


def test_values_and_skips():
    w = written(W.render(P.TEST, 'BICAT.CFG'))
    eq('given values', (w['mycall'], w['txmax'], w['run']), ('N0TEST', '90', 'FT8.APP'))
    eq('card values where the profile is silent', (w['uistyle'], w['overlay']), ('2', '1'))
    eq('region left out on E140 (fw)', 'region' in w, False)
    eq('region written on J140', written(W.render(P.J140, 'BICAT.CFG'))['region'], 'us')
    e = written(W.render(P.EMPTY, 'BICAT.CFG'))
    eq('empty value with an empty default is not written', ('mycall' in e, 'run' in e), (False, False))
    f = written(W.render(P.TEST, 'FRNK.CFG'))
    eq('FRNK call takes BICAT mycall (link)', f['call'], 'N0TEST')
    eq('empty value with a non-empty default is written', written(W.render(P.EMPTY, 'FRNK.CFG'))['dmrid'], '')
    a = written(W.render(P.EMPTY, 'FT8.CFG'))
    eq('no empty slot lines (AUTOSET keeps its starter texts)', [k for k in a if k.startswith('slot')], [])


def test_no_header_where_reader_cannot_skip_it():
    eq('LAUNCH.CFG', W.render(P.TEST, 'LAUNCH.CFG'), b'sort=date\r\n')
    eq('FREEDV.CFG starts with mode=', W.render(P.TEST, 'FREEDV.CFG'), b'mode=700D\r\n')


def test_refusals():
    p = copy.deepcopy(P.TEST)
    p['files']['BICAT.CFG']['txmax'] = '601'
    p['files']['FRNK.CFG']['dmrid'] = '1234567'
    p['files']['FT8.CFG']['hzhi'] = '550'
    try: W.render(p, 'BICAT.CFG'); raise AssertionError('txmax 601 accepted')
    except W.CfgError as e: eq('names the key', 'BICAT.CFG txmax: 5 to 600' in str(e), True)
    try: W.render(p, 'FRNK.CFG'); raise AssertionError('placeholder accepted')
    except W.CfgError as e: eq('placeholder', '1234567 is a placeholder' in str(e), True)
    try: W.render(p, 'FT8.CFG'); raise AssertionError('hzhi < hzlo + 100 accepted')
    except W.CfgError as e: eq('rule', 'hzhi must be at least hzlo + 100' in str(e), True)


def refused(p, f, text, keep=False):
    try:
        W.keep_values(p, f) if keep else W.render(p, f)
    except W.CfgError as e:
        eq(f'{f}: {text!r} in the refusal', text in str(e), True); return
    raise AssertionError(f'{f}: accepted, want a refusal with {text!r}')


def test_date_and_profile_refusals():
    """the date goes into the header line: YYYY-MM-DD only (no key injection, no crash); a key the file does not have
    is named, not dropped without a word"""
    for date in ('2026-12-21\r\nauto=2\r\nsched=10', '2026-12-2\u00e9', '2026-12-21' + ' ' * 60, '21.12.2026', 20261221,
                 None, '\u0662\u0660\u0662\u0666-12-21', '2026-12-21\n'):
        refused(dict(P.TEST, date=date), 'FT8.CFG', 'date: not YYYY-MM-DD')
    refused({k: v for k, v in P.TEST.items() if k != 'date'}, 'BICAT.CFG', 'date: not YYYY-MM-DD')
    p = copy.deepcopy(P.TEST); p['files']['BEAST.CFG']['frequency'] = '144.800'
    refused(p, 'BEAST.CFG', 'BEAST.CFG frequency: not a key of this file')
    refused(p, 'BEAST.CFG', 'BEAST.CFG frequency: not a key of this file', keep=True)


def test_patterns_and_limits():
    """values the readers would cut at a space, take raw, or move: locator, run, path, slots, IDs, modes, marker"""
    for f, kv, text in (
            ('BICAT.CFG', {'locator': 'em73ab'}, 'like EM73 or EM73AB'), ('BICAT.CFG', {'locator': 'EM7 AB'}, 'like EM73'),
            ('BICAT.CFG', {'run': 'FT8.APP X'}, 'an app file name'), ('BICAT.CFG', {'run': 'ft8.app'}, 'an app file name'),
            ('BEAST.CFG', {'path': 'wide1-1'}, 'A-Z, 0-9, - and , only'), ('BEAST.CFG', {'path': 'WIDE1-1, WIDE2-1'}, 'A-Z'),
            ('FT8.CFG', {'slot2': 'tnx 73'}, '13 characters'), ('FT8.CFG', {'slot2': 'TNX 73 GL DE N0TEST'}, 'at most 13'),
            ('FT8.CFG', {'slot2': 'CQ POTAS'}, 'one word (1-4 letters'), ('FT8.CFG', {'slot2': 'TNX_73'}, '13 characters'),
            ('JT4.CFG', {'slot2': 'CQ DX'}, 'no "CQ "'), ('JS8.CFG', {'slot2': 'CQ POTA'}, 'CQ CQ CQ, CQ DX or CQ CQ'),
            ('JS8.CFG', {'slot2': 'HAPPY'}, 'without P Y Z'), ('JS8.CFG', {'slot2': '@FOO HI'}, '@ALLCALL or @APRSIS'),
            ('FRNK.CFG', {'dmrid': '01234567'}, 'no leading zero'), ('FRNK.CFG', {'p25id': '0042'}, 'no leading zero'),
            ('FRNK.CFG', {'nxdnid': '04242'}, 'no leading zero'), ('FRNK.CFG', {'modes': '0'}, '1 to 31'),
            ('BEAST.CFG', {'ssid': '05'}, 'BEAST.CFG ssid: no leading zero'), ('BEAST.CFG', {'ssid': '00'}, 'no leading zero'),
            ('Q65.CFG', {'q65mode': '2', 'marker': '1767'}, 'marker must be at most 1766 with q65mode=2'),
            ('Q65.CFG', {'q65mode': '1', 'marker': '2634'}, 'marker must be at most 2633 with q65mode=1')):
        p = copy.deepcopy(P.TEST); p['files'][f].update(kv)
        refused(p, f, text)
    p = copy.deepcopy(P.TEST)
    p['files']['Q65.CFG'].update(q65mode='2', marker='1766'); p['files']['JS8.CFG']['slot2'] = '@ALLCALL QRV 73 GL'
    p['files']['FT8.CFG'].update(slot2='CQ 145', slot3='TU FER QSO 73'); p['files']['JT4.CFG']['slot1'] = 'TNX 73 GL'
    for f in ('Q65.CFG', 'JS8.CFG', 'FT8.CFG', 'JT4.CFG'): W.render(p, f)


def test_slash_call_takes_no_ssid():
    """BEAST sends a call with / as it is (beastcfg.h bc_call): ssid= 1..15 with such a call is refused, blank or 0 not"""
    for call, ssid in (('N0TEST/P', '10'), ('VE3/N0TES', '5')):
        p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['mycall'] = call; p['files']['BEAST.CFG']['ssid'] = ssid
        refused(p, 'BEAST.CFG', 'BEAST.CFG ssid: a call sign with / (like N0TEST/P) takes no SSID')
        refused(p, 'BEAST.CFG', 'BEAST.CFG ssid: a call sign with / (like N0TEST/P) takes no SSID', keep=True)
        W.render(p, 'BICAT.CFG')                                         # the call itself is fine
        for blank in ('', '0'):
            p['files']['BEAST.CFG']['ssid'] = blank
            eq(f'{call} with ssid {blank!r}', b'ssid=' + blank.encode() + b'\r\n' in W.render(p, 'BEAST.CFG') or blank == '', True)
    for ssid in ('0', '5', '15'):
        p = copy.deepcopy(P.TEST); p['files']['BEAST.CFG']['ssid'] = ssid
        eq(f'ssid {ssid} accepted', f'\r\nssid={ssid}\r\n'.encode() in W.render(p, 'BEAST.CFG'), True)


def test_beast_call_at_most_9():
    """BEAST keeps 9 characters of @MYCALL (beast.c mycall[10], bc_call): with BEAST ticked a longer mycall is refused,
    on a new BEAST.CFG and on keep my settings; BICAT.CFG alone takes the schema's 10"""
    why = 'BEAST.CFG: BillyBEAST keeps only the first 9 characters of the call sign'
    for call in ('VE3/N0TEST', 'N0TESTABCD'):
        p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['mycall'] = call; p['files']['BEAST.CFG']['ssid'] = ''
        refused(p, 'BEAST.CFG', why)
        refused(p, 'BEAST.CFG', why, keep=True)
        eq(f'{call}: BICAT.CFG alone takes it', b'mycall=' + call.encode() + b'\r\n' in W.render(p, 'BICAT.CFG'), True)
    for call in ('VE3/N0TES', 'N0TEST', ''):
        p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['mycall'] = call; p['files']['BEAST.CFG']['ssid'] = ''
        W.render(p, 'BEAST.CFG'); W.keep_values(p, 'BEAST.CFG')


def test_tx_off_writes_automatic_transmit_off():
    """tx=0 (Apps may transmit off): every key that makes an app transmit by itself (class auto) is written at its
    start value, whatever the profile says; tx=1 writes the profile's values"""
    p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['tx'] = '0'
    p['files']['BBIT.CFG'].update(sched='10', scr='2', eid='1')
    for f in S.FILES:
        if f == 'BICAT.CFG': continue
        w = written(W.render(p, f))
        for k in S.FILES[f]['keys']:
            if k['cls'] == 'auto': eq(f'tx=0: {f} {k["key"]} at its start value', w.get(k['key']), k['card'])
    eq('tx=0: keep my settings sets them off too', W.keep_values(p, 'FT8.CFG'), {'auto': '0', 'sched': '0'})
    eq('tx=0: other keys as given', written(W.render(p, 'FT8.CFG'))['tries'], '7')
    eq('tx=1: the values given', (written(W.render(P.TEST, 'FT8.CFG'))['auto'], written(W.render(P.TEST, 'BEAST.CFG'))['beacon'],
                                  written(W.render(P.TEST, 'BBIT.CFG'))['cqn']), ('1', '1', '3'))
    no_bicat = copy.deepcopy(P.TEST); del no_bicat['files']['BICAT.CFG']
    eq('no BICAT.CFG values: tx is its start value 0, so off', written(W.render(no_bicat, 'BEAST.CFG'))['beacon'], '0')


def test_keep_values():
    """keep my settings: only what steps 3 and 5 showed; a blank ID keeps the user's; everything else stays"""
    old_f = '# mine\r\ncall=N0OLD\r\ndmrid=3100001\r\ntxlevel=140\r\ndmradj=-35\r\nvoicetx=1\r\nmodes=9\r\n'
    p = copy.deepcopy(P.TEST); p['files']['FRNK.CFG'].pop('dmrid')
    kv = W.keep_values(p, 'FRNK.CFG')
    eq('FRNK: the call (step 3, through BICAT mycall), the NXDN ID given, the step-5 keys', kv,
       {'call': 'N0TEST', 'nxdnid': '4242', 'voicetx': '0', 'txmode': '0', 'txtest': '0'})
    t = W.set_keys(old_f, kv)
    for line in ('txlevel=140', 'dmradj=-35', 'dmrid=3100001', 'modes=9', 'voicetx=0', 'call=N0TEST'):
        eq(f'kept FRNK.CFG has {line}', f'\r\n{line}\r\n' in t, True)
    p['files']['FRNK.CFG']['dmrid'] = ''
    eq('a blank DMR ID leaves the kept one', 'dmrid' in W.keep_values(p, 'FRNK.CFG'), False)
    p['files']['BICAT.CFG']['mycall'] = ''
    eq('a blank call leaves BICAT mycall and FRANKEN call as they are',
       ('mycall' in W.keep_values(p, 'BICAT.CFG'), 'call' in W.keep_values(p, 'FRNK.CFG')), (False, False))
    b = W.keep_values(P.TEST, 'BEAST.CFG')
    eq('BEAST: the IDs given, the step-5 keys as shown (beacon 1 given, digi off shown)', b,
       {'symbol': '/>', 'comment': 'N0TEST test', 'beacon': '1', 'statint': '0', 'home': '34.7300,-86.5861', 'query': '0',
        'digi': '0', 'passcode': '12345', 'igtx': '0', 'ssid': '10'})
    t = W.set_keys('freq=144.800\r\ndigi=1\r\npath=WIDE2-2\r\n', b)
    eq('kept BEAST.CFG keeps freq and path, digi set to what step 5 showed', ('freq=144.800' in t, 'path=WIDE2-2' in t,
       'digi=0' in t, 'digi=1' in t), (True, True, True, False))
    eq('BICAT: the step-3 IDs given and the transmit keys (region, rxwide ... kept)', sorted(W.keep_values(P.J140, 'BICAT.CFG')),
       sorted(['mycall', 'locator', 'tx', 'txmax', 'txgain', 'txboot', 'txpwr', 'txidle', 't2exec']))
    eq('FT8: auto and sched as shown (hzlo / hzhi kept)', W.keep_values(P.TEST, 'FT8.CFG'), {'auto': '1', 'sched': '0'})
    p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['txmax'] = '601'
    refused(p, 'BICAT.CFG', 'BICAT.CFG txmax: 5 to 600', keep=True)
    p = copy.deepcopy(P.TEST); p['files']['BEAST.CFG']['comment'] = 'x\r\ndigi=1'
    refused(p, 'BEAST.CFG', 'BEAST.CFG comment: no line breaks or =', keep=True)


def test_keep_file():
    """keep my settings on the bytes of the user's file: added keys right after the leading comment lines (a reader
    that stops at its limit still sees them), the file's own line ending, latin1 bytes untouched, None when the
    result is over the reader's limit (the wizard then writes the fresh file and saves the old one as .OLD)"""
    kv = W.keep_values(P.TEST, 'BEAST.CFG')
    t = W.keep_file(P.TEST, 'BEAST.CFG', b'# mine\r\nfreq=144.800\r\ndigi=1\r\n')
    eq('added keys after the header, before the old body', t.split(b'\r\n')[0:2] + t.split(b'\r\n')[-3:],
       [b'# mine', b'symbol=/>', b'freq=144.800', b'digi=0', b''])
    eq('every keep value in the file once', sorted(l.split(b'=')[0] for l in t.split(b'\r\n')[1:-1]),
       sorted([k.encode() for k in kv if k != 'digi'] + [b'freq', b'digi']))
    body = b''.join(b'zz%02d=an old line of the owner that fills the file up\r\n' % i for i in range(17))
    old = b'# mine\r\n' + body                                       # 960 B: with the keys added, over 1,023 B
    eq('old BEAST.CFG near 1,023 B: not kept (keys added would pass the limit)', (len(old) < 1023, W.keep_file(P.TEST, 'BEAST.CFG', old)), (True, None))
    old = b'# mine\r\n' + body[:600]
    t = W.keep_file(P.TEST, 'BEAST.CFG', old)
    eq('fits: kept, the query=0 line inside what the reader reads', (len(t) <= 1023, b'\r\nquery=0\r\n' in t[:1023]), (True, True))
    eq('LF file: LF kept, nothing changed = same bytes', W.keep_file(P.TEST, 'LAUNCH.CFG', b'sort=name\n'), b'sort=name\n')
    t = W.keep_file(P.TEST, 'BICAT.CFG', b'# mine\nmycall=N0OLD\nrxwide=2\n')
    eq('LF file: replaced and added lines LF too', (b'\r' in t, t.startswith(b'# mine\nmycall=N0TEST\n') or b'\nmycall=N0TEST\n' in t,
       t.endswith(b'rxwide=2\n')), (False, True, True))
    t = W.keep_file(P.TEST, 'BICAT.CFG', b'# caf\xe9 \xff\r\nmycall=N0OLD\r\nrxwide=2\r\n')
    eq('latin1 bytes of the old file kept as they are', t.startswith(b'# caf\xe9 \xff\r\n'), True)
    eq('a last line without a line ending is replaced as it is', W.keep_file(P.TEST, 'BICAT.CFG', b'rxwide=1\r\nmycall=N0OLD').endswith(b'\r\nmycall=N0TEST'), True)
    eq('a header without a line ending gets one before the added keys', W.keep_file(P.TEST, 'FT8.CFG', b'# mine'), b'# mine\r\nauto=1\r\nsched=0\r\n')
    eq('LAUNCH.CFG over 63 B: not kept', W.keep_file(P.TEST, 'LAUNCH.CFG', b'sort=name\r\n' + b'#' * 60 + b'\r\n'), None)
    eq('BICAT.CFG over 511 B: not kept', W.keep_file(P.TEST, 'BICAT.CFG', b'#' * 500 + b'\r\nmycall=N0OLD\r\n'), None)


def test_keep_file_wins_over_every_copy_the_readers_take():
    """a kept file's forced keys must be what the app's own reader takes: cfg.c skips leading spaces and tabs and
    ends a line at a lone CR (last copy wins); autoseq.h, beastcfg.h take the first copy at a line start; FRANKEN the
    last. Every copy (indented, other case, spaces before =) is set; a CR-only BICAT.CFG keeps every line; read back
    by the readers built from the C"""
    p = copy.deepcopy(P.TEST); p['files']['BICAT.CFG']['tx'] = '0'
    exe = build('bicat_read_E140', 'bicat_read.c', '-I../../../bicat/runtime', '-I../../../bicat/bind/E140', '-I../../../bicat/sdk')
    want = {'tx': '0', 'txmax': '90', 'txgain': '80', 't2exec': '1', 'mycall': 'N0TEST'}
    for old in (b'# mine\r\n  tx=1\r\n', b'# mine\r\n\ttx=1\r\n\t txmax=600\r\n  txgain=5\r\n \tt2exec=0\r\n',
                b'tx=1\r\n  tx=1\r\n', b'tx=1\rrun=FT8.APP\rrxwide=2\r', b'TX=1\r\ntx = 1\r\n  tx=1', b'\n\n  tx=1\n'):
        t = W.keep_file(p, 'BICAT.CFG', old)
        got = read_back(exe, 'BICAT.CFG', t)
        eq(f'BICAT.CFG kept from {old!r}: the reader takes the forced values', {k: got[k] for k in want}, want)
    t = W.keep_file(p, 'BICAT.CFG', b'tx=1\rrun=FT8.APP\rrxwide=2\r')
    eq('CR-only BICAT.CFG: every line kept, CR line ends', (t.endswith(b'\rrun=FT8.APP\rrxwide=2\r'), b'\n' in t), (True, False))
    got = read_back(exe, 'BICAT.CFG', t)
    eq('CR-only BICAT.CFG: run= and rxwide= still read', (got['run'], got['rxwide']), ('FT8.APP', '2'))
    q = copy.deepcopy(P.TEST); q['files']['BICAT.CFG']['tx'] = '0'
    ex = build('as_read', 'as_read.c')
    for old in (b'# mine\r\n  auto=2\r\nauto=2\r\n', b'auto=2\r\nAUTO=2\r\n  sched=30\r\n'):
        got = read_back(ex, 'FT8.CFG', W.keep_file(q, 'FT8.CFG', old))
        eq(f'FT8.CFG kept from {old!r}: auto / sched off', (got['auto'], got['sched']), ('0', '0'))
    eq('FT8.CFG with a lone CR (autoseq.h ends lines at LF only): not kept', W.keep_file(q, 'FT8.CFG', b'auto=2\rsched=30\r\n'), None)
    eq('BICAT.CFG with a lone CR (cfg.c ends lines there too): kept', W.keep_file(q, 'BICAT.CFG', b'tx=1\rx=1\r\n') is not None, True)


def test_keep_file_keeps_keys_in_their_reader_window():
    """JT4 sub= is read by digi4.c from the first 511 B only: a kept JT4.CFG whose sub= line would end past it is not
    kept, and render refuses such a file"""
    eq('JT4 sub window = digi4.c read_cfg', S.key('JT4.CFG', 'sub')['window'], 511)
    pad = b'# ' + b'x' * 494 + b'\r\n'                         # 498 B of comment: the header
    old = pad + b'sub=B\r\n'                                    # sub= ends at byte 503
    eq('sub= inside the window, pushed past it by the added keys: not kept', W.keep_file(P.TEST, 'JT4.CFG', old), None)
    eq('a short header: kept', W.keep_file(P.TEST, 'JT4.CFG', b'# mine\r\nsub=B\r\n') is not None, True)
    old = W.keep_file(P.TEST, 'JT4.CFG', b'# mine\r\n' + b'zz=' + b'q' * 480 + b'\r\n  sub=B\r\n')
    eq('an indented sub= past the window: not kept', old, None)
    orig = S.key('JT4.CFG', 'sub')['window']
    try:
        S.key('JT4.CFG', 'sub')['window'] = 40
        refused(P.TEST, 'JT4.CFG', 'JT4.CFG sub: past the first 40 B its reader reads')
    finally: S.key('JT4.CFG', 'sub')['window'] = orig


def test_refuses_over_limit():
    old = S.FILES['WSPR.CFG']['limit']
    try:
        S.FILES['WSPR.CFG']['limit'] = 40
        W.render(P.TEST, 'WSPR.CFG'); raise AssertionError('over the limit accepted')
    except W.CfgError as e: eq('size message', 'WSPR.CFG is ' in str(e) and 'reads only 40 B' in str(e), True)
    finally: S.FILES['WSPR.CFG']['limit'] = old


def test_changed_mode():
    old = S.FILES['BICAT.CFG']['write']
    try:
        S.FILES['BICAT.CFG']['write'] = 'changed'
        w = written(W.render(P.TEST, 'BICAT.CFG'))
        eq('changed keys and id keys only', sorted(w), sorted(['mycall', 'locator', 'gpsloc', 'tx', 'txmax', 'txgain', 'txboot',
                                                            'run', 't2exec', 'hfview', 'sysmon', 'uistyle', 'overlay']))
    finally: S.FILES['BICAT.CFG']['write'] = old


# ---------------------------------------------------------------- size: every file fits its reader with any valid values
def worst_case(f):
    """bytes of file f with every key at its longest valid value"""
    d = S.FILES[f]
    n = len(S.HEADER.format(file=f, date='2026-12-21')) + 2 if d['header'] else 0
    return n + sum(len(k['key']) + 1 + len(P.longest(k)) + 2 for k in d['keys'])


def test_sizes():
    over = [f'{f}: {worst_case(f)} B > {d["limit"]} B' for f, d in S.FILES.items() if worst_case(f) > d['limit']]
    eq('files whose longest valid content is over the reader\'s limit (write: all needs none)', over, [])
    eq('write mode (all files fit, so all write every key)', {d['write'] for d in S.FILES.values()}, {'all'})
    for f in S.FILES:
        eq(f'{f}: the worst-case profile renders at the computed size', len(W.render(P.worst(S, f), f)), worst_case(f))


# ---------------------------------------------------------------- round trips through the apps' own readers
def test_roundtrip_bicat():
    for fw, prof in (('E140', P.TEST), ('J140', P.J140), ('J140', P.worst(S)), ('E140', P.EMPTY)):
        exe = build(f'bicat_read_{fw}', 'bicat_read.c', '-I../../../bicat/runtime', f'-I../../../bicat/bind/{fw}',
                    '-I../../../bicat/sdk')
        data = W.render(prof, 'BICAT.CFG')
        got = read_back(exe, 'BICAT.CFG', data)
        want = {k['key']: W.value(prof, 'BICAT.CFG', k) or k['default'] for k in S.FILES['BICAT.CFG']['keys']}
        if fw == 'E140': want['region'] = got['region']       # not read on E140
        eq(f'{fw} {prof["files"].get("BICAT.CFG", {}).get("mycall", "-")} values the reader keeps', got, want)


def test_roundtrip_automation():
    exe = build('as_read', 'as_read.c')
    for prof in (P.TEST, P.EMPTY, P.worst(S)):
        for f in ('FT8.CFG', 'FT4.CFG', 'Q65.CFG', 'JT4.CFG', 'JS8.CFG', 'JT65.CFG', 'JT9.CFG'):
            got = read_back(exe, f, W.render(prof, f))
            for k in S.FILES[f]['keys']:
                if k['key'] == 'sub': continue                 # JT4 sub=: digi4.c read_cfg (test_line_rules...)
                v = W.value(prof, f, k)
                eq(f'{f} {k["key"]}', got[k['key']], v if v != '' or k['default'] == '' else k['default'])


def test_roundtrip_frnk():
    exe = build('frnk_read', 'frnk_read.c', '-DBICAT_OWN_API', '-D_Static_assert(a,b)=', '-I../../../apps/common',
                '-I../../../bicat/sdk', '-I../../../bicat/gfx')
    for prof in (P.TEST, P.EMPTY, P.worst(S)):
        got = read_back(exe, 'FRNK.CFG', W.render(prof, 'FRNK.CFG'))
        for k in S.FILES['FRNK.CFG']['keys']:
            eq(f'FRNK.CFG {k["key"]}', got[k['key']], W.value(prof, 'FRNK.CFG', k))


def test_roundtrip_beast():
    exe = build('beast_read', 'beast_read.c')
    names = [k['key'] for k in S.FILES['BEAST.CFG']['keys']]
    for prof in (P.TEST, P.EMPTY, P.worst(S, 'BEAST.CFG')):
        data = W.render(prof, 'BEAST.CFG')
        path = os.path.join(TMP, 'BEAST.CFG')
        with open(path, 'wb') as fp: fp.write(data)
        out = subprocess.run([exe, path, *names], check=True, capture_output=True, text=True).stdout
        got = dict(l.split('=', 1) for l in out.splitlines())
        eq('BEAST.CFG values bc_kv reads (as cfg_load)', got, dict(W.lines(prof, 'BEAST.CFG')))


def test_roundtrip_dtmf():
    exe = build('dtmf_read', 'dtmf_read.c')
    for prof in (P.TEST, P.EMPTY, P.worst(S)):
        got = read_back(exe, 'DTMF.CFG', W.render(prof, 'DTMF.CFG'))
        eq('DTMF.CFG values dt_rules_init keeps', got, {k['key']: W.value(prof, 'DTMF.CFG', k) for k in S.FILES['DTMF.CFG']['keys']})


def test_roundtrip_kvstr():
    """CONTEST.CFG and DXCLUS.CFG through kvstr.h's kvs_get with the app's own table (copied out of contest.c /
    dxclus.c unchanged) and the app's read size"""
    for f, path, table in (('CONTEST.CFG', 'apps/contest/contest.c', 'CT_CK'), ('DXCLUS.CFG', 'apps/dxclus/dxclus.c', 'DX_CK')):
        c = open(os.path.join(REPO, path)).read()
        i = c.index(f'static const struct kvs_ck {table}[] = {{'); body = c[i:c.index('};', i) + 2]
        lim = int(re.search(r'static char cfgb\[(\d+)\];', c).group(1)) - 1
        th = os.path.join(TMP, f'{table}.h')
        with open(th, 'w') as fp: fp.write(f'{body}\n#define KVS_TABLE {table}\n#define KVS_N (int)(sizeof {table} / sizeof {table}[0])\n#define KVS_LIMIT {lim}\n')
        exe = os.path.join(TMP, f'kvs_read_{table}')
        subprocess.run(['gcc', '-O1', '-w', f'-DKVS_TABLE_H="{th}"', '-o', exe, os.path.join(HERE, 'host', 'kvs_read.c')], check=True, cwd=os.path.join(HERE, 'host'))
        for prof in (P.TEST, P.EMPTY, P.worst(S)):
            got = read_back(exe, f, W.render(prof, f))
            eq(f'{f} values kvs_get keeps', got, {k['key']: W.value(prof, f, k) for k in S.FILES[f]['keys']})


def test_roundtrip_w1rx():
    for f, hdr, tab in (('SAT.CFG', 'apps/sat/satfile.h', 'SAT'), ('FOX.CFG', 'apps/fox/foxcalc.h', 'FOX'),
                        ('SCOUT.CFG', 'apps/scout/scout.h', 'SCOUT'), ('MORSE.CFG', 'apps/morse/morsetrain.h', 'MORSE'),
                        ('SWLIST.CFG', 'apps/swlist/swl.h', 'SWL')):
        exe = build(f'kv_read_{tab}', 'kv_read.c', f'-DHDR="../../../{hdr}"', f'-DTAB={tab}_CK', f'-DNTAB={tab}_NCK')
        for prof in (P.TEST, P.EMPTY, P.worst(S)):
            got = read_back(exe, f, W.render(prof, f))
            eq(f'{f} values kv_load keeps', got, {k['key']: W.value(prof, f, k) for k in S.FILES[f]['keys']})


def test_line_rules_of_the_other_readers():
    """LAUNCH: 63 B, 'so?=' at a line start; WSPR: dbm= / txhz= at a line start; B-BIT 2: no '=' in the header;
    CWDX: values stop at a space (no value has one); NIXIE: '#' lines skipped; SSTV: 'mo??=' / 'sa??=' at a line
    start, 127 B; FreeDV: byte 0 is 'm', 31 B; JT4: sub= inside the first 511 B (digi4.c read_cfg)"""
    for f in S.FILES:
        t = W.render(P.TEST, f).decode('ascii')
        lines = t.split('\r\n')[:-1]
        if S.FILES[f]['header']: eq(f'{f} header has no =', '=' in lines[0], False)
        for l in lines[1 if S.FILES[f]['header'] else 0:]:
            eq(f'{f} key=value line', l.count('=') >= 1 and not l.startswith(' '), True)
    eq('CWDX values have no space', any(' ' in v for v in written(W.render(P.TEST, 'CWDX.CFG')).values()), False)
    j = W.render(P.TEST, 'JT4.CFG')
    eq('JT4 sub= within 511 B', j.find(b'\r\nsub=B\r\n') + 9 <= 511, True)
    eq('SSTV mode line', b'\r\nmode=Scottie S1\r\n' in W.render(P.TEST, 'SSTV.CFG'), True)


def test_nixie_utcoff_pattern():
    """NIXIE.CFG utcoff=: the schema's pattern takes exactly the values nixie.c's parser takes (apps/nixie/nxcfg.h,
    built on the PC); the empty value (blank, means 0) is the one the parser refuses and the schema allows"""
    import itertools
    exe = build('nixie_utcoff', 'nixie_utcoff.c')
    k = next(x for x in S.FILES['NIXIE.CFG']['keys'] if x['key'] == 'utcoff')
    vals = {''.join(t) for n in range(1, 5) for t in itertools.product('-0123456789.', repeat=n)}
    vals |= {f'{s}{h}{f}' for s in ('', '-') for h in ('0', '00', '05', '1', '9', '11', '12', '13', '14', '15', '99')
             for f in ('', '.0', '.25', '.5', '.75', '.3', '.50', '.')}
    vals = sorted(v for v in vals if len(v) <= k['maxlen'])
    out = subprocess.run([exe, *vals], check=True, capture_output=True, text=True).stdout.split('\n')
    took = {l.split('=', 1)[0] for l in out if '=1' in l}
    bad = [v for v in vals if bool(re.fullmatch(k['pattern'], v)) != (v in took)]
    eq('utcoff values the pattern and the parser disagree on', bad[:10], [])
    eq('the parser takes "" as 0 by refusing it; the schema allows it blank', ('' in took, k['blank']), (False, True))
    eq('a sample', [l for l in out if l.startswith(('-5=', '5.5=', '-12=', '14='))], ['-12=1 -720', '-5=1 -300', '14=1 840', '5.5=1 330'])


def run(argv):
    tests = [(n, f) for n, f in globals().items() if n.startswith('test_') and callable(f)]
    if argv: tests = [(n, f) for n, f in tests if n in argv]
    fails = 0
    for n, f in tests:
        try:
            f(); print(f'PASS  {n}')
        except Exception as e:
            fails += 1; print(f'FAIL  {n}: {type(e).__name__}: {e}')
    print(f'{os.path.basename(__file__)}: ' + ('ALL PASS' if not fails else f'{fails} FAILED') + f' ({len(tests)} tests)')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(run(sys.argv[1:]))
