#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""SCOPE3D frames (480 x 120 ARGB4444 .raw) -> PNG, compared pixel for pixel with test/golden/<name>.png.
   golden.py OUTDIR GOLDENDIR [1 = update]   also writes OUTDIR/sheet.png (every frame over a dark radio screen)"""
import glob, os, struct, sys
from PIL import Image
W, H = 480, 120
out, gold, upd = sys.argv[1], sys.argv[2], len(sys.argv) > 3 and sys.argv[3] == '1'
def load(p):
    d = struct.unpack(f'<{W * H}H', open(p, 'rb').read())
    im = Image.new('RGBA', (W, H)); im.putdata([((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12) * 17) for v in d]); return im
bad, frames = 0, []
for raw in sorted(glob.glob(os.path.join(out, '*.raw'))):
    name = os.path.basename(raw)[:-4]; im = load(raw); im.save(raw[:-4] + '.png'); frames.append((name, im))
    g = os.path.join(gold, name + '.png')
    if upd: im.save(g); continue
    if not os.path.exists(g): print(f'FAIL golden {name}: missing (run.sh --update)'); bad += 1; continue
    ref = Image.open(g).convert('RGBA')
    diff = sum(1 for a, b in zip(im.getdata(), ref.getdata()) if a != b)
    print(f'{"ok  " if diff == 0 else "FAIL"} golden {name}: {diff} pixels differ'); bad += diff != 0
sheet = Image.new('RGBA', (W, (H + 6) * len(frames)), (0, 0, 0, 255))
for i, (n, im) in enumerate(frames):
    bg = Image.new('RGBA', (W, H), (16, 16, 16, 255)); bg.alpha_composite(im); sheet.paste(bg, (0, i * (H + 6)))
sheet.save(os.path.join(out, 'sheet.png'))
print(f'{len(frames)} frames, {"updated" if upd else str(bad) + " golden failures"}')
sys.exit(1 if bad else 0)
