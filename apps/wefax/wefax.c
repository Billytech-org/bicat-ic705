/* WEFAX - B-ICAT HF weather fax receiver (v0.1). Charts from coast / met stations (e.g. NOJ Kodiak, NMG New Orleans,
 * DDH Hamburg): tune USB 1.9 kHz below the published frequency. The start tone starts a chart (IOC 576 or 288), the
 * phasing sets the speed (60 / 90 / 120 / 240 lines a minute) and the line start, the stop tone ends it. The chart
 * scrolls on the screen and is saved as FAXnnn.BMP (8-bit grey, 904 px wide) next to the apps.
 * START / STOP by hand, LPM (AUTO or fixed), SLANT -/+ (ppm, for a sender whose clock is off), HALF / FULL, ABOUT,
 * filter / PBT via B-ICAT's RX pop-up. Decoder: ../common/wefax_rx.h (own). Layout: docs/APP_LAYOUT.md.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/about.h"
#include "../common/wefax_rx.h"

#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define Y0 22                                    /* chart area: rows Y0 .. ch_y1                                    */
static struct view V; static struct gfx_surf S;
static struct wefax_rx R; static int lpm_set;    /* 0 auto, else fixed                                             */
static int fd = -1, num, lines, dirty = 1, last_y = -1, full; static char fname[16], msg[64];
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static int ch_y1(void) { return V.half ? S.h : 210; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
#define MAXL 2000
static void bmp_header(int h, uint8_t *hd)       /* 8-bit grey, top-down; header 54 + palette 1024             */
{
    for (int i = 0; i < 1078; i++) hd[i] = 0;
    uint32_t img = (uint32_t)WEFAX_W * (uint32_t)h; hd[0] = 'B'; hd[1] = 'M';
    put32(hd + 2, 1078u + img); put32(hd + 10, 1078); put32(hd + 14, 40); put32(hd + 18, WEFAX_W); put32(hd + 22, (uint32_t)-h);
    hd[26] = 1; hd[28] = 8; put32(hd + 34, img); put32(hd + 38, 2835); put32(hd + 42, 2835); put32(hd + 46, 256);
    for (int i = 0; i < 256; i++) { hd[54 + i * 4] = hd[55 + i * 4] = hd[56 + i * 4] = (uint8_t)i; }
}
static uint8_t hdr[1078];
static void file_open(void)
{
    for (int tries = 0; tries < 999; tries++) {
        num = num % 999 + 1; char *p = ps(fname, "FAX"); *p++ = (char)('0' + num / 100); *p++ = (char)('0' + num / 10 % 10); *p++ = (char)('0' + num % 10); ps(p, ".BMP")[0] = 0;
        int f = icap_open(fname, ICAP_O_READ); if (f < 0) break;
        icap_close(f);
    }
    fd = icap_open(fname, ICAP_O_WRITE);
    full = fd == ICAP_E_FULL;                       /* B-ICAT API 30: card full, no file was made                 */
    if (fd < 0) { fname[0] = 0; return; }
    bmp_header(MAXL, hdr); icap_write(fd, hdr, sizeof hdr);   /* height fixed up at the end (or padded to MAXL)    */
}
static void file_close(void)
{
    if (fd < 0) return;
    if (bicat_f_seek(fd, 0) == 0) { bmp_header(lines, hdr); icap_write(fd, hdr, 54); }   /* the real height          */
    else { static uint8_t wl[WEFAX_W]; for (int i = 0; i < WEFAX_W; i++) wl[i] = 255; for (int y = lines; y < MAXL; y++) icap_write(fd, wl, WEFAX_W); }
    icap_close(fd); fd = -1;
}
static void scroll_row(const uint8_t *g)          /* the newest line at the bottom of the chart area              */
{
    int y1 = ch_y1(), h = y1 - Y0;
    for (int y = Y0; y < y1 - 1; y++) { gfx_px *d = S.px + y * S.stride, *s = d + S.stride; for (int x = 0; x < W; x++) d[x] = s[x]; }
    gfx_px *d = S.px + (y1 - 1) * S.stride; (void)h;
    for (int x = 0; x < W; x++) {                   /* 904 -> 480: average the pixels that fall on x          */
        int a = x * WEFAX_W / W, b = (x + 1) * WEFAX_W / W, s = 0; for (int i = a; i < b; i++) s += g[i];
        int v = s / (b - a); d[x] = GFX_ARGB(0xff, v, v, v);
    }
}
static void on_line(void *ctx, int y, const uint8_t *g, int w)
{
    (void)ctx; (void)w;
    if (y == -1) { lines = 0; file_open(); msg[0] = 0; char t[48], *p = ps(t, "WEFAX chart start, IOC "); pu(p, (uint32_t)R.ioc)[0] = 0; icap_decode_out(t); dirty = 1; return; }
    if (y == -2) { file_close(); char *p = ps(msg, "chart done: "); p = pu(p, (uint32_t)lines); p = ps(p, " lines");
                   if (fname[0]) { p = ps(p, " -> "); p = ps(p, fname); } else if (full) p = ps(p, ", not saved: SD full");
                   *p = 0; icap_decode_out(msg); dirty = 1; return; }
    if (fd >= 0) { int w = icap_write(fd, g, WEFAX_W);   /* card full: B-ICAT empties the half chart        */
                   if (w != WEFAX_W) { icap_close(fd); fd = -1; fname[0] = 0; full = w == ICAP_E_FULL; } }
    lines = y + 1; scroll_row(g); last_y = y; dirty = 1;
}
static void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "WEFAX", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 100u; p = pu(p, k / 10000u); *p++ = '.'; uint32_t r = k % 10000u;
        *p++ = (char)('0' + r / 1000); *p++ = (char)('0' + r / 100 % 10); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        p = ps(p, (rs.mode >> 4) == 1 ? " USB" : " (USB!)"); *p = 0;
        gfx_text(&S, 56, 2, t, GFX_FONT_S, (rs.mode >> 4) == 1 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[12] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void status(void)
{
    char t[80], *p = t;
    if (R.state == WF_IMAGE) { p = ps(p, "line "); p = pu(p, (uint32_t)lines); p = ps(p, "  "); p = pu(p, (uint32_t)R.lpm); p = ps(p, " LPM IOC "); p = pu(p, (uint32_t)R.ioc);
                               if (fname[0]) { p = ps(p, " -> "); p = ps(p, fname); } }
    else if (R.state == WF_PHASING) { p = ps(p, "phasing: finding speed and line start ("); p = pu(p, (uint32_t)(R.pcount / 8000)); p = ps(p, " / 20 s)"); }
    else if (R.state == -1) p = ps(p, "start tone heard: IOC "), p = pu(p, (uint32_t)R.ioc);
    else if (msg[0]) p = ps(p, msg);
    else p = ps(p, "waiting for a start tone (or START)");
    *p = 0;
    if (V.half) { gfx_fill(&S, 100, 2, 290, 16, C_BAR); t[34] = 0; gfx_text(&S, 104, 2, t, GFX_FONT_S, C_TXT); return; }
    gfx_fill(&S, 0, 211, W, 16, C_BG); gfx_text(&S, 6, 211, t, GFX_FONT_S, R.state == WF_IMAGE ? C_TXT : C_DIM);
}
static void buttons(void)
{
    for (int i = 0; i < 5; i++) {
        char l[16], *p = l;
        if (i == 0) p = ps(p, R.state == WF_IDLE ? "START" : "STOP");
        else if (i == 1) { if (lpm_set) { p = pu(p, (uint32_t)lpm_set); p = ps(p, " LPM"); } else p = ps(p, "LPM AUTO"); }
        else if (i == 2) { p = ps(p, "SLANT "); if (R.ppm < 0) *p++ = '-'; p = pu(p, (uint32_t)(R.ppm < 0 ? -R.ppm : R.ppm)); }
        else p = ps(p, i == 3 ? "SLANT+" : "EXIT");
        *p = 0;
        int x = i * 96; gfx_fill(&S, x + 1, 225, 94, 27, C_BTN);
        gfx_text(&S, x + 48 - gfx_text_w(l, GFX_FONT_S) / 2, 230, l, GFX_FONT_S, C_TXT);
    }
}
static void draw_all(void)
{
    gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    title(); if (!V.half) buttons(); status(); view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; draw_all(); } }
static void about(void)
{
    static const char *const A[] = { "HF weather charts. Tune USB 1.9 kHz", "below the station's frequency. Start", "tone -> phasing -> chart -> stop tone,",
                                     "all automatic; START / STOP by hand.", "Saved as FAXnnn.BMP (grey, 904 px).", "SLANT: sender clock error, ppm." };
    about_show(&S, "WEFAX", "0.1", "wefax", A, 6); draw_all();
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "WEFAX: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s; bicat_audio_set_rate(8000);
    wefax_rx_init(&R, on_line, 0);
    draw_all();
    static int16_t ab[256]; struct bicat_input e; uint32_t last = 0; int quit = 0;
    while (!quit && !icap_should_stop()) {
        int n; while ((n = icap_audio_read(ab, 256)) > 0) wefax_rx_feed(&R, ab, n);
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            if (V.half) { if (e.flags & BICAT_INF_PANEL) view_to(0); continue; }
            if (!(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - BICAT_SCREEN_Y;
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 246 && x < 380) { bicat_rx_panel(); draw_all(); continue; }
            if (y < 20) { about(); continue; }
            if (y < 225) continue;
            switch (x / 96) {
            case 0: if (R.state == WF_IDLE) { if (lpm_set) R.lpm = lpm_set; wefax_rx_start(&R); }
                    else if (R.state == WF_PHASING) { R.pulse_d = 0; R.state = WF_IMAGE; R.y = 0; R.skip = 0; R.t = 0; }   /* no phasing: now */
                    else wefax_rx_stop(&R);
                    break;
            case 1: { static const int L[5] = { 0, 60, 90, 120, 240 }; int k = 0; while (k < 5 && L[k] != lpm_set) k++; lpm_set = L[(k + 1) % 5];
                      if (lpm_set && R.state != WF_PHASING) { R.lpm = lpm_set; wefax__setL(&R); } break; }
            case 2: R.ppm -= 10; wefax__setL(&R); break;
            case 3: R.ppm += 10; wefax__setL(&R); break;
            case 4: quit = 1; break;
            }
            buttons(); dirty = 1;
        }
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); title(); status(); if (!V.half) buttons(); view_present(&V); dirty = 0; }
        icap_sleep_ms(20);
    }
    if (R.state != WF_IDLE) wefax_rx_stop(&R);
    view_close(&V);
    return 0;
}
