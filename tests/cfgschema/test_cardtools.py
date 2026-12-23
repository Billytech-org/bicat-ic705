#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""tools/mkcard.py and tools/mksite_ic705.py write the settings files with tools/cfgwrite.py (spec sections 4 and 5).

    python3 tests/cfgschema/test_cardtools.py [TEST ...]

No built apps needed: mkcard.write_cfgs() is called on an empty folder."""
import argparse, datetime, json, os, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, HERE)
import cfgschema as S, cfgwrite as W, profiles as P, mkcard, mksite_ic705 as M   # noqa: E402


def eq(name, got, want):
    assert got == want, f'{name}: got {got!r}, want {want!r}'


def opts(**kw):
    """mkcard's options as its argparse gives them, defaults unless named"""
    d = dict(run='', tx=False, mycall=None, locator=None, no_t2exec=False, uistyle=2, frnk=None)
    d.update(kw)
    return argparse.Namespace(**d)


def card(names, **kw):
    apps = tempfile.mkdtemp(prefix='mkcard_')
    rows = mkcard.write_cfgs(apps, names, opts(**kw))
    return apps, [r[0] for r in rows]


# ---------------------------------------------------------------- mkcard.py
def test_manifest_rows():
    apps, rows = card(['BEAST.APP', 'NAV.OVL'])
    eq('MANIFEST rows with BillyBEAST', sorted(rows), ['BEAST.CFG', 'BICAT.CFG', 'FRNK.CFG', 'TXMEM.TXT'])
    apps, rows = card(['FT8.APP'])
    eq('MANIFEST rows without BillyBEAST (TXMEM.TXT is listed too)', sorted(rows), ['BICAT.CFG', 'FRNK.CFG', 'TXMEM.TXT'])
    eq('no BEAST.CFG without BEAST.APP', os.path.exists(os.path.join(apps, 'BEAST.CFG')), False)


def test_files_are_the_writers():
    a = opts(run='BEAST.APP', tx=True, mycall='n0test-10', locator='EM73ab')
    apps = tempfile.mkdtemp(prefix='mkcard_')
    mkcard.write_cfgs(apps, ['BEAST.APP'], a)
    prof = mkcard.card_profile(a)
    for f in ('BICAT.CFG', 'BEAST.CFG'):
        eq(f'{f} = tools/cfgwrite.py', open(os.path.join(apps, f), 'rb').read(), W.render(prof, f))
    b = dict(W.lines(prof, 'BICAT.CFG'))
    eq('BICAT.CFG from the options', (b['mycall'], b['locator'], b['run'], b['tx'], b['t2exec'], b['uistyle'], b['overlay']),
       ('N0TEST', 'EM73AB', 'BEAST.APP', '1', '1', '2', '1'))       # --locator upper-cased, as --mycall
    eq('--mycall N0TEST-10: the SSID goes to BEAST.CFG ssid=', dict(W.lines(prof, 'BEAST.CFG'))['ssid'], '10')
    eq('defaults: tx=0, t2exec=1, no call', [dict(W.lines(mkcard.card_profile(opts()), 'BICAT.CFG')).get(k)
                                            for k in ('tx', 't2exec', 'mycall')], ['0', '1', None])


def test_refuses_a_placeholder_call():
    try:
        card(['BEAST.APP'], mycall='N0CALL'); raise AssertionError('N0CALL accepted')
    except SystemExit as e:
        eq('message names file, key and reason', 'BICAT.CFG mycall: N0CALL is a placeholder' in str(e), True)


# ---------------------------------------------------------------- mksite_ic705.py
def test_site_beast_cfg():
    want = W.render(dict(P.EMPTY, date=datetime.date.today().isoformat(), apps=['beast']), 'BEAST.CFG')
    eq('the site catalogue BEAST.CFG = the writer at the wizard start values', M.beast_cfg(), want)


def test_site_settings_file():
    data = M.settings_file()
    eq('settings.json is the schema (tools/cfgschema.py --json)', json.loads(data), json.loads(json.dumps(S.as_json())))
    eq('UTF-8, one newline at the end', (data.decode('utf-8')[-2:], data.count(b'\n') > 1000), ('}\n', True))


def test_site_user_files():
    eq('user files: every file the wizard writes, and TXMEM.TXT', M.USER_FILES, list(S.FILES) + ['TXMEM.TXT'])


def test_site_input_file():
    """release.json input_file: each variant's own official file (the factorykey patches said 705E140.dat for all)"""
    for fw in ('E140', 'J140', 'E141', 'J141'):
        eq(f'{fw} input file', M.input_file(fw, {'input': {'file': f'705{fw}.dat', 'md5': 'x'}}), f'705{fw}.dat')
    try:
        M.input_file('J141', {'input': {'file': '705E140.dat'}}); raise AssertionError('a wrong input file accepted')
    except SystemExit as e:
        eq('a patch naming another file stops mksite', '705E140.dat' in str(e) and '705J141.dat' in str(e), True)
    dat = M.DATS['J140']
    if not os.path.exists(dat): print(f'      (skip bicatpatch make: {dat} not here)'); return
    tmp = tempfile.mkdtemp(prefix='fk_')                      # Icom's bytes: a temp folder, removed at the end
    try:
        main_bin, out = os.path.join(tmp, 'main.bin'), os.path.join(tmp, 'fk.json')
        M.bicatpatch('extract', dat, main_bin); M.bicatpatch('make', dat, main_bin, out, '--name', 'fk')
        eq('bicatpatch make records the official file it was made from', json.load(open(out))['input']['file'], '705J140.dat')
    finally:
        import shutil; shutil.rmtree(tmp, ignore_errors=True)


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
