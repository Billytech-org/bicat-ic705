#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Drift test of tools/cfgschema.py against the C sources that read the files (spec section 1 and 6):

    python3 tests/cfgschema/test_schema.py [TEST ...]       (all tests, or the named ones; exit 1 on a failure)

Each test parses the C tables / readers of one file and compares keys, defaults, ranges, lengths, the bytes each reader
reads (limit), which of two lines it takes (dup) and the value rules (slot characters, BEAST path, Q65 marker) with
the schema. A key added in C and not in the schema (or the reverse) fails; so does a C form a test cannot parse. A
bound the C does not state is listed in SCHEMA_ONLY with its reason. tests/cfgschema/sweep_schema.py checks that some test compares every value of the schema."""
import os, re, sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import cfgschema as S                                      # noqa: E402


def src(path):
    return open(os.path.join(REPO, path), encoding='utf-8', errors='replace').read()


def in_tree(path):
    """False (and a SKIP line) for a reader whose source is not in this tree: the public tree has no original-line
    apps (js8_v01, bbit, freedv); in the development checkout every source is there"""
    if os.path.exists(os.path.join(REPO, path)):
        return True
    print(f'SKIP {path} (not in this tree)')
    return False


def keys(f):
    return {k['key']: k for k in S.FILES[f]['keys']}


def c_strings(body):
    """the string literals of a C initializer, in order"""
    return re.findall(r'"((?:[^"\\]|\\.)*)"', body)


def between(text, start, end='};'):
    i = text.index(start)
    return text[i + len(start):text.index(end, i + len(start))]


def eq(name, got, want):
    assert got == want, f'{name}: schema {got!r} != C {want!r}'


def found(what, m):
    """a C pattern the test needs; a loud failure when the C changed shape"""
    assert m, f'{what}: the C no longer has the parsed form'
    return m


def body_of(text, sig):
    """the body of the C function whose definition starts with sig (to the first line that is only '}')"""
    i = text.index(sig)
    return text[i:text.index('\n}\n', i)]


def char_keys(body):
    """keys of a reader that compares characters, one key test per line: "b[i] == 'd' && b[i + 1] == 'b' && b[i + 2]
    == 'm' && b[i + 3] == '='" -> 'dbm'; positions it does not compare are '?' ("so??"). The key ends at the '='
    compared, else where the value is read ("b[5 + i]", "q = p + 3"). Upper / lower case alternatives count once."""
    out, lines = [], body.split('\n')
    for i, line in enumerate(lines):
        pos = {}
        for m in re.finditer(r"\b\w+\[(\w+)(?: \+ (\d+))?\] == '(.)'", line):
            n = int(m.group(1)) if m.group(1).isdigit() else int(m.group(2) or 0)
            pos.setdefault(n, m.group(3).lower())
        if not any(c.isalpha() for c in pos.values()): continue
        if '=' in pos.values(): n = min(p for p, c in pos.items() if c == '=')
        else:                                   # no '=' compared: the value starts at "b[5 + i]" (after k=) or "p + 3"
            m = found(f'value position after: {line.strip()[:60]}', re.search(r'\[(\d+) \+ \w+\]|= p \+ (\d+);', '\n'.join(lines[i:i + 2])))
            n = int(m.group(1)) - 1 if m.group(1) else int(m.group(2))
        out.append(''.join(pos.get(j, '?') for j in range(n)))
    return out


def match_char_keys(name, pats, have):
    """every reader pattern names exactly one schema key and every schema key is named: a key added in C fails"""
    fits = lambda p, k: len(p) == len(k) and all(a in ('?', b) for a, b in zip(p, k))
    for p in pats:
        eq(f'{name}: schema keys the reader\'s "{p}=" names', [k for k in have if fits(p, k)].__len__(), 1)
    for k in have:
        eq(f'{name}: reader key tests naming {k}', sum(fits(p, k) for p in pats), 1)


def read_limit(text, buf, call):
    """bytes a reader reads: "char BUF[N]" and "CALL(fd, BUF, sizeof BUF - 1)" (or a number)"""
    n = int(found(f'char {buf}[N]', re.search(r'char ' + re.escape(buf) + r'\[(\d+)\]', text)).group(1))
    m = found(f'{call}(.., {buf}, ..)', re.search(re.escape(call) + r'\(\w+, ' + re.escape(buf) + r', (sizeof ' + re.escape(buf) + r' - 1|\d+)\)', text))
    return n - 1 if m.group(1).startswith('sizeof') else min(int(m.group(1)), n - 1)


def loop_dup(text, sig, loop):
    """which of two lines of a key the reader takes: 'first' when the loop over the text stops at a hit (break /
    return), else 'last' (a later line overwrites)"""
    b = body_of(text, sig)
    rest = re.sub(r'return [^;]*;\s*$', '', b[b.index(loop):])
    return 'first' if re.search(r'\bbreak;|\breturn\b', rest) else 'last'


# ---------------------------------------------------------------- generic
def test_schema_self_check():
    eq('self check', S.self_check(), [])


INDIRECT = {('LAUNCH.CFG', 'sort'): "b[i] == 's' && b[i + 1] == 'o'", ('WSPR.CFG', 'dbm'): "b[i] == 'd' && b[i + 1] == 'b'",
            ('WSPR.CFG', 'txhz'): "b[i] == 't' && b[i + 1] == 'x'", ('JT4.CFG', 'sub'): "(p[0] == 's' || p[0] == 'S')",
            ('JT65.CFG', 'sub'): "(p[0] == 's' || p[0] == 'S')", ('JT9.CFG', 'sub'): "(p[0] == 's' || p[0] == 'S')",
            ('SSTV.CFG', 'mode'): "p[0] == 'm' && p[1] == 'o'", ('SSTV.CFG', 'save'): "p[0] == 's' && p[1] == 'a'",
            ('FREEDV.CFG', 'mode'): "b[0] == 'm'"}


def test_src_lines_name_the_key():
    """every src= points at a line that reads (or lists) the key; readers that match characters: the fragment"""
    for f, d in S.FILES.items():
        for k in d['keys']:
            path, line = k['src'].rsplit(':', 1)
            text = src(path).split('\n')[int(line) - 1]
            frag = INDIRECT.get((f, k['key'])) or ("'s', 'l', 'o', 't'" if re.match(r'^slot\d$', k['key']) else None)
            ok = frag in text if frag else (f'"{k["key"]}' in text or f'{k["key"]}=' in text)
            assert ok, f'{f} {k["key"]}: {k["src"]} does not name it: {text.strip()[:90]}'


# reader of each file (and of a key whose reader is not the file's): the function and its loop over the text
READERS = {'BICAT.CFG': ('bicat/runtime/cfg.c', 'int bicat_cfg_load(', 'for (char *l = buf;'),
           'LAUNCH.CFG': ('apps/launch/launch.c', 'static void cfg_load(void)', 'for ('),
           'FRNK.CFG': ('apps/franken2/franken2.c', 'static void cfg_load(void)', 'for (char *l = CFG;'),
           'BEAST.CFG': ('apps/beast/beastcfg.h', 'static int bc_kv(', 'for ('),
           'WSPR.CFG': ('apps/wspr/wspr.c', 'static void read_cfg(void)', 'for ('),
           'BBIT.CFG': ('apps/bbit2/bbit2.c', 'static void cfg_load(void)', 'for (char *l = b;'),
           'CWDX.CFG': ('apps/cwdx/cwdx.c', 'static int cfg_val(', 'for ('),
           'NIXIE.CFG': ('apps/nixie/nixie.c', 'static void cfg_load(void)', 'for ('),
           'SSTV.CFG': ('apps/sstv/sstv.c', 'static void cfg_load(void)', 'for ('),
           'SCOPE3D.CFG': ('apps/scope3d/scope3d.c', 'static void cfg_load(void)', 'for ('),
           'DTMF.CFG': ('apps/common/dtmf.h', 'DT_FN int dt_cfg_val(', 'for ('),
           'MAIL.CFG': ('apps/mail/mail.c', 'static void cfg_load(void)', 'for (char *l = b;'),
           'CONTEST.CFG': ('apps/common/kvstr.h', 'KVS_FN int kvs_find(', 'for ('),
           'DXCLUS.CFG': ('apps/common/kvstr.h', 'KVS_FN int kvs_find(', 'for ('),
           'HOTSPOT.CFG': ('apps/hotspot/hotspot.c', 'static void cfg_load(void)', 'for (char *l = b;'),
           'BILLYSPT.CFG': ('apps/common/kvstr.h', 'KVS_FN int kvs_find(', 'for ('),         # BillySpot (kvstr.h)
           'WX.CFG': ('apps/common/kvstr.h', 'KVS_FN int kvs_find(', 'for ('),               # WX (work/bfgap, kvstr.h)
           'BILLYSPT.KEY': ('apps/common/kvstr.h', 'KVS_FN int kvs_find(', 'for ('),
           'SAT.CFG': ('apps/common/kvcfg.h', 'static void kv_load(', 'for (const char *l = b;'),
           'FOX.CFG': ('apps/common/kvcfg.h', 'static void kv_load(', 'for (const char *l = b;'),
           'SCOUT.CFG': ('apps/common/kvcfg.h', 'static void kv_load(', 'for (const char *l = b;'),
           'MORSE.CFG': ('apps/common/kvcfg.h', 'static void kv_load(', 'for (const char *l = b;'),
           'SWLIST.CFG': ('apps/common/kvcfg.h', 'static void kv_load(', 'for (const char *l = b;'),
           ('JT4.CFG', 'sub'): ('apps/jt4pi4/digi4.c', 'static void read_cfg(void)', 'for ('),
           ('JT65.CFG', 'sub'): ('apps/jt65/jt65.c', 'static void read_cfg(void)', 'for ('),     # work/jtk
           ('JT9.CFG', 'sub'): ('apps/jt65/jt65.c', 'static void read_cfg(void)', 'for (')}
for _f in ('FT8.CFG', 'FT4.CFG', 'Q65.CFG', 'JT4.CFG', 'JS8.CFG', 'JT65.CFG', 'JT9.CFG'):
    READERS[_f] = ('apps/common/autoseq.h', 'AS_FN int as_cfg_get(', 'for (')


def test_dup_per_reader():
    """which of two lines of one key counts, from each reader's loop (a stop at the hit: the first; else the last)"""
    for what, (path, sig, loop) in READERS.items():
        if isinstance(what, tuple): eq(f'{what[0]} {what[1]} dup (its own reader)', S.key(*what)['dup'], loop_dup(src(path), sig, loop))
        else: eq(f'{what} dup', S.FILES[what]['dup'], loop_dup(src(path), sig, loop))
    others = {k['key'] for f in S.FILES for k in S.FILES[f]['keys'] if k['dup']} - {w[1] for w in READERS if isinstance(w, tuple)}
    eq('keys with their own dup have their own reader here', others, set())
    eq('FREEDV.CFG: the first line only (b[0] == \'m\')', S.FILES['FREEDV.CFG']['dup'],
       'first' if "b[0] == 'm'" in body_of(src('apps/freedv2/freedv2.c'), 'static void cfg_load(void)') else '?')


def test_reader_windows_and_line_ends():
    """a key read by its own reader from fewer bytes than the file's (JT4 sub=: digi4.c b[512]) has that window; every
    other key has none. cr_eol: the reader ends a line at a lone CR too (cfg.c), so keep my settings may edit a file
    with lone CRs (the other readers would not see the lines it sees)"""
    for what, (path, sig, loop) in READERS.items():
        if not isinstance(what, tuple): continue
        f, k = what
        eq(f'{f} {k} window (its reader\'s buffer)', S.key(f, k)['window'], read_limit(body_of(src(path), sig), 'b', 'icap_read'))
    eq('keys with a window have their own reader here', {(f, k['key']) for f in S.FILES for k in S.FILES[f]['keys'] if k['window']},
       {w for w in READERS if isinstance(w, tuple)})
    for f, d in S.FILES.items():
        eq(f'{f} window within the file limit', all(k['window'] is None or k['window'] <= d['limit'] for k in d['keys']), True)
        if f not in READERS: eq(f'{f} cr_eol (no line reader)', d['cr_eol'], False); continue
        path, sig, loop = READERS[f]
        body = body_of(src(path), sig)
        eq(f'{f} cr_eol (the line-end scan of its reader stops at CR)', d['cr_eol'],
           re.search(r"while \(\*e && \*e != '\\n' && \*e != '\\r'\) e\+\+;", body) is not None)


def test_mycall_readers():
    """every app that reads @MYCALL keeps at least mycall's maxlen characters, except BillyBEAST (beast.c mycall[10]:
    bc_call keeps 9), whose cross rule refuses a longer mycall whenever BEAST.CFG is written"""
    mx = S.key('BICAT.CFG', 'mycall')['maxlen']
    for path, decl, keep in (('apps/ft8/ft8.c', r'static char me\[(\d+)\]', r'i < (\d+) && t\[i\] > '),
                             ('apps/jt4pi4/digi4.c', r'static char me\[(\d+)\]', r'i < (\d+) && t\[i\] > '),
                             ('apps/js8_v01/js8.c', r'static char me\[(\d+)\]', r'icap_read\(fd, me, (\d+)\)')):
        if not in_tree(path):
            continue
        c = src(path)
        eq(f'{path} keeps {mx}+ of @MYCALL', int(found(path, re.search(keep, c)).group(1)) >= mx
           and int(found(path, re.search(decl, c)).group(1)) > mx, True)
    for path, buf in (('apps/ft4/ft4.c', 'me'), ('apps/wspr/wspr.c', 'me'), ('apps/q65/q65.c', 'me'), ('apps/js8/js8.c', 'me'),
                      ('apps/autoset/autoset.c', 'me'), ('apps/freedv2/freedv2.c', 'b'), ('apps/bbit/bbit.c', 'call'),
                      ('apps/bbit2/bbit2.c', 'call'), ('apps/hell/hell.c', 'call'), ('apps/sstv/sstv.c', 'call')):
        if not in_tree(path):
            continue
        c = src(path)
        eq(f'{path} reads @MYCALL into {buf} with sizeof',
           re.search(r'(?:vf|icap_read)\((?:"@MYCALL", |fd, )%s, sizeof %s(?: - 1)?\)' % (buf, buf), c) is not None, True)
        n = int(found(f'{path} {buf}[]', re.search(r'\bchar (?:[^;]*?[ ,])?%s\[(\d+)\]' % buf, c)).group(1))
        eq(f'{path} {buf}[{n}] keeps {mx}+', n - 1 >= mx, True)
    if in_tree('apps/freedv/freedv.c'):
        fd = src('apps/freedv/freedv.c')
        eq('apps/freedv/freedv.c reads 12 of @MYCALL into txtext[24]',
           (re.search(r'icap_read\(fd, txtext, (\d+)\)', fd).group(1), re.search(r'char txtext\[(\d+)\]', fd).group(1)),
           ('12', '24'))
    b = src('apps/beast/beast.c')
    n = int(found('beast.c mycall[]', re.search(r'static char mycall\[(\d+)\];', b)).group(1))
    found('bc_call into mycall with sizeof', re.search(r'bc_call\(mycall, sizeof mycall,', b))
    rule = [r for r in S.FILES['BEAST.CFG']['cross'] if r[0] == '' and r[2:4] == ['BICAT.CFG', 'mycall']]
    eq('BEAST.CFG cross rule: mycall at most beast.c mycall[] - 1', [r[4] for r in rule], ['^.{0,%d}$' % (n - 1)])
    eq('the BEAST limit is below the schema\'s (else the rule is not needed)', n - 1 < mx, True)


def test_char_reader_keys():
    """readers that compare characters (LAUNCH, WSPR, SSTV, FreeDV): their key tests and the schema keys, one to one"""
    for f, path, sig in (('LAUNCH.CFG', 'apps/launch/launch.c', 'static void cfg_load(void)'),
                         ('WSPR.CFG', 'apps/wspr/wspr.c', 'static void read_cfg(void)'),
                         ('SSTV.CFG', 'apps/sstv/sstv.c', 'static void cfg_load(void)'),
                         ('FREEDV.CFG', 'apps/freedv2/freedv2.c', 'static void cfg_load(void)')):
        match_char_keys(f, char_keys(body_of(src(path), sig)), list(keys(f)))


def test_bicat_limit():
    eq('BICAT.CFG limit (cfg.c buf, sd_read)', S.FILES['BICAT.CFG']['limit'], read_limit(body_of(src('bicat/runtime/cfg.c'), 'int bicat_cfg_load('), 'buf', 'sd_read'))
    eq('FRNK.CFG limit (CFG, icap_read)', S.FILES['FRNK.CFG']['limit'], read_limit(src('apps/franken2/franken2.c'), 'CFG', 'icap_read'))


# ---------------------------------------------------------------- BICAT.CFG: launch.c SK[] (the on-radio editor) + cfg.c
SK_RE = re.compile(r'\{ "(\w+)", "[^"]*", K_(TEXT|NUM|OPT|APP), (\d+), (\d+), (\d+), (0|"[^"]*"), (0|"[^"]*"), "([^"]*)",')


def test_bicat_drift():
    sk = SK_RE.findall(between(src('apps/launch/launch.c'), 'static const struct sk SK[] = {'))
    sch = keys('BICAT.CFG')
    eq('BICAT.CFG keys (order of SETTINGS)', list(sch), [r[0] for r in sk])
    cfgc = src('bicat/runtime/cfg.c')
    eq('BICAT.CFG keys read by cfg.c', set(sch), set(re.findall(r'eq\(l, "(\w+)=", \d+\)', cfgc)))
    for key, kind, mx, lo, hi, opts, vals, dflt in sk:
        k = sch[key]
        eq(f'{key} default', k['default'], dflt)
        if kind == 'NUM': eq(f'{key} range', (k['min'], k['max']), (int(lo), int(hi)))
        if kind in ('TEXT', 'APP'): eq(f'{key} maxlen', k['maxlen'], int(mx))
        if kind == 'OPT':
            n = len(opts.strip('"').split('|'))
            want = vals.strip('"').split('|') if vals != '0' else [str(i) for i in range(n)]
            eq(f'{key} choices', [c[0] for c in k['choices']], want)
    for key, rng in (('txgain', (1, 100)), ('txmax', (5, 600))):
        m = re.search(r'"%s=".*?if \((\w) >= (\d+) && \1 <= (\d+)\)' % key, cfgc)
        eq(f'{key} range in cfg.c', rng, (int(m.group(2)), int(m.group(3))))
    task = src('bicat/runtime/task.c')
    eq('txmax runtime default', sch['txmax']['default'], re.search(r'c->tx_max_s = (\d+);', task).group(1))
    eq('txgain runtime default (Q15 32767 = 100 %)', sch['txgain']['default'] + ':32767',
       '100:' + re.search(r'c->tx_gain = (\d+);', task).group(1))
    eq('mycall reader buffer (D.call[12]: 11)', sch['mycall']['maxlen'] <= 11, True)
    eq('locator reader buffer (D.loc[8]: 7)', sch['locator']['maxlen'] <= 7, True)
    digi = src('bicat/runtime/digi.c')
    assert re.search(r'char\s+call\[12\], loc\[8\];', digi), 'digi.c D.call / D.loc sizes changed: check mycall / locator maxlen'
    # the values cfg.c itself takes (the editor's lists can differ from the reader's)
    rate = found('rate= values', re.search(r'"rate=".*?if \(([^)]*)\) c->rate_req', cfgc))
    eq('rate values (cfg.c)', [c[0] for c in sch['rate']['choices']], re.findall(r'r == (\d+)', rate.group(1)))
    for key, var in (('rxwide', 'w'), ('uistyle', 'u')):
        hi = int(found(f'{key}= clamp', re.search(r'"%s=".*?%s <= (\d+) \? %s : 0' % (key, var, var), cfgc)).group(1))
        eq(f'{key} values (cfg.c: {var} <= {hi}, else 0)', [c[0] for c in sch[key]['choices']], [str(i) for i in range(hi + 1)])
    eq('region values (cfg.c: us, eu, else jp)', [c[0] for c in sch['region']['choices']],
       ['jp'] + re.findall(r'eq\(l \+ 7, "(\w+)", 2\)', found('region=', re.search(r'"region=".*?c->region_st', cfgc, re.S)).group(0)))
    eq('run: what cfg.c keeps (15, up to a space) holds the 8.3 name the loader opens', sch['run']['maxlen'],
       min(int(found('run= copy', re.search(r'"run=".*?i < (\d+)', cfgc, re.S)).group(1)),
           int(found('bicat_appent name', re.search(r'struct bicat_appent \{ char name\[(\d+)\]', src('bicat/sdk/bicat.h'))).group(1)) - 1))
    eq('run: an 8.3 .APP name (the loader opens Apps\\<name>)', (re.search(sch['run']['pattern'], 'FT8.APP') is not None,
       re.search(sch['run']['pattern'], 'FT8.APP X') is None, re.search(sch['run']['pattern'], 'ft8.app') is None), (True, True, True))
    for key in ('locator', 'run'):
        eq(f'{key} stops at a space in the reader: the pattern has none', re.search(sch[key]['pattern'], 'EM73 A') is None, True)


def test_region_firmware():
    import glob
    jp = sorted(os.path.basename(os.path.dirname(h)) for h in glob.glob(os.path.join(REPO, 'bicat/bind/*/icom_addr.h'))
                if '#define ICOM_FW_JAPAN' in open(h).read())
    eq('region: read only by the firmware builds with ICOM_FW_JAPAN', keys('BICAT.CFG')['region']['fw'], jp)
    eq('cfg.c reads region= only under ICOM_FW_JAPAN', bool(re.search(r'#ifdef ICOM_FW_JAPAN[^#]*"region="', src('bicat/runtime/cfg.c'))), True)


def test_launch_firmware_rows():
    """a key only some firmware reads (schema fw=) is a row only that firmware's SETTINGS shows (launch.c sk.fw FW_J):
    E140 / E141 do not read region=, so their screen must not show "Band plan Japan" (manual screenshots 2026-12-22)"""
    c = src('apps/launch/launch.c')
    rows = re.split(r'\n    \{ ', between(c, 'static const struct sk SK[] = {'))       # one chunk per SK[] row
    fwj = {re.match(r'"(\w+)"', r).group(1) for r in rows if re.search(r', FW_J \},?\s*(/\*.*)?$', r.strip(), re.S)}
    want = {k for k, v in keys('BICAT.CFG').items() if v.get('fw')}
    eq('BICAT.CFG keys with fw= in the schema: rows marked FW_J in launch.c SK[]', fwj, want)
    for k in want:
        eq(f'{k}: fw is the Japanese firmware (FW_J = BICAT_CAPF_FW_JP)', all(f.startswith('J') for f in keys('BICAT.CFG')[k]['fw']), True)
    found('launch.c rows_init: FW_J rows need BICAT_CAPF_FW_JP', re.search(r'BICAT_F_RUNTIME.*BICAT_CAPF_FW_JP', body_of(c, 'static void rows_init(void)'), re.S))
    found('launch.c cfg_build: SAVE adds no key of a row not shown', re.search(r'!done\[i\] && !row_off\(i\)', c))


# ---------------------------------------------------------------- LAUNCH.CFG: launch.c cfg_load / cfg_save
def test_launch_drift():
    c = src('apps/launch/launch.c')
    eq('LAUNCH.CFG values written by cfg_save', sorted(c[0] for c in keys('LAUNCH.CFG')['sort']['choices']),
       sorted(re.findall(r'"sort=(\w+)\\r\\n"', c)))
    assert re.search(r'static int [^;]*\bsort_date;', c), 'sort_date no longer starts at 0 (name)'
    eq('sort default', keys('LAUNCH.CFG')['sort']['default'], 'name')
    eq('LAUNCH.CFG limit (char b[64])', S.FILES['LAUNCH.CFG']['limit'] + 1, int(re.search(r'char b\[(\d+)\]; int fd = icap_open\("LAUNCH.CFG"', c).group(1)))


# ---------------------------------------------------------------- FRNK.CFG: franken2.c FLD / KEY, the c_* fields, cfg_load
def test_frnk_drift():
    c = src('apps/franken2/franken2.c')
    keytab = [x if x != '0' else None for x in re.findall(r'"(\w+)"|\b(0)\b', between(c, 'static const char *const KEY[NFLD] = {'))
              for x in [x[0] or x[1]]]
    fld = re.findall(r'\{ "[^"]*", (\w+), (\d+), BICAT_FK_(\w+), 0, (0|"[^"]*") \}', between(c, 'static struct bicat_field FLD[] = {'))
    eq('FLD rows = KEY entries', len(fld), len(keytab))
    init = {m[0]: (int(m[1]), m[2]) for m in re.findall(r'\b(c_\w+)\[(\d+)\](?: = "([^"]*)")?', between(c, 'static char c_call', ';'))}
    init['c_call'] = (11, 'N0CALL')                                            # the declaration's first name (cut by between)
    sch = keys('FRNK.CFG')
    form = [k for k in keytab if k]
    fileonly = re.findall(r'if \(seq\(k, "(\w+)"\)\)', between(c, 'static void cfg_load(void)', '\n}\n'))
    eq('FRNK.CFG keys (form, then file only)', list(sch), form + fileonly)
    for key, (var, mx, kind, opts) in zip(keytab, fld):
        if not key: continue
        k = sch[key]
        size, dflt = init[var]
        eq(f'{key} default', k['default'], dflt or '')
        eq(f'{key} field size', size, int(mx) + 1)
        if kind == 'OPT': eq(f'{key} choices', [x[0] for x in k['choices']], [str(i) for i in range(len(opts.strip('"').split('|')))])
        elif key == 'slot': eq('slot choices', [x[0] for x in k['choices']], ['1', '2'])
        else: eq(f'{key} maxlen', k['maxlen'], int(mx))
    eq('modes default', sch['modes']['default'], init['c_modes'][1])
    eq('txtest default', sch['txtest']['default'], init['c_txtest'][1])
    eq('bench default', sch['bench']['default'], init['c_bench'][1])
    m = re.search(r'txlevel = \(int\)atou\(v\); if \(txlevel < (\d+)\) txlevel = \d+; if \(txlevel > (\d+)\)', c)
    eq('txlevel range', (sch['txlevel']['min'], sch['txlevel']['max']), (int(m.group(1)), int(m.group(2))))
    eq('txlevel default', sch['txlevel']['default'], re.search(r'static int txlevel = (\d+)', c).group(1))
    m = re.search(r'p->src == 0 \|\| p->src > (\d+)u \|\| p->dst > (\d+)u', c)
    eq('nxdnid range (TX guard)', (sch['nxdnid']['min'], sch['nxdnid']['max']), (1, int(m.group(1))))
    eq('nxdntg max (TX guard)', sch['nxdntg']['max'], int(m.group(2)))
    eq('dmrid placeholder refused (TX guard)', '1234567' in sch['dmrid']['refuse'] and 'seq(c_dmrid, "1234567")' in c, True)
    eq('call placeholder refused (TX guard)', 'N0CALL' in sch['call']['refuse'] and 'seq(c_call, "N0CALL")' in c, True)
    load = between(c, 'static void cfg_load(void)', '\n}\n')
    eq('dmradj / txinv defaults (cfg_load resets both)', (sch['dmradj']['default'], sch['txinv']['default']),
       re.search(r'dmradj = (\d+); txlevel = \d+; txinv = (\d+);', load).groups())
    eq('txinv: 1 inverts (v[0] == \'1\')', [x[0] for x in sch['txinv']['choices']], ['0', '1'] if 'txinv = v[0] == \'1\'' in load else [])
    w = int(re.search(r'slot == bs_slot \? (\d+)u : \d+u\) - 20u - \(uint32_t\)dmradj', c).group(1))
    eq('dmradj range (no more than the same-slot offset either way)', (sch['dmradj']['min'], sch['dmradj']['max']), (-w, w))
    apply = body_of(c, 'static void cfg_apply(void)')
    sets = list(re.finditer(r'RX\.enabled = ([^;]*);', apply))
    # the last assignment maps the raw mask, and nothing turned m = 0 into all before it: 0 = no receiver
    zero_off = len(sets) > 1 and 'm ?' not in sets[-1].group(1) and not re.search(r'\bm = ', apply[sets[0].end():sets[-1].start()])
    eq('modes range (0 = all is overwritten from the raw mask: 0 runs no receiver, so 1 and up)',
       (sch['modes']['min'], sch['modes']['max']), (1 if zero_off else 0, int(found('m & 31u', re.search(r'm \? m & (\d+)u', c)).group(1))))
    eq('modes help names the 0 bug and does not offer 0 = all', ('franken2.c' in sch['modes']['help'], '0 = all' in sch['modes']['help']),
       (zero_off, False))
    eq('can range (& 15)', (sch['can']['min'], sch['can']['max']), (0, int(re.search(r'\(int\)atou\(c_can\) & (\d+)', c).group(1))))
    eq('FRNK.CFG limit (CFG[1280], on the stack of cfg_load / cfg_save since 2026-12-24)', S.FILES['FRNK.CFG']['limit'] + 1,
       int(re.search(r'\bchar CFG\[(\d+)\]', c).group(1)))
    eq('rxpol choices (cfg_load: 1 normal, 2 inverted, else infer)', [x[0] for x in sch['rxpol']['choices']],
       ['0', '1', '2'] if "rxpol = v[0] == '1' ? 1 : v[0] == '2' ? -1 : 0" in load else [])
    eq('rxpol default (cfg_load resets it)', sch['rxpol']['default'], re.search(r'txinv = \d+; rxpol = (\d+);', load).group(1))


# ---------------------------------------------------------------- BEAST.CFG: beast.c SKEY, cfg_load, cfg_set, the C / ISC / SBC defaults
def c_struct(decl):
    """field names of a C struct body, in order ("char sym[3], comment[44]; int a, b;" -> sizes too)"""
    out = []
    for part in decl.split(';'):
        part = part.strip()
        if not part: continue
        names = re.sub(r'^(?:unsigned |signed )?\w+\s+', '', part)
        for n in names.split(','):
            m = re.match(r'\s*(\w+)(?:\[(\d+)\])?', n)
            out.append((m.group(1), int(m.group(2)) if m.group(2) else None))
    return out


def c_values(init):
    """the top-level values of a C initializer list"""
    vals, cur, q = [], '', False
    for ch in init:
        if ch == '"': q = not q
        if ch == ',' and not q: vals.append(cur.strip()); cur = ''
        else: cur += ch
    if cur.strip(): vals.append(cur.strip())
    return [v.strip('"') for v in vals]


def test_beast_drift():
    c = src('apps/beast/beast.c')
    skey = c_strings(between(c, 'static const char *const SKEY[NSK] = {'))
    nsk = int(re.search(r'#define NSK (\d+)', c).group(1))
    eq('NSK = SKEY entries', nsk, len(skey))
    eq('SHELP entries', len(c_strings(between(c, 'static const char *const SHELP[NSK] = {'))), nsk)
    load = re.findall(r'\b(?:bc_)?kv\(b, n, "(\w+)"', between(c, 'static void cfg_load(void)', '\n}\n'))
    sch = keys('BEAST.CFG')
    eq('BEAST.CFG keys (SETTINGS order first)', list(sch)[:nsk], skey)
    extra = re.findall(r'"(?:\\r\\n)?(\w+)="', between(c, 'static char *cfg_extra(char *q) {', '\n'))
    eq('then the cfg_extra keys in its order, then the rest cfg_load reads', list(sch)[nsk:],
       extra + [k for k in load if k not in skey and k not in extra])
    m = re.search(r'static struct \{([^{}]*)\} C =\s*\{(.*?)\};', c, re.S)
    fields, vals = c_struct(m.group(1)), c_values(m.group(2))
    C = {f[0]: (f[1], v) for f, v in zip(fields, vals)}
    m = re.search(r'static struct \{([^{}]*)\} ISC = \{(.*?)\};', c, re.S)
    ISC = {f[0]: (f[1], v) for f, v in zip(c_struct(m.group(1)), c_values(m.group(2)))}
    tx = src('apps/beast/aprs_tx.h')
    SBF = [f[0] for f in c_struct(re.search(r'struct sb_cfg \{(.*?)\};', tx).group(1))]
    SB = dict(zip(SBF, [v.rstrip('f').split('.')[0] for v in c_values(re.search(r'struct sb_cfg c = \{(.*?)\};', tx).group(1))]))
    field = {'symbol': ('C', 'sym'), 'freq': ('C', 'freqs'), 'is': ('ISC', 'on'), 'isserver': ('ISC', 'server'),
             'passcode': ('ISC', 'pass'), 'isrange': ('ISC', 'range'), 'igate': ('ISC', 'igate'), 'igtx': ('ISC', 'igtx'),
             'sbfast': ('SB', 'fast_kmh'), 'sbslow': ('SB', 'slow_kmh'), 'sbfrate': ('SB', 'fast_s'), 'sbsrate': ('SB', 'slow_s'),
             'sbturn': ('SB', 'turn_min_deg'), 'sbslope': ('SB', 'turn_slope'), 'sbttime': ('SB', 'turn_time_s')}
    for key, k in sch.items():
        where, name = field.get(key, ('C', key))
        if where == 'C' and name not in C: continue                             # voice, hidden map keys: below
        size, dflt = (C if where == 'C' else ISC)[name] if where != 'SB' else (None, SB[name])
        if key == 'home': dflt = ''                                             # C.home 0 = no position = empty
        eq(f'{key} default', k['default'], dflt)
        if size and k['type'] not in ('hostport', 'digits'): eq(f'{key} maxlen (buffer {size})', k['maxlen'], size - 1 if key not in ('symbol', 'objsym') else 2)
    eq('isserver maxlen (n >= sizeof ISC.server refused)', sch['isserver']['maxlen'], ISC['server'][0] - 1)
    # cfg_set: every case of the SETTINGS keys, each in one of the forms below; a case in no known form fails
    body = between(c, 'static int cfg_set(int i, const char *v)', '\n}\n')
    body = body[found('switch (i) {', re.search(r'switch \(i\) \{', body)).end():]
    labels = list(re.finditer(r'((?:case \d+: ?)+)', body))
    seen = []
    size = lambda expr: (C if expr.startswith('C.') else ISC)[expr.split('.')[1]][0]
    for n, m in enumerate(labels):
        cases = [int(x) for x in re.findall(r'\d+', m.group(1))]
        code = re.sub(r'/\*.*?\*/', '', body[m.end():labels[n + 1].start() if n + 1 < len(labels) else len(body)], flags=re.S).strip()
        seen += cases
        ks = [sch[skey[i]] for i in cases]
        r = re.match(r'(\{ )?if \((n && \()?!num \|\| x < (\d+)(?: \|\| x > (\d+))?\)?\) return -1;', code)
        if r:                                                                    # numbers: LO [HI]; "n && (": blank allowed
            lo, hi = int(r.group(3)), r.group(4)
            for k in ks:
                if k['type'] in ('bool', 'choice'): eq(f'{k["key"]} values', [x[0] for x in k['choices']], [str(x) for x in range(lo, int(hi) + 1)])
                else:
                    eq(f'{k["key"]} min', k['min'], lo)
                    if hi: eq(f'{k["key"]} max', k['max'], int(hi))
                eq(f'{k["key"]} blank allowed (n && ...)', k['blank'], bool(r.group(2)))
            continue
        r = re.match(r'if \(!num \|\| x < SBR\[i - (\d+)\]\[0\] \|\| x > SBR\[i - \1\]\[1\]\) return -1;', code)
        if r:                                                                    # SmartBeaconing: SBR rows from key 29
            sbr = re.findall(r'\{ (\d+), (\d+) \}', between(c, 'static const uint16_t SBR[7][2] = {'))
            eq('SBR rows = SmartBeaconing cases', (cases, len(sbr)), (list(range(int(r.group(1)), int(r.group(1)) + len(sbr))), len(cases)))
            for i, (lo, hi) in zip(cases, sbr): eq(f'{skey[i]} range (SBR)', (sch[skey[i]]['min'], sch[skey[i]]['max']), (int(lo), int(hi)))
            continue
        r = re.match(r'if \(n != 2\) return -1; C\.(\w+)\[0\] = v\[0\]; C\.\1\[1\] = v\[1\]; return 0;$', code)
        if r:                                                                    # symbol / objsym: two characters
            for k in ks: eq(f'{k["key"]} length (n != 2 refused)', (k['minlen'], k['maxlen'], k['blank']), (2, 2, False))
            continue
        r = re.match(r'(if \(!n\) return -1; )?scpy\((C\.\w+), v, sizeof \2\); return 0;$', code)
        if r:                                                                    # text: the buffer; "!n": not empty
            for k in ks: eq(f'{k["key"]} text (sizeof {r.group(2)}, empty {"refused" if r.group(1) else "allowed"})',
                            (k['maxlen'], k['minlen'] > 0, k['blank']), (size(r.group(2)) - 1, bool(r.group(1)), not r.group(1)))
            continue
        r = re.match(r"for \(int k = 0; k < n; k\+\+\) \{ char c = v\[k\]; if \(!\(([^;]*)\)\) return -1; \}\s*scpy\((C\.\w+), v, sizeof \2\); return 0;$", code)
        if r:                                                                    # path: the characters it takes
            ok = {chr(x) for x in range(32, 127) if eval(re.sub(r"'(.)'", lambda q: str(ord(q.group(1))), r.group(1))
                                                         .replace('&&', 'and').replace('||', 'or'), {'c': x})}
            for k in ks:
                eq(f'{k["key"]} characters (cfg_set; cfg_load takes the line raw)', {chr(x) for x in range(32, 127) if re.search(k['pattern'], chr(x))}, ok)
                eq(f'{k["key"]} maxlen (sizeof {r.group(2)})', k['maxlen'], size(r.group(2)) - 1)
            continue
        r = re.match(r"for \(int k = 0; k < n; k\+\+\) if \(!\(\(v\[k\] >= '0' && v\[k\] <= '9'\) \|\| v\[k\] == '\.' \|\| v\[k\] == ','\)\) return -1;\s*if \(!n\) return -1; scpy\((C\.\w+), v, sizeof \1\);", code)
        if r:                                                                    # freq: digits . , and not empty
            for k in ks: eq(f'{k["key"]} freqlist (sizeof {r.group(1)}, not empty)', (k['type'], k['maxlen'], k['blank']), ('freqlist', size(r.group(1)) - 1, False))
            continue
        r = re.match(r'\{ if \(!n\) \{ C\.home = 0; return 0; \}.*a < -(\d+) \|\| a > \1 \|\| b < -(\d+) \|\| b > \2\)', code, re.S)
        if r:                                                                    # home: lat,lon in 1e-6 degrees, blank = none
            for k in ks: eq(f'{k["key"]} latlon, blank = none', (k['type'], k['blank'], int(r.group(1)), int(r.group(2))), ('latlon', True, 90000000, 180000000))
            continue
        r = re.match(r"\{ int c = 0; for \(int k = 0; k < n; k\+\+\) if \(v\[k\] == ':'\) c\+\+; if \(!n \|\| c > 1 \|\| n >= \(int\)sizeof (ISC\.\w+)\) return -1;", code)
        if r:                                                                    # isserver: host:port, shorter than the buffer
            for k in ks: eq(f'{k["key"]} hostport (n >= sizeof {r.group(1)} refused)', (k['type'], k['maxlen'], k['blank']), ('hostport', size(r.group(1)) - 1, False))
            continue
        r = re.match(r"if \(n > (\d+) \|\| \(n && \(!num \|\| v\[0\] == '-'\)\)\) return -1; scpy\((ISC\.\w+), v, sizeof \2\);", code)
        if r:                                                                    # passcode: up to N digits, blank = receive only
            for k in ks: eq(f'{k["key"]} digits (n > {r.group(1)} refused)', (k['type'], k['maxlen'], k['blank']), ('digits', int(r.group(1)), True))
            continue
        raise AssertionError(f'beast.c cfg_set case {cases}: a form this test does not parse: {code[:100]}')
    eq('cfg_set cases: every SETTINGS key exactly once', sorted(seen), list(range(nsk)))
    # what cfg_load reads of each key: "bc_kv(b, n, "comment", C.comment, sizeof C.comment)" (keys 0-10 and the hidden
    # ones, no check), cfg_load2 the rest through v[] and cfg_set
    lb = body_of(c, 'static void cfg_load(void)')
    vsz = int(found('cfg_load v[]', re.search(r'char v\[(\d+)\];', lb)).group(1))
    for key, dst, sz in re.findall(r'bc_kv\(b, n, "(\w+)", ([\w.]+), (sizeof [\w.]+|\d+)\)', lb):
        n = int(sz) if sz.isdigit() else vsz if sz == 'sizeof v' else size(sz.split()[1])
        k = sch[key]
        if dst.startswith('C.') and k['type'] == 'text': eq(f'{key} maxlen (cfg_load reads {n - 1} into {dst})', k['maxlen'], n - 1)
        elif key in ('symbol', 'objsym'): eq(f'{key} (cfg_load reads {n - 1}, takes v[0] v[1])', n - 1 >= 2, True)
        else: eq(f'{key} fits what cfg_load reads ({n - 1})', len(P_longest(k)) <= n - 1, True)
    l2 = found('cfg_load2', re.search(r'static void cfg_load2\(const char \*b, int n\) \{ char v\[(\d+)\]; for \(int i = (\d+); i < NSK; i\+\+\) if \(bc_kv\(b, n, SKEY\[i\], v, sizeof v\)\) cfg_set\(i, v\); \}', c))
    for key in skey[int(l2.group(2)):]:
        eq(f'{key} fits cfg_load2 v[{l2.group(1)}]', len(P_longest(sch[key])) <= int(l2.group(1)) - 1, True)
    # the keys only cfg_load reads
    load_body = between(c, 'static void cfg_load(void)', '\n}\n')
    eq('voice default', sch['voice']['default'], '0' if re.search(r'static int voice_on;', c) else '?')
    eq('maplayer values', [x[0] for x in sch['maplayer']['choices']], [str(i) for i in range(int(re.search(r'l >= 0 && l < (\d+)', load_body).group(1)))])
    eq('roads values (& 3)', [x[0] for x in sch['roads']['choices']], ['0', '1', '2', '3'] if '& 3' in load_body else [])
    eq('symbols values', [x[0] for x in sch['symbols']['choices']], [str(i) for i in range(int(re.search(r'k >= 0 && k <= (\d+)', load_body).group(1)) + 1)])
    eq('trail values', [x[0] for x in sch['trail']['choices']], re.findall(r'h == (\d+)', load_body))
    st = re.search(r'static int cfg_ml = -1, cfg_rd = -1, cfg_ms, trail_h = (\d+), sym_set = (\d+);', c)
    eq('trail / symbols defaults', (sch['trail']['default'], sch['symbols']['default']), st.groups())
    eq('maplayer / roads defaults (MP = { 0, ...}: layer 0; roads field not set: 0)', (sch['maplayer']['default'], sch['roads']['default']), ('0', '0'))
    eq('ssid default (ssid_v = -1: blank)', sch['ssid']['default'], '' if 'static int ssid_v = -1;' in c else '?')
    eq('ssid digits (as many as its max)', sch['ssid']['maxlen'], len(str(sch['ssid']['max'])))
    eq('mapms default (static int ... cfg_ms, no initialiser)', sch['mapms']['default'], '0' if st else '?')
    eq('interval: below 60 becomes 60 at load', sch['interval']['min'], int(re.search(r'C.interval = atoi_\(v\) < (\d+)', load_body).group(1)))
    eq('BEAST.CFG limit (cfg_load reads 1023)', S.FILES['BEAST.CFG']['limit'], int(re.search(r'icap_read\(fd, b, (\w+)\)', load_body).group(1).replace('BC_MAX', '1023')))

# Bounds the C does not state. The C reads any number that fits its field (FRNK: 8 or 5 digits) or has no
# upper clamp, so the wizard's bound is the protocol's or a sane one. Each row is checked so a change to one of
# these values has to change this table too, with its reason, in the same commit.
SCHEMA_ONLY = {
    ('FRNK.CFG', 'dmrid', 'min'): (1, 'DMR ID 0 is no radio; RadioID.net issues 1 and up'),
    # BillySpot (work/billyspot): bounds its reader leaves to the network (the C takes any digits)
    ('BILLYSPT.CFG', 'p25id', 'min'): (1, 'P25 unit ID 0 is no radio'),
    ('BILLYSPT.CFG', 'p25id', 'max'): (16777215, 'a P25 unit ID is 24 bits'),
    ('BILLYSPT.CFG', 'dmr_tg', 'min'): (1, 'talk group 0 is none (leave it empty)'),
    ('BILLYSPT.CFG', 'dmr_tg', 'max'): (16777215, 'a DMR address is 24 bits'),
    ('FRNK.CFG', 'dmrid', 'max'): (16776415, 'the highest individual DMR ID (ETSI TS 102 361-2; above it are reserved)'),
    ('FRNK.CFG', 'tg', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'tg', 'max'): (16777215, 'a DMR address is 24 bits'),
    ('FRNK.CFG', 'dmrcc', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'dmrcc', 'max'): (15, 'a DMR colour code is 4 bits'),
    ('FRNK.CFG', 'dgid', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'dgid', 'max'): (99, 'YSF DG-ID is 00 to 99'),
    ('FRNK.CFG', 'p25id', 'min'): (1, 'P25 unit ID 0 is no radio'),
    ('FRNK.CFG', 'p25id', 'max'): (16777215, 'a P25 unit ID is 24 bits'),
    ('FRNK.CFG', 'p25tg', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'p25tg', 'max'): (65535, 'a P25 talkgroup is 16 bits'),
    ('FRNK.CFG', 'nxdntg', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'ran', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'ran', 'max'): (63, 'an NXDN RAN is 6 bits'),
    ('FRNK.CFG', 'rxcc', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'rxcc', 'max'): (15, 'a DMR colour code is 4 bits'),
    ('FRNK.CFG', 'rxdg', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'rxdg', 'max'): (99, 'YSF DG-ID is 00 to 99'),
    ('FRNK.CFG', 'rxran', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'rxran', 'max'): (63, 'an NXDN RAN is 6 bits'),
    ('FRNK.CFG', 'rxcan', 'min'): (0, 'the field takes digits only'),
    ('FRNK.CFG', 'rxcan', 'max'): (15, 'an M17 CAN is 4 bits'),
    ('BEAST.CFG', 'interval', 'max'): (86400, 'cfg_set has no upper bound; one beacon a day is the slowest that makes sense'),
    ('BEAST.CFG', 'home', 'maxlen'): (22, 'cfg_load2 reads 47; 22 holds -dd.dddddd,-ddd.dddddd with a spare'),
    ('MAIL.KEY', 'password', 'maxlen'): (64, 'mail.c reads 79 bytes: password= + 64 + CR LF fit; Winlink passwords are shorter'),
    ('MAIL.KEY', 'password', 'default'): ('', 'no file or an empty value: no Winlink (mail.c has no default password)'),
}


def test_schema_only_bounds():
    for (f, k, fld), (v, why) in SCHEMA_ONLY.items():
        eq(f'{f} {k} {fld} (not in the C: {why})', S.key(f, k)[fld], v)


# ---------------------------------------------------------------- automation: autoseq.h AS_KEYS / as_cfg_default, AUTOSET's SK[]
def struct_offsets(body):
    """offset of every field of a packed-by-nature struct of uint8_t / uint16_t / char[] members"""
    off, out = 0, {}
    for part in re.sub(r'/\*.*?\*/', '', body, flags=re.S).split(';'):
        part = part.strip()
        if not part: continue
        t, names = part.split(None, 1)
        w = {'uint8_t': 1, 'uint16_t': 2, 'char': 1}[t]
        for n in names.split(','):
            m = re.match(r'\s*(\w+)(?:\[(\d+)\])?', n)
            if w == 2 and off % 2: off += 1
            out[m.group(1)] = (off, int(m.group(2)) if m.group(2) else None)
            off += w * (int(m.group(2)) if m.group(2) else 1)
    return out


def c_defaults(body, enums):
    """'c->a = c->b = 1; c->x = AS_COOL_10;' -> {a: 1, b: 1, x: 1}"""
    out = {}
    for st in body.split(';'):
        names = re.findall(r'c->(\w+)\s*=', st)
        m = re.search(r'=\s*(\w+)\s*$', st.strip())
        if names and m: out.update({n: int(enums.get(m.group(1), m.group(1))) for n in names})
    return out


AUTO_FILES = ['FT8.CFG', 'FT4.CFG', 'Q65.CFG', 'JT4.CFG', 'JS8.CFG', 'JT65.CFG', 'JT9.CFG']
APP_SRC = {'FT8.CFG': 'apps/ft8/ft8.c', 'FT4.CFG': 'apps/ft4/ft4.c', 'Q65.CFG': 'apps/q65/q65.c',
           'JT4.CFG': 'apps/jt4pi4/digi4.c', 'JS8.CFG': 'apps/js8/js8.c', 'JT65.CFG': 'apps/jt65/jt65.c', 'JT9.CFG': 'apps/jt65/jt65.c'}
PROTO = {'FT8.CFG': 'ft', 'FT4.CFG': 'ft', 'Q65.CFG': 'ft', 'JT4.CFG': 'jt4', 'JS8.CFG': 'js8', 'JT65.CFG': 'jt4', 'JT9.CFG': 'jt4'}


def own_keys(f):
    """the keys an automation app reads itself, from its source: as_cfg_get(.., "key", ..) calls, and JT4's read_cfg"""
    c = src(APP_SRC[f])
    got = re.findall(r'as_cfg_get\(\w+, "(\w+)"', c)
    if 'static void read_cfg(void)' in c and ('JT4.CFG' in body_of(c, 'static void read_cfg(void)')
                                              or 'icap_open(CFGF' in body_of(c, 'static void read_cfg(void)')):   # jt65.c: NAME ".CFG"
        pats = char_keys(body_of(c, 'static void read_cfg(void)'))
        got += [p for p in pats if '?' not in p] + [k for k in keys(f) for p in pats if '?' in p and len(p) == len(k)
                                                    and all(a in ('?', b) for a, b in zip(p, k))]
    return got


def test_automation_drift():
    a = src('apps/common/autoseq.h')
    enums = {m[0]: m[1] for m in re.findall(r'\b(AS_\w+) = (\d+)', a)}
    enums.update({m[0]: m[1] for m in re.findall(r'#define (AS_\w+) (\d+)', a)})
    layout = struct_offsets(between(a, 'struct as_cfg {'))
    byoff = {off: name for name, (off, n) in layout.items()}
    dflt = c_defaults(between(a, 'AS_FN void as_cfg_default(struct as_cfg *c)\n{', '\n}'), enums)
    rows = re.findall(r'\{ "(\w+)", (\d+), (\d), (\d+), (\w+) \}', between(a, 'AS_KEYS[AS_NKEYS] = {'))
    eq('AS_NKEYS', len(rows), int(re.search(r'#define AS_NKEYS (\d+)', a).group(1)))
    texts = {m[0]: m[1] for m in re.findall(r'as_cfg_get\(t, "(\w+)", c->(\w+), sizeof c->\w+\)', a)}
    aset = src('apps/autoset/autoset.c')
    form = re.findall(r'\{ "(\w+)", "[^"]*", BICAT_FK_(\w+), (\d+),', between(aset, 'static const struct sk SK[] = {'))
    formmax = {k: int(mx) for k, kind, mx in form if kind == 'TEXT'}
    slmax = int(re.search(r'#define SL_MAX (\d+)', src('apps/common/autoslot.h')).group(1))
    slotbuf = int(re.search(r'char k\[6\] = \{[^}]*\}, v\[(\d+)\]', a).group(1))
    for f in AUTO_FILES:
        sch = keys(f)
        own = own_keys(f)
        eq(f'{f} own keys (read by {APP_SRC[f]}), then AUTOSET\'s form order', (sorted(list(sch)[:len(own)]), list(sch)[len(own):]),
           (sorted(own), [k for k, kind, mx in form]))
        for k, off, w, lo, hi in rows:
            lo, hi = int(lo), int(enums.get(hi, hi))
            field = byoff[int(off)]
            x = sch[k]
            if x['type'] == 'int': eq(f'{f} {k} range', (x['min'], x['max']), (lo, hi))
            else: eq(f'{f} {k} values', [c[0] for c in x['choices']], [str(i) for i in range(lo, hi + 1)])
            eq(f'{f} {k} default (as_cfg_default {field})', x['default'], str(dflt.get(field, 0)))
            eq(f'{f} {k} field width', layout[field][1] is None and (2 if field in ('dx_km', 'hz_lo', 'hz_hi') else 1), int(w))
        for k, field in texts.items():
            eq(f'{f} {k} maxlen (min of c->{field}, AUTOSET form)', sch[k]['maxlen'], min(layout[field][1] - 1, formmax[k]))
        zero = 'for (unsigned i = 0; i < sizeof *c; i++) ((char *)c)[i] = 0;' in a
        for k, field in texts.items():
            eq(f'{f} {k} default (as_cfg_default zeroes c->{field})', sch[k]['default'], '' if zero else '?')
        for n in range(1, 9):
            eq(f'{f} slot{n} default (no slot line: empty)', sch[f'slot{n}']['default'], '')
            eq(f'{f} slot{n} rule (autoslot.h sl_check for {PROTO[f]})', {x: sch[f'slot{n}'][x] for x in ('maxlen', 'pattern', 'upper')},
               slot_rule(PROTO[f], min(slmax, slotbuf - 1)))
        cqm, endt = (int(x) for x in found('cqm[] / endt[]', re.search(r'char cqm\[(\d+)\], endt\[(\d+)\]', a)).groups())
        h, ml = sch['slot1']['help'], sch['slot1']['maxlen']
        words = {'ft': [4, 3], 'jt4': [0], 'js8': [len(x) - 3 for x in js8_cq()]}[PROTO[f]]
        eq(f'{f} the CQ word fits cqm[{cqm}] (as__slots copies it there)', max(words) <= cqm - 1, True)
        eq(f'{f} a slot longer than endt[{endt}] keeps says so in the help', ml <= endt - 1 or f'only the first {endt - 1} characters' in h, True)
        eq(f'{f} hzlo/hzhi rule (as_cfg_parse_raw)', S.FILES[f]['rules'],
           [['hzlo', 'hzhi', int(re.search(r'c->hz_hi < c->hz_lo \+ (\d+)', a).group(1))]])
    for f, app in (('FT8.CFG', 'apps/ft8/ft8.c'), ('FT4.CFG', 'apps/ft4/ft4.c'), ('Q65.CFG', 'apps/q65/q65.c'),
                   ('JT4.CFG', 'apps/jt4pi4/digi4.c'), ('JS8.CFG', 'apps/js8/js8.c'), ('JT65.CFG', 'apps/jt65/jt65.c'),
                   ('JT9.CFG', 'apps/jt65/jt65.c')):
        c = src(app)
        m = re.search(r'char cb\[(\d+)\]; struct as_cfg c; as_cfg_load\(&c, "' + f, c) or \
            re.search(r'char cb\[(\d+)\]; struct as_cfg c; as_cfg_load\(&c, CFGF', c) or \
            re.search(r'static char cfgt\[(\d+)\];', c)
        eq(f'{f} limit (the app\'s buffer - 1)', S.FILES[f]['limit'], int(m.group(1)) - 1)
        eq(f'{f} first line of a key counts (as_cfg_get)', S.FILES[f]['dup'], 'first')


def slot_chars(proto):
    """the characters a slot may hold, from the C: FT ftx_pack.h FTX_C42, JT4 jt4_msg.h jt4_txt, JS8 the JS8_HUFF codes
    and the @ sl_check lets through"""
    if proto == 'ft': return c_strings(found('FTX_C42', re.search(r'FTX_C42\[\] = ("[^"]*");', src('apps/common/ftx_pack.h'))).group(1))[0]
    if proto == 'jt4': return c_strings(found('jt4_txt', re.search(r'jt4_txt\[\] = ("[^"]*");', src('apps/common/jt4_msg.h'))).group(1))[0]
    huff = re.findall(r"\{ '(.)', \d+, 0x[0-9a-f]+ \}", between(src('apps/common/js8_proto.h'), 'JS8_HUFF[] = {'))
    at = "t[i] != ' ' && t[i] != '@' && !js8_huff_of(t[i])" in src('apps/common/autoslot.h')
    return ''.join(huff) + ('@' if at else '')


def js8_cq():
    """the JS8 CQ forms of the own-code build (JS8_CQ_F* are 0 without -DJS8_CQ_GPLTABLE)"""
    pr = src('apps/common/js8_proto.h')
    assert re.search(r'#else\n(#define JS8_CQ_F\d 0\n)+#endif', pr), 'JS8_CQ_F* of the own-code build are no longer 0'
    return c_strings(found('JS8_CQ[8]', re.search(r'JS8_CQ\[8\] = \{([^}]*)\}', pr)).group(1))


def slot_rule(proto, js8max):
    """maxlen, pattern and upper-casing of a slot as autoslot.h sl_check takes it (the template is the schema's)"""
    sl = src('apps/common/autoslot.h')
    if proto in ('ft', 'jt4'):
        tag = {'ft': 'FT', 'jt4': 'JT4'}[proto]
        n = int(found(f'{tag} free text length', re.search(r'"(\d+) characters at most \(%s free text\)"' % tag, sl)).group(1))
        if proto == 'jt4':
            assert 'if (k == SL_CQ) return "JT4 has no CQ words' in sl, 'JT4 CQ slots: sl_check changed'
            return dict(maxlen=n, pattern='^(?!CQ )' + S.char_class(slot_chars('jt4')) + '{1,%d}$' % n, upper=True)
        cq = src('apps/common/ftx_pack.h')
        d = found('CQ nnn', re.search(r'if \(dig && n == (\d+)\)', cq)).group(1); l = found('CQ A..ZZZZ', re.search(r'if \(let && n <= (\d+)\)', cq)).group(1)
        return dict(maxlen=n, pattern='^(CQ ([A-Z]{1,%s}|[0-9]{%s})|(?!CQ )' % (l, d) + S.char_class(slot_chars('ft')) + '{1,%d})$' % n, upper=True)
    groups = [g for g in c_strings(between(src('apps/common/js8_proto.h'), 'JS8_GROUPS[] = {')) if g.startswith('@')]
    return dict(maxlen=js8max, pattern='^(' + '|'.join(js8_cq()) + '|(?!CQ( |$))(?!@(?!(' + '|'.join(g[1:] for g in groups)
                + ')( |$)))' + S.char_class(slot_chars('js8')) + '{1,%d})$' % js8max, upper=True)


def test_q65_marker_limit():
    """q65.c clamp_marker: marker <= 3500 - 65 x spacing of the mode (at most 2900), in float arithmetic"""
    q = src('apps/q65/q65.c')
    sp = found('spacing()', re.search(r'static float spacing\(void\) \{ return ([\d.]+)f / \(float\)\((\d+) << \(mode / (\d+)\)\) \* \(float\)\(1 << \(mode % (\d+)\)\); \}', q))
    mm = found('marker_max()', re.search(r'static int marker_max\(void\) \{ int m = \(int\)\(([\d.]+)f - ([\d.]+)f \* spacing\(\)\); return m > (\d+) \? (\d+) : m; \}', q))
    a, b, dv, md = float(sp.group(1)), int(sp.group(2)), int(sp.group(3)), int(sp.group(4))
    top, mul, cap = float(mm.group(1)), float(mm.group(2)), int(mm.group(3))
    n = len(keys('Q65.CFG')['q65mode']['choices'])
    f = S._f32
    want = {str(m): min(int(f(top - f(mul * f(f(a / f(b << (m // dv))) * f(1 << (m % md)))))), cap) for m in range(n)}
    eq('Q65.CFG marker limit per q65mode (marker_max)', S.FILES['Q65.CFG']['limits'], [['marker', 'q65mode', want]])
    eq('the app reads marker and clamps it (the wizard refuses what it would move)', 'marker = as__atoi(v); clamp_marker();' in q, True)
    eq('no other file has a limit', [f for f, d in S.FILES.items() if d['limits'] and f != 'Q65.CFG'], [])


def test_own_keys_drift():
    q = src('apps/q65/q65.c'); sch = keys('Q65.CFG')
    eq('q65mode values (m >= 0 && m <= 8)', [c[0] for c in sch['q65mode']['choices']],
       [str(i) for i in range(int(re.search(r'm >= 0 && m <= (\d+)\) mode = m', q).group(1)) + 1)])
    eq('q65mode names (period 15 << mode / 3, submode mode % 3)', [c[1] for c in sch['q65mode']['choices']],
       [f'{15 << (i // 3)}{"ABC"[i % 3]}' for i in range(9)] if '15 << (mode / 3)' in q else [])
    d = re.search(r'static int mode = (\d+), wide;', q)
    eq('q65mode / wide defaults', (sch['q65mode']['default'], sch['wide']['default']), (d.group(1), '0'))
    eq('marker default', sch['marker']['default'], re.search(r'static int marker = (\d+)', q).group(1))
    m = re.search(r'if \(marker > mx\) marker = mx; if \(marker < (\d+)\) marker = \d+;', q)
    eq('marker range (clamp_marker, marker_max)', (sch['marker']['min'], sch['marker']['max']),
       (int(m.group(1)), int(re.search(r'return m > (\d+) \? \d+ : m;', q).group(1))))
    j = src('apps/js8/js8.c'); sch = keys('JS8.CFG'); pr = src('apps/common/js8_proto.h')
    eq('speed values (JS8_NSPEED)', [c[0] for c in sch['speed']['choices']],
       [str(i) for i in range(int(re.search(r'JS8_NSPEED = (\d+)', pr).group(1)))])
    m = re.search(r'if \(t >= (\d+) && t <= (\d+)\) txhz = sv_txhz = t;', j)
    eq('txhz range', (sch['txhz']['min'], sch['txhz']['max']), (int(m.group(1)), int(m.group(2))))
    eq('txhz default', sch['txhz']['default'], re.search(r'static int speed = JS8_NORMAL, txhz = (\d+)', j).group(1))
    eq('speed default (JS8_NORMAL)', sch['speed']['default'], re.search(r'JS8_NORMAL = (\d+)', pr).group(1))
    eq('dec default (no dec= line: off)', sch['dec']['default'], '0' if 'as_cfg_get(cfgt, "dec", v, sizeof v) && v[0] == \'1\'' in j else '?')
    eq('dec: 1 = on (v[0] == \'1\')', [c[0] for c in sch['dec']['choices']], ['0', '1'] if "v[0] == '1'" in j else [])
    d = src('apps/jt4pi4/digi4.c'); sch = keys('JT4.CFG')
    eq('sub values (c >= \'A\' && c <= \'G\')', [c[0] for c in sch['sub']['choices']], list('ABCDEFG')
       if "c >= 'A' && c <= 'G'" in d else [])
    eq('sub default (static int sub = 6)', sch['sub']['default'], 'ABCDEFG'[int(re.search(r'static int sub = (\d+);', d).group(1))])
    eq('JT4.CFG: sub must sit inside the 511 B read_cfg reads (own keys first)', list(sch)[0], 'sub')
    eq('read_cfg buffer', int(re.search(r'char b\[(\d+)\]; int fd = icap_open\("JT4.CFG"', d).group(1)), 512)
    d = src('apps/jt65/jt65.c')                                         # JT65 / JT9 (work/jtk): one source, NSUB each
    nsub = {m[0]: int(m[1]) for m in re.findall(r'#define NAME "(\w+)"\n(?:#define \w+ [^\n]*\n)*?#define NSUB (\d+)', d)}
    for f in ('JT65.CFG', 'JT9.CFG'):
        sch = keys(f)
        eq(f'{f} sub values (c < \'A\' + NSUB)', [c[0] for c in sch['sub']['choices']],
           [chr(65 + i) for i in range(nsub.get(f[:-4], 0))] if "c >= 'A' && c < 'A' + NSUB" in d else [])
        eq(f'{f} sub default (static int sub = 0)', sch['sub']['default'], 'ABCDEFGH'[int(re.search(r'static int sub = (\d+);', d).group(1))])
        eq(f'{f}: sub inside the 511 B read_cfg reads (own keys first)', list(sch)[0], 'sub')
    eq('jt65.c read_cfg buffer', int(re.search(r'char b\[(\d+)\]; int fd = icap_open\(CFGF', d).group(1)), 512)


# ---------------------------------------------------------------- WSPR.CFG: wspr.c read_cfg, wspr_norm_dbm
def test_wspr_drift():
    w = src('apps/wspr/wspr.c'); sch = keys('WSPR.CFG')
    near = [int(x) for x in re.search(r'near\[10\] = \{ ([^}]*) \}', src('apps/common/wspr_msg.h')).group(1).split(',')]
    norm = sorted({p - p % 10 + near[p % 10] for p in range(0, 61)})
    norm = [d for d in norm if d <= 60]
    eq('dbm values (wspr_norm_dbm of 0..60)', [c[0] for c in sch['dbm']['choices']], [str(d) for d in norm])
    m = re.search(r'if \(v >= (\d+) && v <= (\d+)\) txhz = v;', w)
    eq('txhz range', (sch['txhz']['min'], sch['txhz']['max']), (int(m.group(1)), int(m.group(2))))
    d = re.search(r'txhz = (\d+), dbm = (\d+);', w)
    eq('defaults', (sch['txhz']['default'], sch['dbm']['default']), d.groups())
    eq('limit', S.FILES['WSPR.CFG']['limit'], int(re.search(r'char b\[(\d+)\]; int fd = icap_open\("WSPR.CFG"', w).group(1)) - 1)


# ---------------------------------------------------------------- BBIT.CFG: bbit2.c KEYS[] and cfg_load
def test_bbit_drift():
    b = src('apps/bbit2/bbit2.c'); sch = keys('BBIT.CFG')
    rows = re.findall(r'\{ "(\w+)", (\d+), (\d+), (\w+) \}', between(b, 'KEYS[K_N] = {'))
    eq('K_N rows', len(rows), 28)
    nscr = int(re.search(r'#define BS_NSCR +(\d+)', src('apps/bbit2/bbscr.h')).group(1))
    load = between(b, 'static void cfg_load(void)', '\n}\n')
    main = re.findall(r'K\("(\w+)"\)', load)
    eq('BBIT.CFG keys: the main-screen keys, then KEYS[]', list(sch), main + [r[0] for r in rows])
    for k, d, lo, hi in rows:
        hi = nscr if hi == 'BS_NSCR' else int(hi)
        x = sch[k]
        eq(f'{k} default', x['default'], d)
        if x['type'] == 'int': eq(f'{k} range', (x['min'], x['max']), (int(lo), hi))
        else: eq(f'{k} values', [c[0] for c in x['choices']], [str(i) for i in range(int(lo), hi + 1)])
    init = dict(re.findall(r'\b(\w+) = (\d+)', re.search(r'static int mode = M_PSK31, ([^;]*);', b).group(1)))
    init.update(dict(re.findall(r'\b(\w+) = (\d+)', re.search(r'static int olsub, ([^;]*);', b).group(1))))
    eq('wpm / afc / sql / baud / shift defaults', [sch[k]['default'] for k in ('wpm', 'afc', 'sql', 'baud', 'shift')],
       [init['wpm'], init['afc'], init['sql'], init['rtty_baud'], init['rtty_shift']])
    eq('rev default (static int ... rev,)', sch['rev']['default'], '0' if re.search(r'wpm = \d+, rev, ', b) else '?')
    eq('hz default', sch['hz']['default'], re.search(r'static float hz = (\d+);', b).group(1))
    m = re.search(r'if \(hz < (\d+) \|\| hz > (\d+)\) hz = (\d+);', load)
    eq('hz range', (sch['hz']['min'], sch['hz']['max']), (int(m.group(1)), int(m.group(2))))
    m = re.search(r'if \(wpm < (\d+) \|\| wpm > (\d+)\) wpm', load)
    eq('wpm range', (sch['wpm']['min'], sch['wpm']['max']), (int(m.group(1)), int(m.group(2))))
    ifk = re.search(r'IFK_S\[6\] = \{ ([^}]*) \}', b).group(1).replace(' ', '').split(',')
    for k in ('dex', 'thor'):
        eq(f'{k} values (IFK_S)', [c[0] for c in sch[k]['choices']], ifk)
        eq(f'{k} default (index 4)', sch[k]['default'], ifk[int(init['dexsp'])])
    eq('baud values', [c[0] for c in sch['baud']['choices']], ['45'] + re.findall(r'rtty_baud != (\d+)', load))
    eq('shift values', [c[0] for c in sch['shift']['choices']], ['170'] + re.findall(r'rtty_shift != (\d+)', load))
    eq('sql values', [c[0] for c in sch['sql']['choices']], ['0', '1', '2'] if 'sql < 0 || sql > 2' in load else [])
    eq('hzlo/hzhi rule', S.FILES['BBIT.CFG']['rules'],
       [['hzlo', 'hzhi', int(re.search(r'SV\[K_HZHI\] < SV\[K_HZLO\] \+ (\d+)', load).group(1))]])
    lv = dict(re.findall(r'\b(\w+) = (\d+)', re.search(r'int psk = \d+, q = \d+, m = \d+;', load).group(0)))
    eq('mode / psk / qpsk defaults (cfg_load locals)', [sch[k]['default'] for k in ('mode', 'psk', 'qpsk')], [lv['m'], lv['psk'], lv['q']])
    eq('mode values (1 RTTY, 2 CW, 3 up to the last MFSK-family mode, else PSK)', [c[0] for c in sch['mode']['choices']],
       [str(i) for i in range(int(re.search(r'm >= 3 && m <= (\d+)', load).group(1)) + 1)])
    eq('psk values (31, then psk == N)', [c[0] for c in sch['psk']['choices']], [lv['psk']] + re.findall(r'psk == (\d+) \?', load))
    for k, var in (('olivia', 'olsub'), ('contestia', 'ctsub')):
        lo, hi = re.search(var + r' < (\d+) \|\| ' + var + r' > (\d+)', load).groups()
        eq(f'{k} values ({var} clamp)', [c[0] for c in sch[k]['choices']], [str(i) for i in range(int(lo), int(hi) + 1)])
        eq(f'{k} default ({var} has no initialiser)', sch[k]['default'], '0' if re.search(r'static int olsub, ctsub, ', b) else '?')
    m = re.search(r'mfsk32 = x == (\d+);', load)
    eq('mfsk values (16, or 32 when x == 32)', [c[0] for c in sch['mfsk']['choices']], ['16', m.group(1)])
    eq('mfsk default (mfsk32 has no initialiser: 16)', sch['mfsk']['default'], '16' if re.search(r'thorsp = \d+, mfsk32;', b) else '?')
    eq('limit', S.FILES['BBIT.CFG']['limit'], int(re.search(r'char b\[(\d+)\]; int fd = icap_open\("BBIT.CFG"', load).group(1)) - 1)


# ---------------------------------------------------------------- CWDX.CFG: cwdx.c C / cfg_load, cwdxset.c SK[]
def P_longest(k):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import profiles
    return profiles.longest(k)


def test_cwdx_drift():
    c = src('apps/cwdx/cwdx.c'); sch = keys('CWDX.CFG')
    m = re.search(r'static struct \{ int ([^;]*); \} C = \{ ([^}]*) \};', c)
    C = dict(zip([x.strip() for x in m.group(1).split(',')], [x.strip() for x in m.group(2).split(',')]))
    eng = c_strings(re.search(r'ENGN\[4\] = \{([^}]*)\}', c).group(1))
    es = src('apps/cwdx/cwdxset.c')
    form = [k for k in re.findall(r'\{ "(\w+)", "[^"]*", BICAT_FK_\w+,', between(es, 'static const struct sk SK[] = {'))]
    eq('CWDX.CFG keys = CWDXSET form order', list(sch), form)
    load = body_of(c, 'static void cfg_load(void)')
    eq('CWDX.CFG keys = the keys cwdx.c cfg_load reads', sorted(sch), sorted(re.findall(r'cfg_val\(b, "(\w+)", v, \d+\)', load)))
    vn = int(found('cfg_val buffer', re.search(r'char v\[(\d+)\];', load)).group(1))
    eq(f'CWDX values fit cfg_val\'s v[{vn}] (every read with {vn})', set(re.findall(r'cfg_val\(b, "\w+", v, (\d+)\)', load)), {str(vn)})
    eq('CWDX values fit v', max(len(P_longest(x)) for x in sch.values()) <= vn - 1, True)
    for k, x in sch.items():
        if k == 'eng': eq('eng default', x['default'], eng[int(C['eng'])]); continue
        if k == 'pitch': eq('pitch default (0 = the radio\'s)', (x['default'], C['pitch']), ('', '0')); continue
        if k == 'alert':                                   # text: char alert[CC_W], empty by default, upper-cased
            eq('alert default (empty: no alert)', x['default'], '')
            ccw = int(found('CC_W', re.search(r'#define CC_W +(\d+)', src('apps/common/cwcall.h'))).group(1))
            eq('alert fits alert[CC_W] and the CWDXSET field', (x['maxlen'] <= ccw - 1, x['maxlen']),
               (True, int(re.search(r'\{ "alert", "[^"]*", BICAT_FK_TEXT, (\d+),', es).group(1))))
            continue
        eq(f'{k} default', x['default'], C[k])
    eq('eng values', [v[0] for v in sch['eng']['choices']], eng)
    eq('lo min', sch['lo']['min'], int(re.search(r'if \(C.lo < (\d+)\)', c).group(1)))
    eq('hi max', sch['hi']['max'], int(re.search(r'if \(C.hi > (\d+)\)', c).group(1)))
    assert '#include "cwdx_core.h"' in c, 'cwdx.c no longer takes CDX_MAXCH from cwdx_core.h'
    mx = int(found('CDX_MAXCH', re.search(r'#define CDX_MAXCH +(\d+)', src('apps/cwdx/cwdx_core.h'))).group(1))
    eq('maxch range (C.maxch clamp, CDX_MAXCH)', (sch['maxch']['min'], sch['maxch']['max']),
       (int(re.search(r'if \(C.maxch < (\d+)\)', c).group(1)), mx if 'if (C.maxch > CDX_MAXCH) C.maxch = CDX_MAXCH;' in c else -1))
    eq('tag range', (sch['tag']['min'], sch['tag']['max']), tuple(int(x) for x in re.search(r'if \(C.tag < (\d+)\) C.tag = \d+;\s*if \(C.tag > (\d+)\)', c).groups()))
    width = {k: int(w) for k, w in re.findall(r'\{ "(\w+)", "[^"]*", BICAT_FK_NUM, (\d+),', between(es, 'static const struct sk SK[] = {'))}
    for k in ('det', 'sql'):
        eq(f'{k} range (CWDXSET field of {width[k]} digits)', (sch[k]['min'], sch[k]['max']), (0, 10 ** width[k] - 1))
    m = re.search(r'if \(C.pitch >= (\d+) && C.pitch <= (\d+)\) return C.pitch;', c)
    eq('pitch range (outside it: the radio\'s pitch)', (sch['pitch']['min'], sch['pitch']['max']), (int(m.group(1)), int(m.group(2))))
    eq('pitch digits (CWDXSET field)', sch['pitch']['maxlen'], width['pitch'])
    gap = int(re.search(r'C.hi < C.lo \+ (\d+)', c).group(1))
    eq('lo max / hi min (the lo/hi gap inside the clamps)', (sch['lo']['max'], sch['hi']['min']),
       (int(re.search(r'if \(C.hi > (\d+)\)', c).group(1)) - gap, int(re.search(r'if \(C.lo < (\d+)\)', c).group(1)) + gap))
    eq('lo/hi rule', S.FILES['CWDX.CFG']['rules'], [['lo', 'hi', int(re.search(r'C.hi < C.lo \+ (\d+)', c).group(1))]])
    eq('limit', S.FILES['CWDX.CFG']['limit'], int(re.search(r'static char b\[(\d+)\]; char v\[16\];\s*int fd = icap_open\("CWDX.CFG"', c).group(1)) - 1)


# ---------------------------------------------------------------- NIXIE.CFG: nixie.c cfg_load, CKEY, custom
def test_nixie_drift():
    n = src('apps/nixie/nixie.c'); sch = keys('NIXIE.CFG')
    load = between(n, 'static void cfg_load(void)', '\n}\n')
    ckey = c_strings(re.search(r'CKEY\[7\] = \{([^}]*)\}', n).group(1))
    eq('NIXIE.CFG keys', list(sch), re.findall(r'seq\(l, "(\w+)"\)', load) + ckey)
    cust = re.search(r'static struct nx_theme custom = \{ "Custom", ([^}]*) \};', n).group(1).split(',')
    for k, v in zip(ckey, cust):
        eq(f'{k} default', int(sch[k]['default'], 16), int(v, 16))
    nth = int(re.search(r'#define NX_NTHEME (\d+)', src('apps/nixie/nixie_draw.h')).group(1))
    eq('theme values (% (NX_NTHEME + 1))', [c[0] for c in sch['theme']['choices']], [str(i) for i in range(nth + 1)])
    v = dict(re.findall(r'v_(\w+)\[\d+\] = "(\w*)"', n))
    eq('defaults', [sch[k]['default'] for k in ('theme', 'idle', 'shows', 'h12')], [v['theme'], v['idle'], v['shows'], v['h12']])
    eq('start default ("0" = half)', sch['start']['default'], 'half' if v['start'] == '0' else 'full')
    hours = c_strings(re.search(r'HOURS\[4\] = \{([^}]*)\}', n).group(1))
    eq('maphours values (HOURS[], cfg_save writes HOURS[v_hours])', [c[0] for c in sch['maphours']['choices']], hours
       if 'ps(p, HOURS[v_hours[0] - \'0\'])' in n else [])
    eq('maphours default (v_hours index)', sch['maphours']['default'], hours[int(v['hours'])])
    eq('maphours reader (h <= 1 / 3 / 12, else 24)', re.findall(r"h <= (\d+) \? '(\d)'", load), [(h, str(i)) for i, h in enumerate(hours[:3])])
    form = dict(re.findall(r'\{ "[^"]+", v_(\w+), \d+, BICAT_FK_OPT, 0, "([^"]+)" \}', n))
    eq('mapmodes values (num % N, N = the form\'s options)', [c[0] for c in sch['mapmodes']['choices']],
       [str(i) for i in range(int(re.search(r'v_modes\[0\] = \(char\)\(\'0\' \+ num\(v\) % (\d+)\)', load).group(1)))])
    eq('mapmodes labels (the form)', [c[1] for c in sch['mapmodes']['choices']], form['modes'].split('|'))
    eq('maphours labels (the form)', [c[1] for c in sch['maphours']['choices']], form['hours'].split('|'))
    eq('mapmodes default', sch['mapmodes']['default'], v['modes'])
    eq('utcoff default', sch['utcoff']['default'], v['utcoff'])
    eq('utcoff maxlen (the reader: k < N; the form field)', (sch['utcoff']['maxlen'], sch['utcoff']['maxlen']),
       (int(re.search(r'v_utcoff\[k\] = v\[k\]', load) and re.search(r"v\[k\] != ' ' && k < (\d+)\)", load).group(1)),
        int(re.search(r'v_utcoff, (\d+), BICAT_FK_TEXT', n).group(1))))
    eq('utcoff buffer holds maxlen + NUL', int(re.search(r'v_utcoff\[(\d+)\]', n).group(1)), sch['utcoff']['maxlen'] + 1)
    eq('idle digits (k < 5)', sch['idle']['maxlen'], int(re.search(r'k < (\d+)\) \{ v_idle\[k\]', load).group(1)))
    eq('start values (h or 3 = ham, m or 2 = map, f or 1 = full; cfg_save writes ham / map / full / half)',
       [c[0] for c in sch['start']['choices']],
       ['half', 'full', 'map', 'ham'] if 'v_start[0] == \'3\' ? "ham" : v_start[0] == \'2\' ? "map" : v_start[0] == \'1\' ? "full" : "half"' in n and
       "*v == 'h' || *v == '3' ? '3' : *v == 'm' || *v == '2' ? '2' : *v == 'f' || *v == '1' ? '1' : '0'" in load else [])
    eq('tz values (m = manual, else auto; cfg_save writes manual / auto)', [c[0] for c in sch['tz']['choices']],
       ['auto', 'manual'] if "v_tz[0] = *v == 'm' ? '1' : '0'" in load and 'v_tz[0] == \'1\' ? "manual" : "auto"' in n else [])
    eq('tz default ("0" = auto)', sch['tz']['default'], 'auto' if v['tz'] == '0' else 'manual')
    eq('tz labels (the form)', [c[1] for c in sch['tz']['choices']], form['tz'].split('|'))
    eq('start labels (the form)', [c[1] for c in sch['start']['choices']], dict(re.findall(r'\{ "[^"]+", v_(\w+), \d+, BICAT_FK_OPT, 0, "([^"]+)" \}', n))['start'].split('|'))
    for k in ('shows', 'h12'):
        eq(f'{k} values (*v == \'1\')', [c[0] for c in sch[k]['choices']], ['0', '1'] if f"v_{k}[0] = *v == '1' ? '1' : '0'" in load else [])
    nd = int(re.search(r'k < (\d+)\) \{ v_idle\[k\]', load).group(1))
    eq('idle range (up to that many digits)', (sch['idle']['min'], sch['idle']['max']), (0, 10 ** nd - 1))
    hx = int(re.search(r'static int hexv\(const char \*p, uint32_t \*o\)\s*\{\s*uint32_t v = 0; int n = 0;\s*for \(; n < (\d+);', n).group(1))
    for k in ckey: eq(f'{k} maxlen (hexv reads {hx} hex digits)', sch[k]['maxlen'], hx)
    eq('limit', S.FILES['NIXIE.CFG']['limit'], int(re.search(r'static char b\[(\d+)\];\s*int fd = icap_open\("NIXIE.CFG"', load).group(1)) - 1)


# ---------------------------------------------------------------- SCOPE3D.CFG: scope3d.c cfg_load, s3d_draw.h tables
def test_scope3d_drift():
    c = src('apps/scope3d/scope3d.c'); dr = src('apps/scope3d/s3d_draw.h'); sch = keys('SCOPE3D.CFG')
    load = between(c, 'static void cfg_load(void)', '\n}\n')
    eq('SCOPE3D.CFG keys', list(sch), re.findall(r'seq\(l, "(\w+)"\)', load))
    eq('mode values (seq(v, "FT4"): FT4, anything else FT8)', [x[0] for x in sch['mode']['choices']],
       ['FT8', 'FT4'] if 'S->mode = seq(v, "FT4");' in load else [])
    lo, hi = map(int, re.search(r'if \(t >= (\d+) && t <= (\d+)\) S->tilt = t - 1;', load).groups())
    nt = int(re.search(r'#define H3D_NTILT\s+(\d+)', src('apps/common/horizon3d.h')).group(1))
    eq('tilt values (1 .. H3D_NTILT)', [x[0] for x in sch['tilt']['choices']], [str(i) for i in range(lo, hi + 1)])
    eq('tilt range = the renderer\'s tilts', hi - lo + 1, nt)
    dep = [int(x) for x in re.search(r'S3D_DEPTHS\[3\] = \{([^}]*)\}', dr).group(1).split(',')]
    eq('depth values (S3D_DEPTHS)', [x[0] for x in sch['depth']['choices']], [str(d) for d in dep])
    names = c_strings(re.search(r'S3D_COLNAME\[S3D_NCOL\] = \{([^}]*)\}', dr).group(1))
    eq('colours values (0 .. S3D_NCOL - 1)', [x[0] for x in sch['colours']['choices']], [str(i) for i in range(len(names))])
    eq('colours names (S3D_COLNAME)', [x[1] for x in sch['colours']['choices']], names)
    m = re.search(r'S->depth_i = (\d+); S->tilt = (\d+);', c)
    eq('defaults (app_main: depth_i, tilt; mode 0 = FT8, col 0 from the zeroed heap)',
       [sch[k]['default'] for k in ('mode', 'tilt', 'depth', 'colours')], ['FT8', str(int(m.group(2)) + 1), str(dep[int(m.group(1))]), '0'])
    save = between(c, 'static int cfg_save(void)', '\n}\n')
    eq('cfg_save writes every key', re.findall(r'"(?:\\r\\n)?(\w+)="', save), list(sch))
    eq('limit', S.FILES['SCOPE3D.CFG']['limit'], int(re.search(r'static char b\[(\d+)\];\s*int fd = icap_open\("SCOPE3D.CFG"', load).group(1)) - 1)


# ---------------------------------------------------------------- SSTV.CFG / FREEDV.CFG
def test_sstv_drift():
    s = src('apps/sstv/sstv.c'); sch = keys('SSTV.CFG')
    names = re.findall(r'\{ "([^"]+)",\s+\d+, SRX_', between(src('apps/common/sstv_rx.h'), 'SSTV_MODES[] = {'))
    eq('mode names (SSTV_MODES)', [c[0] for c in sch['mode']['choices']], names)
    eq('mode default (static int mode; = 0)', sch['mode']['default'], names[0] if re.search(r'static int mode;', s) else '?')
    eq('save values (cfg_save)', [c[0] for c in sch['save']['choices']], ['jpg', 'bmp', 'both'] if '"jpg" : save_fmt == 2 ? "bmp" : "both"' in s else [])
    eq('save default (save_fmt = 1: jpg)', sch['save']['default'], 'jpg' if 'static int save_fmt = 1;' in s else '?')
    eq('limit', S.FILES['SSTV.CFG']['limit'], int(re.search(r'char t\[(\d+)\]; int fd = icap_open\("SSTV.CFG", ICAP_O_READ\)', s).group(1)) - 1)


def test_freedv_drift():
    f = src('apps/freedv2/freedv2.c'); sch = keys('FREEDV.CFG')
    mn = c_strings(re.search(r'MNAME\[3\] = \{([^}]*)\}', f).group(1))
    eq('mode values (MNAME)', [c[0] for c in sch['mode']['choices']], mn)
    eq('mode default (mode 0)', sch['mode']['default'], mn[0])
    eq('reader looks at byte 0 only: no header line', (S.FILES['FREEDV.CFG']['header'], "b[0] == 'm'" in f), (False, True))
    eq('limit', S.FILES['FREEDV.CFG']['limit'], int(re.search(r'char b\[(\d+)\]; int fd = icap_open\("FREEDV.CFG"', f).group(1)) - 1)

# ---------------------------------------------------------------- DTMF.CFG: dtmf.h DT_CK (key, default, min, max), dtmf.c load
def test_dtmf_drift():
    h = src('apps/common/dtmf.h'); c = src('apps/dtmf/dtmf.c'); sch = keys('DTMF.CFG')
    ck = re.findall(r'\{ "(\w+)", (\d+), (\d+), (\d+) \}', between(h, 'static const struct dt_ck DT_CK['))
    cs = re.findall(r'\{ "(\w+)", (\d+) \}', between(h, 'static const struct dt_cs DT_CS['))   # v1.1 text keys
    eq('DTMF.CFG keys = DT_CK order, then DT_CS', list(sch), [k for k, *_ in ck] + [k for k, _ in cs])
    eq('DT_NCK / DT_NCS', (int(re.search(r'#define DT_NCK (\d+)', h).group(1)), int(re.search(r'#define DT_NCS (\d+)', h).group(1))), (len(ck), len(cs)))
    for k, mx in cs:
        eq(f'{k} maxlen (DT_CS)', sch[k]['maxlen'], int(mx))
        eq(f'{k}: empty allowed (no value = not used)', (sch[k]['blank'], sch[k]['default']), (True, ''))
    found('dt_cfg_str: a value longer than max - 1 is dropped, not cut', 'if (n > max - 1) return 0;' in body_of(h, 'DT_FN int dt_cfg_str('))
    found('dt_rules_init reads every DT_CS key with dt_cfg_str', 'dt_cfg_str(cfg, DT_CS[i].key, t[i], DT_CS[i].max + 1)' in body_of(h, 'DT_FN void dt_rules_init('))
    for k, d, lo, hi in ck:
        eq(f'{k} default', sch[k]['default'], d)
        eq(f'{k} range', (sch[k]['min'], sch[k]['max']), (int(lo), int(hi)))
    init = body_of(h, 'DT_FN void dt_rules_init(')
    found('dt_rules_init: a value outside min..max keeps the default', 'v >= DT_CK[i].min && v <= DT_CK[i].max ? (uint8_t)v : DT_CK[i].def' in init)
    nd = int(found('dt_cfg_val digit count', re.search(r"while \(\*p >= '0' && \*p <= '9' && d < (\d+)\)", body_of(h, 'DT_FN int dt_cfg_val('))).group(1))
    eq('values fit the digits dt_cfg_val reads', all(len(str(k['max'])) <= nd for k in sch.values() if k['type'] == 'int'), True)
    eq('uint8_t fields hold every max', all(k['max'] <= 255 for k in sch.values() if k['type'] == 'int'), True)
    m = found('load() reads DTMF.CFG into b[N] with read_file(.., sizeof b)', re.search(r'static char b\[(\d+)\]; int fd;[^\n]*\n\s*if \(read_file\("DTMF.CFG", b, sizeof b\)', c))
    eq('limit (read_file reads sizeof b - 1)', S.FILES['DTMF.CFG']['limit'], int(m.group(1)) - 1)
    eq('reader', S.FILES['DTMF.CFG']['reader'], 'apps/dtmf/dtmf.c' if 'dt_rules_init(&R, b)' in c else '?')
# ---------------------------------------------------------------- MAIL.CFG / MAIL.KEY: mail.c CK[], the v_* buffers, cfg_clamp, key_present
def test_mail_drift():
    m = src('apps/mail/mail.c'); sch = keys('MAIL.CFG')
    ck = re.findall(r'\{ "(\w+)", (v_\w+), sizeof \2 \}', between(m, 'static struct { const char *key; char *v; int n; } CK[] = {'))
    eq('MAIL.CFG keys = CK[] order', list(sch), [k for k, _ in ck])
    var = dict(ck)
    decl = found('v_* buffers', re.search(r'static char (v_ssid\[.*?);\n', m, re.S)).group(1)
    buf = {n: (int(z), d) for n, z, d in re.findall(r'(v_\w+)\[(\d+)\] = "([^"]*)"', decl)}
    eq('every CK[] buffer declared', sorted(buf), sorted(var.values()))
    clamp = body_of(m, 'static void cfg_clamp(void)')
    loc = dict(re.findall(r'(\w+) = num\((v_\w+)\)', clamp))
    rng = {loc[a]: (int(lo), int(hi), d) for a, lo, hi, v, d in re.findall(r'if \((\w+) < (\d+) \|\| \1 > (\d+)\) scpy\((v_\w+), "(\d+)", sizeof \4\);', clamp)}
    form = {v: int(n) for v, n in re.findall(r'\{ "[^"]*", (v_\w+), (\d+), BICAT_FK_(?:TEXT|NUM), 0, 0 \}', between(m, 'static struct bicat_field F[] = {'))}
    opts = {v: (int(n), o) for v, n, o in re.findall(r'\{ "[^"]*", (v_\w+), (\d+), BICAT_FK_OPT, 0, "([^"]*)" \}', between(m, 'static struct bicat_field F[] = {'))}
    for key, k in sch.items():
        v = var[key]; size, dflt = buf[v]
        eq(f'{key} default ({v})', k['default'], dflt)
        if k['type'] == 'bool':                                    # MAIL 1.1 pmstx: an Off|On option, only "1" arms
            eq(f'{key} in the SETUP form as Off|On', opts.get(v), (1, 'Off|On'))
            eq(f'{key}: anything but exactly "1" goes back to "0"', f"if ({v}[0] != '1' || {v}[1]) scpy({v}, \"0\", sizeof {v});" in clamp, True)
            eq(f'{key} buffer holds one character', size, 2)
            continue
        if k['type'] == 'choice':                          # an OPT row (fec=): options 0..n-1, cfg_clamp keeps them
            n, o = found(f'{key} OPT row in the SETUP form', opts.get(v)); ol = o.split('|')
            eq(f'{key} OPT row holds its buffer', n, size - 1)
            lo, hi, back = found(f'{key} clamp in cfg_clamp', rng.get(v))
            eq(f'{key} values = the form options (0..n-1)', [c[0] for c in k['choices']], [str(i) for i in range(len(ol))])
            eq(f'{key} clamp range', (lo, hi), (0, len(ol) - 1))
            eq(f'{key}: out of range goes back to the default', back, dflt)
            eq(f'{key} labels (the form)', [c[1] for c in k['choices']], ol)
            continue
        eq(f'{key} in the SETUP form with its buffer\'s length', form.get(v), size - 1)
        if k['type'] == 'int':
            lo, hi, back = found(f'{key} clamp in cfg_clamp', rng.get(v))
            eq(f'{key} range (cfg_clamp)', (k['min'], k['max']), (lo, hi))
            eq(f'{key}: out of range goes back to the default', back, dflt)
            eq(f'{key}: the largest value fits {v}[{size}]', len(str(hi)) <= size - 1, True)
        else: eq(f'{key} maxlen ({v}[{size}])', k['maxlen'], size - 1)
    eq('mailssid checked by mrx_ssids (a bad list is cleared)', 'if (mrx_ssids(v_ssid, &mk) < 0) v_ssid[0] = 0;' in clamp, True)
    eq('MAIL.CFG limit', S.FILES['MAIL.CFG']['limit'], read_limit(body_of(m, 'static void cfg_load(void)'), 'b', 'icap_read'))
    # MAIL.KEY: key_present reads 79 bytes, looks for "password=" at a line start, stops at the first, never keeps it
    kp = body_of(m, 'static int key_present(void)')
    eq('MAIL.KEY keys', list(keys('MAIL.KEY')), re.findall(r'const char \*k = "(\w+)=";', kp))
    eq('MAIL.KEY limit', S.FILES['MAIL.KEY']['limit'], read_limit(kp, 'b', 'icap_read'))
    eq('MAIL.KEY: the first password= line counts (break)', S.FILES['MAIL.KEY']['dup'], 'first' if 'ok = 1; break;' in kp else 'last')
    eq('MAIL.KEY: password= + the longest password + CR LF fit what is read', 9 + S.key('MAIL.KEY', 'password')['maxlen'] + 2 <= S.FILES['MAIL.KEY']['limit'], True)
    eq('MAIL.KEY: no header line (the reader looks at the start)', S.FILES['MAIL.KEY']['header'], False)
    eq('MAIL.KEY: the buffer is wiped', 'for (int i = 0; i < (int)sizeof b; i++) ((volatile char *)b)[i] = 0;' in kp, True)


def test_hotspot_drift():
    """HOTSPOT.CFG: CK[] order and buffers, defaults, cfg_clamp ranges (out of range back to the default), the SETUP
    form's lengths and option lists, the read limit"""
    m = src('apps/hotspot/hotspot.c'); sch = keys('HOTSPOT.CFG')
    ck = re.findall(r'\{ "(\w+)", (v_\w+), sizeof \2 \}', between(m, 'static struct { const char *key; char *v; int n; } CK[] = {'))
    eq('HOTSPOT.CFG keys = CK[] order', list(sch), [k for k, _ in ck])
    var = dict(ck)
    decl = found('v_* buffers', re.search(r'static char (v_call\[.*?);\n', m, re.S)).group(1)
    buf = {n: (int(z), d) for n, z, d in re.findall(r'(v_\w+)\[(\d+)\] = "([^"]*)"', decl)}
    eq('every CK[] buffer declared', sorted(buf), sorted(var.values()))
    clamp = body_of(m, 'static void cfg_clamp(void)')
    loc = dict(re.findall(r'(\w+) = num\((v_\w+)\)', clamp))
    rng = {loc[a]: (int(lo), int(hi), d) for a, lo, hi, v, d in re.findall(r'if \((\w+) < (\d+) \|\| \1 > (\d+)\) scpy\((v_\w+), "(\d+)", sizeof \4\);', clamp)}
    form = {v: int(n) for v, n in re.findall(r'\{ "[^"]*", (v_\w+), (\d+), BICAT_FK_(?:TEXT|NUM|OPT), 0, (?:0|OPT_\w+) \}', between(m, 'static struct bicat_field F[] = {'))}
    opts = dict(re.findall(r'static const char \*const (OPT_\w+) = "([^"]*)";', m))
    for key, k in sch.items():
        v = var[key]; size, dflt = buf[v]
        eq(f'{key} default ({v})', k['default'], dflt)
        eq(f"{key} in the SETUP form with its buffer's length", form.get(v), size - 1)
        if k['type'] == 'int':
            lo, hi, back = found(f'{key} clamp in cfg_clamp', rng.get(v))
            eq(f'{key} range (cfg_clamp)', (k['min'], k['max']), (lo, hi))
            eq(f'{key}: out of range goes back to the default', back, dflt)
            eq(f'{key}: the largest value fits {v}[{size}]', len(str(hi)) <= size - 1, True)
        elif k['type'] == 'choice':
            eq(f'{key}: every choice fits {v}[{size}]', max(len(c[0]) for c in k['choices']) <= size - 1, True)
        else: eq(f'{key} maxlen ({v}[{size}])', k['maxlen'], size - 1)
    eq('mute: cfg_clamp keeps 0..2, else the default', 'if (mu < 0 || mu > 2 || !v_mute[0]) scpy(v_mute, "2", sizeof v_mute);' in clamp, True)
    eq('mute: the form options are 0 Never, 1 Always, 2 While playing', opts['OPT_MUTE'].split('|'), [c[1] for c in sorted(sch['mute']['choices'])])
    eq('listen: anything but 0 is 1 (listen only)', 'if (v_listen[0] != \'0\') scpy(v_listen, "1", sizeof v_listen);' in clamp, True)
    eq('listen: form option 0 CONN, 1 LSTN', [o.split(' ')[0] for o in opts['OPT_LISTEN'].split('|')], ['CONN', 'LSTN'])
    eq('module: A-Z after upper-casing, else the default', 'if (v_mod[0] < \'A\' || v_mod[0] > \'Z\') scpy(v_mod, "A", sizeof v_mod);' in clamp, True)
    eq('HOTSPOT.CFG limit', S.FILES['HOTSPOT.CFG']['limit'], read_limit(body_of(m, 'static void cfg_load(void)'), 'b', 'icap_read'))
    eq('call: link to BICAT.CFG mycall, N0CALL refused (m17_call_ok)', (sch['call']['link'], sch['call']['refuse']), (['BICAT.CFG', 'mycall'], ['N0CALL']))


def test_secret_keys():
    """secret keys (never shown by the wizard): the APRS-IS passcode, the Winlink password, BillySpot's DMR passwords, nothing else"""
    eq('secret keys', sorted((f, k['key']) for f in S.FILES for k in S.FILES[f]['keys'] if k['secret']),
       [('BEAST.CFG', 'passcode')] + [('BILLYSPT.KEY', k) for k in ('bm', 'dmrplus', 'fdmr', 'hbp', 'tgif', 'xlx')] +   # BillySpot passwords
       [('MAIL.KEY', 'password')])


# ---------------------------------------------------------------- kvstr.h files: CONTEST.CFG (contest.c CT_CK), DXCLUS.CFG (dxclus.c DX_CK)
def kvs_drift(f, path, table):
    """a kvstr.h table against the schema: keys in order, kinds, defaults, ranges, text lengths, choices; the bytes
    kvs_load reads (static char cfgb[N]), and kvstr.h's own rules (values fit KVS_VMAX, 6 digits at most)"""
    c, h = src(path), src('apps/common/kvstr.h'); sch = keys(f)
    rows = re.findall(r'\{ "(\w+)", \'(.)\', "([^"]*)", (-?\d+), (-?\d+), "([^"]*)" \}', between(c, f'static const struct kvs_ck {table}[] = {{'))
    eq(f'{f} keys = {table} order', list(sch), [r[0] for r in rows])
    vmax = int(found('KVS_VMAX', re.search(r'#define KVS_VMAX (\d+)', h)).group(1))
    nd = int(found('kvs_get digit limit', re.search(r'\+\+d > (\d+)', body_of(h, 'KVS_FN void kvs_get('))).group(1))
    for key, kind, d, lo, hi, ch in rows:
        k = sch[key]
        eq(f'{f} {key} default', k['default'], d)
        if kind == 'i':
            eq(f'{f} {key} type', k['type'], 'int'); eq(f'{f} {key} range', (k['min'], k['max']), (int(lo), int(hi)))
            eq(f'{f} {key}: kvs_get reads {nd} digits', len(str(k['max'])) <= nd and len(str(abs(k['min']))) <= nd, True)
        elif kind == 't':
            eq(f'{f} {key} type', k['type'], 'text'); eq(f'{f} {key} maxlen', k['maxlen'], int(hi))
            eq(f'{f} {key}: fits KVS_VMAX', int(hi) < vmax, True)
        elif kind == 'c':
            eq(f'{f} {key} type', k['type'] in ('choice', 'bool'), True)
            eq(f'{f} {key} choices', [x[0] for x in k['choices']], ch.split())
        else: eq(f'{f} {key} kind', kind, 'i, t or c')
        eq(f'{f} {key} default valid in C', kind != 'c' or d in ch.split(), True)
    m = found(f'kvs_load("{f}", {table}, .., cfgb, sizeof cfgb)', re.search(r'kvs_load\("%s", %s, \w+, V, cfgb, sizeof cfgb\)' % (re.escape(f), table), c))
    eq(f'{f} limit (static char cfgb[N]: N - 1)', S.FILES[f]['limit'], int(found('cfgb', re.search(r'static char cfgb\[(\d+)\];', c)).group(1)) - 1)
    eq(f'{f} reader', S.FILES[f]['reader'], path)
    eq(f'{f}: kvs_find stops at the first line of a key', loop_dup(h, 'KVS_FN int kvs_find(', 'for ('), 'first')


def test_contest_drift():
    kvs_drift('CONTEST.CFG', 'apps/contest/contest.c', 'CT_CK')
    k = src('apps/contest/ctlog.h')
    ids = re.findall(r'\{ "(\w+)", "[^"]*", "[^"]*", "[^"]*", "[^"]*" \}', between(k, 'static const struct ct_kind CT_KIND[CT_NKIND] = {'))
    eq('CONTEST.CFG contest choices = ctlog.h CT_KIND ids', [c[0] for c in S.key('CONTEST.CFG', 'contest')['choices']], ids)


def test_dxclus_drift():
    kvs_drift('DXCLUS.CFG', 'apps/dxclus/dxclus.c', 'DX_CK')
    p = src('apps/pota/potalog.h')
    bands = re.findall(r'\{ "([^"]*)", \d+, \d+ \}', between(p, 'static const struct { const char *name; uint32_t lo, hi; } PL_BANDS[] = {'))
    named = [c[0] for c in S.key('DXCLUS.CFG', 'band')['choices']][2:]
    eq('DXCLUS.CFG band choices are potalog.h band names', all(b in bands for b in named), True)
    eq('DXCLUS.CFG mode choices = DXM_ANY .. DXM_DG order', [c[0] for c in S.key('DXCLUS.CFG', 'mode')['choices']], ['all', 'cw', 'ph', 'dg'])
    eq('dxclus.c mode_i is the DXM_ group', 'static int fmode(void) { return mode_i; }' in src('apps/dxclus/dxclus.c'), True)


def test_wx_drift():
    """WX.CFG (work/bfgap): kvstr.h table = schema; the default url is plain http and parses; units are the service's names"""
    kvs_drift('WX.CFG', 'apps/wx/wx.c', 'WX_CK')
    eq('WX.CFG url default is http:// (no TLS on the radio)', S.key('WX.CFG', 'url')['default'].startswith('http://'), True)
    eq('WX.CFG on default 0 (off until the user turns it on, O23)', S.key('WX.CFG', 'on')['default'], '0')
    eq('WX.CFG wind choices = the service\'s wind_speed_unit names', [c[0] for c in S.key('WX.CFG', 'wind')['choices']], ['kmh', 'mph', 'ms', 'kn'])
    eq('wxcore.h asks the service in those units', all(t in src('apps/wx/wxcore.h') for t in ('&wind_speed_unit=', '&temperature_unit=fahrenheit', '&precipitation_unit=inch')), True)


# ---------------------------------------------------------------- BillySpot (work/billyspot, 2026-12-25): BILLYSPT.CFG / .KEY
def test_billyspot_drift():
    """BILLYSPT.CFG against billyspot.c's kvstr.h table BS_CK[]: keys in order, kinds, defaults, ranges, text lengths,
    choices; the bytes kvs_load reads (cfgb); every key in the SETUP form (FD[]) with its choices in the same order; the
    owner's 2026-12-25 limit defaults and the "705 only" default; BILLYSPT.KEY = the password names key_load reads"""
    c = src('apps/billyspot/billyspot.c'); sch = keys('BILLYSPT.CFG')
    rows = re.findall(r'\{ "(\w+)", \'(.)\', "([^"]*)", (-?\d+), (-?\d+), "([^"]*)" \}', between(c, 'static const struct kvs_ck BS_CK[] = {'))
    eq('BILLYSPT.CFG keys = BS_CK order', list(sch), [r[0] for r in rows])
    vmax = int(found('KVS_VMAX', re.search(r'#define KVS_VMAX (\d+)', src('apps/common/kvstr.h'))).group(1))
    for key, kind, d, lo, hi, ch in rows:
        k = sch[key]
        eq(f'BILLYSPT.CFG {key} default', k['default'], d)
        if kind == 'i':
            eq(f'{key} type', k['type'], 'int'); eq(f'{key} range', (k['min'], k['max']), (int(lo), int(hi)))
        elif kind == 'c':
            eq(f'{key} type', k['type'] in ('choice', 'bool'), True); eq(f'{key} choices', [x[0] for x in k['choices']], ch.split())
        else:
            eq(f'{key} type', k['type'] in ('text', 'call', 'digits', 'hex'), True); eq(f'{key} maxlen', k['maxlen'], int(hi))
            eq(f'{key}: fits KVS_VMAX', int(hi) < vmax, True)
            if k['type'] == 'digits': eq(f'{key}: the largest value fits', len(str(k['max'])) <= int(hi), True)
    eq('BILLYSPT.CFG limit (cfgb)', S.FILES['BILLYSPT.CFG']['limit'], int(found('cfgb', re.search(r'static char cfgb\[(\d+)\];', c)).group(1)) - 1)
    eq('BILLYSPT.CFG read by kvs_load into cfgb', 'kvs_load("BILLYSPT.CFG", BS_CK, K_N, V, cfgb, sizeof cfgb)' in c, True)
    enum = ['CALL'] + re.findall(r'\bK_(\w+)', between(c, 'enum { K_CALL,', '};'))
    eq('the K_ enum names one key each, in BS_CK order', len(enum), len(rows) + 1)
    kmap = dict(zip(['K_' + e for e in enum], [r[0] for r in rows]))
    form = re.findall(r'\{ "[^"]*", (K_\w+), BICAT_FK_(\w+), (?:0|"([^"]*)") \}', between(c, 'static const struct fd FD[] = {'))
    eq('every key in the SETUP form, once', sorted(kmap[f[0]] for f in form), sorted(r[0] for r in rows))
    for kk, kind, opts in form:
        k = sch[kmap[kk]]
        if kind == 'OPT': eq(f'{kmap[kk]}: SETUP options in the choices order', len(opts.split('|')), len(k['choices']))
    want = {'pwrcap': '10', 'satguard': '1', 'cwid': '10', 'attend': '1', 'tot': '180', 'rfside': '0', 'rftx_on': '0', 'hhtx': '0', 'hhrx': '0'}
    eq('owner defaults 2026-12-25 (limits on, 705 only, RF transmit off)', {k: sch[k]['default'] for k in want}, want)
    eq('rftx_on is the auto (transmits by itself) class', sch['rftx_on']['cls'], 'auto')
    kd = re.findall(r'"(\w+)"', found('kdef', re.search(r'kdef\[6\] = \{([^}]*)\}', c)).group(1))
    dm = found('the DMR ID check', re.search(r'c->dmrid >= (\d+)u && c->dmrid <= (\d+)u', src('apps/common/spot_core.h')))
    eq('dmrid range = spot_core.h sp__id_ok', (sch['dmrid']['min'], sch['dmrid']['max']), (int(dm.group(1)), int(dm.group(2))))
    es = found('the suffix check', re.search(r'num\(V\[K_ESSID\]\) >= (\d+) && num\(V\[K_ESSID\]\) <= (\d+)', c))
    eq('essid range = settings_apply', (sch['essid']['min'], sch['essid']['max']), (int(es.group(1)), int(es.group(2))))
    pwn = int(found('pw[N]', re.search(r'static char pw\[(\d+)\];', c)).group(1))
    for k in S.FILES['BILLYSPT.KEY']['keys']:
        eq(f'BILLYSPT.KEY {k["key"]}: maxlen = pw[] - 1, empty default', (k['maxlen'], k['default']), (pwn - 1, ''))
    eq('BILLYSPT.KEY keys = billyspot.c kdef', [k['key'] for k in S.FILES['BILLYSPT.KEY']['keys']], kd)
    eq('BILLYSPT.KEY limit (key_load b[512])', S.FILES['BILLYSPT.KEY']['limit'], read_limit(body_of(c, 'static void key_load(const char *name)'), 'b', 'icap_read'))


# ---------------------------------------------------------------- SAT / FOX / SCOUT / MORSE.CFG: the kvcfg.h tables
W1RX = {'SAT.CFG': ('apps/sat/satfile.h', 'SAT_CK', 'apps/sat/sat.c'), 'FOX.CFG': ('apps/fox/foxcalc.h', 'FOX_CK', 'apps/fox/fox.c'),
        'SCOUT.CFG': ('apps/scout/scout.h', 'SCOUT_CK', 'apps/scout/scout.c'), 'MORSE.CFG': ('apps/morse/morsetrain.h', 'MORSE_CK', 'apps/morse/morse.c'),
        'SWLIST.CFG': ('apps/swlist/swl.h', 'SWL_CK', 'apps/swlist/swlist.c')}


def test_w1rx_drift():
    kv = body_of(src('apps/common/kvcfg.h'), 'static void kv_load(')
    found('kv_load: a value outside min..max keeps the default', 'x >= k[i].min && x <= k[i].max) v[i] = x;' in kv)
    found('kv_load: comment lines skipped', "*p != '#'" in kv)
    for f, (hdr, tab, app) in W1RX.items():
        rows = re.findall(r'\{ "(\w+)", (-?\d+), (-?\d+), (-?\d+) \}', between(src(hdr), 'static const struct kv_key %s[] = {' % tab))
        sch = keys(f)
        eq(f'{f} keys = {tab} order', list(sch), [r[0] for r in rows])
        for k, d, lo, hi in rows:
            eq(f'{f} {k} default', sch[k]['default'], d)
            if sch[k]['type'] == 'int': eq(f'{f} {k} range', (sch[k]['min'], sch[k]['max']), (int(lo), int(hi)))
            else: eq(f'{f} {k} choices = the table range', [c[0] for c in sch[k]['choices']], [str(i) for i in range(int(lo), int(hi) + 1)])
        eq(f'{f} values fit kv__num (9 digits)', all(len(str(abs(int(x)))) <= 9 for r in rows for x in r[1:]), True)
        c = src(app)
        m = found(f'{app} reads {f} into b[N] with read_file(.., sizeof b) and kv_load(b, {tab}',
                  re.search(r'static char b\[(\d+)\];[^\n]*\n?\s*(?:\{ )?(?:static char b\[\d+\]; )?if \(read_file\("%s", b, sizeof b\) < 0\) b\[0\] = 0;\s*kv_load\(b, %s,' % (re.escape(f), tab), c)
                  or re.search(r'static char b\[(\d+)\]; if \(read_file\("%s", b, sizeof b\) < 0\) b\[0\] = 0; kv_load\(b, %s,' % (re.escape(f), tab), c))
        eq(f'{f} limit (read_file reads sizeof b - 1)', S.FILES[f]['limit'], int(m.group(1)) - 1)
        eq(f'{f} reader', S.FILES[f]['reader'], app)
    eq('MORSE.CFG writer: kv_text over the same table', 'kv_text(b, sizeof b, ' in src('apps/morse/morse.c') and 'MORSE_CK, MORSE_NCK, CFG)' in src('apps/morse/morse.c'), True)


def run(argv):
    tests = [(n, f) for n, f in globals().items() if n.startswith('test_') and callable(f)]
    if argv: tests = [(n, f) for n, f in tests if n in argv]
    fails = 0
    for n, f in tests:
        try:
            f(); print(f'PASS  {n}')
        except AssertionError as e:
            fails += 1; print(f'FAIL  {n}: {e}')
        except Exception as e:                             # a C pattern no longer found: the C changed shape
            fails += 1; print(f'FAIL  {n}: {type(e).__name__}: {e} (the C source no longer has the parsed form)')
    print(f'{os.path.basename(__file__)}: ' + ('ALL PASS' if not fails else f'{fails} FAILED') + f' ({len(tests)} tests)')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(run(sys.argv[1:]))
