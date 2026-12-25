/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: apps/common/sgp4.h (Spacetrack Report #3; Vallado et al., AIAA 2006-6753, with its verification
 * set; IAU 1982 GMST; WGS-84 station, SEZ look angles, first-order Doppler), apps/sat/satpass.h (root bracketing,
 * golden-section search). Receive only: SAT.APP never transmits.
 *
 * SAT - satellite passes for the IC-705 (docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G24).
 *   card     TLE.TXT (element sets: CelesTrak's "amateur" group as TLE text, refreshed weekly; SAT.APP ships none),
 *            SATS.TXT (optional: NORAD MHz MODE name per line), SAT.CFG (minel= hours= utcoff= alt= pre=); satfile.h
 *   station  the GPS fix (statistics block), else the locator (BICAT.CFG locator= / gpsloc=); height from alt=
 *   time     the GPS's UTC, else the radio's clock minus utcoff= (the title says which)
 *   screen   full: the sky plot of the chosen pass (north up, rings at 0 / 30 / 60 degrees, AOS green, LOS red, the
 *            satellite now amber) on the left; the next pass of each satellite, soonest first, on the right; under it
 *            azimuth, elevation, range, range rate, the downlink and the frequency heard here (Doppler). Touch a row to
 *            choose; PREV / NEXT step through; TRACK (when SATS.TXT gives a downlink): from pre= minutes before AOS
 *            to LOS the receiver is set to the downlink + Doppler 4 times a second, a change only when it is 10 Hz
 *            off (SSB, CW) or 100 Hz (FM, AM); the mode is never changed (set FM / USB yourself); turn the dial to
 *            fine-tune: the offset is kept. Half (no t2exec): the chosen satellite and its next pass; touch = next.
 *   title    touch "?" for ABOUT; EXIT quits (TRACK stops; the frequency stays where it is).
 * Memory: big stack (20 KB); window bss: SF_MAX satellites (elements and propagator state, about 1 KB each). */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/txtfmt.h"
#include "satfile.h"
#include "satpass.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.0"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_GRID GFX_ARGB(0xff, 0x3a, 0x44, 0x50)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_SEL  GFX_ARGB(0xff, 0x24, 0x40, 0x58)
#define C_CYAN GFX_ARGB(0xff, 0x30, 0xc8, 0xe8)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)

struct sat {
    struct sf_sat c;                 /* SATS.TXT entry (or the TLE's number and name)                                  */
    struct sgp4 s; double epoch;     /* propagator state, epoch (UTC JD)                                              */
    struct sat_pass p; uint8_t have; /* have: 0 = not searched, 1 = pass, 2 = none in the window, 3 = decayed / error  */
    double searched;                 /* when the last search ran (JD)                                                 */
};
static struct sat SAT[SF_MAX]; static int nsat, sel;
static struct sf_sat WANT[SF_MAX]; static int nwant, sats_bad, have_sats;
static uint32_t tle_sets, tle_bad;
static int32_t CFG[SAT_NCK];
#define C_MINEL CFG[0]
#define C_HOURS CFG[1]
#define C_UTCOFF CFG[2]
#define C_ALT CFG[3]
#define C_PRE CFG[4]
static struct view V; static struct gfx_surf S;
static struct sgp4_station ST; static int st_ok; static char st_src[24];
static int t_gps; static double jd_now;
static int dirty = 1, quit;
static char msg[64]; static uint32_t msg_until;
/* the chosen pass, sampled for the sky plot */
#define NTRK 96
static int16_t TRX[NTRK], TRY[NTRK]; static int ntrk, trk_for = -1; static double trk_aos;
/* TRACK */
static int track, can_tune = 1; static uint32_t last_set, t_set, t_track; static int32_t offset;

static void say(const char *t) { char *p = msg; for (int i = 0; t[i] && i < 63; i++) *p++ = t[i]; *p = 0; msg_until = icap_ticks() + 6000u; dirty = 1; }
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}

/* ---------------------------------------------------------------- time and place */
static int dd(const char *p) { return (p[0] - '0') * 10 + (p[1] - '0'); }
static int dig6(const char *p) { for (int i = 0; i < 6; i++) if (p[i] < '0' || p[i] > '9') return 0; return 1; }
static uint32_t sec_tick; static int last_sec = -1;
/* UTC now as a Julian date: the GPS's time when it has one, else the radio's clock minus utcoff=; the sub-second part
 * from the millisecond counter since the second last changed. 0 = no clock. */
static double now_jd(void)
{
    const struct bicat_stats *st = bicat_stats();
    int y, mo, d, h, mi, se; double frac;
    if (st && st->size >= (uint32_t)(offsetof(struct bicat_stats, utc_time) + 6) && st->utc_ok && dig6(st->utc_date) && dig6(st->utc_time)) {
        d = dd(st->utc_date); mo = dd(st->utc_date + 2); y = 2000 + dd(st->utc_date + 4);
        h = dd(st->utc_time); mi = dd(st->utc_time + 2); se = dd(st->utc_time + 4); t_gps = 1;
    } else {
        struct icap_time t; if (icap_clock_now(&t) != 0 || t.year < 2000) return 0;
        y = t.year; mo = t.mon; d = t.day; h = t.hour; mi = t.min; se = t.sec; t_gps = 0;
    }
    if (se != last_sec) { last_sec = se; sec_tick = icap_ticks(); }
    uint32_t ms = icap_ticks() - sec_tick; frac = ms > 999 ? 0.999 : ms / 1000.0;
    double jd = sgp4_jday(y, mo, d, h, mi, se + frac);
    if (!t_gps) jd -= C_UTCOFF / 1440.0;
    return jd;
}
static void station(void)
{
    const struct bicat_stats *st = bicat_stats(); double la, lo;
    if (st && st->gps_fix && (st->lat_e5 || st->lon_e5)) {
        la = st->lat_e5 / 1e5; lo = st->lon_e5 / 1e5; tf_s(st_src, "GPS");
    } else {
        char g[12]; g[0] = 0;
        if (st && st->locator[0]) { int i = 0; for (; i < 8 && st->locator[i]; i++) g[i] = st->locator[i]; g[i] = 0; }
        if (!g[0]) { int fd = icap_open("@MYLOC", ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, g, 10); icap_close(fd); } g[n > 0 ? n : 0] = 0; }
        if (sf_locator(g, &la, &lo)) { if (st_ok) return; st_ok = 0; tf_s(st_src, "no position"); return; }
        char *p = tf_s(st_src, g); tf_s(p, " (grid)");
    }
    if (st_ok && dm_fabs(la - ST.lat) < 1e-4 && dm_fabs(lo - ST.lon) < 1e-4) return;
    sgp4_station_set(&ST, la, lo, C_ALT / 1000.0);
    if (st_ok) for (int i = 0; i < nsat; i++) if (SAT[i].have != 3) SAT[i].have = 0;   /* moved: search again          */
    st_ok = 1; trk_for = -1;
}

/* ---------------------------------------------------------------- the card */
static void sats_load(void)
{
    nwant = sats_bad = 0;
    int fd = icap_open("SATS.TXT", ICAP_O_READ); have_sats = fd >= 0;
    if (fd < 0) return;
    static char ch[512], l[160]; int n, ll = 0, total = 0;
    while ((n = icap_read(fd, ch, sizeof ch)) > 0 && total < 8192) {
        total += n;
        for (int i = 0; i <= n; i++) {
            if (i < n && ch[i] != '\n') { if (ll < 159) l[ll++] = ch[i]; continue; }
            if (i == n) break;
            int len = ll; while (len && l[len - 1] == '\r') len--;
            int r = nwant < SF_MAX ? sf_sats_line(l, len, &WANT[nwant]) : 0;
            if (r == 1) nwant++; else if (r < 0) sats_bad++;
            ll = 0;
        }
    }
    if (ll && nwant < SF_MAX) { if (sf_sats_line(l, ll, &WANT[nwant]) == 1) nwant++; }
    icap_close(fd);
}
static void tle_cb(void *ctx, const char *name, const struct sgp4_tle *t)
{
    (void)ctx;
    for (int w = 0; w < (have_sats ? nwant : 1); w++) {
        if (have_sats && WANT[w].norad != t->norad) continue;
        int i = have_sats ? w : nsat;
        if (!have_sats && nsat >= SF_MAX) return;
        if (have_sats && SAT[i].c.norad) continue;              /* the first element set of a number counts            */
        struct sat *s = &SAT[i];
        if (have_sats) s->c = WANT[w];
        else { s->c.norad = t->norad; s->c.down_hz = 0; s->c.mode = SF_M_NONE; s->c.name[0] = 0; }
        if (!s->c.name[0]) { int k = 0; for (; k < 15 && name[k]; k++) s->c.name[k] = name[k]; s->c.name[k] = 0; }
        if (!s->c.name[0]) tf_u(s->c.name, t->norad);
        s->epoch = t->jdepoch;
        s->have = sgp4_init(&s->s, t, 'a') ? 3 : 0;
        if (!have_sats) nsat++;
    }
}
static void tle_load(void)
{
    for (int i = 0; i < SF_MAX; i++) SAT[i].c.norad = 0;
    nsat = 0;
    static struct sf_tle_rd R; sf_tle_init(&R);
    int fd = icap_open("TLE.TXT", ICAP_O_READ);
    if (fd >= 0) { static char ch[512]; int n; while ((n = icap_read(fd, ch, sizeof ch)) > 0) { sf_tle_feed(&R, ch, n, tle_cb, 0); icap_yield(); } sf_tle_end(&R, tle_cb, 0); icap_close(fd); }
    tle_sets = R.sets; tle_bad = R.bad;
    if (have_sats) {                                            /* keep SATS.TXT's order, drop the ones with no TLE    */
        int k = 0;
        for (int i = 0; i < nwant; i++) if (SAT[i].c.norad) { if (k != i) SAT[k] = SAT[i]; k++; }
        nsat = k;
    }
}
static void load_all(void)
{
    static char b[256];
    if (read_file("SAT.CFG", b, sizeof b) < 0) b[0] = 0;
    kv_load(b, SAT_CK, SAT_NCK, CFG);
    sats_load(); tle_load();
    sel = 0; trk_for = -1; track = 0; st_ok = 0;
}

/* ---------------------------------------------------------------- passes */
static void search_one(void)                     /* one satellite per call: the stalest one                            */
{
    if (!st_ok || jd_now == 0) return;
    int best = -1; double oldest = 1e30;
    for (int i = 0; i < nsat; i++) {
        struct sat *s = &SAT[i];
        if (s->have == 3) continue;
        int stale = s->have == 0 || (s->have == 1 && s->p.los < jd_now) || (s->have == 2 && jd_now - s->searched > 10.0 / 1440);
        if (stale && s->searched < oldest) { oldest = s->searched; best = i; }
    }
    if (best < 0) return;
    struct sat *s = &SAT[best];
    int r = sp_next(&s->s, &ST, jd_now, jd_now + C_HOURS / 24.0, (double)C_MINEL, &s->p);
    s->have = r == 1 ? 1 : r == 0 ? 2 : 3; s->searched = jd_now;
    if (best == sel) trk_for = -1;
    dirty = 1;
}
/* the satellites in pass order (the ones with a pass first, soonest AOS first) */
static int order[SF_MAX];
static void sort_passes(void)
{
    for (int i = 0; i < nsat; i++) order[i] = i;
    for (int i = 1; i < nsat; i++) {
        int k = order[i], j = i;
        double ak = SAT[k].have == 1 ? SAT[k].p.aos : 1e30 + SAT[k].have;
        while (j > 0) { int q = order[j - 1]; double aq = SAT[q].have == 1 ? SAT[q].p.aos : 1e30 + SAT[q].have; if (aq <= ak) break; order[j] = q; j--; }
        order[j] = k;
    }
}
static void sky_xy(double az, double el, int cx, int cy, int r, int *x, int *y)
{
    double rr = r * (90.0 - (el < 0 ? 0 : el)) / 90.0, s, c; dm_sincos(az * SGP4_DEG, &s, &c);
    *x = cx + (int)(rr * s + (s >= 0 ? 0.5 : -0.5)); *y = cy - (int)(rr * c + (c >= 0 ? 0.5 : -0.5));
}
static void track_sample(int cx, int cy, int r)
{
    struct sat *s = &SAT[sel]; ntrk = 0; trk_for = sel;
    if (s->have != 1) return;
    trk_aos = s->p.aos;
    double a = s->p.aos, b = s->p.los, dt = (b - a) / (NTRK - 1);
    for (int k = 0; k < NTRK; k++) {
        struct sgp4_look lk; if (sgp4_look_at(&s->s, a + dt * k, &ST, &lk)) break;
        int x, y; sky_xy(lk.az, lk.el, cx, cy, r, &x, &y); TRX[ntrk] = (int16_t)x; TRY[ntrk] = (int16_t)y; ntrk++;
    }
}

/* ---------------------------------------------------------------- TRACK */
static int fm_like(int m) { return m == SF_M_FM || m == SF_M_AM; }
static void track_set(int on)
{
    char t[64], *p;
    if (on && !(SAT[sel].c.down_hz)) { say("TRACK: no downlink for this satellite in SATS.TXT"); return; }
    track = on; offset = 0; last_set = 0; dirty = 1;
    p = tf_s(t, on ? "TRACK on: " : "TRACK off: "); p = tf_s(p, SAT[sel].c.name);
    if (on) { p = tf_s(p, " "); p = tf_mhz(p, SAT[sel].c.down_hz, 4); p = tf_s(p, " MHz "); tf_s(p, SF_MODE[SAT[sel].c.mode]); }
    icap_decode_out(t);                                         /* B-ICAT's daily log: when SAT tuned the receiver    */
    say(on ? "TRACK on: set the mode yourself (FM, USB, LSB, CW)" : "TRACK off");
}
static void track_tick(void)
{
    if (!track || icap_ticks() - t_track < 250u) return;
    t_track = icap_ticks();
    struct sat *s = &SAT[sel]; struct icap_radio rs;
    if (s->have != 1 || icap_radio_state(&rs) != 0 || rs.is_tx) return;
    double t = jd_now;
    if (t < s->p.aos - C_PRE / 1440.0 || t > s->p.los) return;  /* outside the pass (and its lead-in): leave the dial */
    if (t < s->p.aos) t = s->p.aos;                              /* before AOS: hold the AOS frequency                  */
    struct sgp4_look lk; if (sgp4_look_at(&s->s, t, &ST, &lk)) return;
    if (last_set && icap_ticks() - t_set > 800u) {               /* the operator turned the dial: keep that offset     */
        int32_t d = (int32_t)(rs.freq_hz - last_set);
        if (d > 4 || d < -4) { offset += d; last_set = rs.freq_hz; }
    }
    uint32_t want = (uint32_t)(sgp4_doppler((double)s->c.down_hz, lk.rate_kms) + 0.5) + (uint32_t)offset;
    int32_t diff = (int32_t)(want - rs.freq_hz); if (diff < 0) diff = -diff;
    if (diff < (fm_like(s->c.mode) ? 100 : 10)) return;
    int r = bicat_tune(want, 0);
    if (r == ICAP_E_PERM || r == ICAP_E_NOSYS) { can_tune = 0; track = 0; say(r == ICAP_E_PERM ? "TRACK: this SAT.APP may not tune" : "TRACK: needs B-ICAT API 31"); return; }
    if (r == 0) { last_set = want; t_set = icap_ticks(); }
}

/* ---------------------------------------------------------------- screen */
static void circle(int cx, int cy, int r, gfx_px c)
{
    int px = cx, py = cy - r;
    for (int k = 1; k <= 48; k++) { double s, co; dm_sincos(k * DM_TWOPI / 48, &s, &co); int x = cx + (int)(r * s), y = cy - (int)(r * co); gfx_line(&S, px, py, x, y, c); px = x; py = y; }
}
static void title(void)
{
    char t[80], *p;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "SAT", GFX_FONT_S, C_ACC);
    if (jd_now > 0) {
        double f = jd_now + 0.5; uint32_t sod = (uint32_t)((f - dm_floor(f)) * 86400.0);
        p = tf_hms(t, sod); tf_s(p, t_gps ? " UTC (GPS)" : " UTC (clock)");
    } else tf_s(t, "no clock");
    gfx_text(&S, 40, 2, t, GFX_FONT_S, jd_now > 0 ? (t_gps ? C_TXT : C_ACC) : C_BAD);
    gfx_text(&S, 240, 2, st_src, GFX_FONT_S, st_ok ? C_DIM : C_BAD);
    if (!V.half) { gfx_fill(&S, 412, 1, 44, 17, C_BTN); gfx_text(&S, 418, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static char *countdown(char *p, double dj)                    /* "in 1h05" / "in 12m" / "in 45s"                  */
{
    int32_t s = (int32_t)(dj * 86400.0 + 0.5);
    if (s >= 3600) { p = tf_u(p, (uint32_t)(s / 3600)); *p++ = 'h'; return tf_2(p, (uint32_t)(s / 60 % 60)); }
    if (s >= 60) { p = tf_u(p, (uint32_t)(s / 60)); return tf_s(p, "m"); }
    p = tf_u(p, (uint32_t)(s < 0 ? 0 : s)); return tf_s(p, "s");
}
static uint32_t sod_of(double jd) { double f = jd + 0.5; return (uint32_t)((f - dm_floor(f)) * 86400.0 + 0.5) % 86400u; }
static void draw_empty(void)
{
    static const char *const L[] = { "No satellites.", "", "Put TLE.TXT in \\IC-705\\Apps: element sets as", "TLE text, e.g. CelesTrak's \"amateur\" group",
                                     "(celestrak.org > GP data > Amateur Radio, TLE).", "Optional SATS.TXT: NORAD MHz MODE name", "per line, e.g. 25544 145.800 FM ISS.",
                                     "Refresh TLE.TXT weekly. See the manual." };
    for (int i = 0; i < 8; i++) gfx_text(&S, 10, 30 + i * 18, L[i], GFX_FONT_S, i ? C_TXT : C_ACC);
    char t[64], *p = tf_s(t, "TLE.TXT: "); p = tf_u(p, tle_sets); p = tf_s(p, " sets read, "); p = tf_u(p, tle_bad); tf_s(p, " refused");
    gfx_text(&S, 10, 30 + 8 * 18 + 8, t, GFX_FONT_S, C_DIM);
}
static void draw_half(void)
{
    char t[80], *p;
    if (!nsat) { gfx_text(&S, 6, 24, "SAT: no satellites (TLE.TXT, see the manual)", GFX_FONT_S, C_ACC); return; }
    struct sat *s = &SAT[sel]; struct sgp4_look lk;
    p = tf_s(t, s->c.name); p = tf_s(p, "  ");
    if (st_ok && jd_now > 0 && sgp4_look_at(&s->s, jd_now, &ST, &lk) == 0) {
        p = tf_s(p, "AZ "); p = tf_f(p, lk.az, 0); p = tf_s(p, " EL "); p = tf_f(p, lk.el, 0);
        if (s->c.down_hz) { p = tf_s(p, "  RX "); p = tf_mhz(p, (uint32_t)(sgp4_doppler(s->c.down_hz, lk.rate_kms) + 0.5), 4); }
    }
    gfx_text(&S, 6, 24, t, GFX_FONT_S, C_TXT);
    p = t;
    if (s->have == 1) { p = tf_s(p, s->p.aos <= jd_now ? "UP until " : "AOS "); p = tf_hm(p, sod_of(s->p.aos <= jd_now ? s->p.los : s->p.aos));
                        p = tf_s(p, " UTC  max "); p = tf_f(p, s->p.maxel, 0); tf_s(p, " deg"); }
    else tf_s(p, s->have == 2 ? "no pass in the window" : s->have == 3 ? "elements unusable (decayed?)" : "searching...");
    gfx_text(&S, 6, 42, t, GFX_FONT_S, C_DIM);
    gfx_text(&S, 6, 100, "touch: next satellite; the title: full view (t2exec=1)", GFX_FONT_S, C_DIM);
}
static void draw(void)
{
    title();
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG);
    if (V.half) { draw_half(); view_present(&V); dirty = 0; return; }
    if (!nsat) { draw_empty(); goto buttons; }
    {
        const int cx = 118, cy = 124, R = 98;                 /* the sky plot                                         */
        circle(cx, cy, R, C_GRID); circle(cx, cy, R * 2 / 3, C_GRID); circle(cx, cy, R / 3, C_GRID);
        gfx_hline(&S, cx - R, cy, 2 * R, C_GRID); gfx_vline(&S, cx, cy - R, 2 * R, C_GRID);
        gfx_text(&S, cx - 3, cy - R - 1, "N", GFX_FONT_S, C_DIM); gfx_text(&S, cx + R - 9, cy - 8, "E", GFX_FONT_S, C_DIM);
        gfx_text(&S, cx - 3, cy + R - 15, "S", GFX_FONT_S, C_DIM); gfx_text(&S, cx - R + 2, cy - 8, "W", GFX_FONT_S, C_DIM);
        struct sat *s = &SAT[sel];
        if (trk_for != sel || (s->have == 1 && s->p.aos != trk_aos)) track_sample(cx, cy, R);
        for (int k = 1; k < ntrk; k++) gfx_line(&S, TRX[k - 1], TRY[k - 1], TRX[k], TRY[k], C_CYAN);
        if (ntrk) { gfx_fill(&S, TRX[0] - 2, TRY[0] - 2, 5, 5, C_OK); gfx_fill(&S, TRX[ntrk - 1] - 2, TRY[ntrk - 1] - 2, 5, 5, C_BAD); }
        struct sgp4_look lk; int up = 0;
        if (st_ok && jd_now > 0 && sgp4_look_at(&s->s, jd_now, &ST, &lk) == 0) {
            up = lk.el >= 0;
            if (up) { int x, y; sky_xy(lk.az, lk.el, cx, cy, R, &x, &y); gfx_fill(&S, x - 3, y - 3, 7, 7, C_ACC); }
        }
        /* the pass list */
        sort_passes();
        int rows = nsat < 8 ? nsat : 8, top = 0;
        for (int i = 0; i < nsat; i++) if (order[i] == sel && i >= rows) top = i - rows + 1;
        gfx_text(&S, 236, 22, "satellite      AOS   max  in", GFX_FONT_S, C_DIM);
        for (int r = 0; r < rows; r++) {
            int i = order[top + r]; struct sat *q = &SAT[i]; char t[64], *p = t; int y = 39 + r * 17;
            if (i == sel) gfx_fill(&S, 234, y - 1, 246, 17, C_SEL);
            p = tf_pad(p, q->c.name, 14); *p++ = ' ';
            gfx_px col = (jd_now - q->epoch > 30) ? C_DIM : C_TXT;
            if (q->have == 1) {
                int on = q->p.aos <= jd_now;
                p = tf_s(p, on ? " UP  " : ""); if (!on) { p = tf_hm(p, sod_of(q->p.aos)); *p++ = ' '; }
                p = tf_pad(p, "", q->p.maxel < 10 ? 2 : 1); p = tf_f(p, q->p.maxel, 0); p = tf_s(p, "  ");
                countdown(p, on ? q->p.los - jd_now : q->p.aos - jd_now);
                if (on) col = C_OK;
            } else tf_s(p, q->have == 2 ? "no pass" : q->have == 3 ? "unusable" : "...");
            gfx_text(&S, 236, y, t, GFX_FONT_S, col);
        }
        /* the chosen satellite now */
        char t[80], *p; int y = 39 + 8 * 17 + 2;
        gfx_hline(&S, 234, y - 2, 246, C_GRID);
        p = tf_s(t, s->c.name);
        if (jd_now - s->epoch > 7) { p = tf_s(p, "  TLE "); p = tf_u(p, (uint32_t)(jd_now - s->epoch)); p = tf_s(p, " d old"); }
        gfx_text(&S, 236, y, t, GFX_FONT_S, jd_now - s->epoch > 30 ? C_BAD : jd_now - s->epoch > 7 ? C_ACC : C_ACC);
        if (st_ok && jd_now > 0 && sgp4_look_at(&s->s, jd_now, &ST, &lk) == 0) {
            p = tf_s(t, "AZ "); p = tf_f(p, lk.az, 1); p = tf_s(p, " EL "); p = tf_f(p, lk.el, 1);
            p = tf_s(p, " "); p = tf_u(p, (uint32_t)(lk.range_km + 0.5)); tf_s(p, " km");
            gfx_text(&S, 236, y + 17, t, GFX_FONT_S, up ? C_OK : C_TXT);
            if (s->c.down_hz) {
                uint32_t rx = (uint32_t)(sgp4_doppler(s->c.down_hz, lk.rate_kms) + 0.5);
                p = tf_s(t, "RX "); p = tf_mhz(p, rx, 4); p = tf_s(p, " "); p = tf_s(p, SF_MODE[s->c.mode]); p = tf_s(p, " (");
                int32_t sh = (int32_t)rx - (int32_t)s->c.down_hz; if (sh >= 0) *p++ = '+';
                p = tf_f(p, sh / 1000.0, 1); tf_s(p, " kHz)");
                gfx_text(&S, 236, y + 34, t, GFX_FONT_S, C_CYAN);
            } else {
                p = tf_s(t, "rate "); p = tf_f(p, lk.rate_kms, 3); tf_s(p, " km/s (no downlink)");
                gfx_text(&S, 236, y + 34, t, GFX_FONT_S, C_DIM);
            }
        }
        /* the pass under the plot */
        if (s->have == 1) {
            /* HH:MM (as the list): with seconds the line ran under the PREV button (emulator check 2026-12-25) */
            p = tf_s(t, "AOS "); p = tf_hm(p, sod_of(s->p.aos)); p = tf_s(p, " "); p = tf_u(p, (uint32_t)(s->p.aos_az + 0.5) % 360u);
            p = tf_s(p, "  LOS "); p = tf_hm(p, sod_of(s->p.los)); p = tf_s(p, " "); tf_u(p, (uint32_t)(s->p.los_az + 0.5) % 360u);
            gfx_text(&S, 4, 224, t, GFX_FONT_S, C_DIM);
        }
    }
buttons:
    {
        static const char *const B[5] = { "PREV", "NEXT", "TRACK", "RELOAD", "EXIT" };
        for (int i = 0; i < 5; i++) {
            int x = 236 + i * 49; gfx_px bc = i == 2 && track ? C_CYAN : C_BTN;
            if (i == 2 && (!nsat || !SAT[sel].c.down_hz || !can_tune)) bc = C_BAR;
            gfx_fill(&S, x, 228, 47, 22, bc);
            gfx_text(&S, x + 24 - gfx_text_w(B[i], GFX_FONT_S) / 2, 231, B[i], GFX_FONT_S, i == 2 && track ? C_BG : C_TXT);
        }
        if (icap_ticks() < msg_until) {                       /* two lines of 28 in the left panel: never under the RX line */
            char l[32]; int n = tf_wrap(msg, 28), k = 0; const char *r = tf_rest(msg, n);
            for (k = 0; k < n; k++) l[k] = msg[k];
            l[n] = 0;
            int two = r[0] != 0, y = two ? 186 : 204;
            gfx_fill(&S, 0, y - 1, 232, two ? 37 : 19, C_BAR); gfx_text(&S, 4, y, l, GFX_FONT_S, C_ACC);
            if (two) { n = tf_wrap(r, 28); for (k = 0; k < n; k++) l[k] = r[k]; l[n] = 0; gfx_text(&S, 4, y + 18, l, GFX_FONT_S, C_ACC); }
        }
        else if (nsat && (tle_bad || sats_bad)) {
            char t[64], *p = t; if (tle_bad) { p = tf_u(p, tle_bad); p = tf_s(p, " TLE refused "); } if (sats_bad) { p = tf_u(p, (uint32_t)sats_bad); tf_s(p, " SATS bad"); }   /* <= 28 */
            gfx_text(&S, 4, 205, t, GFX_FONT_S, C_BAD);
        }
    }
    view_present(&V); dirty = 0;
}
static void choose(int i) { if (i == sel || i < 0 || i >= nsat) return; if (track) track_set(0); sel = i; trk_for = -1; dirty = 1; }
static void step(int d)                                       /* PREV / NEXT in the list's order                    */
{
    if (!nsat) return;
    sort_passes(); int k = 0; for (int i = 0; i < nsat; i++) if (order[i] == sel) k = i;
    choose(order[(k + d + nsat) % nsat]);
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; dirty = 1; } }
static void touch(int x, int y)
{
    if (V.half) { if (y >= 20 && nsat) { sel = (sel + 1) % nsat; dirty = 1; } else if (y < 20) view_to(0); return; }
    if (y < 20 && x >= 408 && x < 458) { view_to(1); return; }
    if (y < 20 && x >= 460) {
        static const char *const AB[] = { "Satellite passes from TLE.TXT (SGP4 /", "SDP4, checked against the 666 published", "states of Vallado et al. 2006).",
                                          "Doppler on screen; TRACK sets the RX", "frequency (receive only, never sends).", "TLEs: celestrak.org, refresh weekly." };
        about_show(&S, "SAT", VERSION, "sat", AB, 6); dirty = 1; return; }
    if (y >= 226) {
        int b = (x - 236) / 49; if (x < 236) return;
        if (b == 0) step(-1); else if (b == 1) step(1);
        else if (b == 2) { if (nsat && can_tune) track_set(!track); }
        else if (b == 3) { load_all(); station(); say("TLE.TXT, SATS.TXT and SAT.CFG read again"); }
        else if (b == 4) quit = 1;
        dirty = 1; return;
    }
    if (x >= 234 && y >= 38 && y < 38 + 8 * 17 && nsat) {
        sort_passes(); int rows = nsat < 8 ? nsat : 8, top = 0;
        for (int i = 0; i < nsat; i++) if (order[i] == sel && i >= rows) top = i - rows + 1;
        int r = (y - 38) / 17; if (r < rows) choose(order[top + r]);
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "SAT: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    load_all();
    { char t[64], *p = tf_s(t, "v" VERSION ": "); p = tf_u(p, (uint32_t)nsat); p = tf_s(p, " satellites, "); p = tf_u(p, tle_sets); tf_s(p, " TLE sets read"); say(t); }
    struct bicat_input ev; uint32_t last = 0, last_st = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_UP) step(-1);
            else if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_DOWN) step(1);
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&V, &ev); if (y >= 0) touch(ev.x, y); }
        }
        jd_now = now_jd();
        if (icap_ticks() - last_st >= 5000u || !last_st) { last_st = icap_ticks() | 1u; station(); }
        search_one();
        track_tick();
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(track ? 10 : 20);
    }
    if (track) track_set(0);
    view_close(&V);
    return 0;
}
