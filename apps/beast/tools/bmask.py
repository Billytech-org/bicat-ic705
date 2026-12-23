#!/usr/bin/env python3
"""Trim a BillyBEAST pack to a state's outline: tiles farther than BUFFER km outside the state are dropped (the
index entry becomes 0; BEAST then falls through to the next pack, e.g. the US base, or draws nothing). Works on
BMAP v3 map packs (TOPO / SAT / RELIEF / HEIGHT) and ELEV.MAP, without downloading anything.
  bmask.py IN.MAP OUT.MAP --state AL [--buffer-km 10] [--outlines ne_50m_admin_1_states_provinces.geojson]
Outlines: Natural Earth admin-1 states (public domain), 1:50 m - plenty with a 10 km margin."""
import argparse, json, math, os, struct, sys
import numpy as np

NE = '<work>/research_thirdparty/natural_earth/ne_50m_admin_1_states_provinces.geojson'

def outline(postal, path):
    d = json.load(open(path))
    for f in d['features']:
        p = f['properties']
        if p.get('postal') == postal and p.get('iso_a2') == 'US':
            g = f['geometry']
            polys = g['coordinates'] if g['type'] == 'MultiPolygon' else [g['coordinates']]
            return [np.array(poly[0], dtype=float) for poly in polys]   # outer rings, lon / lat
    raise SystemExit(f'no outline for {postal}')

def to_tile(ring, z):                                    # lon / lat -> tile units at zoom z
    n = 2 ** z; lon, lat = ring[:, 0], np.radians(ring[:, 1])
    return np.stack([(lon + 180) / 360 * n, (1 - np.arcsinh(np.tan(lat)) / math.pi) / 2 * n], 1)

def keep_mask(rings, z, x0, y0, nx, ny, buf_km):
    """True for tiles whose centre lies inside the outline or within buf + half a tile diagonal of it"""
    from matplotlib.path import Path
    lat_mid = float(np.mean(np.concatenate([r[:, 1] for r in rings])))
    tile_km = 40075.0 * math.cos(math.radians(lat_mid)) / 2 ** z
    r = buf_km / tile_km + 0.71
    xs, ys = np.meshgrid(np.arange(nx) + x0 + 0.5, np.arange(ny) + y0 + 0.5)
    pts = np.stack([xs.ravel(), ys.ravel()], 1); keep = np.zeros(len(pts), bool)
    for ring in rings:
        t = to_tile(ring, z); keep |= Path(t).contains_points(pts)
        a, b = t[:-1], t[1:]; ab = b - a; L = (ab ** 2).sum(1); L[L == 0] = 1e-12
        for i in range(0, len(pts), 4096):                     # distance to every edge, in chunks
            p = pts[i:i + 4096][:, None, :]
            u = np.clip(((p - a) * ab).sum(2) / L, 0, 1)
            d = np.sqrt((((a + u[..., None] * ab) - p) ** 2).sum(2)).min(1)
            keep[i:i + 4096] |= d <= r
    return keep.reshape(ny, nx)

def trim_bmap(src, dst, rings, buf):
    f = open(src, 'rb'); h = bytearray(f.read(64))
    assert h[:4] == b'BMAP' and struct.unpack_from('<H', h, 4)[0] == 3, 'BMAP v3 only (repack with bmap3.py first)'
    zmin, zmax = h[8], h[9]; po, zo = struct.unpack_from('<II', h, 28)
    f.seek(po); pal = f.read(512); f.seek(zo); zt = [struct.unpack('<5I', f.read(20)) for _ in range(zmin, zmax + 1)]
    pos = 64 + 512 + 20 * len(zt); ztab = b''; ipos = []
    for x0, y0, nx, ny, _ in zt: ztab += struct.pack('<5I', x0, y0, nx, ny, pos); ipos.append(pos); pos += 4 * nx * ny
    struct.pack_into('<II', h, 28, 64, 64 + 512)
    o = open(dst + '.part', 'wb'); o.write(bytes(h) + pal + ztab); o.write(bytes(pos - o.tell()))
    kept = dropped = 0
    for z, (x0, y0, nx, ny, io), ip in zip(range(zmin, zmax + 1), zt, ipos):
        f.seek(io); idx = struct.unpack(f'<{nx * ny}I', f.read(4 * nx * ny))
        m = keep_mask(rings, z, x0, y0, nx, ny, buf).ravel(); new = []
        for k, off in enumerate(idx):
            if not off or not m[k]: dropped += bool(off); new.append(0); continue
            f.seek(off); bo = struct.unpack('<17I', f.read(68)); f.seek(off)
            new.append(o.tell()); o.write(f.read(bo[16])); kept += 1
        here = o.tell(); o.seek(ip); o.write(struct.pack(f'<{len(new)}I', *new)); o.seek(here)
        print(f'  z{z}: kept {sum(1 for v in new if v)}', flush=True)
    o.close(); os.replace(dst + '.part', dst); return kept, dropped

def trim_elev(src, dst, rings, buf):
    f = open(src, 'rb'); h = bytearray(f.read(64)); assert h[:4] == b'BELV'
    n, z = struct.unpack_from('<H', h, 6)[0], h[8]; x0, y0, nx, ny, io = struct.unpack_from('<5I', h, 12)
    f.seek(io); idx = struct.unpack(f'<{nx * ny}I', f.read(4 * nx * ny)); m = keep_mask(rings, z, x0, y0, nx, ny, buf).ravel()
    struct.pack_into('<I', h, 28, 64); o = open(dst + '.part', 'wb'); o.write(bytes(h)); o.write(bytes(4 * nx * ny))
    new, kept, dropped = [], 0, 0
    for k, off in enumerate(idx):
        if not off or not m[k]: dropped += bool(off); new.append(0); continue
        f.seek(off); new.append(o.tell()); o.write(f.read(2 * n * n)); kept += 1
    o.seek(64); o.write(struct.pack(f'<{len(new)}I', *new)); o.close(); os.replace(dst + '.part', dst); return kept, dropped

if __name__ == '__main__':
    a = argparse.ArgumentParser(); a.add_argument('src'); a.add_argument('dst'); a.add_argument('--state', required=True)
    a.add_argument('--buffer-km', type=float, default=10); a.add_argument('--outlines', default=NE); g = a.parse_args()
    rings = outline(g.state, g.outlines)
    kind = open(g.src, 'rb').read(4)
    k, d = (trim_elev if kind == b'BELV' else trim_bmap)(g.src, g.dst, rings, g.buffer_km)
    print(f'{g.dst}: kept {k} tiles, dropped {d}; {os.path.getsize(g.src) / 1e6:.0f} -> {os.path.getsize(g.dst) / 1e6:.0f} MB')
