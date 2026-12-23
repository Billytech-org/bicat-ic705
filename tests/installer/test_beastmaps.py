#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The browser map maker (installer/beastmaps.js) against the PC tools it stands in for (apps/beast/tools/mkmaps.py,
bmap3.py, mkelev.py, mkrpt.py) and against beast.c's line of sight, on cached tiles (no download when the cache has
them).   python3 tests/installer/test_beastmaps.py [--cache DIR]
"""
import io, json, os, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
TOOLS = os.path.join(REPO, 'apps', 'beast', 'tools'); sys.path.insert(0, TOOLS)
import numpy as np
from PIL import Image
import mkmaps, bmap3

CACHE = sys.argv[sys.argv.index('--cache') + 1] if '--cache' in sys.argv else '<work>/recordings/map_tiles'
PAKO = os.environ.get('PAKO', '<site>/node_modules/pako')
BOX = (33.47, -86.86, 33.55, -86.76)                    # Birmingham AL: S, W, N, E (inside the Alabama cache)
T = tempfile.mkdtemp(prefix='bmtest_'); fails = 0

def check(name, ok, detail=''):
    global fails
    print(('PASS  ' if ok else 'FAIL  ') + name + ('  ' + detail if detail else '')); fails += not ok

def node(cmd, **a):
    r = subprocess.run(['node', os.path.join(HERE, 'beastmaps_node.js'), cmd, json.dumps(a)], capture_output=True, text=True,
                       env=dict(os.environ, PAKO=PAKO))
    if r.returncode: raise SystemExit(r.stderr[-2000:])
    return json.loads(r.stdout or '{}')

def rgba(im):
    return np.asarray(im.convert('RGBA'), dtype=np.uint8).tobytes()

# 1. palette
pal = mkmaps.palette(); argb = [0xF000 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4) for r, g, b in pal]
check('palette = mkmaps.palette (256 x ARGB4444)', node('palette')['argb'] == argb)

# 2. a real mkmaps pack (from the cache) and the JS head for the same box
S, W, N, E = BOX; py_pack = os.path.join(T, 'TOPO.MAP')
r = subprocess.run([sys.executable, os.path.join(TOOLS, 'mkmaps.py'), '--layer', 'topo', '--bbox', f'{S},{W},{N},{E}', '--zoom', '10-12',
                    '--out', py_pack, '--cache', CACHE, '--procs', '2'], capture_output=True, text=True)
if r.returncode: raise SystemExit(r.stdout + r.stderr)
pk = open(py_pack, 'rb').read()
h = node('head', layer='topo', S=S, W=W, N=N, E=E, z0=10, z1=12, out=os.path.join(T, 'head.bin'))
jh = open(os.path.join(T, 'head.bin'), 'rb').read()
check('BMAP header + palette + zoom table = mkmaps.py', pk[:len(jh)] == jh, f'{len(jh)} bytes, data from {h["dataStart"]}')
zt = struct.unpack_from('<I', pk, 32)[0]; z0, z1 = pk[8], pk[9]
tiles = []
for i, z in enumerate(range(z0, z1 + 1)):
    x0, y0, nx, ny, io_ = struct.unpack_from('<5I', pk, zt + 20 * i)
    check(f'z{z} index position', io_ == h['idxPos'][i])
    for k in range(nx * ny):
        off = struct.unpack_from('<I', pk, io_ + 4 * k)[0]
        if off: tiles.append((z, x0 + k % nx, y0 + k // nx, off))

# 3. tile body: same palette indices -> byte-identical v3 tile (pako = zlib), also = the tile in the mkmaps pack
mkmaps._init_pal(3); same = 0; agree = []; errj = []; errp = []
for z, x, y, off in tiles[:12]:
    im = mkmaps._get('topo', CACHE, z, x, y, 1)
    q = im.quantize(palette=mkmaps._PIMG, dither=Image.Dither.FLOYDSTEINBERG).tobytes()
    qf = os.path.join(T, 'q.bin'); open(qf, 'wb').write(q)
    node('encode', q=qf, out=os.path.join(T, 'enc.bin')); jt = open(os.path.join(T, 'enc.bin'), 'rb').read()
    same += jt == bmap3.encode_tile(q) and pk[off:off + len(jt)] == jt
    # JS dither on the same pixels: index agreement and colour error against the source (vs Pillow's)
    rf = os.path.join(T, 'rgba.bin'); open(rf, 'wb').write(rgba(im))
    node('quantize', rgba=rf, out=os.path.join(T, 'qj.bin')); qj = np.frombuffer(open(os.path.join(T, 'qj.bin'), 'rb').read(), np.uint8)
    qp = np.frombuffer(q, np.uint8); src = np.asarray(im.convert('RGB'), np.float64).reshape(-1, 3); P = np.array(pal, np.float64)
    agree.append((qj == qp).mean())
    blur = lambda a: a.reshape(256, 256, 3).reshape(64, 4, 64, 4, 3).mean(axis=(1, 3))      # dithering is judged at 4x4
    errj.append(np.abs(blur(P[qj]) - blur(src)).mean()); errp.append(np.abs(blur(P[qp]) - blur(src)).mean())
nt = len(tiles[:12]); check(f'v3 tile bytes = bmap3.encode_tile = the mkmaps pack ({nt} tiles)', nt and same == nt, f'{same}/{nt}')
check('JS dither as close to the source as Pillow\'s (4x4 mean error)', np.mean(errj) <= np.mean(errp) * 1.15 + 0.5,
      f'JS {np.mean(errj):.2f} vs Pillow {np.mean(errp):.2f}; same index {np.mean(agree) * 100:.0f} %')

# 4. HEIGHT render and ELEV cells on terrarium tiles
z = 13; (x0, y0), (x1, y1) = mkmaps.tile_xy(N, W, z), mkmaps.tile_xy(S, E, z)
hp = [os.path.join(CACHE, 'height', str(z), str(y), f'{x}.jpg') for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)]
have = [p for p in hp if os.path.exists(p)]
check('terrain tiles in the cache for the box', len(have) == len(hp), f'{len(have)}/{len(hp)} at z{z}')
p0 = have[0]; ty = int(p0.split(os.sep)[-2]); raw = open(p0, 'rb').read()
rf = os.path.join(T, 'terr.bin'); open(rf, 'wb').write(rgba(Image.open(io.BytesIO(raw))))
node('height', rgba=rf, z=z, y=ty, out=os.path.join(T, 'h.bin'))
hj = np.frombuffer(open(os.path.join(T, 'h.bin'), 'rb').read(), np.uint8).reshape(256, 256, 4)[:, :, :3].astype(int)
hpy = np.asarray(mkmaps.height_render(raw, z, ty), dtype=int)
check('HEIGHT render = mkmaps.height_render (+-1 per channel)', np.abs(hj - hpy).max() <= 1, f'max diff {np.abs(hj - hpy).max()}')
eo = os.path.join(T, 'ELEV.MAP')
r = subprocess.run([sys.executable, os.path.join(TOOLS, 'mkelev.py'), '--bbox', f'{S},{W},{N},{E}', '--zoom', str(z), '--out', eo,
                    '--cache', CACHE], capture_output=True, text=True)
if r.returncode: raise SystemExit(r.stdout + r.stderr)
nx, ny = x1 - x0 + 1, y1 - y0 + 1
node('elevhead', z=z, x0=x0, y0=y0, nx=nx, ny=ny, n=64, out=os.path.join(T, 'eh.bin'))
body = bytearray(); index = []; pos = 64 + 4 * nx * ny
for y in range(y0, y1 + 1):
    for x in range(x0, x1 + 1):
        f = os.path.join(CACHE, 'height', str(z), str(y), f'{x}.jpg')
        open(rf, 'wb').write(rgba(Image.open(f)))
        node('elev', rgba=rf, n=64, out=os.path.join(T, 'e.bin')); t = open(os.path.join(T, 'e.bin'), 'rb').read()
        index.append(pos + len(body)); body += t
js_elev = open(os.path.join(T, 'eh.bin'), 'rb').read() + struct.pack(f'<{len(index)}I', *index) + bytes(body)
check('ELEV.MAP byte-identical to mkelev.py', js_elev == open(eo, 'rb').read(), f'{len(js_elev)} bytes, {nx} x {ny} tiles')

# 5. line of sight (beast.c draw_los) on synthetic terrain
me = {'lat': 33.0, 'lon': -87.0, 'ant': 2}; tw = {'lat': 33.0, 'lon': -86.8, 'ground_m': 100, 'ant_agl_m': 30}
r = node('los', me=me, tower=tw, flat=100)
D = r['km'] * 1000; bulge = D * D / 4 / (2 * 1.3333 * 6371000)
check('LOS flat ground, 2 m mast: not blocked, Fresnel-obstructed near the low end (as beast.c says)',
      not r['blocked'] and r['fres'] and abs(r['km'] - 18.65) < 0.1 and r['brg'] == 90, f'{r["km"]:.2f} km, brg {r["brg"]}, mid-path bulge {bulge:.1f} m')
r = node('los', me=dict(me, ant=60), tower=dict(tw, ant_agl_m=120), flat=100)
check('LOS flat ground, 60 m and 120 m masts: CLEAR', r['verdict'] == 'CLEAR line of sight', f'worst clearance {r["worst"]:.1f} m')
r = node('los', me=me, tower=tw, flat=100, ridge={'lon': -86.9, 'w': 0.005, 'h': 125})
check('LOS ridge above the path: blocked', r['blocked'] and r['verdict'] == 'BLOCKED by terrain', f'worst {r["worst"]:.1f} m')
r = node('los', me=me, tower=tw, flat=100, ridge={'lon': -86.9, 'w': 0.005, 'h': 110})
check('LOS ridge inside 60 % of the Fresnel zone: weaker', not r['blocked'] and r['fres'], f'worst {r["worst"]:.1f} m')
r = node('los', me=me, tower=dict(tw, ant_agl_m=0), flat=100)
check('LOS tower antenna below ground+2 m: uses ground+2 (beast.c)', abs(r['h1'] - 102) < 1e-6)
r = node('los', me=me, tower={'lat': 37.0, 'lon': -87.0, 'ground_m': 0, 'ant_agl_m': 0}, flat=0)
check('LOS over 400 km refused', 'error' in r and '400 km' in r['error'])

# 6. towers: RPT.TXT line format (mkrpt.py) and FAA snapping
dof = [[33.0005, -86.8003, 400, 900]]
txt = node('rpt', towers=[{'freq': 146.94, 'offset': -0.6, 'tone': '88.5', 'call': 'n0call', 'lat': 33.0, 'lon': -86.8, 'place': 'Town, AL'},
                          {'freq': 444.1, 'offset': 5, 'call': 'N0CALL', 'lat': 33.2, 'lon': -86.8},
                          {'freq': 147.0, 'offset': 0.6, 'call': 'N0CALL', 'lat': 33.3, 'lon': -86.8, 'ant_agl_m': 45}], dof=dof, ground=180)['text']
rows = sorted((l for l in txt.split('\r\n') if l and not l.startswith('#')), key=lambda l: (l[:3] != '146', l[:3] != '444'))
ref = f'{146.94:.4f},{-0.6:+.3f},88.5,N0CALL,{33.0:.6f},{-86.8:.6f},180,{round(400 * 0.3048)},DOF:400,Town  AL'
check('RPT.TXT line = mkrpt.py format, FAA structure within 250 m', rows[0] == ref, rows[0])
check('no structure nearby: EST 30 m; height given: source O', rows[1].endswith(',30,EST,') and ',45,O,' in rows[2], f'{rows[1]} | {rows[2]}')
check('CRLF line ends', txt.count('\r\n') == len(txt.split('\r\n')) - 1)
al = '<work>/carddata/AL/RPT.TXT'
if os.path.exists(al):
    t = open(al, encoding='latin-1').read(); n = len([l for l in t.splitlines() if l.strip() and not l.startswith('#')])
    got = node('parse', text=t)['rows']
    check('an existing RPT.TXT reads back row for row', len(got) == n and got[0]['source'], f'{len(got)}/{n}')
got = node('parse', text='Frequency,Offset,PL,Callsign,Latitude,Longitude,City\n146.94,-0.6,88.5,N0CALL,33.1,-86.7,Somewhere\n')['rows']
check('a CSV with a header (RepeaterBook-like names) reads', len(got) == 1 and got[0]['call'] == 'N0CALL' and got[0]['tone'] == '88.5')

print('beastmaps tests:', 'ALL PASS' if not fails else f'{fails} FAILED'); sys.exit(1 if fails else 0)
