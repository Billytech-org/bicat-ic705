#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""BillyBEAST UI pack (card file BFONT.PAK next to BEAST.APP): the restyle's fonts and icons
(docs/superpowers/specs/2026-12-25-beast-ui-restyle-design.md). BEAST reads the whole pack once at start into the
12,032 B tail of the module region behind the full screen (beastui.h); without the pack (or if it does not fit) BEAST
draws with B-ICAT's built-in 8x16 / 12x24 fonts as before.

  mkui.py pack [--large] OUT.PAK          build the pack (fonts from the pinned Atkinson Hyperlegible TTFs + own icons)
  mkui.py sheet PAK OUT.png [--scale N]   contact sheet: every font and icon as BEAST draws them (the reference renderer)
  mkui.py text PAK FONT "text" OUT.png    one line of text through the reference renderer (tests)

Fonts: Atkinson Hyperlegible Regular / Bold (Braille Institute of America, SIL OFL 1.1), fetched from google/fonts at a
pinned commit, checked by SHA-256 (FONTS below), cached in research_thirdparty/fonts/atkinson (OFL.txt beside them).
The pack holds rendered bitmaps of the fonts (an OFL "derivative"): it goes on the card with BFONT.TXT (OFL text and
the font's copyright), never under the reserved name "Atkinson Hyperlegible".
Icons: own designs (this file, ICONS), stroke-and-fill programs drawn by BEAST at any size (no bitmaps).

Format (little endian):
  pack   "BFN1" u8 nfont u8 nicon u16 total_len | u16 font_off[nfont] | u16 icon_off[nicon] | fonts | icons
  font   u8 cell_h u8 asc (baseline from the cell top) u8 first u8 count u16 bits_off (from the font header) u8 space_adv
         u8 0 | glyph[count] | bitmaps
  glyph  u16 off (from bits) u8 w u8 h s8 bx (left bearing) u8 top (rows from the cell top) u8 adv   (7 B; w = 0: none)
  bitmap w * h coverage values 0..15 (4 bits, high nibble first, rows packed without padding), the last byte padded
  icon   ops until 0xFF on a 256-unit square (x, y 0..255), drawn at n px: unit = n / 256
         0x1F SEG x0 y0 x1 y1 w          round-capped stroke, width w units
         0x2F POLY n x0 y0 ... (n pts)   filled convex polygon
         0x3F RING cx cy r w             circle outline
         0x4F LINE n w x0 y0 ...         polyline (n points, n - 1 round-capped strokes)
         F (low nibble) bit 0: accent colour (the second colour of the draw call)
"""
import hashlib, math, os, struct, sys, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
CACHE = os.environ.get('BFONT_CACHE', '<work>/research_thirdparty/fonts/atkinson')
GF = 'https://raw.githubusercontent.com/google/fonts/1cb311624b2ddf88e9e37873999d165a8cd28b46/ofl/atkinsonhyperlegible/'
GF_MAIN = 'https://raw.githubusercontent.com/google/fonts/main/ofl/atkinsonhyperlegible/'
FONTS = {   # file: sha256 (google/fonts ofl/atkinsonhyperlegible, upstream commit 1cb31162 of googlefonts/atkinson-hyperlegible)
    'AtkinsonHyperlegible-Regular.ttf': '7fb917c89019896d0b52ee84b7cbb3304c18cb90b19a62f5e32712bd23e97669',
    'AtkinsonHyperlegible-Bold.ttf': '5a3b0c8cc8ca545155150b4512a1fa248298df121c50d6557e651e61fbdab92f',
    'OFL.txt': 'f32d22b3908fcad2c86a74000614ec22e6a7f66ea7e867e616026a27aebdc143',
}
REG, BOLD = 'AtkinsonHyperlegible-Regular.ttf', 'AtkinsonHyperlegible-Bold.ttf'

# the pack's fonts, in BEAST's order (beastui.h UF_*): name, file, em px, first char, last char, coverage gamma
FONTSET = [
    ('body',  REG,  15, 32, 126, 0.80),   # UF_BODY  lists, card values, help text (full ASCII)
    ('bold',  BOLD, 15, 32, 90,  0.85),   # UF_BOLD  call signs, headings, buttons (space .. 'Z': capitals, digits)
    ('small', BOLD, 12, 32, 90,  0.80),   # UF_SMALL tab labels, map labels, status strip, chips (capitals)
    ('big',   BOLD, 26, 44, 58,  0.90),   # UF_BIG   distances, ETA, big numbers (',' .. ':' : digits , - . / :)
]
FONTSET_LARGE = [   # fontsize=2 (BFONTL.PAK): one step larger body / bold, the same small and big
    ('body',  REG,  17, 32, 126, 0.80),
    ('bold',  BOLD, 15, 32, 90,  0.85),
    ('small', BOLD, 12, 32, 90,  0.80),
    ('big',   BOLD, 20, 44, 58,  0.90),
]
UI_RAM = 12032      # the module region's tail behind the 480 x 252 screen (beastui.h UI_RAM)

# ---------------------------------------------------------------------------------------------------- the fonts
def font_file(name):
    p = os.path.join(CACHE, name)
    if not os.path.exists(p):
        os.makedirs(CACHE, exist_ok=True)
        for base in (GF, GF_MAIN):
            try:
                data = urllib.request.urlopen(base + name, timeout=30).read()
            except Exception:
                continue
            if hashlib.sha256(data).hexdigest() == FONTS[name]:
                open(p, 'wb').write(data); break
    if not os.path.exists(p):
        sys.exit(f'mkui: {name} not in {CACHE} and not fetched (google/fonts ofl/atkinsonhyperlegible)')
    h = hashlib.sha256(open(p, 'rb').read()).hexdigest()
    if h != FONTS[name]:
        sys.exit(f'mkui: {p}: SHA-256 {h} is not the pinned {FONTS[name]}')
    return p


def render_font(path, px, first, last, gamma):
    """-> (cell_h, asc, glyphs [(w, h, bx, top, adv, [coverage 0..15])], space_adv)"""
    from PIL import Image, ImageDraw, ImageFont
    f = ImageFont.truetype(path, px)
    asc, desc = f.getmetrics()
    # the cell: the tallest ASCII glyph above the baseline .. the deepest below (accents are not in the set)
    top_all, bot_all, raw = 99, -99, []
    for c in range(first, last + 1):
        ch = chr(c); pad = 6
        im = Image.new('L', (px * 2 + 2 * pad, asc + desc + 2 * pad), 0)
        ImageDraw.Draw(im).text((pad, asc + pad), ch, font=f, fill=255, anchor='ls')
        adv = int(round(f.getlength(ch)))
        bb = im.getbbox()
        if not bb or ch == ' ':
            raw.append((ch, adv, None)); continue
        g = im.crop(bb)
        top, bot = bb[1] - pad - asc, bb[3] - pad - asc            # relative to the baseline (negative = above)
        top_all, bot_all = min(top_all, top), max(bot_all, bot)
        raw.append((ch, adv, (g, bb[0] - pad, top)))
    a = -top_all; cell_h = a + bot_all
    glyphs = []
    for ch, adv, gi in raw:
        if gi is None:
            glyphs.append((0, 0, 0, 0, adv, [])); continue
        g, bx, top = gi; w, h = g.size
        cov = []
        for v in (g.get_flattened_data() if hasattr(g, 'get_flattened_data') else g.getdata()):
            x = (v / 255.0) ** gamma if v else 0.0
            cov.append(min(15, int(x * 15 + 0.5)))
        glyphs.append((w, h, bx, top + a, adv, cov))
    sp = int(round(f.getlength(' ')))
    return cell_h, a, glyphs, sp


def pack_font(spec):
    name, file, px, first, last, gamma = spec
    cell_h, asc, glyphs, sp = render_font(font_file(file), px, first, last, gamma)
    tab, bits = bytearray(), bytearray()
    for w, h, bx, top, adv, cov in glyphs:
        off = len(bits)
        if w:
            nib = cov + ([0] if len(cov) & 1 else [])
            bits += bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
        tab += struct.pack('<HBBbBB', off if w else 0, w, h, max(-128, min(127, bx)), max(0, top), min(255, adv))
    hdr_len = 8
    bits_off = hdr_len + len(tab)
    hdr = struct.pack('<BBBBHBB', cell_h, asc, first, last - first + 1, bits_off, sp, 0)
    return hdr + tab + bits

# ---------------------------------------------------------------------------------------------------- the icons
SEG, POLY, RING, LINE = 0x10, 0x20, 0x30, 0x40
A = 1   # accent flag


def arc(cx, cy, r, a0, a1, n):
    """points of an arc (degrees, 0 = up, clockwise), for LINE"""
    pts = []
    for i in range(n + 1):
        a = math.radians(a0 + (a1 - a0) * i / n)
        pts.append((round(cx + r * math.sin(a)), round(cy - r * math.cos(a))))
    return pts


def L(w, pts, acc=0):
    return (LINE | acc, w, pts)


def arrow_head(x, y, deg, size, acc=0):
    """filled triangle, tip at (x, y), pointing deg (0 = up)"""
    a = math.radians(deg); s = size
    def pt(ang, r): return (round(x + r * math.sin(ang)), round(y - r * math.cos(ang)))
    return (POLY | acc, [(x, y), pt(a + math.radians(180 - 32), s), pt(a + math.radians(180 + 32), s)])


def maneuver(bend, uturn=False, fork=False):
    """road arrow: a stem up from the bottom, then a bend of 'bend' degrees (right positive), and the head"""
    W = 34
    if uturn:
        pts = [(160, 236), (160, 120)] + arc(112, 120, 48, 90, -90, 8)[1:] + [(64, 150)]
        return [L(W, pts), arrow_head(64, 200, 180, 70)]
    sx, sy = 128, 236; jx, jy = 128, 130
    a = math.radians(bend); ln = 84 if abs(bend) < 120 else 64
    if abs(bend) >= 120: jy = 104
    ex, ey = jx + ln * math.sin(a), jy - ln * math.cos(a)
    out = []
    if fork:   # the other branch, thin and in the accent (dim) colour
        b = math.radians(-bend)
        out.append(L(20, [(jx, jy), (round(jx + 70 * math.sin(b)), round(jy - 70 * math.cos(b)))], A))
    hx, hy = jx + (ln + 40) * math.sin(a), jy - (ln + 40) * math.cos(a)
    out.append(L(W, [(sx, sy), (jx, jy), (round(ex), round(ey))]))
    out.append(arrow_head(round(hx), round(hy), bend, 78))
    return out


# icon programs (beastui.h UI_* in this order). Own designs: line icons, 18-22 unit strokes on the 256 grid.
ICONS = [
    ('map', [L(18, [(36, 64), (96, 40), (160, 64), (220, 40), (220, 192), (160, 216), (96, 192), (36, 216), (36, 64)]),
             L(14, [(96, 40), (96, 192)]), L(14, [(160, 64), (160, 216)])]),
    ('nav', [(POLY, [(128, 26), (128, 178), (54, 226)]), (POLY, [(128, 26), (202, 226), (128, 178)])]),
    ('heard', [(SEG, 128, 128, 128, 128, 40), L(18, arc(128, 128, 56, 225, 315, 5)), L(18, arc(128, 128, 56, 45, 135, 5)),
               L(18, arc(128, 128, 100, 228, 312, 6)), L(18, arc(128, 128, 100, 48, 132, 6))]),
    ('stations', [(SEG, 56, 64, 56, 64, 36), (SEG, 56, 128, 56, 128, 36), (SEG, 56, 192, 56, 192, 36),
                  (SEG, 100, 64, 216, 64, 20), (SEG, 100, 128, 216, 128, 20), (SEG, 100, 192, 196, 192, 20)]),
    ('msg', [L(18, [(56, 48), (200, 48), (224, 72), (224, 152), (200, 176), (120, 176), (72, 222), (80, 176), (56, 176),
                    (32, 152), (32, 72), (56, 48)]), (SEG, 80, 96, 176, 96, 16, A), (SEG, 80, 132, 148, 132, 16, A)]),
    ('beacon', [L(18, [(84, 230), (128, 96), (172, 230)]), (SEG, 100, 180, 156, 180, 14), (SEG, 128, 84, 128, 84, 34),
                L(16, arc(128, 84, 46, 230, 310, 4), A), L(16, arc(128, 84, 46, 50, 130, 4), A),
                L(16, arc(128, 84, 84, 236, 304, 5), A), L(16, arc(128, 84, 84, 56, 124, 5), A)]),
    ('exit', [L(20, arc(128, 140, 86, 35, 325, 12)), (SEG, 128, 30, 128, 128, 22)]),
    ('gps', [(RING, 128, 128, 70, 18), (SEG, 128, 128, 128, 128, 36, A), (SEG, 128, 20, 128, 58, 18),
             (SEG, 128, 198, 128, 236, 18), (SEG, 20, 128, 58, 128, 18), (SEG, 198, 128, 236, 128, 18)]),
    ('rx', [(SEG, 128, 32, 128, 170, 24), arrow_head(128, 228, 180, 92)]),
    ('tx', [(SEG, 128, 224, 128, 86, 24), arrow_head(128, 28, 0, 92)]),
    ('is', [(RING, 128, 128, 96, 18), L(14, arc(128, 128, 96, 0, 0, 1)[:1] + [(84, 128), (128, 224)]),
            L(14, [(128, 32), (172, 128), (128, 224)]), (SEG, 36, 128, 220, 128, 14), (SEG, 52, 80, 204, 80, 12),
            (SEG, 52, 176, 204, 176, 12)]),
    ('plus', [(SEG, 128, 48, 128, 208, 30), (SEG, 48, 128, 208, 128, 30)]),
    ('minus', [(SEG, 48, 128, 208, 128, 30)]),
    ('layers', [(POLY, [(128, 40), (230, 100), (128, 160), (26, 100)]),
                L(18, [(40, 140), (128, 192), (216, 140)], A), L(18, [(40, 180), (128, 232), (216, 180)], A)]),
    ('follow', [(RING, 128, 128, 90, 18), (RING, 128, 128, 46, 16), (SEG, 128, 128, 128, 128, 30, A)]),
    ('back', [L(30, [(160, 44), (76, 128), (160, 212)])]),
    ('up', [L(30, [(44, 164), (128, 80), (212, 164)])]),
    ('down', [L(30, [(44, 92), (128, 176), (212, 92)])]),
    ('north', [(POLY, [(128, 16), (184, 200), (128, 166)]), (POLY | A, [(128, 16), (128, 166), (72, 200)])]),
    ('warn', [L(20, [(128, 30), (234, 220), (22, 220), (128, 30)]), (SEG, 128, 96, 128, 160, 24), (SEG, 128, 192, 128, 192, 26)]),
    ('check', [L(30, [(40, 136), (100, 196), (218, 64)])]),
    ('gear', [(RING, 128, 128, 66, 34), (RING, 128, 128, 24, 18)] +
             [(SEG, round(128 + 74 * math.sin(math.radians(a))), round(128 - 74 * math.cos(math.radians(a))),
               round(128 + 104 * math.sin(math.radians(a))), round(128 - 104 * math.cos(math.radians(a))), 36) for a in range(0, 360, 45)]),
    ('search', [(RING, 108, 108, 68, 22), (SEG, 160, 160, 222, 222, 32)]),
    ('speaker', [(POLY, [(36, 96), (84, 96), (84, 160), (36, 160)]), (POLY, [(84, 96), (148, 44), (148, 212), (84, 160)]),
                 L(16, arc(140, 128, 52, 50, 130, 4), A), L(16, arc(140, 128, 88, 54, 126, 5), A)]),
    ('play', [(POLY, [(72, 40), (216, 128), (72, 216)])]),
    ('stop', [(POLY, [(60, 60), (196, 60), (196, 196), (60, 196)])]),
    ('send', [(POLY, [(24, 112), (232, 32), (120, 136)]), (POLY | A, [(120, 136), (232, 32), (148, 228)])]),
    ('los', [(POLY, [(16, 220), (88, 100), (150, 220)]), (POLY, [(110, 220), (176, 130), (240, 220)]),
             (SEG, 24, 70, 232, 92, 12, A), (SEG, 24, 70, 24, 70, 26, A), (SEG, 232, 92, 232, 92, 26, A)]),
    ('pin', [(RING, 128, 100, 56, 30), (POLY, [(76, 128), (180, 128), (128, 236)]), (SEG, 128, 100, 128, 100, 26, A)]),
    ('clock', [(RING, 128, 128, 96, 18), L(18, [(128, 64), (128, 128), (176, 152)])]),
    ('star', [(POLY, [(128, 20), (160, 110), (96, 110)]), (POLY, [(20, 104), (236, 104), (128, 176)]),
              (POLY, [(128, 150), (196, 236), (160, 110)]), (POLY, [(128, 150), (96, 110), (60, 236)])]),
    ('msgnew', [(SEG, 128, 128, 128, 128, 120)]),        # a dot (unread badge)
    ('m_straight', maneuver(0)),
    ('m_slight', maneuver(40)),
    ('m_turn', maneuver(90)),
    ('m_sharp', maneuver(135)),
    ('m_uturn', maneuver(0, uturn=True)),
    ('m_keep', maneuver(30, fork=True)),
    ('m_arrive', [(RING, 128, 150, 60, 20, A), (SEG, 128, 150, 128, 150, 40, A), L(18, [(128, 150), (128, 28)]),
                  (POLY, [(128, 28), (214, 56), (128, 84)])]),
]
ICON_IDS = [n for n, _ in ICONS]


def pack_icon(ops):
    b = bytearray()
    for op in ops:
        t = op[0]
        kind = t & 0xF0; fl = t & 0x0F
        if kind == SEG:
            _, x0, y0, x1, y1, w = op[:6]; fl |= op[6] if len(op) > 6 else 0
            b += bytes([SEG | fl, x0, y0, x1, y1, w])
        elif kind == RING:
            _, cx, cy, r, w = op[:5]; fl |= op[5] if len(op) > 5 else 0
            b += bytes([RING | fl, cx, cy, r, w])
        elif kind == POLY:
            pts = op[1]; b += bytes([POLY | fl, len(pts)]) + bytes(max(0, min(255, v)) for p in pts for v in p)
        elif kind == LINE:
            w, pts = op[1], op[2]; b += bytes([LINE | fl, len(pts), w]) + bytes(max(0, min(255, v)) for p in pts for v in p)
    for v in b:
        assert 0 <= v <= 255
    return bytes(b) + b'\xff'


def build(out, large=False):
    fonts = [pack_font(s) for s in (FONTSET_LARGE if large else FONTSET)]
    icons = [pack_icon(ops) for _, ops in ICONS]
    head = 8 + 2 * len(fonts) + 2 * len(icons)
    offs, body = [], bytearray()
    for blob in fonts + icons:
        if len(body) & 1: body += b'\0'           # u16 fields of a font: even offsets
        offs.append(head + len(body)); body += blob
    total = head + len(body)
    data = struct.pack('<4sBBH', b'BFN1', len(fonts), len(icons), total) + struct.pack(f'<{len(offs)}H', *offs) + body
    assert len(data) == total and total < 65536
    open(out, 'wb').write(data)
    fs = [len(f) for f in fonts]; isz = sum(len(i) for i in icons)
    print(f'{os.path.basename(out)}: {total} B ({UI_RAM - total} B left of the {UI_RAM} B UI area); fonts '
          + ', '.join(f'{s[0]} {s[2]}px {n} B' for s, n in zip(FONTSET_LARGE if large else FONTSET, fs))
          + f'; {len(icons)} icons {isz} B')
    if total > UI_RAM:
        sys.exit(f'mkui: {out} is {total} B: over the {UI_RAM} B UI area')
    notice(os.path.join(os.path.dirname(os.path.abspath(out)), 'BFONT.TXT'))
    return data


def notice(path):
    """BFONT.TXT beside the pack on the card: what is in it, and the font's licence (OFL 1.1 asks for it)"""
    ofl = open(font_file('OFL.txt'), encoding='utf-8').read()
    head = ('BFONT.PAK / BFONTL.PAK: BillyBEAST screen fonts and icons.\n'
            'Fonts: bitmaps rendered from Atkinson Hyperlegible Regular and Bold (Braille Institute of America, Inc.,\n'
            'https://github.com/googlefonts/atkinson-hyperlegible), licensed under the SIL Open Font License 1.1 below.\n'
            'The rendered bitmaps are a Modified Version under that licence and carry none of its Reserved Font Names.\n'
            'Icons: own designs (apps/beast/tools/mkui.py), MIT.\n\n')
    open(path, 'w', newline='\r\n').write(head + ofl)

# ---------------------------------------------------------------------------------------------------- reference renderer
class Pack:
    """the pack read back, drawn the way beastui.h draws it (same coverage rules), into an RGBA float canvas"""
    def __init__(self, data):
        if data[:4] != b'BFN1': raise ValueError('not a BFN1 pack')
        self.d = data; self.nf, self.ni, total = struct.unpack_from('<BBH', data, 4)
        if total != len(data): raise ValueError('length')
        offs = struct.unpack_from(f'<{self.nf + self.ni}H', data, 8)
        self.fo, self.io = offs[:self.nf], offs[self.nf:]

    def font(self, i):
        o = self.fo[i]; cell_h, asc, first, count, bits, sp, _ = struct.unpack_from('<BBBBHBB', self.d, o)
        return dict(o=o, cell_h=cell_h, asc=asc, first=first, count=count, bits=o + bits, sp=sp)

    def glyph(self, f, ch):
        c = ord(ch)
        if c == 32: return None
        if not (f['first'] <= c < f['first'] + f['count']) and 97 <= c <= 122: c -= 32    # capitals-only font (beastui.h)
        if not (f['first'] <= c < f['first'] + f['count']): c = ord('?')
        if not (f['first'] <= c < f['first'] + f['count']): return None
        off, w, h, bx, top, adv = struct.unpack_from('<HBBbBB', self.d, f['o'] + 8 + 7 * (c - f['first']))
        return off, w, h, bx, top, adv

    def adv(self, f, ch):
        if ch == ' ': return f['sp']
        g = self.glyph(f, ch); return g[5] if g else f['sp']

    def text_w(self, fi, s):
        f = self.font(fi); return sum(self.adv(f, ch) for ch in s)


class Canvas:
    def __init__(self, w, h, bg=(16, 20, 28)):
        self.w, self.h = w, h; self.px = [list(bg) for _ in range(w * h)]

    def blend(self, x, y, col, a):
        if a <= 0 or not (0 <= x < self.w and 0 <= y < self.h): return
        a = min(15, a); p = self.px[y * self.w + x]
        for k in range(3): p[k] = (col[k] * a + p[k] * (15 - a)) / 15

    def cov(self, x, y, col, c):
        """coverage c (0..1, float) as beastui.h ui_px: alpha nibble round(c * 15)"""
        self.blend(x, y, col, int(c * 15 + 0.5) if c < 1 else 15)

    def image(self, scale=1):
        from PIL import Image
        im = Image.new('RGB', (self.w, self.h))
        im.putdata([tuple(int(min(255, v)) for v in p) for p in self.px])
        return im.resize((self.w * scale, self.h * scale), Image.NEAREST) if scale > 1 else im


def draw_text(pk, cv, fi, x, y, s, col, alpha=15):
    """y = the cell top; returns the end x. alpha: the colour's alpha nibble (beastui.h ui_px: coverage * alpha / 15)"""
    f = pk.font(fi)
    for ch in s:
        g = pk.glyph(f, ch)
        if g and g[1]:
            off, w, h, bx, top, adv = g
            for j in range(h):
                for i in range(w):
                    n = j * w + i; b = pk.d[f['bits'] + off + (n >> 1)]
                    v = (b >> 4) if not (n & 1) else (b & 15)
                    if v: cv.blend(x + bx + i, y + top + j, col, v * alpha // 15)
        x += pk.adv(f, ch)
    return x


def _seg(cv, x0, y0, x1, y1, r, col):
    xa, xb = int(min(x0, x1) - r - 1), int(max(x0, x1) + r + 2)
    ya, yb = int(min(y0, y1) - r - 1), int(max(y0, y1) + r + 2)
    dx, dy = x1 - x0, y1 - y0; ll = dx * dx + dy * dy
    for y in range(ya, yb):
        for x in range(xa, xb):
            px, py = x + 0.5 - x0, y + 0.5 - y0
            t = 0.0 if ll < 1e-6 else max(0.0, min(1.0, (px * dx + py * dy) / ll))
            ex, ey = px - t * dx, py - t * dy
            c = r + 0.5 - math.sqrt(ex * ex + ey * ey)
            if c > 0: cv.cov(x, y, col, min(1.0, c))


def _ring(cv, cx, cy, R, r, col):
    for y in range(int(cy - R - r - 1), int(cy + R + r + 2)):
        for x in range(int(cx - R - r - 1), int(cx + R + r + 2)):
            d = math.hypot(x + 0.5 - cx, y + 0.5 - cy)
            c = r + 0.5 - abs(d - R)
            if c > 0: cv.cov(x, y, col, min(1.0, c))


def _poly(cv, pts, col):
    n = len(pts); area = sum(pts[i][0] * pts[(i + 1) % n][1] - pts[(i + 1) % n][0] * pts[i][1] for i in range(n))
    s = 1 if area > 0 else -1
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    E = []
    for i in range(n):
        ax, ay = pts[i]; bx, by = pts[(i + 1) % n]; ex, ey = bx - ax, by - ay; ln = math.hypot(ex, ey) or 1
        E.append((ax, ay, -ey * s / ln, ex * s / ln))     # inward normal
    for y in range(int(min(ys)) - 1, int(max(ys)) + 2):
        for x in range(int(min(xs)) - 1, int(max(xs)) + 2):
            m = min((x + 0.5 - ax) * nx + (y + 0.5 - ay) * ny for ax, ay, nx, ny in E)
            c = m + 0.5
            if c > 0: cv.cov(x, y, col, min(1.0, c))


def draw_icon(pk, cv, k, x, y, n, col, acc, mirror=False):
    d = pk.d; o = pk.io[k]; u = n / 256.0
    X = lambda v: x + ((255 - v) if mirror else v) * u
    Y = lambda v: y + v * u
    while d[o] != 0xFF:
        op = d[o]; c = acc if op & 1 else col; kind = op & 0xF0
        if kind == SEG:
            _seg(cv, X(d[o + 1]), Y(d[o + 2]), X(d[o + 3]), Y(d[o + 4]), d[o + 5] * u / 2, c); o += 6
        elif kind == RING:
            _ring(cv, X(d[o + 1]), Y(d[o + 2]), d[o + 3] * u, d[o + 4] * u / 2, c); o += 5
        elif kind == POLY:
            m = d[o + 1]; _poly(cv, [(X(d[o + 2 + 2 * i]), Y(d[o + 3 + 2 * i])) for i in range(m)], c); o += 2 + 2 * m
        elif kind == LINE:
            m, w = d[o + 1], d[o + 2]; P = [(X(d[o + 3 + 2 * i]), Y(d[o + 4 + 2 * i])) for i in range(m)]
            for i in range(m - 1): _seg(cv, P[i][0], P[i][1], P[i + 1][0], P[i + 1][1], w * u / 2, c)
            o += 3 + 2 * m
        else:
            raise ValueError(f'icon {k}: op 0x{op:02x}')


def sheet(pak, out, scale=2):
    pk = Pack(open(pak, 'rb').read())
    cv = Canvas(480, 400); W, ACC, DIM = (240, 240, 240), (255, 154, 46), (150, 160, 170)
    y = 4; names = ['body', 'bold', 'small', 'big']
    samples = ['N0TST-9  34.7304 N  86.5861 W  The quick brown fox, 0O 1lI', 'N0TST-9  STATIONS  HEARD 144.390',
               'MAP NAV HEARD STATIONS MSG BEACON EXIT 12:47', '0.4 12:54 1234567890']
    for i in range(pk.nf):
        f = pk.font(i); draw_text(pk, cv, 2, 4, y, f'{names[i] if i < 4 else i} ({f["cell_h"]} px cell)', DIM)
        y += pk.font(2)['cell_h'] + 1
        draw_text(pk, cv, i, 4, y, samples[i] if i < 4 else 'Sample', W); y += f['cell_h'] + 6
    x = 4
    for k in range(pk.ni):
        n = 44 if ICON_IDS[k].startswith('m_') else 28
        if x + n > 476: x = 4; y += 50
        draw_icon(pk, cv, k, x, y, n, W, ACC); x += n + 8
    y += 54; x = 4
    for k in range(pk.ni):
        if ICON_IDS[k].startswith('m_'): continue
        if x + 20 > 476: x = 4; y += 22
        draw_icon(pk, cv, k, x, y, 16, W, ACC); x += 22
    cv.image(scale).save(out)
    print(out)


def main():
    a = sys.argv[1:]
    if not a: sys.exit(__doc__)
    if a[0] == 'pack':
        large = '--large' in a; a = [x for x in a if x != '--large']
        build(a[1], large)
    elif a[0] == 'sheet':
        sc = int(a[a.index('--scale') + 1]) if '--scale' in a else 2
        sheet(a[1], a[2], sc)
    elif a[0] == 'text':
        pk = Pack(open(a[1], 'rb').read()); fi = int(a[2]); s = a[3]
        f = pk.font(fi); cv = Canvas(pk.text_w(fi, s) + 8, f['cell_h'] + 4)
        draw_text(pk, cv, fi, 4, 2, s, (240, 240, 240)); cv.image(4).save(a[4])
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
