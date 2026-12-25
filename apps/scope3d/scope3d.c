/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the shared FT8 / FT4 core (apps/common/ftx_*.h: QEX July/August 2020, Franke, Somerville,
 * Taylor); Wright 1973, floating horizon (apps/common/horizon3d.h); Cooley-Tukey FFT (s3d_spec.h). No transmit.
 *
 * SCOPE3D - a 3D band scope of the receive audio, half screen in the panel under Icom's scope (B-ICAT API 20
 * scope_panel; docs/superpowers/specs/2026-12-24-eight-features-design.md section 3, v1).
 *   sweeps    a 1,024-point FFT of the 8 kHz receive audio every 128 ms, 0 .. 3,500 Hz (s3d_spec.h); the last 20 / 40 /
 *             60 in perspective, newest in front, older ones rising and fading to the back (horizon3d.h)
 *   labels    FT8 (or FT4) decodes of the same audio (the own core, as FT8.APP / FT4.APP): the sending station's call
 *             over its signal on the front sweep, travelling back with that sweep (s3d_label.h)
 *   touch     left third: tilt (3 angles); right third: depth; a call: its decode line; hold 0.7 s: SETTINGS (mode
 *             FT8 / FT4, source, colours, SAVE to SCOPE3D.CFG); EXIT: quit
 *   logs      every decode to B-ICAT's daily log (decode_out "FT8 ...") and SPOTS.TXT (@SPOT), as FT4.APP
 *   source    AUDIO (v1), RADIO (v2: Icom's own sweep of the scope's window, B-ICAT API 34 scope_read) or WIDE (v2: the
 *             whole scope band of the dial, stitched from 995 kHz windows the runtime's window service steps across Icom's
 *             Fixed scope, scope_win; s3d_radio.h). RADIO / WIDE show their span in the title; calls sit at dial + tone.
 *             Without the services (an older runtime) the app stays on AUDIO and says why.
 * Memory: classic 12 KB stack (BICAT.CFG t2exec=1: the 248 KB heap). Heap: the sweeps (31 KB), FFT (14 KB), channel
 * (12 KB) and two period buffers (96 KB each; one when the heap is smaller). Window (bss): the decoder work (27 KB),
 * the receivers and the decodes, so that two period buffers fit (decode one period while the next is captured). */
#include "bicat.h"
#pragma GCC push_options
#pragma GCC target("thumb")                            /* cold: message unpacking text, app window room              */
#include "../common/ftx_pack.h"
#pragma GCC pop_options
#include "../common/ftx_modem.h"
#include "../common/ftx_mem.h"
#include "gfx.h"
#pragma GCC target("thumb")                                /* the app's own code: Thumb-2 (window room); the decode
                                                           path and app_main stay ARM (target("arm") below)     */
#define ARM_FN __attribute__((target("arm")))
#include "s3d_draw.h"
#include "s3d_radio.h"

#define VERSION "2.0"
#define LONG_MS 700u
#define NDEC 40
#define CAP_MAX 46720                                  /* FT8: 14.6 s at 3200 Hz (FT4: 30000 at 4000 Hz)              */

static struct bicat_gfx G; static struct gfx_surf GS;
static struct s3d_view *S; static struct s3d_spec *P;                 /* heap                                   */
static struct ftx_work WK, *W = &WK; static struct ftx_dec D[NDEC];    /* bss: so the heap has room for two      */
static struct ftx_rx RX[2]; static uint8_t *BB[2];                     /* period buffers (decode while capturing)  */ static int nbuf, cap = -1, busy_buf = -1;
static struct ftx_hashtab HT;
static uint32_t cap_period[2], fed; static uint8_t ready[2];
static uint32_t sec_ms, last_sec = 99;
static int quit, dirty = 1, want_mode = -1;
static uint8_t tr[S3D_NB];
static int16_t ab[256];
static struct bicat_sweep *SW; static struct s3d_wide *WD;            /* heap (v2 sources)                        */
static int src_ok, cfg_src;                                            /* bit S3D_SRC_*: offered by this runtime   */
static uint32_t sw_seq, t_push, t_step; static int w_skip;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *pi_(char *p, int v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (uint32_t)v); }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int num(const char *p) { int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }

/* ---------------------------------------------------------------- settings (SCOPE3D.CFG) */
static void cfg_load(void)
{
    static char b[256];
    int fd = icap_open("SCOPE3D.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char sv = *e; *e = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && *l != '#') {
            *v++ = 0;
            if (seq(l, "mode")) S->mode = seq(v, "FT4");
            else if (seq(l, "tilt")) { int t = num(v); if (t >= 1 && t <= 3) S->tilt = t - 1; }
            else if (seq(l, "depth")) { int d = num(v); for (int i = 0; i < 3; i++) if (d == S3D_DEPTHS[i]) S->depth_i = i; }
            else if (seq(l, "colours")) { int c = num(v); if (c >= 0 && c < S3D_NCOL) S->col = c; }
            else if (seq(l, "source")) cfg_src = seq(v, "WIDE") ? S3D_SRC_WIDE : seq(v, "RADIO") ? S3D_SRC_RADIO : S3D_SRC_AUDIO;
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int cfg_save(void)
{
    char b[200], *p = ps(b, "# SCOPE3D settings (written by SCOPE3D's SETTINGS). mode FT8|FT4, tilt 1-3, depth 20|40|60, colours 0-2, source AUDIO|RADIO|WIDE\r\n");
    p = ps(p, "mode="); p = ps(p, S->mode ? "FT4" : "FT8"); p = ps(p, "\r\ntilt="); p = pu(p, (uint32_t)S->tilt + 1u);
    p = ps(p, "\r\ndepth="); p = pu(p, (uint32_t)s3d_depth(S)); p = ps(p, "\r\ncolours="); p = pu(p, (uint32_t)S->col);
    p = ps(p, "\r\nsource="); p = ps(p, S->src == S3D_SRC_WIDE ? "WIDE" : S->src ? "RADIO" : "AUDIO"); p = ps(p, "\r\n");
    int fd = icap_open("SCOPE3D.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd);
    return w == p - b ? 0 : -1;
}
static void say(const char *t, uint32_t ms) { int i = 0; for (; t[i] && i < 63; i++) S->status[i] = t[i]; S->status[i] = 0; S->status_until = icap_ticks() + ms; dirty = 1; }

/* ---------------------------------------------------------------- time, capture */
static uint32_t period_ms(void) { return S->mode ? 7500u : 15000u; }
static int cap_bb(void) { return S->mode ? 30000 : CAP_MAX; }
static int ms_of_day(uint32_t *ms)
{
    struct icap_time t; if (icap_clock_now(&t)) return -1;
    if (t.sec != last_sec) { last_sec = t.sec; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = ((uint32_t)t.hour * 3600u + t.min * 60u + t.sec) * 1000u + fr;
    return 0;
}
static void rx_setup(void)                              /* (re)start the receivers for the current mode               */
{
    uint32_t bb = (uint32_t)CAP_MAX * 2u;
    for (int b = 0; b < nbuf; b++) { ftx_rx_init(&RX[b], S->mode ? FTX_FT4 : FTX_FT8, (int8_t *)BB[b], (float *)(BB[b] + bb), cap_bb()); ready[b] = 0; }
    cap = -1; ftx_hash_clear(&HT);
}
static void cap_start(int b, uint32_t per) { ftx_rx_reset(&RX[b]); cap = b; cap_period[b] = per; ready[b] = 0; fed = 0; }
static void feed(const int16_t *x, int n) { ftx_rx_feed(&RX[cap], x, n); fed += (uint32_t)n; if (RX[cap].n >= cap_bb()) ready[cap] = 1; }
static void fill_to_now(void)                           /* the ring overran: silence up to now keeps the time base    */
{
    static const int16_t zero[160]; uint32_t ms;
    if (cap < 0 || ready[cap] || ms_of_day(&ms) || ms / period_ms() != cap_period[cap]) return;
    uint32_t want = ms % period_ms() * 8u;
    while (fed < want && !ready[cap]) feed(zero, want - fed > 160u ? 160 : (int)(want - fed));
}
static void pump(void)                                  /* the receive ring -> the capture and the sweeps             */
{
    for (;;) {
        int n = icap_audio_read(ab, 256);
        if (n == 0) break;
        if (n < 0) { if (n == ICAP_E_OVERRUN) { fill_to_now(); continue; } break; }
        if (cap >= 0 && !ready[cap]) feed(ab, n);
        for (int u = 0; u < n; ) { int done; u += s3d_spec_feed(P, ab + u, n - u, tr, &done); if (done && !S->src) { s3d_push(S, tr); dirty = 1; } }
    }
}
static void tick_capture(void)
{
    uint32_t ms; if (ms_of_day(&ms)) return;
    uint32_t per = ms / period_ms(), pos = ms % period_ms();
    if (cap >= 0 && cap_period[cap] == per) return;
    if (cap >= 0 && !ready[cap]) ready[cap] = RX[cap].n > cap_bb() / 2;  /* a short capture (it started late)          */
    cap = -1;
    if (pos > period_ms() * 4u / 15u) return;                            /* too late for this period                 */
    for (int b = 0; b < nbuf; b++) if (b != busy_buf && !ready[b]) { cap_start(b, per); return; }
}

/* ---------------------------------------------------------------- v2 sources: RADIO and WIDE (API 34) */
static void zero_acc(void) { for (int b = 0; b < S3D_NB; b++) WD->acc[b] = 0; }
static int32_t dial_hz(void) { const struct bicat_stats *st = bicat_stats(); return st ? (int32_t)st->freq_hz : 0; }
static void w_request(void) { bicat_scope_win(s3d_wide_centre(WD, WD->i), S3D_WHALF); w_skip = 1; t_step = icap_ticks(); }
static void set_source(int s)
{
    if (s && !(src_ok >> s & 1)) { say(s == S3D_SRC_WIDE ? "WIDE needs B-ICAT API 34 (scope_win): AUDIO" : "RADIO needs B-ICAT API 34 (scope_read): AUDIO", 4000); s = S3D_SRC_AUDIO; }
    if (S->src == S3D_SRC_WIDE && s != S3D_SRC_WIDE) bicat_scope_win(0, 0);   /* the user's scope settings back */
    S->src = s; S->have = 0; S->f0 = S->f1 = 0; WD->n = 0; t_step = icap_ticks() - 1000u;
    if (s) { if (bicat_scope_read(SW) == -2) say("Icom's scope is off: press M.SCOPE", 4000); sw_seq = SW->seq; }
    else bicat_scope_read(0);
    dirty = 1;
}
static void radio_poll(void)
{
    if (!S->src) return;
    uint32_t now = icap_ticks();
    if (S->src == S3D_SRC_WIDE) {
        struct bicat_cap c;
        if (WD->n && bicat_probe(BICAT_F_SCOPE, &c) == 0 && c.cur >= BICAT_SW_REFUSED) {
            if (c.cur == BICAT_SW_REFUSED) { say("WIDE: Icom refused the window: RADIO", 4000); set_source(S3D_SRC_RADIO); return; }
            say(c.cur == BICAT_SW_TX ? "WIDE paused: transmitting" : "WIDE: the dial left the band", 3000);
            WD->n = 0; t_step = now;                                         /* plan again in 1 s                   */
        }
        if (!WD->n) {
            if (now - t_step < 1000u) return;
            if (!s3d_wide_plan(WD, (uint32_t)dial_hz())) { say("WIDE: the dial is in no scope band: RADIO", 4000); set_source(S3D_SRC_RADIO); return; }
            S->f0 = WD->lo; S->f1 = WD->hi; zero_acc(); w_request(); dirty = 1; return;
        }
        if (now - t_step > 3000u) w_request();                             /* no sweep of the window in 3 s: again */
    }
    uint32_t q = SW->seq;
    if (q == sw_seq || (q & 1)) return;
    sw_seq = q;
    uint32_t *raw = WD->raw;                                               /* a stable copy (seqlock), in the heap  */
    for (int i = 0; i < 238; i++) raw[i] = SW->raw[i];
    int32_t cen = SW->cen_hz, half = SW->half_hz; int win = SW->win;
    if (SW->seq != q) return;                                              /* overwritten while copying            */
    S->dial = dial_hz();
    if (S->src == S3D_SRC_RADIO) {
        if (now - t_push < 100u) return;
        t_push = now; S->f0 = cen - half; S->f1 = cen + half;
        zero_acc(); s3d_acc(WD->acc, S->f0, S->f1, cen, half, raw); s3d_acc_levels(WD->acc, tr); s3d_push(S, tr); dirty = 1;
        return;
    }
    if (!win || cen != s3d_wide_centre(WD, WD->i) || half != S3D_WHALF) return;   /* not this step's window yet  */
    if (w_skip) { w_skip = 0; return; }                                    /* the first sweep after a move: dropped */
    s3d_acc(WD->acc, WD->lo, WD->hi, cen, half, raw);
    if (++WD->i >= WD->n) { s3d_acc_levels(WD->acc, tr); s3d_push(S, tr); dirty = 1; zero_acc(); WD->i = 0; }
    if (WD->n > 1) w_request(); else t_step = now;
}

/* ---------------------------------------------------------------- input and drawing */
static int down, long_done; static uint32_t t_down; static int down_x, down_y;
static void tap(int x, int y)
{
    if (S->settings) {
        int b = s3d_btn_at(x, y);
        if (b == 0) want_mode = !S->mode;
        else if (b == 1) set_source((S->src + 1) % 3);
        else if (b == 2) { S->col = (S->col + 1) % S3D_NCOL; s3d_colours(S); }
        else if (b == 3) say(cfg_save() == 0 ? "Saved to SCOPE3D.CFG" : "SD card: not saved", 3000);
        else if (b == 4) S->settings = 0;
        dirty = 1; return;
    }
    int l = s3d_hit(S->box, S->nbox, x, y);
    if (l >= 0) { say(S->L.l[l].line, 6000); return; }
    if (y < S3D_TOP) { say("SCOPE3D " VERSION ": left tilt, right depth, hold settings", 4000); return; }
    if (x < S3D_W / 3) { S->tilt = (S->tilt + 1) % H3D_NTILT; s3d_view_setup(S); }
    else if (x >= S3D_W * 2 / 3) { S->depth_i = (S->depth_i + 1) % 3; s3d_view_setup(S); }
    dirty = 1;
}
static void input(void)
{
    struct bicat_input e;
    while (bicat_input_get(&e)) {
        if ((e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) || (e.type == BICAT_IN_CHAR && e.code == 0x1b)) { quit = 1; return; }
        if (e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_PANEL)) { down = 1; long_done = 0; t_down = icap_ticks(); down_x = e.x - G.x; down_y = e.y - G.y; }
        else if (e.type == BICAT_IN_TOUCH_UP && down) { down = 0; if (long_done) { S->settings = !S->settings; dirty = 1; } else tap(down_x, down_y); }
    }
    if (down && !long_done && icap_ticks() - t_down >= LONG_MS) { long_done = 1; say(S->settings ? "release: close SETTINGS" : "release for SETTINGS", 1500); }
}
static uint32_t t_draw;
static void service(void)                               /* input + a redraw at most every 100 ms                       */
{
    input();
    uint32_t now = icap_ticks();
    if (S->status[0] && (int32_t)(S->status_until - now) <= 0) { S->status[0] = 0; dirty = 1; }
    if (!dirty || now - t_draw < 100u) return;
    t_draw = now; dirty = 0;
    uint32_t ms; S->clock[0] = 0;
    if (!ms_of_day(&ms)) { uint32_t left = (period_ms() - ms % period_ms() + 999u) / 1000u; char *p = ps(S->clock, "next 0:"); p2(p, left); }
    s3d_lab_expire(&S->L, S->sweep, 2u * period_ms() / 128u);
    s3d_draw(S, &GS, now);
    bicat_gfx_present();
}

/* ---------------------------------------------------------------- decode */
static int poll_cb(void *arg)                           /* between candidates: audio, sweeps and the screen go on     */
{
    (void)arg; pump(); radio_poll();
    if (nbuf > 1) tick_capture();
    service();
    return quit || icap_should_stop() || want_mode >= 0;
}
ARM_FN static void decode(int b)
{
    busy_buf = b; W->poll = poll_cb; W->poll_arg = 0;
    int n = ftx_decode(&RX[b], W, D, NDEC, &HT, 0);
    busy_buf = -1; ready[b] = 0;
    uint32_t s = cap_period[b] * period_ms() / 1000u;
    for (int i = 0; i < n; i++) {
        char l[72], f[24], *p = f;                       /* "SNR DT FREQ" as FT4.APP: SNR in dB / 2500 Hz              */
        int snr = ftx_lrintf(D[i].snr), hz = ftx_lrintf(D[i].freq), dt10 = ftx_lrintf(D[i].dt * 10.f);
        { int v = snr < 0 ? -snr : snr, w = (v < 10 ? 1 : 2) + (snr < 0); while (w++ < 3) *p++ = ' '; p = pi_(p, snr); *p++ = ' '; }
        if (dt10 < 0) { *p++ = '-'; dt10 = -dt10; } else *p++ = '+';
        p = pu(p, (uint32_t)dt10 / 10u); *p++ = '.'; *p++ = (char)('0' + dt10 % 10); *p++ = ' '; p = pu(p, (uint32_t)hz);
        p = ps(l, S->mode ? "FT4 " : "FT8 "); p = p2(p, s / 3600u % 24u); p = p2(p, s / 60u % 60u); p = p2(p, s % 60u); *p++ = ' ';
        p = ps(p, f); p = ps(p, " ~  "); ps(p, D[i].msg);
        icap_decode_out(l);                                                  /* B-ICAT's daily log            */
        int fd = icap_open("@SPOT", ICAP_O_WRITE);                           /* SPOTS.TXT: "SNR DT FREQ ~  MSG"  */
        if (fd >= 0) { const char *q = l + 11; int k = 0; while (q[k]) k++; icap_write(fd, q, (uint32_t)k); icap_close(fd); }
        s3d_lab_add(&S->L, D[i].msg, l + 4, hz, snr, S->sweep);
        S->decodes++;
    }
    dirty = 1;
}

static void wait_exit(const char *a, const char *b)
{
    gfx_fill(&GS, 0, 0, S3D_W, GS.h, S3D_C_BG);
    gfx_text(&GS, 4, 20, a, GFX_FONT_S, S3D_C_ACC); gfx_text(&GS, 4, 40, b, GFX_FONT_S, S3D_C_DIM); bicat_gfx_present();
    while (!icap_should_stop()) { struct bicat_input e; while (bicat_input_get(&e)) if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) return; icap_sleep_ms(100); }
}

ARM_FN int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    icap_set_line(0, "SCOPE3D v" VERSION " - 3D audio scope, FT8 / FT4 calls");
    if (!bicat_present() || !BICAT_HAS(gfx_tab) || !BICAT_HAS(scope_panel) || bicat_gfx_open(&G) != 0 || G.format != BICAT_GFX_ARGB4444) {
        icap_set_line(1, "SCOPE3D: needs B-ICAT (API 26) and its panel");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    GS.px = G.px; GS.w = G.w; GS.h = G.h; GS.stride = G.stride;
    bicat_audio_set_rate(8000);
    /* heap: the sweeps, the FFT, the decoder work, the channel, the decodes, then one or two period buffers */
    uint32_t a8 = 7u;
#define TAKE(n) (h + (((uint32_t)(n) + a8) & ~a8))
    uint8_t *h0 = (uint8_t *)icap_heap(), *h = h0; uint32_t hs = icap_heap_size();
    uint32_t fixed = (((uint32_t)sizeof(struct s3d_view) + a8) & ~a8) + (((uint32_t)sizeof(struct s3d_spec) + a8) & ~a8) +
                     (((uint32_t)FTX_NZ * 4u + a8) & ~a8) + (((uint32_t)sizeof(struct bicat_sweep) + a8) & ~a8) +
                     (((uint32_t)sizeof(struct s3d_wide) + a8) & ~a8);
    uint32_t per = (((uint32_t)CAP_MAX * 2u + (uint32_t)(CAP_MAX / FTX_BLK + 1) * 4u) + a8) & ~a8;
    if (!h0 || hs < fixed + per) {
        char l[64], *p = ps(l, "SCOPE3D needs "); p = pu(p, (fixed + per + 1023u) / 1024u); p = ps(p, " KB of app heap, has "); p = pu(p, hs / 1024u); ps(p, " KB");
        wait_exit(l, "(BICAT.CFG t2exec=1)");
        bicat_gfx_close(); return 1;
    }
    S = (struct s3d_view *)h; h = TAKE(sizeof(struct s3d_view));
    P = (struct s3d_spec *)h; h = TAKE(sizeof(struct s3d_spec));
    W->z = (int16_t *)h; h = TAKE(FTX_NZ * 4u);
    SW = (struct bicat_sweep *)h; h = TAKE(sizeof(struct bicat_sweep));
    WD = (struct s3d_wide *)h; h = TAKE(sizeof(struct s3d_wide));
    nbuf = hs >= fixed + 2u * per ? 2 : 1;
    for (int b = 0; b < nbuf; b++) { BB[b] = h; h += per; }
    S->depth_i = 1; S->tilt = 1;
    cfg_load();
    s3d_view_setup(S); s3d_spec_init(P); rx_setup();
    {   struct bicat_cap c;                                                  /* v2 sources: what this runtime offers */
        if (BICAT_HAS(scope_read) && bicat_probe(BICAT_F_SCOPE, &c) == 0) {
            src_ok |= 1 << S3D_SRC_RADIO;
            if ((c.value & BICAT_SCOPE_WIN) && BICAT_HAS(scope_win)) src_ok |= 1 << S3D_SRC_WIDE;
        }
        set_source(cfg_src); }
    { char l[48], *p = ps(l, "heap "); p = pu(p, (uint32_t)(h - h0) / 1024u); p = ps(p, " KB, period buffers "); pu(p, (uint32_t)nbuf); icap_set_line(1, l); }
    bicat_scope_panel(1);                                                    /* stay shown under Icom's scope       */
    while (!quit && !icap_should_stop()) {
        if (want_mode >= 0) { S->mode = want_mode; want_mode = -1; rx_setup(); dirty = 1; }
        tick_capture(); pump(); radio_poll();
        for (int b = 0; b < nbuf; b++) if (ready[b] && want_mode < 0) { decode(b); tick_capture(); }
        service();
        icap_sleep_ms(10);
    }
    if (S->src == S3D_SRC_WIDE) bicat_scope_win(0, 0);                   /* (B-ICAT also does it at app end)     */
    bicat_scope_read(0);
    bicat_scope_panel(0);
    bicat_gfx_close();
    return 0;
}
