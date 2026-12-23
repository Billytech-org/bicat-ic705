#!/usr/bin/env python3
"""mkbic.py IN.png [OUT.BIC] [--size WxH] : convert an RGBA PNG to B-ICAT's .BIC image (docs/GRAPHICS_PLAN.md).
Format 0 = CLUT8+RLE: palette index 0 = transparent (alpha < 128), up to 255 colours (adaptive quantisation),
palette entries ARGB8888 (VDC5 CLUT order). RLE: byte n < 128 -> n+1 literal indices follow; n >= 128 -> the next
index repeated n-125 times (3..130). Also writes OUT.preview.png (decoded back) for checking.
Batch: mkbic.py --all art/incoming art/build   (every *.png named <id>.png, names / sizes from docs/graphics_assets.json;
       masters of another size are fitted with their aspect kept; manifest.json background "magenta" = colour key)
One file: mkbic.py IN.png OUT.BIC --size 64x40 [--key FF00FF]"""
import sys, os, struct, json
from PIL import Image

def rle(idx):
    out = bytearray(); i = 0; n = len(idx)
    while i < n:
        run = 1
        while i + run < n and idx[i + run] == idx[i] and run < 130: run += 1
        if run >= 3:
            out += bytes([run + 125, idx[i]]); i += run; continue
        j = i; lit = []
        while j < n and len(lit) < 128:
            r = 1
            while j + r < n and idx[j + r] == idx[j] and r < 3: r += 1
            if r >= 3: break
            lit.append(idx[j]); j += 1
        out += bytes([len(lit) - 1]) + bytes(lit); i = j
    return bytes(out)

def unrle(data, count):
    out = bytearray(); i = 0
    while len(out) < count:
        n = data[i]; i += 1
        if n < 128: out += data[i:i + n + 1]; i += n + 1
        else: out += bytes([data[i]]) * (n - 125); i += 1
    return bytes(out[:count])

def encode(img):
    img = img.convert('RGBA'); w, h = img.size
    alpha = img.getchannel('A')
    opaque = Image.new('RGB', (w, h)); opaque.paste(img.convert('RGB'))
    q = opaque.quantize(colors=255, method=Image.Quantize.MEDIANCUT if hasattr(Image, 'Quantize') else 0)
    pal = q.getpalette()[:255 * 3]
    src = q.tobytes(); a = alpha.tobytes()
    idx = bytes(0 if a[k] < 128 else src[k] + 1 for k in range(w * h))
    used = max(idx) + 1
    palette = [0x00000000] + [0xFF000000 | (pal[3*k] << 16) | (pal[3*k+1] << 8) | pal[3*k+2] for k in range(used - 1)]
    data = rle(idx)
    hdr = b'BIC1' + struct.pack('<HHBBHI', w, h, 0, 1, len(palette), len(data))
    return hdr + b''.join(struct.pack('<I', c) for c in palette) + data

def decode(b):
    assert b[:4] == b'BIC1'
    w, h, fmt, flags, ncol, dlen = struct.unpack_from('<HHBBHI', b, 4)
    pal = struct.unpack_from('<%dI' % ncol, b, 16); p = 16 + 4 * ncol
    assert fmt == 0
    idx = unrle(b[p:p + dlen], w * h)
    im = Image.new('RGBA', (w, h))
    im.putdata([((c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24) for c in (pal[k] for k in idx)])
    return im

def fit(img, size, key=None):
    """master -> exact size without distortion: optional colour key (e.g. FF00FF) to transparent, trim, fit, pad"""
    img = img.convert('RGBA')
    if key:
        kr, kg, kb = int(key[0:2], 16), int(key[2:4], 16), int(key[4:6], 16)
        img.putdata([(r, g, b, 0) if abs(r - kr) < 48 and abs(g - kg) < 48 and abs(b - kb) < 48 else (r, g, b, a) for r, g, b, a in img.getdata()])
    if img.size == size: return img
    box = img.getbbox() if img.getchannel('A').getextrema()[0] < 255 else None
    if box: img = img.crop(box)                                   # transparent master: trim to the art
    s = min(size[0] / img.width, size[1] / img.height)
    img = img.resize((max(1, round(img.width * s)), max(1, round(img.height * s))), Image.LANCZOS)
    out = Image.new('RGBA', size, (0, 0, 0, 0)); out.paste(img, ((size[0] - img.width) // 2, (size[1] - img.height) // 2), img)
    return out

def convert(src, dst, size=None, key=None, copies=()):
    img = Image.open(src)
    if size and img.size != size:
        print(f'  {os.path.basename(src)} is {img.size[0]}x{img.size[1]}: fitted into {size[0]}x{size[1]} (aspect kept, transparent padding)')
    img = fit(img, size, key) if size else img
    b = encode(img); open(dst, 'wb').write(b)
    for c in copies: open(os.path.join(os.path.dirname(dst), c), 'wb').write(b)
    back = decode(b); back.save(os.path.splitext(dst)[0] + '.preview.png')
    print(f'  {os.path.basename(src)} -> {os.path.basename(dst)}{" + " + " ".join(copies) if copies else ""}  {img.size[0]}x{img.size[1]}  {len(b)} bytes')

if __name__ == '__main__':
    a = sys.argv[1:]
    if a and a[0] == '--all':
        inc, out = a[1], a[2]; os.makedirs(out, exist_ok=True)
        assets = {x['id']: x for x in json.load(open(os.path.join(os.path.dirname(__file__), '..', 'docs', 'graphics_assets.json')))['assets']}
        keys = {}
        for mf in sorted(f for f in os.listdir(inc) if f.startswith('manifest') and f.endswith('.json')):   # image maker's manifests
            for im in json.load(open(os.path.join(inc, mf))).get('images', []):
                if str(im.get('background', '')).lower().startswith('magenta'): keys[str(im['id']).lower()] = 'FF00FF'
        for f in sorted(os.listdir(inc)):
            if not f.lower().endswith('.png') or '@2x' in f: continue
            aid = os.path.splitext(f)[0].lower(); x = assets.get(aid)
            if not x or not str(x['format']).startswith('BIC') or x['type'] in ('sprite sheet', 'button'):
                print('  skip (not a single .BIC asset; converted by hand):', f); continue
            copies = [os.path.basename(p.replace('\\', '/')) for p in x.get('files', []) if p.upper().endswith('.BIC')]
            copies = [c for c in copies if c != x['file']]
            convert(os.path.join(inc, f), os.path.join(out, x['file']), (int(x['width']), int(x['height'])), keys.get(aid), copies)
    else:
        size = None
        if '--size' in a: i = a.index('--size'); size = tuple(map(int, a[i + 1].lower().split('x'))); del a[i:i + 2]
        key = None
        if '--key' in a: i = a.index('--key'); key = a[i + 1]; del a[i:i + 2]
        convert(a[0], a[1] if len(a) > 1 else os.path.splitext(a[0])[0] + '.BIC', size, key)
