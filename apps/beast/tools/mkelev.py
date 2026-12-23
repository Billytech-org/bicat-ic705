#!/usr/bin/env python3
"""BillyBEAST elevation pack (ELEV.MAP) for tap-to-read ground height and radio line-of-sight profiles.

  mkelev.py --bbox S,W,N,E --out ELEV.MAP [--zoom 12] [--n 64] [--cache DIR]

Source: AWS Terrain Tiles (terrarium; SRTM / USGS 3DEP / ...; attribution Mapzen / AWS Open Data), worldwide.
Each Web-Mercator tile of zoom Z becomes an N x N grid of int16 metres (Z 12, N 64: ~150 m spacing at mid latitudes,
8 KB per tile). Format (little endian):
  0  "BELV" u16 version=1 u16 n u8 zoom u8 0 u16 0  u32 x0 y0 nx ny  u32 index_off   (pad to 64)
  index: per tile (row-major) u32 offset, 0 = none;  tile: n*n int16, row-major, sample (i, j) at the centre of
  cell (i, j) of the tile split into n x n cells.
"""
import argparse, io, os, struct, time, urllib.request, math
import numpy as np
from PIL import Image

URL = 'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png'

def tile_xy(lat, lon, z):
    n = 2 ** z
    return int((lon + 180) / 360 * n), int((1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * n)

def main():
    a = argparse.ArgumentParser(); a.add_argument('--bbox', required=True); a.add_argument('--out', required=True)
    a.add_argument('--zoom', type=int, default=12); a.add_argument('--n', type=int, default=64)
    a.add_argument('--cache', default='/tmp/beast_tiles'); a.add_argument('--rate', type=float, default=6.0)
    g = a.parse_args(); S, W, N, E = (float(v) for v in g.bbox.split(',')); z = g.zoom
    x0, y0 = tile_xy(N, W, z); x1, y1 = tile_xy(S, E, z); nx, ny = x1 - x0 + 1, y1 - y0 + 1
    tiles = []; last = 0.0; got = 0
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            cf = os.path.join(g.cache, 'height', str(z), str(y), f'{x}.jpg')     # same cache as mkmaps' height layer
            if os.path.exists(cf): data = open(cf, 'rb').read()
            else:
                w = 1.0 / g.rate - (time.time() - last)
                if w > 0: time.sleep(w)
                try: data = urllib.request.urlopen(urllib.request.Request(URL.format(z=z, x=x, y=y), headers={'User-Agent': 'BillyBEAST-mkelev/0.1'}), timeout=30).read()
                except Exception: data = b''
                last = time.time(); got += 1
                if data: os.makedirs(os.path.dirname(cf), exist_ok=True); open(cf, 'wb').write(data)
            if not data: tiles.append(None); continue
            px = np.asarray(Image.open(io.BytesIO(data)).convert('RGB'), dtype=np.float64)
            e = px[:, :, 0] * 256 + px[:, :, 1] + px[:, :, 2] / 256 - 32768
            k = 256 // g.n
            cell = e.reshape(g.n, k, g.n, k).mean(axis=(1, 3))                 # cell means (centre of each cell)
            tiles.append(np.clip(np.round(cell), -32768, 32767).astype('<i2').tobytes())
    hdr = bytearray(64); idx_off = 64; pos = idx_off + 4 * len(tiles); index = []; body = bytearray()
    for t in tiles:
        if t is None: index.append(0)
        else: index.append(pos + len(body)); body += t
    struct.pack_into('<4sHHBBHIIIII', hdr, 0, b'BELV', 1, g.n, z, 0, 0, x0, y0, nx, ny, idx_off)
    out = bytes(hdr) + struct.pack(f'<{len(index)}I', *index) + bytes(body)
    open(g.out, 'wb').write(out)
    print(f'{g.out}: {len(out) / 1e6:.1f} MB, {nx} x {ny} tiles at z{z} ({got} downloaded), {g.n} x {g.n} samples per tile')

if __name__ == '__main__':
    main()
