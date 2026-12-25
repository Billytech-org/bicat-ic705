/* FT4 - B-ICAT FT4 app. 7.5 s slots, 4-FSK, 20.83 Hz tones.
 * RX / TX: the own FT8 / FT4 core (apps/common/ftx_*.h, after QEX July/August 2020, Franke, Somerville, Taylor):
 * the slot's audio as 8-bit complex baseband in the app heap, candidate search, Costas sync, LDPC (BP + OSD), message
 * unpacking, subtraction, calibrated SNR (2500 Hz); message packing and the GFSK modulator for TX.
 * TX (0.2): CQ, or touch a decode to call that station; the reply sequence runs by itself (report, R-report, RR73,
 * 73) as in WSJT-X. TX audio frequency: touch the waterfall, mouse wheel 10 Hz. Starts 0.5 s into our slot; B-ICAT's
 * TX rules apply (tx=1). Layout: docs/APP_LAYOUT.md (title with frequency and filter, ABOUT, HALF / FULL).
 * 0.4: QSO automation from apps/common/autoseq.h (manual / semi-auto / full auto, filters, cooldown, rest, DX marker,
 * worked-before mark, TX window, one ADIF record per QSO, B-ICAT's refusal reason); SET starts AUTOSET.APP (FT4.CFG).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * (UI: Hellbilly project = Billy G. Alexander, previously MIT; receiver / transmitter rewritten on the own core) */
#include "bicat.h"
#include "gfx.h"
#pragma GCC push_options
#pragma GCC target("thumb")                                /* cold: message packing (once per TX / decode), ABOUT + QR */
#include "../common/ftx_pack.h"
#define QR_STACK                                           /* the QR scratch (3.3 KB) on the 20 KB stack, not the bss  */
#include "../common/about.h"
#pragma GCC pop_options
#include "../common/ftx_modem.h"
#include "../common/ftx_mem.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/wf.h"
#include "../common/autoseq.h"
#pragma GCC target("thumb")                                /* the app's own code: Thumb-2 (window room); the decode
                                                           path and app_main stay ARM (target("arm") below)     */
#define ARM_FN __attribute__((target("arm")))

#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_CQ   GFX_ARGB(0xff, 0x40, 0xe0, 0x60)
#define C_ME   GFX_ARGB(0xff, 0xff, 0x60, 0x50)
#define C_TX   GFX_ARGB(0xff, 0xff, 0xd0, 0x40)
#define C_DX   GFX_ARGB(0xff, 0xc8, 0xa0, 0xff)
#define UI static __attribute__((target("thumb"), noinline))   /* cold screen code: Thumb-2 (window room for autoseq)  */
#define NL 9
#define ST_X 138                                   /* the two status lines: x, characters (8 px each) */
#define ST_N 35
#define SLOT_MS 7500u
#define CAP_BB 30000                               /* 7.5 s of baseband at 4000 Hz                                */
static struct view V; static struct gfx_surf S;
static struct ftx_rx RX; static struct ftx_work FW; static struct ftx_hashtab HT; static struct ftx_dec *D;   /* D[30]: app heap (MEMORY_MOVES 2026-12-08) */
static struct wf WF;
static char L[NL][64], LM[NL][40]; static uint8_t LP[NL], LT[NL]; static int8_t LS[NL]; static uint16_t LH[NL]; static int ln, dirty = 1, slots, decodes;
static struct autoseq A;                               /* the QSO automation (apps/common/autoseq.h)                */
static int txhz = 1500, sending, abort_req, quit;
static char me[12], grid[8], msg[48], msg_why[24];   /* msg_why: autoseq's why when a refusal was shown (draw) */
static uint8_t TONES[FTX_FT4_NN];
static uint32_t sec_ms, last_sec = 99, slot_no;
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }


static int ms_of_day(uint32_t *ms)                 /* radio clock + the tick at the last second edge              */
{
    struct icap_time t; if (icap_clock_now(&t)) return -1;
    if (t.sec != last_sec) { last_sec = t.sec; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = ((uint32_t)t.hour * 3600u + t.min * 60u + t.sec) * 1000u + fr;
    return 0;
}
static void cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static void add_line(const char *s, const char *m, int par, int type, int snr, int hz)   /* type 0 RX, 1 to me, 2 our TX, 3 DX */
{
    int k = ln % NL; cpy(L[k], s, 64); cpy(LM[k], m, 40); LP[k] = (uint8_t)par; LT[k] = (uint8_t)type; LS[k] = (int8_t)snr; LH[k] = (uint16_t)hz; ln++; dirty = 1;
}
static int pack_ok(const char *m) { uint8_t a77[10]; return ftx_pack(m, a77, FTX_RULES_ANY); }
static int dec_poll(void *a) { (void)a; return icap_should_stop(); }   /* the next slot's start waits in B-ICAT's ring (1 s) */
ARM_FN static void decode_slot(uint32_t slot_start_ms)
{
    int par = (int)(slot_start_ms / SLOT_MS & 1u);
    FW.poll = dec_poll; FW.poll_arg = 0;
    int nd = ftx_decode(&RX, &FW, D, 30, &HT, 0), n = 0;
    for (int i = 0; i < nd; i++) {
        const char *t = D[i].msg;
        int dt10 = ftx_lrintf(D[i].dt * 10.f);
        uint32_t s = slot_start_ms / 1000u;
        int snr = ftx_lrintf(D[i].snr), hz = ftx_lrintf(D[i].freq);
        char f[24], *p = f;                                   /* "SNR DT FREQ": SNR in dB / 2500 Hz as FT8 shows it */
        { int v = snr < 0 ? -snr : snr, w = (v < 10 ? 1 : 2) + (snr < 0); while (w++ < 3) *p++ = ' '; if (snr < 0) *p++ = '-'; p = pu(p, (uint32_t)v); *p++ = ' '; }
        if (dt10 < 0) { *p++ = '-'; dt10 = -dt10; } else *p++ = '+';
        p = pu(p, (uint32_t)dt10 / 10u); *p++ = '.'; *p++ = (char)('0' + dt10 % 10); *p++ = ' ';
        p = pu(p, (uint32_t)hz); *p = 0; char *fe = p;
        char l[64]; p = l; p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); p = p2(p, s % 60u); *p++ = ' ';
        p = ps(p, f); p = ps(p, " + "); p = ps(p, t); *p = 0;
        { char g[72], *q = ps(g, "FT4 "); ps(q, l)[0] = 0; icap_decode_out(g); }   /* B-ICAT daily log */
        {                                                     /* SPOTS.TXT: "SNR DT FREQ ~  MSG", as FT8.APP */
            char g[64], *q = ps(g, f); q = ps(q, " ~  "); ps(q, t)[0] = 0;
            int fd = icap_open("@SPOT", ICAP_O_WRITE);
            if (fd >= 0) { int k = 0; while (g[k]) k++; icap_write(fd, g, (uint32_t)k); icap_close(fd); }
        }
        p = ps(l + 7 + (int)(fe - f), " "); p = ps(p, t); *p = 0;   /* screen: no " + " (44 chars max fit 480 px with DX) */
        char mk[24]; as_mark(&A, t, mk, sizeof mk); { int k = 0; while (l[k]) k++; cpy(l + k, mk, 64 - k); }
        int tome = me[0] != 0, j = 0; for (; tome && me[j]; j++) if (t[j] != me[j]) tome = 0;
        if (tome && t[j] != ' ') tome = 0;
        add_line(l, t, par, tome ? 1 : (mk[0] == ' ' && mk[1] == 'D') ? 3 : 0, snr, hz); n++; decodes++;
        as_rx(&A, t, snr, hz, par);
    }
    as_slot_end(&A);
    slots++;
}
UI void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "FT4", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 100u; p = pu(p, k / 10000u); *p++ = '.'; uint32_t r = k % 10000u;
        *p++ = (char)('0' + r / 1000); *p++ = (char)('0' + r / 100 % 10); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        p = ps(p, (rs.mode == 0x11) ? "  USB-D" : "  needs USB-D"); *p = 0;
        gfx_text(&S, 40, 2, t, GFX_FONT_S, rs.mode == 0x11 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[12] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
UI void draw(void)
{
    title();
    if (V.half) { gfx_fill(&S, 0, 64, W, S.h - 64, C_BG); for (int i = 0; i < 3; i++) { int k = ln - 3 + i; if (k >= 0) gfx_text(&S, 6, 66 + i * 17, L[k % NL], GFX_FONT_S, C_TXT); } view_present(&V); dirty = 0; return; }
    gfx_fill(&S, 0, 64, W, S.h - 64, C_BG);
    wf_scale(&WF, 20, txhz, C_BG, C_DIM, C_ACC);
    for (int i = 0; i < NL; i++) {
        int k = ln - NL + i; if (k < 0) continue;
        int j = k % NL; const char *l = L[j];
        gfx_text(&S, 6, 66 + i * 17, l, GFX_FONT_S, LT[j] == 2 ? C_TX : LT[j] == 1 ? C_ME : LT[j] == 3 ? C_DX : (LM[j][0] == 'C' && LM[j][1] == 'Q') ? C_CQ : C_TXT);
    }
    int on = A.st != AS_S_IDLE;
    /* buttons 46 / 46 / 36 / 52 px: the two status lines get x 138-418, 35 characters (they were 27, and the strip
       "TX even CQ  CQ window in 0:39" lost its end at the EXIT button; emulator 2026-12-10) */
    gfx_fill(&S, 2, 222, 46, 28, A.cq_on || A.auto_on ? C_ACC : C_BTN); gfx_text(&S, A.c.mode == AS_FULL ? 9 : 17, 228, A.c.mode == AS_FULL ? "AUTO" : "CQ", GFX_FONT_S, A.cq_on || A.auto_on ? C_BG : C_TXT);
    gfx_fill(&S, 50, 222, 46, 28, (on || sending) ? GFX_ARGB(0xff, 0xa0, 0x30, 0x28) : C_BTN); gfx_text(&S, 57, 228, "HALT", GFX_FONT_S, C_TXT);
    gfx_fill(&S, 98, 222, 36, 28, C_BTN); gfx_text(&S, 104, 228, "SET", GFX_FONT_S, C_TXT);
    char t[80], *p = t; const char *m2 = 0;
    if (msg[0]) {                                       /* a message longer than the line (B-ICAT's refusal reasons are
                                                           36-40 characters) goes on in the second line, at a space,
                                                           while autoseq is idle and has not said anything newer    */
        int n = 0; while (msg[n]) n++;
        int j = 0; while (j < 23 && msg_why[j] == A.why[j] && msg_why[j]) j++;   /* autoseq said nothing new since */
        if (n > ST_N && !on && (j == 23 || msg_why[j] == A.why[j])) { int b = ST_N; while (b > 0 && msg[b] != ' ') b--; if (!b) b = ST_N; for (int i = 0; i < b; i++) *p++ = msg[i]; m2 = msg + b; while (*m2 == ' ') m2++; }
        else p = ps(p, msg);
    }
    else if (A.st >= AS_S_CQ && A.st <= AS_S_END && A.tx[0]) { p = ps(p, sending ? "TX " : (A.tx_par ? "odd " : "even ")); p = ps(p, A.tx); }
    else if (A.c.stats && (A.n.tx || A.n.qso)) as_stats(&A, p, ST_N + 1);
    else { p = ps(p, "TX "); p = pu(p, (uint32_t)txhz); p = ps(p, " Hz  touch a call"); }
    if (!A.c.stats || msg[0] || on || !(A.n.tx || A.n.qso)) *p = 0;
    t[ST_N] = 0;
    gfx_px c1 = sending ? C_TX : on ? C_ACC : C_DIM;
    gfx_text(&S, ST_X, 221, t, GFX_FONT_S, c1);
    if (m2) cpy(t, m2, ST_N + 1);
    else if (A.c.strip) { uint32_t ms = 0; ms_of_day(&ms); uint32_t nx = (slot_no + 1u) * SLOT_MS; as_strip(&A, nx > ms ? nx - ms : 0u, (int)((slot_no + 1u) & 1u), t, ST_N + 1); }
    else as_status(&A, t, ST_N + 1);
    gfx_text(&S, ST_X, 236, t, GFX_FONT_S, m2 ? c1 : A.st == AS_S_REST ? C_DX : C_DIM);
    gfx_fill(&S, 424, 222, 52, 28, C_BTN); gfx_text(&S, 434, 228, "EXIT", GFX_FONT_S, C_TXT);
    view_present(&V); dirty = 0;
}
UI void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    wf_init(&WF, &S, 0, 28, W, 34); wf_scale(&WF, 20, 0, C_BG, C_DIM, C_ACC); dirty = 1;
}

static void vf(const char *name, char *out, int max)        /* B-ICAT's @MYCALL / @MYLOC (BICAT.CFG)              */
{
    out[0] = 0; int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, out, (uint32_t)max - 1); icap_close(fd); if (n < 0) n = 0; out[n] = 0;
    for (int i = 0; i < n; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
static void halt(void) { as_halt(&A); abort_req = 1; dirty = 1; }
UI void about(void)
{
    static const char *const T[] = { "FT4: 7.5 s slots. CQ / AUTO, or touch", "a decode to call it. SET: manual, semi,", "full auto, filters, cooldown, rest.",
                                     "Dial: 3.575 7.0475 10.140 14.080 18.104", "21.140 24.919 28.180 50.318 MHz USB-D", "own FT8 / FT4 core (QEX 2020 protocol)" };
    about_show(&S, "FT4", "0.4", "ft4", T, 6); view_to(0);
}
/* one input event (also while transmitting); 1 = redraw */
UI int handle(const struct bicat_input *e)
{
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) { quit = 1; abort_req = 1; return 0; }
    if (e->type == BICAT_IN_WHEEL) { txhz += (int16_t)e->code * 10; if (txhz < 200) txhz = 200; if (txhz > 2900) txhz = 2900; return 1; }
    if (e->type != BICAT_IN_TOUCH_DOWN) return 0;
    if (V.half) { if (e->flags & BICAT_INF_PANEL) view_to(0); return 1; }
    if (!(e->flags & BICAT_INF_GRAB)) return 0;
    int x = e->x, y = e->y - BICAT_SCREEN_Y;
    if (y < 20 && x >= 388 && x < 440) { if (!sending) view_to(1); return 1; }
    if (y < 20 && x >= 246 && x < 380) { if (!sending) bicat_rx_panel(); return 1; }
    if (y < 20) { if (!sending) about(); return 1; }
    if (y < 62) { txhz = x * 3000 / W; if (txhz < 200) txhz = 200; if (txhz > 2900) txhz = 2900; return 1; }   /* waterfall */
    if (y >= 222 && x >= 420) { quit = 1; abort_req = 1; return 0; }
    if (y >= 222 && x < 49) {                                           /* CQ (full auto: START): next slot     */
        if (!me[0] || !grid[0]) { cpy(msg, "set Call sign + Locator in SETTINGS", 48); return 1; }
        as_start(&A); A.tx_par = (uint8_t)((slot_no + 1u) & 1u); msg[0] = 0; return 1;
    }
    if (y >= 222 && x < 97) { halt(); cpy(msg, "halted", 48); return 1; }
    if (y >= 222 && x < 136) { if (!sending) { bicat_app_start("AUTOSET.APP"); quit = 1; } return 1; }   /* SET: FT4.CFG */
    if (y >= 64 && y < 220 && !sending) {                               /* a decode: call that station          */
        int k = ln - NL + (y - 64) / 17; if (k < 0 || k >= ln) return 0;
        int j = k % NL;
        if (LT[j] == 2) return 0;
        if (!me[0] || !grid[0]) { cpy(msg, "set Call sign + Locator in SETTINGS", 48); return 1; }
        A.tx_hz = txhz; if (as_touch(&A, LM[j], LS[j], LH[j], LP[j]) == 0) msg[0] = 0;
        return 1;
    }
    return 0;
}
static int16_t ab[256];                                /* one audio block for every reader (2026-12-09: was one per function) */
static int tx_poll(void)                                 /* between TX writes: keep the audio and the screen alive */
{
    int n, rd = 0; struct bicat_input e;
    while ((n = icap_audio_read(ab, 256)) > 0) if (!V.half) wf_feed(&WF, ab, n);
    while (bicat_input_get(&e)) rd |= handle(&e);
    static uint32_t last; if (rd || icap_ticks() - last >= 300u) { last = icap_ticks(); draw(); }
    return abort_req || icap_should_stop();
}
/* TX audio writer (8 kHz): blocks of 256 samples into tx_write; tx_poll between blocks keeps the screen alive */
static int16_t txb[256]; static int txn, tx_abort;
static void tx_flush(void)
{
    int k = 0;
    while (k < txn && !tx_abort) {
        int w = icap_tx_write(txb + k, txn - k);
        if (w < 0) { tx_abort = 1; break; }
        k += w;
        if (k < txn) { if (tx_poll()) tx_abort = 1; else icap_sleep_ms(10); }
    }
    txn = 0;
}
static void tx_out(int16_t v) { txb[txn++] = v; if (txn == 256) { tx_flush(); if (tx_poll()) tx_abort = 1; } }
static void tx_silence(int ms) { for (int i = 0; i < ms * 8 && !tx_abort; i++) tx_out(0); }
static void transmit(uint32_t slot_start)
{
    uint8_t a77[10]; char txm[40]; cpy(txm, A.tx, 40);
    if (ftx_pack(txm, a77, FTX_RULES_ANY)) { cpy(msg, "cannot encode that message", 48); as_halt(&A); return; }
    ftx_tones(FTX_FT4, a77, TONES);
    struct ftx_synth G; ftx_synth_init(&G, 0, RX.pulse, FTX_FT4, TONES, (float)A.tx_hz, 8000.f);
    uint32_t ms = 0;
    while (ms_of_day(&ms) == 0 && ms < slot_start + 200u && ms >= slot_start) { if (tx_poll()) return; icap_sleep_ms(10); }
    if (ms > slot_start + 500u + AS_FT4_LATE_MS) { as_sent(&A, 0); return; }   /* G48: too late to be decoded: the next slot, no attempt spent */
    abort_req = 0;
    int r = icap_tx_begin();
    if (r < 0) {                                                 /* B-ICAT's reason on screen (and in the log)     */
        int g = as_gate(0); cpy(msg, as_why(g), 48); icap_decode_out(msg); as_sent(&A, 0);
        if (g != 13) { as_halt(&A); cpy(msg_why, A.why, sizeof msg_why); }   /* PTT / CI-V busy: try the next slot */
        return;
    }
    sending = 1; msg[0] = 0; draw();
    txn = 0; tx_abort = 0;
    ms_of_day(&ms);
    int lead = (int)(slot_start + 500u) - (int)ms; if (lead < r) lead = r;       /* first tone 0.5 s into the slot */
    if (lead > 0) tx_silence(lead);
    for (int k = 0; k < G.total && !tx_abort; k++) {
        float e, ph = ftx_synth_next(&G, &e);
        float sn, cs; ftx_sincos_turn(ph, &sn, &cs); tx_out((int16_t)ftx_lrintf(sn * e * 29491.f));
    }
    if (!tx_abort) { tx_silence(40); tx_flush(); }
    icap_tx_end(); sending = 0;
    uint32_t s = slot_start / 1000u; char l[64], *p = l;
    p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); p = p2(p, s % 60u); p = ps(p, " TX   "); p = pu(p, (uint32_t)A.tx_hz); p = ps(p, " ~ ");
    p = ps(p, txm); if (tx_abort) p = ps(p, " [stopped]"); *p = 0;
    add_line(l, txm, (int)(slot_start / SLOT_MS & 1u), 2, 0, A.tx_hz);
    { char g[72], *q = ps(g, "FT4 "); ps(q, l)[0] = 0; icap_decode_out(g); }
    int was = A.logged; as_sent(&A, !tx_abort);
    if (A.logged && !was) { char g[48], *q = ps(g, "FT4 "); *ps(q, A.why) = 0; icap_decode_out(g); }
    else if (!A.logged && A.why[0] == 'l') icap_decode_out(A.why);   /* "log: SD card full ..."                     */
}

static __attribute__((noinline)) int ft4_main(const struct icap_svc *svc)    /* Thumb; app_main below is the ARM entry (app_start.S)  */
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "FT4: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    uint8_t *h = (uint8_t *)icap_heap();                     /* baseband 60 KB + scales 1.9 KB + channel 12 KB of the 76 KB */
    uint32_t bb = (uint32_t)CAP_BB * 2u, sc = (uint32_t)(CAP_BB / FTX_BLK + 1) * 4u, zb = (uint32_t)FTX_NZ * 4u;
    if (!h || icap_heap_size() < bb + sc + zb) { view_close(&V); icap_set_line(0, "FT4: not enough heap"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    FW.z = (int16_t *)h; ftx_rx_init(&RX, FTX_FT4, (int8_t *)(h + zb), (float *)(h + zb + bb), CAP_BB); ftx_hash_clear(&HT);
    bicat_audio_set_rate(8000);
    vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid); grid[6] = 0;
    {   /* autoseq: FT4.CFG, the station table in the heap after the receiver (docs/MEMORY_MOVES.md 2026-12-08) */
        uint32_t used = (zb + bb + sc + 7u) & ~7u, dsz = (uint32_t)sizeof(struct ftx_dec) * 30u;
        if (icap_heap_size() < used + dsz + 256u) { view_close(&V); icap_set_line(0, "FT4: not enough heap"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
        D = (struct ftx_dec *)(h + used); used += (dsz + 7u) & ~7u;          /* the decode results, then the table   */
        uint32_t left = icap_heap_size() - used; if (left > 1024u) left = 1024u;
        char cb[768]; struct as_cfg c; as_cfg_load(&c, "FT4.CFG", cb, sizeof cb);
        as_init(&A, cb, me, grid, "MFSK", "FT4", AS_FT, h + used, left); A.pack_ok = pack_ok;
    }
    view_to(0);
    struct bicat_input e; uint32_t last = 0, cur_start = 0; int armed = 0;
    while (!quit && !icap_should_stop()) {
        uint32_t ms; int n;
        if (ms_of_day(&ms) == 0) {
            uint32_t sn = ms / SLOT_MS;
            if (sn != slot_no) {                                          /* a new slot: decode the last, restart */
                if (armed && RX.n > CAP_BB / 2) { decode_slot(cur_start); dirty = 1; }
                slot_no = sn; cur_start = sn * SLOT_MS; armed = 0;
                A.tx_hz = txhz;
                if (as_want_tx(&A, (int)(sn & 1u))) { transmit(cur_start); dirty = 1; continue; }   /* our slot */
                ftx_rx_reset(&RX); armed = 1;
            }
        }
        while ((n = icap_audio_read(ab, 256)) != 0) {
            if (n < 0) {                                           /* the ring overran (a long decode): silence to now */
                if (n == ICAP_E_OVERRUN && armed && ms_of_day(&ms) == 0 && ms >= cur_start) {
                    static const int16_t zero[160]; uint32_t want = (ms - cur_start) * 8u, have = RX.nout * 2u;
                    while (have < want && RX.n < CAP_BB) { int k = want - have > 160u ? 160 : (int)(want - have); ftx_rx_feed(&RX, zero, k); have += (uint32_t)k; }
                    continue;
                }
                break;
            }
            if (!V.half) wf_feed(&WF, ab, n);
            if (armed) ftx_rx_feed(&RX, ab, n);
        }
        while (bicat_input_get(&e)) if (handle(&e)) dirty = 1;
        if (dirty || icap_ticks() - last >= 500u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(10);
    }
    if (sending) icap_tx_end();
    view_close(&V);
    return 0;
}
ARM_FN int app_main(const struct icap_svc *svc) { return ft4_main(svc); }
