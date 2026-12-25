#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""End-to-end test of the billytech.org map maker's state selection (/ham/icom/ic705/maps/: StatePicker.tsx,
MapMaker.tsx, lib/statemask.ts) in headless Chromium, against a locally served site build. No tile server is called:
the test's server hands the page a beastmaps.js whose USGS and AWS addresses point back at itself (/mock/...), and
the browser can't resolve any other host. Mock tiles: the Birmingham AL cache of e2e_maps.py where it has them
(--cache), otherwise made here (a coloured PNG per USGS tile, a flat terrarium PNG per terrain tile, height from
x and y; every 13th TOPO tile is a 404, "the source doesn't have it").

    python3 tests/installer/e2e_mapstates.py --www SITE_OUT_DIR [--shots DIR]

Checks:
  the one checklist: 49 states; ticking Alabama drives the map area (states mode, Alabama outline) and section 7
    (its road pack, whose size the card fit then counts);
  the mask: for AL and for DE + RI (not adjacent), per zoom, the page's tile counts equal an independent per-tile test
    here (tile grown by the margin vs the outline: edge clipping + even-odd), and are fewer than the box around them;
  a build for AL (TOPO z8-10, HEIGHT z8-9, ELEV z10) through File System Access (OPFS): only the tiles of the mask
    were asked for; each file's zoom rectangles are the mask's boxes; its non-empty index entries are exactly the
    mask minus the 404s; every tile 16 bands x 4096 indices; ELEV cells = the mock height; RPT.TXT and PACK.TXT;
    line of sight on the page after the build;
  DE + RI: one pack, the gap between them (New Jersey, New York) empty; the zip fallback (no File System Access)
    downloads an ELEV.MAP identical to the OPFS one;
  auto zoom: Texas at the default zooms on a 2 GB card with its road pack comes down until it fits (each file under 3.8 GB), says
    why, and the user can switch it off (then it doesn't fit);
  the box mode: the Birmingham box of e2e_maps.py, TOPO z12-13 + ELEV z13 + two towers: every tile of the box asked
    for and present, ELEV.MAP = mkelev.py on the same cached tiles byte for byte (mkelev.py without network);
  no request left the machine, no page errors.
Prints the AL / GA / AL+GA sizes at the default zooms (box vs states) for the record.
"""
import argparse, base64, functools, hashlib, http.server, io, json, math, os, re, shutil, struct, subprocess, sys, tempfile, threading, urllib.parse, zlib
from playwright.sync_api import sync_playwright
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
TOOLS = os.path.join(REPO, 'apps', 'beast', 'tools')
ap = argparse.ArgumentParser(); ap.add_argument('--www', required=True); ap.add_argument('--shots')
ap.add_argument('--cache', default='<work>/recordings/map_tiles')
a = ap.parse_args()
fails = 0
T = tempfile.mkdtemp(prefix='mapstates_e2e_')


def check(name, ok, detail=''):
    global fails
    fails += not ok; print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}', flush=True)


# ---------------------------------------------------------------- the outlines, and the mask worked out another way
DOC = json.load(open(os.path.join(a.www, 'ic705-states', 'states.json')))
MARGIN = 2000.0; C = 40075016.686
mx = lambda lon: (lon + 180) / 360
my = lambda lat: (1 - math.asinh(math.tan(math.radians(max(-85.0511287798, min(85.0511287798, lat))))) / math.pi) / 2


def geo(st):
    s = DOC['states'][st]; q = DOC['q']; rings = []
    for flat in s['rings']:
        lon = lat = 0; r = []
        for i in range(0, len(flat), 2):
            lon += flat[i]; lat += flat[i + 1]; r.append((mx(lon / q), my(lat / q)))
        rings.append(r)
    S, W, N, E = s['bbox']
    return rings, math.cos(math.radians(max(abs(S), abs(N)))), s['bbox']


def seg_hits_rect(ax, ay, bx, by, x0, y0, x1, y1):   # Liang-Barsky
    t0, t1, dx, dy = 0.0, 1.0, bx - ax, by - ay
    for p, q in ((-dx, ax - x0), (dx, x1 - ax), (-dy, ay - y0), (dy, y1 - ay)):
        if p == 0:
            if q < 0: return False
        else:
            t = q / p
            if p < 0: t0 = max(t0, t)
            else: t1 = min(t1, t)
            if t0 > t1: return False
    return True


def inside(rings, x, y):
    c = False
    for r in rings:
        for i in range(len(r)):
            (ax, ay), (bx, by) = r[i], r[(i + 1) % len(r)]
            if (ay <= y) != (by <= y) and x < ax + (y - ay) * (bx - ax) / (by - ay): c = not c
    return c


@functools.lru_cache(maxsize=None)
def _mask_py(states, z):
    """{(x, y)} at zoom z: tiles whose square, grown by the margin (in tiles at the state's widest latitude), touches
    the outline: an edge crosses it, or its centre is inside."""
    n = 2 ** z; out = set()
    for st in states:
        rings, cosm, _ = geo(st); d = MARGIN / (C * cosm) * n
        R = [[(x * n, y * n) for x, y in r] for r in rings]
        xs = [p[0] for r in R for p in r]; ys = [p[1] for r in R for p in r]
        edges = [(r[i][0], r[i][1], r[(i + 1) % len(r)][0], r[(i + 1) % len(r)][1]) for r in R for i in range(len(r))]
        for ty in range(max(0, int(min(ys) - d) - 1), min(n - 1, int(max(ys) + d) + 1) + 1):
            for tx in range(max(0, int(min(xs) - d) - 1), min(n - 1, int(max(xs) + d) + 1) + 1):
                x0, y0, x1, y1 = tx - d, ty - d, tx + 1 + d, ty + 1 + d
                if inside(R, tx + 0.5, ty + 0.5) or any(seg_hits_rect(*e, x0, y0, x1, y1) for e in edges
                                                       if not (max(e[0], e[2]) < x0 or min(e[0], e[2]) > x1 or max(e[1], e[3]) < y0 or min(e[1], e[3]) > y1)):
                    out.add((tx, ty))
    return frozenset(out)


def mask_py(states, z): return _mask_py(tuple(states), z)


def box_tiles(S, W, N, E, z):
    n = 2 ** z; x0, y0 = int(mx(W) * n), int(my(N) * n); x1, y1 = int(mx(E) * n), int(my(S) * n)
    return (x1 - x0 + 1) * (y1 - y0 + 1)


# ---------------------------------------------------------------- the server: site build, mock tiles, a small road set
SET = '990101'
NAVSET = {'format': 'bt-nav-set-1', 'set': SET, 'osm_date': '2099-01-01T21:00:00Z', 'attribution': 'OSM', 'osm_copyright_url': '',
          'licence_url': '', 'card_path': 'IC-705/Apps', 'packs': [
              {'id': s, 'name': nm, 'kind': 'state', 'states': [s], 'osm_date': '2099-01-01', 'card_bytes': cb, 'files': [],
               'zip': {'name': f'{s}.zip', 'path': f'{s}/{s}.zip', 'bytes': cb // 2, 'sha256': '0' * 64}, 'attribution': ''}
              for s, nm, cb in (('AL', 'Alabama', 300_000_000), ('GA', 'Georgia', 350_000_000), ('TX', 'Texas', 900_000_000))]}
SRC = {'USGSTopo': 'topo', 'USGSImageryOnly': 'sat', 'USGSShadedReliefOnly': 'relief'}
asked = []; outside = []; lock = threading.Lock()
TERR = {}


def mock_height(x, y): return 100 + (x * 31 + y * 17) % 400


def png(img):
    b = io.BytesIO(); img.save(b, 'PNG'); return b.getvalue()


def tile_body(layer, z, x, y):
    if layer == 'terrarium':
        f = os.path.join(a.cache, 'height', str(z), str(y), f'{x}.jpg')
        if z >= 12 and os.path.exists(f): return open(f, 'rb').read()      # the box test's zooms: the real cached tiles
        v = mock_height(x, y) + 32768
        return png(Image.new('RGB', (256, 256), (v >> 8, v & 255, 0)))
    f = os.path.join(a.cache, layer, str(z), str(y), f'{x}.jpg')
    if z >= 12 and os.path.exists(f): return open(f, 'rb').read()
    if layer == 'topo' and (x * 7 + y * 3) % 13 == 0: return None
    im = Image.new('RGB', (256, 256), ((x * 40) % 256, (y * 40) % 256, (z * 30) % 256))
    for i in range(0, 256, 32): im.paste((255, 255, 255), (i, 0, i + 2, 256))
    return png(im)


class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *x): pass

    def send(self, code, body=b'', ctype='application/octet-stream'):
        self.send_response(code); self.send_header('Content-Type', ctype); self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store'); self.end_headers(); self.wfile.write(body)

    def do_GET(self):
        p = urllib.parse.urlsplit(self.path).path
        m = re.match(r'^/mock/usgs/(\w+)/MapServer/tile/(\d+)/(\d+)/(\d+)$', p)
        t = re.match(r'^/mock/terrarium/(\d+)/(\d+)/(\d+)\.png$', p)
        if m or t:
            layer, z, x, y = (SRC.get(m[1], '?'), int(m[2]), int(m[4]), int(m[3])) if m else ('terrarium', int(t[1]), int(t[2]), int(t[3]))
            if 'beastmaps-worker' in (self.headers.get('Referer') or ''):    # the build, not the map on the page
                with lock: asked.append((layer, z, x, y))
            b = tile_body(layer, z, x, y)
            return self.send(404) if b is None else self.send(200, b, 'image/png')
        if p.startswith('/ic705-maps/beastmaps.js'):
            js = open(os.path.join(a.www, 'ic705-maps', 'beastmaps.js'), encoding='utf-8').read()
            base = f'http://127.0.0.1:{self.server.server_port}'
            js2 = js.replace("'https://basemap.nationalmap.gov/arcgis/rest/services/", f"'{base}/mock/usgs/") \
                    .replace("'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/", f"'{base}/mock/terrarium/")
            if js2.count('/mock/') != 2: return self.send(500, b'beastmaps.js: tile addresses not found')
            return self.send(200, js2.encode(), 'text/javascript')
        if p == '/nav/current.json': return self.send(200, json.dumps({'set': SET}).encode(), 'application/json')
        if p == f'/nav/{SET}/index.json': return self.send(200, json.dumps(NAVSET).encode(), 'application/json')
        return super().do_GET()


srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(H, directory=a.www))
threading.Thread(target=srv.serve_forever, daemon=True).start()
BASE = f'http://127.0.0.1:{srv.server_port}'; URL = BASE + '/ham/icom/ic705/maps/'

READ = """async (id) => { const out = {}; let d = await navigator.storage.getDirectory();
  for (const p of ['card', 'IC-705', 'Apps', 'MAPS', id]) d = await d.getDirectoryHandle(p);
  for await (const [n, h] of d.entries()) { const b = new Uint8Array(await (await h.getFile()).arrayBuffer()); let s = '';
    for (let i = 0; i < b.length; i += 32768) s += String.fromCharCode.apply(null, b.subarray(i, i + 32768)); out[n] = btoa(s); }
  return out; }"""
FSA = "window.showDirectoryPicker = async () => (await navigator.storage.getDirectory()).getDirectoryHandle('card', {create: true});"
NOFSA = "delete Window.prototype.showDirectoryPicker; delete window.showDirectoryPicker;"


def bmap(pk):                                        # -> {z: (x0, y0, nx, ny)}, {(z, x, y): tile bytes}
    zt = struct.unpack_from('<I', pk, 32)[0]; rects, tiles = {}, {}
    for i, z in enumerate(range(pk[8], pk[9] + 1)):
        x0, y0, nx, ny, io_ = struct.unpack_from('<5I', pk, zt + 20 * i); rects[z] = (x0, y0, nx, ny)
        for k in range(nx * ny):
            off = struct.unpack_from('<I', pk, io_ + 4 * k)[0]
            if off:
                b = struct.unpack_from('<17I', pk, off); tiles[(z, x0 + k % nx, y0 + k // nx)] = pk[off:off + b[16]]
    return rects, tiles


def belv(pk):                                        # -> z, (x0, y0, nx, ny), {(x, y): Int16 cells}
    n, z = struct.unpack_from('<H', pk, 6)[0], pk[8]; x0, y0, nx, ny, idx = struct.unpack_from('<5I', pk, 12); cells = {}
    for k in range(nx * ny):
        off = struct.unpack_from('<I', pk, idx + 4 * k)[0]
        if off: cells[(x0 + k % nx, y0 + k // nx)] = struct.unpack_from(f'<{n * n}h', pk, off)
    return z, (x0, y0, nx, ny), cells


def bands_ok(t):
    o = struct.unpack_from('<17I', t)
    for i in range(16):
        d = zlib.decompressobj(-9)
        if len(d.decompress(t[o[i]:o[i + 1]]) + d.flush()) != 4096: return False
    return True


def ticks(pg, states):
    if pg.locator('[data-testid=clear]').count(): pg.click('[data-testid=clear]')
    for s in states: pg.check(f'[data-testid=state-{s}]')
    pg.wait_for_selector('[data-testid=estimate][data-states="1"]', timeout=20000)


def layers(pg, on, auto=True):
    if pg.is_checked('[data-testid=autozoom]') != auto: pg.click('[data-testid=autozoom]')
    for k in ('topo', 'sat', 'relief', 'height', 'elev'):
        if pg.is_checked(f'[data-testid=layer-{k}]') != (k in on): pg.click(f'[data-testid=layer-{k}]')
    for k, (z0, z1) in on.items():
        if k == 'elev': pg.fill('[data-testid=z-elev]', str(z0)); continue
        pg.fill(f'[data-testid=z0-{k}]', str(z0)); pg.fill(f'[data-testid=z1-{k}]', str(z1))


def card(pg, gb):
    pg.fill('[data-testid=cardgb]', str(gb)); pg.press('[data-testid=cardgb]', 'Enter')


def rows(pg):
    out = {}
    for el in pg.locator('[data-testid^=est-]').all():
        t = el.get_attribute('data-testid')
        if el.get_attribute('data-tiles') is None: continue
        out[t[4:]] = {k: int(el.get_attribute('data-' + k)) for k in ('z0', 'z1', 'tiles', 'boxtiles', 'bytes', 'boxbytes')}
    return out


def build(pg, t=600000):
    pg.click('[data-testid=build]')
    pg.wait_for_function("(document.querySelector('[data-testid=log]')||{innerText:''}).innerText.match(/DONE|STOPPED|Cancelled|Stopped/)", timeout=t)
    return pg.inner_text('[data-testid=log]')


def new(b, fsa=True, vp=(1280, 1000), mobile=False, downloads=False):
    ctx = b.new_context(viewport={'width': vp[0], 'height': vp[1]}, is_mobile=mobile, has_touch=mobile,
                        device_scale_factor=2 if mobile else 1, accept_downloads=downloads)
    ctx.add_init_script(FSA if fsa else NOFSA)
    pg = ctx.new_page(); errs = []; pg.on('pageerror', lambda e: errs.append(str(e)))
    pg.on('requestfailed', lambda r: outside.append(r.url) if not r.url.startswith(BASE) else None)
    pg.on('request', lambda r: outside.append(r.url) if not r.url.startswith(BASE) and not r.url.startswith('data:') and not r.url.startswith('blob:') else None)
    pg.goto(URL); pg.wait_for_selector('[data-testid=map]', timeout=30000)
    return ctx, pg, errs


GB = 1e9
with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium',
                          args=['--no-sandbox', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1'])
    # ================================================================ one checklist, the mask, AL built through OPFS
    ctx, pg, errs = new(b)
    names = pg.locator('[data-testid=statelist] label span').all_inner_texts()
    check('one checklist at the top: 49 states, before the map maker', len(names) == 49 and names == sorted(names)
          and pg.evaluate("() => { const s = document.querySelector('[data-testid=statepicker]'), m = document.querySelector('[data-testid=mapmaker]'); return !!(s.compareDocumentPosition(m) & 4); }")
          and pg.locator('[data-testid=roadpacks] [data-testid=statelist]').count() == 0, f'{len(names)} states')
    check('no state ticked: the page asks for one', 'No state ticked' in pg.inner_text('[data-testid=area-note]'))
    pg.wait_for_selector('[data-testid=roadstates]', timeout=20000)
    ticks(pg, ['AL'])
    check('ticking Alabama: the map area is the state', 'Alabama' in pg.inner_text('[data-testid=area-note]')
          and pg.get_attribute('[data-testid=area-states]', 'aria-pressed') == 'true' and pg.input_value('[data-testid=packid]') == 'AL')
    pg.wait_for_selector('[data-testid=pick-one]', timeout=20000)
    check('ticking Alabama: section 7 picks its road pack', pg.get_attribute('[data-testid=pick-one]', 'data-pack') == 'AL'
          and 'Alabama' in pg.inner_text('[data-testid=roadstates]'))
    card(pg, 32)
    use_road = int(pg.get_attribute('[data-testid=estimate]', 'data-usable'))
    check('the card fit counts the road pack', abs((32 * GB * 0.95 - 0.3e9 - 300_000_000) - use_road) < 2
          and 'road pack (300.0 MB)' in pg.inner_text('[data-testid=cardfit]'), f'{use_road} usable')

    # the size examples at the default zooms (no auto: what the defaults cost)
    layers(pg, {'topo': (8, 15), 'sat': (8, 15), 'height': (8, 13), 'elev': (13, 13)}, auto=False); card(pg, 512)
    examples = {}
    for sel in (['AL'], ['GA'], ['AL', 'GA']):
        ticks(pg, sel); r = rows(pg)
        examples['+'.join(sel)] = r
        print('SIZE', '+'.join(sel), ' | '.join(f"{k} z{v['z0']}-{v['z1']}: {v['tiles']:,} tiles {v['bytes'] / GB:.2f} GB (box {v['boxtiles']:,}, {v['boxbytes'] / GB:.2f} GB)" for k, v in r.items()),
              f"| total {sum(v['bytes'] for v in r.values()) / GB:.2f} GB, box {sum(v['boxbytes'] for v in r.values()) / GB:.2f} GB")
    al = examples['AL']
    check('AL at the default zooms: fewer tiles than its box on every layer', all(v['tiles'] < v['boxtiles'] for v in al.values()),
          ', '.join(f"{k} {v['tiles']}/{v['boxtiles']}" for k, v in al.items()))
    # the page's counts against the per-tile test here
    for sel, zs in ((['AL'], (8, 10, 11)), (['DE', 'RI'], (9, 11))):
        ticks(pg, sel)
        for z in zs:
            layers(pg, {'topo': (z, z)}, auto=False); r = rows(pg)['topo']; want = mask_py(sel, z)
            S = min(DOC['states'][s]['bbox'][0] for s in sel); W = min(DOC['states'][s]['bbox'][1] for s in sel)
            N = max(DOC['states'][s]['bbox'][2] for s in sel); E = max(DOC['states'][s]['bbox'][3] for s in sel)
            check(f'{"+".join(sel)} z{z}: page tiles = per-tile test, fewer than the box', r['tiles'] == len(want) and r['boxtiles'] == box_tiles(S, W, N, E, z)
                  and r['tiles'] < r['boxtiles'], f"page {r['tiles']}, test {len(want)}, box {r['boxtiles']}")

    # build AL: TOPO z8-10, HEIGHT z8-9, ELEV z10, two towers
    ticks(pg, ['AL']); layers(pg, {'topo': (8, 10), 'height': (8, 9), 'elev': (10, 10)}); card(pg, 32)
    towers = os.path.join(T, 'towers.csv')
    open(towers, 'w').write('Frequency,Offset,PL,Callsign,Latitude,Longitude,Antenna Height (m),City\n'
                            '146.880,-0.6,88.5,N0CALL,32.3700,-86.3000,60,Montgomery\n147.000,+0.6,,N0CALL,32.5000,-86.0000,,Wetumpka\n')
    pg.set_input_files('[data-testid=towerfile]', towers); pg.wait_for_selector('[data-testid=towermsg]')
    with lock: asked.clear()
    log = build(pg)
    check('AL build finished', 'DONE' in log, log.replace('\n', ' | ')[-240:])
    files = {k: base64.b64decode(v) for k, v in pg.evaluate(READ, 'AL').items()}
    check('files in IC-705/Apps/MAPS/AL', sorted(files) == ['ELEV.MAP', 'HEIGHT.MAP', 'PACK.TXT', 'RPT.TXT', 'TOPO.MAP'], ' '.join(sorted(files)))
    with lock: got = list(asked)
    for name, layer, zs in (('TOPO.MAP', 'topo', range(8, 11)), ('HEIGHT.MAP', 'terrarium', range(8, 10))):
        rects, tiles = bmap(files.get(name, b'BMAP' + b'\0' * 60))
        want = {(z, x, y) for z in zs for x, y in mask_py(['AL'], z)}
        req = {(z, x, y) for l, z, x, y in got if l == layer and z in zs}
        gone = {t for t in want if layer == 'topo' and tile_body('topo', *t) is None}
        okr = all(rects.get(z) == (min(x for x, y in mask_py(['AL'], z)), min(y for x, y in mask_py(['AL'], z)),
                                   max(x for x, y in mask_py(['AL'], z)) - min(x for x, y in mask_py(['AL'], z)) + 1,
                                   max(y for x, y in mask_py(['AL'], z)) - min(y for x, y in mask_py(['AL'], z)) + 1) for z in zs)
        check(f'AL {name}: only the mask asked for, rectangles = its boxes', req == want and okr, f'asked {len(req)}, mask {len(want)}, extra {len(req - want)}')
        check(f'AL {name}: index holds exactly the mask less the 404s, every tile decodes', set(tiles) == want - gone and all(bands_ok(t) for t in tiles.values()),
              f'{len(tiles)} tiles, {len(gone)} missing at the source')
    ez, er, cells = belv(files.get('ELEV.MAP', b'BELV' + b'\0' * 60))
    want = mask_py(['AL'], 10)
    made = list(cells)
    check('AL ELEV.MAP: z10, only the mask, cells = the mock heights', ez == 10 and set(cells) == want and len(made) > 0
          and all(all(v == mock_height(x, y) for v in cells[(x, y)]) for x, y in made), f'{len(cells)} tiles, mask {len(want)}, {len(made)} made here')
    rpt = [l.split(',') for l in files.get('RPT.TXT', b'').decode().split('\r\n') if l and not l.startswith('#')]
    pt = files.get('PACK.TXT', b'').decode()
    check('RPT.TXT: 2 towers, PACK.TXT names the states and the files', len(rpt) == 2 and 'the states AL' in pt and 'TOPO.MAP  TOPO  8-10' in pt
          and 'ELEV.MAP  ELEV  10' in pt, pt.splitlines()[1] if pt else '')
    for k, v in (('lat', 32.40), ('lon', -86.25)): pg.fill(f'[data-testid=me-{k}]', str(v)); pg.press(f'[data-testid=me-{k}]', 'Enter')
    pg.check('[data-testid=towers] tbody tr:nth-child(1) input[type=radio]'); pg.click('[data-testid=los]')
    pg.wait_for_selector('[data-testid=losresult]', timeout=60000)
    check('line of sight after a state build', pg.query_selector('[data-testid=profile] svg path') is not None,
          json.loads(pg.get_attribute('[data-testid=losresult]', 'data-los'))['verdict'])

    # DE + RI, not adjacent: one pack, the gap empty
    ticks(pg, ['DE', 'RI']); layers(pg, {'topo': (9, 11), 'elev': (11, 11)})
    check('DE + RI: one pack named after the first', pg.input_value('[data-testid=packid]') == 'DE')
    log = build(pg)
    files2 = {k: base64.b64decode(v) for k, v in pg.evaluate(READ, 'DE').items()}
    rects, tiles = bmap(files2.get('TOPO.MAP', b'BMAP' + b'\0' * 60))
    n = 2 ** 11; nyc = (int(mx(-74.2) * n), int(my(40.4) * n))
    want = {(z, x, y) for z in range(9, 12) for x, y in mask_py(['DE', 'RI'], z)}
    gone = {t for t in want if tile_body('topo', *t) is None}
    x0, y0, nx, ny = rects.get(11, (0, 0, 0, 0))
    print('  DE+RI', len(tiles), len(want), len(gone), len(set(tiles) - (want - gone)), len((want - gone) - set(tiles)), nyc, (x0, y0, nx, ny), log.replace('\n', ' | ')[-200:])
    check('DE + RI: the rectangle spans both, the tiles are only theirs, NJ / NY empty', 'DONE' in log and set(tiles) == want - gone
          and x0 <= nyc[0] < x0 + nx and y0 <= nyc[1] < y0 + ny and (11, *nyc) not in tiles and len(tiles) < 0.5 * nx * ny,
          f'z11 rect {nx}x{ny} = {nx * ny}, tiles {sum(1 for t in tiles if t[0] == 11)}')
    opfs_elev = files2.get('ELEV.MAP')
    check('no page errors (states, OPFS)', not errs, '; '.join(errs)[:300])
    if a.shots:
        os.makedirs(a.shots, exist_ok=True)
        pg.add_style_tag(content='header, nav { position: static !important; }')
        pg.locator('[data-testid=mapmaker] section').nth(3).screenshot(path=os.path.join(a.shots, 'build_de_ri.png'))
    ctx.close()

    # ================================================================ zip fallback, states
    ctx, pg, errs = new(b, fsa=False, downloads=True)
    ticks(pg, ['DE', 'RI']); layers(pg, {'elev': (11, 11)})
    dl = {}; pg.on('download', lambda d: dl.__setitem__(d.suggested_filename, d))
    log = build(pg); pg.wait_for_timeout(1000)
    paths = {k: d.path() for k, d in dl.items()}
    check('no File System Access: ELEV.MAP and PACK.TXT downloaded, ELEV.MAP = the OPFS one', sorted(paths) == ['ELEV.MAP', 'PACK.TXT']
          and opfs_elev is not None and open(paths['ELEV.MAP'], 'rb').read() == opfs_elev, ' '.join(sorted(paths)))
    check('no page errors (states, downloads)', not errs, '; '.join(errs)[:300])
    ctx.close()

    # ================================================================ auto zoom on a small card
    ctx, pg, errs = new(b)
    ticks(pg, ['TX']); pg.wait_for_selector('[data-testid=pick-one][data-pack=TX]', timeout=20000)
    layers(pg, {'topo': (8, 15), 'sat': (8, 15), 'height': (8, 13), 'elev': (13, 13)}, auto=True); card(pg, 2)
    r = rows(pg); usable = int(pg.get_attribute('[data-testid=estimate]', 'data-usable')); tot = int(pg.get_attribute('[data-testid=estimate]', 'data-bytes'))
    low = pg.locator('[data-testid=lowered]').all_inner_texts()
    check('TX on a 2 GB card with its 0.9 GB road pack: auto zoom lowers the tops until it fits', abs(usable - (2 * GB * 0.95 - 0.3e9 - 0.9e9)) < 2 and tot <= usable and pg.get_attribute('[data-testid=cardfit]', 'data-fits') == '1'
          and all(v['bytes'] < 3.8e9 for v in r.values()) and r['topo']['z1'] < 15 and r['sat']['z1'] < 15 and len(low) >= 2
          and any('fits the card' in t for t in low) and pg.is_enabled('[data-testid=build]'),
          f"{tot / GB:.2f} of {usable / GB:.2f} GB; " + ', '.join(f"{k} z{v['z0']}-{v['z1']}" for k, v in r.items()) + f'; {low}')
    card(pg, 512); r = rows(pg)
    check('TX on a 512 GB card: every file under 4 GB, the USGS limit held', all(v['bytes'] < 3.8e9 for v in r.values())
          and r['topo']['tiles'] + r['sat']['tiles'] <= 50000, ', '.join(f"{k} z{v['z1']} {v['bytes'] / GB:.2f} GB" for k, v in r.items()))
    if a.shots:
        pg.add_style_tag(content='header, nav { position: static !important; }'); card(pg, 2)
        pg.locator('[data-testid=mapmaker] section').nth(1).screenshot(path=os.path.join(a.shots, 'autozoom_tx_desktop.png'))
    card(pg, 2)                                      # back to the small card (512 GB above), with or without --shots
    pg.click('[data-testid=autozoom]'); r = rows(pg)
    check('auto off on the 2 GB card: the zooms asked for, it no longer fits', r['topo']['z1'] == 15 and r['sat']['z1'] == 15
          and pg.get_attribute('[data-testid=cardfit]', 'data-fits') == '0' and pg.locator('[data-testid=lowered]').count() == 0)
    check('no page errors (auto zoom)', not errs, '; '.join(errs)[:300])
    ctx.close()

    # ================================================================ the box mode (e2e_maps.py's Birmingham box)
    S, W, N, E = 33.47, -86.86, 33.55, -86.76
    ctx, pg, errs = new(b)
    ticks(pg, ['AL'])
    for k, v in zip('SWNE', (S, W, N, E)): pg.fill(f'[data-testid=box-{k}]', str(v)); pg.press(f'[data-testid=box-{k}]', 'Enter')
    pg.wait_for_selector('[data-testid=estimate][data-states="0"]', timeout=10000)
    check('typing a box switches to the box, named HM again', pg.get_attribute('[data-testid=area-box]', 'aria-pressed') == 'true'
          and pg.input_value('[data-testid=packid]') == 'HM')
    layers(pg, {'topo': (12, 13), 'elev': (13, 13)})
    pg.set_input_files('[data-testid=towerfile]', towers); pg.wait_for_selector('[data-testid=towermsg]')
    with lock: asked.clear()
    log = build(pg)
    files3 = {k: base64.b64decode(v) for k, v in pg.evaluate(READ, 'HM').items()}
    rects, tiles = bmap(files3.get('TOPO.MAP', b'BMAP' + b'\0' * 60))
    full = {(z, rx + i, ry + j) for z, (rx, ry, nx, ny) in rects.items() for i in range(nx) for j in range(ny)}
    with lock: req = {(z, x, y) for l, z, x, y in asked if l == 'topo'}
    check('box: build done, every tile of the box asked for and in TOPO.MAP', 'DONE' in log and req == full and set(tiles) == full
          and rects.get(13) == (2119, 3284, 3, 3), f'{len(tiles)} tiles, z13 {rects.get(13)}')
    eo = os.path.join(T, 'ELEV.MAP')
    have = all(os.path.exists(os.path.join(a.cache, 'height', '13', str(y), f'{x}.jpg')) for x in range(2119, 2122) for y in range(3284, 3287))
    r = subprocess.run([sys.executable, os.path.join(TOOLS, 'mkelev.py'), '--bbox', f'{S},{W},{N},{E}', '--zoom', '13', '--out', eo, '--cache', a.cache],
                       capture_output=True, env=dict(os.environ, https_proxy='http://127.0.0.1:9', http_proxy='http://127.0.0.1:9'))
    check('box: ELEV.MAP = mkelev.py on the same tiles, byte for byte', have and r.returncode == 0 and files3.get('ELEV.MAP') == open(eo, 'rb').read(),
          f'cache complete: {have}, {len(files3.get("ELEV.MAP", b""))} bytes')
    pt = files3.get('PACK.TXT', b'').decode()
    check('box: PACK.TXT has the box, no states line', 'bbox S,W,N,E 33.4700,-86.8600,33.5500,-86.7600' in pt and 'the states' not in pt)
    check('no page errors (box)', not errs, '; '.join(errs)[:300])
    ctx.close()

    # ================================================================ screenshots, desktop and phone
    if a.shots:
        for tag, vp, mobile in (('desktop', (1280, 900), False), ('phone', (390, 844), True)):
            ctx, pg, errs = new(b, fsa=not mobile, vp=vp, mobile=mobile)
            pg.add_style_tag(content='header, nav { position: static !important; }')
            ticks(pg, ['AL', 'GA']); card(pg, 32); pg.wait_for_timeout(2500)
            pg.locator('[data-testid=statepicker]').screenshot(path=os.path.join(a.shots, f'states_{tag}.png'))
            pg.locator('[data-testid=mapmaker] section').nth(0).screenshot(path=os.path.join(a.shots, f'area_{tag}.png'))
            pg.locator('[data-testid=mapmaker] section').nth(1).screenshot(path=os.path.join(a.shots, f'layers_{tag}.png'))
            pg.locator('[data-testid=roadpacks]').screenshot(path=os.path.join(a.shots, f'roads_{tag}.png'))
            if mobile:
                w = pg.evaluate('() => document.documentElement.scrollWidth')
                wide = pg.evaluate('''() => Array.from(document.querySelectorAll('body *')).filter(e => e.getBoundingClientRect().right > 392 && e.getBoundingClientRect().width > 0)
                  .map(e => (e.dataset.testid || e.tagName) + ':' + Math.round(e.getBoundingClientRect().right)).slice(0, 8).join(' ')''')
                check('phone: no sideways scroll', w <= 392, f'{w}px {wide}')
            ctx.close()
        print('shots in', a.shots)
    b.close()
tile_hosts = [u for u in outside if 'nationalmap.gov' in u or 'amazonaws.com' in u]
check('no tile server asked (other hosts: blocked by the test browser\'s resolver)', not tile_hosts,
      ' '.join(sorted(set(tile_hosts)))[:300] or 'blocked: ' + ' '.join(sorted({urllib.parse.urlsplit(u).netloc for u in outside})))
srv.shutdown(); shutil.rmtree(T, ignore_errors=True)
print('map maker states e2e:', 'ALL PASS' if not fails else f'{fails} FAILED'); sys.exit(1 if fails else 0)
