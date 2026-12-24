#!/usr/bin/env python3
# SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
"""NIXWORLD.BIC, the world map of NIXIE's MAP face (docs/superpowers/specs/2026-12-24-eight-features-design.md F2).

    python3 tools/mkworld.py [OUT.BIC] [--preview OUT.png]       default apps/nixie/NIXWORLD.BIC

Source: Natural Earth 1:110m land and lakes, version 5.1.2 (public domain, naturalearthdata.com; the GeoJSON copies
in tools/data/naturalearth/, checked by SHA-256 here). Own rasteriser: every polygon ring filled even-odd at the pixel
centres of a 480 x 240 equirectangular grid (0.75 degree per pixel, x = 0 at 180 W, y = 0 at 90 N, as
apps/nixie/nxgeo.h); lakes are painted back as water. A land pixel with water beside it (4-neighbour, the map wraps
east-west) is coast. Written as a B-ICAT .BIC image (format 0, CLUT8 + RLE, tools/mkbic.py), so it can be checked
with any BIC viewer. Palette indices are the classes NIXIE shades: 1 sea, 2 land, 3 coast; the colours are the day
colours (NIXIE darkens them by the Sun's elevation)."""
import hashlib, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mkbic                                                     # noqa: E402  (the RLE of the .BIC format)

W, H, DEG = 480, 240, 0.75
SRC = os.path.join(HERE, 'data', 'naturalearth')
SHA = {'ne_110m_land.geojson': '9e0729ee253ca7d7a5c4ae9395fb1902264c5377c52e224d13dd85010e2835d9',
       'ne_110m_lakes.geojson': 'eb02ecc86c82004fccbf979058bfabbbd6c2d07968c7844d38eb1c9152d2ffc9'}
SEA, LAND, COAST = 1, 2, 3
PALETTE = [0x00000000, 0xFF2A5F8F, 0xFF5B7F43, 0xFFB9C08C]      # index 0 = transparent (unused), sea, land, coast


def load(name):
    p = os.path.join(SRC, name); b = open(p, 'rb').read()
    if hashlib.sha256(b).hexdigest() != SHA[name]: sys.exit(f'{p}: SHA-256 differs from Natural Earth 5.1.2')
    return json.loads(b)


def polygons(fc):
    for f in fc['features']:
        g = f['geometry']
        if g['type'] == 'Polygon': yield g['coordinates']
        elif g['type'] == 'MultiPolygon': yield from g['coordinates']


def fill(mask, poly, value):
    """even-odd fill of one polygon (outer ring + holes) at the pixel centres"""
    lats = [p[1] for r in poly for p in r]
    y0 = max(0, int((90 - max(lats)) / DEG) - 1); y1 = min(H - 1, int((90 - min(lats)) / DEG) + 1)
    for y in range(y0, y1 + 1):
        lat = 90 - (y + 0.5) * DEG; xs = []
        for ring in poly:
            for (ax, ay), (bx, by) in zip(ring, ring[1:] + ring[:1]):
                if (ay > lat) != (by > lat):
                    xs.append(ax + (lat - ay) * (bx - ax) / (by - ay))
        xs.sort()
        for a, b in zip(xs[0::2], xs[1::2]):
            for x in range(W):
                lon = (x + 0.5) * DEG - 180
                if a <= lon < b: mask[y][x] = value


def build():
    m = [[SEA] * W for _ in range(H)]
    for p in polygons(load('ne_110m_land.geojson')): fill(m, p, LAND)
    for p in polygons(load('ne_110m_lakes.geojson')): fill(m, p, SEA)
    out = [row[:] for row in m]
    for y in range(H):
        for x in range(W):
            if m[y][x] != LAND: continue
            n = [m[y][(x - 1) % W], m[y][(x + 1) % W], m[y - 1][x] if y else LAND, m[y + 1][x] if y < H - 1 else LAND]
            if SEA in n: out[y][x] = COAST
    return out


def encode(m):
    idx = bytes(v for row in m for v in row)
    data = mkbic.rle(idx)
    hdr = b'BIC1' + struct.pack('<HHBBHI', W, H, 0, 1, len(PALETTE), len(data))
    return hdr + b''.join(struct.pack('<I', c) for c in PALETTE) + data


if __name__ == '__main__':
    a = sys.argv[1:]
    prev = None
    if '--preview' in a: i = a.index('--preview'); prev = a[i + 1]; del a[i:i + 2]
    dst = a[0] if a else os.path.join(HERE, '..', 'apps', 'nixie', 'NIXWORLD.BIC')
    m = build(); b = encode(m)
    open(dst, 'wb').write(b)
    back = mkbic.decode(b)
    if prev: back.save(prev)
    land = sum(v != SEA for row in m for v in row)
    print(f'{os.path.basename(dst)}: {W} x {H}, {len(b)} bytes, land {100.0 * land / (W * H):.1f} % of the pixels')
