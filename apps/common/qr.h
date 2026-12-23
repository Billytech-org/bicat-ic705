/* Minimal QR code encoder for B-ICAT apps (ABOUT screens: a link to the app's manual page).
 * Byte mode, error correction L, versions 1-4 (up to 78 bytes; a URL such as
 * https://billytech.org/ham/icom/ic705/nixie is version 3), all eight masks tried, the lowest penalty kept
 * (ISO/IEC 18004 rules N1-N4). Header-only, no libc, ~2 KB of code. Host-tested: codewords read back and checked
 * (apps/common/test/qr_verify.py: format bits, RS syndromes, data, OpenCV decode).
 *   int n = qr_encode("https://...", m);   m: uint8_t[QR_MAX * QR_MAX], 1 = dark; returns the size (21..33), 0 = too long
 *   qr_draw(surf, x, y, m, n, scale)       draws it with a 4-module white quiet zone
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_QR_H
#define APP_QR_H
#include <stdint.h>

#define QR_MAX 33
static const uint8_t QR_DATA[5] = { 0, 19, 34, 55, 80 };   /* data codewords, level L                          */
static const uint8_t QR_ECC[5]  = { 0, 7, 10, 15, 20 };    /* error correction codewords (one block)           */

static uint8_t qr__mul(uint8_t a, uint8_t b)               /* GF(256), polynomial 0x11d                         */
{
    uint8_t r = 0;
    while (b) { if (b & 1) r ^= a; a = (uint8_t)((a << 1) ^ (a & 0x80 ? 0x1d : 0)); b >>= 1; }
    return r;
}
static void qr__rs(const uint8_t *d, int nd, uint8_t *ecc, int ne)
{
    uint8_t g[32] = { 1 }; int gl = 1;                     /* generator (x - a^0)(x - a^1)...                   */
    uint8_t a = 1;
    for (int i = 0; i < ne; i++) {
        g[gl] = 0;
        for (int j = gl; j > 0; j--) g[j] = (uint8_t)(g[j - 1] ^ qr__mul(g[j], a));
        g[0] = qr__mul(g[0], a); gl++;
        a = qr__mul(a, 2);
    }
    /* g[] holds coefficients low -> high; division with the high coefficient first */
    for (int i = 0; i < ne; i++) ecc[i] = 0;
    for (int i = 0; i < nd; i++) {
        uint8_t f = (uint8_t)(d[i] ^ ecc[0]);
        for (int j = 0; j < ne - 1; j++) ecc[j] = (uint8_t)(ecc[j + 1] ^ qr__mul(g[ne - 1 - j], f));
        ecc[ne - 1] = qr__mul(g[0], f);
    }
}

/* matrix: bit0 = dark, bit1 = function module (not data, not masked) */
static void qr__set(uint8_t *m, int n, int x, int y, int dark) { if (x >= 0 && y >= 0 && x < n && y < n) m[y * QR_MAX + x] = (uint8_t)(2 | (dark ? 1 : 0)); }
static void qr__finder(uint8_t *m, int n, int cx, int cy)
{
    for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {
        int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy, k = d > e ? d : e;
        qr__set(m, n, cx + dx, cy + dy, k != 2 && k != 4);
    }
}
static int qr__mask(int k, int x, int y)
{
    switch (k) {
    case 0: return (x + y) % 2 == 0;           case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;                 case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;   case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}
static void qr__format(uint8_t *m, int n, int mask)
{
    int d = (1 << 3) | mask, r = d << 10;                  /* level L = 01                                      */
    for (int i = 14; i >= 10; i--) if (r >> i & 1) r ^= 0x537 << (i - 10);
    int f = ((d << 10) | r) ^ 0x5412;
    for (int i = 0; i <= 5; i++) qr__set(m, n, 8, i, f >> i & 1);
    qr__set(m, n, 8, 7, f >> 6 & 1); qr__set(m, n, 8, 8, f >> 7 & 1); qr__set(m, n, 7, 8, f >> 8 & 1);
    for (int i = 9; i < 15; i++) qr__set(m, n, 14 - i, 8, f >> i & 1);
    for (int i = 0; i < 8; i++) qr__set(m, n, n - 1 - i, 8, f >> i & 1);
    for (int i = 8; i < 15; i++) qr__set(m, n, 8, n - 15 + i, f >> i & 1);
    qr__set(m, n, 8, n - 8, 1);                            /* the dark module                                   */
}
static int qr__penalty(const uint8_t *m, int n)
{
    int p = 0, dark = 0;
    for (int a = 0; a < 2; a++)                            /* N1: runs of 5+; N3: 1:1:3:1:1 finder-like         */
        for (int i = 0; i < n; i++) {
            int run = 0, prev = -1; unsigned w = 0;
            for (int j = 0; j < n; j++) {
                int c = (a ? m[j * QR_MAX + i] : m[i * QR_MAX + j]) & 1;
                if (c == prev) { run++; if (run == 5) p += 3; else if (run > 5) p++; } else { run = 1; prev = c; }
                w = ((w << 1) | (unsigned)c) & 0x7ff;
                if (j >= 10 && (w == 0x05d || w == 0x5d0)) p += 40;
            }
        }
    for (int y = 0; y < n - 1; y++) for (int x = 0; x < n - 1; x++) {       /* N2: 2 x 2 blocks                  */
        int c = m[y * QR_MAX + x] & 1;
        if ((m[y * QR_MAX + x + 1] & 1) == c && (m[(y + 1) * QR_MAX + x] & 1) == c && (m[(y + 1) * QR_MAX + x + 1] & 1) == c) p += 3;
    }
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) dark += m[y * QR_MAX + x] & 1;
    int pct = dark * 100 / (n * n), k = (pct > 50 ? pct - 50 : 50 - pct) / 5;   /* N4: dark share                   */
    return p + k * 10;
}

static int qr_encode(const char *text, uint8_t *out)
{
    int len = 0; while (text[len]) len++;
    int v = 1; while (v <= 4 && len + 2 > QR_DATA[v]) v++;  /* 4 + 8 bits of header                               */
    if (v > 4) return 0;
    int n = 17 + 4 * v, nd = QR_DATA[v], ne = QR_ECC[v];
    uint8_t cw[100]; int bit = 0;
    for (int i = 0; i < nd + ne; i++) cw[i] = 0;
#define QR_PUT(val, nb) for (int b_ = (nb) - 1; b_ >= 0; b_--, bit++) if ((val) >> b_ & 1) cw[bit >> 3] |= (uint8_t)(0x80 >> (bit & 7))
    QR_PUT(4, 4); QR_PUT(len, 8);
    for (int i = 0; i < len; i++) QR_PUT((uint8_t)text[i], 8);
    bit += 4; if (bit > nd * 8) bit = nd * 8;              /* terminator                                         */
    int pos = (bit + 7) / 8;
    for (int i = 0; pos < nd; i++) cw[pos++] = i & 1 ? 0x11 : 0xec;
#undef QR_PUT
    qr__rs(cw, nd, cw + nd, ne);

#ifdef QR_STACK                                            /* app opt-in: 2 x 1089 B on the stack, not in the bss   */
    uint8_t base[QR_MAX * QR_MAX], tmp[QR_MAX * QR_MAX];
#else
    static uint8_t base[QR_MAX * QR_MAX], tmp[QR_MAX * QR_MAX];
#endif
    for (int i = 0; i < QR_MAX * QR_MAX; i++) base[i] = 0;
    qr__finder(base, n, 3, 3); qr__finder(base, n, n - 4, 3); qr__finder(base, n, 3, n - 4);
    for (int i = 8; i < n - 8; i++) { qr__set(base, n, i, 6, i % 2 == 0); qr__set(base, n, 6, i, i % 2 == 0); }
    if (v > 1) { int c = n - 7; for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
        int d = dx < 0 ? -dx : dx, e = dy < 0 ? -dy : dy; qr__set(base, n, c + dx, c + dy, (d > e ? d : e) != 1); } }
    qr__format(base, n, 0);                                /* reserves the format areas                          */
    int k = 0, total = (nd + ne) * 8;                      /* data: two-column zigzag from the bottom right      */
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < n; vert++)
            for (int j = 0; j < 2; j++) {
                int x = right - j, up = ((right + 1) & 2) == 0, y = up ? n - 1 - vert : vert;
                if (base[y * QR_MAX + x] & 2) continue;
                int d = k < total ? cw[k >> 3] >> (7 - (k & 7)) & 1 : 0; k++;
                base[y * QR_MAX + x] = (uint8_t)d;
            }
    }
    int best = -1, bp = 0x7fffffff;
    for (int mk = 0; mk < 8; mk++) {
        for (int i = 0; i < QR_MAX * QR_MAX; i++) tmp[i] = base[i];
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) if (!(tmp[y * QR_MAX + x] & 2) && qr__mask(mk, x, y)) tmp[y * QR_MAX + x] ^= 1;
        qr__format(tmp, n, mk);
        int p = qr__penalty(tmp, n);
        if (p < bp) { bp = p; best = mk; for (int i = 0; i < QR_MAX * QR_MAX; i++) out[i] = tmp[i]; }
    }
    for (int i = 0; i < QR_MAX * QR_MAX; i++) out[i] &= 1;
    return best >= 0 ? n : 0;
}

#ifdef GFX_FONT_S
/* draw with a 4-module white quiet zone: (n + 8) * scale pixels square */
static void qr_draw(struct gfx_surf *s, int x0, int y0, const uint8_t *m, int n, int sc)
{
    gfx_fill(s, x0, y0, (n + 8) * sc, (n + 8) * sc, GFX_ARGB(0xff, 0xff, 0xff, 0xff));
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++)
        if (m[y * QR_MAX + x]) gfx_fill(s, x0 + (x + 4) * sc, y0 + (y + 4) * sc, sc, sc, GFX_ARGB(0xff, 0, 0, 0));
}
#endif
#endif
