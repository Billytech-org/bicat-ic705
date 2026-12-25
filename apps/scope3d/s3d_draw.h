/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (screen layout). SCOPE3D's panel (480 x 120 under Icom's scope): the title line, the 3D
 * stack of sweeps (apps/common/horizon3d.h), the call-sign labels (s3d_label.h) and the settings strip. Shared by the
 * app and the host preview (apps/scope3d/test). Needs gfx.h (the app: B-ICAT's copy through gfx_shared.c). */
#ifndef S3D_DRAW_H
#define S3D_DRAW_H
#include "gfx.h"
#include "../common/horizon3d.h"
#include "s3d_spec.h"
#include "s3d_label.h"

#define S3D_W      480
#define S3D_TOP    16                           /* title line 0..15, the stack below                                */
#define S3D_X0     16                           /* front sweep: x 16 .. 463 (448 bins, one pixel each)              */
#define S3D_MAXDEP 60
#define S3D_NCOL   3
static const uint8_t S3D_DEPTHS[3] = { 20, 40, 60 };
static const char *const S3D_COLNAME[S3D_NCOL] = { "Ember", "Phosphor", "Ice" };

struct s3d_view {
    struct h3d V;
    uint8_t ring[S3D_MAXDEP][S3D_NB];           /* the sweeps, newest at ring[head]                                 */
    int head, have; uint32_t sweep;             /* sweep: sweeps since the start                                    */
    int mode, tilt, depth_i, col;               /* mode 0 FT8, 1 FT4                                                */
    struct s3d_labs L; struct s3d_box box[S3D_NLAB]; int nbox, dropped;
    uint16_t lut[H3D_NFADE][H3D_NLEV];
    char status[64]; uint32_t status_until;     /* status line (a touched call's decode, messages) until a tick    */
    int settings;                               /* the settings strip is open                                       */
    int decodes; char clock[12];                /* decodes so far; "next 0:07" etc.                                 */
    int src; int32_t f0, f1, dial;              /* v2: S3D_SRC_* (s3d_radio.h); RADIO / WIDE: the span (Hz), the dial */
};

static gfx_px s3d__mix(uint32_t a, uint32_t b, int t, int n)   /* RRGGBB a..b, t of n; full alpha                   */
{
    int r = (int)(a >> 16 & 255) + ((int)(b >> 16 & 255) - (int)(a >> 16 & 255)) * t / n;
    int g = (int)(a >> 8 & 255) + ((int)(b >> 8 & 255) - (int)(a >> 8 & 255)) * t / n;
    int c = (int)(a & 255) + ((int)(b & 255) - (int)(a & 255)) * t / n;
    return GFX_ARGB(0xff, r, g, c);
}
/* colours: three stops low / mid / high per scheme; the back rows fade toward the background */
static void s3d_colours(struct s3d_view *S)
{
    static const uint32_t ST[S3D_NCOL][3] = { { 0x10245a, 0xd0502a, 0xfff2a0 }, { 0x06301a, 0x20c050, 0xd8ffd0 }, { 0x182838, 0x5aa0e0, 0xf0f8ff } };
    const uint32_t *s = ST[S->col % S3D_NCOL]; uint32_t bg = 0x0a0c10;
    for (int f = 0; f < H3D_NFADE; f++)
        for (int l = 0; l < H3D_NLEV; l++) {
            gfx_px c = l < 8 ? s3d__mix(s[0], s[1], l, 8) : s3d__mix(s[1], s[2], l - 8, 7);
            uint32_t rgb = (uint32_t)((c >> 8 & 15) * 17) << 16 | (uint32_t)((c >> 4 & 15) * 17) << 8 | (uint32_t)((c & 15) * 17);
            S->lut[f][l] = s3d__mix(rgb, bg, f * 3, H3D_NFADE * 4);
        }
}
static int s3d_depth(const struct s3d_view *S) { return S3D_DEPTHS[S->depth_i % 3]; }
static void s3d_view_setup(struct s3d_view *S)
{
    h3d_setup(&S->V, S3D_W, 120 - S3D_TOP, S3D_NB, s3d_depth(S), S->tilt);
    /* the front sweep keeps one pixel per bin: area 480 wide, front width 448 */
    for (int k = 0; k < S->V.depth; k++) {
        int wd = (int)((uint32_t)S3D_NB * S->V.sc[k] / 256u); if (wd < 2) wd = 2;
        S->V.wd[k] = (int16_t)wd; S->V.xl[k] = (int16_t)(S3D_W / 2 - wd / 2);
        S->V.step[k] = (int32_t)(((int64_t)S3D_NB << 16) / wd);
    }
    s3d_colours(S);
}
static void s3d_push(struct s3d_view *S, const uint8_t *t)
{
    S->head = (S->head + 1) % S3D_MAXDEP;
    for (int i = 0; i < S3D_NB; i++) S->ring[S->head][i] = t[i];
    if (S->have < S3D_MAXDEP) S->have++;
    S->sweep++;
}
static const uint8_t *s3d__trace(void *ctx, int k)
{
    struct s3d_view *S = (struct s3d_view *)ctx;
    if (k >= S->have) return 0;
    return S->ring[(S->head - k + S3D_MAXDEP) % S3D_MAXDEP];
}
static int s3d__bin_f(const struct s3d_view *S, int32_t f) { return S->f1 <= S->f0 || f < S->f0 || f >= S->f1 ? -1 : (int)(((int64_t)(f - S->f0) * S3D_NB) / (S->f1 - S->f0)); }
/* the anchor of a label: its signal's peak (+-25 Hz) on the sweep it travels with */
static void s3d__anchor(struct s3d_view *S, const struct s3d_lab *l, int *x, int *y)
{
    int k = (int)(S->sweep - l->sweep); if (k >= S->V.depth) k = S->V.depth - 1; if (k >= S->have) k = S->have - 1; if (k < 0) k = 0;
    const uint8_t *t = s3d__trace(S, k);
    int b = S->src ? s3d__bin_f(S, S->dial + l->hz + 25) : s3d_bin_of_hz((float)l->hz + 25.f), lv = 0;   /* FT8 / FT4 tones sit above the decode's base frequency; RADIO / WIDE: dial + tone (USB) */
    if (t) for (int i = b - 4; i <= b + 4; i++) if (i >= 0 && i < S3D_NB && t[i] > lv) lv = t[i];
    h3d_point(&S->V, k, b, lv, x, y);
    *y += S3D_TOP;
}
static void s3d_layout_labels(struct s3d_view *S)
{
    struct s3d_cand c[S3D_NLAB]; int nc = 0;
    for (int i = 0; i < S3D_NLAB; i++) {
        struct s3d_lab *l = &S->L.l[i]; if (!l->used || (S->src && s3d__bin_f(S, S->dial + l->hz + 25) < 0)) continue;   /* off the span */
        int x, y; s3d__anchor(S, l, &x, &y);
        int n = 0; while (l->call[n]) n++;
        c[nc].ax = (int16_t)x; c[nc].ay = (int16_t)y; c[nc].len = (uint8_t)n; c[nc].lab = (uint8_t)i; c[nc].snr = l->snr; c[nc].sweep = l->sweep; nc++;
    }
    S->nbox = s3d_place(c, nc, S->box, S3D_W, S3D_TOP, 120);
    S->dropped = nc - S->nbox;
}

#define S3D_C_BG   GFX_ARGB(0xff, 0x0a, 0x0c, 0x10)
#define S3D_C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define S3D_C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define S3D_C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define S3D_C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define S3D_C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define S3D_C_LAB  GFX_ARGB(0xc0, 0x00, 0x00, 0x00)

/* settings strip buttons: x, w */
#define S3D_NBTN 5
static const int16_t S3D_BX[S3D_NBTN] = { 4, 100, 236, 340, 410 }, S3D_BW[S3D_NBTN] = { 92, 132, 100, 66, 66 };
static int s3d_btn_at(int x, int y) { if (y < 40 || y > 76) return -1; for (int b = 0; b < S3D_NBTN; b++) if (x >= S3D_BX[b] && x < S3D_BX[b] + S3D_BW[b]) return b; return -1; }

static char *s3d__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *s3d__pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *s3d__mhz(char *p, int32_t f) { uint32_t k = (uint32_t)f / 1000u; p = s3d__pu(p, k / 1000u); *p++ = '.'; *p++ = (char)('0' + k / 100u % 10u); *p++ = (char)('0' + k / 10u % 10u); *p++ = (char)('0' + k % 10u); *p = 0; return p; }

static void s3d_draw(struct s3d_view *S, struct gfx_surf *g, uint32_t now)
{
    gfx_fill(g, 0, 0, S3D_W, 120, S3D_C_BG);
    /* title: name, mode, depth, tilt, decodes, period clock; or the status line */
    gfx_fill(g, 0, 0, S3D_W, S3D_TOP, S3D_C_BAR);
    char t[72], *p = t;
    if (S->status[0] && (int32_t)(S->status_until - now) > 0) gfx_text(g, 4, 0, S->status, GFX_FONT_S, S3D_C_ACC);
    else {
        if (S->src && S->f1 > S->f0) {          /* RADIO / WIDE: the span instead of depth and tilt                  */
            p = s3d__ps(p, S->src == 2 ? "WIDE " : "RADIO "); p = s3d__mhz(p, S->f0); *p++ = '-'; p = s3d__mhz(p, S->f1);
            p = s3d__ps(p, " MHz "); p = s3d__ps(p, S->mode ? "FT4" : "FT8");
        } else {
            p = s3d__ps(p, "SCOPE3D "); p = s3d__ps(p, S->mode ? "FT4" : "FT8"); *p++ = ' '; p = s3d__pu(p, (uint32_t)s3d_depth(S));
            p = s3d__ps(p, " sw  tilt "); p = s3d__pu(p, (uint32_t)S->tilt + 1);
        }
        p = s3d__ps(p, "  dec "); p = s3d__pu(p, (uint32_t)S->decodes);
        if (S->clock[0]) { *p++ = ' '; *p++ = ' '; p = s3d__ps(p, S->clock); }
        gfx_text(g, 4, 0, t, GFX_FONT_S, S3D_C_TXT);
        const char *h = "hold: set"; gfx_text(g, S3D_W - 4 - gfx_text_w(h, GFX_FONT_S), 0, h, GFX_FONT_S, S3D_C_DIM);
    }
    struct gfx_surf a = { g->px + S3D_TOP * g->stride, g->w, g->h - S3D_TOP, g->stride };
    h3d_render(&S->V, s3d__trace, S, a.px, a.stride, (const uint16_t (*)[H3D_NLEV])S->lut);
    /* frequency marks under the front sweep: every 500 Hz */
    if (S->src && S->f1 > S->f0) {             /* RADIO / WIDE: marks on round frequencies (10 / 100 / 500 kHz)     */
        int32_t w = S->f1 - S->f0, m = w <= 100000 ? 10000 : w <= 1000000 ? 100000 : 500000;
        for (int32_t f = (S->f0 / m + 1) * m; f < S->f1; f += m) { int x, y; h3d_point(&S->V, 0, s3d__bin_f(S, f), 0, &x, &y); gfx_vline(g, x, 114, 6, S3D_C_DIM); }
    } else
    for (int hz = 500; hz < 3500; hz += 500) { int x, y; h3d_point(&S->V, 0, s3d_bin_of_hz((float)hz), 0, &x, &y); gfx_vline(g, x, 117, 3, S3D_C_DIM); }
    if (S->settings) {
        gfx_fill(g, 0, 18, S3D_W, 100, GFX_ARGB(0xff, 0x14, 0x18, 0x20));
        gfx_text(g, 4, 20, "SETTINGS (touch a button; hold: close)", GFX_FONT_S, S3D_C_ACC);
        char b[S3D_NBTN][24];
        s3d__ps(s3d__ps(b[0], "MODE "), S->mode ? "FT4" : "FT8");
        s3d__ps(s3d__ps(b[1], "SOURCE "), S->src == 2 ? "WIDE" : S->src ? "RADIO" : "AUDIO");
        s3d__ps(s3d__ps(b[2], ""), S3D_COLNAME[S->col % S3D_NCOL]);
        s3d__ps(b[3], "SAVE"); s3d__ps(b[4], "CLOSE");
        for (int i = 0; i < S3D_NBTN; i++) {
            gfx_fill(g, S3D_BX[i], 40, S3D_BW[i], 36, S3D_C_BTN); gfx_frame(g, S3D_BX[i], 40, S3D_BW[i], 36, S3D_C_DIM);
            gfx_text(g, S3D_BX[i] + (S3D_BW[i] - gfx_text_w(b[i], GFX_FONT_S)) / 2, 50, b[i], GFX_FONT_S, S3D_C_TXT);
        }
        gfx_text(g, 4, 82, "AUDIO 0-3.5 kHz, RADIO Icom's sweep, WIDE the scope band", GFX_FONT_S, S3D_C_DIM);
        gfx_text(g, 4, 100, "left third: tilt  right third: depth", GFX_FONT_S, S3D_C_DIM);
        return;
    }
    s3d_layout_labels(S);
    for (int b = 0; b < S->nbox; b++) {
        const struct s3d_box *x = &S->box[b]; const struct s3d_lab *l = &S->L.l[x->lab];
        int k = (int)(S->sweep - l->sweep);
        gfx_px fg = k < S->V.depth ? S3D_C_TXT : S3D_C_DIM;
        int lx = x->ax < x->x ? x->x : x->ax > x->x + x->w - 1 ? x->x + x->w - 1 : x->ax;
        if (x->ay > x->y + x->h) gfx_line(g, lx, x->y + x->h, x->ax, x->ay, S3D_C_ACC);
        for (int yy = 0; yy < x->h; yy++) for (int xx = 0; xx < x->w; xx++) gfx_blend_px(g, x->x + xx, x->y + yy, S3D_C_LAB);
        gfx_text(g, x->x + 2, x->y, l->call, GFX_FONT_S, fg);
    }
}
#endif
