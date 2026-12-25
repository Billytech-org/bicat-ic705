/* t_ui.c - host test of beastui.h (the restyle kit): loads a BFONT.PAK, draws text in every font and every icon onto
 * a transparent ARGB4444 surface (so each pixel's alpha is the coverage BEAST blends with) and writes the alpha plane
 * to OUT.raw for t_ui.py, which draws the same through tools/mkui.py's reference renderer and compares.
 *   t_ui PAK OUT.raw        SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../../../bicat/gfx/gfx.c"
#define W 480
#define H 400
#include <time.h>
#define LIST_Y 20
#define BEAST_WEB                                                  /* the static UI_RAM, as the web demo */
#define UI_COUNT
#define ICAP_O_READ 0
struct icap_time { int hour, min; };
static int icap_clock_now(struct icap_time *t) { t->hour = 12; t->min = 0; return 0; }
static FILE *fp;
static const char *pak;
static int icap_open(const char *n, int m) { (void)m; (void)n; fp = fopen(pak, "rb"); return fp ? 3 : -1; }
static int icap_read(int fd, void *b, unsigned n) { (void)fd; return (int)fread(b, 1, n, fp); }
static void icap_close(int fd) { (void)fd; fclose(fp); }
static inline float bm_sqrt(float x) { union { float f; uint32_t u; } v = { x }; if (x <= 0) return 0; v.u = 0x1fbd1df5 + (v.u >> 1); float y = v.f; y = 0.5f * (y + x / y); return 0.5f * (y + x / y); }
static struct gfx_surf S;
static int ui_theme, ui_fsize = 1;
#include "../beastui.h"
static gfx_px px[W * H];
/* the same layout as t_ui.py: four text lines, then every icon at 28 px (7 per row... see LAYOUT there) */
static const char *const TXT[4] = { "N0TST-9 34.7304 N The quick brown fox, 0O 1lI", "N0TST-9  STATIONS 144.390", "MAP NAV HEARD 12:47 abc", "0.4 12:54,-/" };
#include <time.h>
/* t_ui PAK OUT bench: a typical restyled frame's text and chrome (status strip, 7 tab icons + labels, 6 rounded
 * buttons, 8 list rows of 45 characters, 12 halo map labels), counted and timed (for the A9 estimate in the spec) */
static int bench(void)
{
    S.px = px; S.w = W; S.h = H; S.stride = W; ui_init(); if (!UP) return 1;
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
    if (argc > 3) return bench(); S.px = px; S.w = W; S.h = H; S.stride = W;
    ui_init(); if (!UP) { fprintf(stderr, "t_ui: pack not loaded\n"); return 1; }
    int y = 2;
    for (int f = 0; f < 4; f++) { ui_text(4, y, TXT[f], f, 0xffff); y += ui_cell(f) + 4; }
    int x = 4; y += 4;
    for (int k = 0; k < UI_NICON; k++) { if (x + 28 > W) { x = 4; y += 34; } ui_icon(k, x, y, 28, 0xffff, 0xffff, k & 1); x += 34; }
    y += 40; ui_rrect(4, y, 120, 30, 8, 0xffff); ui_halo(140, y + 6, "HALO-1", UF_SMALL, 0xffff);
    FILE *o = fopen(argv[2], "wb"); for (int i = 0; i < W * H; i++) fputc(px[i] >> 12, o); fclose(o);
    printf("t_ui: %d fonts, %d icons drawn\n", UP[4], UP[5]); return 0;
}
