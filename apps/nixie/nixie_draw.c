/* Nixie tube renderer, see nixie_draw.h. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "nixie_draw.h"
#include "glyphs.h"

#define GX 13            /* glyph box offset inside the tube                                                     */
#define GY 16

static inline uint16_t argb(unsigned a, unsigned r, unsigned g, unsigned b)
{ return (uint16_t)((a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4)); }

/* src over dst, both ARGB4444, plus an extra 0..255 coverage */
static inline uint16_t over(uint16_t d, uint16_t s, unsigned cov)
{
    unsigned sa = ((s >> 12) * cov + 127) / 255;
    if (!sa) return d;
    unsigned da = d >> 12, oa = sa + da * (15 - sa) / 15, r = oa << 12;
    if (!oa) return 0;
    for (int sh = 0; sh <= 8; sh += 4) {
        unsigned sc = (s >> sh) & 15, dc = (d >> sh) & 15;
        r |= ((sc * sa * 15 + dc * da * (15 - sa)) / (oa * 15)) << sh;
    }
    return (uint16_t)r;
}

const struct nx_theme nx_themes[NX_NTHEME] = {
    /*  name          core      hot       neon      halo      cathode   glass     bg       */
    { "Classic neon", 0xffecc4, 0xffb25c, 0xff7a1e, 0xff6010, 0x4a3426, 0x100c0a, 0x111111 },
    { "Ice blue",     0xe8f8ff, 0x9ce4ff, 0x30b4ff, 0x1080ff, 0x2a3640, 0x080c10, 0x050a10 },
    { "Phosphor",     0xeaffe0, 0x9cff8a, 0x30ff40, 0x10c020, 0x2c3a2a, 0x080e08, 0x040a04 },
    { "Violet argon", 0xf8e8ff, 0xd0a0ff, 0xa050ff, 0x7020e0, 0x3a2a48, 0x0c0810, 0x0a0610 },
    { "Red alert",    0xffe0d8, 0xff8070, 0xff2818, 0xe00808, 0x4a2622, 0x100808, 0x100404 },
};
static const struct nx_theme *TH = &nx_themes[0];
static uint16_t glow_lut[49];
static int lut_ok;
#define R8(c) ((unsigned)((c) >> 16 & 255))
#define G8(c) ((unsigned)((c) >> 8 & 255))
#define B8(c) ((unsigned)((c) & 255))
void nx_set_theme(const struct nx_theme *t) { TH = t; lut_ok = 0; }
uint16_t nx_bg(void) { return argb(255, R8(TH->bg), G8(TH->bg), B8(TH->bg)); }

void nx_clear(struct nx_surf *s, uint16_t c)
{
    for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) s->px[y * s->stride + x] = c;
}

/* glass, mesh and base of one tube: colour of tube pixel (x, y) at scale 1, 0 = outside the dome */
static uint16_t body_px(int x, int y)
{
    int dx = x - NX_TUBE_W / 2, top = 14;
    if (y < top) { int ry = top - y; if (dx * dx * top * top + ry * ry * (NX_TUBE_W / 2) * (NX_TUBE_W / 2) > (NX_TUBE_W / 2) * (NX_TUBE_W / 2) * top * top) return 0; }
    unsigned r = R8(TH->glass), g = G8(TH->glass), b = B8(TH->glass), a = 0xf0;   /* smoky glass                 */
    if ((x >= 6 && x <= 8) && y > 12 && y < NX_TUBE_H - 20) { r += 0x1c; g += 0x16; b += 0x12; }   /* highlight     */
    if (x == 0 || x == NX_TUBE_W - 1 || (y < top && (x == 1 || x == NX_TUBE_W - 2))) { r += 0x30; g += 0x2a; b += 0x26; }  /* rim */
    if (y >= NX_TUBE_H - 12) { r = 0x1c; g = 0x1a; b = 0x1a; if (y == NX_TUBE_H - 12 || y == NX_TUBE_H - 6) { r = 0x5a; g = 0x50; b = 0x48; } }  /* base */
    else if (y > 8 && x > 3 && x < NX_TUBE_W - 4) {                    /* anode mesh: honeycomb-like diamonds        */
        int u = (x * 2 + y) % 9, v = (x * 2 - y + 900) % 9;
        if (u == 0 || v == 0) { r += 0x0e; g += 0x0b; b += 0x09; }
    }
    return argb(a, r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}
static void tube_body(struct nx_surf *s, int x0, int y0, int sc)
{
    int w = NX_TUBE_W * sc / 16, h = NX_TUBE_H * sc / 16;
    uint16_t bg = nx_bg();
    for (int y = 0; y < h; y++) {
        uint16_t *row = s->px + (y0 + y) * s->stride + x0;
        for (int x = 0; x < w; x++) { uint16_t c = body_px(x * 16 / sc, y * 16 / sc); row[x] = c ? c : bg; }
    }
}

static void line1(struct nx_surf *s, int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        if ((unsigned)x0 < (unsigned)s->w && (unsigned)y0 < (unsigned)s->h) {
            uint16_t *p = s->px + y0 * s->stride + x0; *p = over(*p, c, 255);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

/* glow colour by squared distance in px^2 (0..48), from the theme */
static void glow_init(void)
{
    if (lut_ok) return;
    for (int d2 = 0; d2 < 49; d2++) {
        uint32_t c; unsigned a;
        if (d2 <= 2)      { a = 255; c = TH->core; }                     /* white-hot core                          */
        else if (d2 <= 4) { a = 255; c = TH->hot; }
        else if (d2 <= 8) { a = 235; c = TH->neon; }                     /* the neon colour                         */
        else { a = 1500 / (unsigned)d2; if (a > 180) a = 180; c = TH->halo; }   /* halo: ~1/d2 falloff              */
        glow_lut[d2] = argb(a, R8(c), G8(c), B8(c));
    }
    lut_ok = 1;
}

static int32_t seg_d2(int32_t px, int32_t py, int32_t ax, int32_t ay, int32_t bx, int32_t by)
{   /* squared distance from p to segment ab, all in 1/16 px; result in 1/256 px^2 (float: the VFP, no 64-bit divides) */
    float vx = (float)(bx - ax), vy = (float)(by - ay), wx = (float)(px - ax), wy = (float)(py - ay);
    float vv = vx * vx + vy * vy, t = wx * vx + wy * vy;
    if (t <= 0 || vv == 0) return (int32_t)(wx * wx + wy * wy);
    if (t >= vv) { float ex = (float)(px - bx), ey = (float)(py - by); return (int32_t)(ex * ex + ey * ey); }
    float u = t / vv, cx = vx * u - wx, cy = vy * u - wy;
    return (int32_t)(cx * cx + cy * cy);
}

void nx_tube(struct nx_surf *s, int x0, int y0, int digit, int sc)
{
    glow_init();
    tube_body(s, x0, y0, sc);
    uint16_t dark = argb(200, R8(TH->cathode), G8(TH->cathode), B8(TH->cathode));   /* unlit cathodes               */
    for (int d = 0; d < 10; d++) {
        if (d == digit) continue;
        for (int k = nx_first[d]; k < nx_first[d + 1]; k++)
            for (int i = 1; i < nx_polys[k].n; i++) {
                const int16_t *p = nx_polys[k].p + (i - 1) * 2;
                line1(s, x0 + ((GX * 16 + p[0]) * sc + 128) / 256, y0 + ((GY * 16 + p[1]) * sc + 128) / 256,
                         x0 + ((GX * 16 + p[2]) * sc + 128) / 256, y0 + ((GY * 16 + p[3]) * sc + 128) / 256, dark);
            }
    }
    if (digit < 0 || digit > 9) return;
    int w = NX_TUBE_W * sc / 16, h = NX_TUBE_H * sc / 16;
    for (int y = 4 * sc / 16; y < h - 12 * sc / 16; y++) {                  /* lit cathode: distance-field glow        */
        uint16_t *row = s->px + (y0 + y) * s->stride + x0;
        for (int x = 2 * sc / 16; x < w - 2 * sc / 16; x++) {
            int32_t px = x * 256 / sc - GX * 16 + 8 * 16 / sc, py = y * 256 / sc - GY * 16 + 8 * 16 / sc, best = 0x7fffffff;   /* 1/16 px */
            for (int k = nx_first[digit]; k < nx_first[digit + 1] && best > 256; k++)
                for (int i = 1; i < nx_polys[k].n; i++) {
                    const int16_t *p = nx_polys[k].p + (i - 1) * 2;
                    int32_t x0s = p[0] < p[2] ? p[0] : p[2], x1s = p[0] < p[2] ? p[2] : p[0];   /* glow reaches 7 px:  */
                    int32_t y0s = p[1] < p[3] ? p[1] : p[3], y1s = p[1] < p[3] ? p[3] : p[1];   /* skip far segments   */
                    if (px < x0s - 112 || px > x1s + 112 || py < y0s - 112 || py > y1s + 112) continue;
                    int32_t d2 = seg_d2(px, py, p[0], p[1], p[2], p[3]);
                    if (d2 < best) best = d2;
                }
            int32_t d2px = best / 256;
            if (d2px < 49) row[x] = over(row[x], glow_lut[d2px], 255);
        }
    }
}

void nx_colon(struct nx_surf *s, int x0, int y0, int lit, int sc)
{
    glow_init();
    uint16_t bg = nx_bg();
    int w = NX_COLON_W * sc / 16, h = NX_TUBE_H * sc / 16;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) s->px[(y0 + y) * s->stride + x0 + x] = bg;
    for (int dot = 0; dot < 2; dot++) {
        int cy = y0 + (dot ? 74 : 40) * sc / 16, cx = x0 + w / 2, rr = 9 * sc / 16;
        for (int y = cy - rr; y <= cy + rr; y++) for (int x = cx - rr; x <= cx + rr; x++) {
            int d2 = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) * 256 / (sc * sc);   /* in tube px^2            */
            uint16_t *p = s->px + y * s->stride + x;
            if (lit) { int k = d2 <= 9 ? 0 : (d2 - 9) / 2 + 1; if (k < 49) *p = over(*p, glow_lut[k], 255); }
            else if (d2 <= 9) *p = over(*p, argb(200, R8(TH->cathode), G8(TH->cathode), B8(TH->cathode)), 255);
        }
    }
}
