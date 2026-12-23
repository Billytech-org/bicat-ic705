/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the own JS8 core (apps/common/js8_proto.h, js8_rx.h: JS8Call User Guide for speeds, commands,
 * groups and message forms; QEX July/August 2020 for the shared FT8-family structure; the rest measured from golden
 * vectors and received traffic, docs/rewrite/js8.md); app layout as docs/APP_LAYOUT.md and the FT4 app.
 *
 * JS8 - B-ICAT JS8 (JS8Call-compatible) keyboard chat. Normal 15 s / Fast 10 s / Turbo 6 s slots (MODE).
 * RX: each slot's audio as 8-bit complex baseband in the app heap (Normal 71 KB), decoded at the slot end: candidates,
 * Costas sync, LDPC (174,87) BP + OSD, CRC-12. Frames are joined into lines by signal (within 10 Hz); "#" ends a
 * message; lines with our call red, our own transmissions yellow.
 * TX: CQ (our call + locator, "CQ CQ"); MSG opens the keyboard: "CALL text" (or "@ALLCALL text") = a directed frame and
 * the text in Huffman data frames, one frame per slot. Touch the waterfall (or mouse wheel) for the TX frequency;
 * HALT empties the queue. The first tone starts 0.5 / 0.2 / 0.1 s into the slot; B-ICAT's TX rules apply (tx=1).
 * 0.3: directed-call automation from apps/common/autoseq.h (docs/AUTOSEQ.md: manual / semi / full auto, filters,
 * cooldown, rest, DX / worked marks, TX window, one ADIF record per QSO, B-ICAT's refusal reason). A JS8 QSO here:
 * CQ heartbeat <- "DX SNR -nn" (call with a report) <- "SNR -nn" back -> "DX 73" (logged when it went out).
 * SET opens the SETTINGS page: the decoder (Sensitive = this app / Compressed text = JS8C.APP, JS8 0.1 with JS8.DIC,
 * switched through B-ICAT's app start, kept in JS8.CFG dec=) and AUTO SEQUENCE (AUTOSET.APP, JS8.CFG). */
#include "bicat.h"
#include "gfx.h"
#pragma GCC push_options
#pragma GCC target("thumb")                                /* cold: ABOUT + QR, the on-screen keyboard (window room)   */
#define QR_STACK                                           /* the QR scratch (3.3 KB) on the 20 KB stack, not the bss  */
#include "../common/about.h"
#include "../common/osk.h"
#include "../common/js8_proto.h"                           /* message packing / text (once per frame, not per sample)  */
#pragma GCC pop_options
#include "../common/js8_rx.h"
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
#define C_ME   GFX_ARGB(0xff, 0xff, 0x60, 0x50)
#define C_TX   GFX_ARGB(0xff, 0xff, 0xd0, 0x40)
#define C_RED  GFX_ARGB(0xff, 0xa0, 0x30, 0x28)
#define C_DX   GFX_ARGB(0xff, 0xc8, 0xa0, 0xff)
#define C_SEL  GFX_ARGB(0xff, 0x28, 0x3c, 0x58)
#define UI static __attribute__((target("thumb"), noinline))   /* cold screen code: Thumb-2                            */
#define NB 6                                           /* buttons: CQ MSG HALT MODE SET EXIT (80 px each)        */
#define NL 16                                          /* lines kept                                             */
#define LLEN 160
#define VIS 8                                          /* lines shown                                            */
#define CH 59                                          /* characters per screen line                             */
#define KBD_Y 88
#define KBD_H 130
#define MAXF 24                                        /* frames of one message                                  */

static struct view V; static struct gfx_surf S; static struct wf WF;
static struct js8_rx RX; static struct js8_work JW; static int8_t ZB[2 * JS8_NZ]; static struct js8_dec D[24];
static char L[NL][LLEN]; static float LF[NL]; static uint8_t LT[NL], LOPEN[NL]; static int8_t LS[NL]; static int ln, dirty = 1;
static int speed = JS8_NORMAL, txhz = 1500, sending, abort_req, quit, kbd;
static char me[12], grid[8], msg[48], ed[128]; static int edn;
static struct js8_frame TXF[MAXF]; static int txn, txi;
static uint32_t sec_ms, last_sec = 99, slot_no = 0xffffffffu;
static int slots, decodes;
static struct autoseq A;                               /* directed-call automation (apps/common/autoseq.h)         */
static char cfgt[768];                                 /* JS8.CFG text (dec= and autoseq's keys)                    */
static int js8c;                                       /* JS8C.APP on the card (original line add-on)               */

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static void cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int has_word(const char *s, const char *w)        /* w as a word (or before ':') in s                       */
{
    int n = slen(w); if (!n) return 0;
    for (const char *p = s; *p; p++) {
        if (p != s && p[-1] != ' ') continue;
        int i = 0; while (i < n && p[i] == w[i]) i++;
        if (i == n && (p[n] == 0 || p[n] == ' ' || p[n] == ':' || p[n] == '>')) return 1;
    }
    return 0;
}
static uint32_t slot_ms(void) { return JS8_SPEED[speed].period_ms; }
static int ms_of_day(uint32_t *ms)
{
    struct icap_time t; if (icap_clock_now(&t)) return -1;
    if (t.sec != last_sec) { last_sec = t.sec; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = ((uint32_t)t.hour * 3600u + t.min * 60u + t.sec) * 1000u + fr;
    return 0;
}
static char *hhmmss(char *p, uint32_t ms) { uint32_t s = ms / 1000u; p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); return p2(p, s % 60u); }

/* ---------------------------------------------------------------- lines: frames joined by signal */
static int line_new(uint32_t t_ms, float hz, int type)
{
    int k = ln % NL; char *p = hhmmss(L[k], t_ms); *p++ = ' '; *p = 0;
    LF[k] = hz; LT[k] = (uint8_t)type; LOPEN[k] = 1; ln++; return k;
}
static void line_add(int k, const char *txt, int last)
{
    int n = slen(L[k]);
    for (const char *s = txt; *s && n < LLEN - 3; s++) L[k][n++] = *s;
    if (last && n < LLEN - 2) { if (n && L[k][n - 1] != ' ') L[k][n++] = ' '; L[k][n++] = '#'; LOPEN[k] = 0; }
    L[k][n] = 0;
    if (me[0] && has_word(L[k], me) && LT[k] == 0) LT[k] = 1;
    dirty = 1;
}
/* a finished received line "HHMMSS FROM: TO ..." -> autoseq in the FT form (docs/AUTOSEQ.md, JS8):
 *   FROM: @ALLCALL CQ .. GRID  -> CQ FROM GRID        FROM: ME SNR -12 -> ME FROM -12 (or R-12 when we called FROM)
 *   FROM: ME .. 73             -> ME FROM 73           FROM: ME GRID G  -> ME FROM G (a call) */
static void as_line(int k, int snr, int hz, int par)
{
    char w[8][14]; int n = 0; const char *m = L[k] + 7;
    while (*m && n < 8) { while (*m == ' ') m++; if (!*m || *m == '#') break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    if (n < 2) return;
    int c = 0; while (w[0][c] && w[0][c] != ':') c++;
    if (w[0][c] != ':') return;
    w[0][c] = 0;
    char ft[48], *p = ft;
    if (w[1][0] == '@') {
        int cq = 0; for (int i = 2; i < n; i++) if (w[i][0] == 'C' && w[i][1] == 'Q') cq = 1;
        if (!cq) return;
        p = ps(p, "CQ "); p = ps(p, w[0]); if (as__isgrid(w[n - 1])) { *p++ = ' '; ps(p, w[n - 1]); }
    } else if (me[0] && as__eq(w[1], me) && n >= 3) {
        p = ps(p, me); *p++ = ' '; p = ps(p, w[0]); *p++ = ' ';
        if (as__eq(w[2], "SNR") && n >= 4) { if (A.st == AS_S_CALL && as__eq(A.q.dx, w[0])) *p++ = 'R'; ps(p, w[3]); }
        else if (as__eq(w[n - 1], "73") || as__eq(w[2], "73")) ps(p, "73");
        else if (as__eq(w[2], "GRID") && n >= 4 && as__isgrid(w[3])) ps(p, w[3]);
        else return;
    } else { if (A.st >= AS_S_CALL && A.st <= AS_S_END && as__eq(w[0], A.q.dx)) A.prog |= 2; return; }
    as_rx(&A, ft, snr, hz, par);
}
/* a frame of a signal at hz: continue its open line (within 10 Hz), else start one; returns the line */
static int frame_line(uint32_t t_ms, float hz, const char *txt, int ftype, int kind, int own)
{
    int k = -1;
    if (!(ftype & JS8_T_FIRST) || kind == JS8_K_DATA)
        for (int i = ln - 1; i >= 0 && i >= ln - NL; i--) { int j = i % NL; if (LOPEN[j] && (LT[j] == 2) == own && LF[j] - hz < 10.f && hz - LF[j] < 10.f) { k = j; break; } }
    if (k < 0) {
        for (int i = ln - 1; i >= 0 && i >= ln - NL; i--) { int j = i % NL; if (LOPEN[j] && LF[j] - hz < 10.f && hz - LF[j] < 10.f && (LT[j] == 2) == own) LOPEN[j] = 0; }
        k = line_new(t_ms, hz, own ? 2 : 0);
    }
    line_add(k, txt, ftype & JS8_T_LAST);
    return k;
}

/* ---------------------------------------------------------------- decoding */
static int dec_poll(void *a) { (void)a; return icap_should_stop(); }
ARM_FN static void decode_slot(uint32_t start_ms)
{
    JW.poll = dec_poll; JW.poll_arg = 0;
    int nd = js8_decode(&RX, &JW, D, 24, 300.f, 2700.f);
    int par = (int)(start_ms / slot_ms() & 1u);
    for (int i = 0; i < nd; i++) {
        int k = frame_line(start_ms, D[i].freq, D[i].msg, D[i].type, D[i].kind, 0);
        if (D[i].type & JS8_T_LAST) {
            LS[k] = (int8_t)ftx_lrintf(D[i].snr); as_line(k, LS[k], ftx_lrintf(D[i].freq), par);
            char mk[24], t[48], *q = t; const char *x = L[k] + 7;    /* DX / worked marks: from the line's CQ form      */
            int c = 0; while (x[c] && x[c] != ':') c++;
            if (x[c] == ':' && c < 12) { q = ps(q, "CQ "); for (int j = 0; j < c; j++) *q++ = x[j]; *q = 0;
                int e = slen(x); while (e > 0 && (x[e - 1] == ' ' || x[e - 1] == '#')) e--; int b = e; while (b > 0 && x[b - 1] != ' ') b--;
                if (e - b == 4) { *q++ = ' '; for (int j = b; j < e; j++) *q++ = x[j]; *q = 0; }
                as_mark(&A, t, mk, sizeof mk);
                if (mk[0]) { int n = slen(L[k]); for (int j = 0; mk[j] && n < LLEN - 1; j++) L[k][n++] = mk[j]; L[k][n] = 0; if (mk[1] == 'D' && LT[k] == 0) LT[k] = 3; } }
        }
        char g[112], *p = ps(g, "JS8 "); p = hhmmss(p, start_ms); *p++ = ' ';
        p = pu(p, (uint32_t)ftx_lrintf(D[i].freq)); *p++ = ' '; *p++ = (char)JS8_SPEED[speed].letter; *p++ = ' ';
        p = ps(p, D[i].msg); if (D[i].type & JS8_T_LAST) p = ps(p, " #");
        icap_decode_out(g); decodes++;
    }
    as_slot_end(&A);
    slots++; dirty = 1;
}

/* ---------------------------------------------------------------- screen */
UI void title(void)
{
    struct icap_radio rs; char t[64], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "JS8", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        uint32_t k = rs.freq_hz / 100u; p = pu(p, k / 10000u); *p++ = '.'; uint32_t r = k % 10000u;
        *p++ = (char)('0' + r / 1000); *p++ = (char)('0' + r / 100 % 10); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10);
        p = ps(p, (rs.mode == 0x11) ? "  USB-D" : "  needs USB-D");
        gfx_text(&S, 40, 2, t, GFX_FONT_S, rs.mode == 0x11 ? C_TXT : C_ACC);
    }
    { char f[32]; radio_filter(f); f[12] = 0; gfx_text(&S, 250, 2, f, GFX_FONT_S, C_DIM); }
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void show_line(int y, int k)
{
    const char *l = L[k]; int n = slen(l);
    if (n > CH) l += n - CH;                                /* long lines: their newest part                       */
    gfx_text(&S, 6, y, l, GFX_FONT_S, LT[k] == 2 ? C_TX : LT[k] == 1 ? C_ME : LT[k] == 3 ? C_DX : C_TXT);
}
UI void button(int i, const char *t, gfx_px c)
{
    int x = i * (W / NB);
    gfx_fill(&S, x + 2, 222, W / NB - 4, 28, c);
    gfx_text(&S, x + W / NB / 2 - gfx_text_w(t, GFX_FONT_S) / 2, 228, t, GFX_FONT_S, C_TXT);
}
UI void draw(void)
{
    title();
    if (V.half) {
        gfx_fill(&S, 0, 20, W, S.h - 20, C_BG);
        for (int i = 0; i < 5; i++) { int k = ln - 5 + i; if (k >= 0) show_line(22 + i * 19, k % NL); }
        view_present(&V); dirty = 0; return;
    }
    wf_scale(&WF, 20, (float)txhz, C_BG, C_DIM, C_ACC);
    gfx_fill(&S, 0, 64, W, 156, C_BG);
    if (kbd) {
        char t[80], *p = ps(t, "> "); int off = edn > 52 ? edn - 52 : 0; p = ps(p, ed + off); *p++ = '_'; *p = 0;
        gfx_text(&S, 6, 67, t, GFX_FONT_S, C_ACC);           /* the message being typed: CALL text                 */
        osk_draw(&S, 0, KBD_Y, W, KBD_H);
    } else {
        for (int i = 0; i < VIS; i++) { int k = ln - VIS + i; if (k >= 0) show_line(66 + i * 17, k % NL); }
        char t[64], *p = t;
        p = ps(p, JS8_SPEED[speed].name); p = ps(p, "  TX "); p = pu(p, (uint32_t)txhz); p = ps(p, " Hz");
        if (msg[0]) { p = ps(p, "  "); p = ps(p, msg); }
        else if (txn > txi) { p = ps(p, sending ? "  sending " : "  queued "); p = pu(p, (uint32_t)(txn - txi)); p = ps(p, txn - txi > 1 ? " frames" : " frame"); }
        else if (A.c.strip) { uint32_t ms = 0; ms_of_day(&ms); uint32_t nx = (slot_no + 1u) * slot_ms(); p = ps(p, "  "); as_strip(&A, nx > ms ? nx - ms : 0u, (int)((slot_no + 1u) & 1u), p, CH - (int)(p - t)); }
        else { p = ps(p, "  "); as_status(&A, p, CH - (int)(p - t)); }
        if (A.c.stats && A.st == AS_S_IDLE && !msg[0] && (A.n.tx || A.n.qso)) { p = ps(t, "  "); as_stats(&A, p, CH - 2); }
        t[CH] = 0;
        gfx_text(&S, 6, 203, t, GFX_FONT_S, sending ? C_TX : msg[0] ? C_ACC : A.st == AS_S_REST ? C_DX : C_DIM);
    }
    int go = A.cq_on || A.auto_on;
    button(0, A.c.mode == AS_FULL ? "AUTO" : "CQ", go ? C_ACC : C_BTN); button(1, "MSG", kbd ? C_ACC : C_BTN);
    button(2, "HALT", (txn > txi || sending || A.st != AS_S_IDLE) ? C_RED : C_BTN);
    button(3, "MODE", C_BTN); button(4, "SET", C_BTN); button(5, "EXIT", C_BTN);
    view_present(&V); dirty = 0;
}
UI void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    wf_init(&WF, &S, 0, 28, W, 34); dirty = 1;
}
static void vf(const char *name, char *out, int max)
{
    out[0] = 0; int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, out, (uint32_t)max - 1); icap_close(fd); if (n < 0) n = 0; out[n] = 0;
    for (int i = 0; i < n; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
UI void about(void)
{
    static const char *const T[] = { "JS8Call-compatible keyboard chat:", "Normal 15 s, Fast 10, Turbo 6 (MODE)",
                                     "CQ / AUTO; MSG: CALL text. SET: decoder,", "auto sequence. Dial 3.578 7.078 10.130",
                                     "14.078 18.104 21.078 28.078 MHz USB-D", "own JS8 core (see the manual)" };
    about_show(&S, "JS8", "0.3", "js8", T, 6); view_to(0);
}

/* ---------------------------------------------------------------- SETTINGS: the decoder and the auto sequence */
static int cfg_dec(void) { char v[4]; return as_cfg_get(cfgt, "dec", v, sizeof v) && v[0] == '1'; }
static int save_dec(int d)                              /* JS8.CFG dec=0/1, other lines kept                         */
{
    int fd = icap_open("JS8.CFG", ICAP_O_READ), n = 0;
    if (fd >= 0) { n = icap_read(fd, cfgt, sizeof cfgt - 1); icap_close(fd); }
    if (n < 0) n = 0;
    cfgt[n] = 0;
    as_cfg_put(cfgt, sizeof cfgt, "dec", d ? "1" : "0");
    return as_cfg_write("JS8.CFG", cfgt);
}
/* MODE (speed=) and the TX frequency (txhz=) in JS8.CFG: SET > AUTO SEQUENCE runs AUTOSET.APP, which restarts this
 * app, and it came back on NORMAL / 1500 Hz (the same loss as Q65's, emulator 2026-12-10). Written when changed */
static int sv_speed = JS8_NORMAL, sv_txhz = 1500;
static void view_save(void)
{
    if (speed == sv_speed && txhz == sv_txhz) return;
    int fd = icap_open("JS8.CFG", ICAP_O_READ), n = 0; char v[8];
    if (fd >= 0) { n = icap_read(fd, cfgt, sizeof cfgt - 1); icap_close(fd); }
    cfgt[n < 0 ? 0 : n] = 0;
    *as__pu(v, (uint32_t)speed) = 0; as_cfg_put(cfgt, sizeof cfgt, "speed", v);
    *as__pu(v, (uint32_t)txhz) = 0; as_cfg_put(cfgt, sizeof cfgt, "txhz", v);
    if (as_cfg_write("JS8.CFG", cfgt) == 0) { sv_speed = speed; sv_txhz = txhz; }
}
UI void set_draw(const char *note)
{
    static const char *const D0[3] = { "JS8 0.2, B-ICAT's own decoder: about 2-4 dB more sensitive",
                                       "(Normal -20 dB, Fast -18, Turbo -14 in 2500 Hz).",
                                       "Text JS8Call sent compressed (JSC words) shows as <?>." };
    static const char *const D1[3] = { "JS8 0.1 (JS8C.APP): reads JSC-compressed text with the",
                                       "dictionary JS8.DIC (3 MB on the card). It runs the older",
                                       "decoder: about 2-4 dB less sensitive than Sensitive." };
    int dec = cfg_dec();
    gfx_fill(&S, 0, 0, W, S.h, C_BG);
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "JS8 SETTINGS  >  Decoder", GFX_FONT_S, C_ACC);
    for (int b = 0; b < 2; b++) {                            /* the two choices, each with its full description     */
        int y = 24 + b * 76, on = b == dec;
        gfx_fill(&S, 2, y, W - 4, 72, on ? C_SEL : C_BTN);
        if (on) gfx_frame(&S, 2, y, W - 4, 72, C_ACC);
        gfx_text(&S, 8, y + 2, on ? "(*)" : "( )", GFX_FONT_S, on ? C_ACC : C_DIM);
        gfx_text(&S, 40, y + 2, b ? "Compressed text (JS8Call dictionary)" : "Sensitive (own, B-ICAT)", GFX_FONT_S, b && !js8c ? C_DIM : C_TXT);
        for (int i = 0; i < 3; i++) gfx_text(&S, 12, y + 20 + i * 16, (b ? D1 : D0)[i], GFX_FONT_S, b && !js8c ? C_DIM : C_TXT);
        if (b && !js8c) { gfx_fill(&S, 8, y + 52, W - 16, 17, C_BTN); gfx_text(&S, 12, y + 52, "not installed (needs the original-line add-on)", GFX_FONT_S, C_ACC); }
    }
    gfx_text(&S, 6, 177, "Saved in JS8.CFG: JS8 opens with this decoder next time,", GFX_FONT_S, C_DIM);
    gfx_text(&S, 6, 194, "and the other version has this setting to switch back.", GFX_FONT_S, C_DIM);
    if (note) gfx_text(&S, 6, 207, note, GFX_FONT_S, C_ACC);
    gfx_fill(&S, 2, 222, 236, 28, C_BTN); gfx_text(&S, 120 - gfx_text_w("AUTO SEQUENCE", GFX_FONT_S) / 2, 228, "AUTO SEQUENCE", GFX_FONT_S, C_TXT);
    gfx_fill(&S, 242, 222, 236, 28, C_BTN); gfx_text(&S, 360 - gfx_text_w("BACK", GFX_FONT_S) / 2, 228, "BACK", GFX_FONT_S, C_TXT);
    view_present(&V);
}
/* the SETTINGS page (full screen; the receiver pauses): 1 = the app ends (another app was started) */
static int16_t ab[256];                                /* one audio block for every reader (2026-12-09: was one per function) */
UI int settings(void)
{
    if (V.half) view_to(0);
    const char *note = 0; struct bicat_input e;
    set_draw(note);
    for (;;) {
        if (icap_should_stop()) return 1;
        while (icap_audio_read(ab, 256) > 0) {}               /* keep B-ICAT's ring drained                         */
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) { view_to(0); return 0; }
            if (e.type != BICAT_IN_TOUCH_DOWN || !(e.flags & BICAT_INF_GRAB)) continue;
            int x = e.x, y = e.y - BICAT_SCREEN_Y;
            if (y >= 222) {
                if (x < 240) { view_save(); bicat_app_start("AUTOSET.APP"); return 1; }   /* AUTO SEQUENCE: JS8.CFG */
                view_to(0); return 0;                                      /* BACK                             */
            }
            if (y >= 24 && y < 96) { note = save_dec(0) ? "SD card: not saved" : "saved: Sensitive (this app)"; }
            else if (y >= 100 && y < 172) {
                if (!js8c) note = "JS8C.APP is not on the card";
                else if (save_dec(1)) note = "SD card: not saved";
                else { bicat_app_start("JS8C.APP"); return 1; }           /* B-ICAT ends us, starts JS8 0.1   */
            }
            set_draw(note);
        }
        icap_sleep_ms(20);
    }
}

/* ---------------------------------------------------------------- TX queue */
static void queue_text(const char *t)
{
    if (!me[0]) { cpy(msg, "set Call sign in SETTINGS", 48); return; }
    int err = 0, n = js8_typed(me, t, TXF, MAXF, &err);
    if (err == JS8_E_FROM) { cpy(msg, "own call: not a standard call", 48); return; }
    if (err == JS8_E_TO || n == 0) { cpy(msg, "type: CALL text (or @ALLCALL text)", 48); return; }
    txn = n; txi = 0; msg[0] = 0; dirty = 1;
}
static void queue_cq(void)
{
    if (!me[0] || !grid[0]) { cpy(msg, "set Call sign + Locator in SETTINGS", 48); return; }
    int f = JS8_CQ_DEFAULT;                                 /* the CQ slot (cqslot=): its form ("CQ" + A.cqm)     */
    if (A.cqm[0]) for (int i = 0; i < 8; i++) { const char *c = JS8_CQ[i]; if (c && c[0] == 'C' && c[1] == 'Q' && c[2] == ' ' && as__eq(c + 3, A.cqm)) f = i; }
    if (js8_pack_hb(TXF[0].p9, me, grid, 1, f)) { cpy(msg, "own call cannot be sent", 48); return; }
    TXF[0].type = JS8_T_FIRST | JS8_T_LAST;
    txn = 1; txi = 0; msg[0] = 0; dirty = 1;
}
/* autoseq's next message (FT form) -> JS8 frames: CQ -> heartbeat CQ; call / report / R-report -> "DX SNR -nn";
 * RR73 / 73 -> "DX 73" (a directed frame + a text frame). as_sent comes after the last frame. */
static int auto_q;                                      /* the queue holds autoseq's message                         */
static int queue_auto(void)
{
    char w[4][14]; int n = 0; const char *m = A.tx;
    while (*m && n < 4) { while (*m == ' ') m++; if (!*m) break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    if (n < 2) return -1;
    if (A.uo == 2) queue_text(A.tx);                        /* the user slot to send once: "CALL text"             */
    else if (as__eq(w[0], "CQ")) queue_cq();
    if (A.uo == 2 || as__eq(w[0], "CQ")) { auto_q = txn > 0; return txn > 0 ? 0 : -1; }
    if (n < 3) return -1;
    const char *x = w[2];
    if (as__eq(x, "73") || as__eq(x, "RR73") || as__eq(x, "RRR")) { char t[40], *p = ps(t, w[0]); *p++ = ' '; ps(p, A.endt[0] ? A.endt : "73"); queue_text(t); }
    else {                                                  /* our report to w[0] (from the call on, JS8 has no grid step) */
        int v = A.q.sent; if (v < -30) v = -30; if (v > 30) v = 30;
        if (js8_pack_dir(TXF[0].p9, me, w[0], 25, v + JS8_SNR_OFS)) { cpy(msg, "cannot send to that call", 48); return -1; }
        TXF[0].type = JS8_T_FIRST | JS8_T_LAST; txn = 1; txi = 0; msg[0] = 0;
    }
    auto_q = txn > 0;
    return txn > 0 ? 0 : -1;
}
static void halt(void) { txn = txi = 0; auto_q = 0; as_halt(&A); abort_req = 1; dirty = 1; }
static void set_speed(int s)
{
    if (sending) return;
    speed = s; txn = txi = 0; slot_no = 0xffffffffu;
    js8_rx_init(&RX, speed, RX.iq, RX.scale, js8_cap_samples(speed));
    dirty = 1;
}

/* ---------------------------------------------------------------- input */
static int type_char(uint16_t c)
{
    if (!kbd) { kbd = 1; edn = 0; ed[0] = 0; }
    if (c == 0x1b) { kbd = 0; return 1; }
    if (c == 0x08) { if (edn) ed[--edn] = 0; return 1; }
    if (c == 0x0d) { kbd = 0; if (edn) queue_text(ed); edn = 0; ed[0] = 0; return 1; }
    if (c >= 'a' && c <= 'z') c = (uint16_t)(c - 32);
    if (c >= ' ' && c < 127 && edn < (int)sizeof ed - 1) { ed[edn++] = (char)c; ed[edn] = 0; }
    return 1;
}
UI int handle(const struct bicat_input *e)
{
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) { if (kbd) { kbd = 0; return 1; } quit = 1; abort_req = 1; return 0; }
    if (e->type == BICAT_IN_WHEEL) { txhz += (int16_t)e->code * 10; if (txhz < 300) txhz = 300; if (txhz > 2700) txhz = 2700; return 1; }
    if (e->type == BICAT_IN_CHAR) { if (V.half) view_to(0); return type_char(e->code); }
    if (e->type != BICAT_IN_TOUCH_DOWN) return 0;
    if (V.half) { if (e->flags & BICAT_INF_PANEL) view_to(0); return 1; }
    if (!(e->flags & BICAT_INF_GRAB)) return 0;
    int x = e->x, y = e->y - BICAT_SCREEN_Y;
    if (y < 20 && x >= 388 && x < 440) { if (!sending) view_to(1); return 1; }
    if (y < 20 && x >= 246 && x < 380) { if (!sending) bicat_rx_panel(); return 1; }
    if (y < 20) { if (!sending) about(); return 1; }
    if (y < 62) { txhz = x * 3000 / W; if (txhz < 300) txhz = 300; if (txhz > 2700) txhz = 2700; return 1; }
    if (kbd && y >= KBD_Y && y < KBD_Y + KBD_H) { int ch = osk_hit(0, KBD_Y, W, KBD_H, x, y); return ch ? type_char((uint16_t)ch) : 0; }
    if (!kbd && y >= 64 && y < 200) {                       /* a line: call its station (queued while a QSO runs)   */
        int k = ln - VIS + (y - 66) / 17; if (k < 0 || k >= ln) return 0;
        const char *x = L[k % NL]; int c = 7; while (x[c] && x[c] != ':' && c < 20) c++;
        if (LT[k % NL] == 2 || x[c] != ':' || !me[0] || !grid[0]) return 0;
        char t[48], *q = ps(t, "CQ "); for (int j = 7; j < c; j++) *q++ = x[j];
        int e = slen(x); while (e > 0 && (x[e - 1] == ' ' || x[e - 1] == '#')) e--; int b = e; while (b > 0 && x[b - 1] != ' ') b--;
        *q = 0; if (e - b == 4 && as__isgrid((char[5]){ x[b], x[b + 1], x[b + 2], x[b + 3], 0 })) { *q++ = ' '; for (int j = b; j < e; j++) *q++ = x[j]; *q = 0; }
        uint32_t hh = (uint32_t)((x[0] - '0') * 10 + x[1] - '0'), mm = (uint32_t)((x[2] - '0') * 10 + x[3] - '0'), ss = (uint32_t)((x[4] - '0') * 10 + x[5] - '0');
        A.tx_hz = txhz; as_touch(&A, t, LS[k % NL], (int)LF[k % NL], (int)((hh * 3600u + mm * 60u + ss) * 1000u / slot_ms() & 1u));
        return 1;
    }
    if (y >= 220) {
        int b = x / (W / NB);
        if (b == 0) { kbd = 0; if (!me[0] || !grid[0]) cpy(msg, "set Call sign + Locator in SETTINGS", 48); else { as_start(&A); A.tx_par = (uint8_t)((slot_no + 1u) & 1u); msg[0] = 0; } }
        else if (b == 1) { if (kbd) { kbd = 0; if (edn) queue_text(ed); edn = 0; ed[0] = 0; } else { kbd = 1; edn = 0; ed[0] = 0; } }
        else if (b == 2) { halt(); cpy(msg, "halted", 48); }
        else if (b == 3) { set_speed((speed + 1) % JS8_NSPEED); }
        else if (b == 4) { if (!sending) { kbd = 0; if (settings()) { quit = 1; abort_req = 1; return 0; } } }
        else { quit = 1; abort_req = 1; }
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- TX: phase-continuous 8-FSK, 2.5 ms ramps */
static int tx_poll(void)
{
    int n, rd = 0; struct bicat_input e;
    while ((n = icap_audio_read(ab, 256)) > 0) if (!V.half) wf_feed(&WF, ab, n);
    while (bicat_input_get(&e)) rd |= handle(&e);
    static uint32_t last; if (rd || icap_ticks() - last >= 300u) { last = icap_ticks(); draw(); }
    return abort_req || icap_should_stop();
}
static int16_t txb[256]; static int txbn, tx_abort;
static void tx_flush(void)
{
    int k = 0;
    while (k < txbn && !tx_abort) {
        int w = icap_tx_write(txb + k, txbn - k);
        if (w < 0) { tx_abort = 1; break; }
        k += w;
        if (k < txbn) { if (tx_poll()) tx_abort = 1; else icap_sleep_ms(10); }
    }
    txbn = 0;
}
static void tx_out(int16_t v) { txb[txbn++] = v; if (txbn == 256) { tx_flush(); if (tx_poll()) tx_abort = 1; } }
static void tx_silence(int ms) { for (int i = 0; i < ms * 8 && !tx_abort; i++) tx_out(0); }
static void transmit(uint32_t slot_start)
{
    const struct js8_speed *SP = &JS8_SPEED[speed];
    uint8_t tones[JS8_NN]; js8_tones(speed, TXF[txi].p9, TXF[txi].type, tones);
    abort_req = 0;
    int r = icap_tx_begin();
    if (r < 0) {                                            /* B-ICAT's reason on screen (and in the log)            */
        int g = as_gate(0); cpy(msg, as_why(g), 48); icap_decode_out(msg);
        txn = txi = 0; if (auto_q) { auto_q = 0; as_sent(&A, 0); if (g != 13) as_halt(&A); }
        return;
    }
    sending = 1; msg[0] = 0; draw();
    txbn = 0; tx_abort = 0;
    uint32_t ms = 0; ms_of_day(&ms);
    int lead = (int)(slot_start + SP->delay_ms) - (int)ms; if (lead < r) lead = r;
    if (lead > 0) tx_silence(lead);
    int nsps = SP->nsps, total = JS8_NN * nsps, ramp = 20; float ph = 0.f;
    for (int i = 0; i < total && !tx_abort; i++) {
        int s = i / nsps; float f = (float)txhz + (float)tones[s] * SP->baud, env = 1.f, sn, cs;
        if (i < ramp) { float a, b; ftx_sincos_turn(0.5f * (float)i / (float)ramp, &a, &b); env = 0.5f - 0.5f * b; }
        else if (i >= total - ramp) { float a, b; ftx_sincos_turn(0.5f * (float)(total - 1 - i) / (float)ramp, &a, &b); env = 0.5f - 0.5f * b; }
        ftx_sincos_turn(ph, &sn, &cs); tx_out((int16_t)ftx_lrintf(sn * env * 29491.f));
        ph += f / 8000.f; ph -= ftx_floorf(ph);
    }
    if (!tx_abort) { tx_silence(40); tx_flush(); }
    icap_tx_end(); sending = 0;
    char txt[72]; int kind; js8_frame_text(TXF[txi].p9, TXF[txi].type, txt, &kind);
    frame_line(slot_start, (float)txhz, txt, TXF[txi].type, JS8_K_DIRECTED, 1);
    { char g[112], *p = ps(g, "JS8 "); p = hhmmss(p, slot_start); p = ps(p, " TX "); p = pu(p, (uint32_t)txhz); *p++ = ' ';
      p = ps(p, txt); if (tx_abort) p = ps(p, " [stopped]"); icap_decode_out(g); }
    if (tx_abort) { txn = txi = 0; if (auto_q) { auto_q = 0; as_sent(&A, 0); } return; }
    if (++txi >= txn) {
        txn = txi = 0;
        if (auto_q) { auto_q = 0; int was = A.logged; as_sent(&A, 1);
                      if (A.logged != was || (!A.logged && A.why[0] == 'l')) { char g[56], *q = ps(g, "JS8 "); ps(q, A.why); icap_decode_out(g); } }
    }
}

static __attribute__((noinline)) int js8_main(const struct icap_svc *svc)    /* Thumb; app_main below is the ARM entry (app_start.S)  */
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "JS8: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    uint8_t *h = (uint8_t *)icap_heap();                    /* baseband 71 KB + scales 2.2 KB                          */
    uint32_t bb = (uint32_t)JS8_CAP * 2u, sc = (uint32_t)(JS8_CAP / JS8_BLK + 2) * 4u;
    if (!h || icap_heap_size() < bb + sc) { view_close(&V); icap_set_line(0, "JS8: not enough heap"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    JW.z = ZB;
    js8_rx_init(&RX, speed, (int8_t *)h, (float *)(h + bb), js8_cap_samples(speed));
    bicat_audio_set_rate(8000);
    vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid); grid[6] = 0;
    {   struct as_cfg c; as_cfg_load(&c, "JS8.CFG", cfgt, sizeof cfgt);
        int fd = icap_open("JS8C.APP", ICAP_O_READ); js8c = fd >= 0; if (fd >= 0) icap_close(fd);
        if (js8c && cfg_dec()) { view_close(&V); bicat_app_start("JS8C.APP"); return 0; }   /* the user's choice: JS8 0.1 */
        /* the station table: 1 KB after the slot store (heap 76 KB - 73.3 KB, docs/MEMORY_MOVES.md 2026-12-08) */
        uint32_t used = (bb + sc + 7u) & ~7u, left = icap_heap_size() > used ? icap_heap_size() - used : 0u; if (left > 1024u) left = 1024u;
        char v[8];
        if (as_cfg_get(cfgt, "txhz", v, sizeof v)) { int t = as__atoi(v); if (t >= 300 && t <= 2700) txhz = sv_txhz = t; }
        int sp = as_cfg_get(cfgt, "speed", v, sizeof v) ? as__atoi(v) : JS8_NORMAL;
        as_init(&A, cfgt, me, grid, "MFSK", "JS8", AS_JS8, left >= 64u ? h + used : 0, left);
        if (sp > JS8_NORMAL && sp < JS8_NSPEED) { set_speed(sp); sv_speed = sp; } }
    view_to(0);
    struct bicat_input e; uint32_t last = 0, cur_start = 0; int armed = 0;
    while (!quit && !icap_should_stop()) {
        uint32_t ms; int n;
        if (ms_of_day(&ms) == 0) {
            uint32_t sn = ms / slot_ms();
            if (sn != slot_no) {
                if (armed && RX.n > RX.cap / 2) decode_slot(cur_start);
                slot_no = sn; cur_start = sn * slot_ms(); armed = 0;
                if (txn <= txi && !kbd) { A.tx_hz = txhz; if (as_want_tx(&A, (int)(sn & 1u)) && queue_auto() == 0) { int t = txhz; txhz = A.tx_hz < 300 ? 300 : A.tx_hz > 2700 ? 2700 : A.tx_hz; transmit(cur_start); txhz = t; dirty = 1; continue; } }
                else if (txn > txi && !kbd) { int t = txhz; if (auto_q) txhz = A.tx_hz < 300 ? 300 : A.tx_hz > 2700 ? 2700 : A.tx_hz; transmit(cur_start); txhz = t; dirty = 1; continue; }
                js8_rx_reset(&RX); armed = ms - cur_start < 400u;   /* capture only from a slot start (not mid-slot)   */
            }
        }
        while ((n = icap_audio_read(ab, 256)) != 0) {
            if (n < 0) {                                    /* the ring overran (a long decode): silence up to now      */
                if (n == ICAP_E_OVERRUN && armed && ms_of_day(&ms) == 0 && ms >= cur_start) {
                    static const int16_t zero[160]; uint32_t want = (ms - cur_start) * 8u, have = RX.hin;
                    while (have < want && RX.n < RX.cap) { int k = want - have > 160u ? 160 : (int)(want - have); js8_rx_feed(&RX, zero, k); have += (uint32_t)k; }
                    continue;
                }
                break;
            }
            if (!V.half) wf_feed(&WF, ab, n);
            if (armed) js8_rx_feed(&RX, ab, n);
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
ARM_FN int app_main(const struct icap_svc *svc) { return js8_main(svc); }
