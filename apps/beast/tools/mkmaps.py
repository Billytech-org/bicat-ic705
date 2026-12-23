#!/usr/bin/env python3
"""BillyBEAST map packs: Web-Mercator tiles -> one file per layer for the SD card (\\IC-705\\Apps\\TOPO.MAP ...).

  mkmaps.py --layer topo|sat|relief --bbox S,W,N,E --zoom 6-12 --out TOPO.MAP [--cache DIR] [--rate 4]

Sources (USGS National Map, public domain, US only; "no use restrictions"):
  topo   USGSTopo              roads, places, contours        sat    USGSImageryOnly   imagery (~1 m)
  relief USGSShadedReliefOnly  terrain shading
  height AWS Terrain Tiles (terrarium, worldwide; SRTM / 3DEP / ... , attribution: Mapzen / AWS Open Data): rendered
         here: colour by elevation (hypsometric tint) x our own hillshade -> an altitude map
Format v2 below; v3 (default, --format 3) differs only in the version and the tile body: see bmap3.py.
Format (little endian; the radio decodes a tile row by row straight into its ARGB4444 screen, no tile buffer):
  0   "BMAP" u16 version=2 u16 tile=256 u8 zmin u8 zmax u8 layer u8 0  char name[16]
  28  u32 palette_off u32 zoomtab_off  (pad to 64)
  palette: 256 x u16 ARGB4444 (a fixed 6x7x6 colour cube + 4 greys, so the radio needs no colour maths)
  zoomtab: per zoom zmin..zmax: u32 x0 y0 nx ny index_off
  index:   per tile (row-major) u32 offset of the tile, 0 = no tile
  tile:    256 x u32 row offsets (from the tile start), then the rows: PackBits (n<128: n+1 literals; n>128: 257-n repeats)
relief: a fixed contrast stretch (the same curve for every tile, no seams): USGS shaded relief is mostly near white.
"""
import argparse, io, math, os, struct, sys, time, urllib.request
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import bmap3
from PIL import Image

SRC = {'topo': 'USGSTopo', 'sat': 'USGSImageryOnly', 'relief': 'USGSShadedReliefOnly', 'height': None}
LAYER_ID = {'topo': 1, 'sat': 2, 'relief': 3, 'height': 4}
TERRARIUM = 'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png'
RAMP = [(-1e9, (70, 120, 200)), (0.5, (110, 160, 100)), (200, (150, 185, 110)), (600, (205, 200, 130)), (1100, (190, 150, 100)),
        (1700, (150, 120, 100)), (2400, (170, 170, 170)), (3200, (245, 245, 245))]
def height_render(png, z, y):
    import numpy as np
    a = np.asarray(Image.open(io.BytesIO(png)).convert('RGB'), dtype=np.float64)
    e = a[:, :, 0] * 256 + a[:, :, 1] + a[:, :, 2] / 256 - 32768
    lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (y + 0.5) / 2 ** z))))
    px = 156543.03 * math.cos(math.radians(lat)) / 2 ** z            # metres per pixel
    gy, gx = np.gradient(e, px); slope = np.arctan(np.hypot(gx, gy)); asp = np.arctan2(-gx, gy)
    az, alt = math.radians(315), math.radians(45)
    hs = np.clip(math.sin(alt) * np.cos(slope) + math.cos(alt) * np.sin(slope) * np.cos(az - asp), 0, 1)
    col = np.zeros(e.shape + (3,))
    for i in range(len(RAMP) - 1):
        lo, c0 = RAMP[i]; hi, c1 = RAMP[i + 1]; m = (e >= lo) & (e < hi)
        t = np.clip((e - max(lo, -100)) / (hi - max(lo, -100)), 0, 1)[..., None] if lo > -1e8 else np.zeros(e.shape + (1,))
        col[m] = (np.array(c0) * (1 - t) + np.array(c1) * t)[m]
    col[e >= RAMP[-1][0]] = RAMP[-1][1]
    shade = 0.45 + 0.55 * hs; shade[e <= 0.5] = 1.0
    return Image.fromarray(np.clip(col * shade[..., None], 0, 255).astype(np.uint8))

URL = 'https://basemap.nationalmap.gov/arcgis/rest/services/{s}/MapServer/tile/{z}/{y}/{x}'

def tile_xy(lat, lon, z):
    n = 2 ** z; x = (lon + 180) / 360 * n
    y = (1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * n
    return int(x), int(y)

def palette():
    cols = []
    for r in range(6):
        for g in range(7):
            for b in range(6):
                cols.append((r * 255 // 5, g * 255 // 6, b * 255 // 5))
    cols += [(64, 64, 64), (128, 128, 128), (192, 192, 192), (224, 224, 224)]
    return cols

def packbits(row):
    out = bytearray(); i = 0; n = len(row)
    while i < n:
        j = i
        while j < n and j - i < 128 and row[j] == row[i]: j += 1
        if j - i >= 3: out += bytes([257 - (j - i), row[i]]); i = j; continue
        j = i
        while j < n and j - i < 128 and not (j + 2 < n and row[j] == row[j + 1] == row[j + 2]): j += 1
        out += bytes([j - i - 1]) + bytes(row[i:j]); i = j
    return bytes(out)

REGIONS = {                                     # S, W, N, E
    'na':     (14.0, -170.0, 72.0, -50.0),       # North America incl. Alaska, Hawaii, Mexico, Central America, Canada
    'conus':  (24.0, -125.5, 49.5, -66.5),
    'alaska': (51.0, -170.0, 71.5, -129.0),
    'hawaii': (18.5, -160.5, 22.5, -154.5),
}

def _encode(args):
    """worker: tile image (from the cache) -> pack bytes, or None (missing / blank)"""
    layer, cache, z, x, y = args
    im = _get(layer, cache, z, x, y, 1)
    if im is None: return None
    if layer == 'relief': im = im.point(lambda v: max(0, min(255, int((v - 120) * 255 / 135))))
    q = im.quantize(palette=_PIMG, dither=Image.Dither.FLOYDSTEINBERG).tobytes()
    if FORMAT == 3: return bmap3.encode_tile(q)
    rows = [packbits(q[r * 256:(r + 1) * 256]) for r in range(256)]
    off = 1024; offs = []
    for r in rows: offs.append(off); off += len(r)
    return struct.pack('<256I', *offs) + b''.join(rows)

def _cfile(layer, cache, z, x, y): return os.path.join(cache, layer, str(z), str(y), f'{x}.jpg')
def _get(layer, cache, z, x, y, depth):
    cf = _cfile(layer, cache, z, x, y)
    if os.path.exists(cf):
        data = open(cf, 'rb').read()
        return height_render(data, z, y) if layer == 'height' else Image.open(io.BytesIO(data)).convert('RGB').resize((256, 256))
    if depth <= 0 or not os.path.exists(cf + '.404'): return None
    kids = [_get(layer, cache, z + 1, 2 * x + dx, 2 * y + dy, depth - 1) for dy in (0, 1) for dx in (0, 1)]
    if not any(kids): return None
    im = Image.new('RGB', (512, 512))
    for i, k in enumerate(kids):
        if k: im.paste(k, ((i % 2) * 256, (i // 2) * 256))
    return im.resize((256, 256), Image.LANCZOS)

_PIMG = None; FORMAT = 3
def _init_pal(fmt=3):
    global _PIMG, FORMAT
    FORMAT = fmt
    pal = palette(); _PIMG = Image.new('P', (1, 1)); flat = [c for rgb in pal for c in rgb]; _PIMG.putpalette(flat + [0] * (768 - len(flat)))

def main():
    import threading
    from concurrent.futures import ThreadPoolExecutor
    from multiprocessing import Pool
    a = argparse.ArgumentParser(); a.add_argument('--layer', required=True, choices=SRC)
    a.add_argument('--bbox', help='S,W,N,E'); a.add_argument('--region', choices=REGIONS)
    a.add_argument('--zoom', default='8-12'); a.add_argument('--out', required=True); a.add_argument('--cache', default='/tmp/beast_tiles')
    a.add_argument('--rate', type=float, default=0, help='downloads per second (default: USGS 8, AWS terrain 20)')
    a.add_argument('--format', type=int, default=3, choices=(2, 3), help='3: deflate bands (BEAST 2026-12+), 2: PackBits rows')
    a.add_argument('--threads', type=int, default=8); a.add_argument('--procs', type=int, default=os.cpu_count() or 4)
    g = a.parse_args()
    S, W, N, E = REGIONS[g.region] if g.region else (float(v) for v in g.bbox.split(','))
    z0, z1 = (int(v) for v in g.zoom.split('-')); rate = g.rate or (20.0 if g.layer == 'height' else 8.0)
    # ---- pass 1: download (resumable: the cache keeps tiles and .404 markers)
    grid = []
    for z in range(z0, z1 + 1):
        x0, y0 = tile_xy(N, W, z); x1, y1 = tile_xy(S, E, z); grid.append((z, x0, y0, x1 - x0 + 1, y1 - y0 + 1))
    need = [(z, x, y) for z, x0, y0, nx, ny in grid for y in range(y0, y0 + ny) for x in range(x0, x0 + nx)]
    if g.layer == 'relief':                      # USGS relief lacks some levels: children of those come from z+1
        pass
    lock = threading.Lock(); st = {'next': time.time(), 'fetched': 0, 'missing': 0, 'cached': 0}
    def fetch(t):
        z, x, y = t; cf = _cfile(g.layer, g.cache, z, x, y)
        if os.path.exists(cf) or os.path.exists(cf + '.404'):
            with lock: st['cached'] += 1
            return os.path.exists(cf)
        with lock: slot = st['next'] = max(st['next'] + 1.0 / rate, time.time()); 
        d = slot - time.time()
        if d > 0: time.sleep(d)
        url = TERRARIUM.format(z=z, x=x, y=y) if g.layer == 'height' else URL.format(s=SRC[g.layer], z=z, y=y, x=x)
        data = b''
        for attempt in range(3):
            try: data = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'BillyBEAST-mkmaps/0.2'}), timeout=40).read(); break
            except urllib.error.HTTPError as e:
                if e.code in (404, 400): break
                time.sleep(2 + 3 * attempt)
            except Exception: time.sleep(2 + 3 * attempt)
        os.makedirs(os.path.dirname(cf), exist_ok=True)
        if data: open(cf + '.part', 'wb').write(data); os.replace(cf + '.part', cf)
        else: open(cf + '.404', 'wb').close()
        with lock:
            st['fetched'] += 1; st['missing'] += not data
            if st['fetched'] % 1000 == 0: print(f'  {g.layer}: {st["fetched"]} downloaded, {st["missing"]} missing, {st["cached"]} cached / {len(need)}', flush=True)
        return bool(data)
    with ThreadPoolExecutor(g.threads) as ex: have = list(ex.map(fetch, need))
    # missing parents (e.g. USGS relief z9): fetch their children one level down
    kids = [(z + 1, 2 * x + dx, 2 * y + dy) for (z, x, y), h in zip(need, have) if not h for dy in (0, 1) for dx in (0, 1)]
    if kids and g.layer == 'relief':
        with ThreadPoolExecutor(g.threads) as ex: list(ex.map(fetch, kids))
    print(f'  download done: {st["fetched"]} fetched ({st["missing"]} missing), {st["cached"]} cached', flush=True)
    # ---- pass 2: encode in parallel, stream into the pack, index last
    pal = palette(); argb = [0xF000 | (r >> 4) << 8 | (gg >> 4) << 4 | (b >> 4) for r, gg, b in pal] + [0xF000] * (256 - len(pal))
    pal_off = 64; zt_off = pal_off + 512; pos = zt_off + 20 * len(grid); ztab = b''; idx_pos = []
    for z, x0, y0, nx, ny in grid: ztab += struct.pack('<5I', x0, y0, nx, ny, pos); idx_pos.append(pos); pos += 4 * nx * ny
    hdr = bytearray(64)
    struct.pack_into('<4sHHBBBB16sII', hdr, 0, b'BMAP', g.format, 256, z0, z1, LAYER_ID[g.layer], 16 if g.format == 3 else 0, g.layer.upper().encode()[:16], pal_off, zt_off)
    tmp = g.out + '.part'; f = open(tmp, 'wb'); f.write(bytes(hdr) + struct.pack('<256H', *argb) + ztab); f.write(bytes(pos - f.tell()))
    index = [0] * len(need); n_ok = 0
    with Pool(g.procs, initializer=_init_pal, initargs=(g.format,)) as pool:
        for i, blob in enumerate(pool.imap(_encode, [(g.layer, g.cache) + t for t in need], chunksize=8)):
            if blob:
                if f.tell() + len(blob) > 0xFFFFFFFF:                   # 32-bit offsets, and FAT32's 4 GiB file limit
                    f.close(); os.remove(tmp)
                    raise SystemExit(f'{g.out}: over 4 GiB at tile {i + 1} of {len(need)} - FAT32 and BMAP offsets stop at 4 GiB; build fewer zooms (e.g. --zoom {z0}-{z1 - 1}) or a smaller area')
                index[i] = f.tell(); f.write(blob); n_ok += 1
            if (i + 1) % 5000 == 0: print(f'  encoded {i + 1} / {len(need)}', flush=True)
    k = 0
    for (z, x0, y0, nx, ny), ip in zip(grid, idx_pos):
        f.seek(ip); f.write(struct.pack(f'<{nx * ny}I', *index[k:k + nx * ny])); k += nx * ny
    f.close(); os.replace(tmp, g.out)
    for z, x0, y0, nx, ny in grid: print(f'  z{z}: {nx} x {ny}')
    print(f'{g.out}: {os.path.getsize(g.out) / 1e6:.1f} MB, {n_ok} tiles of {len(need)} ({st["fetched"]} downloaded)')

if __name__ == '__main__':
    main()
