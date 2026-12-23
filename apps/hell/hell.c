/* HELL -- B-ICAT Feld-Hellschreiber transmitter. 245 pixels/s, columns of 14 pixels sent bottom to top (rows 1-14
 * of B-ICAT's 8 x 16 font), 980 Hz keyed tone with 1 ms raised-cosine edges, 8 kHz audio through B-ICAT TX.
 * Text: TX memories (TXMEM.TXT groups, {CALL} {LOC} {DX}) and live typing from a PC/phone keyboard over CI-V
 * (B-ICAT API 11) or the on-screen keyboard (KBD). Full screen (API 9, t2exec=1): title with frequency and mode, audio
 * waterfall with the TX tone marked, group tabs, messages, DX field, TX line, the tape as sent, GROUP / KBD / SEND|STOP /
 * CLEAR / EXIT. Messages and typing fill the TX line; SEND (or Enter / OK) sends it; typing during TX is sent too. Owner TX arm (tx=1), USB-D, DATA MOD = WLAN. SPDX-License-Identifier: MIT */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/tone.h"
#include "../common/txmem.h"
#include "../common/wf.h"
#include "../common/osk.h"
#include "../common/about.h"
#include "../common/radio.h"
#include "../common/view.h"

#define W 480
#define H BICAT_SCREEN_H                     /* 252 (API 28) */
#define SCR_Y BICAT_SCREEN_Y
static double FREQ_HZ = 980.0;                     /* TX / RX tone: touch the scope, MULTI or the wheel moves it */
#define FREQ FREQ_HZ
#define PIX_MS (1000.0 / 245.0)

static struct gfx_surf S;
static struct view V;                              /* HALF / FULL (common/view.h)                                */
/* v0.3 (owner, 2026-11-30): SCOPE view - touch the waterfall: a big waterfall and the Hell printout of what is received
 * at the tone (and what is sent, in orange), read by eye as on a Hellschreiber. The tone moves with a touch on the
 * scope or the mouse wheel; the main dial and MULTI tune the radio (signals move across the scope). */
static int scope;
#define NCOL 160                                   /* printout columns, 3 x 3 px pixels, two copies (phase drift)   */
#define Y_RXP 112
static uint8_t rxc[NCOL][14]; static int rxh;      /* levels 0-15, bit 4 = sent                                     */
static float rI, rQ, rph, rpos, rpk = 1e-6f; static int rn, rrow; static uint8_t rcol[14];
static void rx_draw(void);
static struct txmem TM; static char tmbuf[4096];
static char call[16], loc[12], dx[12];
static int grp, dx_edit, sending, abort_req, kbd;
static char q[256]; static int qn;                 /* text waiting to be sent (the TX line)                     */
static char sent[200]; static int sn;              /* text of the current transmission (for the log)            */
static char msg[64];                               /* status line (TX refused, ...), cleared by the next action */
static gfx_px chbuf[8 * 16]; static struct gfx_surf CH = { chbuf, 8, 16, 8 };
static gfx_px tape[W * 16];
static int tape_x;
static struct wf WF;
static int16_t ab[256];

#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x28, 0x3c, 0x58)
#define C_EDGE GFX_ARGB(0xff, 0x60, 0x6c, 0x78)
#define C_RED  GFX_ARGB(0xff, 0xc0, 0x30, 0x20)
#define C_GRN  GFX_ARGB(0xff, 0x20, 0x90, 0x40)
/* layout (owner's test 2026-11-29: frequency and a scope on screen, typing on the radio) */
#define Y_SCALE 20                                 /* 8 px scale, the TX tone marked                            */
#define Y_WF    28                                 /* audio waterfall 0..3000 Hz                                */
#define WF_ROWS 36
#define Y_TABS  66
#define ROW_Y0  92
#define ROW_H   23
#define NROW    3
#define Y_LINE  164                                /* DX field + TX line                                        */
#define Y_TAPE  194
#define BTN_Y   222
#define NBTN    5
#define BTN_W   92
#define KBD_Y   20                                 /* on-screen keyboard over scope, tabs and messages          */
#define KBD_H   140

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }

static void enqueue(const char *s) { for (int i = 0; s[i] && qn < (int)sizeof q - 1; i++) q[qn++] = s[i]; }

static const char *mode_name(uint8_t m, char *b)
{
    static const char *const N[16] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "WFM", "DV", "", "", "", "", "", "" };
    char *p = ps(b, N[m >> 4]); if (m & 1) p = ps(p, "-D"); *p = 0; return b;
}
static void title(void)
{
    struct icap_radio rs; char t[64], mb[12], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "HELL", GFX_FONT_S, C_ACC); gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
    if (icap_radio_state(&rs) == 0) {
        if (rs.freq_hz) { p = pu(p, rs.freq_hz / 1000000u); *p++ = '.'; uint32_t k = rs.freq_hz % 1000000u / 100u;
                          *p++ = (char)('0' + k / 1000); *p++ = (char)('0' + k / 100 % 10); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); p = ps(p, " MHz  "); }
        p = ps(p, mode_name(rs.mode, mb)); *p = 0;
        gfx_text(&S, 52, 2, t, GFX_FONT_S, C_TXT);
        if (rs.mode != 0x11 && rs.mode != 0x71 && !sending) gfx_text(&S, 204, 2, "needs USB-D", GFX_FONT_S, C_ACC);
        else { char f[32]; radio_filter(f); f[17] = 0; gfx_text(&S, 204, 2, f, GFX_FONT_S, C_DIM); }   /* A7: FIL / BW / PBT */
    }
    const char *st = sending ? "TX" : "";                              /* the title has the filter now (A7) */
    if (sending) gfx_text(&S, 344, 2, st, GFX_FONT_S, C_RED);
    else if (!V.half) { gfx_fill(&S, 344, 1, 44, 17, C_BTN); gfx_text(&S, 350, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, W - 20 - gfx_text_w(call, GFX_FONT_S), 2, call, GFX_FONT_S, C_DIM);
    wf_scale(&WF, Y_SCALE, kbd ? 0 : (float)FREQ, C_BG, C_DIM, C_ACC);
}

static void draw_tape(void)
{
    gfx_px *d = S.px + (V.half ? 96 : Y_TAPE) * S.stride;                   /* half: under the TX line   */
    for (int y = 0; y < 16; y++) for (int x = 0; x < W; x++) d[y * S.stride + x] = tape[y * W + (x + tape_x) % W];
}
static void draw(void)
{
    char t[96];
    if (V.half) {                                         /* HALF: title, waterfall, TX line, tape; touch = FULL */
        gfx_fill(&S, 0, 64, W, 56, C_BG);
        title();
        q[qn] = 0;
        gfx_text(&S, 6, 72, qn ? q + (qn > 58 ? qn - 58 : 0) : (sending ? "(sending)" : "touch for the full screen"), GFX_FONT_S, qn ? C_ACC : C_DIM);
        draw_tape();
        view_present(&V); return;
    }
    if (scope) {                                          /* SCOPE: big waterfall, printout, BACK / SEND / EXIT */
        gfx_fill(&S, 0, Y_RXP - 4, W, H - Y_RXP + 4, C_BG);
        title(); rx_draw();
        q[qn] = 0;
        gfx_text(&S, 6, 198, qn ? q + (qn > 58 ? qn - 58 : 0) : "touch the scope: tone  wheel: fine  dial: radio", GFX_FONT_S, qn ? C_ACC : C_DIM);
        static const char *const sl[3] = { "BACK", "SEND", "EXIT" };
        for (int b = 0; b < 3; b++) {
            int x = 4 + (b == 0 ? 0 : b == 1 ? 2 : 4) * (BTN_W + 3);
            const char *l = b == 1 && sending ? "STOP" : sl[b];
            gfx_fill(&S, x, BTN_Y, BTN_W, 28, b == 1 ? (sending ? C_RED : C_GRN) : C_BTN); gfx_frame(&S, x, BTN_Y, BTN_W, 28, C_EDGE);
            gfx_text(&S, x + (BTN_W - gfx_text_w(l, GFX_FONT_S)) / 2, BTN_Y + 6, l, GFX_FONT_S, C_TXT);
        }
        view_present(&V); return;
    }
    gfx_fill(&S, 0, Y_TABS - 2, W, H - Y_TABS + 2, C_BG);
    title();
    if (kbd) osk_draw(&S, 0, KBD_Y, W, KBD_H);
    else {
        for (int g = 0; g < TM.ng && g < 5; g++) {                     /* group tabs                        */
            int x = 4 + g * 95;
            gfx_fill(&S, x, Y_TABS, 91, 22, g == grp ? C_SEL : C_BTN); gfx_frame(&S, x, Y_TABS, 91, 22, g == grp ? C_ACC : C_EDGE);
            gfx_text(&S, x + 6, Y_TABS + 3, TM.gname[g], GFX_FONT_S, C_TXT);
        }
        if (!TM.ng) gfx_text(&S, 8, Y_TABS + 3, "No TXMEM.TXT on the card: type with KBD", GFX_FONT_S, C_DIM);
        for (int r = 0; TM.ng && r < NROW && r < TM.n[grp]; r++) {     /* messages of the group             */
            int y = ROW_Y0 + r * ROW_H;
            txm_expand(TM.m[grp][r], call, loc, dx[0] ? dx : "?", t, 58);
            gfx_fill(&S, 4, y, W - 8, ROW_H - 3, C_BTN);
            gfx_text(&S, 10, y + 2, t, GFX_FONT_S, C_TXT);
        }
    }
    gfx_fill(&S, 4, Y_LINE, 120, 26, dx_edit ? C_SEL : C_BTN); gfx_frame(&S, 4, Y_LINE, 120, 26, dx_edit ? C_ACC : C_EDGE);
    char *p = ps(t, "DX "); p = ps(p, dx[0] ? dx : "-"); if (dx_edit) *p++ = '_'; *p = 0;
    gfx_text(&S, 10, Y_LINE + 5, t, GFX_FONT_S, C_TXT);
    gfx_frame(&S, 128, Y_LINE, W - 132, 26, C_EDGE);
    if (msg[0]) gfx_text(&S, 134, Y_LINE + 5, msg, GFX_FONT_S, C_ACC);
    else if (qn) { q[qn] = 0; int o = qn > 41 ? qn - 41 : 0; char *e = ps(t, q + o); if (!dx_edit && !sending) *e++ = '_'; *e = 0;
                   gfx_text(&S, 134, Y_LINE + 5, t, GFX_FONT_S, C_ACC); }
    else gfx_text(&S, 134, Y_LINE + 5, sending ? "(sending - type to add)" : dx_edit ? "DX call: type, OK" : "touch a message or KBD, then SEND", GFX_FONT_S, C_DIM);
    draw_tape();
    static const char *const lbl[NBTN] = { "GROUP", "KBD", "SEND", "CLEAR", "EXIT" };
    for (int b = 0; b < NBTN; b++) {
        int x = 4 + b * (BTN_W + 3);
        const char *l = b == 2 && sending ? "STOP" : lbl[b];
        gfx_px c = b == 2 ? (sending ? C_RED : C_GRN) : b == 1 && kbd ? C_SEL : C_BTN;
        gfx_fill(&S, x, BTN_Y, BTN_W, 28, c); gfx_frame(&S, x, BTN_Y, BTN_W, 28, b == 1 && kbd ? C_ACC : C_EDGE);
        int w = gfx_text_w(l, GFX_FONT_S); gfx_text(&S, x + (BTN_W - w) / 2, BTN_Y + 6, l, GFX_FONT_S, C_TXT);
    }
    view_present(&V);
}
static void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); scope = 0;
    wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS);
}
static void scope_set(int on)
{
    scope = on;
    gfx_fill(&S, 0, Y_WF, W, H - Y_WF, C_BG);
    wf_init(&WF, &S, 0, Y_WF, W, on ? 80 : WF_ROWS);
}
static int tone_set(double hz) { FREQ_HZ = hz < 300 ? 300 : hz > 2700 ? 2700 : hz; return 1; }
static void kbd_set(int on)
{
    kbd = on;
    if (!on) wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS);                 /* the keyboard covered the waterfall        */
}

/* one typed character (PC keyboard or the on-screen one); returns 1 if the screen needs a redraw */
static int type_char(uint16_t ch, int *start)
{
    msg[0] = 0;
    if (ch == 0x1b) { if (sending) abort_req = 1; else { dx_edit = 0; kbd_set(0); } return 1; }
    if (dx_edit) {
        int n = 0; while (dx[n]) n++;
        if (ch == 0x0d) dx_edit = 0; else if (ch == 0x08) { if (n) dx[n - 1] = 0; }
        else if (n < (int)sizeof dx - 1 && ch > ' ' && ch < 0x7f) { dx[n] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); dx[n + 1] = 0; }
        return 1;
    }
    if (ch == 0x08) { if (qn) qn--; }
    else if (ch == 0x0d) { if (!sending && qn) *start = 1; }        /* Enter / OK = SEND                         */
    else if (ch >= ' ' && ch < 0x7f && qn < (int)sizeof q - 1) q[qn++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
    return 1;                                                         /* while sending, typing keeps feeding it    */
}

/* one input event; returns 1 if the screen needs a redraw */
static int handle(const struct bicat_input *e, int *start)
{
    if (e->type == BICAT_IN_CHAR) { if (V.half) view_to(0); return type_char(e->code, start); }   /* typing: full screen */
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) { if (sending) abort_req = 1; else if (kbd) kbd_set(0); else *start = -1; return 1; }
    if (e->type == BICAT_IN_TOUCH_DOWN && V.half && (e->flags & BICAT_INF_PANEL)) { view_to(0); return 1; }   /* FULL */
    if (e->type == BICAT_IN_WHEEL && !sending) return tone_set(FREQ + 10.0 * (int16_t)e->code);   /* mouse wheel: 10 Hz */
    if (e->type != BICAT_IN_TOUCH_DOWN || !(e->flags & BICAT_INF_GRAB)) return 0;
    int x = e->x, y = e->y - SCR_Y;
    if (y < 20 && x >= 344 && x < 388 && !sending) { view_to(1); return 1; }   /* HALF                              */
    if (y < 20 && x >= 200 && x < 340 && !sending) { bicat_rx_panel(); return 1; }   /* filter / PBT: B-ICAT's RX pop-up */
    if (y < 20 && !sending) {                                         /* title bar: ABOUT (every app)              */
        static const char *const L[] = { "Feld-Hellschreiber, send and receive:", "245 pixels/s; touch the waterfall for", "the scope + printout; touch/wheel: tone",
                                         "Messages: TXMEM.TXT; typing: KBD or a", "PC keyboard (bicat_remote.py pad).", "TX: tx=1, USB-D, DATA MOD = WLAN." };
        about_show(&S, "HELL", "0.3", "hell", L, 6);
        gfx_fill(&S, 0, 0, W, H, C_BG); wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS);
        return 1;
    }
    if (scope) {
        if (y >= Y_WF && y < Y_WF + 80 && !sending) return tone_set((double)x * 3000.0 / W);   /* the scope: tone      */
        if (y >= BTN_Y) { int b = (x - 4) / (BTN_W + 3);
            if (b == 0) scope_set(0); else if (b == 2) { if (sending) abort_req = 1; else if (qn) *start = 1; }
            else if (b == 4) { if (sending) abort_req = 1; *start = -1; } }
        return 1;
    }
    if (y >= Y_SCALE && y < Y_WF + WF_ROWS && !kbd) { scope_set(1); return 1; }   /* the waterfall: SCOPE view          */
    if (y >= BTN_Y) {
        int b = (x - 4) / (BTN_W + 3);
        msg[0] = 0;
        if (b == 0) { if (TM.ng) grp = (grp + 1) % TM.ng; if (kbd) kbd_set(0); }
        else if (b == 1) kbd_set(!kbd);
        else if (b == 2) { if (sending) abort_req = 1; else if (qn) *start = 1; else { const char *m = "nothing to send: type or touch a message"; char *p = msg; while (*m) *p++ = *m++; *p = 0; } }
        else if (b == 3) { qn = 0; dx_edit = 0; }
        else if (b == 4) { if (sending) abort_req = 1; *start = -1; }
        return 1;
    }
    if (kbd) { int ch = osk_hit(0, KBD_Y, W, KBD_H, x, y); return ch ? type_char((uint16_t)ch, start) : 0; }
    if (y >= Y_TABS && y < Y_TABS + 22 && TM.ng) { int g = (x - 4) / 95; if (g < TM.ng && g < 5) grp = g; return 1; }
    if (y >= Y_LINE && y < Y_LINE + 26 && x < 124) { dx_edit = !dx_edit; if (dx_edit) kbd_set(1); msg[0] = 0; return 1; }
    if (y >= ROW_Y0 && y < ROW_Y0 + NROW * ROW_H && TM.ng) {
        int r = (y - ROW_Y0) / ROW_H;
        if (r < TM.n[grp]) {
            char t[96]; txm_expand(TM.m[grp][r], call, loc, dx[0] ? dx : "?", t, sizeof t);
            if (qn && q[qn - 1] != ' ') enqueue(" ");
            enqueue(t); enqueue(" "); msg[0] = 0;
        }
        return 1;
    }
    return 0;
}

static void rx_push(const uint8_t *c)
{
    for (int r = 0; r < 14; r++) rxc[rxh][r] = c[r];
    rxh = (rxh + 1) % NCOL;
}
static void rx_draw(void)                          /* the printout, oldest left, two copies stacked                 */
{
    if (!scope || V.half) return;
    for (int i = 0; i < NCOL; i++) {
        const uint8_t *c = rxc[(rxh + i) % NCOL];
        for (int k = 0; k < 2; k++) for (int r = 0; r < 14; r++) {
            int v = c[r] & 15, tx = c[r] & 16;
            gfx_px px = tx ? (v ? C_ACC : C_BG) : GFX_ARGB(0xff, v * 17, v * 17, v * 17);
            gfx_fill(&S, i * 3, Y_RXP + k * 42 + (13 - r) * 3, 3, 3, px);
        }
    }
}
static void rx_feed(const int16_t *a, int n)       /* Feld-Hell receive: the level at the tone once per Hell pixel  */
{
    float w = 6.2831853f * (float)FREQ / 8000.0f;
    for (int i = 0; i < n; i++) {
        float x = a[i] * (1.0f / 32768.0f);
        rI += x * wf__sin(rph + 1.5707963f); rQ += x * wf__sin(rph); rn++;
        rph += w; if (rph > 6.2831853f) rph -= 6.2831853f;
        if (++rpos >= 8000.0f / 245.0f) {
            rpos -= 8000.0f / 245.0f;
            float p = (rI * rI + rQ * rQ) / (float)(rn * rn); rI = rQ = 0; rn = 0;
            rpk = p > rpk ? p : rpk * 0.995f;              /* AGC: ~1 s decay                                    */
            int v = (int)(16.0f * p / rpk); rcol[rrow] = (uint8_t)(v > 15 ? 15 : v);
            if (++rrow == 14) { rrow = 0; rx_push(rcol); }
        }
    }
}
static void audio_poll(void)                       /* keep the waterfall moving; present at most ~8 times / s   */
{
    static uint32_t last, last_t; int n, got = 0;
    int h0 = rxh;
    while ((n = icap_audio_read(ab, 256)) > 0 && got < 4096) { if (!kbd) wf_feed(&WF, ab, n); if (!sending) rx_feed(ab, n); got += n; }
    if (rxh != h0) { rx_draw(); WF.dirty = 1; }
    uint32_t now = icap_ticks();
    int t = now - last_t >= 500u;                                     /* frequency / mode follow the radio        */
    if (t) { last_t = now; title(); }
    if ((WF.dirty || t) && now - last >= 120u) { WF.dirty = 0; last = now; view_present(&V); }
}

static int quit_req;
static int tx_poll(void)
{
    struct bicat_input e; int st = 0, rd = 0;
    while (bicat_input_get(&e)) { rd |= handle(&e, &st); if (st < 0) { abort_req = 1; quit_req = 1; } }
    if (rd) draw();
    audio_poll();
    return abort_req || icap_should_stop();
}

/* one Hell pixel: tone on/off, 1 ms raised-cosine edges toward a change */
static void pixel(int on, int prev, int next)
{
    if (!on) { tn_tone(0, PIX_MS, 0); return; }
    const double ramp = 1.0;
    static const double up[4] = { 0.03806, 0.30866, 0.69134, 0.96194 };   /* (1 - cos(pi (i + .5) / 4)) / 2 */
    if (!prev) for (int i = 0; i < 4; i++) tn_tone(FREQ, ramp / 4, up[i] * .9);
    else tn_tone(FREQ, ramp, .9);
    tn_tone(FREQ, PIX_MS - 2 * ramp, .9);
    if (!next) for (int i = 0; i < 4; i++) tn_tone(FREQ, ramp / 4, up[3 - i] * .9);
    else tn_tone(FREQ, ramp, .9);
}
static void send_char(char c)
{
    char s[2] = { c, 0 };
    gfx_fill(&CH, 0, 0, 8, 16, GFX_CLEAR);
    gfx_text(&CH, 0, 0, s, GFX_FONT_S, GFX_ARGB(0xff, 0xff, 0xff, 0xff));
    for (int col = 0; col < 8 && !tn_abort; col++) {
        int bits[14];
        for (int r = 0; r < 14; r++) bits[r] = (chbuf[(14 - r) * 8 + col] >> 12) > 7;   /* bottom (row 14) first */
        for (int r = 0; r < 14; r++) pixel(bits[r], r ? bits[r - 1] : 0, r < 13 ? bits[r + 1] : 0);
        for (int y = 0; y < 16; y++) tape[y * W + tape_x] = (y >= 1 && y <= 14 && bits[14 - y]) ? C_ACC : C_BG;   /* tape */
        { uint8_t c[14]; for (int r = 0; r < 14; r++) c[r] = (uint8_t)(16 | (bits[r] ? 15 : 0)); rx_push(c); }   /* printout */
        tape_x = (tape_x + 1) % W;
    }
}

static void transmit(void)
{
    int r = icap_tx_begin();
    if (r < 0) { const char *m = "TX refused: tx=1, USB-D, DATA MOD=WLAN"; char *p = msg; while (*m) *p++ = *m++; *p = 0; draw(); return; }
    sending = 1; abort_req = 0; draw();
    sn = 0; { const char *h = "TX Feld-Hell: "; while (*h) sent[sn++] = *h++; }
    tn_init(); tn_poll = tx_poll;
    if (r > 0) tn_tone(0, r, 0);
    send_char(' ');
    while (!tn_abort && !abort_req) {
        if (!qn) { send_char(' '); if (!qn) break; continue; }       /* one blank: room for typing        */
        char c = q[0];
        for (int i = 1; i < qn; i++) q[i - 1] = q[i];
        qn--;
        send_char(c);
        if (sn < (int)sizeof sent - 1) sent[sn++] = c;
        draw();
    }
    if (!tn_abort) { tn_tone(0, 100, 0); tn_flush(); }
    icap_tx_end();
    if (tn_abort) { const char *h = " [stopped]"; while (*h && sn < (int)sizeof sent - 1) sent[sn++] = *h++; }
    sent[sn] = 0; icap_decode_out(sent);                              /* B-ICAT log (API 13)               */
    sending = 0; draw();
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0 || V.half) { view_close(&V); icap_set_line(0, "HELL: needs B-ICAT (API 12) and t2exec=1"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    txm_vf("@MYCALL", call, sizeof call); txm_vf("@MYLOC", loc, sizeof loc);
    if (!call[0]) ps(call, "N0CALL")[0] = 0;
    txm_load(&TM, tmbuf, sizeof tmbuf);
    for (int i = 0; i < W * 16; i++) tape[i] = C_BG;
    gfx_fill(&S, 0, 0, W, H, C_BG);
    wf_init(&WF, &S, 0, Y_WF, W, WF_ROWS);
    draw();
    struct bicat_input e;
    while (!icap_should_stop() && !quit_req) {
        int st = 0, rd = 0;
        while (bicat_input_get(&e)) rd |= handle(&e, &st);
        if (st < 0) break;
        if (rd) draw();
        if (st > 0 && qn) transmit();
        audio_poll();
        icap_sleep_ms(20);
    }
    view_close(&V);
    return 0;
}
