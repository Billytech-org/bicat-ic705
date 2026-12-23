/* POCSAG - B-ICAT pager receiver (v0.1). VHF / UHF paging (512 / 1200 / 2400 Bd, decoded side by side, either
 * polarity) from the radio's FM audio at 24 kHz. Listed: time, rate, pager number (RIC), function, message.
 * Privacy: reading pager messages is restricted in many countries (e.g. the US); the text is HIDDEN until TEXT is
 * touched, and contents are never written to the card or the log (only the count). Decoder: ../common/pocsag.h
 * (own, BCH 1-2 bit correction). Layout: docs/APP_LAYOUT.md.  SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/about.h"
#include "../common/pocsag.h"

#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define NL 12
static struct view V; static struct gfx_surf S;
static struct pocsag P;
static char L[NL][128]; static uint8_t LH[NL]; static int ln, dirty = 1, show;
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static void on_msg(void *ctx, int baud, uint32_t ric, int func, const char *text)
{
    (void)ctx;
    struct icap_time t; char *p = L[ln % NL];
    if (icap_clock_now(&t) == 0) { p = p2(p, t.hour); *p++ = ':'; p = p2(p, t.min); *p++ = ':'; p = p2(p, t.sec); *p++ = ' '; }
    p = pu(p, (uint32_t)baud); p = ps(p, " "); p = pu(p, ric); p = ps(p, " F"); *p++ = (char)('0' + func); *p++ = ' ';
    LH[ln % NL] = (uint8_t)(p - L[ln % NL]);              /* where the text starts (hidden by default)           */
    for (int i = 0; text[i] && p < L[ln % NL] + 127; i++) *p++ = text[i];
    *p = 0; ln++; dirty = 1;
}
static void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "POCSAG", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 1000u; p = pu(p, k / 1000u); *p++ = '.'; uint32_t r = k % 1000u;
        *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        p = ps(p, (rs.mode >> 4) == 7 ? " FM" : " (FM!)"); *p = 0;
        gfx_text(&S, 64, 2, t, GFX_FONT_S, (rs.mode >> 4) == 7 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[12] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void line_out(int y, int k)
{
    char b[60]; const char *l = L[k % NL]; int n = 0, h = LH[k % NL];
    for (int i = 0; l[i] && n < 58; i++) { if (i >= h && !show) { if (n < 58) b[n++] = '*'; if (n < 58) b[n++] = '*'; break; } b[n++] = l[i]; }
    b[n] = 0; gfx_text(&S, 6, y, b, GFX_FONT_S, C_TXT);
}
static void draw(void)
{
    title();
    if (V.half) { gfx_fill(&S, 0, 22, W, S.h - 22, C_BG); for (int i = 0; i < 4; i++) { int k = ln - 4 + i; if (k >= 0) line_out(24 + i * 17, k); } view_present(&V); dirty = 0; return; }
    gfx_fill(&S, 0, 22, W, 200, C_BG);
    for (int i = 0; i < 11; i++) { int k = ln - 11 + i; if (k >= 0) line_out(24 + i * 17, k); }
    char t[80], *p = ps(t, "pages "); p = pu(p, P.msgs); p = ps(p, "  codewords "); p = pu(p, P.cws); p = ps(p, "  corrected "); p = pu(p, P.fixed); *p = 0;
    gfx_fill(&S, 0, 211, W, 16, C_BG); gfx_text(&S, 6, 211, t, GFX_FONT_S, C_DIM);
    static const char *const B[4] = { "TEXT", "CLEAR", "", "EXIT" };
    for (int i = 0; i < 4; i++) {
        const char *l = i == 0 ? (show ? "TEXT on" : "TEXT hidden") : B[i]; if (!l[0]) continue;
        int x = i * 120; gfx_fill(&S, x + 1, 225, 118, 27, i == 0 && show ? C_ACC : C_BTN);
        gfx_text(&S, x + 60 - gfx_text_w(l, GFX_FONT_S) / 2, 230, l, GFX_FONT_S, i == 0 && show ? C_BG : C_TXT);
    }
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1; } }
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "POCSAG: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    bicat_audio_set_rate(24000);
    pocsag_init(&P, 24000, on_msg, 0);
    static int16_t ab[512]; struct bicat_input e; uint32_t last = 0, logged = 0; int quit = 0;
    while (!quit && !icap_should_stop()) {
        int n; while ((n = icap_audio_read(ab, 512)) > 0) pocsag_feed(&P, ab, n);
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            if (V.half) { if (e.flags & BICAT_INF_PANEL) view_to(0); continue; }
            if (!(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - BICAT_SCREEN_Y;
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 246 && x < 380) { bicat_rx_panel(); dirty = 1; continue; }
            if (y < 20) { static const char *const A[] = { "VHF / UHF pagers, 512 / 1200 / 2400 Bd,", "numeric and text, FM. Tune the pager", "channel in FM; the rate is found by itself.",
                                                           "Reading pages is restricted in many", "countries: the text is hidden until TEXT;", "nothing is saved." };
                          about_show(&S, "POCSAG", "0.1", "pocsag", A, 6); gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1; continue; }
            if (y < 225) continue;
            if (x < 120) show ^= 1; else if (x < 240) ln = 0; else if (x >= 360) quit = 1;
            dirty = 1;
        }
        static uint32_t lt; if (P.msgs != logged && icap_ticks() - lt > 5000u) { lt = icap_ticks();   /* the daily log: only the count */
            char t[40], *p = ps(t, "POCSAG pages: "); pu(p, P.msgs)[0] = 0; icap_decode_out(t); logged = P.msgs; }
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    view_close(&V);
    return 0;
}
