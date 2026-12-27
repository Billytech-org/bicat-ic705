/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: apps/common/jt65_rx.h, jt65_msg.h, rs63.h, jt4_msg.h (K1JT's QEX 2005 JT65 paper, Franke and
 * Taylor's QEX 2016 soft-decision RS paper, the WSJT-X User Guide 18.2.5 / 18.2.6); QSO sequence after the WSJT-X
 * User Guide section 7.1; the B-ICAT decoder-app services in docs/BICAT.md and bicat/runtime/digi.c. Built on the
 * JT4 app (apps/jt4pi4/digi4.c, own code) with its decoder swapped.
 *
 * JT65 / JT9 - B-ICAT decoder apps for JT65 (A/B/C, JT65.CFG sub=) and JT9 (A..H slow submodes, JT9.CFG sub=), built
 * from this one source (-DJT_JT9 for JT9). B-ICAT draws the panel / views / TEXT / CQ / BCN / STOP (digi.c, header
 * mode JT65 or JT9: one-minute periods); this app captures each minute, decodes it and talks to B-ICAT through the
 * decoder services as the JT4 app does:
 *   decode lines   "HHMMSS SNR   DT FREQ ~  MESSAGE" (decode_out; a touch on a line comes back through @QSO)
 *   TX? line       the reply to a touched line; touching it asks for a grant (@QTX0 / @QTX1) and sends it once
 *   CQ             armed on the panel: "CQ CALL GRID" every other minute (@QTXC) while no station is selected
 *   BCN            the TEXT (@TXTEXT; empty = "CALL LOC4") every minute
 *   ABOUT          the first line of the list: the shared ABOUT screen
 *   logs           @SPOT per decode (SPOTS.TXT), one ADIF record per completed QSO (LOGS\ICAPQSO.ADI, autoseq.h),
 *                  JT65DEC.TXT / JT9DEC.TXT
 *   automation     apps/common/autoseq.h (docs/AUTOSEQ.md): MANUAL / SEMI / FULL from JT65.CFG / JT9.CFG
 * Transmit goes through B-ICAT's gates (tx=1, USB-D, DATA MOD; @QTX grants, owner STOP) as every decoder app.
 * Capture: JT65 52 s, JT9 54 s from second 59 of the previous minute (the signal starts at 1 s), 4-bit samples in the
 * decoder heap (3 / 2 bits when the heap is smaller, the full-screen view's 112 KB). */
#include "bicat.h"
#include "gfx.h"
#pragma GCC push_options
#pragma GCC target("thumb")                                /* cold: the ABOUT screen and its QR code (app window room) */
#include "../common/about.h"
#pragma GCC pop_options
#include "../common/jt65_rx.h"
#include "../common/autoseq.h"
#pragma GCC target("thumb")                                /* the app's own code: Thumb-2 (window room); the decode
                                                           path and app_main stay ARM (target("arm") below)     */
#define ARM_FN __attribute__((target("arm")))

void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

#define VER "1.0"
#define PERIOD_MS 60000u
#ifdef JT_JT9
#define NAME "JT9"
#define PAGE "jt9"
#define CAP_S 54u                                       /* 1 s lead + 49 s signal + DT up to +3 s                      */
#define NSUB 8
#else
#define NAME "JT65"
#define PAGE "jt65"
#define CAP_S 52u                                       /* 1 s lead + 46.8 s signal + DT up to +3 s                    */
#define NSUB 3
#endif
#define CFGF NAME ".CFG"
#define LOGF NAME "DEC.TXT"
#define PRE_MS 1000u                                    /* capture from second 59                                     */

static struct jt65_mode MODE; static struct fsk4_store ST; static struct jt65_rx RX; static struct jt65_dec DEC[6];
static uint8_t *WORK;                                   /* the receiver's work area: the heap's top JT_WORK bytes      */
static int sub = 0;                                     /* submode A                                                  */
static char me[12], loc[8], grid4[5];
static uint32_t sec_ms, last_sec = 99, caplen;
static uint32_t cap_p = 0xffffffffu, done_p = 0xffffffffu; static int capturing, ready;
static uint32_t tx_period = 0xffffffffu;               /* minute we transmit in (no capture for it)                   */
static int txhz = 1000;
static uint32_t dec_p;                                  /* the minute being decoded (poll: time budget)               */

/* ---------------------------------------------------------------- small helpers */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *pi_(char *p, int v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (uint32_t)v); }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static char *pad(char *p, const char *s, int w) { int n = 0; while (s[n]) n++; while (n++ < w) *p++ = ' '; return ps(p, s); }
static int eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int pre(const char *s, const char *k) { while (*k) if (*s++ != *k++) return 0; return 1; }
static int atoi_(const char *s) { int v = 0, n = 0; while (*s == ' ') s++; if (*s == '-' || *s == '+') n = *s++ == '-'; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return n ? -v : v; }
static int lrint_(float x) { return x >= 0 ? (int)(x + 0.5f) : -(int)(0.5f - x); }

static int ms_of_day(uint32_t *ms)                     /* UTC (decoder apps) + the tick at the last second edge        */
{
    struct icap_time t; if (icap_clock_now(&t)) return -1;
    if (t.sec != last_sec) { last_sec = t.sec; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = ((uint32_t)t.hour * 3600u + t.min * 60u + t.sec) * 1000u + fr;
    return 0;
}
static int vread(const char *name, char *out, int max)  /* B-ICAT's read-only @ files                                  */
{
    out[0] = 0; int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = icap_read(fd, out, (uint32_t)max - 1); icap_close(fd); if (n < 0) n = 0; out[n] = 0;
    return n;
}
static const char *field(const char *s, const char *key)  /* "k=v k=v": value of key (or "")                         */
{
    int n = 0; while (key[n]) n++;
    for (const char *p = s; *p; p++) if ((p == s || p[-1] == ' ') && pre(p, key) && p[n] == '=') return p + n + 1;
    return "";
}
static char *hhmmss(char *p, uint32_t s) { p = p2(p, s / 3600u % 24u); p = p2(p, s / 60u % 60u); return p2(p, s % 60u); }

/* ---------------------------------------------------------------- own log (newest ~2 KB) */
static char LOGB[2048]; static int logn;
static void log_line(const char *l)
{
    int n = slen(l);
    if (logn + n + 2 > (int)sizeof LOGB) {
        int cut = logn - (int)sizeof LOGB / 2; while (cut < logn && LOGB[cut] != '\n') cut++;
        if (cut < logn) cut++;
        for (int i = cut; i < logn; i++) LOGB[i - cut] = LOGB[i];
        logn -= cut;
    }
    for (int i = 0; i < n; i++) LOGB[logn++] = l[i];
    LOGB[logn++] = '\r'; LOGB[logn++] = '\n';
}
static void log_flush(void) { int fd = icap_open(LOGF, ICAP_O_WRITE); if (fd < 0) return; icap_write(fd, LOGB, (uint32_t)logn); icap_close(fd); }

/* ---------------------------------------------------------------- ABOUT (a touch on the list's ABOUT line) */
static void pump(void);
static void about(void)
{
#ifdef JT_JT9
    static const char *const A[] = { "JT9A..H (JT9.CFG sub=A..H).", "Decodes every minute, 200-2800 Hz.",
#else
    static const char *const A[] = { "JT65A..C (JT65.CFG sub=A..C).", "Decodes every minute, 200-2800 Hz.",
#endif
                                     "Touch a line to answer; CQ / BCN /", "TEXT on the panel (tx=1).",
                                     "Own decoder and encoder, B-ICAT." };
    struct bicat_gfx g; struct gfx_surf s;
    if (bicat_screen_open(&g) == 0) {                             /* the full screen (when the heap leaves it free) */
        s.px = g.px; s.w = g.w; s.h = g.h; s.stride = g.stride;
        about_show(&s, NAME, VER, PAGE, A, 5);
        bicat_screen_close();
        return;
    }
    /* else the panel (480 x 120): the app draws it instead of B-ICAT's decode list until a touch, EXIT or 20 s */
    if (bicat_gfx_open(&g) != 0) { icap_decode_out("ABOUT: billytech.org/ham/icom/ic705/" PAGE); return; }
    s.px = g.px; s.w = g.w; s.h = g.h; s.stride = g.stride;
    gfx_px bg = GFX_ARGB(0xff, 0x10, 0x14, 0x18), acc = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e), txt = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0);
    gfx_fill(&s, 0, 0, s.w, s.h, bg);
    gfx_text(&s, 6, 1, "ABOUT " NAME " " VER, GFX_FONT_S, acc); gfx_hline(&s, 0, 17, s.w, acc);
    for (int i = 0; i < 5; i++) gfx_text(&s, 6, 21 + 16 * i, A[i], GFX_FONT_S, txt);
    gfx_text(&s, 6, 102, "billytech.org/ham/icom/ic705/" PAGE, GFX_FONT_S, acc);
    static uint8_t m[QR_MAX * QR_MAX]; int qn = qr_encode(ABOUT_URL PAGE, m);
    if (qn) { int sc = 100 / (qn + 8); qr_draw(&s, s.w - (qn + 8) * sc - 6, 19, m, qn, sc); }
    bicat_gfx_present();
    /* closed by a touch on the panel (B-ICAT counts it in @QSO) or after 20 s. NOT by bicat_input_get: the first call
     * makes B-ICAT queue every panel touch for the app from then on (API 9), and this app reads input nowhere else,
     * so the decode-list panel went deaf after ABOUT - BCN / CQ / VIEW / the list did nothing until the app was
     * restarted (found by the 2026-12-11 TX campaign: JT4 / PI4 never transmitted after ABOUT) */
    char q[96]; uint32_t t0 = icap_ticks(), n0 = 0; int done = 0;
    if (vread("@QSO", q, sizeof q) > 0) n0 = (uint32_t)atoi_(field(q, "n"));
    while (!done && !icap_should_stop() && icap_ticks() - t0 < 20000u) {
        if (vread("@QSO", q, sizeof q) > 0 && (uint32_t)atoi_(field(q, "n")) != n0) done = 1;   /* a touch B-ICAT took */
        pump(); icap_sleep_ms(50);
    }
    bicat_gfx_close();
}

/* ---------------------------------------------------------------- audio, capture */
static uint32_t cap_start_ms(uint32_t p) { return p * PERIOD_MS - PRE_MS; }   /* ms of day (p >= 1)                 */
static void fill_to_now(void)                          /* lost audio: silence up to now keeps the time base           */
{
    uint32_t ms; if (!capturing || ms_of_day(&ms)) return;
    uint32_t want = (ms - cap_start_ms(cap_p)) * 8u; if (want > caplen) want = caplen;
    if (want > ST.n + (uint32_t)ST.np) fsk4_store_zero(&ST, want - ST.n - (uint32_t)ST.np);
}
static void feed(const int16_t *x, int n)
{
    if (!capturing) return;
    uint32_t room = caplen - ST.n - (uint32_t)ST.np; if ((uint32_t)n > room) n = (int)room;
    fsk4_store_feed(&ST, x, n);
    if (ST.n + (uint32_t)ST.np >= caplen) { capturing = 0; ready = 1; }
}
static int16_t ab[256];                                /* audio block: pump()'s reads, transmit()'s writes (transmit calls
                                                          pump only between full blocks; 2026-12-09: was two buffers) */
static void pump(void)                                 /* drain the receive ring (into the capture when one runs)     */
{
    for (;;) {
        int n = icap_audio_read(ab, 256);
        if (n == 0) break;
        if (n < 0) { if (n == ICAP_E_OVERRUN) { fill_to_now(); continue; } break; }
        feed(ab, n);
    }
}
static void tick_capture(void)                         /* start the minute's capture (late: zero-filled start)        */
{
    uint32_t ms; if (capturing || ready || ms_of_day(&ms)) return;
    uint32_t p = (ms + PRE_MS) / PERIOD_MS, pos = (ms + PRE_MS) % PERIOD_MS;
    if (p == cap_p || p == done_p || p == tx_period || pos > 4000u || p == 0) return;
    fsk4_store_reset(&ST); cap_p = p; capturing = 1;
    fsk4_store_zero(&ST, pos * 8u);
}
static int poll_cb(void *arg)                          /* between steps of a decode: keep the ring drained, time limit */
{
    (void)arg; pump();                                  /* capturing is off while a capture is decoded   */
    if (icap_should_stop()) return 1;
    uint32_t ms; if (ms_of_day(&ms)) return 0;
    uint32_t p = (ms + PRE_MS) / PERIOD_MS, pos = (ms + PRE_MS) % PERIOD_MS;
    return p > dec_p + 1u || (p == dec_p + 1u && pos > 1500u);   /* the next capture would lose its signal start     */
}

/* ---------------------------------------------------------------- QSO automation (apps/common/autoseq.h) */
static struct autoseq A;
static uint8_t cq_par = 2, cq_was; static char why_shown[48];
static int pack_ok(const char *m) { uint8_t d[9]; int std; return jt4_pack_any(m, d, &std); }   /* + free text (slots) */
static void say(const char *t) { char l[64], *p = ps(l, "> "); cpy(p, t, 60); icap_decode_out(l); log_line(l); }
static void show_why(void) { if (A.why[0] && !eq(A.why, why_shown)) { cpy(why_shown, A.why, sizeof why_shown); say(A.why); } }
static void set_line(void)                              /* a touch on it opens AUTOSET.APP (<NAME>.CFG)              */
{
    static const char *const M[3] = { "MANUAL", "SEMI-AUTO", "FULL AUTO" };
    char l[64], *p = ps(l, "SET: "); p = ps(p, M[A.c.mode % 3]); p = ps(p, ", "); p = pu(p, A.c.tries);
    p = ps(p, " tries - touch for SETTINGS"); icap_decode_out(l);
}
static void offer(void) { if (!A.tx[0]) return; char l[48], *p = ps(l, "TX? "); ps(p, A.tx); icap_decode_out(l); }
static void on_touch(const char *line)
{
    if (pre(line, "SET:")) { bicat_app_start("AUTOSET.APP"); return; }
    if (pre(line, "TX?")) {                                       /* confirm: grant for the step's minute          */
        if (!A.tx[0]) return;
        char r[32]; vread(A.tx_par ? "@QTX1" : "@QTX0", r, sizeof r);
        int ms = atoi_(field(r, "r"));
        if (r[0] && ms >= 0) { uint32_t now; if (!ms_of_day(&now)) tx_period = (now + (uint32_t)ms + 500u) / PERIOD_MS; }
        else say(as_why(as_gate(1)));
        return;
    }
    char w[10][14]; int n = 0;
    for (const char *m = line; *m && n < 10; ) { while (*m == ' ') m++; if (!*m) break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    if (n < 7 || !me[0] || !grid4[0]) return;
    uint32_t hh = (uint32_t)atoi_(w[0]);
    uint32_t s = hh / 10000u * 3600u + hh / 100u % 100u * 60u + hh % 100u;
    const char *m = line; for (int k = 0; k < 5 && *m; k++) { while (*m == ' ') m++; while (*m && *m != ' ') m++; }
    A.tx_hz = 1000;
    if (as_touch(&A, m, atoi_(w[1]), atoi_(w[3]), (int)((s / 60u) & 1u)) == 0) offer();
    else say(A.why[0] ? A.why : "TX? not sent: standard calls only");
}

/* ---------------------------------------------------------------- decode one captured minute */
ARM_FN static void decode(void)
{
    dec_p = cap_p; RX.poll = poll_cb; RX.poll_arg = 0;
    int n = jt65_decode(&RX, DEC, 6);
    ready = 0; done_p = dec_p;
    uint32_t s = dec_p * 60u;
    for (int i = 0; i < n; i++) {
        char l[72], v[16], *p = l;
        p = hhmmss(p, s); *p++ = ' ';
        pi_(v, lrint_(DEC[i].snr)); p = pad(p, v, 3); *p++ = ' ';
        { int d10 = lrint_(DEC[i].dt * 10.f); char *q = v; if (d10 < 0) { *q++ = '-'; d10 = -d10; } q = pu(q, (uint32_t)d10 / 10u); *q++ = '.'; *q++ = (char)('0' + d10 % 10); *q = 0; }
        p = pad(p, v, 4); *p++ = ' ';
        pu(v, (uint32_t)lrint_(DEC[i].freq)); p = pad(p, v, 4); p = ps(p, " ~  "); ps(p, DEC[i].msg);
        log_line(l);
        int fd = icap_open("@SPOT", ICAP_O_WRITE);
        if (fd >= 0) { icap_write(fd, l + 7, (uint32_t)slen(l + 7)); icap_close(fd); }   /* SNR DT FREQ ~ MSG */
        { char mk[24]; as_mark(&A, DEC[i].msg, mk, sizeof mk); if (mk[0]) { int k = slen(l); if (k < 66) { l[k++] = ' '; l[k++] = '|'; cpy(l + k, mk + 1, 72 - k); } } }
        icap_decode_out(l);                                       /* the list line, with " |DX 9120km wkd" marks  */
        as_rx(&A, DEC[i].msg, lrint_(DEC[i].snr), lrint_(DEC[i].freq), (int)(dec_p & 1u));
    }
    uint8_t st = A.st; char was[40]; cpy(was, A.tx, sizeof was);
    as_slot_end(&A);
    if (!cq_was && A.st >= AS_S_CALL && A.st <= AS_S_END && (st != A.st || !eq(was, A.tx))) offer();   /* manual: next step */
    show_why();
    if (n) log_flush();
}

/* ---------------------------------------------------------------- transmit (blocking) */
static void beacon_note(const char *why) { char l[48], *p = ps(l, "beacon: "); ps(p, why); icap_set_line(0, why[0] ? l : ""); }
static int transmit(const char *msg, int beacon)
{
    static uint8_t tones[JT65_NSYM]; static struct jt65_gen T; uint8_t d[9];
    int std = 0, r = jt4_pack_any(msg, d, &std);                 /* standard, or free text (beacon, user slots)   */
    if (r) { if (beacon) beacon_note(r == JT4_E_LEN ? "text longer than 13" : r == JT4_E_CHAR ? "character not in the set" : "not a valid message");
             else icap_decode_out("> TX: cannot encode that message");
             return -1; }
#ifdef JT_JT9
    jt9_tones(d, tones);
#else
    jt65_tones(d, 0, tones);
#endif
    jt65_gen_init(&T, &MODE, tones, (float)txhz, 26029.0f);     /* the JT4 app's peak level                       */
    if (beacon) {                                                 /* beacon: the radio keys at the minute           */
        int r = icap_tx_begin();
        if (r < 0) { beacon_note(r == ICAP_E_PERM ? "not armed / stopped" : "TX not allowed (tx=1, USB-D, DATA MOD)"); return r; }
        beacon_note("");
    }
    int16_t *buf = ab; int k = 0, err = 0;
    for (int i = 0; i < 8000 && !err; i++) { buf[k++] = 0; if (k == 256) { if (icap_tx_write(buf, k) < 0) err = 1; k = 0; } }   /* +1.0 s */
    int m;
    while (!err && (m = jt65_gen_audio(&T, buf + k, 256 - k)) > 0) {
        k += m;
        if (k == 256) { if (icap_tx_write(buf, k) < 0 || icap_should_stop()) err = 1; k = 0; pump(); }
    }
    if (!err && k) icap_tx_write(buf, k);
    icap_tx_end();
    char l[64], *p = l; uint32_t ms = 0; ms_of_day(&ms);
    p = hhmmss(p, ms / 60000u * 60u); p = ps(p, " TX "); p = pu(p, (uint32_t)txhz); p = ps(p, " ~  "); ps(p, msg);
    log_line(l); log_flush();
    return err ? -1 : 0;
}

/* ---------------------------------------------------------------- settings */
static void read_cfg(void)                                        /* <NAME>.CFG: sub=A.. (# comments)              */
{
    char b[512]; int fd = icap_open(CFGF, ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return;
    b[n] = 0;
    for (char *p = b; *p; ) {
        while (*p == ' ' || *p == '\t') p++;
        if ((p[0] == 's' || p[0] == 'S') && (p[1] == 'u' || p[1] == 'U') && (p[2] == 'b' || p[2] == 'B')) {
            char *q = p + 3; while (*q == ' ') q++;
            if (*q == '=') { q++; while (*q == ' ') q++; char c = *q >= 'a' ? (char)(*q - 32) : *q; if (c >= 'A' && c < 'A' + NSUB) sub = c - 'A'; }
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

ARM_FN int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (bicat_present()) bicat_audio_set_rate(8000);
    { char t[32]; vread("@MYCALL", t, sizeof t); for (int i = 0; t[i] && i < 11 && t[i] > ' '; i++) { me[i] = t[i] >= 'a' && t[i] <= 'z' ? (char)(t[i] - 32) : t[i]; me[i + 1] = 0; }
      vread("@MYLOC", t, sizeof t); for (int i = 0; t[i] && i < 6 && t[i] > ' '; i++) { loc[i] = (char)(t[i] >= 'a' && t[i] <= 'z' ? t[i] - 32 : t[i]); loc[i + 1] = 0; }
      cpy(grid4, loc, 5); }
#ifdef JT_JT9
    read_cfg(); jt65_mode_set(&MODE, 1, sub);
#else
    read_cfg(); jt65_mode_set(&MODE, 0, sub);
#endif
    /* the capture in the heap: 4 bits per sample when it fits, else 3 or 2 (the full-screen view's 112 KB heap) */
    uint8_t *h = (uint8_t *)icap_heap(); uint32_t hs = icap_heap_size(), want = CAP_S * 8000u; int bits = 4;
    if (h && hs > JT_WORK + 64u * 1024u) { hs -= (JT_WORK + 7u) & ~7u; WORK = h + hs; } else h = 0;   /* work at the top */
    uint8_t *tab = 0;                                         /* autoseq's station table: the 1 KB below it       */
    if (h && hs > 64u * 1024u) { hs -= 1024u; tab = h + hs; }
    while (bits > 2 && fsk4_store_bytes(want, bits) > hs) bits--;
    if (!h || hs < fsk4_store_bytes(want * 9u / 10u, 2)) {
        icap_set_line(0, NAME ": needs t2exec=1 (decoder heap)");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    fsk4_store_init(&ST, h, hs, bits);
    caplen = ST.cap < want ? ST.cap : want;
    {   char cb[768]; struct as_cfg c; as_cfg_load(&c, CFGF, cb, sizeof cb);
        char sb[6]; char *q = ps(sb, NAME); *q++ = (char)('A' + sub); *q = 0;   /* ADIF SUBMODE JT65A / JT9A    */
        as_init(&A, cb, me, loc, NAME, sb, AS_JT4, tab, tab ? 1024u : 0u); A.pack_ok = pack_ok; }   /* 72-bit style */
    jt65_rx_init(&RX, &MODE, &ST, WORK, JT_WORK);
    {   char l[64];
        char *p = ps(l, "ABOUT " NAME " " VER " - " NAME); *p++ = (char)('A' + sub); *p = 0; ps(p, " (" CFGF " sub=)");
        icap_decode_out(l); }
    set_line();                                               /* the SET line from the start, as FT8 (it came only with CQ armed) */
    char qs[96]; uint32_t last_q = 0; uint16_t taps = 0xffffu; int first = 1;
    while (!icap_should_stop()) {
        tick_capture(); pump();
        if (ready) { decode(); tick_capture(); }
        uint32_t ms; if (ms_of_day(&ms)) { icap_sleep_ms(10); continue; }
        uint32_t per = ms / PERIOD_MS, pos = ms % PERIOD_MS;
        if (icap_ticks() - last_q < 200u) { icap_sleep_ms(10); continue; }
        last_q = icap_ticks();
        if (vread("@QSO", qs, sizeof qs) <= 0) { icap_sleep_ms(10); continue; }
        uint16_t n = (uint16_t)atoi_(field(qs, "n"));
        if (first) { taps = n; first = 0; }
        if (n != taps) {
            taps = n; const char *t = field(qs, "t");
            if (pre(t, "ABOUT ")) { about(); if (vread("@QSO", qs, sizeof qs) > 0) taps = (uint16_t)atoi_(field(qs, "n")); continue; }
            else on_touch(t);
        }
        char tx[96]; vread("@TX", tx, sizeof tx);
        int beacon = atoi_(field(tx, "beacon")), owner = atoi_(field(tx, "owner"));
        int cq = atoi_(field(qs, "cq"));
        if (owner && (A.st != AS_S_IDLE || tx_period != 0xffffffffu)) { tx_period = 0xffffffffu; as_halt(&A); say("STOP: automation halted"); }
        if (cq && !cq_was) { A.tx_hz = 1000; as_start(&A); set_line(); }   /* the panel's CQ arm = START + consent */
        if (!cq && cq_was) { as_halt(&A); cq_par = 2; }
        cq_was = (uint8_t)cq; A.par_fixed = cq ? cq_par : 2;
        if (cq && !beacon && tx_period == 0xffffffffu && pos > 57000u) {
            A.tx_hz = 1000;
            if (as_want_tx(&A, (int)((per + 1u) & 1u))) {
                char r[32]; vread("@QTXC", r, sizeof r); int g = atoi_(field(r, "r"));
                if (r[0] && g >= 0 && g < 4000) { tx_period = per + 1u; cq_par = (uint8_t)((per + 1u) & 1u); }
                else { int why = as_gate(1); as_sent(&A, 0); if (!eq(as_why(why), why_shown)) { cpy(why_shown, as_why(why), sizeof why_shown); say(why_shown); } }
            }
            show_why();
        }
        if (beacon && tx_period == 0xffffffffu && pos > 57000u) tx_period = per + 1u;   /* BCN: every minute        */
        if (tx_period == per + 1u && pos > 59300u) {               /* our minute is next: transmit (blocks)          */
            capturing = 0;                                          /* no capture of our own transmission             */
            char m[40];
            if (beacon) {
                char tt[24]; vread("@TXTEXT", tt, sizeof tt);
                int k = slen(tt); while (k && (tt[k - 1] == ' ' || tt[k - 1] == '\r' || tt[k - 1] == '\n')) tt[--k] = 0;
                if (tt[0]) cpy(m, tt, sizeof m);
                else { int r = jt4_beacon_text(me, loc, m); if (r) { beacon_note(r == JT4_E_GRID ? "locator= missing / wrong" : "call + locator > 13"); m[0] = 0; } }
                txhz = 1000;
                if (m[0]) transmit(m, 1);
            }
            else if (A.tx[0]) {
                int cq = atoi_(field(qs, "cq")), go = 1;
                if (!cq) { A.tx_hz = 1000; go = as_want_tx(&A, A.tx_par); }   /* a touched TX? step (attempts, Hz)     */
                if (go) { cpy(m, A.tx, sizeof m); txhz = A.tx_hz; int was = A.logged; as_sent(&A, transmit(m, 0) == 0); if (A.logged && !was) { why_shown[0] = 0; if (A.c.stats) { char t[64]; as_stats(&A, t, sizeof t); say(t); } } }
                show_why();
            }
            tx_period = 0xffffffffu;
        }
        icap_sleep_ms(10);
    }
    log_flush();
    return 0;
}
