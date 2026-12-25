/* WSPR - B-ICAT WSPR-2 app: receive (every even minute, 1400-1600 Hz audio, down to about -33 dB SNR) and beacon
 * transmit. Same views as the B-ICAT decoder panel (title strip with mode and dial, BAND / VIEW / BCN / STOP, decode
 * list, waterfall view, full screen); the title text opens the shared ABOUT screen with the manual's QR code.
 * Decoder and encoder: apps/common/wspr_rx.h, wspr_msg.h, wspr_fec.h (own code, docs/rewrite/wspr.md).
 * Memory: the 114 s period store (64.8 KB) and one candidate's samples (10.7 KB) in the app heap (76 KB with the
 * 20 KB stack, so the full screen can open).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: see the headers above; UI after docs/APP_LAYOUT.md and the decoder views (docs/manual). */
#include "bicat.h"
#include "gfx.h"
#include "../common/marschat.h"
/* MarsChat (v1.1, gap G3): a WSPR frame whose 50 bits pass MarsChat's marker and CRC is kept as type 100, its 7
 * data bytes in m.grid, "MC" in m.call (the waterfall label), the bytes in hex in m.msg (the duplicate check) */
#define WSPR_MC_TYPE 100
struct wspr_msg;
static int mc_unpack(const uint8_t d[7], struct wspr_msg *o);
#define WSPR_ALT_UNPACK mc_unpack
#include "../common/wspr_rx.h"
#include "../common/tone.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/wf.h"

/* the compiler's struct copies (no libc in apps) */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

#define VER "1.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x28, 0x3c, 0x58)
#define C_GRN  GFX_ARGB(0xff, 0x20, 0x90, 0x40)
#define C_RED  GFX_ARGB(0xff, 0xc0, 0x30, 0x20)
#define PERIOD_MS 120000u
#define MAXO 32
#define NL 16
#define BTN_W 56
#define NBTN 4

static struct view V; static struct gfx_surf S; static struct wf WF;
static struct wspr_rx R; static struct wspr_calls CT; static struct wspr_dec O[MAXO];
static char L[NL][64]; static uint8_t LT[NL]; static int nl, dirty = 1, view = 0, sel = -1;   /* view 0 LIST, 1 WF; V.half == 0: full */
static int quit, bcn, sending, abort_req, decoding, recording, periods, ndec, band_list, txhz = 1500, dbm = 37;
static uint32_t sec_ms, last_sec = 99, cur_period = 0xffffffffu, press_t0; static int press_band;
static char me[12], grid[8], msg[48];
static const uint32_t BANDS[] = { 1836600, 3568600, 7038600, 10138700, 14095600, 18104600, 21094600, 24924600, 28124600, 50293000, 144489000 };
static const char *const BNAME[] = { "160m", "80m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m", "2m" };
#define NBAND 11

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static char *pf(char *p, float v, int w, int dec)                /* fixed point, right-aligned in w characters     */
{
    char t[24], *q = t; int neg = v < 0; if (neg) v = -v;
    uint32_t sc = dec == 1 ? 10u : dec == 2 ? 100u : dec == 6 ? 1000000u : 1u;
    uint32_t x = (uint32_t)(v * (float)sc + 0.5f);
    if (neg && x) *q++ = '-';
    q = pu(q, x / sc);
    if (dec) { *q++ = '.'; uint32_t f = x % sc; for (uint32_t d = sc / 10u; d; d /= 10u) { *q++ = (char)('0' + f / d % 10u); } *q = 0; }
    int n = (int)(q - t); while (w-- > n) *p++ = ' ';
    return ps(p, t);
}
static void cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }

static int ms_of_day(uint32_t *ms)                                /* radio clock + the tick at the last second edge */
{
    struct icap_time t; if (icap_clock_now(&t)) return -1;
    if (t.sec != last_sec) { last_sec = t.sec; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = ((uint32_t)t.hour * 3600u + t.min * 60u + t.sec) * 1000u + fr;
    return 0;
}
static uint32_t dial(void) { struct icap_radio rs; return icap_radio_state(&rs) == 0 ? rs.freq_hz : 0; }
static void add_line(const char *s, int type) { cpy(L[nl % NL], s, 64); LT[nl % NL] = (uint8_t)type; nl++; dirty = 1; }
static int mc_unpack(const uint8_t d[7], struct wspr_msg *o)
{
    struct mc_frame f; if (!mc_parse(d, &f)) return 0;
    o->type = WSPR_MC_TYPE; o->call[0] = 'M'; o->call[1] = 'C'; o->call[2] = 0; o->hash = 0; o->dbm = 0;
    char *p = o->msg; *p++ = 'M'; *p++ = 'C'; *p++ = ' ';
    for (int i = 0; i < 7; i++) { o->grid[i] = (char)d[i]; *p++ = "0123456789ABCDEF"[d[i] >> 4]; *p++ = "0123456789ABCDEF"[d[i] & 15]; }
    *p = 0;
    return 1;
}
static struct mc_mon MC; static char mc_pre[24];               /* the line's time and SNR, set per decode       */
static void mc_line(void *ctx, float hz, const char *t)
{
    (void)ctx; (void)hz; char l[72], *p = l; const char *q = mc_pre; while (*q) *p++ = *q++;
    q = t; while (*q && p < l + 70) *p++ = *q++; *p = 0;
    add_line(l, 0);
    char g[80]; p = g; q = "WSPR "; while (*q) *p++ = *q++; q = l; while (*q && p < g + 78) *p++ = *q++; *p = 0;
    icap_decode_out(g);                                         /* the daily log (not SPOTS.TXT: no WSPR spot)  */
}

/* ---------------------------------------------------------------- screen */
static int rows(void) { return !V.half ? 5 : view ? 4 : 6; }
static int list_y(void) { return !V.half ? 152 : view ? 56 : 20; }
static int wf_on(void) { return !V.half || view; }
static void wf_setup(void) { if (wf_on()) wf_init(&WF, &S, 0, 34, W, V.half ? 20 : 108); }
static void draw(void)
{
    int wy = 34, wh = V.half ? 20 : 108;
    gfx_fill(&S, 0, 0, W, 18, C_BG);
    if (wf_on()) { gfx_fill(&S, 0, 18, W, 16, C_BG); gfx_fill(&S, 0, wy + wh, W, S.h - wy - wh, C_BG); }
    else gfx_fill(&S, 0, 18, W, S.h - 18, C_BG);
    char t[64], *p = ps(t, "WSPR ");
    uint32_t hz = dial(); p = pu(p, hz / 1000u); *p++ = '.'; pu(p, hz % 1000u / 100u);
    int te = gfx_text(&S, 4, 1, t, GFX_FONT_S, C_ACC);
    const char *st = sending ? "TX" : decoding ? "decoding" : bcn ? "BCN armed" : msg[0] ? msg : "";
    gfx_text(&S, te + 8, 1, st, GFX_FONT_S, sending ? C_RED : msg[0] && !bcn && !decoding ? C_DIM : C_ACC);
    gfx_hline(&S, 0, 17, W, C_ACC);
    static const char *const BL[NBTN] = { "BAND", "VIEW", "BCN", "STOP" };
    for (int b = 0; b < NBTN; b++) {
        int x = W - NBTN * (BTN_W + 4) + b * (BTN_W + 4);
        gfx_px c = (b == 0 && band_list) ? C_GRN : (b == 2 && bcn) ? C_RED : (b == 3 && sending) ? C_RED : C_BTN;
        gfx_fill(&S, x, 0, BTN_W, 16, c);
        const char *l = b == 1 && !V.half ? "HALF" : BL[b];
        gfx_text(&S, x + (BTN_W - gfx_text_w(l, GFX_FONT_S)) / 2, 0, l, GFX_FONT_S, C_TXT);
    }
    if (band_list) {                                              /* the band list over the decode area           */
        uint32_t cur = dial();
        gfx_fill(&S, 0, 18, W, 6 * 16 + 4, C_BG);
        for (int i = 0; i < NBAND; i++) {
            int x = (i / 6) * 240, y = 20 + (i % 6) * 16; uint32_t f = BANDS[i];
            int here = cur + 1000u > f && cur < f + 1000u;
            if (here) gfx_fill(&S, x, y, 236, 16, C_SEL);
            char l[24], *q = ps(l, BNAME[i]); while (q < l + 6) *q++ = ' ';
            q = pu(q, f / 1000000u); *q++ = '.'; { uint32_t r = f % 1000000u / 100u; *q++ = (char)('0' + r / 1000); *q++ = (char)('0' + r / 100 % 10); *q++ = (char)('0' + r / 10 % 10); *q++ = (char)('0' + r % 10); }
            ps(q, " MHz");
            gfx_text(&S, x + 6, y, l, GFX_FONT_S, here ? C_ACC : C_TXT);
        }
        gfx_text(&S, 248, 100, "touch a band", GFX_FONT_S, C_DIM);
        view_present(&V); dirty = 0; return;
    }
    if (wf_on()) {                                                 /* tags of the last period's decodes            */
        int used_end = -100;
        for (int i = 0; i < ndec && i < MAXO; i++) {
            int x = wf_x(&WF, O[i].freq); if (x <= used_end) continue;
            char c[12]; int k = 0; const char *m = O[i].m.call[0] ? O[i].m.call : "<...>";
            while (m[k] && k < 8) { c[k] = m[k]; k++; } c[k] = 0;
            gfx_vline(&S, x, 18, 16, C_ACC); gfx_text(&S, x + 2, 18, c, GFX_FONT_S, C_ACC);
            used_end = x + gfx_text_w(c, GFX_FONT_S) + 4;
        }
        if (!V.half) wf_scale(&WF, wy + wh, (float)txhz, C_BG, C_DIM, C_RED);
    }
    int n = nl < rows() ? nl : rows();
    for (int r = 0; r < n; r++) {
        int k = nl - n + r, y = list_y() + r * 16;
        if (k == sel) gfx_fill(&S, 0, y, W, 16, C_SEL);
        gfx_text(&S, 4, y, L[k % NL], GFX_FONT_S, LT[k % NL] == 2 ? C_ACC : LT[k % NL] == 1 ? C_DIM : C_TXT);
    }
    if (!V.half) {                                                 /* full screen: EXIT, TX settings, periods      */
        gfx_fill(&S, 4, 234, 112, 18, C_BTN); gfx_text(&S, 12, 235, "EXIT app", GFX_FONT_S, C_TXT);
        char f[48], *q = ps(f, "TX "); q = pu(q, (uint32_t)txhz); q = ps(q, " Hz  "); q = pu(q, (uint32_t)dbm); q = ps(q, " dBm  periods ");
        pu(q, (uint32_t)periods);
        gfx_text(&S, 130, 235, f, GFX_FONT_S, C_DIM);
    }
    view_present(&V); dirty = 0;
}
static void view_to(int half)
{
    if (view_open(&V, half)) return;
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); wf_setup(); dirty = 1;
}
static void about(void)
{
    static const char *const A[] = { "WSPR-2: 2 minute periods, 4-FSK.", "Decodes every even minute, 1400-1600 Hz",
                                     "audio (USB-D on the WSPR dial).", "BCN: beacon CALL LOC4 dBm, every other", "period (tx=1 in BICAT.CFG).",
                                     "Own decoder and encoder; MarsChat text." };
    int was_half = V.half;
    view_to(0); if (V.half) { view_to(was_half); return; }       /* ABOUT needs the full screen                 */
    about_show(&S, "WSPR", VER, "wspr", A, 6);
    view_to(was_half);
}

/* ---------------------------------------------------------------- input */
static void tune_band(uint32_t hz)
{
    int r = bicat_tune(hz, 2);
    if (r < 0) cpy(msg, r == ICAP_E_PERM ? "BAND: tune not allowed" : "BAND: tune failed", 48);
    dirty = 1;
}
static void band_next(void)
{
    uint32_t cur = dial(); int i = 0;
    while (i < NBAND && BANDS[i] <= cur + 1000u) i++;
    tune_band(BANDS[i < NBAND ? i : 0]);
}
static int handle(const struct bicat_input *e)                    /* 1 = redraw                                    */
{
    if (e->type == BICAT_IN_KEY && e->code == BICAT_KEYC_EXIT) { if (band_list) { band_list = 0; return 1; } quit = 1; abort_req = 1; return 0; }
    if (e->type == BICAT_IN_TOUCH_UP && press_band) { press_band = 0; if (icap_ticks() - press_t0 < 700u) band_next(); else band_list = 1; return 1; }
    if (e->type != BICAT_IN_TOUCH_DOWN) return 0;
    int y = view_y(&V, e), x = e->x;
    if (y < 0) return 0;
    if (band_list) {                                              /* the band list: touch a band, or elsewhere    */
        band_list = 0; int r = (y - 20) / 16, i = (x >= 240) * 6 + r;
        if (y >= 20 && r < 6 && i < NBAND && !sending) tune_band(BANDS[i]);
        return 1;
    }
    if (y < 18) {
        int b = (x - (W - NBTN * (BTN_W + 4))) / (BTN_W + 4);
        if (x < W - NBTN * (BTN_W + 4)) { if (!sending && !decoding) about(); return 1; }   /* title: ABOUT          */
        if (b == 0) { if (!sending) { press_band = 1; press_t0 = icap_ticks(); } return 0; }
        if (b == 1) {                                             /* VIEW: LIST -> WF -> full; HALF: back to WF    */
            if (sending) return 0;
            if (!V.half) { view = 1; view_to(1); }
            else if (view == 0) { view = 1; wf_setup(); }
            else { view_to(0); if (V.half) view = 0; }
            return 1;
        }
        if (b == 2) { bcn = !bcn; msg[0] = 0; if (bcn && (!me[0] || !grid[0])) { bcn = 0; cpy(msg, "BCN: set mycall= and locator=", 48); } return 1; }
        bcn = 0; abort_req = 1; cpy(msg, "stopped", 48); return 1;  /* STOP                                         */
    }
    if (!V.half && y >= 234 && x < 116) { quit = 1; abort_req = 1; return 0; }
    if (!V.half && y >= 34 && y < 150 && !sending) {              /* full screen: touch the waterfall = TX audio Hz */
        int f = x * 3000 / W; if (f < 1410) f = 1410; if (f > 1590) f = 1590; txhz = f; return 1;
    }
    int r = (y - list_y()) / 16, n = nl < rows() ? nl : rows();
    if (y >= list_y() && r < n) { sel = nl - n + r; return 1; }
    return 0;
}
static void pump(void)                                            /* audio to the waterfall, input, screen         */
{
    static int16_t ab[256]; int n; struct bicat_input e;
    while ((n = icap_audio_read(ab, 256)) > 0) if (wf_on()) wf_feed(&WF, ab, n);
    while (bicat_input_get(&e)) if (handle(&e)) dirty = 1;
    static uint32_t last; if (dirty || icap_ticks() - last >= 500u) { last = icap_ticks(); draw(); }
}

/* ---------------------------------------------------------------- receive */
static int dec_poll(void)                                        /* between candidates: keep the app alive; stop
                                                                    when the next period is 2 s old               */
{
    pump();
    uint32_t ms; if (ms_of_day(&ms)) return 0;
    return quit || icap_should_stop() || (ms % PERIOD_MS >= 2000u && ms % PERIOD_MS < 100000u && ms / PERIOD_MS != cur_period);
}
static void decode_period(uint32_t start_ms)
{
    decoding = 1; draw();
    R.poll = dec_poll;
    uint32_t t0 = icap_ticks();
    ndec = wspr_rx_decode(&R, &CT, O, MAXO);
    uint32_t took = icap_ticks() - t0;
    decoding = 0; periods++;
    { char g[64], *p = ps(g, "WSPR period: "); p = pu(p, (uint32_t)ndec); p = ps(p, " decodes, "); p = pu(p, took); ps(p, " ms"); icap_decode_out(g); }
    uint32_t s = start_ms / 1000u, d = dial();
    for (int i = 0; i < ndec; i++) {
        const struct wspr_dec *x = &O[i]; char l[72], *p = l;
        p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); *p++ = ' ';
        int snr = (int)(x->snr < 0 ? x->snr - 0.5f : x->snr + 0.5f);
        if (x->m.type == WSPR_MC_TYPE) {                           /* MarsChat: joined per station across slots   */
            struct mc_frame f; mc_parse((const uint8_t *)x->m.grid, &f);
            p = pf(p, (float)snr, 3, 0); *p++ = ' '; *p = 0; cpy(mc_pre, l, 24);
            mc_feed(&MC, &f, x->freq, s / 120u, 0, mc_line);
            continue;
        }
        p = pf(p, (float)snr, 3, 0); *p++ = ' '; p = pf(p, x->dt, 4, 1); *p++ = ' ';
        { uint32_t rf = d + (uint32_t)(x->freq + 0.5f); p = pu(p, rf / 1000000u); *p++ = '.'; uint32_t r = rf % 1000000u;
          for (uint32_t k = 100000u; k; k /= 10u) *p++ = (char)('0' + r / k % 10u);
          *p++ = ' '; }
        p = pf(p, x->drift, 2, 0); *p++ = ' '; p = ps(p, x->m.msg);
        add_line(l, 0);
        char g[80]; p = ps(g, "WSPR "); ps(p, l); icap_decode_out(g);   /* B-ICAT daily log                         */
        int fd = icap_open("@SPOT", ICAP_O_WRITE);                 /* SPOTS.TXT (spots=1)                          */
        if (fd >= 0) { icap_write(fd, g, (uint32_t)wspr__slen(g)); icap_close(fd); }
    }
    if (!ndec) { char l[32], *p = l; p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); ps(p, "  no decodes"); add_line(l, 1); }
}

/* ---------------------------------------------------------------- transmit */
static int tx_poll(void) { pump(); return abort_req || quit || icap_should_stop(); }
static void transmit(uint32_t start_ms)
{
    char t[40], *p = ps(t, me); *p++ = ' '; cpy(p, grid, 5); p += wspr__slen(p); *p++ = ' '; pu(p, (uint32_t)dbm);
    uint8_t data[7], tones[WSPR_NSYM];
    if (wspr_pack_text(t, data) < 0) { cpy(msg, "BCN: cannot encode CALL LOC4", 48); bcn = 0; return; }
    wspr_encode_tones(data, tones);
    uint32_t ms = 0; abort_req = 0;
    while (ms_of_day(&ms) == 0 && ms - start_ms < 300u) { if (tx_poll()) return; icap_sleep_ms(10); }
    int r = icap_tx_begin();
    if (r < 0) { cpy(msg, "TX refused: tx=1, USB-D, DATA MOD", 48); bcn = 0; return; }
    sending = 1; msg[0] = 0; draw();
    tn_init(); tn_poll = tx_poll;
    ms_of_day(&ms);
    int lead = (int)(start_ms + 1000u) - (int)ms; if (lead < r) lead = r;   /* first symbol 1 s into the period   */
    if (lead > 0) tn_tone(0, lead, 0);
    const double sym = 8192.0 / 12.0, df = 12000.0 / 8192.0;   /* ms, Hz                                       */
    for (int k = 1; k <= 8 && !tn_abort; k++) tn_tone(txhz + (tones[0] - 1.5) * df, 0.625, 0.9 * k / 8.0);   /* 5 ms ramp */
    for (int i = 0; i < WSPR_NSYM && !tn_abort; i++) tn_tone(txhz + (tones[i] - 1.5) * df, i ? sym : sym - 5.0, 0.9);
    for (int k = 7; k >= 0 && !tn_abort; k--) tn_tone(txhz + (tones[WSPR_NSYM - 1] - 1.5) * df, 0.625, 0.9 * k / 8.0);
    if (!tn_abort) { tn_tone(0, 40, 0); tn_flush(); }
    icap_tx_end(); sending = 0;
    uint32_t s = start_ms / 1000u; char l[64]; p = l;
    p = p2(p, s / 3600u); p = p2(p, s / 60u % 60u); p = ps(p, " TX  "); p = pu(p, (uint32_t)txhz); p = ps(p, " Hz  "); p = ps(p, t);
    if (tn_abort) ps(p, " [stopped]");
    add_line(l, 2);
    { char g[80]; p = ps(g, "WSPR "); ps(p, l); icap_decode_out(g); }
}

/* ---------------------------------------------------------------- main */
static void vf(const char *name, char *out, int max)              /* B-ICAT's @MYCALL / @MYLOC (BICAT.CFG)         */
{
    out[0] = 0; int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, out, (uint32_t)max - 1); icap_close(fd); if (n < 0) n = 0; out[n] = 0;
    for (int i = 0; i < n; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
static void read_cfg(void)                                        /* optional WSPR.CFG: dbm=NN, txhz=NNNN          */
{
    char b[128]; int fd = icap_open("WSPR.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (int i = 0; i < n; i++) {
        if ((i == 0 || b[i - 1] == '\n') && b[i] == 'd' && b[i + 1] == 'b' && b[i + 2] == 'm' && b[i + 3] == '=') { int v = 0; for (int j = i + 4; wspr__dig(b[j]); j++) v = v * 10 + b[j] - '0'; if (v <= 60) dbm = wspr_norm_dbm(v); }
        if ((i == 0 || b[i - 1] == '\n') && b[i] == 't' && b[i + 1] == 'x' && b[i + 2] == 'h' && b[i + 3] == 'z' && b[i + 4] == '=') { int v = 0; for (int j = i + 5; wspr__dig(b[j]); j++) v = v * 10 + b[j] - '0'; if (v >= 1410 && v <= 1590) txhz = v; }
    }
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    uint8_t *heap = (uint8_t *)icap_heap();
    if (!bicat_present() || view_open(&V, 1) != 0) { icap_set_line(0, "WSPR: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    if (!heap || icap_heap_size() < WSPR_BB_BYTES + WSPR_Z_BYTES) { view_close(&V); icap_set_line(0, "WSPR: not enough heap"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    bicat_audio_set_rate(8000);
    wspr_rx_init(&R, heap, (int16_t *)(heap + WSPR_BB_BYTES));
    vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid); grid[4] = 0;
    read_cfg();
    view_to(1);
    static int16_t ab[256]; int tx_next = 0; uint32_t rec_start = 0;
    while (!quit && !icap_should_stop()) {
        uint32_t ms; int n;
        if (ms_of_day(&ms) == 0) {
            uint32_t pn = ms / PERIOD_MS;
            if (pn != cur_period) {                                /* an even minute                               */
                cur_period = pn; abort_req = 0;
                if (bcn && !tx_next) { tx_next = 1; recording = 0; transmit(pn * PERIOD_MS); dirty = 1; continue; }
                tx_next = 0;
                wspr_rx_start(&R); recording = 1; rec_start = pn * PERIOD_MS;
                static const int16_t zero[400] = { 0 };            /* started late: the missed audio as silence    */
                if (ms < rec_start) ms = rec_start;
                for (uint32_t late = (ms - rec_start) * 8u; late > 0 && late < 912000u; ) { uint32_t k = late > 400u ? 400u : late; wspr_rx_feed(&R, zero, (int)k); late -= k; }
            }
        }
        while ((n = icap_audio_read(ab, 256)) > 0) {
            if (wf_on()) wf_feed(&WF, ab, n);
            if (recording) wspr_rx_feed(&R, ab, n);
        }
        if (recording && ms_of_day(&ms) == 0 && ms >= rec_start) {   /* audio lost (app busy > the 1 s ring): silence */
            uint32_t exp = (ms - rec_start) * 8u;
            static const int16_t zero[400] = { 0 };
            if (exp > R.nin + 12000u) for (uint32_t late = exp - 8000u - R.nin; late > 0 && !wspr_rx_full(&R); ) { uint32_t k = late > 400u ? 400u : late; wspr_rx_feed(&R, zero, (int)k); late -= k; }
        }
        if (recording && wspr_rx_full(&R)) { recording = 0; decode_period(rec_start); dirty = 1; }
        struct bicat_input e;
        while (bicat_input_get(&e)) if (handle(&e)) dirty = 1;
        static uint32_t last; if (dirty || icap_ticks() - last >= 500u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    if (sending) icap_tx_end();
    view_close(&V);
    return 0;
}
