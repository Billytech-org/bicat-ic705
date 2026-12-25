/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: apps/fox/foxcalc.h (flat-earth distance and bearing, least-squares crossing of bearing lines, the
 * weighted circular mean of a turn). Receive only: FOX.APP never transmits.
 *
 * FOX - a fox-hunting aid (the hound's side; docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G25).
 *   reading  Icom's S-meter, raw 0..1023, from B-ICAT's statistics block (refreshed once a second, API 22): one reading a
 *            second. The raw scale is not calibrated to S units yet (docs/RADIO_TODO.md R3), so FOX shows raw numbers
 *            and compares readings with each other; close in, the meter tops out: use the radio's ATT and RF gain.
 *   screen   left: the readings of the last span= seconds as a chart (scale: the run's quietest to loudest), now, the
 *            peak of the last hold= seconds and the run's loudest; right: a compass rose with the heading you set
 *            (touch the rose, or < >), the marks (dots: further out = louder) and the last SWEEP's lobe.
 *   MARK     logs the heading, the peak-hold reading and the GPS position. Two or more marks from places some way
 *            apart: where their bearings cross (distance and bearing from you), with its spread.
 *   SWEEP    set the heading you face, touch SWEEP, turn one full circle clockwise at an even pace with the
 *            directional antenna, touch SWEEP again: the heading of the loud lobe from the start heading and the time,
 *            as if the turn was even (at most 240 s). Logged like a mark; the lobe is drawn on the rose.
 *   log      LOGS\FOXLOG.CSV: date,time,freq_hz,mode,raw,kind,heading,lat,lon (kind R reading, M mark, S sweep,
 *            X crossing); every reading with log=1 (FOX.CFG), else marks, sweeps and crossings only.
 *   title    touch "?" for ABOUT, HALF / the half panel; EXIT quits.
 * Memory: big stack (20 KB); window bss: the readings (2.9 KB), a sweep (1.9 KB), 16 marks, the log buffer. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/txtfmt.h"
#include "foxcalc.h"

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
#define C_CYAN GFX_ARGB(0xff, 0x30, 0xc8, 0xe8)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_RED  GFX_ARGB(0xff, 0xff, 0x30, 0x30)

static struct view V; static struct gfx_surf S;
static int32_t CFG[FOX_NCK];
#define C_HOLD ((uint32_t)CFG[0])
#define C_SPAN CFG[1]
#define C_STEP CFG[2]
#define C_LOG  CFG[3]
static struct fx_ring R; static uint32_t t_run;               /* seconds since start (the readings' clock)          */
static uint32_t last_seq, t_seq; static int stale;
static uint16_t loudest; static uint32_t loudest_t;
static int heading;                                           /* 0..359, the operator's                             */
#define NMARK 16
static struct fx_mark M[NMARK]; static uint16_t MV[NMARK]; static uint8_t MK[NMARK]; static int nmark;   /* MK: 'M' / 'S' */
static struct fx_sweep SW; static int sweeping, have_lobe; static double lobe; static uint32_t sw_t1;
static int cross_ok; static double x_lat, x_lon, x_spread;
static int dirty = 1, quit;
static char msg[64]; static uint32_t msg_until;
static char LB[2048]; static int lbn; static uint32_t lb_t;  /* LOGS\FOXLOG.CSV lines not yet written               */
static int log_err;

static void say(const char *t) { char *p = msg; for (int i = 0; t[i] && i < 63; i++) *p++ = t[i]; *p = 0; msg_until = icap_ticks() + 6000u; dirty = 1; }
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}
static const struct bicat_stats *ST(void)
{
    const struct bicat_stats *s = bicat_stats();
    return s && s->size >= (uint32_t)(offsetof(struct bicat_stats, locator)) ? s : 0;
}
static int gps(double *lat, double *lon)
{
    const struct bicat_stats *s = ST();
    if (!s || !s->gps_fix || (!s->lat_e5 && !s->lon_e5)) return 0;
    *lat = s->lat_e5 / 1e5; *lon = s->lon_e5 / 1e5; return 1;
}

/* ---------------------------------------------------------------- the log */
static void log_flush(void)
{
    if (!lbn) return;
    int fd = icap_open("LOGS\\FOXLOG.CSV", ICAP_O_WRITE | BICAT_O_APPEND);
    if (fd >= 0) { int w = icap_write(fd, LB, (uint32_t)lbn); icap_close(fd); log_err = w < 0 ? w : 0; } else log_err = fd;
    lbn = 0; lb_t = icap_ticks();
}
static void log_line(char kind, uint16_t raw, int hdg, int pos, double lat, double lon)
{
    char l[112], *p = l; struct icap_time t; struct icap_radio rs;
    /* the time: the GPS's UTC when the receiver has it, else the radio's clock (never mixed while one lasts; the farm's
     * clock read failed on most readings and read 9 h off when it worked, emulator check 2026-12-25) */
    const struct bicat_stats *st = bicat_stats(); t.year = 0;
    if (st && st->size >= (uint32_t)(offsetof(struct bicat_stats, utc_time) + 6) && st->utc_ok) {
        const char *dt = st->utc_date, *tm = st->utc_time; int ok = 1;
        for (int i = 0; i < 6; i++) if (dt[i] < '0' || dt[i] > '9' || tm[i] < '0' || tm[i] > '9') ok = 0;
        if (ok) { t.day = (uint8_t)((dt[0] - '0') * 10 + dt[1] - '0'); t.mon = (uint8_t)((dt[2] - '0') * 10 + dt[3] - '0');
                  t.year = (uint16_t)(2000 + (dt[4] - '0') * 10 + dt[5] - '0'); t.hour = (uint8_t)((tm[0] - '0') * 10 + tm[1] - '0');
                  t.min = (uint8_t)((tm[2] - '0') * 10 + tm[3] - '0'); t.sec = (uint8_t)((tm[4] - '0') * 10 + tm[5] - '0'); }
    }
    if (t.year < 2000 && (icap_clock_now(&t) != 0 || t.year < 2000)) t.year = 0;
    if (t.year >= 2000) { p = tf_u(p, t.year); *p++ = '-'; p = tf_2(p, t.mon); *p++ = '-'; p = tf_2(p, t.day); *p++ = ',';
                                   p = tf_2(p, t.hour); *p++ = ':'; p = tf_2(p, t.min); *p++ = ':'; p = tf_2(p, t.sec); *p++ = ','; }
    else p = tf_s(p, ",,");
    if (icap_radio_state(&rs) == 0) { p = tf_u(p, rs.freq_hz); *p++ = ','; static const char *const MD[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "?", "DV" };
                                      p = tf_s(p, MD[(rs.mode >> 4) < 10 ? rs.mode >> 4 : 8]); if (rs.mode & 0x0f) p = tf_s(p, "-D"); *p++ = ','; }
    else p = tf_s(p, ",,");
    p = tf_u(p, raw); *p++ = ','; *p++ = kind; *p++ = ',';
    if (hdg >= 0) p = tf_u(p, (uint32_t)hdg);
    *p++ = ',';
    if (pos) { p = tf_f(p, lat, 5); *p++ = ','; p = tf_f(p, lon, 5); } else *p++ = ',';
    *p++ = '\r'; *p++ = '\n'; *p = 0;
    int n = (int)(p - l);
    if (lbn + n > (int)sizeof LB) log_flush();
    for (int i = 0; i < n; i++) LB[lbn++] = l[i];
}
static void log_header(void)
{
    int fd = icap_open("LOGS\\FOXLOG.CSV", ICAP_O_READ);
    if (fd >= 0) { icap_close(fd); return; }
    fd = icap_open("LOGS\\FOXLOG.CSV", ICAP_O_WRITE);
    if (fd >= 0) { static const char h[] = "date,time,freq_hz,mode,raw,kind,heading,lat,lon\r\n"; icap_write(fd, h, sizeof h - 1); icap_close(fd); }
}

/* ---------------------------------------------------------------- readings */
static void sweep_toggle(void);
static void poll_meter(void)
{
    const struct bicat_stats *s = ST();
    if (!s) { stale = 1; return; }
    uint32_t q = s->seq;
    if (q & 1u) return;                                       /* being written                                     */
    if (q == last_seq) { if (icap_ticks() - t_seq > 3000u && !stale) { stale = 1; dirty = 1; } return; }
    last_seq = q; t_seq = icap_ticks(); stale = 0;
    uint32_t raw = s->smeter; if (raw > 1023u) raw = 1023u;
    t_run++;
    fx_ring_add(&R, (uint16_t)raw, t_run);
    if (raw >= loudest) { loudest = (uint16_t)raw; loudest_t = t_run; }
    if (sweeping) { fx_sweep_add(&SW, (uint16_t)raw, icap_ticks()); if (SW.n >= FX_SW) sweep_toggle(); }
    if (C_LOG) { double la = 0, lo = 0; int pos = gps(&la, &lo); log_line('R', (uint16_t)raw, sweeping ? -1 : heading, pos, la, lo); }
    dirty = 1;
}
static void recross(void)
{
    double sp; cross_ok = 0;
    int r = fx_cross(M, nmark, &x_lat, &x_lon, &sp);
    if (r == 0) { cross_ok = 1; x_spread = sp; log_line('X', 0, -1, 1, x_lat, x_lon); }
}
static void add_mark(char kind, double brg, uint16_t raw)
{
    if (nmark == NMARK) { for (int i = 1; i < NMARK; i++) { M[i - 1] = M[i]; MV[i - 1] = MV[i]; MK[i - 1] = MK[i]; } nmark--; }
    struct fx_mark *m = &M[nmark]; m->bearing = brg; m->has_pos = gps(&m->lat, &m->lon);
    MV[nmark] = raw; MK[nmark] = (uint8_t)kind; nmark++;
    log_line(kind, raw, (int)(brg + 0.5) % 360, m->has_pos, m->lat, m->lon);
    char t[64], *p = tf_s(t, kind == 'S' ? "SWEEP: loudest at " : "MARK "); p = tf_u(p, (uint32_t)(brg + 0.5) % 360u); p = tf_s(p, " deg, raw ");
    p = tf_u(p, raw); if (!m->has_pos) tf_s(p, " (no GPS)");
    say(t);
    recross(); log_flush();
}
static void sweep_toggle(void)
{
    if (!sweeping) { fx_sweep_start(&SW, heading, 1, icap_ticks()); sweeping = 1; say("SWEEP: turn one full circle clockwise, evenly, then SWEEP"); return; }
    sweeping = 0; sw_t1 = icap_ticks();
    double b; int r = fx_sweep_end(&SW, sw_t1, &b);
    if (r == FX_E_SHORT) { say("SWEEP too short (8 readings, 5 s at least)"); return; }
    if (r == FX_E_FLAT) { say("SWEEP: no louder direction (flat)"); return; }
    have_lobe = 1; lobe = b;
    uint16_t mx = 0; for (int i = 0; i < SW.n; i++) if (SW.v[i] > mx) mx = SW.v[i];
    heading = (int)(b + 0.5) % 360;
    add_mark('S', b, mx);
}

/* ---------------------------------------------------------------- screen */
#define CX 360
#define CY 116
#define CR 86
static void title(void)
{
    char t[80], *p = t; struct icap_radio rs;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "FOX", GFX_FONT_S, C_ACC);
    if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
        p = tf_mhz(p, rs.freq_hz, 4); static const char *const MD[] = { " LSB", " USB", " CW", " CW-R", " RTTY", " RTTY-R", " AM", " FM", " ?", " DV" };
        p = tf_s(p, MD[(rs.mode >> 4) < 10 ? rs.mode >> 4 : 8]); if (rs.mode & 0x0f) tf_s(p, "-D");   /* as the log */
        gfx_text(&S, 40, 2, t, GFX_FONT_S, C_TXT);
    }
    double la, lo; int g = gps(&la, &lo);
    gfx_text(&S, 210, 2, stale ? "no S-meter" : g ? "GPS fix" : "no GPS fix", GFX_FONT_S, stale ? C_BAD : g ? C_OK : C_ACC);
    if (!V.half) { gfx_fill(&S, 412, 1, 44, 17, C_BTN); gfx_text(&S, 418, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void rose_xy(double brg, double r, int *x, int *y) { double s, c; dm_sincos(brg * DM_PI / 180.0, &s, &c); *x = CX + (int)(r * s); *y = CY - (int)(r * c); }
static void draw_rose(void)
{
    int px = CX, py = CY - CR;
    for (int k = 1; k <= 48; k++) { int x, y; rose_xy(k * 7.5, CR, &x, &y); gfx_line(&S, px, py, x, y, C_GRID); px = x; py = y; }
    for (int k = 0; k < 360; k += 30) { int x0, y0, x1, y1; rose_xy(k, CR - 6, &x0, &y0); rose_xy(k, CR, &x1, &y1); gfx_line(&S, x0, y0, x1, y1, C_DIM); }
    gfx_text(&S, CX - 3, CY - CR - 17, "N", GFX_FONT_S, C_DIM); gfx_text(&S, CX + CR + 3, CY - 8, "E", GFX_FONT_S, C_DIM);
    gfx_text(&S, CX - 3, CY + CR + 1, "S", GFX_FONT_S, C_DIM); gfx_text(&S, CX - CR - 11, CY - 8, "W", GFX_FONT_S, C_DIM);
    uint16_t lo = R.n ? R.min : 0, hi = R.n ? R.max : 1; if (hi <= lo) hi = lo + 1;
    if (SW.n > 1 && have_lobe && !sweeping) {                /* the last turn: strength by heading                 */
        int ox = 0, oy = 0;
        for (int i = 0; i < SW.n; i++) {
            double r = 12 + (CR - 16) * (double)(SW.v[i] - lo) / (hi - lo); if (r < 12) r = 12; if (r > CR - 4) r = CR - 4;
            int x, y; rose_xy(fx_sweep_heading(&SW, SW.t[i], sw_t1), r, &x, &y);
            if (i) gfx_line(&S, ox, oy, x, y, C_CYAN);
            ox = x; oy = y;
        }
    }
    for (int i = 0; i < nmark; i++) {
        double r = 12 + (CR - 16) * (double)(MV[i] - lo) / (hi - lo); if (r < 12) r = 12; if (r > CR - 4) r = CR - 4;
        int x, y; rose_xy(M[i].bearing, r, &x, &y); gfx_fill(&S, x - 2, y - 2, 5, 5, MK[i] == 'S' ? C_CYAN : C_OK);
    }
    int x, y; rose_xy(heading, CR - 2, &x, &y);
    gfx_line(&S, CX, CY, x, y, C_ACC); gfx_line(&S, CX + 1, CY, x + 1, y, C_ACC);
    char t[40], *p = tf_s(t, "heading "); p = tf_u(p, (uint32_t)heading);
    if (sweeping) { p = tf_s(p, "  SWEEP "); p = tf_u(p, (icap_ticks() - SW.t0) / 1000u); tf_s(p, " s"); }
    gfx_text(&S, 250, 22, t, GFX_FONT_S, sweeping ? C_ACC : C_TXT);
}
static void draw_chart(void)
{
    const int x0 = 4, y0 = 40, w = 230, h = 96;
    gfx_frame(&S, x0, y0, w, h, C_GRID);
    uint16_t lo = R.min, hi = R.max; if (!R.n) return;
    if (hi <= lo + 8) { hi = lo + 8; }
    int span = C_SPAN, n = R.n < span ? R.n : span, ox = -1, oy = 0;
    for (int k = n - 1; k >= 0; k--) {
        uint16_t v = fx_ring_at(&R, k);
        int x = x0 + w - 2 - (int)((long)k * (w - 4) / span), y = y0 + h - 2 - (int)((long)(v - lo) * (h - 4) / (hi - lo));
        if (ox >= 0) gfx_line(&S, ox, oy, x, y, C_CYAN);
        ox = x; oy = y;
    }
    uint16_t pk = fx_peak(&R, C_HOLD);
    int yp = y0 + h - 2 - (int)((long)(pk - lo) * (h - 4) / (hi - lo));
    gfx_hline(&S, x0 + 1, yp, w - 2, C_ACC);
    char t[48], *p = tf_u(t, hi); gfx_text(&S, x0 + 2, y0 + 1, t, GFX_FONT_S, C_DIM);
    p = tf_u(t, lo); (void)p; gfx_text(&S, x0 + 2, y0 + h - 17, t, GFX_FONT_S, C_DIM);
    p = tf_s(t, "last "); p = tf_u(p, (uint32_t)span); tf_s(p, " s");
    gfx_text(&S, x0 + w - gfx_text_w(t, GFX_FONT_S) - 3, y0 + h - 17, t, GFX_FONT_S, C_DIM);
}
static void draw_numbers(void)
{
    char t[64], *p; uint16_t now = R.n ? fx_ring_at(&R, 0) : 0, pk = fx_peak(&R, C_HOLD);
    p = tf_u(t, now); gfx_text(&S, 6, 140, t, GFX_FONT_L, stale ? C_DIM : C_TXT);
    gfx_text(&S, 6 + gfx_text_w(t, GFX_FONT_L) + 6, 148, "raw now", GFX_FONT_S, C_DIM);
    p = tf_s(t, "peak "); p = tf_u(p, pk); p = tf_s(p, " ("); p = tf_u(p, C_HOLD); p = tf_s(p, " s)   loudest "); p = tf_u(p, loudest);
    if (R.n) { p = tf_s(p, " "); p = tf_u(p, t_run - loudest_t); tf_s(p, " s ago"); }
    gfx_text(&S, 6, 168, t, GFX_FONT_S, C_ACC);
    /* the crossing, or the last marks */
    double la, lo;
    if (cross_ok && gps(&la, &lo)) {
        double d, b; fx_range(la, lo, x_lat, x_lon, &d, &b);
        p = tf_s(t, "crossing: "); p = d < 10000 ? tf_u(p, (uint32_t)(d + 0.5)) : tf_f(p, d / 1000, 1); p = tf_s(p, d < 10000 ? " m at " : " km at ");
        p = tf_u(p, (uint32_t)(b + 0.5) % 360u); p = tf_s(p, " deg (+-"); p = tf_u(p, (uint32_t)(x_spread + 0.5)); tf_s(p, " m)");
        gfx_text(&S, 6, 186, t, GFX_FONT_S, C_OK);
    } else if (cross_ok) {
        p = tf_s(t, "crossing "); p = tf_f(p, x_lat, 4); p = tf_s(p, " "); p = tf_f(p, x_lon, 4); tf_s(p, " (no GPS now)");
        gfx_text(&S, 6, 186, t, GFX_FONT_S, C_OK);
    } else {
        int withpos = 0; for (int i = 0; i < nmark; i++) withpos += M[i].has_pos;
        p = tf_u(t, (uint32_t)nmark); p = tf_s(p, nmark == 1 ? " mark" : " marks"); p = tf_s(p, ", "); p = tf_u(p, (uint32_t)withpos);
        tf_s(p, withpos >= 2 ? " with GPS (no crossing)" : " with GPS");
        gfx_text(&S, 6, 186, t, GFX_FONT_S, C_DIM);
    }
    if (nmark) {
        int i = nmark - 1; p = tf_s(t, MK[i] == 'S' ? "last: sweep " : "last: mark "); p = tf_u(p, (uint32_t)(M[i].bearing + 0.5) % 360u);
        p = tf_s(p, " deg raw "); tf_u(p, MV[i]);
        gfx_text(&S, 6, 203, t, GFX_FONT_S, C_TXT);
    }
}
static void draw_half(void)
{
    char t[80], *p; uint16_t now = R.n ? fx_ring_at(&R, 0) : 0, pk = fx_peak(&R, C_HOLD);
    p = tf_s(t, "raw "); p = tf_u(p, now); p = tf_s(p, "  peak "); p = tf_u(p, pk); p = tf_s(p, "  loudest "); p = tf_u(p, loudest);
    p = tf_s(p, "  heading "); tf_u(p, (uint32_t)heading);
    gfx_text(&S, 6, 24, t, GFX_FONT_S, C_TXT);
    int w = (int)((long)now * 468 / 1023), wp = (int)((long)pk * 468 / 1023);
    gfx_fill(&S, 6, 46, 468, 20, C_BTN); gfx_fill(&S, 6, 46, w, 20, C_CYAN); gfx_vline(&S, 6 + wp, 44, 24, C_ACC);
    gfx_text(&S, 6, 100, "touch: MARK; the title: full view (t2exec=1)", GFX_FONT_S, C_DIM);
}
static void draw(void)
{
    title();
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG);
    if (V.half) { draw_half(); view_present(&V); dirty = 0; return; }
    gfx_text(&S, 6, 22, "S-meter, raw (not S units)", GFX_FONT_S, C_DIM);   /* ends before "heading" (x 250) */
    draw_chart(); draw_rose(); draw_numbers();
    static const char *const B[6] = { "<", ">", "MARK", "SWEEP", "CLEAR", "EXIT" };
    for (int i = 0; i < 6; i++) {
        int x = i * 80; gfx_px bc = i == 3 && sweeping ? C_ACC : C_BTN;
        gfx_fill(&S, x + 1, 228, 78, 22, bc);
        gfx_text(&S, x + 40 - gfx_text_w(B[i], GFX_FONT_S) / 2, 231, B[i], GFX_FONT_S, i == 3 && sweeping ? C_BG : C_TXT);
    }
    if (icap_ticks() < msg_until) { gfx_fill(&S, 0, 208, 480, 18, C_BAR); gfx_text(&S, 4, 209, msg, GFX_FONT_S, C_ACC); }
    else if (log_err) gfx_text(&S, 250, 209, log_err == ICAP_E_FULL ? "SD card full: not logged" : "log: write failed", GFX_FONT_S, C_BAD);
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; dirty = 1; } }
static uint32_t clear_t;
static void touch(int x, int y)
{
    if (V.half) { if (y < 20) view_to(0); else add_mark('M', heading, fx_peak(&R, C_HOLD)); return; }
    if (y < 20 && x >= 408 && x < 458) { view_to(1); return; }
    if (y < 20 && x >= 460) {
        static const char *const AB[] = { "Fox hunting: the S-meter (raw) a second,", "a chart, MARK a bearing, SWEEP a turn.", "Bearings from 2+ places: their crossing.",
                                          "Raw units: not calibrated to S units.", "Log: LOGS\\FOXLOG.CSV.", "Receive only: never transmits." };
        about_show(&S, "FOX", VERSION, "fox", AB, 6); dirty = 1; return; }
    if (y >= 226) {
        int b = x / 80;
        if (b == 0) heading = (heading - C_STEP + 360) % 360;
        else if (b == 1) heading = (heading + C_STEP) % 360;
        else if (b == 2) add_mark('M', heading, fx_peak(&R, C_HOLD));
        else if (b == 3) sweep_toggle();
        else if (b == 4) {
            if (icap_ticks() - clear_t < 3000u) { nmark = 0; cross_ok = 0; have_lobe = 0; SW.n = 0; fx_ring_init(&R); loudest = 0; say("cleared (the log keeps everything)"); clear_t = 0; }
            else { clear_t = icap_ticks(); say("CLEAR: touch again within 3 s to empty the screen"); }
        }
        else if (b == 5) quit = 1;
        dirty = 1; return;
    }
    int dx = x - CX, dy = y - CY;                             /* on the rose: set the heading there                 */
    if (dx * dx + dy * dy <= (CR + 14) * (CR + 14) && x >= 240) {
        double b = dm_atan2(dx, -dy) * 180.0 / DM_PI; if (b < 0) b += 360;
        heading = ((int)(b / C_STEP + 0.5) * C_STEP) % 360; dirty = 1;
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "FOX: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    { static char b[256]; if (read_file("FOX.CFG", b, sizeof b) < 0) b[0] = 0; kv_load(b, FOX_CK, FOX_NCK, CFG); }
    fx_ring_init(&R); log_header(); lb_t = icap_ticks();
    if (!ST()) say("no statistics block: needs B-ICAT API 22 (no S-meter)");
    else say("v" VERSION ": one reading a second; set the heading, MARK or SWEEP");
    struct bicat_input ev; uint32_t last = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_LEFT) { heading = (heading - C_STEP + 360) % 360; dirty = 1; }
            else if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_RIGHT) { heading = (heading + C_STEP) % 360; dirty = 1; }
            else if (ev.type == BICAT_IN_CHAR && (ev.code == 'm' || ev.code == 'M' || ev.code == ' ')) add_mark('M', heading, fx_peak(&R, C_HOLD));
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&V, &ev); if (y >= 0) touch(ev.x, y); }
        }
        poll_meter();
        if (lbn && icap_ticks() - lb_t > 10000u) log_flush();
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(40);
    }
    log_flush();
    view_close(&V);
    return 0;
}
