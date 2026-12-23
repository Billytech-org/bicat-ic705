#!/usr/bin/env python3
"""BillyBEAST APRS symbol packs (card files next to BEAST.APP):
  SYMBILLY.PAK  the BillyBEAST / Hellbilly set (art/masters/aprs_symbols/aprs_{p,a}_XX.png, aprs_ov_C.png, 96 px)
  SYMAPRS.PAK   the aprs.fi set by OH7LZB (github.com/hessu/aprs-symbols, png/aprs-symbols-24-{0,1,2}[@2x].png;
                free for APRS applications, per-symbol sources in its COPYRIGHT.md - goes on the card beside it)

  mksym.py billy  [MASTER_DIR] OUT.PAK
  mksym.py aprsfi [SHEET_DIR]  OUT.PAK
  mksym.py --sheet PAK OUT.png      contact sheet of a pack (both sizes, as the radio draws them)

Format (little endian): "BSYM" u16 version=1 u8 nsizes=2 u8 16 u8 24 pad to 16;
  index 3 tables (0 primary '/', 1 alternate '\\', 2 overlay characters) x 94 codes (ASCII 33..126) u32 offset, 0 = none;
  sprite: 16 x 16 then 24 x 24 u16 ARGB4444, row by row; a pixel 0x0000 is transparent, every other one is opaque
  (alpha is resolved here: < 50 % -> transparent, otherwise the colour over the edge is kept)."""
import os, struct, sys
from PIL import Image

def argb4444(im):
    out = []
    for r, g, b, a in im.getdata():
        if a < 128: out.append(0)
        else:
            v = 0xF000 | (min(15, (r + 8) >> 4) << 8) | (min(15, (g + 8) >> 4) << 4) | min(15, (b + 8) >> 4)
            out.append(v)
    return out

def scaled(im, n):
    """box filter on premultiplied alpha (no dark fringes)"""
    return im.convert('RGBa').resize((n, n), Image.BOX).convert('RGBA')

def build(sprites, out):
    """sprites: {(table, code): RGBA image of any square size}"""
    idx = [[0] * 94 for _ in range(3)]
    body = bytearray(); base = 16 + 3 * 94 * 4
    for (t, c), im in sorted(sprites.items()):
        idx[t][ord(c) - 33] = base + len(body)
        for n in (16, 24):
            body += struct.pack(f'<{n * n}H', *argb4444(scaled(im, n) if im.size[0] != n else im))
    hdr = struct.pack('<4sHBBB7x', b'BSYM', 1, 2, 16, 24)
    data = hdr + b''.join(struct.pack('<94I', *row) for row in idx) + body
    open(out, 'wb').write(data)
    print(f'{out}: {len(sprites)} symbols, {len(data) / 1024:.0f} KB')

def billy(d, out):
    sp = {}
    for f in os.listdir(d):
        if not f.endswith('.png') or f.startswith('_'): continue
        n = f[:-4]
        if n.startswith('aprs_p_') or n.startswith('aprs_a_'):
            sp[(0 if n[5] == 'p' else 1, chr(int(n[7:], 16)))] = Image.open(os.path.join(d, f)).convert('RGBA')
        elif n.startswith('aprs_ov_'):
            sp[(2, n[8])] = Image.open(os.path.join(d, f)).convert('RGBA')
    build(sp, out)

def aprsfi(d, out):
    sp = {}
    for t in range(3):
        s24 = Image.open(os.path.join(d, f'aprs-symbols-24-{t}.png')).convert('RGBA')
        s48 = Image.open(os.path.join(d, f'aprs-symbols-24-{t}@2x.png')).convert('RGBA')
        for i in range(94):
            cx, cy = i % 16, i // 16
            a24 = s24.crop((cx * 24, cy * 24, cx * 24 + 24, cy * 24 + 24))
            if a24.getbbox() is None: continue                       # empty cell: no symbol
            a48 = s48.crop((cx * 48, cy * 48, cx * 48 + 48, cy * 48 + 48))
            sp[(t, chr(33 + i))] = (a24, a48)
    idx_sp = {}
    for k, (a24, a48) in sp.items():                                 # 24 px as drawn upstream, 16 px from the 48 px one
        idx_sp[k] = (a24, a48)
    # build with the two sources per size
    idx = [[0] * 94 for _ in range(3)]; body = bytearray(); base = 16 + 3 * 94 * 4
    for (t, c), (a24, a48) in sorted(idx_sp.items()):
        idx[t][ord(c) - 33] = base + len(body)
        body += struct.pack('<256H', *argb4444(scaled(a48, 16))) + struct.pack('<576H', *argb4444(a24))
    data = struct.pack('<4sHBBB7x', b'BSYM', 1, 2, 16, 24) + b''.join(struct.pack('<94I', *row) for row in idx) + body
    open(out, 'wb').write(data)
    print(f'{out}: {len(sp)} symbols, {len(data) / 1024:.0f} KB')

def sheet(pak, out):
    b = open(pak, 'rb').read(); assert b[:4] == b'BSYM'
    o = Image.new('RGB', (16 * 30 * 2, 6 * 30 * 3 + 10), (0xED, 0xE6, 0xD6))
    for t in range(3):
        for i in range(94):
            off = struct.unpack_from('<I', b, 16 + (t * 94 + i) * 4)[0]
            if not off: continue
            for k, n in enumerate((16, 24)):
                px = struct.unpack_from(f'<{n * n}H', b, off + (0 if n == 16 else 512))
                im = Image.new('RGBA', (n, n))
                im.putdata([((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, 255 if v else 0) for v in px])
                o.paste(im, (k * 480 + (i % 16) * 30 + 3, t * 185 + (i // 16) * 30 + 3), im)
    o.save(out); print(out)

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[0] == 'billy': billy(a[1] if len(a) > 2 else os.path.join(os.path.dirname(__file__), '../../../art/masters/aprs_symbols'), a[-1])
    elif a[0] == 'aprsfi': aprsfi(a[1], a[2])
    elif a[0] == '--sheet': sheet(a[1], a[2])
    else: print(__doc__); sys.exit(2)
