#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""End-to-end test of the billytech.org setup wizard (docs/SITE_INSTALLER.md) in headless Chromium.

    python3 tests/installer/e2e_site.py --www SITE_OUT_DIR [--dat 705E140.dat|705E141.dat|...] [--choice factorykey|bicat]
                                        [--shots DIR] [--wrong FILE ...] [--keep-zip ZIP]

SITE_OUT_DIR: the site's `next build` output (out/) with public/ic705-release in it. The page is served over
http://127.0.0.1 (a Web Worker needs http). Walks steps 0-7 with the test profile of tests/cfgschema/profiles.py
(N0TEST, SSID 10, DMR ID 9990001, test passcode 12345): the official file is recognised; the chosen firmware builds in
the browser and every boot-loop check passes; the saved file's MD5 = release.json's output_md5; the zip holds exactly
the picked apps (SHA-256 = release.json), every settings file of those apps byte for byte as tools/cfgwrite.py writes
the same profile, SETUP.JSON with every value set, and the firmware file (same MD5). Then SETUP.JSON is loaded back
into a fresh page and the second card's settings files must be the same bytes. Wrong files are refused. Also: step 0
holds back Next, the current step is marked and focused, tx=0 makes the step-5 automation read-only, "No firmware"
after a build leaves no firmware file in the zip, an app unticked after run= named it stops step 6, and a SETUP.JSON
loaded on step 7 cannot get past the step 0-6 checks (write / zip wait).
--keep-zip: the first card's zip is saved there (it holds the firmware file: keep it outside the repo).
"""
import argparse, re, hashlib, http.server, io, json, os, sys, tempfile, threading, zipfile, functools
from playwright.sync_api import sync_playwright

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, 'tools')); sys.path.insert(0, os.path.join(REPO, 'tests', 'cfgschema'))
import cfgschema as S, cfgwrite as W, profiles as P   # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('--www', help='site out/ dir served locally')
ap.add_argument('--url', help='test a live site instead, e.g. https://billytech.org')
ap.add_argument('--dat', default='<work>/firmware/705E140.dat')
ap.add_argument('--choice', default='factorykey')
ap.add_argument('--shots')
ap.add_argument('--wrong', nargs='*', default=[])
ap.add_argument('--keep-zip')
a = ap.parse_args()

class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *x): pass
if a.url:
    import urllib.request
    srv = None; base = a.url.rstrip('/')
    get = lambda u: json.load(urllib.request.urlopen(urllib.request.Request(base + u, headers={'User-Agent': 'bicat-e2e'}), timeout=30))
    cur = get('/ic705-release/current.json')['release']; rel = get(f'/ic705-release/{cur}/release.json')
else:
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=a.www))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    base = f'http://127.0.0.1:{srv.server_port}'
    cur = json.load(open(os.path.join(a.www, 'ic705-release', 'current.json')))['release']
    rel = json.load(open(os.path.join(a.www, 'ic705-release', cur, 'release.json')))
fails = 0
def check(name, ok, detail=''):
    global fails
    fails += not ok
    print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}')

def step_of(k):                                       # the page's stepOf (store.ts): the schema's step of the key
    return k['step']
APP_TITLE = {x['key']: x['title'] for x in rel['apps']}
CFG_APPS = sorted({ak for f in S.FILES.values() for ak in f['apps'] if ak in APP_TITLE})   # apps with a settings file

def setf(pg, f, k, v):
    el = pg.locator(f'[data-testid="f-{f}-{k}"]')
    kind = el.evaluate("e => e.tagName + ':' + (e.type || '')")
    if kind == 'INPUT:checkbox': el.set_checked(v == '1')
    elif kind.startswith('SELECT'): el.select_option(v)
    else: el.fill(v)

def set_step(pg, step):
    for f, kv in P.TEST['files'].items():
        for k, v in kv.items():
            sk = S.key(f, k)
            if step_of(sk) == step and not sk['link'] and pg.locator(f'[data-testid="f-{f}-{k}"]').count(): setf(pg, f, k, v)

def nxt(pg, expect_step):
    pg.click('[data-testid=next]')
    pg.wait_for_selector(f'[data-testid=step-{expect_step}].text-accent, [data-testid=step-{expect_step}][class*=text-accent]', timeout=10000)

def tick_apps(pg, on, off=()):
    for key in on:
        pg.locator('label').filter(has=pg.locator('b', has_text=re.compile('^' + re.escape(APP_TITLE[key]) + '$'))).locator('input').check()
    for key in off:
        pg.locator('label').filter(has=pg.locator('b', has_text=re.compile('^' + re.escape(APP_TITLE[key]) + '$'))).locator('input').uncheck()

def answer_backups(pg):
    check('step 0: Next waits for the backup answers', pg.locator('[data-testid=next]').is_disabled()
          and 'backup' in pg.inner_text('[data-testid=why]'), pg.inner_text('[data-testid=why]') if pg.locator('[data-testid=why]').count() else '')
    for bk in ('bkapp', 'icomset', 'flash'): pg.click(f'[data-testid=bk-{bk}-skip]')

def download_zip(pg):
    with pg.expect_download(timeout=240000) as d:
        pg.click('[data-testid=zip]')
    return zipfile.ZipFile(io.BytesIO(open(d.value.path(), 'rb').read()))

with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox'])
    pg = b.new_page(accept_downloads=True, viewport={'width': 1200, 'height': 900})
    errs = []
    pg.on('pageerror', lambda e: errs.append(str(e)))
    pg.goto(base + '/ham/icom/ic705/install/')
    pg.wait_for_selector('[data-testid=steps]', timeout=30000)

    # step 0: backups (skipped knowingly: Next waits for an answer on every line)
    check('step list marks the current step', pg.get_attribute('[data-testid=step-0]', 'aria-current') == 'step')
    answer_backups(pg)
    nxt(pg, 1)
    check('a new step gets the focus on its heading', pg.evaluate("document.activeElement && document.activeElement.tagName") == 'H3')

    # step 1: the Icom file
    for w in a.wrong:
        pg.set_input_files('[data-testid=datfile]', w)
        pg.wait_for_function("document.querySelector('[data-testid=filemsg]') && !document.querySelector('[data-testid=filemsg]').innerText.startsWith('Reading')", timeout=60000)
        msg = pg.inner_text('[data-testid=filemsg]')
        check(f'wrong file refused: {os.path.basename(w)}', 'Recognised' not in msg, msg[:90])
    pg.set_input_files('[data-testid=datfile]', a.dat)
    pg.wait_for_function("document.querySelector('[data-testid=filemsg]') && document.querySelector('[data-testid=filemsg]').innerText.startsWith('Recognised')", timeout=60000)
    check('official file recognised', True, pg.inner_text('[data-testid=filemsg]'))
    dmd5 = hashlib.md5(open(a.dat, 'rb').read()).hexdigest()       # the choices are per input file (1.40 / 1.41)
    fw = next(f for f in rel['firmware'] if f['kind'] == a.choice and f['input_md5'] == dmd5)
    check(f'page names firmware {fw.get("version", "1.40")}', f'firmware {fw.get("version", "1.40")}' in pg.inner_text('[data-testid=filemsg]'))
    nxt(pg, 2)

    # step 2: what gets flashed
    radios = pg.query_selector_all('input[name=fw]')
    labels = [r.evaluate("e => e.closest('label').innerText") for r in radios]
    idx = next(i for i, t in enumerate(labels) if ('B-ICAT' in t.split('\n')[0]) == (a.choice == 'bicat') and 'No firmware' not in t)
    check(f'{a.choice} offered as the page says', radios[idx].is_enabled() == fw['offered'], f'offered={fw["offered"]}')
    for f in rel['firmware']:
        if f['input_md5'] == dmd5 and not f['offered']:
            j = next(i for i, t in enumerate(labels) if ('B-ICAT' in t.split('\n')[0]) == (f['kind'] == 'bicat') and 'No firmware' not in t)
            check(f'{f["kind"]} without a record is disabled', not radios[j].is_enabled(), labels[j].split('\n')[-2][:80])
    if not fw['offered']:
        print('chosen firmware not offered: stop'); sys.exit(1)
    radios[idx].check()
    hold = pg.query_selector('text=I understand')
    if hold: hold.click()
    pg.click('[data-testid=build]')
    pg.wait_for_selector('[data-testid=result]', timeout=180000)
    check('build: every boot-loop check passed', pg.query_selector('[data-testid=ok]') is not None)
    print('   ' + pg.inner_text('[data-testid=result]').replace('\n', ' | ')[:900])
    if a.shots: pg.screenshot(path=os.path.join(a.shots, f'install_{a.choice}.png'), full_page=True)
    with pg.expect_download() as d:
        pg.click(f'text=Save {fw["out_name"]}')
    saved = open(d.value.path(), 'rb').read()
    check('saved file MD5 = tested MD5', hashlib.md5(saved).hexdigest() == fw['output_md5'], hashlib.md5(saved).hexdigest())
    nxt(pg, 3)

    # step 3: station (the FRANKEN and BillyBEAST identity fields are there before the apps are ticked)
    check('step 3 asks for the DMR ID and the APRS SSID', pg.locator('[data-testid="f-FRNK.CFG-dmrid"]').count() == 1
          and pg.locator('[data-testid="f-BEAST.CFG-ssid"]').count() == 1)
    pg.fill('[data-testid="f-BICAT.CFG-mycall"]', 'N0CALL')
    check('placeholder call refused: Next off, field named', pg.locator('[data-testid=next]').is_disabled()
          and 'Call sign' in pg.inner_text('[data-testid=why]'), pg.inner_text('[data-testid=why]'))
    pg.fill('[data-testid="f-FRNK.CFG-dmrid"]', '1234567')
    check('placeholder DMR ID marked at the field', pg.locator('[data-testid="err-f-FRNK.CFG-dmrid"]').count() == 1)
    set_step(pg, 3)
    long_call = 'beast' in APP_TITLE
    if long_call:                                     # BEAST keeps 9 characters of mycall: a note while it is not ticked
        pg.fill('[data-testid="f-BICAT.CFG-mycall"]', 'N0TESTABCD')   # no /: only the 9-character rule
        note = pg.locator('[data-testid="cross-BEAST.CFG"]')
        check('step 3: a 10-character call with BEAST not ticked: a note, Next on', note.count() == 1
              and '9 characters' in note.inner_text() and pg.locator('[data-testid=next]').is_enabled(),
              note.inner_text() if note.count() else '')
    nxt(pg, 4)

    # step 4: every app with a settings file, minus nothing; the module-region warning before step 5
    tick_apps(pg, CFG_APPS)
    if 'beast' in APP_TITLE:
        bb = pg.locator('label').filter(has=pg.locator('b', has_text=re.compile('^BillyBEAST$')))
        check('BillyBEAST shows MIT and its credits', bb.get_by_text('MIT', exact=True).count() == 1 and bb.locator('a[href*=aprs-deviceid]').count() >= 1)
        check('BillyBEAST ticked without t2exec: warning shown', 'Needs t2exec=1' in bb.inner_text(), bb.inner_text().replace('\n', ' | ')[:200])
    if long_call:                                     # ticked with the 10-character call: Next off; back to step 3
        check('step 4: BEAST ticked with a 10-character call: Next off, why says 9 characters',
              pg.locator('[data-testid=next]').is_disabled() and '9 characters' in pg.inner_text('[data-testid=why]'),
              pg.inner_text('[data-testid=why]') if pg.locator('[data-testid=why]').count() else '')
        pg.click('[data-testid=back]')
        pg.wait_for_selector('[data-testid=step-3][aria-current=step]', timeout=10000)
        check('step 3: the same refusal holds Next', pg.locator('[data-testid=next]').is_disabled()
              and '9 characters' in pg.inner_text('[data-testid=why]'))
        pg.fill('[data-testid="f-BICAT.CFG-mycall"]', P.TEST['files']['BICAT.CFG']['mycall'])
        nxt(pg, 4)
    nxt(pg, 5)

    # step 5: transmit and safety
    check('step 5: automation marked while tx=0', pg.get_by_text('Needs "Apps may transmit"', exact=False).count() > 0)
    check('step 5: automatic-transmit keys read-only while tx=0', pg.locator('[data-testid="f-FT8.CFG-auto"]').is_disabled()
          and pg.locator('[data-testid="f-BEAST.CFG-beacon"]').is_disabled())
    set_step(pg, 5)
    nxt(pg, 6)

    # step 6: every other key (sections opened)
    pg.evaluate("document.querySelectorAll('details').forEach(d => d.open = true)")
    set_step(pg, 6)
    check('step 6: identity keys read-only here', pg.locator('[data-testid="f-BICAT.CFG-mycall"]').is_disabled())
    nxt(pg, 7)

    # step 7: review and write
    summ = pg.inner_text('[data-testid=summary]')
    check('summary: flashed file, card apps, changed settings', fw['out_name'] in summ and 'BillyBEAST' in summ and 'mycall=N0TEST' in summ
          and '12345' not in summ, summ.replace('\n', ' | ')[:300])
    check('what-goes-where box', 'Flashed into the radio' in pg.locator('[data-testid=where]').inner_text())
    z = download_zip(pg)
    if a.keep_zip: open(a.keep_zip, 'wb').write(z.fp.getvalue())
    names = set(z.namelist())
    setup = json.loads(z.read('IC-705/Apps/SETUP.JSON'))
    on = set(setup['apps'])
    picked = [x for x in rel['apps'] if x['key'] in on]
    cfg = [f for f, d in S.FILES.items() if any(ak == '*' or ak in on for ak in d['apps'])]
    want = {f'IC-705/Apps/{f}' for x in picked for f in x['files']} | {f'IC-705/Apps/{s["file"]}' for s in rel['shared'] if set(s['with']) & on}
    want |= {f'IC-705/Apps/{f}' for f in cfg} | {'IC-705/Apps/SETUP.JSON', f'IC-705/{fw["out_name"]}'}
    check('apps on the card = standard + ticked', on == {x['key'] for x in rel['apps'] if x['standard'] or x['default'] or x['key'] in CFG_APPS})
    check('zip holds exactly the picked files', names == want, f'{len(names)} files; extra {sorted(names - want)} missing {sorted(want - names)}')
    shaok = all(hashlib.sha256(z.read(n)).hexdigest() == rel['files'][n[len('IC-705/Apps/'):]]['sha256']
                for n in names if n.startswith('IC-705/Apps/') and n[len('IC-705/Apps/'):] not in S.FILES and not n.endswith('SETUP.JSON'))
    check('zip app files SHA-256 = release', shaok)
    miss = [f'{f} {k}' for f, kv in P.TEST['files'].items() for k, v in kv.items()
            if f in cfg and not S.key(f, k)['link'] and setup['files'].get(f, {}).get(k, S.key(f, k)['card']) != v]
    check('SETUP.JSON: release, firmware, every value set', setup['release'] == cur and setup['firmware'] == fw['fw'] and not miss,
          f'{setup["release"]} {setup["firmware"]} missing {miss}')
    prof = dict(P.TEST, date=setup['date'], firmware=setup['firmware'], apps=setup['apps'])
    for f in cfg:
        check(f'{f} = tools/cfgwrite.py, byte for byte', z.read(f'IC-705/Apps/{f}') == W.render(prof, f),
              z.read(f'IC-705/Apps/{f}').decode('latin1').replace('\r\n', ' | ')[:160])
    bc, fc, be = (z.read(f'IC-705/Apps/{f}').decode() for f in ('BICAT.CFG', 'FRNK.CFG', 'BEAST.CFG'))
    check('the test identity is in the files', 'mycall=N0TEST\r\n' in bc and 'call=N0TEST\r\n' in fc and 'dmrid=9990001\r\n' in fc
          and 'ssid=10\r\n' in be and 'passcode=12345\r\n' in be and 'tx=1\r\n' in bc and 't2exec=1\r\n' in bc)
    if 'beast' in on:
        check('BillyBEAST files on the card', all(f'IC-705/Apps/{f}' in names for f in ('BEAST.APP', 'BEAST.CFG', 'SYMAPRS.PAK', 'SYMAPRS.TXT', 'BEASTDEV.TXT')))
    if 'franken' in on:
        check('FRANKEN on the card with VOXIMBE.MOD, no VOXOWN', 'IC-705/Apps/VOXIMBE.MOD' in names and not any('VOXOWN' in n or 'AMBE' in n for n in names))
    check('zip firmware file = tested MD5', hashlib.md5(z.read(f'IC-705/{fw["out_name"]}')).hexdigest() == fw['output_md5'])
    check('SETUP.JSON passcode note at the download', 'APRS-IS passcode' in pg.inner_text('[data-testid=passnote]'))
    if a.shots: pg.screenshot(path=os.path.join(a.shots, f'install_{a.choice}_card.png'), full_page=True)

    # a build, then "No firmware" picked in step 2: the old build must not go on the card
    pg.click('[data-testid=step-2]')
    pg.locator('label').filter(has_text='No firmware').locator('input').check()
    try: pg.wait_for_selector('[data-testid=result]', state='detached', timeout=5000); gone = True
    except Exception: gone = False
    check('step 2: the old build result is gone', gone)
    pg.click('[data-testid=step-7]')
    pg.wait_for_selector('[data-testid=summary]')
    check('step 7: nothing flashed after No firmware', 'nothing (no firmware built in step 2)' in pg.inner_text('[data-testid=summary]'))
    zn = download_zip(pg)
    check('zip after No firmware: no firmware file', not any(n.lower().endswith('.dat') for n in zn.namelist()),
          str([n for n in zn.namelist() if n.lower().endswith('.dat')]))

    # a SETUP.JSON loaded on step 7 (the box is on every step) with run=FT8.APP and FT8 not ticked: write / zip wait
    tmp = tempfile.mkdtemp(prefix='e2e_setup_')
    bp = os.path.join(tmp, 'BAD.JSON'); json.dump(dict(setup, apps=['beast']), open(bp, 'w'))
    pg.set_input_files('[data-testid=loadsetup]', bp)
    pg.wait_for_function("document.querySelector('[data-testid=loadmsg]') && document.querySelector('[data-testid=loadmsg]').innerText.startsWith('Loaded')")
    pg.wait_for_selector('[data-testid=writeblock]', timeout=5000)
    check('step 7: a profile loaded there with run= of an app not on the card stops write / zip',
          pg.locator('[data-testid=zip]').is_disabled() and 'FT8.APP is not on the card' in pg.inner_text('[data-testid=writeblock]'),
          pg.inner_text('[data-testid=writeblock]'))

    # SETUP.JSON round trip: a fresh page loads it, no firmware this time; the settings files come out the same
    sp = os.path.join(tmp, 'SETUP.JSON'); open(sp, 'wb').write(z.read('IC-705/Apps/SETUP.JSON'))
    pg.goto(base + '/ham/icom/ic705/install/')
    pg.wait_for_selector('[data-testid=steps]', timeout=30000)
    pg.set_input_files('[data-testid=loadsetup]', sp)
    pg.wait_for_selector('[data-testid=loadmsg]')
    check('SETUP.JSON loaded', pg.inner_text('[data-testid=loadmsg]').startswith('Loaded'), pg.inner_text('[data-testid=loadmsg]'))
    answer_backups(pg)
    for s in range(1, 5): nxt(pg, s)
    # an app unticked after run= named it: step 6 refuses until it is back
    tick_apps(pg, [], off=['ft8'])
    nxt(pg, 5); nxt(pg, 6)
    check('step 6: run= of an app not on the card refused', pg.locator('[data-testid=next]').is_disabled()
          and 'FT8.APP is not on the card' in pg.inner_text('[data-testid=why]'), pg.inner_text('[data-testid=why]'))
    pg.click('[data-testid=step-4]'); tick_apps(pg, ['ft8'])
    for s in range(5, 8): nxt(pg, s)
    z2 = download_zip(pg)
    setup2 = json.loads(z2.read('IC-705/Apps/SETUP.JSON'))
    check('round trip: same values and apps', setup2['files'] == setup['files'] and set(setup2['apps']) == on)
    check('round trip: settings files the same bytes', all(z2.read(f'IC-705/Apps/{f}') == z.read(f'IC-705/Apps/{f}') for f in cfg))
    check('no page errors', not errs, '; '.join(errs)[:300])
    b.close()
srv and srv.shutdown()
print('e2e site:', 'ALL PASS' if not fails else f'{fails} FAILED')
sys.exit(1 if fails else 0)
