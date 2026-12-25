/* NIXIE MAP face renderer (see nixie_map.h). Per redraw: one cosine per map column (the hour angle) and two products
 * per map row (the latitude), then per pixel one multiply-add and four compares against sin(-0.833), sin(-6),
 * sin(-12) and sin(-18 degrees). The world map is decoded row by row from its RLE (never whole), so a 10 KB file
 * is all the memory it takes. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "nixie_map.h"

const uint32_t nx_cls_rgb[NX_NCLS] = { 0xff9a2e, 0x46e05a, 0x40e0ff, 0xff4040, 0xf0f0f0 };   /* FT8/FT4 WSPR JS8 APRS other */
const char *const nx_cls_name[NX_NCLS] = { "FT8/FT4", "WSPR", "JS8", "APRS", "other" };

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
int nx_world_parse(struct nx_world *w, const uint8_t *b, uint32_t n)
{
    if (n < 16 || b[0] != 'B' || b[1] != 'I' || b[2] != 'C' || b[3] != '1') return -1;
    uint16_t ww = (uint16_t)(b[4] | b[5] << 8), hh = (uint16_t)(b[6] | b[7] << 8), nc = (uint16_t)(b[10] | b[11] << 8);
    uint32_t dl = rd32(b + 12);
    if (ww != NX_MAP_W || hh != NX_MAP_H || b[8] != 0 || nc < 4 || nc > 16 || 16u + 4u * nc + dl > n) return -2;
    w->w = ww; w->h = hh;
    for (int i = 0; i < 4; i++) w->pal[i] = rd32(b + 16 + 4 * i) & 0xffffff;
    w->rle = b + 16 + 4 * nc; w->rlen = dl;
    return 0;
}

/* RLE decoder state: byte n < 128: n + 1 literals; n >= 128: the next index n - 125 times */
struct rle { const uint8_t *p, *e; int lit, run; uint8_t v; };
static uint8_t rle_next(struct rle *r)
{
    for (;;) {
        if (r->run) { r->run--; return r->v; }
        if (r->lit) { r->lit--; return r->p < r->e ? *r->p++ : 1; }
        if (r->p >= r->e) return 1;                        /* short data: sea */
        uint8_t c = *r->p++;
        if (c < 128) r->lit = c + 1;
        else { r->run = c - 125; r->v = r->p < r->e ? *r->p++ : 1; }
    }
}

static uint16_t argb(uint32_t rgb, int pct)           /* 0xRRGGBB at pct % brightness -> ARGB4444 */
{
    int r = (int)(rgb >> 16 & 255) * pct / 100, g = (int)(rgb >> 8 & 255) * pct / 100, b = (int)(rgb & 255) * pct / 100;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return GFX_ARGB(0xff, r, g, b);
}
static uint32_t mix(uint32_t a, uint32_t b, int pct)  /* pct % of b into a */
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) { int x = (int)(a >> s & 255), y = (int)(b >> s & 255); o |= (uint32_t)(x + (y - x) * pct / 100) << s; }
    return o;
}

/* brightness of each shading class (day, civil, nautical, astronomical, night), percent; night is tinted blue */
static const int SH_PCT[NX_SH_N] = { 100, 70, 52, 38, 26 };   /* 5 distinct ARGB4444 steps for every class */
static const uint32_t DEF_PAL[4] = { 0x2a5f8f, 0x2a5f8f, 0x5b7f43, 0xb9c08c };

int nx_dot_xy(const struct nx_face *f, int i, int *x, int *y)
{
    const struct nx_dot *d = &f->dot[i];
    if (!(f->cls_mask >> d->cls & 1) || d->t > f->now + 10 || d->t < f->now - f->hours * 60) return 0;
    nx_ll_px(d->lat / 100.0, d->lon / 100.0, x, y);
    *y += NX_MAP_Y0;
    return 1;
}
int nx_dots_shown(const struct nx_face *f)
{
    int n = 0, x, y;
    for (int i = 0; i < f->ndot; i++) n += nx_dot_xy(f, i, &x, &y);
    return n;
}
int nx_dot_at(const struct nx_face *f, int tx, int ty, int r)
{
    int best = -1, bd = r * r + 1, x, y;
    for (int i = 0; i < f->ndot; i++) {
        if (!nx_dot_xy(f, i, &x, &y)) continue;
        int dx = x - tx, dy = y - ty, dd = dx * dx + dy * dy;
        if (dd < bd || (dd == bd && best >= 0 && f->dot[i].t > f->dot[best].t)) { bd = dd; best = i; }
    }
    return best;
}

static void put(struct gfx_surf *s, int x, int y, gfx_px c) { if (x >= 0 && x < s->w && y >= 0 && y < s->h) s->px[y * s->stride + x] = c; }
static void disc(struct gfx_surf *s, int cx, int cy, int r, gfx_px c)
{
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r + r / 2) put(s, cx + x, cy + y, c);
}
static void cross(struct gfx_surf *s, int cx, int cy, gfx_px c, gfx_px edge)
{
    for (int k = -5; k <= 5; k++) for (int w = -1; w <= 1; w++) { put(s, cx + k, cy + w, edge); put(s, cx + w, cy + k, edge); }
    for (int k = -4; k <= 4; k++) { put(s, cx + k, cy, c); put(s, cx, cy + k, c); }
}
static void sun_mark(struct gfx_surf *s, int cx, int cy)
{
    gfx_px y = GFX_ARGB(0xff, 0xff, 0xe0, 0x40), k = GFX_ARGB(0xff, 0x40, 0x30, 0x00);
    static const int8_t R[8][2] = { { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 }, { 6, 6 }, { -6, 6 }, { 6, -6 }, { -6, -6 } };
    for (int i = 0; i < 8; i++) { gfx_line(s, cx + R[i][0] * 5 / 8, cy + R[i][1] * 5 / 8, cx + R[i][0], cy + R[i][1], y); }
    disc(s, cx, cy, 5, k); disc(s, cx, cy, 4, y);
}

static void moon_mark(struct gfx_surf *s, int cx, int cy, int r)
{
    disc(s, cx, cy, r + 1, GFX_ARGB(0xff, 0x20, 0x20, 0x28)); disc(s, cx, cy, r, GFX_ARGB(0xff, 0xd8, 0xd8, 0xd0));
}

static void pu2(char *p, int v) { p[0] = (char)('0' + v / 10 % 10); p[1] = (char)('0' + v % 10); }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }

void nx_map_draw(struct gfx_surf *s, const struct nx_face *f, int r0, int r1)
{
    if (r0 < 0) r0 = 0;
    if (r1 > NX_MAP_H) r1 = NX_MAP_H;
    /* colours: class (palette index 0..3) x shade x grid line x band */
    uint32_t day[4]; gfx_px col[4][NX_SH_N][2][2];
    for (int c = 0; c < 4; c++) day[c] = f->world ? f->world->pal[c] : DEF_PAL[c];
    for (int c = 0; c < 4; c++) for (int h = 0; h < NX_SH_N; h++) for (int g = 0; g < 2; g++) for (int b = 0; b < 2; b++) {
        uint32_t rgb = day[c];
        if (h >= 3) rgb = mix(rgb, 0x203a78, 30);            /* night: a little blue */
        if (g) rgb = mix(rgb, 0xffffff, 18);
        col[c][h][g][b] = argb(rgb, SH_PCT[h] * (b ? 55 : 100) / 100);
    }
    float ch[NX_MAP_W];                                         /* cos(hour angle) per column */
    for (int x = 0; x < NX_MAP_W; x++) ch[x] = (float)nx_cosd(nx_px_lon(x) - f->sun.ss_lon);
    float th[4]; for (int k = 0; k < 4; k++) th[k] = (float)nx_sind(NX_SH_DEG[k]);
    double sd = nx_sind(f->sun.dec), cd = nx_cosd(f->sun.dec);
    struct rle R = { 0, 0, 0, 0, 0 };
    if (f->world) { R.p = f->world->rle; R.e = f->world->rle + f->world->rlen; }
    uint8_t row[NX_MAP_W];
    if (r0 == 0 && NX_MAP_Y0 > 0) gfx_fill(s, 0, 0, NX_MAP_W, NX_MAP_Y0, GFX_ARGB(0xff, 0x0a, 0x0e, 0x14));
    for (int y = 0; y < r1; y++) {
        if (f->world) for (int x = 0; x < NX_MAP_W; x++) row[x] = rle_next(&R) & 3;
        else for (int x = 0; x < NX_MAP_W; x++) row[x] = 1;
        if (y < r0) continue;
        double la = nx_px_lat(y);
        float a = (float)(nx_sind(la) * sd), b = (float)(nx_cosd(la) * cd);
        int band = y < NX_BAND_TOP || y >= NX_BAND_BOT, gy = y % 40 == 0;
        gfx_px *o = s->px + (y + NX_MAP_Y0) * s->stride;
        for (int x = 0; x < NX_MAP_W; x++) {
            float e = a + b * ch[x];
            int h = (e < th[0]) + (e < th[1]) + (e < th[2]) + (e < th[3]);
            o[x] = col[row[x]][h][gy || x % 40 == 0][band];
        }
    }
    int sy0 = r0 + NX_MAP_Y0 - 6, sy1 = r1 + NX_MAP_Y0 + 6;   /* markers whose pixels touch the rows drawn */
    /* the stations, oldest first; dots older than half the window are dimmer */
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < f->ndot; i++) {
        int x, y; if (!nx_dot_xy(f, i, &x, &y) || y < sy0 || y > sy1) continue;
        int fresh = f->dot[i].t >= f->now - f->hours * 30;
        if (fresh != pass) continue;
        uint32_t c = nx_cls_rgb[f->dot[i].cls];
        disc(s, x, y, 3, GFX_ARGB(0xff, 0x10, 0x10, 0x10)); disc(s, x, y, 2, argb(c, fresh ? 100 : 60));
    }
    {   int x, y; nx_ll_px(f->sun.ss_lat, f->sun.ss_lon, &x, &y); y += NX_MAP_Y0; if (y >= sy0 && y <= sy1) sun_mark(s, x, y); }
    if (f->moon) { int x, y; nx_ll_px(f->moon_lat, f->moon_lon, &x, &y); y += NX_MAP_Y0; if (y >= sy0 && y <= sy1) moon_mark(s, x, y, 4); }
    if (f->own) { int x, y; nx_ll_px(f->own_lat, f->own_lon, &x, &y); y += NX_MAP_Y0; if (y >= sy0 && y <= sy1) cross(s, x, y, GFX_ARGB(0xff, 0xff, 0xff, 0xff), GFX_ARGB(0xff, 0, 0, 0)); }
    gfx_px fg = GFX_ARGB(0xff, 0xf0, 0xe8, 0xd8), dim = GFX_ARGB(0xff, 0xb0, 0xb0, 0xa8);
    if (r0 < NX_BAND_TOP) {                                     /* top band: UTC big, two small lines */
        if (f->t_utc) gfx_text(s, 6, 6, f->t_utc, GFX_FONT_L, fg);
        if (f->t_line1) gfx_text(s, 480 - 6 - gfx_text_w(f->t_line1, GFX_FONT_S), 3, f->t_line1, GFX_FONT_S, fg);
        if (f->t_line2) gfx_text(s, 480 - 6 - gfx_text_w(f->t_line2, GFX_FONT_S), 20, f->t_line2, GFX_FONT_S, dim);
    }
    if (r1 > NX_BAND_BOT) {                                     /* bottom band: legend, hint */
        int x = 6, y = NX_MAP_Y0 + NX_BAND_BOT;
        for (int c = 0; c < NX_NCLS; c++) {
            if (!(f->cls_mask >> c & 1)) continue;
            disc(s, x + 3, y + 8, 3, GFX_ARGB(0xff, 0x10, 0x10, 0x10)); disc(s, x + 3, y + 8, 2, argb(nx_cls_rgb[c], 100));
            x = gfx_text(s, x + 9, y, nx_cls_name[c], GFX_FONT_S, dim) + 8;
        }
        if (f->t_hint) gfx_text(s, 480 - 6 - gfx_text_w(f->t_hint, GFX_FONT_S), y, f->t_hint, GFX_FONT_S, dim);
    }
    if (f->sel >= 0 && f->sel < f->ndot && r1 > NX_BAND_BOT - 30) {   /* the touched station */
        const struct nx_dot *d = &f->dot[f->sel];
        char l[72], *p = ps(l, d->call); *p++ = ' '; *p++ = ' '; p = ps(p, nx_cls_name[d->cls]); *p++ = ' '; *p++ = ' ';
        int m = (int)(d->t % 1440 + 1440) % 1440; pu2(p, m / 60); p[2] = ':'; pu2(p + 3, m % 60); p = ps(p + 5, " UTC");
        if (f->own) { int km = (int)(nx_km(f->own_lat, f->own_lon, d->lat / 100.0, d->lon / 100.0) + 0.5); p = ps(p, "  "); p = pu(p, (uint32_t)km); p = ps(p, " km"); }
        *p = 0;
        int w = gfx_text_w(l, GFX_FONT_S) + 12, y = NX_MAP_Y0 + NX_BAND_BOT - 24;
        gfx_fill(s, 4, y, w, 21, GFX_ARGB(0xff, 0x10, 0x14, 0x1c)); gfx_frame(s, 4, y, w, 21, argb(nx_cls_rgb[d->cls], 100));
        gfx_text(s, 10, y + 3, l, GFX_FONT_S, fg);
        int x, yy; if (nx_dot_xy(f, f->sel, &x, &yy)) { gfx_frame(s, x - 5, yy - 5, 11, 11, GFX_ARGB(0xff, 0xff, 0xff, 0xff)); }
    }
}

void nx_map_mini(struct gfx_surf *s, int x0, int y0, const struct nx_face *f)
{
    uint32_t day[4]; gfx_px col[4][NX_SH_N][2];
    for (int c = 0; c < 4; c++) day[c] = f->world ? f->world->pal[c] : DEF_PAL[c];
    for (int c = 0; c < 4; c++) for (int h = 0; h < NX_SH_N; h++) for (int g = 0; g < 2; g++) {
        uint32_t rgb = day[c];
        if (h >= 3) rgb = mix(rgb, 0x203a78, 30);
        if (g) rgb = mix(rgb, 0xffffff, 18);
        col[c][h][g] = argb(rgb, SH_PCT[h]);
    }
    float ch[NX_MINI_W];
    for (int x = 0; x < NX_MINI_W; x++) ch[x] = (float)nx_cosd(nx_px_lon(2 * x) - f->sun.ss_lon);
    float th[4]; for (int k = 0; k < 4; k++) th[k] = (float)nx_sind(NX_SH_DEG[k]);
    double sd = nx_sind(f->sun.dec), cd = nx_cosd(f->sun.dec);
    struct rle R = { 0, 0, 0, 0, 0 };
    if (f->world) { R.p = f->world->rle; R.e = f->world->rle + f->world->rlen; }
    uint8_t row[NX_MAP_W];
    for (int y = 0; y < NX_MAP_H; y++) {
        if (f->world) for (int x = 0; x < NX_MAP_W; x++) row[x] = rle_next(&R) & 3;
        else for (int x = 0; x < NX_MAP_W; x++) row[x] = 1;
        if (y & 1) continue;
        int yy = y0 + y / 2; if (yy < 0 || yy >= s->h) continue;
        double la = nx_px_lat(y);
        float a = (float)(nx_sind(la) * sd), b = (float)(nx_cosd(la) * cd);
        gfx_px *o = s->px + yy * s->stride + x0;
        int gy = y % 40 == 0;
        for (int x = 0; x < NX_MINI_W; x++) {
            float e = a + b * ch[x];
            int h = (e < th[0]) + (e < th[1]) + (e < th[2]) + (e < th[3]);
            uint8_t c = row[2 * x] == 3 || row[2 * x + 1] == 3 ? 3 : row[2 * x];   /* keep thin coasts */
            o[x] = col[c][h][gy || x % 20 == 0];
        }
    }
    int x, y;
    for (int i = 0; i < f->ndot; i++) {
        if (!nx_dot_xy(f, i, &x, &y)) continue;
        x = x0 + x / 2; y = y0 + (y - NX_MAP_Y0) / 2;
        put(s, x, y, argb(nx_cls_rgb[f->dot[i].cls], 100)); put(s, x + 1, y, argb(nx_cls_rgb[f->dot[i].cls], 100));
        put(s, x, y + 1, argb(nx_cls_rgb[f->dot[i].cls], 100)); put(s, x + 1, y + 1, argb(nx_cls_rgb[f->dot[i].cls], 100));
    }
    nx_ll_px(f->sun.ss_lat, f->sun.ss_lon, &x, &y);
    { gfx_px k = GFX_ARGB(0xff, 0x40, 0x30, 0x00); disc(s, x0 + x / 2, y0 + y / 2, 4, k); disc(s, x0 + x / 2, y0 + y / 2, 3, GFX_ARGB(0xff, 0xff, 0xe0, 0x40)); }
    if (f->moon) { nx_ll_px(f->moon_lat, f->moon_lon, &x, &y); moon_mark(s, x0 + x / 2, y0 + y / 2, 3); }
    if (f->own) {
        nx_ll_px(f->own_lat, f->own_lon, &x, &y); x = x0 + x / 2; y = y0 + y / 2;
        for (int k = -3; k <= 3; k++) { put(s, x + k, y, GFX_ARGB(0xff, 0xff, 0xff, 0xff)); put(s, x, y + k, GFX_ARGB(0xff, 0xff, 0xff, 0xff)); }
    }
}
