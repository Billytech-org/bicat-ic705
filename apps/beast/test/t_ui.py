#!/usr/bin/env python3
"""t_ui.py: the restyle kit (beastui.h, through t_ui.c) against tools/mkui.py's reference renderer. Builds BFONT.PAK and
BFONTL.PAK, checks the pack format (header, offsets, every glyph inside its font, every icon program well formed, both
packs inside the 12,032 B UI area), then draws the same text, icons, rounded rect and halo label in C and in Python on
a transparent surface and compares the coverage (alpha) planes: at most 1 level apart on any pixel, and at most 0.5 %
of the inked pixels apart at all (float rounding of the shape edges). SPDX-License-Identifier: MIT"""
import os, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import mkui
W, H = 480, 400
TXT = ["N0TST-9 34.7304 N The quick brown fox, 0O 1lI", "N0TST-9  STATIONS 144.390", "MAP NAV HEARD 12:47 abc", "0.4 12:54,-/"]


class Alpha(mkui.Canvas):
    """the alpha plane of an ARGB4444 surface that starts transparent, blended as bicat/gfx/gfx.c gfx_blend_px"""
    def __init__(self): self.w, self.h = W, H; self.a = [0] * (W * H)
    def blend(self, x, y, col, a):
        if a <= 0 or not (0 <= x < W and 0 <= y < H): return
        a = min(15, a); d = self.a[y * W + x]
        self.a[y * W + x] = a if (a == 15 or d == 0) else a + d * (15 - a) // 15


def check_pack(path):
    d = open(path, 'rb').read(); pk = mkui.Pack(d)
    assert len(d) <= mkui.UI_RAM, f'{path}: {len(d)} B'
    assert pk.nf == 4 and pk.ni == len(mkui.ICON_IDS)
    for i in range(pk.nf):
        f = pk.font(i); assert f['o'] % 2 == 0
        for c in range(f['first'], f['first'] + f['count']):
            off, w, h, bx, top, adv = struct.unpack_from('<HBBbBB', d, f['o'] + 8 + 7 * (c - f['first']))
            assert f['bits'] + off + (w * h + 1) // 2 <= len(d), (path, i, c)
            assert top + h <= f['cell_h'] + 1, (path, i, chr(c), top, h, f['cell_h'])
    for k, o in enumerate(pk.io):
        n = 0
        while d[o] != 0xFF:
            op = d[o] & 0xF0; o += {0x10: 6, 0x30: 5}.get(op, 0) or (2 + 2 * d[o + 1] if op == 0x20 else 3 + 2 * d[o + 1]); n += 1
            assert op in (0x10, 0x20, 0x30, 0x40) and o < len(d), (k, hex(op))
        assert n > 0
    return pk


def main():
    tmp = tempfile.mkdtemp(); pak = os.path.join(tmp, 'BFONT.PAK')
    mkui.build(pak); check_pack(pak); mkui.build(os.path.join(tmp, 'BFONTL.PAK'), large=True); check_pack(os.path.join(tmp, 'BFONTL.PAK'))
    exe, raw = os.path.join(tmp, 't_ui'), os.path.join(tmp, 'ui.raw')
    subprocess.run(['gcc', '-O2', '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-misleading-indentation', '-I', os.path.join(HERE, '../../../bicat/gfx'), '-I', os.path.join(HERE, '../../common'),
                    '-o', exe, os.path.join(HERE, 't_ui.c'), '-lm'], check=True)
    subprocess.run([exe, pak, raw], check=True)
    if subprocess.run([exe, pak, raw, 'sun']).returncode: print('t_ui: FAIL (sun)'); sys.exit(1)
    c = open(raw, 'rb').read()
    pk = mkui.Pack(open(pak, 'rb').read()); cv = Alpha(); Wc = (255, 255, 255); y = 2
    for f in range(4): mkui.draw_text(pk, cv, f, 4, y, TXT[f], Wc); y += pk.font(f)['cell_h'] + 4
    x = 4; y += 4
    for k in range(pk.ni):
        if x + 28 > W: x = 4; y += 34
        mkui.draw_icon(pk, cv, k, x, y, 28, Wc, Wc, mirror=bool(k & 1)); x += 34
    y += 40
    # rounded rect: corners as beastui.h ui_rrect (fill + corner coverage)
    rx, ry, rw, rh, r = 4, y, 120, 30, 8
    for j in range(rh):
        for i in range(rw):
            cx = r - 0.5 if i < r else (rw - r - 0.5 if i >= rw - r else None); cy = r - 0.5 if j < r else (rh - r - 0.5 if j >= rh - r else None)
            if cx is None or cy is None: cv.blend(rx + i, ry + j, Wc, 15); continue
            d = ((i + 0.5 - (cx + 0.5)) ** 2 + (j + 0.5 - (cy + 0.5)) ** 2) ** 0.5; cvv = r + 0.5 - d
            if cvv > 0: cv.blend(rx + i, ry + j, Wc, 15 if cvv >= 1 else int(cvv * 15 + 0.5))
    for ox, oy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):   # the halo: 4 diagonals (beastui.h ui_halo), alpha 0xc
        mkui.draw_text(pk, cv, 2, 140 + ox, y + 6 + oy, 'HALO-1', Wc, alpha=12)
    mkui.draw_text(pk, cv, 2, 140, y + 6, 'HALO-1', Wc)
    diff = [abs(a - b) for a, b in zip(c, cv.a)]; ink = sum(1 for v in cv.a if v)
    big, some = max(diff), sum(1 for v in diff if v)
    print(f't_ui: {ink} inked pixels, {some} differ (max {big})')
    ok = big <= 1 and some <= ink * 0.005 + 5 and ink > 10000
    print('t_ui:', 'OK' if ok else 'FAIL'); sys.exit(0 if ok else 1)


if __name__ == '__main__': main()
