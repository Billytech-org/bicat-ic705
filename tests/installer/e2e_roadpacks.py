#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""End-to-end test of the map maker's road navigation section (billytech.org /ham/icom/ic705/maps/, section 7) in
headless Chromium, against a locally served site build, with a small test pack set served from a local folder at
/nav/ in place of the real one (lib/navpacks.ts NAV_ROOT; docs/BEAST_NAV_HOSTING.md).

    python3 tests/installer/e2e_roadpacks.py --www SITE_OUT_DIR [--shots DIR --real-set <work>/publish/nav/261223]

The test set (made here: random file contents, manifests in navpack.py's format, index.json by navpack.set_index):
AL MS TN GA KY FL state packs, ESC (AL KY MS TN) and SATL (GA FL) divisions, SE4 (AL MS TN GA) smaller than ESC,
VOICE.PAK once. KY's ROUTE.NAV on the server does not match its SHA-256 in index.json.
Checks: the 49 states alphabetical with tick boxes; one state -> its state pack; AL+MS -> SE4 (smaller than ESC);
AL+KY -> ESC; AL+GA+FL -> no single pack: the one-pack-per-card message and a cover list (AL, SATL) with sizes;
TX (no pack in the set) -> said; writing AL to the card (File System Access on the page's private storage, OPFS: a
headless browser has no folder picker): PASS for every file and the card's files equal the set's, VOICE.PAK from
the shared path; KY: FAIL at ROUTE.NAV and the card's ROUTE.NAV is still AL's (nothing half written); a browser
without File System Access: no write button, the zip link under /nav/<set>/<pack>/ with its SHA-256 and the zip
served there matches; the ODbL credit with the OSM copyright link; the room needed.
With --shots and --real-set: screenshots of the section, desktop and phone, with the real index.json.
"""
import argparse, functools, hashlib, http.server, json, os, random, shutil, sys, tempfile, threading, urllib.parse, zipfile
from playwright.sync_api import sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'apps', 'beast', 'nav'))
import navpack  # noqa: E402

ap = argparse.ArgumentParser(); ap.add_argument('--www', required=True); ap.add_argument('--shots'); ap.add_argument('--real-set')
a = ap.parse_args()
fails = 0


def check(name, ok, detail=''):
    global fails
    fails += not ok; print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}', flush=True)


SET = '990101'
PACKS = [('AL', 'Alabama', 'state', ['alabama']), ('MS', 'Mississippi', 'state', ['mississippi']),
         ('TN', 'Tennessee', 'state', ['tennessee']), ('GA', 'Georgia', 'state', ['georgia']),
         ('KY', 'Kentucky', 'state', ['kentucky']), ('FL', 'Florida', 'state', ['florida']),
         ('ESC', 'East South Central', 'division', ['alabama', 'kentucky', 'mississippi', 'tennessee']),
         ('SATL', 'South Atlantic', 'division', ['georgia', 'florida']),
         ('SE4', 'Southeast 4 (AL MS TN GA)', 'extra', ['alabama', 'mississippi', 'tennessee', 'georgia'])]
SIZE = {'AL': 300, 'MS': 200, 'TN': 250, 'GA': 350, 'KY': 220, 'FL': 400, 'ESC': 1100, 'SATL': 700, 'SE4': 1000}   # KB


def make_set(root):
    """root/current.json, root/<SET>/VOICE.PAK, root/<SET>/<PACK>/{files, zip, manifest.json}, root/<SET>/index.json"""
    sd = os.path.join(root, SET); os.makedirs(sd); rnd = random.Random(7)
    json.dump({'set': SET}, open(os.path.join(root, 'current.json'), 'w'))
    voice = rnd.randbytes(70000); open(os.path.join(sd, 'VOICE.PAK'), 'wb').write(b'BVOX' + voice)
    vsum = {'bytes': len(voice) + 4, 'sha256': hashlib.sha256(b'BVOX' + voice).hexdigest(), 'shared': '../VOICE.PAK'}
    for pid, name, kind, slugs in PACKS:
        pd = os.path.join(sd, pid); os.makedirs(pd); files = {}
        kb = SIZE[pid] * 1024
        body = {'ROUTE.NAV': b'BNAV' + rnd.randbytes(kb // 2), 'SEARCH.NAV': b'BSRC' + rnd.randbytes(kb // 3),
                'ROADS.MAP': b'BMAP' + rnd.randbytes(kb // 6), 'NAVDATA.TXT': f'Pack {pid}. (c) OpenStreetMap contributors, ODbL 1.0\r\n'.encode()}
        for n, d in body.items():
            open(os.path.join(pd, n), 'wb').write(d); files[n] = {'bytes': len(d), 'sha256': hashlib.sha256(d).hexdigest()}
        files['VOICE.PAK'] = dict(vsum)
        zn = f'BEAST-NAV-{pid}-{SET}.zip'
        with zipfile.ZipFile(os.path.join(pd, zn), 'w') as z:
            for n, d in body.items(): z.writestr(f'IC-705/Apps/{n}', d)
            z.writestr('IC-705/Apps/VOICE.PAK', b'BVOX' + voice)
        zp = os.path.join(pd, zn)
        m = {'pack': pid, 'name': name, 'kind': kind, 'states': slugs, 'postal': [navpack.STATES[s][1] for s in slugs],
             'osm_date': '2099-01-01T21:00:00Z', 'built': '2099-01-02T00:00:00Z', 'files': files,
             'card_bytes': sum(v['bytes'] for v in files.values()),
             'zip': {'name': zn, 'bytes': os.path.getsize(zp), 'sha256': navpack.sha256(zp)},
             'verify': {'pairs': 200, 'equal': 200, 'unreachable': 1, 'peak_entries': 300, 'cap_entries': 950, 'memory_limit_hits': 0},
             'route_nav': {'nodes': 1, 'edges': 1, 'node_blocks_bytes': 1, 'edge_blocks_bytes': 1},
             'addresses': pid != 'FL', 'build_seconds': 1.0, 'steps': {'extract': {'seconds': 1, 'peak_rss_mb': 1}}}
        json.dump(m, open(os.path.join(pd, 'manifest.json'), 'w'))
    navpack.set_index(sd)
    p = os.path.join(sd, 'KY', 'ROUTE.NAV'); b = bytearray(open(p, 'rb').read()); b[5000] ^= 0xff; open(p, 'wb').write(bytes(b))
    return sd


class Handler(http.server.SimpleHTTPRequestHandler):
    nav = None
    def log_message(self, *x): pass
    def translate_path(self, path):
        p = urllib.parse.unquote(urllib.parse.urlsplit(path).path)
        if p == '/nav' or p.startswith('/nav/'):                        # the packs: outside the site tree, as on the server
            return os.path.join(self.nav, os.path.normpath(p[len('/nav/'):]).lstrip('/'))
        return super().translate_path(path)


def serve(www, nav):
    h = type('H', (Handler,), {'nav': nav})
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(h, directory=www))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, f'http://127.0.0.1:{srv.server_port}'


T = tempfile.mkdtemp(prefix='roadpacks_e2e_'); NAV = os.path.join(T, 'nav'); sd = make_set(NAV)
ix = json.load(open(os.path.join(sd, 'index.json'), encoding='utf-8'))
byid = {p['id']: p for p in ix['packs']}
srv, base = serve(a.www, NAV)
URL = base + '/ham/icom/ic705/maps/'

READ_CARD = """async () => { const out = {}; let d = await navigator.storage.getDirectory();
  try { for (const p of ['card', 'IC-705', 'Apps']) d = await d.getDirectoryHandle(p); } catch (e) { return out; }
  for await (const [n, h] of d.entries()) { const b = new Uint8Array(await (await h.getFile()).arrayBuffer());
    const x = await crypto.subtle.digest('SHA-256', b); out[n] = Array.from(new Uint8Array(x)).map(v => v.toString(16).padStart(2, '0')).join(''); }
  return out; }"""


def ticks(pg, states):
    if pg.locator('[data-testid=clear]').count(): pg.click('[data-testid=clear]')
    for s in states: pg.check(f'[data-testid=state-{s}]')


def wait_written(pg):
    pg.wait_for_function("(document.querySelector('[data-testid=roadlog]')||{innerText:''}).innerText.match(/PASS:|FAIL:|STOPPED|Cancelled/)", timeout=120000)
    return pg.inner_text('[data-testid=roadlog]')


with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox'])
    # ---------------------------------------------------------------- a browser with File System Access (OPFS)
    ctx = b.new_context(viewport={'width': 1280, 'height': 1000})
    ctx.add_init_script("window.showDirectoryPicker = async () => (await navigator.storage.getDirectory()).getDirectoryHandle('card', {create: true});")
    pg = ctx.new_page(); errs = []; pg.on('pageerror', lambda e: errs.append(str(e)))
    pg.goto(URL); pg.wait_for_selector('[data-testid=statelist]', timeout=30000)
    names = pg.locator('[data-testid=statelist] label span').all_inner_texts()
    boxes = pg.locator('[data-testid=statelist] input[type=checkbox]').count()
    check('49 states, alphabetical, each with a tick box', len(names) == 49 and boxes == 49 and names == sorted(names)
          and 'District of Columbia' in names and 'Alaska' not in names and 'Hawaii' not in names, f'{len(names)} names, {boxes} boxes')
    check('set date shown', '1 January 2099' in pg.inner_text('[data-testid=roadpacks-set]'), pg.inner_text('[data-testid=roadpacks-set]'))
    ticks(pg, ['AL'])
    check('one state -> its state pack', pg.get_attribute('[data-testid=pick-one]', 'data-pack') == 'AL', pg.inner_text('[data-testid=pick]')[:120])
    ticks(pg, ['AL', 'MS'])
    check('AL + MS -> SE4 (smaller than ESC, has both)', pg.get_attribute('[data-testid=pick-one]', 'data-pack') == 'SE4'
          and byid['SE4']['card_bytes'] < byid['ESC']['card_bytes'], pg.inner_text('[data-testid=pick-one]'))
    ticks(pg, ['AL', 'KY'])
    check('AL + KY -> the division ESC', pg.get_attribute('[data-testid=pick-one]', 'data-pack') == 'ESC', pg.inner_text('[data-testid=pick-one]'))
    ticks(pg, ['AL', 'GA', 'FL'])
    cov = pg.inner_text('[data-testid=pick-cover]') if pg.locator('[data-testid=pick-cover]').count() else ''
    ids = [x.get_attribute('data-testid') for x in pg.locator('[data-testid^=cover-]').all()]
    check('AL + GA + FL: no single pack, one-pack-per-card said, cover AL + SATL with sizes',
          pg.locator('[data-testid=pick-one]').count() == 0 and 'A card holds one road pack' in cov and 'routes only inside it' in cov
          and ids == ['cover-AL', 'cover-SATL'] and 'MB on the card' in cov, f'{ids} | {cov[:200]}')
    check('no pack chosen until one of the cover is picked', pg.locator('[data-testid=chosen]').count() == 0)
    pg.check('[data-testid=cover-SATL] input')
    check('picking one of the cover offers it', pg.get_attribute('[data-testid=chosen]', 'data-pack') == 'SATL')
    ticks(pg, ['FL'])
    check('a pack without house numbers is marked', pg.locator('[data-testid=noaddr-FL]').count() == 1
          and 'no house numbers' in pg.inner_text('[data-testid=noaddr-note]') and byid['FL']['addresses'] is False)
    ticks(pg, ['TX'])
    check('a state no pack has is said', 'No pack has Texas' in pg.inner_text('[data-testid=pick]'), pg.inner_text('[data-testid=pick]'))
    credit = pg.locator('[data-testid=roadpacks-credit]')
    check('ODbL credit with the OSM copyright link', 'OpenStreetMap contributors' in credit.inner_text() and 'ODbL 1.0' in credit.inner_text()
          and credit.locator('a[href="https://www.openstreetmap.org/copyright"]').count() == 1)
    # write AL
    ticks(pg, ['AL'])
    check('room needed shown before writing', 'free on the card' in pg.inner_text('[data-testid=roadspace]'))
    pg.click('[data-testid=roadwrite]'); log = wait_written(pg)
    card = pg.evaluate(READ_CARD); want = {f['name']: f['sha256'] for f in byid['AL']['files']}
    res = pg.inner_text('[data-testid=roadresult]')
    check('AL written: PASS for every file, read back', 'PASS:' in log and pg.get_attribute('[data-testid=roadresult]', 'data-ok') == '1'
          and all(pg.inner_text(f'[data-testid="rf-{n}"]').startswith('PASS') for n in want), res.replace('\n', ' | ')[:300])
    check('the card holds exactly the AL files (VOICE.PAK from the shared path)', card == want, json.dumps(card)[:200])
    check('room needed worked out on the card', 'Room needed on the card while it writes' in log, log.replace('\n', ' | ')[:300])
    # KY: its ROUTE.NAV on the server is damaged
    ticks(pg, ['KY'])
    pg.click('[data-testid=roadwrite]'); log = wait_written(pg)
    card2 = pg.evaluate(READ_CARD)
    check('KY: FAIL at ROUTE.NAV (SHA-256), stopped there', 'FAIL:' in log and pg.get_attribute('[data-testid=roadresult]', 'data-ok') == '0'
          and pg.inner_text('[data-testid="rf-ROUTE.NAV"]').startswith('FAIL') and 'SHA-256' in pg.inner_text('[data-testid="rf-ROUTE.NAV"]')
          and pg.locator('[data-testid="rf-SEARCH.NAV"]').count() == 0, pg.inner_text('[data-testid=roadresult]').replace('\n', ' | ')[:300])
    check('a damaged download replaces nothing: the card is still AL', card2 == want, json.dumps(card2)[:200])
    check('no page errors', not errs, '; '.join(errs)[:300])
    ctx.close()
    # ---------------------------------------------------------------- a browser without File System Access
    ctx = b.new_context(viewport={'width': 390, 'height': 844}, is_mobile=True, has_touch=True)
    ctx.add_init_script("delete Window.prototype.showDirectoryPicker; delete window.showDirectoryPicker;")
    pg = ctx.new_page(); pg.goto(URL); pg.wait_for_selector('[data-testid=statelist]', timeout=30000)
    ticks(pg, ['MS'])
    href = pg.get_attribute('[data-testid=roadzip]', 'href'); sha = pg.inner_text('[data-testid=zipsha]')
    z = pg.request.get(base + href)
    check('no File System Access: no write button, the zip with its SHA-256', pg.locator('[data-testid=roadwrite]').count() == 0
          and href == f'/nav/{SET}/MS/BEAST-NAV-MS-{SET}.zip' and sha == byid['MS']['zip']['sha256']
          and z.ok and hashlib.sha256(z.body()).hexdigest() == sha, f'{href} {sha[:16]}')
    ctx.close()
    # ---------------------------------------------------------------- screenshots with the real set
    if a.shots and a.real_set:
        os.makedirs(a.shots, exist_ok=True); real = os.path.abspath(a.real_set)
        nav2 = os.path.join(T, 'nav2'); os.makedirs(nav2); os.symlink(real, os.path.join(nav2, os.path.basename(real)))
        json.dump({'set': os.path.basename(real)}, open(os.path.join(nav2, 'current.json'), 'w'))
        srv2, base2 = serve(a.www, nav2)
        for tag, vp, mobile, sel in (('desktop_one', (1280, 900), False, ['AL', 'MS', 'TN']),
                                     ('desktop_cover', (1280, 900), False, ['AL', 'GA', 'FL', 'TX']),
                                     ('phone_one', (390, 844), True, ['GA']),
                                     ('phone_cover', (390, 844), True, ['CA', 'NV', 'TX'])):
            ctx = b.new_context(viewport={'width': vp[0], 'height': vp[1]}, is_mobile=mobile, has_touch=mobile, device_scale_factor=2 if mobile else 1)
            if not mobile:
                ctx.add_init_script("window.showDirectoryPicker = async () => (await navigator.storage.getDirectory()).getDirectoryHandle('card', {create: true});")
            else:                                                  # phone browsers have no File System Access
                ctx.add_init_script("delete Window.prototype.showDirectoryPicker; delete window.showDirectoryPicker;")
            pg = ctx.new_page(); pg.goto(base2 + '/ham/icom/ic705/maps/'); pg.wait_for_selector('[data-testid=statelist]', timeout=30000)
            pg.add_style_tag(content='header, nav { position: static !important; }')   # the sticky site bar would cover the section
            for s in sel: pg.check(f'[data-testid=state-{s}]')
            if pg.locator('[data-testid^=cover-] input').count(): pg.locator('[data-testid^=cover-] input').first.check()
            out = os.path.join(a.shots, f'roadpacks_{tag}.png')
            pg.locator('[data-testid=roadpacks]').screenshot(path=out); print('shot', out)
            ctx.close()
        srv2.shutdown()
    b.close()
srv.shutdown(); shutil.rmtree(T, ignore_errors=True)
print(f'{"ALL PASS" if not fails else f"{fails} FAILED"}')
sys.exit(1 if fails else 0)
