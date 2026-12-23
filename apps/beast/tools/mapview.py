#!/usr/bin/env python3
"""Render a 480 x 256 view of a BillyBEAST map pack (reference for the radio's renderer).
usage: mapview.py PACK LAT LON ZOOM OUT.png"""
import sys, struct, math
from PIL import Image
f = open(sys.argv[1], 'rb').read(); lat, lon, z = float(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4])
magic, ver, ts, z0, z1, lid, _, name, pal_off, zt_off = struct.unpack_from('<4sHHBBBB16sII', f, 0)
pal = struct.unpack_from('<256H', f, pal_off)
x0, y0, nx, ny, ix = struct.unpack_from('<5I', f, zt_off + 20 * (z - z0))
n = 2 ** z * 256; cx = (lon + 180) / 360 * n; cy = (1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * n
img = Image.new('RGB', (480, 256))
px = img.load()
for sy in range(256):
    gy = int(cy - 128 + sy); ty, ry = gy // 256, gy % 256
    for sx in range(480):
        gx = int(cx - 240 + sx); tx, rx = gx // 256, gx % 256
        if not (x0 <= tx < x0 + nx and y0 <= ty < y0 + ny): continue
        off = struct.unpack_from('<I', f, ix + 4 * ((ty - y0) * nx + (tx - x0)))[0]
        if not off: continue
        ro = struct.unpack_from('<I', f, off + 4 * ry)[0]; p = off + ro; row = bytearray()
        while len(row) < 256:
            c = f[p]; p += 1
            if c < 128: row += f[p:p + c + 1]; p += c + 1
            else: row += bytes([f[p]]) * (257 - c); p += 1
        v = pal[row[rx]]; px[sx, sy] = (((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17)
img.save(sys.argv[5]); print(name.rstrip(b'\0').decode(), 'z', z, sys.argv[5])
