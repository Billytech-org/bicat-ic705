/* Q65 - B-ICAT Q65 app: 15 / 30 / 60 s periods, submodes A / B / C (tone spacing 1, 2, 4 x the baud rate).
 * RX: the own Q65 receiver (apps/common/q65_rx.h: the period as complex baseband in the app heap, sync search on the 22
 * sync symbols, fine time / frequency, 64-tone energies -> Rician likelihoods -> BP over GF(64) for the QRA(15,65) code,
 * CRC-12; decoded signals' tones erased for the next candidates). TX: our 77-bit packer (apps/common/ftx_pack.h, the
 * old app's rules), q65_tones, phase-continuous 65-FSK at 8 kHz, 0.5 s (15 / 30 s) or 1 s (60 s) into the period.
 * CQ, or touch a decode to call that station; the reply sequence runs by itself (grid -> report -> R-report -> RR73 ->
 * 73). MODE steps 15A .. 60C; DEEP searches near the marker, WIDE the whole band the memory holds. The marker (sync
 * tone, TX / RX frequency): touch the waterfall, mouse wheel 10 Hz. Layout: docs/APP_LAYOUT.md (title with frequency
 * and filter, ABOUT, HALF / FULL).
 * 0.3: QSO automation from apps/common/autoseq.h (manual / semi-auto / full auto, filters, cooldown, rest, DX marker,
 * worked-before mark, TX window, one ADIF record per QSO, B-ICAT's refusal reason); SET starts AUTOSET.APP (Q65.CFG).
 * Algorithm sources: WSJT-X 2.6.1 User Guide, sections 8.4 and 17.2.7 (Q65); QEX July/August 2020 (77-bit messages,
 * QSO sequence) - see the headers of q65_codec.h / q65_rx.h / ftx_pack.h.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include "bicat.h"
#include "gfx.h"
#pragma GCC push_options
#pragma GCC target("thumb")                                /* cold: message packing (once per TX / decode), ABOUT + QR */
#include "../common/ftx_pack.h"
#define QR_STACK                                           /* the QR scratch (3.3 KB) on the 20 KB stack, not the bss  */
#include "../common/about.h"
#pragma GCC pop_options
#include "../common/q65_rx.h"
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
#define C_WIN  GFX_ARGB(0xff, 0x40, 0x90, 0xe0)
#define C_DX   GFX_ARGB(0xff, 0xc8, 0xa0, 0xff)
#define UI static __attribute__((target("thumb"), noinline))   /* cold screen code: Thumb-2 (window room for autoseq)  */
#define AS_TAB 1024u                                       /* autoseq's station table: the heap's last 1 KB            */
#define NL 9
static struct view V; static struct gfx_surf S;
static struct q65_rx RX; static struct q65_bp BPW; static struct ftx_hashtab HT; static struct q65_dec D[8];
static struct wf WF;
static char L[NL][64], LM[NL][40]; static uint8_t LP[NL], LT[NL]; static int8_t LS[NL]; static uint16_t LH[NL]; static int ln, dirty = 1, slots, decodes;
static const char *const MODE_NAME[9] = { "15A", "15B", "15C", "30A", "30B", "30C", "60A", "60B", "60C" };
static int mode = 3, wide;                                   /* 30A DEEP                                            */
static struct autoseq A;                                     /* the QSO automation (apps/common/autoseq.h)          */
static int marker = 1000, sending, abort_req, quit;
static char me[12], grid[8], msg[48];
static uint8_t TONES[Q65_NN];
static uint32_t sec_ms, last_sec = 99, slot_no = 0xffffffffu, dl_ms;
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static int period_s(void) { return 15 << (mode / 3); }
static uint32_t period_ms(void) { return (uint32_t)period_s() * 1000u; }
static float spacing(void) { return 8000.f / (float)(1200 << (mode / 3)) * (float)(1 << (mode % 3)); }
static int marker_max(void) { int m = (int)(3500.f - 65.f * spacing()); return m > 2900 ? 2900 : m; }
static void clamp_marker(void) { int mx = marker_max(); if (marker > mx) marker = mx; if (marker < 200) marker = 200; }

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
static char *hms(char *p, uint32_t ms) { uint32_t s = ms / 1000u; p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); return p2(p, s % 60u); }
static int dec_poll(void) { uint32_t ms; if (icap_should_stop() || quit) return 1; return ms_of_day(&ms) == 0 && ms >= dl_ms && ms - dl_ms < 3600000u; }
ARM_FN static void decode_slot(uint32_t slot_start_ms)
{
    int par = (int)(slot_start_ms / period_ms() & 1u);
    dl_ms = slot_start_ms + period_ms() + 400u;                   /* stop trying candidates 0.4 s into the next period */
    uint32_t t0 = 0; ms_of_day(&t0);
    int nd = q65_decode(&RX, &BPW, D, 8, &HT, dec_poll);
#ifdef Q65_DIAG
    { uint32_t t1 = 0; ms_of_day(&t1); char *p = ps(msg, "c"); p = pu(p, (uint32_t)q65_stat_nc); p = ps(p, " t"); p = pu(p, (uint32_t)q65_stat_tries);
      p = ps(p, q65_stat_stop ? " STOP " : " "); p = pu(p, t1 - t0); p = ps(p, "ms n"); p = pu(p, (uint32_t)RX.n); *p = 0; }
#else
    (void)t0;
#endif
    for (int i = 0; i < nd; i++) {
        const char *t = D[i].msg;
        int snr = ftx_lrintf(D[i].snr), dt10 = ftx_lrintf(D[i].dt * 10.f);
        char l[64], *p = hms(l, slot_start_ms); *p++ = ' ';
        if (snr < 0) { *p++ = '-'; snr = -snr; } p = pu(p, (uint32_t)snr); *p++ = ' ';
        if (dt10 < 0) { *p++ = '-'; dt10 = -dt10; }
        p = pu(p, (uint32_t)dt10 / 10u); *p++ = '.'; *p++ = (char)('0' + dt10 % 10); *p++ = ' ';
        p = pu(p, (uint32_t)ftx_lrintf(D[i].freq)); p = ps(p, " : "); p = ps(p, t); *p = 0;
        { char g[72], *q = ps(g, "Q65 "); ps(q, l)[0] = 0; icap_decode_out(g); }   /* B-ICAT daily log */
        char mk[24]; as_mark(&A, t, mk, sizeof mk); { int k = 0; while (l[k]) k++; cpy(l + k, mk, 64 - k); }
        int tome = me[0] != 0, j = 0; for (; tome && me[j]; j++) if (t[j] != me[j]) tome = 0;
        if (tome && t[j] != ' ') tome = 0;
        int sn = ftx_lrintf(D[i].snr), hz = ftx_lrintf(D[i].freq);
        add_line(l, t, par, tome ? 1 : (mk[0] == ' ' && mk[1] == 'D') ? 3 : 0, sn, hz); decodes++;
        as_rx(&A, t, sn, hz, par);
    }
    as_slot_end(&A);
    slots++; dirty = 1;
}
UI void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "Q65", GFX_FONT_S, C_ACC);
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
UI void button(int x, int w, const char *t, gfx_px bg, gfx_px fg)
{
    gfx_fill(&S, x, 222, w, 28, bg); gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, 228, t, GFX_FONT_S, fg);
}
UI void draw(void)
{
    title();
    if (V.half) { gfx_fill(&S, 0, 64, W, S.h - 64, C_BG); for (int i = 0; i < 3; i++) { int k = ln - 3 + i; if (k >= 0) gfx_text(&S, 6, 66 + i * 17, L[k % NL], GFX_FONT_S, C_TXT); } view_present(&V); dirty = 0; return; }
    gfx_fill(&S, 0, 60, W, S.h - 60, C_BG);
    wf_scale(&WF, 20, (float)marker, C_BG, C_DIM, C_ACC);
    { float lo, hi; q65_window(&RX, &lo, &hi); int x0 = wf_x(&WF, lo), x1 = wf_x(&WF, hi); if (x1 > W - 1) x1 = W - 1; if (x0 < 0) x0 = 0;
      gfx_vline(&S, x0, 60, 2, C_WIN); gfx_vline(&S, x1, 60, 2, C_WIN); gfx_hline(&S, x0, 62, x1 - x0 + 1, C_WIN); }   /* search window */
    for (int i = 0; i < NL; i++) {
        int k = ln - NL + i; if (k < 0) continue;
        int j = k % NL; const char *l = L[j];
        gfx_text(&S, 6, 66 + i * 17, l, GFX_FONT_S, LT[j] == 2 ? C_TX : LT[j] == 1 ? C_ME : LT[j] == 3 ? C_DX : (LM[j][0] == 'C' && LM[j][1] == 'Q') ? C_CQ : C_TXT);
    }
    int on = A.st != AS_S_IDLE, lock = on || sending, go = A.cq_on || A.auto_on;
    button(2, 50, A.c.mode == AS_FULL ? "AUTO" : "CQ", go ? C_ACC : C_BTN, go ? C_BG : C_TXT);
    button(54, 50, "HALT", lock ? GFX_ARGB(0xff, 0xa0, 0x30, 0x28) : C_BTN, C_TXT);
    button(106, 46, MODE_NAME[mode], C_BTN, lock ? C_DIM : C_TXT);
    button(154, 50, wide ? "WIDE" : "DEEP", C_BTN, lock ? C_DIM : C_TXT);
    button(206, 38, "SET", C_BTN, sending ? C_DIM : C_TXT);
    char t[64], *p = t;
    if (msg[0]) p = ps(p, msg);
    else if (A.st >= AS_S_CQ && A.st <= AS_S_END && A.tx[0]) { p = ps(p, sending ? "TX " : (A.tx_par ? "odd " : "even ")); p = ps(p, A.tx); }
    else if (A.c.stats && (A.n.tx || A.n.qso)) { as_stats(&A, p, 19); p += 0; }
    else { p = ps(p, "marker "); p = pu(p, (uint32_t)marker); p = ps(p, " Hz"); }
    if (!(A.c.stats && (A.n.tx || A.n.qso)) || msg[0] || on) *p = 0;
    t[18] = 0;
    gfx_text(&S, 248, 221, t, GFX_FONT_S, sending ? C_TX : on ? C_ACC : C_DIM);
    if (A.c.strip) { uint32_t ms = 0; ms_of_day(&ms); uint32_t nx = (slot_no + 1u) * period_ms(); as_strip(&A, nx > ms ? nx - ms : 0u, (int)((slot_no + 1u) & 1u), t, 19); }
    else as_status(&A, t, 18);
    gfx_text(&S, 248, 236, t, GFX_FONT_S, A.st == AS_S_REST ? C_DX : C_DIM);
    button(400, 78, "EXIT", C_BTN, C_TXT);
    view_present(&V); dirty = 0;
}
UI void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    wf_init(&WF, &S, 0, 28, W, 32); wf_scale(&WF, 20, 0, C_BG, C_DIM, C_ACC); dirty = 1;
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
    static const char *const T[] = { "Q65: EME, scatter, weak VHF.", "MODE: 15/30/60 s, submode A/B/C.", "CQ / AUTO, or touch a decode. SET:",
                                     "manual/semi/full auto, filters, rest.", "Waterfall: marker. DEEP / WIDE search.", "Own QRA(15,65) decoder, GF(64) BP." };
    about_show(&S, "Q65", "0.3", "q65", T, 6); view_to(0);
}
static int setup_rx(void)                                    /* the heap minus autoseq's last 1 KB (MEMORY_MOVES)   */
{
    clamp_marker();
    return q65_rx_setup(&RX, mode / 3, mode % 3, wide, (float)marker, icap_heap(), icap_heap_size() - AS_TAB);
}
/* MODE (q65mode=), DEEP / WIDE (wide=) and the marker (marker=) in Q65.CFG: SET goes through AUTOSET.APP, which
 * restarts this app, and it came back on 30A (emulator 2026-12-10). Read at the start; written at SET and EXIT when
 * changed (as_cfg_put keeps every other line; a refused write just keeps the old values) */
static int sv_mode = -1, sv_wide, sv_marker;
UI void view_load(const char *t)
{
    char v[8];
    if (as_cfg_get(t, "q65mode", v, sizeof v)) { int m = as__atoi(v); if (m >= 0 && m <= 8) mode = m; }
    if (as_cfg_get(t, "wide", v, sizeof v)) wide = as__atoi(v) ? 1 : 0;
    if (as_cfg_get(t, "marker", v, sizeof v)) { marker = as__atoi(v); clamp_marker(); }
    sv_mode = mode; sv_wide = wide; sv_marker = marker;
}
UI void view_save(void)
{
    if (mode == sv_mode && wide == sv_wide && marker == sv_marker) return;
    char t[768], v[8]; struct as_cfg c; as_cfg_load(&c, "Q65.CFG", t, sizeof t);
    *as__pu(v, (uint32_t)mode) = 0; as_cfg_put(t, sizeof t, "q65mode", v);
    *as__pu(v, (uint32_t)wide) = 0; as_cfg_put(t, sizeof t, "wide", v);
    *as__pu(v, (uint32_t)marker) = 0; as_cfg_put(t, sizeof t, "marker", v);
    if (as_cfg_write("Q65.CFG", t) == 0) { sv_mode = mode; sv_wide = wide; sv_marker = marker; }
}
/* one input event (also while transmitting); 1 = redraw */
UI int handle(const struct bicat_input *e)
{
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) { quit = 1; abort_req = 1; return 0; }
    if (e->type == BICAT_IN_WHEEL) { if (!sending) { marker += (int16_t)e->code * 10; clamp_marker(); } return 1; }
    if (e->type != BICAT_IN_TOUCH_DOWN) return 0;
    if (V.half) { if (e->flags & BICAT_INF_PANEL) view_to(0); return 1; }
    if (!(e->flags & BICAT_INF_GRAB)) return 0;
    int x = e->x, y = e->y - BICAT_SCREEN_Y;
    if (y < 20 && x >= 388 && x < 440) { if (!sending) view_to(1); return 1; }
    if (y < 20 && x >= 246 && x < 380) { if (!sending) bicat_rx_panel(); return 1; }
    if (y < 20) { if (!sending) about(); return 1; }
    if (y < 64) { if (!sending) { marker = x * 3000 / W; clamp_marker(); } return 1; }   /* waterfall: the marker */
    if (y >= 222 && x >= 400) { quit = 1; abort_req = 1; return 0; }
    int lock = A.st != AS_S_IDLE || sending;
    if (y >= 222 && x < 52) {                                           /* CQ (full auto: START): next period    */
        if (!me[0] || !grid[0]) { cpy(msg, "set Call + Locator", 48); return 1; }
        as_start(&A); A.tx_par = (uint8_t)((slot_no + 1u) & 1u); msg[0] = 0; return 1;
    }
    if (y >= 222 && x < 104) { halt(); cpy(msg, "halted", 48); return 1; }
    if (y >= 222 && x < 152) { if (!lock) { mode = (mode + 1) % 9; clamp_marker(); msg[0] = 0; } return 1; }
    if (y >= 222 && x < 204) { if (!lock) { wide ^= 1; msg[0] = 0; } return 1; }
    if (y >= 222 && x < 246) { if (!sending) { view_save(); bicat_app_start("AUTOSET.APP"); quit = 1; } return 1; }   /* SET: Q65.CFG */
    if (y >= 64 && y < 220 && !sending) {                               /* a decode: call that station          */
        int k = ln - NL + (y - 64) / 17; if (k < 0 || k >= ln) return 0;
        int j = k % NL;
        if (LT[j] == 2) return 0;
        if (!me[0] || !grid[0]) { cpy(msg, "set Call + Locator", 48); return 1; }
        A.tx_hz = marker; if (as_touch(&A, LM[j], LS[j], LH[j], LP[j]) == 0) msg[0] = 0;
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
    if (ftx_pack(txm, a77, FTX_RULES_ANY)) { cpy(msg, "cannot encode that", 48); as_halt(&A); return; }
    q65_tones(a77, TONES);
    uint32_t ms = 0, t0 = mode / 3 == 2 ? 1000u : 500u;
    while (ms_of_day(&ms) == 0 && ms < slot_start + 200u && ms >= slot_start) { if (tx_poll()) return; icap_sleep_ms(10); }
    abort_req = 0;
    int r = icap_tx_begin();
    if (r < 0) {                                                 /* B-ICAT's reason on screen (and in the log)     */
        int g = as_gate(0); cpy(msg, as_why(g), 48); icap_decode_out(msg); as_sent(&A, 0);
        if (g != 13) as_halt(&A);                                /* PTT / CI-V busy: try the next period           */
        return;
    }
    sending = 1; msg[0] = 0; draw();
    txn = 0; tx_abort = 0;
    ms_of_day(&ms);
    int lead = (int)(slot_start + t0) - (int)ms; if (lead < r) lead = r;   /* first tone 0.5 s / 1 s into the period */
    if (lead > 0) tx_silence(lead);
    /* phase-continuous 65-FSK: tone k at marker + k spacing, 2.5 ms ramps at both ends */
    const int sps = 1200 << (mode / 3), total = Q65_NN * sps;
    const float sp = spacing(), f0 = (float)marker;          /* the marker is the TX frequency (autoseq's window) */
    float ph = 0.f;
    for (int i = 0; i < total && !tx_abort; i++) {
        ph += (f0 + (float)TONES[i / sps] * sp) * (1.f / 8000.f); ph -= (float)(int)ph;
        float env = i < 20 ? (float)i / 20.f : i > total - 20 ? (float)(total - i) / 20.f : 1.f;
        float sn, cs; ftx_sincos_turn(ph, &sn, &cs); tx_out((int16_t)ftx_lrintf(sn * env * 29491.f));
    }
    if (!tx_abort) { tx_silence(40); tx_flush(); }
    icap_tx_end(); sending = 0;
    char l[64], *p = hms(l, slot_start);
    p = ps(p, " TX "); p = pu(p, (uint32_t)marker); p = ps(p, " : ");
    p = ps(p, txm); if (tx_abort) p = ps(p, " [stopped]"); *p = 0;
    add_line(l, txm, (int)(slot_start / period_ms() & 1u), 2, 0, marker);
    { char g[72], *q = ps(g, "Q65 "); ps(q, l)[0] = 0; icap_decode_out(g); }
    int was = A.logged; as_sent(&A, !tx_abort);
    if (A.logged && !was) { char g[48], *q = ps(g, "Q65 "); *ps(q, A.why) = 0; icap_decode_out(g); }
    else if (!A.logged && A.why[0] == 'l') icap_decode_out(A.why);   /* "log: SD card full ..."                     */
}

static __attribute__((noinline)) int q65_main(const struct icap_svc *svc)    /* Thumb; app_main below is the ARM entry (app_start.S)  */
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "Q65: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    q65_init(); ftx_hash_clear(&HT);
    {   char cb[768]; struct as_cfg c; as_cfg_load(&c, "Q65.CFG", cb, sizeof cb); view_load(cb); }   /* before the receiver */
    if (!icap_heap() || setup_rx()) { view_close(&V); icap_set_line(0, "Q65: not enough heap"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    bicat_audio_set_rate(8000);
    vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid); grid[6] = 0;
    {   char cb[768]; struct as_cfg c; as_cfg_load(&c, "Q65.CFG", cb, sizeof cb);
        as_init(&A, cb, me, grid, "MFSK", "Q65", AS_Q65, (uint8_t *)icap_heap() + icap_heap_size() - AS_TAB, AS_TAB); A.pack_ok = pack_ok; }
    view_to(0);
    struct bicat_input e; uint32_t last = 0, cur_start = 0; int armed = 0, cur_mode = mode;
    while (!quit && !icap_should_stop()) {
        uint32_t ms; int n;
        if (ms_of_day(&ms) == 0) {
            uint32_t sn = ms / period_ms();
            if (sn != slot_no || mode != cur_mode) {                     /* a new period (or MODE): restart       */
                int fresh = slot_no != 0xffffffffu && mode == cur_mode;   /* joined at its start                   */
                slot_no = sn; cur_start = sn * period_ms(); armed = 0; cur_mode = mode;
                if (setup_rx()) { cpy(msg, "not enough heap", 48); }
                else if (fresh && (A.tx_hz = marker, as_want_tx(&A, (int)(sn & 1u)))) {   /* our period                   */
                    int mk = marker; marker = A.tx_hz; clamp_marker(); transmit(cur_start); marker = mk; dirty = 1; continue; }
                else if (fresh) {                                 /* the ring's backlog is the last period's     */
                    int k; while ((k = icap_audio_read(ab, 256)) > 0) if (!V.half) wf_feed(&WF, ab, k);
                    q65_rx_reset(&RX); armed = 1;
                }
                dirty = 1;
            }
            /* decode as soon as the last possible symbol is in (14.5 / 28 / 54 s into the period) */
            if (armed && ((float)(ms - cur_start) >= RX.c.tcap * 1000.f || RX.n >= RX.cap)) {
                armed = 0;
                if (RX.n > RX.cap / 2) { draw(); decode_slot(cur_start); }
            }
        }
        while ((n = icap_audio_read(ab, 256)) != 0) {
            if (n < 0) break;
            if (!V.half) wf_feed(&WF, ab, n);
            if (armed) q65_rx_feed(&RX, ab, n);
        }
        /* keep the capture on the radio clock: B-ICAT drops the oldest samples silently when the app falls behind (a
         * long decode or TX), and the period may start late; a gap of more than 250 ms becomes silence */
        if (armed && ms_of_day(&ms) == 0 && ms >= cur_start) {
            static const int16_t zero[160]; uint32_t want = (ms - cur_start) * 8u;
            if (RX.hin + 2000u < want) {
                want -= 800u;                                       /* ~100 ms of audio is still on its way       */
                while (RX.hin < want && RX.n < RX.cap) { int k = want - RX.hin > 160u ? 160 : (int)(want - RX.hin); q65_rx_feed(&RX, zero, k); }
            }
        }
        while (bicat_input_get(&e)) if (handle(&e)) dirty = 1;
        if (dirty || icap_ticks() - last >= 500u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(10);
    }
    if (sending) icap_tx_end();
    view_save();
    view_close(&V);
    return 0;
}
ARM_FN int app_main(const struct icap_svc *svc) { return q65_main(svc); }
