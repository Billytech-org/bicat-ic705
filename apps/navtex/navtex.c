/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: see ../common/navtex_rx.h (ITU-R M.476-5 Annex 1, M.625-4 s.4, M.540-2 Annex II).
 *
 * NAVTEX - B-ICAT NAVTEX / SITOR-B receiver (v0.2, own code). Maritime safety messages on 518 kHz (international),
 * 490 kHz (national) and 4209.5 kHz: tune the dial 1 kHz below the station in USB, the tones sit at 915 / 1085 Hz.
 * The text scrolls on the screen (finished lines white, the line being received orange) and every finished line goes
 * to B-ICAT's daily log. NORM / REV swaps mark and space, CLEAR empties the screen, HALF puts the last lines in the
 * panel under Icom's screen, the title bar shows frequency, mode and filter (touch the filter for the RX pop-up) and
 * gives ABOUT. Receiver: ../common/navtex_rx.h at 8 kHz. Layout: docs/APP_LAYOUT.md. */
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/about.h"
#include "../common/navtex_rx.h"

#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x5c, 0xd0, 0x6a)
#define NL     32                       /* finished lines kept                                                       */
#define COLS   58                       /* characters a line (wrapped)                                               */
#define ROWS   11                       /* text rows on the full screen (the last one is the line being received)    */
#define LH     17                       /* row pitch                                                                 */

static struct view V; static struct gfx_surf S;
static struct nvx_rx R;
static char L[NL][COLS + 1]; static int ln;      /* finished lines (ring), count                                    */
static char cur[COLS + 1]; static int cn;        /* the line being received                                         */
static int dirty = 1, rev;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }

static void line_done(void)                       /* a finished line: to the screen list and the daily log         */
{
    cur[cn] = 0;
    if (cn) {
        char *d = L[ln % NL]; for (int i = 0; i <= cn; i++) d[i] = cur[i];
        ln++;
        char t[COLS + 8], *p = ps(t, "NAVTEX "); ps(p, cur)[0] = 0; icap_decode_out(t);
    }
    cn = 0; cur[0] = 0;
}
static void on_char(void *ctx, char ch)
{
    (void)ctx;
    if (ch == '\n') line_done();
    else { if (cn == COLS) line_done(); cur[cn++] = ch; cur[cn] = 0; }
    dirty = 1;
}
static void title(void)
{
    struct icap_radio rs; char t[48], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "NAVTEX", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {       /* "517.0 kHz  USB"                                       */
        p = pu(p, rs.freq_hz / 1000u); *p++ = '.'; *p++ = (char)('0' + rs.freq_hz / 100u % 10u); p = ps(p, " kHz  ");
        static const char *const N[16] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "WFM", "DV", "", "", "", "", "", "" };
        p = ps(p, N[rs.mode >> 4]); if (rs.mode & 1) p = ps(p, "-D"); *p = 0;
        gfx_text(&S, 64, 2, t, GFX_FONT_S, (rs.mode >> 4) == 1 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[16] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void text_rows(int y0, int rows)           /* the last rows - 1 finished lines, then the current line       */
{
    for (int i = 0; i < rows - 1; i++) { int k = ln - (rows - 1) + i; if (k >= 0 && k > ln - NL) gfx_text(&S, 6, y0 + i * LH, L[k % NL], GFX_FONT_S, C_TXT); }
    gfx_text(&S, 6, y0 + (rows - 1) * LH, cur, GFX_FONT_S, C_ACC);
}
static void draw(void)
{
    title();
    if (V.half) { gfx_fill(&S, 0, 20, W, S.h - 20, C_BG); text_rows(22, (S.h - 22) / LH); view_present(&V); dirty = 0; return; }
    gfx_fill(&S, 0, 20, W, 205, C_BG);
    text_rows(32, ROWS);
    gfx_fill(&S, 0, 225, W, S.h - 225, C_BG);
    for (int i = 0; i < 5; i++) {
        static const char *const B[5] = { "", "CLEAR", "", "", "EXIT" };
        const char *l = i == 0 ? (rev ? "REV" : "NORM") : B[i];
        int x = i * 96; gfx_fill(&S, x + 2, 226, 92, 25, i == 0 && rev ? C_ACC : C_BTN);
        if (l[0]) gfx_text(&S, x + 48 - gfx_text_w(l, GFX_FONT_S) / 2, 230, l, GFX_FONT_S, i == 0 && rev ? C_BG : C_TXT);
    }
    /* receiver state in the free slots: SYNC (green) with the tuning offset, or "listening" */
    char t[32], *p = t;
    if (R.state == NVX_SYNC) { p = ps(p, "SYNC "); int a = (int)(R.afc < 0 ? R.afc - 0.5f : R.afc + 0.5f); *p++ = a < 0 ? '-' : '+'; p = pu(p, (uint32_t)(a < 0 ? -a : a)); p = ps(p, " Hz"); }
    else p = ps(p, "listening");
    *p = 0;
    gfx_text(&S, 288 - gfx_text_w(t, GFX_FONT_S) / 2, 230, t, GFX_FONT_S, R.state == NVX_SYNC ? C_OK : C_DIM);
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1; } }
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "NAVTEX: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    bicat_audio_set_rate(8000);
    nvx_init(&R, 0, on_char, 0);
    static int16_t ab[512]; struct bicat_input e; uint32_t last = 0; int quit = 0, st = -1;
    while (!quit && !icap_should_stop()) {
        int n; while ((n = icap_audio_read(ab, 512)) > 0) nvx_feed(&R, ab, n);
        if (R.state != st) { st = R.state; dirty = 1; }
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            if (V.half) { if (e.flags & BICAT_INF_PANEL) view_to(0); continue; }
            if (!(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - BICAT_SCREEN_Y;
            if (y < 20 && x >= 388 && x < 440) { view_to(1); continue; }
            if (y < 20 && x >= 246 && x < 380) { bicat_rx_panel(); dirty = 1; continue; }
            if (y < 20) { static const char *const A[] = { "NAVTEX / SITOR-B: maritime safety", "messages (CCIR 476 FEC, 100 Bd, 170 Hz).",
                                                           "518 / 490 / 4209.5 kHz: tune USB 1 kHz", "below the station (518 -> 517.0 USB).",
                                                           "NORM / REV swaps mark and space.", "Lines go to the B-ICAT daily log." };
                          about_show(&S, "NAVTEX", "0.2", "navtex", A, 6); gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1; continue; }
            if (y < 225) continue;
            if (x < 96) { rev ^= 1; nvx_set_rev(&R, rev); }
            else if (x < 192) { ln = 0; cn = 0; cur[0] = 0; }
            else if (x >= 384) quit = 1;
            dirty = 1;
        }
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    view_close(&V);                                /* an unfinished line is not logged (as 0.1)   */
    return 0;
}
