#!/usr/bin/env python3
"""ARGB4444 raw (480 x 120) -> PNG, composited over an IC-705 screen grab at the overlay position (y0)."""
import sys, struct, glob, os
from PIL import Image
W, H = 480, 120
def load(raw):
    d = open(raw, 'rb').read()
    im = Image.new('RGBA', (W, H))
    px = [((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12) * 17) for v in struct.unpack(f'<{W*H}H', d)]
    im.putdata(px); return im
d, bg, y0 = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else None), int(sys.argv[3]) if len(sys.argv) > 3 else 150
tiles = []
for raw in sorted(glob.glob(os.path.join(d, '*.raw'))):
    ov = load(raw)
    base = Image.open(bg).convert('RGBA').resize((480, 272)) if bg else Image.new('RGBA', (480, 272), (40, 40, 40, 255))
    base.alpha_composite(ov, (0, y0))
    base.save(raw[:-4] + '.png'); tiles.append(base)
sheet = Image.new('RGBA', (480 * 2 + 10, (272 + 10) * ((len(tiles) + 1) // 2)), (0, 0, 0, 255))
for i, t in enumerate(tiles): sheet.paste(t, ((i % 2) * 490, (i // 2) * 282))
sheet.save(os.path.join(d, 'sheet.png')); print(len(tiles), 'states')
