#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""End-to-end test of the billytech.org BillyBEAST map maker (/ham/icom/ic705/maps/) in headless Chromium, with the
real tile sources (USGS, AWS: needs the internet).

    python3 tests/installer/e2e_maps.py --www SITE_OUT_DIR [--url https://billytech.org] [--shots DIR]

Run 1, a browser that writes to a folder (File System Access; the folder is the page's private storage, OPFS, since a
headless browser has no folder picker): a small Birmingham AL box, TOPO z12-13, RELIEF z10-11, HEIGHT z12-13,
ELEV z13, two towers and an FAA file with one structure. Checks:
  ELEV.MAP byte-identical to mkelev.py on the same box (so the browser decodes terrain PNGs exactly);
  HEIGHT tiles byte-identical to beastmaps.js in node on Pillow-decoded pixels (same chain, same bytes);
  every tile of every pack: 16 bands that inflate (512-byte window) to 4096 indices;
  RPT.TXT: ground = mkrpt.ground, antenna heights O / DOF:<ft> / EST; PACK.TXT;
  line of sight on the page = beast.c's algorithm in Python on the ELEV.MAP from mkelev.py.
Run 2, a browser without File System Access: ELEV.MAP comes as a download, identical to run 1's.
"""
import argparse, base64, functools, http.server, io, json, math, os, struct, subprocess, sys, tempfile, threading, zlib
from playwright.sync_api import sync_playwright
HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
TOOLS = os.path.join(REPO, 'apps', 'beast', 'tools'); sys.path.insert(0, TOOLS)
import numpy as np
from PIL import Image
import mkrpt

ap = argparse.ArgumentParser(); ap.add_argument('--www'); ap.add_argument('--url'); ap.add_argument('--shots')
ap.add_argument('--cache', default='<work>/recordings/map_tiles')
a = ap.parse_args()
PAKO = os.environ.get('PAKO', '<site>/node_modules/pako')
S, W, N, E = 33.47, -86.86, 33.55, -86.76
T = tempfile.mkdtemp(prefix='bm_e2e_'); fails = 0
def check(name, ok, detail=''):
    global fails
    fails += not ok; print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}', flush=True)

class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *x): pass
if a.url: base = a.url.rstrip('/')
else:
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=a.www))
    threading.Thread(target=srv.serve_forever, daemon=True).start(); base = f'http://127.0.0.1:{srv.server_port}'

towers = os.path.join(T, 'towers.csv')
open(towers, 'w').write('Frequency,Offset,PL,Callsign,Latitude,Longitude,Antenna Height (m),City\n'
                        '146.880,-0.6,88.5,N0CALL,33.4900,-86.8000,60,Testville\n'
                        '444.100,+5,,N0CALL,33.5300,-86.7800,,Otherplace\n')
dof = os.path.join(T, 'DOF.CSV')                         # one structure 100 m from the second tower, 300 ft
open(dof, 'w').write('OAS,VERIFIED STATUS,COUNTRY,STATE,CITY,LATDEG,LATMIN,LATSEC,LATDEC,LONDEG,LONMIN,LONSEC,LONDEC,TYPE,QUANTITY,AGL,AMSL\n'
                     '01-000001,O,US,AL,TEST,33,31,0,33.5309,86,46,48,-86.7800,TOWER,1,300,1100\n'
                     '01-000002,O,US,AL,TEST,33,31,0,33.5000,86,46,48,-86.7000,TOWER,1,999,1500\n')
ME = (33.515, -86.845)

def page_setup(pg):
    pg.goto(base + '/ham/icom/ic705/maps/')
    pg.wait_for_selector('[data-testid=map]', timeout=30000)
    for k, v in zip('SWNE', (S, W, N, E)): pg.fill(f'[data-testid=box-{k}]', str(v)); pg.press(f'[data-testid=box-{k}]', 'Enter')

def set_layers(pg, on):
    for k in ('topo', 'sat', 'relief', 'height', 'elev'):
        if pg.is_checked(f'[data-testid=layer-{k}]') != (k in on): pg.click(f'[data-testid=layer-{k}]')
    for k, (z0, z1) in on.items():
        if k == 'elev': pg.fill('[data-testid=z-elev]', str(z0)); continue
        pg.fill(f'[data-testid=z0-{k}]', str(z0)); pg.fill(f'[data-testid=z1-{k}]', str(z1))

def wait_done(pg, t=900000):
    pg.wait_for_function("(document.querySelector('[data-testid=log]')||{innerText:''}).innerText.match(/DONE|STOPPED|Cancelled/)", timeout=t)
    return pg.inner_text('[data-testid=log]')

READ_OPFS = """async () => { const out = {}; let d = await navigator.storage.getDirectory();
  for (const p of ['card', 'IC-705', 'Apps', 'MAPS', 'HM']) d = await d.getDirectoryHandle(p);
  for await (const [n, h] of d.entries()) { const b = new Uint8Array(await (await h.getFile()).arrayBuffer()); let s = '';
    for (let i = 0; i < b.length; i += 32768) s += String.fromCharCode.apply(null, b.subarray(i, i + 32768)); out[n] = btoa(s); }
  return out; }"""

def tiles_of(pk):                                        # BMAP v3 -> [(z, x, y, bytes)]
    zt = struct.unpack_from('<I', pk, 32)[0]; out = []
    for i, z in enumerate(range(pk[8], pk[9] + 1)):
        x0, y0, nx, ny, io_ = struct.unpack_from('<5I', pk, zt + 20 * i)
        for k in range(nx * ny):
            off = struct.unpack_from('<I', pk, io_ + 4 * k)[0]
            if off:
                b = struct.unpack_from('<17I', pk, off); out.append((z, x0 + k % nx, y0 + k // nx, pk[off:off + b[16]]))
    return out

def los_py(elev, me, ant, tw, h1alt):                    # beast.c draw_los on ELEV.MAP (mkelev.py output)
    n, z = struct.unpack_from('<H', elev, 6)[0], elev[8]; x0, y0, nx, ny, idx = struct.unpack_from('<5I', elev, 12)
    def at(la, lo):
        gx = (lo + 180) / 360 * 2 ** z; s = math.sin(max(-1.484, min(1.484, math.radians(la))))
        gy = (0.5 - 0.5 * math.log((1 + s) / (1 - s)) / (2 * math.pi)) * 2 ** z; tx, ty = int(gx), int(gy)
        if not (x0 <= tx < x0 + nx and y0 <= ty < y0 + ny): return None
        off = struct.unpack_from('<I', elev, idx + 4 * ((ty - y0) * nx + tx - x0))[0]
        if not off: return None
        return struct.unpack_from('<h', elev, off + 2 * (int((gy - ty) * n) * n + int((gx - tx) * n)))[0]
    p1, p2, dl = math.radians(me[0]), math.radians(tw[0]), math.radians(tw[1] - me[1])
    D = 2 * 6371 * math.asin(math.sqrt(math.sin((p2 - p1) / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2)) * 1000
    g0, g1 = at(*me), at(*tw); h0 = g0 + ant; h1 = g1 + 2
    if h1alt > g1 + 2: h1 = h1alt
    worst, blocked, fres = 1e9, False, False
    for k in range(120):
        f = k / 119; d = f * D; e = at(me[0] + (tw[0] - me[0]) * f, me[1] + (tw[1] - me[1]) * f); e = 0 if e is None else e
        c = h0 + (h1 - h0) * f - (e + d * (D - d) / (2 * 1.3333 * 6371000)); r1 = math.sqrt(2.0763 * d * (D - d) / D)
        if 0 < k < 119:
            blocked |= c < 0; fres |= c >= 0 and c < 0.6 * r1; worst = min(worst, c)
    return dict(km=D / 1000, h0=h0, h1=h1, worst=worst, verdict='BLOCKED by terrain' if blocked else 'Fresnel zone obstructed (weaker)' if fres else 'CLEAR line of sight')

with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox'])
    # ---------------------------------------------------------------- run 1: File System Access (OPFS)
    ctx = b.new_context(viewport={'width': 1200, 'height': 1000})
    ctx.add_init_script("window.showDirectoryPicker = async () => (await navigator.storage.getDirectory()).getDirectoryHandle('card', {create: true});")
    pg = ctx.new_page(); errs = []; pg.on('pageerror', lambda e: errs.append(str(e)))
    page_setup(pg)
    set_layers(pg, {'topo': (12, 13), 'relief': (10, 11), 'height': (12, 13), 'elev': (13, 13)})
    est = pg.inner_text('[data-testid=estimate]')
    check('estimate shown for the box', 'ELEV.MAP' in est and 'TOPO.MAP' in est and 'SAT.MAP' not in est, est.replace('\n', ' | ')[:160])
    pg.set_input_files('[data-testid=towerfile]', towers); pg.wait_for_selector('[data-testid=towermsg]')
    pg.set_input_files('[data-testid=doffile]', dof); pg.wait_for_function("(document.querySelector('[data-testid=dofmsg]')||{innerText:''}).innerText.includes('FAA file')")
    check('tower list and FAA file read', '2 towers' in pg.inner_text('[data-testid=towermsg]') and '1 towers' not in pg.inner_text('[data-testid=dofmsg]'),
          pg.inner_text('[data-testid=towermsg]') + ' / ' + pg.inner_text('[data-testid=dofmsg]'))
    pg.click('[data-testid=build]')
    log = wait_done(pg)
    check('build finished', 'DONE' in log, log.replace('\n', ' | ')[-300:])
    if a.shots: os.makedirs(a.shots, exist_ok=True); pg.screenshot(path=os.path.join(a.shots, 'maps_build.png'), full_page=True)
    files = {k: base64.b64decode(v) for k, v in pg.evaluate(READ_OPFS).items()}
    check('files in IC-705/Apps/MAPS/HM', sorted(files) == ['ELEV.MAP', 'HEIGHT.MAP', 'PACK.TXT', 'RELIEF.MAP', 'RPT.TXT', 'TOPO.MAP'], ' '.join(f'{k}:{len(v)}' for k, v in sorted(files.items())))
    # ELEV: byte-identical to mkelev.py
    eo = os.path.join(T, 'ELEV.MAP')
    subprocess.run([sys.executable, os.path.join(TOOLS, 'mkelev.py'), '--bbox', f'{S},{W},{N},{E}', '--zoom', '13', '--out', eo, '--cache', a.cache], check=True, capture_output=True)
    py_elev = open(eo, 'rb').read()
    check('ELEV.MAP = mkelev.py, byte for byte', files.get('ELEV.MAP') == py_elev, f'{len(files.get("ELEV.MAP", b""))} vs {len(py_elev)} bytes')
    # every tile decodes
    for name in ('TOPO.MAP', 'RELIEF.MAP', 'HEIGHT.MAP'):
        pk = files.get(name, b''); ok = pk[:4] == b'BMAP' and pk[4] == 3; tl = tiles_of(pk) if ok else []
        for z, x, y, t in tl:
            o = struct.unpack_from('<17I', t)
            for i in range(16):
                d = zlib.decompressobj(-9); ok &= len(d.decompress(t[o[i]:o[i + 1]]) + d.flush()) == 4096
        check(f'{name}: v3 header, every tile 16 bands x 4096 indices', ok and len(tl) > 0, f'{len(tl)} tiles, z{pk[8]}-{pk[9]}' if ok else '')
    # HEIGHT tiles: same bytes as beastmaps.js in node on Pillow's decode of the same terrarium PNG
    same = n = 0
    for z, x, y, t in tiles_of(files.get('HEIGHT.MAP', b'BMAP')):
        f = os.path.join(a.cache, 'height', str(z), str(y), f'{x}.jpg')
        if not os.path.exists(f) or n >= 6: continue
        rf = os.path.join(T, 'r.bin'); open(rf, 'wb').write(np.asarray(Image.open(f).convert('RGBA'), np.uint8).tobytes())
        nb = lambda c, **k: subprocess.run(['node', os.path.join(HERE, 'beastmaps_node.js'), c, json.dumps(k)], check=True, capture_output=True, env=dict(os.environ, PAKO=PAKO))
        nb('height', rgba=rf, z=z, y=y, out=os.path.join(T, 'h.bin')); nb('quantize', rgba=os.path.join(T, 'h.bin'), out=os.path.join(T, 'q.bin'))
        nb('encode', q=os.path.join(T, 'q.bin'), out=os.path.join(T, 'e.bin'))
        n += 1; same += open(os.path.join(T, 'e.bin'), 'rb').read() == t
    check('HEIGHT tiles = node on the same terrain pixels (browser decode exact)', n > 0 and same == n, f'{same}/{n}')
    # RPT.TXT
    rows = [l.split(',') for l in files.get('RPT.TXT', b'').decode().split('\r\n') if l and not l.startswith('#')]
    g = [round(mkrpt.ground(float(r[4]), float(r[5]), os.path.join(a.cache, 'terrarium13'))) for r in rows]
    check('RPT.TXT: 2 towers, ground = mkrpt.ground', len(rows) == 2 and [int(r[6]) for r in rows] == g, f'{[r[6] for r in rows]} vs {g}')
    check('RPT.TXT: your height (O) and the FAA structure (DOF:300 = 91 m)', rows and rows[0][7:9] == ['60', 'O'] and rows[1][7:9] == ['91', 'DOF:300'],
          ' | '.join(','.join(r) for r in rows))
    pt = files.get('PACK.TXT', b'').decode()
    check('PACK.TXT: box, files, sources', 'bbox S,W,N,E 33.4700,-86.8600,33.5500,-86.7600' in pt and 'ELEV.MAP  ELEV  13' in pt and 'USGS' in pt, pt.splitlines()[-1] if pt else '')
    # line of sight on the page vs beast.c's algorithm in Python
    for k, v in (('lat', ME[0]), ('lon', ME[1])): pg.fill(f'[data-testid=me-{k}]', str(v)); pg.press(f'[data-testid=me-{k}]', 'Enter')
    pg.check('[data-testid=towers] tbody tr:nth-child(1) input[type=radio]')
    pg.click('[data-testid=los]'); pg.wait_for_selector('[data-testid=losresult]', timeout=60000)
    got = json.loads(pg.get_attribute('[data-testid=losresult]', 'data-los'))
    r0 = rows[0]; want = los_py(py_elev, ME, 2, (float(r0[4]), float(r0[5])), int(r0[6]) + int(r0[7]))
    check('LOS on the page = beast.c algorithm on mkelev.py ELEV.MAP', got['verdict'] == want['verdict'] and abs(got['worst'] - want['worst']) < 0.01
          and abs(got['h1'] - want['h1']) < 1e-6 and abs(got['km'] - want['km']) < 1e-6, f'{got["verdict"]}, {got["km"]:.2f} km, worst {got["worst"]:.2f} m (py {want["worst"]:.2f})')
    check('profile chart drawn', pg.query_selector('[data-testid=profile] svg path') is not None)
    if a.shots: pg.locator('[data-testid=losresult]').screenshot(path=os.path.join(a.shots, 'maps_los.png'))
    check('no page errors (run 1)', not errs, '; '.join(errs)[:300])
    ctx.close()
    # ---------------------------------------------------------------- run 2: no File System Access -> downloads
    ctx = b.new_context(viewport={'width': 1200, 'height': 1000}, accept_downloads=True)
    ctx.add_init_script("delete Window.prototype.showDirectoryPicker; delete window.showDirectoryPicker;")
    pg = ctx.new_page(); errs = []; pg.on('pageerror', lambda e: errs.append(str(e)))
    page_setup(pg); set_layers(pg, {'elev': (13, 13)})
    got = {}
    pg.on('download', lambda d: got.__setitem__(d.suggested_filename, d))
    check('fallback button', 'download' in pg.inner_text('[data-testid=build]').lower(), pg.inner_text('[data-testid=build]'))
    pg.click('[data-testid=build]'); log = wait_done(pg)
    pg.wait_for_timeout(1000)
    paths = {k: d.path() for k, d in got.items()}
    check('downloads: ELEV.MAP and PACK.TXT', sorted(paths) == ['ELEV.MAP', 'PACK.TXT'], ' '.join(sorted(paths)) + ' | ' + log.replace('\n', ' | ')[-160:])
    check('downloaded ELEV.MAP = run 1 = mkelev.py', 'ELEV.MAP' in paths and open(paths['ELEV.MAP'], 'rb').read() == py_elev)
    check('no page errors (run 2)', not errs, '; '.join(errs)[:300])
    b.close()
print('map maker e2e:', 'ALL PASS' if not fails else f'{fails} FAILED'); sys.exit(1 if fails else 0)
