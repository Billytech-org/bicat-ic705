#!/usr/bin/env python3
"""Checks of our own JPEG code (../jpeg_dec.h, ../jpeg_enc.h, ../imgscale.h) against Pillow (libjpeg) used only as an
external oracle: Pillow makes the test files and decodes ours; none of its code is in ours.
  jpeg_check.py T_JPEG_BINARY [WORKDIR]
1. decode: baseline 4:4:4 / 4:2:2 / 4:2:0 / grey, restart intervals, odd sizes, Adobe-free CMYK refused, progressive
   refused; PSNR of our decode against Pillow's decode of the same file.
2. scale: a 4000 x 3000 photo-like JPEG to every SSTV size (DC-only path and full path), PSNR against Pillow's
   decode + area resize of the same crop.
3. encode: our encoder at quality 50 writes exactly the Annex K tables (compared with the tables Pillow writes at
   quality 50, which are Annex K too); Pillow decodes our files; PSNR against the source; a cut picture (fewer rows).
Exit 0 when every check passes."""
import sys, os, subprocess, io, re
import numpy as np
from PIL import Image

T = sys.argv[1]; W = sys.argv[2] if len(sys.argv) > 2 else '/tmp/jpeg_check'
os.makedirs(W, exist_ok=True)
fails = 0
def psnr(a, b):
    e = ((np.asarray(a, float) - np.asarray(b, float)) ** 2).mean(); return 10 * np.log10(255 ** 2 / (e + 1e-9))
def check(name, ok, info=''):
    global fails
    print(('PASS ' if ok else 'FAIL ') + name + (': ' + info if info else ''))
    if not ok: fails += 1
def photo(w, h, seed=0):
    y, x = np.mgrid[0:h, 0:w].astype(float)
    r = np.random.default_rng(seed)
    img = np.zeros((h, w, 3))
    img[..., 0] = 128 + 90 * np.sin(x / w * 7 + 1) * np.cos(y / h * 3)
    img[..., 1] = 128 + 80 * np.cos(x / w * 4 + y / h * 2)
    img[..., 2] = 128 + 100 * np.sin(y / h * 5 + 2)
    for _ in range(12):                                  # discs with hard edges, some texture
        cx, cy, rad = r.uniform(0, w), r.uniform(0, h), r.uniform(0.03, 0.15) * w
        img[np.hypot(x - cx, y - cy) < rad] = r.uniform(0, 255, 3)
    img += r.normal(0, 6, img.shape)
    return np.clip(img, 0, 255).astype(np.uint8)
def ppm_read(p):
    d = open(p, 'rb').read(); m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', d)
    w, h = int(m.group(1)), int(m.group(2)); return np.frombuffer(d[m.end():], np.uint8).reshape(h, w, 3)
def dec(path, *args):
    out = f'{W}/o.ppm'
    r = subprocess.run([T, 'dec', path, out] + [str(a) for a in args], capture_output=True, text=True)
    return r.returncode, r.stdout.strip(), (ppm_read(out) if r.returncode == 0 else None)

# 1. decode
src = photo(333, 257)
cases = [('444', dict(subsampling=0)), ('422', dict(subsampling=1)), ('420', dict(subsampling=2)),
         ('420_q95', dict(subsampling=2, quality=95)), ('420_q20', dict(subsampling=2, quality=20))]
for name, kw in cases:
    p = f'{W}/d_{name}.jpg'; Image.fromarray(src).save(p, 'JPEG', **{'quality': 85, **kw})
    rc, out, img = dec(p)
    ref = np.asarray(Image.open(p).convert('RGB'))
    v = psnr(img, ref) if img is not None else 0
    # Pillow upsamples 4:2:0 / 4:2:2 chroma with a smoothing filter, we repeat samples (T.81 leaves it open): lower bar
    check(f'decode {name} 333x257 vs Pillow', rc == 0 and v > (45 if name == '444' else 30), f'{v:.1f} dB; {out}')
p = f'{W}/d_grey.jpg'; Image.fromarray(src).convert('L').save(p, 'JPEG', quality=90)
rc, out, img = dec(p); ref = np.asarray(Image.open(p).convert('RGB'))
check('decode greyscale', rc == 0 and psnr(img, ref) > 45, f'{psnr(img, ref) if img is not None else 0:.1f} dB')
# restart intervals: Pillow's encoder option restart_marker_blocks / rows (Pillow >= 9.5)
for k, v in (('restart_marker_blocks', 3), ('restart_marker_rows', 1)):
    p = f'{W}/d_rst_{k}.jpg'
    try:
        Image.fromarray(src).save(p, 'JPEG', quality=85, subsampling=2, **{k: v})
        data = open(p, 'rb').read(); has = b'\xff\xdd' in data and any(bytes([0xff, m]) in data for m in range(0xd0, 0xd8))
        rc, out, img = dec(p); ref = np.asarray(Image.open(p).convert('RGB'))
        check(f'decode with restart markers ({k}={v})', has and rc == 0 and psnr(img, ref) > 30, f'{psnr(img, ref) if img is not None else 0:.1f} dB, DRI+RST present {has}')
    except TypeError:
        print(f'SKIP restart test {k}: Pillow too old')
p = f'{W}/d_prog.jpg'; Image.fromarray(src).save(p, 'JPEG', progressive=True)
rc, out, _ = dec(p); check('progressive refused', rc == 3 and 'refused: -4' in out, out)
p = f'{W}/d_cmyk.jpg'; Image.fromarray(src).convert('CMYK').save(p, 'JPEG')
rc, out, _ = dec(p); check('CMYK refused', rc == 3, out)
p = f'{W}/d_trunc.jpg'; Image.fromarray(src).save(p, 'JPEG', quality=85); d = open(p, 'rb').read(); open(p, 'wb').write(d[:len(d) // 2])
rc, out, _ = dec(p); check('truncated file: no crash, rows still come', rc in (0, 4), out)
p = f'{W}/d_junk.jpg'; open(p, 'wb').write(b'\xff\xd8' + bytes(np.random.default_rng(3).integers(0, 256, 5000, dtype=np.uint8)))
rc, out, _ = dec(p); check('random data after SOI: refused, no crash', rc in (3, 4), out)

# 2. scale a large photo to the SSTV sizes
big = photo(4000, 3000, 1)
p = f'{W}/big.jpg'; Image.fromarray(big).save(p, 'JPEG', quality=90, subsampling=2)
ref_full = Image.open(p).convert('RGB')
for tw, th in ((320, 256), (320, 240), (512, 400), (640, 496), (800, 616), (240, 192)):
    rc, out, img = dec(p, tw, th, 1)
    cw, ch = (3000 * tw // th, 3000) if 4000 * th > 3000 * tw else (4000, 4000 * th // tw)
    cx, cy = (4000 - cw) // 2, (3000 - ch) // 2
    ref = np.asarray(ref_full.crop((cx, cy, cx + cw, cy + ch)).resize((tw, th), Image.BOX))
    v = psnr(img, ref) if img is not None else 0
    check(f'scale 4000x3000 -> {tw}x{th} (crop to fill) vs Pillow box resize', rc == 0 and v > 28, f'{v:.1f} dB; {out}')
small = photo(160, 120, 2); p = f'{W}/small.jpg'; Image.fromarray(small).save(p, 'JPEG', quality=90, subsampling=0)
rc, out, img = dec(p, 800, 616, 0)
ref = np.asarray(Image.open(p).convert('RGB').resize((800, 616), Image.NEAREST))
# (we take the pixel a target pixel's left edge falls on, Pillow's NEAREST its centre: some edges move by one pixel)
check('enlarge 160x120 -> 800x616 (stretch)', rc == 0 and psnr(img, ref) > 30, f'{psnr(img, ref) if img is not None else 0:.1f} dB; {out}')

# 3. encoder
def tables(data):
    out = {}; i = 2
    while i < len(data) - 4:
        if data[i] != 0xff: i += 1; continue
        m = data[i + 1]
        if m == 0xda: break
        L = data[i + 2] << 8 | data[i + 3]
        if m in (0xc4, 0xdb): out.setdefault(m, []).append(data[i + 4:i + 2 + L])
        i += 2 + L
    return out
e = photo(320, 256, 4); Image.fromarray(e).save(f'{W}/e.ppm')
subprocess.run([T, 'enc', f'{W}/e.ppm', f'{W}/ours50.jpg', '50'], check=True, capture_output=True)
b = io.BytesIO(); Image.fromarray(e).save(b, 'JPEG', quality=50, subsampling=2)
ot, pt = tables(open(f'{W}/ours50.jpg', 'rb').read()), tables(b.getvalue())
check('quality 50: our DQT = Annex K.1 tables (as Pillow writes them)', ot.get(0xdb) == pt.get(0xdb))
check('our DHT = Annex K.3 tables (as Pillow writes them)', sorted(ot.get(0xc4, [])) == sorted(pt.get(0xc4, [])))
for q in (50, 75, 85, 95):
    subprocess.run([T, 'enc', f'{W}/e.ppm', f'{W}/ours{q}.jpg', str(q)], check=True, capture_output=True)
    got = np.asarray(Image.open(f'{W}/ours{q}.jpg').convert('RGB'))
    bb = io.BytesIO(); Image.fromarray(e).save(bb, 'JPEG', quality=q, subsampling=2); pil = np.asarray(Image.open(bb).convert('RGB'))
    sz = os.path.getsize(f'{W}/ours{q}.jpg')
    check(f'encode q{q}: Pillow decodes it', got.shape == e.shape and psnr(got, e) > psnr(pil, e) - 1.5,
          f'ours {psnr(got, e):.1f} dB {sz} B, Pillow\'s own encoder {psnr(pil, e):.1f} dB {len(bb.getvalue())} B (BMP would be {320 * 256 * 3 + 54} B)')
for w, h in ((800, 616), (640, 496), (512, 400), (321, 241), (17, 9)):
    s = photo(w, h, 5); Image.fromarray(s).save(f'{W}/s.ppm')
    r = subprocess.run([T, 'enc', f'{W}/s.ppm', f'{W}/s.jpg', '85'], capture_output=True, text=True)
    got = np.asarray(Image.open(f'{W}/s.jpg').convert('RGB'))
    rc, out, mine = dec(f'{W}/s.jpg')
    bb = io.BytesIO(); Image.fromarray(s).save(bb, 'JPEG', quality=85, subsampling=2); pil = psnr(np.asarray(Image.open(bb).convert('RGB')), s)
    check(f'encode {w}x{h} -> Pillow decode and our decode', got.shape == s.shape and psnr(got, s) > pil - 1.5 and mine is not None and psnr(mine, got) > (33 if w >= 64 else 20),
          f'Pillow decode {psnr(got, s):.1f} dB (Pillow\'s encoder {pil:.1f}), ours vs Pillow {psnr(mine, got) if mine is not None else 0:.1f} dB, {os.path.getsize(f"{W}/s.jpg")} B; {r.stdout.strip()}')
env = dict(os.environ, ROWS='100')
subprocess.run([T, 'enc', f'{W}/e.ppm', f'{W}/cut.jpg', '85'], check=True, capture_output=True, env=env)
got = np.asarray(Image.open(f'{W}/cut.jpg').convert('RGB'))
check('cut picture (100 of 256 rows): full size, rows 100+ black', got.shape == (256, 320, 3) and got[110:].mean() < 3 and psnr(got[:96], e[:96]) > 26,
      f'shape {got.shape}, mean below {got[110:].mean():.1f}, rows 0-95 {psnr(got[:96], e[:96]):.1f} dB')
print('ALL PASS' if not fails else f'{fails} FAILED')
sys.exit(1 if fails else 0)
