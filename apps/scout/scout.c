/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the shared FT8 core (apps/common/ftx_*.h: QEX July/August 2020, Franke, Somerville, Taylor), the
 * message forms and the haversine distance (scout.h). Receive only: SCOUT.APP never transmits.
 *
 * SCOUT - a band watch (docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G1), v1. It steps through a list of frequencies
 * and modes (SCOUT.TXT, or the FT8 dial frequencies of 160-6 m), stays dwell= seconds on each and shows what it heard:
 *   every entry  the S-meter (raw, statistics block: max and mean of the visit) and the receive audio level (dBFS);
 *   FT8 entries  the calls decoded (the own FT8 core, as FT8.APP and SCOPE3D), the best SNR, the farthest station
 *                with a locator; each decode to B-ICAT's daily log and SPOTS.TXT (NIXIE's MAP draws them).
 * Honest limits of v1 (the screen and the manual say so):
 *   - S-meter and audio level are "something is there", not "how many signals"; SSB / CW / FM entries are not decoded.
 *   - FT8 decoding needs BICAT.CFG t2exec=1 (the 248 KB heap; without it activity only). A 15 s slot must decode
 *     before the next slot's capture ends: the decode time per slot is measured and shown (last / max), and a slot
 *     that finds no free buffer is counted "late". The emulator is not the radio's speed: radio check R1.
 *   - tune sets USB-D / FM-D / AM (or keeps the mode, KEEP): at STOP the frequency comes back, the mode only when it
 *     was one of those (else the screen asks you to set it).
 *   - Turning the dial or transmitting pauses SCOUT (it never fights the operator); RESUME / START goes on.
 * Screen: the half panel under Icom's screen (480 x 120; SCOUT keeps the classic stack so the decoder gets the big
 * heap). Rows: the entries (> = tuned now); HEARD page: the stations; bottom: START/STOP, SKIP, HEARD/LIST, HELP.
 * Memory: classic 12 KB stack; heap (t2exec=1): the channel buffer, the decodes, the call table and two FT8 period
 * buffers; window: the decoder work, the list, the heard stations. */
#include "bicat.h"
#pragma GCC push_options
#pragma GCC target("thumb")
#include "../common/ftx_pack.h"
#pragma GCC pop_options
#include "../common/ftx_modem.h"
#include "../common/ftx_mem.h"
#include "gfx.h"
#pragma GCC target("thumb")                                /* the app's own code: Thumb-2 (window room)            */
#define ARM_FN __attribute__((target("arm")))
#include "../common/txtfmt.h"
#include "scout.h"

#define VERSION "1.0"
#define W_ 480
#define NDEC 40
#define CAP_MAX 46720                                      /* FT8: 14.6 s at 3200 Hz                               */
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x24, 0x40, 0x58)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)

static struct bicat_gfx G; static struct gfx_surf GS;
static struct ftx_work WK, *Wk = &WK; static struct ftx_dec *D;   /* D and HT in the heap (window room)        */
static struct ftx_rx RX[2]; static uint8_t *BB[2]; static int nbuf, cap = -1, busy_buf = -1;
static struct ftx_hashtab *HT;
static uint32_t cap_slot[2], fed; static uint8_t ready[2]; static int8_t cap_entry[2];
static int decode_on;                                     /* FT8 decoding possible (heap) and wanted (decode=1)   */
static struct sc_entry E[SC_MAX]; static int ne, list_bad, from_file;
static struct sc_sched SC; static int running, paused, page, top;
static int32_t CFG[SCOUT_NCK];
static uint32_t orig_hz; static uint8_t orig_mode; static uint32_t last_set, t_set;
/* this visit */
static uint32_t v_ssum, v_sn, v_smax, v_heard; static double v_asum; static uint32_t v_an; static int v_best, v_far; static char v_farcall[12];
static uint32_t st_seq;
/* decode times */
static uint32_t dt_last, dt_max, dt_sum, dt_n, late;
/* heard */
#define NH 32
struct heard { uint32_t sod; int8_t e; int8_t snr; uint16_t km; char call[12], grid[5]; } H[NH]; static int nh, hh;
static double my_lat, my_lon; static int my_ok;
static int quit, dirty = 1;
static char msg[64]; static uint32_t msg_until;
static int16_t ab[256];

static void say(const char *t) { char *p = msg; for (int i = 0; t[i] && i < 63; i++) *p++ = t[i]; *p = 0; msg_until = icap_ticks() + 6000u; dirty = 1; }
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}

/* ---------------------------------------------------------------- time */
static uint32_t sec_ms, last_sec = 99;
static int ms_of_day(uint32_t *ms)                         /* FT8 needs the time within ~1 s: the GPS's UTC when the */
{                                                          /* receiver has it, else the radio's clock (emulator check */
    struct icap_time t; uint32_t h = 0, m = 0, sc = 0;     /* 2026-12-25: the farm's clock read failed and SCOUT stood */
    const struct bicat_stats *st = bicat_stats(); int g = 0; /* still; one source while it lasts, never mixed)          */
    if (st && st->size >= (uint32_t)(__builtin_offsetof(struct bicat_stats, utc_time) + 6) && st->utc_ok) {
        const char *u = st->utc_time; g = 1;
        for (int i = 0; i < 6; i++) if (u[i] < '0' || u[i] > '9') g = 0;
        if (g) { h = (uint32_t)(u[0] - '0') * 10u + (uint32_t)(u[1] - '0'); m = (uint32_t)(u[2] - '0') * 10u + (uint32_t)(u[3] - '0');
                 sc = (uint32_t)(u[4] - '0') * 10u + (uint32_t)(u[5] - '0'); }
    }
    if (!g) { if (icap_clock_now(&t)) return -1; h = t.hour; m = t.min; sc = t.sec; }
    if (sc != last_sec) { last_sec = sc; sec_ms = icap_ticks(); }
    uint32_t fr = icap_ticks() - sec_ms; if (fr > 999) fr = 999;
    *ms = (h * 3600u + m * 60u + sc) * 1000u + fr;
    return 0;
}

/* ---------------------------------------------------------------- the list */
static void list_load(void)
{
    ne = list_bad = 0; from_file = 0;
    int fd = icap_open("SCOUT.TXT", ICAP_O_READ);
    if (fd >= 0) {
        from_file = 1;
        static char ch[256], l[128]; int n, ll = 0, total = 0;
        while ((n = icap_read(fd, ch, sizeof ch)) > 0 && total < 8192) {
            total += n;
            for (int i = 0; i < n; i++) {
                if (ch[i] != '\n') { if (ll < 127) l[ll++] = ch[i]; continue; }
                int len = ll; while (len && l[len - 1] == '\r') len--;
                int r = ne < SC_MAX ? sc_line(l, len, CFG[0], &E[ne]) : 0;
                if (r == 1) ne++; else if (r < 0) list_bad++;
                ll = 0;
            }
        }
        if (ll && ne < SC_MAX && sc_line(l, ll, CFG[0], &E[ne]) == 1) ne++;
        icap_close(fd);
    }
    if (!ne) {
        from_file = 0;
        for (unsigned i = 0; i < sizeof SC_DEFAULT / sizeof SC_DEFAULT[0]; i++) {
            char t[24], *p = tf_mhz(t, SC_DEFAULT[i], 3); tf_s(p, " FT8");
            sc_line(t, (int)(p + 4 - t), CFG[0], &E[ne]); ne++;
        }
    }
}

/* ---------------------------------------------------------------- tuning */
static int tune_mode(int m) { return m == SC_FT8 || m == SC_USBD ? BICAT_TUNE_USBD : m == SC_FMD ? BICAT_TUNE_FMD : m == SC_AM ? BICAT_TUNE_AM : 0; }
static int tune_to(const struct sc_entry *e)
{
    int r = bicat_tune(e->hz, tune_mode(e->mode));
    if (r == 0) { last_set = e->hz; t_set = icap_ticks(); }
    return r;
}
static void visit_begin(void) { v_ssum = v_sn = v_smax = v_heard = 0; v_asum = 0; v_an = 0; v_best = -99; v_far = 0; v_farcall[0] = 0; }
static void visit_end(int i, uint32_t now_ms)
{
    struct sc_entry *e = &E[i];
    e->visits++; e->last_sod = now_ms / 1000u + 1u;
    e->s_max = (uint16_t)v_smax; e->s_avg = (uint16_t)(v_sn ? v_ssum / v_sn : 0);
    e->audio_db = (int16_t)(v_an ? (int)(10.0 * dm_log(v_asum / v_an / (32768.0 * 32768.0) + 1e-12) / 2.302585093 - 0.5) : -99);
    if (!(e->mode == SC_FT8 && decode_on)) { e->heard = 0; e->best_snr = -99; e->far_km = 0; e->far_call[0] = 0; }
    char t[80], *p = tf_s(t, "SCOUT "); p = tf_mhz(p, e->hz, 3); *p++ = ' '; p = tf_s(p, SC_MODE[e->mode]); p = tf_s(p, ": S max ");
    p = tf_u(p, e->s_max); p = tf_s(p, " mean "); p = tf_u(p, e->s_avg); p = tf_s(p, ", audio "); p = tf_i(p, e->audio_db); p = tf_s(p, " dBFS");
    if (e->mode == SC_FT8 && decode_on) { p = tf_s(p, ", "); p = tf_u(p, e->heard); tf_s(p, " decoded"); }
    icap_decode_out(t);
}
static void scout_start(void)
{
    struct icap_radio rs; if (icap_radio_state(&rs) != 0) { say("no radio state"); return; }
    if (rs.is_tx) { say("transmitting: SCOUT waits for receive"); return; }
    if (!paused) { orig_hz = rs.freq_hz; orig_mode = rs.mode; }
    uint32_t ms; if (ms_of_day(&ms)) { say("no clock"); return; }
    if (!paused) sc_start(&SC, E, ms); else { SC.t_in = ms; SC.slots_done = 0; }
    int r = tune_to(&E[SC.cur]);
    if (r == ICAP_E_PERM) { say("SCOUT may not tune (no tune capability)"); return; }
    if (r < 0) { say("tune refused (another firmware, or transmitting)"); return; }
    running = 1; paused = 0; visit_begin(); dirty = 1;
    say(decode_on ? "SCOUT running: FT8 entries decoded" : "SCOUT running: activity only (no FT8 decode heap)");
}
static void scout_stop(int restore)
{
    if (!running && !paused) return;
    uint32_t ms = 0; ms_of_day(&ms);
    if (running) visit_end(SC.cur, ms);
    running = paused = 0;
    if (!restore) return;
    int m = orig_mode >> 4, d = orig_mode & 0x0f, fmd = 0;
    if (m == 1 && d) fmd = BICAT_TUNE_USBD; else if (m == 7 && d) fmd = BICAT_TUNE_FMD; else if (m == 6 && !d) fmd = BICAT_TUNE_AM;
    bicat_tune(orig_hz, fmd);
    struct icap_radio rs;
    if (fmd) say("stopped: frequency and mode back");
    else if (icap_radio_state(&rs) == 0 && rs.mode == orig_mode) say("stopped: frequency back");
    else say("stopped: frequency back; set your mode again");
    dirty = 1;
}
static void hop(uint32_t ms)
{
    visit_end(SC.cur, ms);
    cap = -1;                                             /* SKIP mid-slot: that capture would mix two bands     */
    int wrapped = sc_hop(&SC, E, ne, ms);
    if (wrapped && CFG[2] && SC.round >= CFG[2]) { scout_stop(1); say("SCOUT: the rounds are done (rounds=)"); return; }
    if (tune_to(&E[SC.cur]) < 0) { paused = 1; running = 0; say("tune refused: paused"); }
    visit_begin(); top = SC.cur < 5 ? 0 : SC.cur - 4; dirty = 1;
}
static void watch_operator(void)                        /* dial turned or transmitting: pause, never fight         */
{
    static uint32_t t_w; if (!running || icap_ticks() - t_w < 500u) return; t_w = icap_ticks();
    struct icap_radio rs; if (icap_radio_state(&rs) != 0) return;
    int32_t d = (int32_t)(rs.freq_hz - last_set);
    if (rs.is_tx || ((d > 100 || d < -100) && icap_ticks() - t_set > 2500u)) {
        uint32_t ms = 0; ms_of_day(&ms); visit_end(SC.cur, ms);
        running = 0; paused = 1; cap = -1;
        say(rs.is_tx ? "paused: transmitting (START goes on)" : "paused: the dial moved (START goes on)");
    }
}

/* ---------------------------------------------------------------- capture and decode */
static void cap_reset_all(void) { for (int b = 0; b < nbuf; b++) { ftx_rx_init(&RX[b], FTX_FT8, (int8_t *)BB[b], (float *)(BB[b] + (uint32_t)CAP_MAX * 2u), CAP_MAX); ready[b] = 0; } cap = -1; }
static void feed(const int16_t *x, int n) { ftx_rx_feed(&RX[cap], x, n); fed += (uint32_t)n; if (RX[cap].n >= CAP_MAX) { ready[cap] = 1; cap = -1; SC.slots_done++; } }
static void fill_to_now(void)
{
    static const int16_t zero[160]; uint32_t ms;
    if (cap < 0 || ms_of_day(&ms) || ms - ms % SC_SLOT_MS != cap_slot[cap]) return;
    uint32_t want = ms % SC_SLOT_MS * 8u;
    while (cap >= 0 && fed < want) feed(zero, want - fed > 160u ? 160 : (int)(want - fed));
}
static void tick_capture(void)
{
    if (!running || !decode_on || E[SC.cur].mode != SC_FT8) { cap = -1; return; }
    uint32_t ms; if (ms_of_day(&ms)) return;
    uint32_t pos = ms % SC_SLOT_MS, slot0 = ms - pos;
    if (cap >= 0) { if (cap_slot[cap] != slot0) cap = -1; return; }  /* a capture that did not complete: dropped      */
    if (pos > 2000u || !sc_slot_ok(&SC, slot0)) return;
    for (int b = 0; b < nbuf; b++) if (b != busy_buf && !ready[b]) {
        ftx_rx_reset(&RX[b]); cap = b; cap_slot[b] = slot0; cap_entry[b] = (int8_t)SC.cur; fed = 0;
        fill_to_now(); return;
    }
    static uint32_t late_slot = 1; if (late_slot != slot0) { late_slot = slot0; late++; SC.slots_done++; dirty = 1; }   /* no free buffer */
}
static void pump(void)
{
    for (;;) {
        int n = icap_audio_read(ab, 256);
        if (n == 0) break;
        if (n < 0) { if (n == ICAP_E_OVERRUN) { fill_to_now(); continue; } break; }
        if (running) { for (int i = 0; i < n; i++) v_asum += (double)ab[i] * ab[i]; v_an += (uint32_t)n; }
        if (cap >= 0) feed(ab, n);
    }
}
static void meter(void)
{
    const struct bicat_stats *st = bicat_stats(); if (!st || !running) return;
    uint32_t q = st->seq; if (q == st_seq || (q & 1u)) return;
    st_seq = q; uint32_t s = st->smeter > 1023u ? 1023u : st->smeter;
    v_ssum += s; v_sn++; if (s > v_smax) v_smax = s;
}
static void schedule(void)
{
    if (!running) return;
    uint32_t ms; if (ms_of_day(&ms)) return;
    if (sc_next_action(&SC, E, decode_on, ms) == SC_HOP) hop(ms);
}
static void draw(void);
static void input(void);
static int poll_cb(void *arg)                              /* between candidates: audio, the schedule, the screen  */
{
    (void)arg; pump(); meter(); tick_capture(); schedule(); watch_operator(); input();
    static uint32_t td; if (dirty && icap_ticks() - td > 300u) { td = icap_ticks(); draw(); }
    return quit || icap_should_stop();
}
static void heard_add(int ei, const char *m, int snr, uint32_t sod)
{
    char call[12], grid[5]; if (sc_sender(m, call, grid)) return;
    int km = 0; double la, lo;
    if (grid[0] && my_ok && sc_loc(grid, &la, &lo) == 0) km = (int)(sc_km(my_lat, my_lon, la, lo) + 0.5);
    struct heard *h = &H[hh]; hh = (hh + 1) % NH; if (nh < NH) nh++;
    h->sod = sod; h->e = (int8_t)ei; h->snr = (int8_t)(snr < -99 ? -99 : snr > 99 ? 99 : snr); h->km = (uint16_t)(km > 65535 ? 65535 : km);
    for (int i = 0; i < 12; i++) h->call[i] = call[i];
    for (int i = 0; i < 5; i++) h->grid[i] = grid[i];
    if (ei == SC.cur && running) { if (km > v_far) { v_far = km; for (int i = 0; i < 12; i++) v_farcall[i] = call[i]; } }
    struct sc_entry *e = &E[ei];
    if (km > e->far_km) { e->far_km = (uint16_t)(km > 65535 ? 65535 : km); for (int i = 0; i < 12; i++) e->far_call[i] = call[i]; }
}
ARM_FN static void decode(int b)
{
    busy_buf = b; Wk->poll = poll_cb; Wk->poll_arg = 0;
    uint32_t t0 = icap_ticks();
    int n = ftx_decode(&RX[b], Wk, D, NDEC, HT, 0);
    dt_last = icap_ticks() - t0; if (dt_last > dt_max) dt_max = dt_last; dt_sum += dt_last; dt_n++;
    busy_buf = -1; ready[b] = 0;
    int ei = cap_entry[b]; uint32_t s = cap_slot[b] / 1000u;
    struct sc_entry *e = &E[ei];
    if (ei >= 0 && ei < ne) { if (ei == SC.cur || !e->visits) e->heard = 0; }
    for (int i = 0; i < n; i++) {
        char l[80], *p; int snr = ftx_lrintf(D[i].snr), hz = ftx_lrintf(D[i].freq), dt10 = ftx_lrintf(D[i].dt * 10.f);
        p = tf_s(l, "FT8 "); p = tf_2(p, s / 3600u % 24u); p = tf_2(p, s / 60u % 60u); p = tf_2(p, s % 60u); *p++ = ' ';
        char *f = p;
        { int v = snr < 0 ? -snr : snr, w = (v < 10 ? 1 : 2) + (snr < 0); while (w++ < 3) *p++ = ' '; p = tf_i(p, snr); *p++ = ' '; }
        if (dt10 < 0) { *p++ = '-'; dt10 = -dt10; } else *p++ = '+';
        p = tf_u(p, (uint32_t)dt10 / 10u); *p++ = '.'; *p++ = (char)('0' + dt10 % 10); *p++ = ' '; p = tf_u(p, (uint32_t)hz);
        p = tf_s(p, " ~  "); tf_s(p, D[i].msg);
        icap_decode_out(l);
        int fd = icap_open("@SPOT", ICAP_O_WRITE);
        if (fd >= 0) { int k = 0; while (f[k]) k++; icap_write(fd, f, (uint32_t)k); icap_close(fd); }
        if (ei >= 0 && ei < ne) { e->heard++; v_heard++; if (snr > e->best_snr) e->best_snr = (int16_t)snr; }
        heard_add(ei, D[i].msg, snr, s);
    }
    dirty = 1;
}

/* ---------------------------------------------------------------- screen and input */
static void btn(int i, const char *t, gfx_px c) { int x = i * 120; gfx_fill(&GS, x + 1, 102, 118, 17, c); gfx_text(&GS, x + 60 - gfx_text_w(t, GFX_FONT_S) / 2, 102, t, GFX_FONT_S, C_TXT); }
static void draw(void)
{
    char t[96], *p;
    gfx_fill(&GS, 0, 0, W_, G.h, C_BG);
    gfx_fill(&GS, 0, 0, W_, 17, C_BAR);
    p = tf_s(t, "SCOUT ");
    if (running || paused) {
        const struct sc_entry *e = &E[SC.cur];
        p = tf_mhz(p, e->hz, 3); *p++ = ' '; p = tf_s(p, SC_MODE[e->mode]); p = tf_s(p, paused ? " PAUSED" : "");
        if (running && e->mode == SC_FT8 && decode_on) { p = tf_s(p, " slot "); p = tf_u(p, (uint32_t)(SC.slots_done < SC.slots_want ? SC.slots_done + 1 : SC.slots_want)); *p++ = '/'; p = tf_u(p, (uint32_t)SC.slots_want); }
        p = tf_s(p, "  round "); p = tf_u(p, (uint32_t)SC.round + 1u);
    } else p = tf_s(p, from_file ? "stopped (SCOUT.TXT)" : "stopped (FT8 dials)");
    gfx_text(&GS, 4, 0, t, GFX_FONT_S, paused ? C_ACC : C_TXT);
    p = t;
    if (decode_on) { p = tf_s(p, "decode "); if (dt_n) { p = tf_f(p, dt_last / 1000.0, 1); p = tf_s(p, "/"); p = tf_f(p, dt_max / 1000.0, 1); p = tf_s(p, " s"); } else p = tf_s(p, "-"); if (late) { p = tf_s(p, " late "); tf_u(p, late); } }
    else tf_s(p, "activity only");
    gfx_text(&GS, W_ - 4 - gfx_text_w(t, GFX_FONT_S), 0, t, GFX_FONT_S, late ? C_BAD : C_DIM);
    if (icap_ticks() < msg_until) { gfx_text(&GS, 4, 18, msg, GFX_FONT_S, C_ACC); }
    int y0 = icap_ticks() < msg_until ? 35 : 18, rows = (101 - y0) / 16;
    if (page == 0) {
        if (SC.cur < top) top = SC.cur;
        if (SC.cur >= top + rows) top = SC.cur - rows + 1;
        for (int r = 0; r < rows && top + r < ne; r++) {
            int i = top + r; const struct sc_entry *e = &E[i]; int y = y0 + r * 16;
            if ((running || paused) && i == SC.cur) gfx_fill(&GS, 0, y, W_, 16, C_SEL);
            p = tf_s(t, (running || paused) && i == SC.cur ? ">" : " "); { char f[16]; tf_mhz(f, e->hz, 3); p = tf_pad(p, f, 8); }
            *p++ = ' '; p = tf_pad(p, SC_MODE[e->mode], 5); *p++ = ' ';
            if (!e->visits) p = tf_s(p, e->label[0] ? e->label : "-");
            else {
                p = tf_hm(p, e->last_sod - 1u); p = tf_s(p, " S "); p = tf_u(p, e->s_max); *p++ = '/'; p = tf_u(p, e->s_avg);
                p = tf_s(p, " "); p = tf_i(p, e->audio_db); p = tf_s(p, "dB");
                if (e->mode == SC_FT8 && decode_on) { p = tf_s(p, "  "); p = tf_u(p, e->heard); p = tf_s(p, " heard");
                    if (e->far_km) { p = tf_s(p, " "); p = tf_s(p, e->far_call); p = tf_s(p, " "); p = tf_u(p, e->far_km); tf_s(p, "km"); } }
            }
            gfx_text(&GS, 2, y, t, GFX_FONT_S, e->visits && (e->heard || e->s_max > 100) ? C_OK : C_TXT);
        }
    } else if (page == 1) {
        if (!nh) gfx_text(&GS, 4, y0, decode_on ? "no stations heard yet (FT8 entries only)" : "no FT8 decoding: needs BICAT.CFG t2exec=1", GFX_FONT_S, C_DIM);
        for (int r = 0; r < rows && r < nh; r++) {
            const struct heard *h = &H[(hh - 1 - r + NH) % NH]; int y = y0 + r * 16;
            p = tf_hm(t, h->sod); *p++ = ' '; { char f[16]; tf_mhz(f, E[h->e].hz, 3); p = tf_pad(p, f, 8); } *p++ = ' ';
            p = tf_pad(p, h->call, 11); *p++ = ' '; p = tf_pad(p, h->grid[0] ? h->grid : "-", 5); p = tf_i(p, h->snr); p = tf_s(p, " dB");
            if (h->km) { p = tf_s(p, "  "); p = tf_u(p, h->km); tf_s(p, " km"); }
            gfx_text(&GS, 2, y, t, GFX_FONT_S, C_TXT);
        }
    } else {
        static const char *const HL[] = { "SCOUT steps through SCOUT.TXT (or the FT8 dials), dwell s", "each. All: S-meter raw + audio dBFS = something is there.",
                                          "FT8: decoded (t2exec=1); decode time per slot shown. Dial", "or TX pauses it. Receive only. EXIT quits (dial back)." };
        for (int i = 0; i < 4; i++) gfx_text(&GS, 4, 18 + i * 16, HL[i], GFX_FONT_S, i ? C_TXT : C_ACC);
    }
    btn(0, running ? "STOP" : paused ? "RESUME" : "START", running ? C_SEL : C_BTN);
    btn(1, "SKIP", C_BTN); btn(2, page == 1 ? "LIST" : "HEARD", C_BTN); btn(3, page == 2 ? "LIST" : "HELP", C_BTN);
    bicat_gfx_present(); dirty = 0;
}
static void tap(int x, int y)
{
    if (y < 100) { if (page == 0 && list_bad) { char t[48], *p = tf_u(t, (uint32_t)list_bad); tf_s(p, " SCOUT.TXT lines not understood"); say(t); } return; }
    int b = x / 120;
    if (b == 0) { if (running) scout_stop(1); else scout_start(); }
    else if (b == 1) { if (running) { uint32_t ms; if (!ms_of_day(&ms)) hop(ms); } }
    else if (b == 2) page = page == 1 ? 0 : 1;
    else page = page == 2 ? 0 : 2;
    dirty = 1;
}
static void input(void)
{
    struct bicat_input e;
    while (bicat_input_get(&e)) {
        if ((e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) || (e.type == BICAT_IN_CHAR && e.code == 0x1b)) { quit = 1; return; }
        if (e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_PANEL)) tap(e.x - G.x, e.y - G.y);
    }
}
static void my_place(void)
{
    const struct bicat_stats *st = bicat_stats();
    if (st && st->gps_fix && (st->lat_e5 || st->lon_e5)) { my_lat = st->lat_e5 / 1e5; my_lon = st->lon_e5 / 1e5; my_ok = 1; return; }
    char g[12]; int n = 0;
    if (st && st->locator[0]) { for (; n < 8 && st->locator[n]; n++) g[n] = st->locator[n]; }
    else { int fd = icap_open("@MYLOC", ICAP_O_READ); if (fd >= 0) { n = icap_read(fd, g, 8); icap_close(fd); } if (n < 0) n = 0; }
    g[n] = 0; my_ok = sc_loc(g, &my_lat, &my_lon) == 0;
}

ARM_FN int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    icap_set_line(0, "SCOUT v" VERSION " - band watch (receive only)");
    if (!bicat_present() || !BICAT_HAS(gfx_tab) || bicat_gfx_open(&G) != 0 || G.format != BICAT_GFX_ARGB4444) {
        icap_set_line(1, "SCOUT: needs B-ICAT (API 26) and its panel");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    GS.px = G.px; GS.w = G.w; GS.h = G.h; GS.stride = G.stride;
    { static char b[256]; if (read_file("SCOUT.CFG", b, sizeof b) < 0) b[0] = 0; kv_load(b, SCOUT_CK, SCOUT_NCK, CFG); }
    list_load(); my_place();
    bicat_audio_set_rate(8000);
    uint32_t a8 = 7u, per = (((uint32_t)CAP_MAX * 2u + (uint32_t)(CAP_MAX / FTX_BLK + 1) * 4u) + a8) & ~a8, zb = ((uint32_t)FTX_NZ * 4u + a8) & ~a8;
    uint8_t *h = (uint8_t *)icap_heap(); uint32_t hs = icap_heap_size();
    uint32_t xs = (((uint32_t)sizeof(struct ftx_dec) * NDEC + a8) & ~a8) + (((uint32_t)sizeof(struct ftx_hashtab) + a8) & ~a8);
    nbuf = !h ? 0 : hs >= zb + xs + 2u * per ? 2 : hs >= zb + xs + per ? 1 : 0;
    decode_on = nbuf > 0 && CFG[1];
    if (nbuf) {
        Wk->z = (int16_t *)h; h += zb;
        D = (struct ftx_dec *)h; h += ((uint32_t)sizeof(struct ftx_dec) * NDEC + a8) & ~a8;
        HT = (struct ftx_hashtab *)h; h += ((uint32_t)sizeof(struct ftx_hashtab) + a8) & ~a8;
        for (int b = 0; b < nbuf; b++) { BB[b] = h; h += per; }
        cap_reset_all(); ftx_hash_clear(HT);
    }
    { char l[64], *p = tf_s(l, "heap "); p = tf_u(p, hs / 1024u); p = tf_s(p, " KB: "); tf_s(p, decode_on ? (nbuf == 2 ? "FT8 decode, 2 buffers" : "FT8 decode, 1 buffer") : "activity only"); icap_set_line(1, l); }
    if (!nbuf && CFG[1]) say("activity only: FT8 decoding needs BICAT.CFG t2exec=1");
    else { char t[48], *p = tf_u(t, (uint32_t)ne); p = tf_s(p, " entries"); if (list_bad) { p = tf_s(p, ", "); p = tf_u(p, (uint32_t)list_bad); tf_s(p, " lines bad"); } say(t); }
    uint32_t td = 0;
    while (!quit && !icap_should_stop()) {
        pump(); meter(); tick_capture(); schedule(); watch_operator(); input();
        for (int b = 0; b < nbuf; b++) if (ready[b] && !quit) decode(b);
        if (dirty || icap_ticks() - td >= 1000u) { td = icap_ticks(); draw(); }
        icap_sleep_ms(10);
    }
    scout_stop(1);
    bicat_gfx_close();
    return 0;
}
