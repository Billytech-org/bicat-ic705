/* NIXIE -- Billy-O-Matic nixie tube clock for the IC-705 (B-ICAT app, also runs on ICAP as a text clock).
 * Time from the radio's own clock (icap_clock_now). Original procedural tube art (nixie_draw.c, glyphs.h).
 *
 * v0.2 (owner's test 2026-11-29):
 *   HALF  six tubes HH:MM:SS in the B-ICAT overlay (shown while the screen area under it is empty)
 *   FULL  full screen: four big tubes HH:MM (or six, setting), the date, seconds, the radio's frequency
 *   short touch: HALF -> FULL -> MAP -> HALF;  hold 0.7 s and release: SETTINGS (B-ICAT form): theme, start in, full
 *   screen after idle, full screen shows, 12 / 24 h, the map's keys, ABOUT.  Idle = no touch and no frequency / mode / TX change.
 * v0.3 (2026-12-24, docs/superpowers/specs/2026-12-24-eight-features-design.md F2):
 *   MAP   gray-line world map, full screen (nixie_map.c): night shading with civil / nautical / astronomical twilight,
 *         the sub-solar point, UTC, local time (UTC + utcoff=) and the date, dots for the stations heard in the last
 *         1 / 3 / 12 / 24 h read from the day's logs (nxlog.h: SPOTS.TXT, the daily logs, BillyBEAST's positions,
 *         ICAPQSO.ADI; rescanned every 5 minutes, only what was appended), the own station as a cross. Touch a dot: its
 *         call, mode, time and distance. World map: NIXWORLD.BIC (tools/mkworld.py, Natural Earth, public domain).
 *   Themes: five built in + Custom (NIXIE.CFG custom_* colours, the template for your own; see README.md).
 * v0.4 (2026-12-25, gap G21, docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md):
 *   local time from the position (GPS fix, else the locator) with NIXTZ.BIN (tools/mktz.py, apps/common/tzgps.h),
 *         daylight saving included; tz=manual (or no table, no position) keeps the hand-set utcoff=. With the GPS's
 *         UTC the radio clock's offset is measured (to 15 minutes) for the logs, so utcoff= is only the fallback.
 *   HAM   a HamClock-style face (nixie_ham.c): UTC and local tubes, the half-size gray-line map with the Sun, the
 *         Moon (nxmoon.h) and the stations heard, next sunrise / sunset and moonrise / moonset, the Moon's phase.
 *         The cycle is HALF -> FULL -> MAP -> HAM -> HALF.
 * Settings in \IC-705\Apps\NIXIE.CFG. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "bicat.h"
#include "gfx.h"
#include "nixie_draw.h"
#include "nixie_map.h"
#include "nxcfg.h"
#include "nixie_ham.h"
#include "nxmoon.h"
#include "../common/tzgps.h"
#include "../common/about.h"

#define VERSION "0.4"
#define LONG_MS 700u
static void two(char *p, unsigned v) { p[0] = (char)('0' + v / 10); p[1] = (char)('0' + v % 10); }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
void *memset(void *d, int c, __SIZE_TYPE__ n);                          /* gcc -Os clears structs with it */
__attribute__((used)) void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *p = d; while (n--) *p++ = (uint8_t)c; return d; }

/* ---- settings (NIXIE.CFG) ---- */
static char v_theme[2] = "0", v_start[2] = "0", v_idle[6] = "0", v_shows[2] = "0", v_h12[2] = "0";
static char v_hours[2] = "1", v_modes[2] = "0", v_utcoff[7] = "0";       /* MAP: 3 h, all modes, the radio clock is UTC */
static char v_tz[2] = "0";                                               /* local time: 0 from the position, 1 utcoff  */
static const char *const HOURS[4] = { "1", "3", "12", "24" };
static struct nx_theme custom = { "Custom", 0xffecc4, 0xffb25c, 0xff7a1e, 0xff6010, 0x4a3426, 0x100c0a, 0x111111 };
static const char *const CKEY[7] = { "custom_core", "custom_hot", "custom_neon", "custom_halo", "custom_cathode", "custom_glass", "custom_bg" };
static uint32_t *cval(int i) { uint32_t *v[7] = { &custom.core, &custom.hot, &custom.neon, &custom.halo, &custom.cathode, &custom.glass, &custom.bg }; return v[i]; }
static int num(const char *p) { int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }
static int hexv(const char *p, uint32_t *o)
{
    uint32_t v = 0; int n = 0;
    for (; n < 6; n++, p++) { int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1; if (d < 0) break; v = v << 4 | (uint32_t)d; }
    if (n == 6) *o = v;
    return n == 6;
}
static void cfg_load(void)
{
    static char b[1024];
    int fd = icap_open("NIXIE.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char sv = *e; *e = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && *l != '#') {
            *v++ = 0;
            if (seq(l, "theme")) v_theme[0] = (char)('0' + (num(v) % (NX_NTHEME + 1)));
            else if (seq(l, "start")) v_start[0] = *v == 'h' || *v == '3' ? '3' : *v == 'm' || *v == '2' ? '2' : *v == 'f' || *v == '1' ? '1' : '0';
            else if (seq(l, "idle")) { int k = 0; while (v[k] >= '0' && v[k] <= '9' && k < 5) { v_idle[k] = v[k]; k++; } v_idle[k ? k : 1] = 0; if (!k) v_idle[0] = '0'; }
            else if (seq(l, "shows")) v_shows[0] = *v == '1' ? '1' : '0';
            else if (seq(l, "h12")) v_h12[0] = *v == '1' ? '1' : '0';
            else if (seq(l, "maphours")) { int h = num(v); v_hours[0] = h <= 1 ? '0' : h <= 3 ? '1' : h <= 12 ? '2' : '3'; }
            else if (seq(l, "mapmodes")) v_modes[0] = (char)('0' + num(v) % 6);
            else if (seq(l, "utcoff")) { int k = 0; while (v[k] && v[k] != '\r' && v[k] != ' ' && k < 6) { v_utcoff[k] = v[k]; k++; } v_utcoff[k] = 0; }
            else if (seq(l, "tz")) v_tz[0] = *v == 'm' ? '1' : '0';
            else for (int i = 0; i < 7; i++) if (seq(l, CKEY[i])) hexv(v, cval(i));
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int cfg_save(void)
{
    static char b[1024]; char *p = b;
    p = ps(p, "# NIXIE settings (written by NIXIE's SETTINGS). theme: 0-4 built in, 5 = the custom_* colours below.\n");
    p = ps(p, "# Custom theme: change the custom_* colours (RRGGBB hex), set theme=5. core = centre of the lit wire,\n");
    p = ps(p, "# hot / neon / halo = the glow outward, cathode = unlit wires, glass = tube body, bg = background.\n");
    p = ps(p, "theme="); p = ps(p, v_theme); p = ps(p, "\nstart="); p = ps(p, v_start[0] == '3' ? "ham" : v_start[0] == '2' ? "map" : v_start[0] == '1' ? "full" : "half");
    p = ps(p, "\nidle="); p = ps(p, v_idle); p = ps(p, "\nshows="); p = ps(p, v_shows); p = ps(p, "\nh12="); p = ps(p, v_h12);
    p = ps(p, "\n# world map: stations of the last maphours (1 3 12 24), mapmodes 0 all 1 FT8/FT4 2 WSPR 3 JS8 4 APRS 5 all but APRS,\n");
    p = ps(p, "# tz = auto: local time from the position (NIXTZ.BIN), manual: from utcoff; utcoff = hours the radio's clock\n");
    p = ps(p, "# is ahead of UTC (-5, 5.5; 0 = the clock is UTC), used without a GPS time or with tz=manual\nmaphours="); p = ps(p, HOURS[v_hours[0] - '0']);
    p = ps(p, "\nmapmodes="); p = ps(p, v_modes); p = ps(p, "\ntz="); p = ps(p, v_tz[0] == '1' ? "manual" : "auto");
    p = ps(p, "\nutcoff="); p = ps(p, v_utcoff); *p++ = '\n';
    for (int i = 0; i < 7; i++) {
        p = ps(p, CKEY[i]); *p++ = '=';
        for (int k = 20; k >= 0; k -= 4) *p++ = "0123456789ABCDEF"[*cval(i) >> k & 15];
        *p++ = '\n';
    }
    int fd = icap_open("NIXIE.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd);
    return w == p - b ? 0 : -1;
}
static void apply_theme(void) { int t = v_theme[0] - '0'; nx_set_theme(t < NX_NTHEME ? &nx_themes[t] : &custom); }

/* ---- the two views ---- */
static struct bicat_gfx G; static struct nx_surf S; static struct gfx_surf GS;
static int full, open_ok, shown[6], colon, mapv, map_full, hamv;   /* mapv: the MAP face, hamv: the HAM face (full screen) */
static int last_min = -1, ham_full = 1;                    /* the minute the MAP / HAM face last did its per-minute work */
static void reset_shown(void) { for (int i = 0; i < 6; i++) shown[i] = -2; colon = -1; }
static int view_open(int want_full)
{
    if (open_ok) { if (full) bicat_screen_close(); else bicat_gfx_close(); open_ok = 0; }
    full = want_full;
    int r = full ? bicat_screen_open(&G) : bicat_gfx_open(&G);
    if (r != 0 && full) { full = 0; r = bicat_gfx_open(&G); }              /* no full screen (t2exec, TX): half */
    if (r != 0) return -1;                             /* both surfaces are ARGB4444 (B-ICAT before 2026-11-29 said 1) */
    if (G.format != BICAT_GFX_ARGB4444 && !(full && G.format == 1)) { if (full) bicat_screen_close(); else bicat_gfx_close(); return -1; }
    open_ok = 1;
    S.px = G.px; S.w = G.w; S.h = G.h; S.stride = G.stride;
    GS.px = G.px; GS.w = G.w; GS.h = G.h; GS.stride = G.stride;
    nx_clear(&S, nx_bg()); reset_shown(); map_full = 1; last_min = -1; ham_full = 1;
    return 0;
}
static void present(void) { if (full) bicat_screen_present(); else bicat_gfx_present(); }

#define FULL_SC 26                         /* big tubes: 107 x 188                                              */
static const char *const DAY[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
static const char *const MON[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
static int dow(int y, int m, int d) { static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; if (m < 3) y--; return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; }
static void draw_clock(const struct icap_time *t)
{
    unsigned hr = t->hour;
    if (v_h12[0] == '1') { hr %= 12; if (!hr) hr = 12; }
    int d[6] = { (int)hr / 10, (int)hr % 10, t->min / 10, t->min % 10, t->sec / 10, t->sec % 10 };
    if (v_h12[0] == '1' && d[0] == 0) d[0] = -1;                          /* 12 h: dark leading tube           */
    int c = !(t->sec & 1);
    if (!full || v_shows[0] == '1') {                                     /* six tubes HH:MM:SS                 */
        static const int x0[6] = { 6, 74, 164, 232, 322, 390 }, cx[2] = { 142, 300 };
        int y = full ? 50 : 2;
        for (int i = 0; i < 6; i++) if (d[i] != shown[i]) { nx_tube(&S, x0[i], y, d[i], 16); shown[i] = d[i]; }
        if (c != colon) { for (int k = 0; k < 2; k++) nx_colon(&S, cx[k], y, c, 16); colon = c; }
    } else {                                                              /* four big tubes HH:MM               */
        static const int x0[4] = { 4, 113, 260, 369 };
        int y = 30;
        for (int i = 0; i < 4; i++) if (d[i] != shown[i]) { nx_tube(&S, x0[i], y, d[i], FULL_SC); shown[i] = d[i]; }
        if (c != colon) { nx_colon(&S, 222, y, c, FULL_SC); colon = c; }
    }
    if (full) {                                                           /* date, seconds, the radio           */
        gfx_px fg = GFX_ARGB(0xff, 0xc0, 0xb0, 0xa0), dim = GFX_ARGB(0xff, 0x80, 0x78, 0x70);
        gfx_fill(&GS, 0, 0, 480, 26, nx_bg());
        char b[48], *p = ps(b, DAY[dow(t->year, t->mon, t->day)]); *p++ = ' '; p = pu(p, t->day); *p++ = ' ';
        p = ps(p, MON[(t->mon + 11) % 12]); *p++ = ' '; p = pu(p, t->year); *p = 0;
        gfx_text(&GS, 6, 2, b, GFX_FONT_L, fg);
        if (v_shows[0] != '1') { char s[4]; two(s, t->sec); s[2] = 0; gfx_text(&GS, 480 - 6 - gfx_text_w(s, GFX_FONT_L), 2, s, GFX_FONT_L, fg); }
        gfx_fill(&GS, 0, 226, 480, 26, nx_bg());
        struct icap_radio rs; p = b;
        if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
            p = pu(p, rs.freq_hz / 1000000u); *p++ = '.'; uint32_t k = rs.freq_hz % 1000000u / 1000u;
            *p++ = (char)('0' + k / 100); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); p = ps(p, " MHz");
            if (rs.is_tx) p = ps(p, "  TX");
        }
        *p = 0; gfx_text(&GS, 6, 230, b, GFX_FONT_S, dim);
        const char *h = "touch: half  hold: settings  date: about"; gfx_text(&GS, 480 - 6 - gfx_text_w(h, GFX_FONT_S), 230, h, GFX_FONT_S, dim);
    }
    present();
}


/* ---- MAP: the gray-line world map (nixie_map.c draws, nxlog.h reads the logs) ---- */
#define NDOT 1024
#define WORLD_MAX 24576
struct mapmem { uint8_t world[WORLD_MAX]; struct nx_dot dot[NDOT]; char rbuf[2048]; };    /* in the app heap (46 KB) */
static struct mapmem *MM; static struct nx_world WORLD; static int world_ok;
static struct nx_dots DOTS; static char mycall[12], myloc[10]; static double my_lat, my_lon; static int my_ok;
static int sel = -1; static uint32_t sel_t, scan_t; static int scanned, scan_hours = -1, scan_off;
static int32_t loc_day, utc_day; static int loc_sod, utc_sod;          /* the radio's clock and UTC              */
static int clk_meas = 0x7fff;                                           /* the clock's offset measured with GPS UTC */
static int utc_off(void)                                  /* minutes the radio's clock is ahead of UTC              */
{
    int m;
    if (v_tz[0] == '0' && clk_meas != 0x7fff) return clk_meas;
    return nx_utcoff(v_utcoff, &m) ? m : 0;
}
static const struct bicat_stats *stats(void) { const struct bicat_stats *st = BICAT_HAS(stats) ? BICAT__S->stats() : 0; return st && st->magic == BICAT_STATS_MAGIC ? st : 0; }
static int dd(const char *p) { return p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' ? (p[0] - '0') * 10 + p[1] - '0' : -1; }
static void map_times(const struct icap_time *t)          /* UTC from the GPS when the radio says it is valid, else   */
{                                                         /* the radio's clock minus utcoff                         */
    loc_day = nx_days(t->year, t->mon, t->day); loc_sod = t->hour * 3600 + t->min * 60 + t->sec;
    const struct bicat_stats *st = stats();
    if (st && st->utc_ok) {
        int d = dd(st->utc_date), m = dd(st->utc_date + 2), y = dd(st->utc_date + 4), h = dd(st->utc_time), mi = dd(st->utc_time + 2), se = dd(st->utc_time + 4);
        if (d >= 1 && d <= 31 && m >= 1 && m <= 12 && y >= 0 && h >= 0 && h < 24 && mi >= 0 && mi < 60 && se >= 0 && se < 60) {
            utc_day = nx_days(2000 + y, m, d); utc_sod = h * 3600 + mi * 60 + se;
            int32_t dm = ((loc_day - utc_day) * 86400 + loc_sod - utc_sod) / 60;   /* to the nearest 15 minutes */
            dm = (dm + (dm >= 0 ? 7 : -7)) / 15 * 15;
            if (dm >= -14 * 60 && dm <= 14 * 60) clk_meas = (int)dm;
            return;
        }
    }
    int32_t sod = loc_sod - utc_off() * 60; utc_day = loc_day;
    while (sod < 0) { sod += 86400; utc_day--; }
    while (sod >= 86400) { sod -= 86400; utc_day++; }
    utc_sod = sod;
}
static int io_open(void *c, const char *n) { (void)c; return icap_open(n, ICAP_O_READ); }
static int io_read(void *c, int fd, void *b, uint32_t n) { (void)c; return icap_read(fd, b, n); }
static int io_seek(void *c, int fd, uint32_t o) { (void)c; return bicat_f_seek(fd, o); }
static void io_close(void *c, int fd) { (void)c; icap_close(fd); }
static const struct nx_io IO = { io_open, io_read, io_seek, io_close, 0 };
struct src { char name[16]; uint32_t off; uint8_t used, keep; };
static struct src SRC[8];
struct sctx { int kind; int32_t day; int off; };
static int own_call(const char *c)                        /* our own lines (CQ N0ME EM73) are not a station heard    */
{
    int i = 0; while (mycall[i] && c[i] == mycall[i]) i++;
    return mycall[0] && !mycall[i] && (!c[i] || c[i] == '-' || c[i] == '/');
}
static void on_line(void *u, const char *l, int n)
{
    struct sctx *c = u; struct nx_rec r; int ok;
    if (c->kind == 0) ok = nx_spot_line(l, n, &r);
    else if (c->kind == 1) ok = nx_daily_line(l, n, c->day, c->off, &r);
    else if (c->kind == 2) ok = nx_pcsv_line(l, n, c->day, c->off, &r);
    else ok = nx_adif_line(l, n, &r);
    if (ok && !own_call(r.call)) nx_dots_add(&DOTS, &r);
}
static void scan_one(int kind, int32_t day, const char *name, int32_t target)
{
    struct src *e = 0;
    for (int i = 0; i < 8 && !e; i++) if (SRC[i].used && seq(SRC[i].name, name)) e = &SRC[i];
    int fresh = !e;
    for (int i = 0; i < 8 && !e; i++) if (!SRC[i].used) { e = &SRC[i]; int k = 0; for (; name[k] && k < 15; k++) e->name[k] = name[k]; e->name[k] = 0; e->off = 0; }
    if (!e) return;
    int fd = icap_open(name, ICAP_O_READ);
    if (fd < 0) { e->used = 0; return; }                  /* not on the card (yet): looked for again next time       */
    e->used = 1; e->keep = 1;
    static const nx_key_fn KEY[4] = { nx_spot_key, nx_hms_key, nx_hms_key, nx_adif_key };
    int skip = 0;
    if (fresh) { e->off = nx_find(&IO, fd, KEY[kind], target, MM->rbuf); skip = e->off != 0; }
    struct sctx c = { kind, day, utc_off() };
    e->off = nx_scan(&IO, fd, e->off, skip, MM->rbuf, (int)sizeof MM->rbuf, on_line, &c);
    icap_close(fd);
}
static char *yymmdd(char *p, int32_t day) { int y, m, d; nx_civil(day, &y, &m, &d); two(p, (unsigned)(y % 100)); two(p + 2, (unsigned)m); two(p + 4, (unsigned)d); return p + 6; }
static void map_scan(void)                                /* the logs of today and yesterday (the radio's dates)     */
{
    int hrs = num(HOURS[v_hours[0] - '0']);
    if (hrs != scan_hours || utc_off() != scan_off) {    /* another window or offset (SETTINGS): from scratch */
        DOTS.n = 0; sel = -1; for (int i = 0; i < 8; i++) SRC[i].used = 0; scan_hours = hrs; scan_off = utc_off();
    }
    for (int i = 0; i < 8; i++) SRC[i].keep = 0;
    int32_t win = hrs * 60, utc_now = utc_day * 1440 + utc_sod / 60, loc_now = loc_day * 1440 + loc_sod / 60;
    scan_one(0, 0, "LOGS\\SPOTS.TXT", utc_now - win);
    for (int32_t d = loc_day - 1; d <= loc_day; d++) {
        if ((d + 1) * 1440 <= loc_now - win) continue;     /* yesterday is outside the window */
        char n[20], *p = ps(n, "LOGS\\"); ps(yymmdd(p, d), ".TXT")[0] = 0;
        scan_one(1, d, n, loc_now - win - d * 1440);
        p = ps(n, "LOGS\\P"); ps(yymmdd(p, d), ".CSV")[0] = 0;
        scan_one(2, d, n, loc_now - win - d * 1440);
        if (icap_should_stop()) return;
    }
    scan_one(3, 0, "LOGS\\ICAPQSO.ADI", utc_now - win);
    for (int i = 0; i < 8; i++) if (!SRC[i].keep) SRC[i].used = 0;
    scan_t = icap_ticks(); scanned = 1;
}
static int map_init(void)                                 /* the heap, NIXWORLD.BIC, our call and position           */
{
    if (MM) return 0;
    if (!icap_heap() || icap_heap_size() < sizeof(struct mapmem)) return -1;
    MM = (struct mapmem *)icap_heap();
    DOTS.d = MM->dot; DOTS.n = 0; DOTS.max = NDOT;
    int fd = icap_open("NIXWORLD.BIC", ICAP_O_READ);
    if (fd >= 0) { int n = icap_read(fd, MM->world, WORLD_MAX); icap_close(fd); world_ok = n > 0 && nx_world_parse(&WORLD, MM->world, (uint32_t)n) == 0; }
    const char *vf[2] = { "@MYCALL", "@MYLOC" }; char *dst[2] = { mycall, myloc };
    for (int k = 0; k < 2; k++) {
        int f = icap_open(vf[k], ICAP_O_READ); if (f < 0) continue;
        int n = icap_read(f, dst[k], (k ? sizeof myloc : sizeof mycall) - 1); icap_close(f);
        int j = 0; for (; j < (n > 0 ? n : 0) && dst[k][j] > ' '; j++) {}
        dst[k][j] = 0;
    }
    return 0;
}
static void map_own(void)
{
    const struct bicat_stats *st = stats();
    if (st && st->gps_fix && (st->lat_e5 || st->lon_e5)) { my_lat = st->lat_e5 / 1e5; my_lon = st->lon_e5 / 1e5; my_ok = 1; return; }
    int n = 0; while (myloc[n]) n++;
    my_ok = nx_grid_ll(myloc, n > 6 ? 6 : n, &my_lat, &my_lon);
}
/* local time: NIXTZ.BIN at the own position (tzgps.h; read through the card, a few dozen bytes a lookup) */
static struct tzg TZ; static int tz_ok = -1, loc_offm, loc_src; static char loc_abbr[6];
static int tz_rd(void *c, uint32_t off, void *b, uint32_t n) { int fd = *(int *)c; if (bicat_f_seek(fd, off) != 0) return -1; return icap_read(fd, b, n); }
static void tz_update(void)                               /* once a minute, after map_own                           */
{
    loc_offm = utc_off(); loc_src = 0; loc_abbr[0] = 0;
    if (v_tz[0] != '0' || !my_ok || !tz_ok) return;
    int fd = icap_open("NIXTZ.BIN", ICAP_O_READ); if (fd < 0) return;   /* not on the card: looked for again later */
    static uint8_t tb[256];
    TZ.ctx = &fd;
    if (tz_ok < 0) tz_ok = tzg_open(&TZ, tz_rd, &fd, tb, sizeof tb) == 0;  /* checked once (CRC); refused: manual */
    if (tz_ok > 0) {
        int32_t la = (int32_t)(my_lat * 1e5), lo = (int32_t)(my_lon * 1e5); struct tzg_rule r;
        int i = tzg_cell(&TZ, la, lo), dst = 0;
        if (i == TZG_SEA) tzg_nautical(lo, &r);
        if (i == TZG_SEA || (i >= 0 && tzg_rule(&TZ, i, &r) == 0)) {
            loc_offm = tzg_offset(&r, utc_day, utc_sod / 60, &dst); loc_src = i == TZG_SEA ? 2 : 1;
            const char *a = dst ? r.da : r.sa; int k = 0; for (; a[k] && k < 5; k++) loc_abbr[k] = a[k]; loc_abbr[k] = 0;
        }
    }
    icap_close(fd);
}
static char *hm(char *p, int m) { m = (m % 1440 + 1440) % 1440; two(p, (unsigned)(m / 60)); p[2] = ':'; two(p + 3, (unsigned)(m % 60)); return p + 5; }
static void map_tick(const struct icap_time *t)           /* once a second; the whole map once a minute or on demand */
{
    map_times(t);
    if (!scanned || icap_ticks() - scan_t >= 300000u || num(HOURS[v_hours[0] - '0']) != scan_hours || utc_off() != scan_off) { map_scan(); map_full = 1; }
    if (sel >= 0 && icap_ticks() - sel_t > 10000u) { sel = -1; map_full = 1; }
    if (utc_sod / 60 != last_min) { last_min = utc_sod / 60; map_full = 1; map_own(); tz_update(); }
    struct nx_face f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.world = world_ok ? &WORLD : 0; nx_sun_at(&f.sun, utc_day, utc_sod);
    { struct nx_moon mo; nx_moon_at(&mo, utc_day, utc_sod); f.moon = 1; f.moon_lat = mo.sl_lat; f.moon_lon = mo.sl_lon; }   /* v0.4 */
    f.dot = DOTS.d; f.ndot = DOTS.n; f.now = utc_day * 1440 + utc_sod / 60; f.hours = num(HOURS[v_hours[0] - '0']);
    static const uint8_t MASK[6] = { 0x1f, 1 << NX_C_FTX, 1 << NX_C_WSPR, 1 << NX_C_JS8, 1 << NX_C_APRS, 0x1f & ~(1 << NX_C_APRS) };
    f.cls_mask = MASK[(v_modes[0] - '0') % 6];
    f.own = my_ok; f.own_lat = my_lat; f.own_lon = my_lon; f.sel = sel;
    char u[16], l1[48], l2[64], *p = u;
    two(p, (unsigned)(utc_sod / 3600)); p[2] = ':'; two(p + 3, (unsigned)(utc_sod / 60 % 60)); p[5] = ':'; two(p + 6, (unsigned)(utc_sod % 60)); ps(p + 8, " UTC")[0] = 0;
    int32_t ls = utc_sod + loc_offm * 60, ld = utc_day; while (ls < 0) { ls += 86400; ld--; } while (ls >= 86400) { ls -= 86400; ld++; }
    int y, mo, d; nx_civil(ld, &y, &mo, &d);
    p = ps(l1, "LOCAL "); two(p, (unsigned)(ls / 3600)); p[2] = ':'; two(p + 3, (unsigned)(ls / 60 % 60)); p[5] = ':'; two(p + 6, (unsigned)(ls % 60)); p += 8;
    if (loc_abbr[0]) { *p++ = ' '; p = ps(p, loc_abbr); }
    p = ps(p, "  "); p = ps(p, DAY[dow(y, mo, d)]); *p++ = ' '; p = pu(p, (uint32_t)d); *p++ = ' '; p = ps(p, MON[mo - 1]); *p++ = ' '; p = pu(p, (uint32_t)y); *p = 0;
    p = l2;
    if (!world_ok) p = ps(p, "no NIXWORLD.BIC  ");
    if (my_ok) {
        double r = 0, s2 = 0; int e = nx_sun_event(utc_day, my_lat, my_lon, -0.833, &r, &s2);
        p = ps(p, myloc[0] && !(stats() && stats()->gps_fix) ? myloc : "GPS");
        if (e == 0) { p = ps(p, " sun "); p = hm(p, (int)(r + 0.5)); *p++ = '-'; p = hm(p, (int)(s2 + 0.5)); p = ps(p, " UTC"); }
        else p = ps(p, e > 0 ? " sun up all day" : " sun down all day");
        p = ps(p, "  ");
    }
    p = pu(p, (uint32_t)nx_dots_shown(&f)); p = ps(p, " heard in "); p = ps(p, HOURS[v_hours[0] - '0']); ps(p, " h")[0] = 0;
    f.t_utc = u; f.t_line1 = l1; f.t_line2 = l2; f.t_hint = "hold: settings";
    nx_map_draw(&GS, &f, 0, map_full ? NX_MAP_H : NX_BAND_TOP);
    map_full = 0;
    present();
}
static int map_touch(int x, int y)                        /* a touch on a dot: select it; 1 = taken               */
{
    struct nx_face f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.dot = DOTS.d; f.ndot = DOTS.n; f.now = utc_day * 1440 + utc_sod / 60; f.hours = num(HOURS[v_hours[0] - '0']);
    static const uint8_t MASK[6] = { 0x1f, 1 << NX_C_FTX, 1 << NX_C_WSPR, 1 << NX_C_JS8, 1 << NX_C_APRS, 0x1f & ~(1 << NX_C_APRS) };
    f.cls_mask = MASK[(v_modes[0] - '0') % 6];
    int i = nx_dot_at(&f, x, y, 9);
    if (i < 0) return 0;
    sel = i; sel_t = icap_ticks(); map_full = 1;
    return 1;
}

/* ---- HAM: the HamClock-style face (nixie_ham.c draws) ---- */
static void ham_tick(const struct icap_time *t)
{
    map_times(t);
    if (utc_sod / 60 != last_min) { last_min = utc_sod / 60; map_own(); tz_update(); }
    if (MM && (!scanned || icap_ticks() - scan_t >= 300000u || num(HOURS[v_hours[0] - '0']) != scan_hours || utc_off() != scan_off)) map_scan();
    static struct nx_face f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.world = world_ok ? &WORLD : 0; f.dot = DOTS.d; f.ndot = MM ? DOTS.n : 0; f.now = utc_day * 1440 + utc_sod / 60;
    f.hours = num(HOURS[v_hours[0] - '0']); f.sel = -1;
    static const uint8_t MASK[6] = { 0x1f, 1 << NX_C_FTX, 1 << NX_C_WSPR, 1 << NX_C_JS8, 1 << NX_C_APRS, 0x1f & ~(1 << NX_C_APRS) };
    f.cls_mask = MASK[(v_modes[0] - '0') % 6];
    struct nx_ham_in in; for (unsigned i = 0; i < sizeof in; i++) ((char *)&in)[i] = 0;
    in.utc_day = utc_day; in.utc_sod = utc_sod; in.loc_off = loc_offm; in.loc_abbr = loc_abbr; in.loc_src = loc_src;
    in.own = my_ok; in.lat = my_lat; in.lon = my_lon; in.gps = stats() && stats()->gps_fix; in.call = mycall; in.grid = myloc;
    in.map = &f;
    nx_ham_draw(&GS, &S, &in, ham_full);
    ham_full = 0;
    present();
}

/* ---- settings form, ABOUT ---- */
static struct bicat_field F[] = {
    { "CLOCK", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Theme", v_theme, 1, BICAT_FK_OPT, 0, "Classic neon|Ice blue|Phosphor|Violet argon|Red alert|Custom (NIXIE.CFG)" },
    { "Start in", v_start, 1, BICAT_FK_OPT, 0, "Half screen|Full screen|World map|Ham clock" },
    { "Full after idle (s)", v_idle, 5, BICAT_FK_NUM, 0, 0 },
    { "Full screen shows", v_shows, 1, BICAT_FK_OPT, 0, "HH:MM big|HH:MM:SS" },
    { "Hours", v_h12, 1, BICAT_FK_OPT, 0, "24 h|12 h" },
    { "WORLD MAP", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Stations of the last", v_hours, 1, BICAT_FK_OPT, 0, "1 h|3 h|12 h|24 h" },
    { "Stations shown", v_modes, 1, BICAT_FK_OPT, 0, "All|FT8 / FT4|WSPR|JS8|APRS|All but APRS" },
    { "LOCAL TIME", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Local time from", v_tz, 1, BICAT_FK_OPT, 0, "Position (GPS / locator)|The offset below" },
    { "Clock ahead of UTC (h)", v_utcoff, 6, BICAT_FK_TEXT, 0, 0 },
    { "ABOUT", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "NIXIE v" VERSION " - Billy-O-Matic nixie clock", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Original tube art, radio clock; MIT licence", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Manual: billytech.org/ham/icom/ic705/nixie", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Own theme: NIXIE.CFG custom_* + Custom", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Touch: half/full/map/ham. Hold: here", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Map: Natural Earth (public domain)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Time zones: IANA tz + Natural Earth", 0, 0, BICAT_FK_HEAD, 0, 0 },
};
static int settings(void)                         /* 1 = the app was asked to stop meanwhile                       */
{
    int was_full = full;
    if (!full && view_open(1) != 0) { view_open(0); return 0; }
    if (!full) { view_open(0); return 0; }                                /* no full screen here: no form      */
    struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.title = "NIXIE SETTINGS"; f.fld = F; f.n = (uint8_t)(sizeof F / sizeof F[0]); f.sel = 1;
    int stop = 0;
    for (;;) {
        int r = bicat_form_poll(&f);
        if (r == BICAT_FORM_SAVE) { f.status = cfg_save() == 0 ? "Saved to NIXIE.CFG" : "SD card: not saved"; f.dirty = 0; f.redraw = 1; apply_theme(); }
        if (r == BICAT_FORM_CHANGED) apply_theme();
        if (r == BICAT_FORM_EXIT) break;
        if (icap_should_stop()) { stop = 1; break; }
        icap_sleep_ms(20);
    }
    apply_theme();
    if (!stop) view_open(was_full);
    return stop;
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    icap_set_line(0, "BILLY-O-MATIC NIXIE v" VERSION);
    cfg_load(); apply_theme();
    int gfx = bicat_present() && view_open(v_start[0] != '0') == 0;
    if (gfx && map_init() != 0) icap_set_line(2, "MAP: app heap too small");
    if (gfx && full && v_start[0] == '2' && MM) mapv = 1;
    if (gfx && full && v_start[0] == '3') hamv = 1;
    int last_sec = -1, down = 0, long_done = 0, want_set = 0, down_x = 0, down_y = 0; uint32_t t_down = 0, last_act = icap_ticks(), last_f = 0; uint8_t last_m = 0, last_tx = 0;
    struct bicat_input e;
    while (!icap_should_stop()) {
        struct icap_time t;
        if (icap_clock_now(&t) != 0) { icap_set_line(1, "no radio clock on this runtime"); icap_sleep_ms(1000); continue; }
        int act = 0, toggle = 0, to_half = 0;
        while (gfx && bicat_input_get(&e)) {
            int mine = e.flags & (BICAT_INF_PANEL | BICAT_INF_GRAB);
            if (e.type == BICAT_IN_TOUCH_DOWN && mine && full && e.y - BICAT_SCREEN_Y < (mapv ? 40 : hamv ? 18 : 26)) {   /* date bar: ABOUT      */
                static const char *const L[] = { "Billy-O-Matic nixie tube clock.", "Time from the radio's own clock.", "Touch: half, full, map, ham clock.",
                                                 "Hold 0.7 s: settings, five themes and", "your own (NIXIE.CFG custom_* colours).", "Original tube art, no bitmaps." };
                about_show(&GS, "NIXIE", VERSION, "nixie", L, 6);   /* (the MAP face is redrawn whole after it) */
                view_open(1); last_sec = -1; act = 1; continue;
            }
            if (e.type == BICAT_IN_TOUCH_DOWN && mine) { down = 1; long_done = 0; t_down = icap_ticks(); act = 1; down_x = e.x; down_y = e.y - BICAT_SCREEN_Y; }
            else if (e.type == BICAT_IN_TOUCH_UP && down) {
                down = 0; act = 1;
                if (long_done) want_set = 1;
                else if (!(mapv && full && map_touch(down_x, down_y))) { toggle = 1; if (mapv && sel >= 0) { sel = -1; } }   /* a dot: its details */
            }
            else if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT && full) to_half = 1;   /* EXIT in full / map: half */
        }
        if (gfx && down && !long_done && icap_ticks() - t_down >= LONG_MS) {          /* held: settings on release   */
            long_done = 1;                                    /* (B-ICAT hides a full screen held 2 s: release first) */
            const char *h = "release for SETTINGS"; int w = gfx_text_w(h, GFX_FONT_L), y = full ? 2 : 48;
            gfx_fill(&GS, (480 - w) / 2 - 8, y - 2, w + 16, 28, GFX_ARGB(0xff, 0x20, 0x28, 0x30));
            gfx_text(&GS, (480 - w) / 2, y, h, GFX_FONT_L, GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)); present();
        }
        if (gfx && want_set) {
            want_set = 0;
            if (settings()) break;
            last_sec = -1; last_act = icap_ticks();
        }
        if (gfx && toggle) {                                                 /* HALF -> FULL -> MAP -> HAM -> HALF */
            if (!full) { mapv = hamv = 0; view_open(1); }
            else if (!mapv && !hamv && MM) { mapv = 1; map_full = 1; last_min = -1; }
            else if (!hamv) { mapv = 0; hamv = 1; sel = -1; view_open(1); }
            else { hamv = 0; view_open(0); }
            last_sec = -1;
        }
        if (gfx && to_half) { mapv = hamv = 0; sel = -1; view_open(0); last_sec = -1; }
        struct icap_radio rs;
        if (icap_radio_state(&rs) == 0) { if (rs.freq_hz != last_f || rs.mode != last_m || rs.is_tx != last_tx) act = 1; last_f = rs.freq_hz; last_m = rs.mode; last_tx = rs.is_tx; }
        if (act) last_act = icap_ticks();
        int idle = num(v_idle);
        if (gfx && !full && idle > 0 && icap_ticks() - last_act >= (uint32_t)idle * 1000u) {   /* idle: the start face if full, else FULL */
            view_open(1); mapv = full && v_start[0] == '2' && MM; hamv = full && v_start[0] == '3'; last_sec = -1; last_act = icap_ticks();
        }
        if (t.sec != last_sec) {
            last_sec = t.sec;
            if (gfx && open_ok) {
                if (mapv && full) map_tick(&t); else if (hamv && full) ham_tick(&t); else draw_clock(&t);
            }
            char line[24] = "radio clock 00:00:00";
            two(line + 12, t.hour); two(line + 15, t.min); two(line + 18, t.sec);
            icap_set_line(1, line);
        }
        icap_sleep_ms(30);
    }
    if (open_ok) { if (full) bicat_screen_close(); else bicat_gfx_close(); }
    return 0;
}
