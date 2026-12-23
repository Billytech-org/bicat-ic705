/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the shared FT8 / FT4 core (apps/common/ftx_*.h: QEX July/August 2020, Franke, Somerville, Taylor);
 * QSO sequence after QEX section 7 (Tx1..Tx6); the B-ICAT decoder-app services in docs/BICAT.md (@ files, keying).
 *
 * FT8 - B-ICAT FT8 decoder app. B-ICAT draws the panel / views / BAND / CQ / BCN / STOP (bicat/runtime/digi.c); this
 * app captures each 15 s period, decodes it and talks to B-ICAT through the ICAP decoder services:
 *   decode lines   "HHMMSS SNR   DT FREQ ~  MESSAGE" (decode_out; a touch on a line comes back through @QSO)
 *   TX? line       the reply to a touched line; touching it asks for a grant (@QTX0 / @QTX1) and sends it once
 *   CQ             armed on the panel: "CQ CALL GRID" every other period (@QTXC) while no station is selected
 *   BCN            armed on the panel: "DE CALL GRID" every period instead of decoding (tx_begin)
 *   logs           @SPOT per decode (SPOTS.TXT), one ADIF record per completed QSO (LOGS\ICAPQSO.ADI, autoseq.h),
 *                  FT8DEC.TXT (newest ~2 KB)
 *   automation     apps/common/autoseq.h (docs/AUTOSEQ.md): MANUAL / SEMI / FULL from FT8.CFG (AUTOSET.APP, started by a
 *                  touch on the "SET" line). Transmissions without a touch need CQ armed on the panel: every automatic
 *                  step is sent on a CQ grant (@QTXC: B-ICAT keeps the CQ half), so the owner's CQ arm is the consent.
 * Memory: the period's audio as 8-bit complex baseband (93 KB) + the candidate channel (12 KB) in the app heap; two
 * baseband buffers when the heap has room (t2exec, 248 KB: decode while the next period is captured), else one (the
 * full-screen view's 112 KB heap: the next capture starts when the decode is done, the missed start is zero-filled). */
#include "bicat.h"
#pragma GCC push_options
#pragma GCC target("thumb")                            /* cold: message packing (once per TX / decode), app window room */
#include "../common/ftx_pack.h"
#pragma GCC pop_options
#include "../common/ftx_modem.h"
#include "../common/ftx_mem.h"
#include "../common/autoseq.h"
#pragma GCC push_options
#pragma GCC target("thumb")                            /* cold: the ABOUT screen (text; no QR code: window room)     */
#include "gfx.h"
#pragma GCC pop_options
#pragma GCC target("thumb")                                /* the app's own code: Thumb-2 (window room); the decode
                                                           path and app_main stay ARM (target("arm") below)     */
#define ARM_FN __attribute__((target("arm")))

#define PERIOD_MS 15000u
#define CAP_BB 46720                                   /* 14.6 s at 3200 Hz                                         */
#define NDEC 40
#define TX_AMP 26029.f

static struct ftx_rx *RX; static int nbuf, cap = -1;    /* RX[nbuf] in the heap                            */  /* cap: buffer being filled (-1: none)                       */
static uint32_t cap_period[2]; static uint8_t ready[2];
static struct ftx_work W; static struct ftx_hashtab HT; static struct ftx_dec D[NDEC];
static char me[12], loc[8], grid4[5];
static uint32_t sec_ms, last_sec = 99;
static uint32_t tx_period = 0xffffffffu;               /* period index we transmit in (no capture there)             */
static int txhz = 1500;                                /* TX audio: CQ / beacon 1500 Hz, a reply on the DX's frequency */

/* ---------------------------------------------------------------- small helpers */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *pi_(char *p, int v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (uint32_t)v); }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static char *pad(char *p, const char *s, int w) { int n = 0; while (s[n]) n++; while (n++ < w) *p++ = ' '; return ps(p, s); }
static int eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int ends(const char *s, const char *t) { int a = slen(s), b = slen(t); return a >= b && eq(s + a - b, t); }
static int pre(const char *s, const char *k) { while (*k) if (*s++ != *k++) return 0; return 1; }
static int atoi_(const char *s) { int v = 0, n = 0; while (*s == ' ') s++; if (*s == '-' || *s == '+') n = *s++ == '-'; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return n ? -v : v; }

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
static int words(const char *m, char w[10][14])
{
    int n = 0;
    while (*m && n < 10) { while (*m == ' ') m++; if (!*m) break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    return n;
}
static int is_grid(const char *g) { return g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && g[2] >= '0' && g[2] <= '9' && g[3] >= '0' && g[3] <= '9' && !g[4]; }

/* ---------------------------------------------------------------- own log FT8DEC.TXT (newest ~1.5 KB; was 2 KB until the
 * CQ-word filter needed the room, 2026-12-11: SPOTS.TXT and the daily log keep every decode) */
static char LOGB[1536]; static int logn;
static void log_line(const char *l)
{
    int n = 0; while (l[n]) n++;
    if (logn + n + 2 > (int)sizeof LOGB) {               /* drop the oldest lines                                     */
        int cut = logn - (int)sizeof LOGB / 2; while (cut < logn && LOGB[cut] != '\n') cut++;
        if (cut < logn) cut++;
        for (int i = cut; i < logn; i++) LOGB[i - cut] = LOGB[i];
        logn -= cut;
    }
    for (int i = 0; i < n; i++) LOGB[logn++] = l[i];
    LOGB[logn++] = '\r'; LOGB[logn++] = '\n';
}
static void log_flush(void)
{
    int fd = icap_open("FT8DEC.TXT", ICAP_O_WRITE); if (fd < 0) return;
    icap_write(fd, LOGB, (uint32_t)logn); icap_close(fd);
}

/* ---------------------------------------------------------------- QSO automation (apps/common/autoseq.h) */
static struct autoseq A;
static uint16_t taps; static uint8_t cq_par = 2, cq_was;   /* cq_par: the CQ half B-ICAT granted (2 = none)  */
static char why_shown[48];
/* standard messages as before (STRICT); the user slots (CQ POTA ..., free text; autoseq.h, ftx_pack_slot) */
static int pack(const char *m, uint8_t *a) { return ftx_pack(m, a, FTX_RULES_STRICT) && ftx_pack_slot(m, a); }
static int pack_ok(const char *m) { uint8_t a[10]; return pack(m, a); }
static void say(const char *t) { char l[64], *p = ps(l, "> "); cpy(p, t, 60); icap_decode_out(l); log_line(l); }
static void show_why(void) { if (A.why[0] && !eq(A.why, why_shown)) { cpy(why_shown, A.why, sizeof why_shown); say(A.why); } }
static void set_line(void)                              /* the line a touch on which opens AUTOSET.APP (FT8.CFG)     */
{
    static const char *const M[3] = { "MANUAL", "SEMI-AUTO", "FULL AUTO" };
    char l[64], *p = ps(l, "SET: "); p = ps(p, M[A.c.mode % 3]); p = ps(p, ", "); p = pu(p, A.c.tries);
    p = ps(p, " tries - touch for SETTINGS"); icap_decode_out(l);
}
static void offer(void)                                 /* manual step: "TX? msg", a touch on it sends it once       */
{
    if (!A.tx[0]) return;
    char l[48], *p = ps(l, "TX? "); ps(p, A.tx); icap_decode_out(l);
}
/* a touched decode line "HHMMSS SNR DT FREQ ~  MESSAGE[ |marks]" */
static void on_touch(const char *line)
{
    if (pre(line, "SET:")) { bicat_app_start("AUTOSET.APP"); return; }
    if (line[0] == 'T' && line[1] == 'X' && line[2] == '?') {    /* confirm: grant for the step's period             */
        if (!A.tx[0]) return;
        char r[32]; vread(A.tx_par ? "@QTX1" : "@QTX0", r, sizeof r);
        int ms = atoi_(field(r, "r"));
        if (r[0] && ms >= 0) { uint32_t now; if (!ms_of_day(&now)) tx_period = (now + (uint32_t)ms + 500u) / PERIOD_MS; }
        else say(as_why(as_gate(1)));
        return;
    }
    char w[10][14]; int n = words(line, w);
    if (n < 7 || !me[0] || !grid4[0]) return;
    uint32_t hhmmss = (uint32_t)atoi_(w[0]);
    uint32_t s = hhmmss / 10000u * 3600u + hhmmss / 100u % 100u * 60u + hhmmss % 100u;
    const char *m = line; for (int k = 0; k < 5 && *m; k++) { while (*m == ' ') m++; while (*m && *m != ' ') m++; }
    A.tx_hz = 1500;
    if (as_touch(&A, m, atoi_(w[1]), atoi_(w[3]), (int)((s / 15u) & 1u)) == 0) offer();
    else say(A.why[0] ? A.why : "TX? not sent: standard calls only (FT8 types 1/2)");
}

/* ---------------------------------------------------------------- audio, capture, decode */
static int16_t ab[256];                                /* audio block: pump()'s reads, transmit()'s writes (never both:
                                                          transmit calls pump only between full blocks)              */
static uint32_t fed;                                   /* samples fed into the current capture                        */
static void cap_start(int b, uint32_t period)
{
    ftx_rx_reset(&RX[b]); cap = b; cap_period[b] = period; ready[b] = 0; fed = 0;
}
static void feed(const int16_t *x, int n)
{
    ftx_rx_feed(&RX[cap], x, n); fed += (uint32_t)n;
    if (RX[cap].n >= CAP_BB) ready[cap] = 1;
}
static void fill_to_now(void)                          /* the ring overran: silence up to now keeps the time base     */
{
    static const int16_t zero[160]; uint32_t ms;
    if (cap < 0 || ready[cap] || ms_of_day(&ms) || ms / PERIOD_MS != cap_period[cap]) return;
    uint32_t want = ms % PERIOD_MS * 8u;
    while (fed < want && !ready[cap]) feed(zero, want - fed > 160u ? 160 : (int)(want - fed));
}
static void pump(void)                                 /* drain the receive ring into the capture                      */
{
    for (;;) {
        int n = icap_audio_read(ab, 256);
        if (n == 0) break;
        if (n < 0) { if (n == ICAP_E_OVERRUN) { fill_to_now(); continue; } break; }
        if (cap >= 0 && !ready[cap]) feed(ab, n);
    }
}
/* period boundary: start the next capture unless we transmit then or no buffer is free */
static int busy_buf = -1;
static void tick_capture(void)
{
    uint32_t ms; if (ms_of_day(&ms)) return;
    uint32_t per = ms / PERIOD_MS, pos = ms % PERIOD_MS;
    if (cap >= 0 && cap_period[cap] == per) return;
    if (cap >= 0 && !ready[cap]) ready[cap] = RX[cap].n > CAP_BB / 2;    /* a short capture (it started late)         */
    cap = -1;
    if (per == tx_period || pos > 4000u) return;                          /* our transmission / too late for this one */
    for (int b = 0; b < nbuf; b++) if (b != busy_buf && !ready[b]) { cap_start(b, per); return; }
}
/* between candidates: keep the audio flowing (two buffers: into the next capture; one buffer: drain the old period's
 * tail, then leave the new period's start in B-ICAT's ring, 0.5..1 s), stop for our transmission */
static int poll_cb(void *arg)
{
    (void)arg; uint32_t ms; if (ms_of_day(&ms)) return 0;
    if (nbuf > 1) { pump(); tick_capture(); }
    else if (busy_buf >= 0 && ms / PERIOD_MS == cap_period[busy_buf]) pump();
    if (icap_should_stop()) return 1;
    return tx_period != 0xffffffffu && (tx_period * PERIOD_MS > ms) && tx_period * PERIOD_MS - ms < 300u;
}
ARM_FN static void decode(int b)
{
    busy_buf = b; W.poll = poll_cb; W.poll_arg = 0;
    int n = ftx_decode(&RX[b], &W, D, NDEC, &HT, 0);
    busy_buf = -1; ready[b] = 0;
    uint32_t s = cap_period[b] * 15u;
    for (int i = 0; i < n; i++) {
        char l[72], v[16], *p = l;
        p = p2(p, s / 3600u % 24u); p = p2(p, s / 60u % 60u); p = p2(p, s % 60u); *p++ = ' ';
        pi_(v, ftx_lrintf(D[i].snr)); p = pad(p, v, 3); *p++ = ' ';
        { int d10 = ftx_lrintf(D[i].dt * 10.f); char *q = v; if (d10 < 0) { *q++ = '-'; d10 = -d10; } q = pu(q, (uint32_t)d10 / 10u); *q++ = '.'; *q++ = (char)('0' + d10 % 10); *q = 0; }
        p = pad(p, v, 4); *p++ = ' ';
        pu(v, (uint32_t)ftx_lrintf(D[i].freq)); p = pad(p, v, 4); p = ps(p, " ~  "); ps(p, D[i].msg);
        log_line(l);
        int fd = icap_open("@SPOT", ICAP_O_WRITE);
        if (fd >= 0) { icap_write(fd, l + 7, (uint32_t)slen(l + 7)); icap_close(fd); }   /* SNR DT FREQ ~ MSG */
        { char mk[24]; as_mark(&A, D[i].msg, mk, sizeof mk); if (mk[0]) { int k = slen(l); if (k < 66) { l[k++] = ' '; l[k++] = '|'; cpy(l + k, mk + 1, 72 - k); } } }
        icap_decode_out(l);                                       /* the list line, with " |DX 9120km wkd" marks  */
        as_rx(&A, D[i].msg, ftx_lrintf(D[i].snr), ftx_lrintf(D[i].freq), (int)(cap_period[b] & 1u));
    }
    uint8_t st = A.st; char was[40]; cpy(was, A.tx, sizeof was);
    as_slot_end(&A);
    if (!cq_was && A.st >= AS_S_CALL && A.st <= AS_S_END && (st != A.st || !eq(was, A.tx))) offer();   /* manual: next step */
    show_why();
    log_flush();
}

/* ---------------------------------------------------------------- ABOUT (a touch on the list's ABOUT line) */
#define VER "1.0"
/* Drawn in the decoder panel (480 x 120) instead of B-ICAT's list until a touch, EXIT or 20 s. Closed by a touch that
 * B-ICAT counts in @QSO, NOT by bicat_input_get (the first call makes B-ICAT queue every panel touch for the app from
 * then on, API 9, and the list went deaf: the JT4 / PI4 bug of 2026-12-11). No full-screen variant: screen_open still
 * leaves the panel listening for the app (runtime open item, docs/testing/2026-12-11/MATRIX.md). No QR code: the
 * encoder and its matrix (~7 KB) do not fit FT8's 80 KB app window; the manual's address is shown as text. */
static void about(void)
{
    static const char *const T[] = { "15 s periods. Touch a decode to answer;", "CQ / BCN on the panel (tx=1). SET line:",
                                     "manual / semi / full auto, filters,", "cooldown, rest. Own FT8/FT4 core." };
    struct bicat_gfx g; struct gfx_surf s;
    static const char U[] = "billytech.org/ham/icom/ic705/ft8";
    if (bicat_gfx_open(&g) != 0) { icap_decode_out(U); return; }
    s.px = g.px; s.w = g.w; s.h = g.h; s.stride = g.stride;
    gfx_px bg = GFX_ARGB(0xff, 0x10, 0x14, 0x18), acc = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e), tx = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0);
    gfx_fill(&s, 0, 0, s.w, s.h, bg);
    gfx_text(&s, 6, 1, "ABOUT FT8 " VER, GFX_FONT_S, acc);
    for (int i = 0; i < 4; i++) gfx_text(&s, 6, 24 + 18 * i, T[i], GFX_FONT_S, tx);
    gfx_text(&s, 6, 100, U, GFX_FONT_S, acc);
    bicat_gfx_present();
    char q[96]; uint32_t t0 = icap_ticks(), n0 = 0; int done = 0;
    if (vread("@QSO", q, sizeof q) > 0) n0 = (uint32_t)atoi_(field(q, "n"));
    while (!done && !icap_should_stop() && icap_ticks() - t0 < 20000u) {
        if (vread("@QSO", q, sizeof q) > 0 && (uint32_t)atoi_(field(q, "n")) != n0) done = 1;   /* a touch B-ICAT took */
        pump(); icap_sleep_ms(50);
    }
    bicat_gfx_close();
}

/* ---------------------------------------------------------------- transmit (blocking, 8 kHz, starts 0.5 s into the period) */
static int transmit(const char *msg, int beacon)
{
    uint8_t a[10], tones[FTX_MAXNN];
    if (pack(msg, a)) { say("TX: cannot encode that message"); return -1; }
    ftx_tones(FTX_FT8, a, tones);
    if (beacon) { int r = icap_tx_begin(); if (r < 0) return r; }       /* beacon: the radio keys at the period start */
    int16_t *buf = ab; int k = 0, err = 0;
    for (int i = 0; i < 4000 && !err; i++) { buf[k++] = 0; if (k == 256) { if (icap_tx_write(buf, k) < 0) err = 1; k = 0; } }
    struct ftx_synth S; ftx_synth_init(&S, 0, RX[0].pulse, FTX_FT8, tones, 0.f, 8000.f);
    S.f0 = (float)txhz;
    for (int i = 0; i < S.total && !err; i++) {
        float e, ph = ftx_synth_next(&S, &e), sn, cs; ftx_sincos_turn(ph, &sn, &cs);
        buf[k++] = (int16_t)ftx_lrintf(sn * e * TX_AMP);
        if (k == 256) { if (icap_tx_write(buf, k) < 0 || icap_should_stop()) err = 1; k = 0; pump(); }
    }
    if (!err && k) icap_tx_write(buf, k);
    icap_tx_end();
    char l[64], *p = l; uint32_t ms = 0; ms_of_day(&ms); uint32_t s = ms / 1000u / 15u * 15u;
    p = p2(p, s / 3600u % 24u); p = p2(p, s / 60u % 60u); p = p2(p, s % 60u); p = ps(p, " TX "); p = pu(p, (uint32_t)txhz); p = ps(p, " ~  "); ps(p, msg);
    log_line(l);
    return err ? -1 : 0;
}

ARM_FN int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (bicat_present()) bicat_audio_set_rate(8000);
    { char t[32]; vread("@MYCALL", t, sizeof t); for (int i = 0; t[i] && i < 11 && t[i] > ' '; i++) { me[i] = t[i]; me[i + 1] = 0; }
      vread("@MYLOC", t, sizeof t); for (int i = 0; t[i] && i < 6 && t[i] > ' '; i++) { loc[i] = (char)(t[i] >= 'a' && t[i] <= 'z' ? t[i] - 32 : t[i]); loc[i + 1] = 0; }
      cpy(grid4, loc, 5); for (int i = 0; me[i]; i++) if (me[i] >= 'a' && me[i] <= 'z') me[i] = (char)(me[i] - 32); }
    uint32_t tab_at = 0;                                        /* autoseq's station table: 1 KB at the heap's end */
    /* heap: baseband buffers (2 x 46720 bytes x 2 + scales) and the channel */
    uint32_t bb = (uint32_t)CAP_BB * 2u, sc = (uint32_t)(CAP_BB / FTX_BLK + 1) * 4u, zb = (uint32_t)FTX_NZ * 4u;
    uint8_t *h = (uint8_t *)icap_heap(); uint32_t hs = icap_heap_size();
    uint32_t rs = ((uint32_t)sizeof(struct ftx_rx) + 7u) & ~7u;
    if (!h || hs < bb + sc + zb + rs) { icap_set_line(0, "FT8: needs t2exec=1 (decoder heap)"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    nbuf = hs >= 2u * (bb + sc + rs) + zb ? 2 : 1;
    W.z = (int16_t *)h; h += zb; RX = (struct ftx_rx *)h; h += (uint32_t)nbuf * rs;
    for (int b = 0; b < nbuf; b++) { ftx_rx_init(&RX[b], FTX_FT8, (int8_t *)h, (float *)(h + bb), CAP_BB); h += bb + sc; }
    ftx_hash_clear(&HT);
    {   uint8_t *h0 = (uint8_t *)icap_heap(); tab_at = (uint32_t)(h - h0 + 7u) & ~7u;
        uint32_t left = hs > tab_at ? hs - tab_at : 0u; if (left > 1024u) left = 1024u;
        char cb[768]; struct as_cfg c; as_cfg_load(&c, "FT8.CFG", cb, sizeof cb);
        as_init(&A, cb, me, loc, "FT8", "", AS_FT, left >= 64u ? h0 + tab_at : 0, left); A.pack_ok = pack_ok;
        icap_decode_out("ABOUT FT8 " VER); set_line(); }
    char qs[96]; uint32_t last_q = 0;
    while (!icap_should_stop()) {
        tick_capture(); pump();
        for (int b = 0; b < nbuf; b++) if (ready[b]) { decode(b); tick_capture(); }
        uint32_t ms; if (ms_of_day(&ms)) { icap_sleep_ms(10); continue; }
        uint32_t per = ms / PERIOD_MS, pos = ms % PERIOD_MS;
        if (icap_ticks() - last_q >= 200u) {            /* touches on the decode list                                 */
            last_q = icap_ticks();
            if (vread("@QSO", qs, sizeof qs) > 0) {
                uint16_t n = (uint16_t)atoi_(field(qs, "n"));
                if (n != taps) {
                    taps = n; const char *t = field(qs, "t");
                    if (pre(t, "ABOUT ")) { about(); if (vread("@QSO", qs, sizeof qs) > 0) taps = (uint16_t)atoi_(field(qs, "n")); continue; }
                    on_touch(t);
                }
                char tx[96]; vread("@TX", tx, sizeof tx);
                int beacon = atoi_(field(tx, "beacon")), owner = atoi_(field(tx, "owner")), cq = atoi_(field(qs, "cq"));
                if (owner && (A.st != AS_S_IDLE || tx_period != 0xffffffffu)) { tx_period = 0xffffffffu; as_halt(&A); say("STOP: automation halted"); }
                /* the panel's CQ arm = START (full auto: search first) and the owner's consent to send without a touch;
                 * disarming it ends the automation. B-ICAT keeps the half of the first CQ grant: autoseq stays in it. */
                if (cq && !cq_was) { A.tx_hz = 1500; as_start(&A); set_line(); }
                if (!cq && cq_was) { as_halt(&A); cq_par = 2; }
                cq_was = (uint8_t)cq; A.par_fixed = cq ? cq_par : 2;
                if (cq && !beacon && tx_period == 0xffffffffu && pos > 13500u) {
                    A.tx_hz = 1500;
                    if (as_want_tx(&A, (int)((per + 1u) & 1u))) {
                        char r[32]; vread("@QTXC", r, sizeof r); int g = atoi_(field(r, "r"));
                        if (r[0] && g >= 0 && g < 3000) { tx_period = per + 1u; cq_par = (uint8_t)((per + 1u) & 1u); }
                        else { int why = as_gate(1); as_sent(&A, 0); if (!eq(as_why(why), why_shown)) { cpy(why_shown, as_why(why), sizeof why_shown); say(why_shown); } }
                    }
                    show_why();
                }
                if (beacon && tx_period == 0xffffffffu && pos > 13500u) tx_period = per + 1u;   /* BCN: every period     */
                if (tx_period == per + 1u && pos > 14300u) {   /* our period is next: transmit (blocks until done)     */
                    char m[40];
                    if (beacon) { char *p = ps(m, "DE "); p = ps(p, me); *p++ = ' '; ps(p, grid4); txhz = 1500; transmit(m, 1); }
                    else if (A.tx[0]) {
                        int go = 1;
                        if (!cq) { A.tx_hz = 1500; go = as_want_tx(&A, A.tx_par); }   /* a touched TX? step (attempts, Hz) */
                        if (go) {
                            cpy(m, A.tx, sizeof m); txhz = A.tx_hz;
                            int was = A.logged, ok = transmit(m, 0) == 0;
                            as_sent(&A, ok);
                            if (A.logged && !was) { why_shown[0] = 0; if (A.c.stats) { char t[64]; as_stats(&A, t, sizeof t); say(t); } }
                        }
                        show_why();
                    }
                    tx_period = 0xffffffffu; log_flush();
                }
            }
        }
        icap_sleep_ms(10);
    }
    return 0;
}
