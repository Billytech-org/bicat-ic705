/* B-ICAT gfx (see gfx.h). SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "gfx.h"
#include "font.h"

gfx_px gfx_from_argb8888(uint32_t c)
{
    return GFX_ARGB(c >> 24, (c >> 16) & 255, (c >> 8) & 255, c & 255);
}

static inline int clip(struct gfx_surf *s, int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > s->w) *w = s->w - *x;
    if (*y + *h > s->h) *h = s->h - *y;
    return *w > 0 && *h > 0;
}

void gfx_fill(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c)
{
    if (!clip(s, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        gfx_px *p = s->px + (y + j) * s->stride + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

void gfx_blend_px(struct gfx_surf *s, int x, int y, gfx_px c)
{
    if ((unsigned)x >= (unsigned)s->w || (unsigned)y >= (unsigned)s->h) return;
    gfx_px *p = s->px + y * s->stride + x;
    uint32_t sa = c >> 12;
    if (sa == 15 || (*p >> 12) == 0) { if (sa) *p = c; return; }
    if (!sa) return;
    uint32_t d = *p, da = d >> 12, oa = sa + da * (15 - sa) / 15, r = oa << 12;
    for (int sh = 0; sh <= 8; sh += 4) {
        uint32_t sc = (c >> sh) & 15, dc = (d >> sh) & 15;
        r |= ((sc * sa * 15 + dc * da * (15 - sa)) / (oa * 15)) << sh;
    }
    *p = (gfx_px)r;
}

void gfx_hline(struct gfx_surf *s, int x, int y, int w, gfx_px c) { gfx_fill(s, x, y, w, 1, c); }
void gfx_vline(struct gfx_surf *s, int x, int y, int h, gfx_px c) { gfx_fill(s, x, y, 1, h, c); }

void gfx_line(struct gfx_surf *s, int x0, int y0, int x1, int y1, gfx_px c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        gfx_blend_px(s, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

void gfx_frame(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c)
{
    gfx_hline(s, x, y, w, c); gfx_hline(s, x, y + h - 1, w, c);
    gfx_vline(s, x, y, h, c); gfx_vline(s, x + w - 1, y, h, c);
}

const uint8_t *gfx_font8(int ch) { return font_8x16[ch >= 32 && ch < 128 ? ch - 32 : 0]; }
int gfx_text_w(const char *t, int font)
{
    int n = 0;
    while (t[n]) n++;
    return n * (font == GFX_FONT_L ? 12 : 8);
}

int gfx_text(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c)
{
    for (; *t; t++) {
        unsigned ch = (unsigned char)*t;
        if (ch < 32 || ch > 127) ch = '?';          /* 127 = trademark sign */
        if (font == GFX_FONT_L) {
            const uint8_t *g = font_12x24[ch - 32];
            for (int r = 0; r < 24; r++) {
                unsigned bits = (unsigned)g[r * 2] << 8 | g[r * 2 + 1];
                for (int i = 0; i < 12; i++)
                    if (bits & (0x8000u >> i)) gfx_blend_px(s, x + i, y + r, c);
            }
            x += 12;
        } else {
            const uint8_t *g = font_8x16[ch - 32];
            for (int r = 0; r < 16; r++)
                for (int i = 0; i < 8; i++)
                    if (g[r] & (0x80u >> i)) gfx_blend_px(s, x + i, y + r, c);
            x += 8;
        }
    }
    return x;
}

/* ---- .BIC ---- */
static inline uint32_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static inline uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int gfx_bic_info(const void *bic, uint32_t len, int *w, int *h)
{
    const uint8_t *b = bic;
    if (len < 16 || b[0] != 'B' || b[1] != 'I' || b[2] != 'C' || b[3] != '1') return -1;
    uint32_t fmt = b[8], colors = rd16(b + 10), dlen = rd32(b + 12);
    if ((fmt != 0 && fmt != 3) || colors == 0 || colors > 256) return -2;
    if (16 + colors * 4 + dlen > len) return -3;
    *w = (int)rd16(b + 4); *h = (int)rd16(b + 6);
    return (*w > 0 && *h > 0) ? 0 : -4;
}

int gfx_bic_draw(struct gfx_surf *s, int x, int y, const void *bic, uint32_t len)
{
    int w, h, r = gfx_bic_info(bic, len, &w, &h);
    if (r) return r;
    const uint8_t *b = bic;
    uint32_t colors = rd16(b + 10), dlen = rd32(b + 12);
    const uint8_t *pal = b + 16, *d = pal + colors * 4, *end = d + dlen;
    int transp = b[9] & 1, rle = b[8] == 0;
    uint32_t n = 0, total = (uint32_t)w * (uint32_t)h;
    while (n < total && d < end) {
        uint32_t run, lit;
        if (rle) {
            uint32_t c = *d++;
            if (c < 128) { lit = 1; run = c + 1; }
            else { lit = 0; run = c - 125; if (d >= end) break; }
        } else { lit = 1; run = 1; }
        for (uint32_t k = 0; k < run && n < total; k++, n++) {
            uint32_t idx;
            if (lit) { if (d >= end) return -5; idx = *d++; } else idx = *d;
            if (idx >= colors || (transp && idx == 0)) continue;
            gfx_blend_px(s, x + (int)(n % (uint32_t)w), y + (int)(n / (uint32_t)w),
                         gfx_from_argb8888(rd32(pal + idx * 4)));
        }
        if (rle && !lit) d++;
    }
    return n == total ? 0 : -6;
}

char *gfx_utoa(char *p, uint32_t v)
{
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}
