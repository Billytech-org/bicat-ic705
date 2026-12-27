/* t_ui.c - host test of beastui.h (the restyle kit): loads a BFONT.PAK, draws text in every font and every icon onto
 * a transparent ARGB4444 surface (so each pixel's alpha is the coverage BEAST blends with) and writes the alpha plane
 * to OUT.raw for t_ui.py, which draws the same through tools/mkui.py's reference renderer and compares.
 *   t_ui PAK OUT.raw        SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../../../bicat/gfx/gfx.c"
#define W 480
#define H 400
#include <time.h>
#define LIST_Y 20
#define BEAST_WEB                                                  /* the static UI_RAM, as the web demo */
#define UI_COUNT
static const char *pak;
#define NAV_OVL                                                    /* the overlay attribute: nothing on the host */
#define ICAP_O_READ 0
#define LIST_Y 20
#define BTN_Y 180
#define BTN_H 34
static int ROWS = 8, ROW_H = 22, scroll;
enum { T_BG, T_SURF, T_KEY, T_TXT, T_DIM, T_ACC, T_GRN, T_RED, T_SEL, T_LINE, T_INFO, T_ONACC, T_HALO, T_GO, T_N };
static gfx_px TH[T_N] = { 0xf112, 0xf123, 0xf234, 0xffff, 0xf9ab, 0xff92, 0xf4e7, 0xff55, 0xf247, 0xf334, 0xf4bf, 0xf111, 0xc000, 0xf153 };
#include "../afsk1200.h"                                           /* BEAST's own bm_sin / bm_cos / bm_sqrt */
/* beast.c's own atan (copied: beast.c is not a header) */
static float fatan01(float x)                                  /* atan on [0, 1], minimax, error ~1e-5 rad */
{
    float x2 = x * x;
    return x * (0.99997726f + x2 * (-0.33262347f + x2 * (0.19354346f + x2 * (-0.11643287f + x2 * (0.05265332f + x2 * -0.01172120f)))));
}
static float fatan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a;
    if (ax < 1e-12f && ay < 1e-12f) return 0;
    a = ax >= ay ? fatan01(ay / ax) : 1.5707963f - fatan01(ax / ay);
    if (x < 0) a = 3.1415927f - a; if (y < 0) a = -a; return a;
}
static struct gfx_surf S;
#include "../beastui.h"
static gfx_px px[W * H];
static void ui_load_test(void) { FILE *f = fopen(pak, "rb"); if (!f) return; size_t n = fread(ui_ram, 1, UI_RAM, f); fclose(f); if (n > 8 && ui_ram[0] == 'B') UP = ui_ram; }
/* the restyle's single-precision sun (beastui.h ui_sun_elev) against NIXIE's double one (apps/nixie/nxsun.h) */
#include "../../nixie/nxsun.h"
/* the division-free blend of ui_px on an opaque destination against gfx_blend_px: every colour level, coverage and alpha */
static int blend_check(void)
{
    gfx_px one; struct gfx_surf t = { &one, 1, 1, 1 }; int worst = 0;
    for (int ca = 1; ca <= 15; ca++) for (int a = 1; a <= 15; a++) for (int sv = 0; sv < 16; sv++) for (int dv = 0; dv < 16; dv++) {
        gfx_px c = (gfx_px)(ca << 12 | sv << 8 | sv << 4 | sv), d = (gfx_px)(0xf000 | dv << 8 | (15 - dv) << 4 | dv);
        S.px = px; px[0] = d; ui_px(0, 0, a, c);
        uint32_t ea = (uint32_t)ca * (uint32_t)a / 15u; one = d; if (ea >= 15) one = c; else if (ea) gfx_blend_px(&t, 0, 0, (gfx_px)((c & 0x0fff) | ea << 12));
        for (int sh = 0; sh <= 8; sh += 4) { int e = (int)((px[0] >> sh) & 15) - (int)((one >> sh) & 15); if (e < 0) e = -e; if (e > worst) worst = e; } }
    printf("t_ui: fast blend vs gfx_blend_px: worst %d level\n", worst); return worst <= 1;
}
static int sun_check(void)
{
    double worst = 0; int n = 0;
    for (int m = 1; m <= 12; m++) for (int h = 0; h < 24; h += 3) for (int la = -60; la <= 60; la += 30) for (int lo = -150; lo <= 150; lo += 75) {
        struct nx_sun s; nx_sun_at(&s, nx_days(2026, m, 15), h * 3600.0); double ref = nx_sun_elev(&s, la, lo);
        double got = ui_sun_elev(2026, m, 15, (float)(h * 3600), (float)la, (float)lo), d = fabs(got - ref); if (d > worst) worst = d; n++; }
    printf("t_ui: sun elevation vs nxsun.h: %d cases, worst %.3f deg\n", n, worst); return worst < 0.5;                     /* ~2 minutes of sunrise; bm_sin is good to ~2e-4 */
}
/* the same layout as t_ui.py: four text lines, then every icon at 28 px (7 per row... see LAYOUT there) */
static const char *const TXT[4] = { "N0TST-9 34.7304 N The quick brown fox, 0O 1lI", "N0TST-9  STATIONS 144.390", "MAP NAV HEARD 12:47 abc", "0.4 12:54,-/" };
#include <time.h>
/* t_ui PAK OUT bench: a typical restyled frame's text and chrome (status strip, 7 tab icons + labels, 6 rounded
 * buttons, 8 list rows of 45 characters, 12 halo map labels), counted and timed (for the A9 estimate in the spec) */
static int bench(void)
{
    S.px = px; S.w = W; S.h = H; S.stride = W; ui_load_test(); if (!UP) return 1;
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); int N = 200;
    for (int it = 0; it < N; it++) {
        ui_n_px = ui_n_blend = 0;
        for (int i = 0; i < 480 * 252; i++) px[i] = 0xf112;
        ui_text(6, 2, "Billy", UF_BODY, 0xff92); ui_text(46, 2, "BEAST 84 9 0 34 43.824N 86 35.166W", UF_SMALL, 0xffff);
        for (int k = 0; k < 7; k++) { ui_icon(k, k * 68 + 25, 221, 18, 0xffff, 0xff92, 0); ui_text(k * 68 + 14, 239, "STATIONS", UF_SMALL, 0xf9ab); }
        for (int k = 0; k < 6; k++) { ui_rrect(k * 80 + 3, 180, 74, 32, 7, 0xf234); ui_text(k * 80 + 12, 188, "ZOOM +", UF_BOLD, 0xffff); }
        for (int r = 0; r < 8; r++) ui_text(4, 22 + r * 22, "15:32 N0TST-9 IS POSITION BillyBEAST web demo", UF_BODY, 0xffff);
        for (int k = 0; k < 12; k++) ui_halo(20 + (k % 4) * 110, 40 + (k / 4) * 40, "N0TST-13", UF_SMALL, 0xffff);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double us = ((t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3) / N;
    printf("bench: %u pixels touched, %u blended (partial alpha), host %.0f us per frame\n", ui_n_px, ui_n_blend, us);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    pak = argv[1];
    if (argc > 3 && argv[3][0] == 'b') return bench();
    if (argc > 3 && argv[3][0] == 's') return sun_check() && blend_check() ? 0 : 1; S.px = px; S.w = W; S.h = H; S.stride = W;
    ui_load_test(); if (!UP) { fprintf(stderr, "t_ui: pack not loaded\n"); return 1; }
    int y = 2;
    for (int f = 0; f < 4; f++) { ui_text(4, y, TXT[f], f, 0xffff); y += ui_cell(f) + 4; }
    int x = 4; y += 4;
    for (int k = 0; k < UI_NICON; k++) { if (x + 28 > W) { x = 4; y += 34; } ui_icon(k, x, y, 28, 0xffff, 0xffff, k & 1); x += 34; }
    y += 40; ui_rrect(4, y, 120, 30, 8, 0xffff); ui_halo(140, y + 6, "HALO-1", UF_SMALL, 0xffff);
    FILE *o = fopen(argv[2], "wb"); for (int i = 0; i < W * H; i++) fputc(px[i] >> 12, o); fclose(o);
    printf("t_ui: %d fonts, %d icons drawn\n", UP[4], UP[5]); return 0;
}
