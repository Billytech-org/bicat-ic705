/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * SWLIST - B-ICAT shortwave broadcast list, "on air now" (v1.0, docs/research/FEATURE_GAP_COMPETITORS.md G56). Full
 * screen. Reads SWLIST.BIN (tools/mkswlist.py from an EiBi schedule CSV; no network) and lists what is on the air
 * at the current UTC minute: frequency, station, language, target, times; BAND (the radio's band, every band, or
 * one broadcast band), +1H (what comes on in an hour), UP / DN. A touch on an entry tunes the radio to it in AM
 * (B-ICAT's tune service, BICAT_CAP_TUNE: the owner's right for this app, 2026-12-25; tune=0 turns it off; never
 * while transmitting: B-ICAT refuses). Receive only. Time: the GPS's UTC, else the radio's clock less utcoff=.
 * Settings: SWLIST.CFG (kvcfg.h). Algorithm sources: apps/swlist/swl.h, apps/common/kvcfg.h. Schedule: EiBi
 * (eibispace.de), free to copy and distribute (EiBi README.TXT section A). */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/kvcfg.h"
#include "swl.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.0"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define ROWS 11
#define NMAX 200

enum { C_UTCOFF, C_TUNE, C_AM, C_IRR };
static int32_t CFG[SWL_NCK];

static struct view VW; static struct gfx_surf S;
static struct sw_rec M[NMAX]; static int nm, top, total, band_i, ahead, dirty = 1; static uint32_t t_draw;
static char season[4]; static int have_file = -1;     /* -1 not read yet, 0 missing, 1 read                       */
static int now_hhmm = -1, now_wd, now_md, now_pmd, utc_src;   /* utc_src 1 GPS, 2 the radio's clock               */
static char msg[64]; static int msg_bad; static uint32_t msg_t;
static uint8_t chunk[SW_RECSZ * 100];

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); *p = 0; return p; }
static void say(const char *t, int bad) { ps(msg, t); msg_bad = bad; msg_t = icap_ticks(); dirty = 1; }
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}
static uint32_t radio_khz(void) { struct icap_radio r; return icap_radio_state(&r) == 0 ? r.freq_hz / 1000u : 0; }
static int32_t days_civil(int y, int m, int d)          /* days from 1970-01-01 (H. Hinnant's days_from_civil)     */
{
    y -= m <= 2; int32_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void civil(int32_t z, int *m, int *d)            /* the inverse, month and day only                           */
{
    z += 719468; int32_t era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1); *m = (int)(mp < 10 ? mp + 3 : mp - 9);
}
/* UTC now (+ ahead hours): the GPS's, else the radio's clock less utcoff minutes; 0, or -1 */
static int utc_now(void)
{
    const struct bicat_stats *st = bicat_stats(); int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    utc_src = 0;
    if (st && st->utc_ok) {
        const char *dt = st->utc_date, *tm = st->utc_time; int ok = 1;
        for (int i = 0; i < 6; i++) if (dt[i] < '0' || dt[i] > '9' || tm[i] < '0' || tm[i] > '9') ok = 0;
        if (ok) { d = (dt[0] - '0') * 10 + dt[1] - '0'; mo = (dt[2] - '0') * 10 + dt[3] - '0'; y = 2000 + (dt[4] - '0') * 10 + dt[5] - '0';
                  h = (tm[0] - '0') * 10 + tm[1] - '0'; mi = (tm[2] - '0') * 10 + tm[3] - '0'; utc_src = 1; }
    }
    if (!utc_src) { struct icap_time t; if (icap_clock_now(&t) != 0 || t.year < 2000) return -1;
                    y = t.year; mo = t.mon; d = t.day; h = t.hour; mi = t.min; utc_src = 2; }
    int32_t m = (int32_t)(h * 60 + mi) - (utc_src == 2 ? CFG[C_UTCOFF] : 0) + ahead * 60, day = days_civil(y, mo, d);
    while (m < 0) { m += 1440; day--; }
    while (m >= 1440) { m -= 1440; day++; }
    int mm, dd; civil(day, &mm, &dd); now_md = mm * 100 + dd; civil(day - 1, &mm, &dd); now_pmd = mm * 100 + dd;
    now_wd = (int)((day % 7 + 7 + 3) % 7);              /* 1970-01-01 was a Thursday: Monday = 0                    */
    now_hhmm = (int)(m / 60 * 100 + m % 60);
    return 0;
}
/* the band filter: 0 the radio's band (its broadcast band, else +-100 kHz of the dial), 1 every band, 2.. SW_BANDS[1..] */
static int keep(const struct sw_rec *r)
{
    uint32_t khz = r->f10 / 100u;
    if (!CFG[C_IRR] && (r->flags & SW_F_IRR)) return 0;
    if (band_i == 1) return 1;
    if (band_i >= 2) return sw_band(khz) == band_i - 1;
    uint32_t dial = radio_khz(); int b = sw_band(dial);
    return b ? sw_band(khz) == b : khz + 100u >= dial && khz <= dial + 100u;
}
static void scan(void)
{
    nm = 0; total = 0;
    if (utc_now()) { have_file = have_file < 0 ? 1 : have_file; say("no clock: GPS fix, or the radio's clock (SWLIST.CFG utcoff=)", 1); return; }
    int fd = icap_open("SWLIST.BIN", ICAP_O_READ);
    if (fd < 0) { have_file = 0; return; }
    uint8_t h[SW_HDR];
    if (icap_read(fd, h, SW_HDR) != SW_HDR || h[0] != 'S' || h[1] != 'W' || h[2] != 'L' || h[3] != '1') { icap_close(fd); have_file = 0; say("SWLIST.BIN is not an SWL1 file", 1); return; }
    for (int i = 0; i < 3; i++) season[i] = h[8 + i] >= ' ' && h[8 + i] <= '~' ? (char)h[8 + i] : 0;
    season[3] = 0; have_file = 1;
    int n;
    while ((n = icap_read(fd, chunk, sizeof chunk)) >= SW_RECSZ) {
        for (int k = 0; k + SW_RECSZ <= n; k += SW_RECSZ) {
            struct sw_rec r; sw_rec(chunk + k, &r);
            if (!sw_on(&r, now_hhmm, now_wd, now_md, now_pmd)) continue;
            total++;
            if (keep(&r) && nm < NMAX) M[nm++] = r;
        }
        if (icap_should_stop()) break;
    }
    icap_close(fd);
    if (top > nm - ROWS) top = nm - ROWS;
    if (top < 0) top = 0;
    dirty = 1;
}

/* ---------------------------------------------------------------- screen */
static void btn(int x, int y, int w, int hh, const char *t, gfx_px c)
{
    gfx_fill(&S, x, y, w, hh, c); gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (hh - 16) / 2, t, GFX_FONT_S, C_TXT);
}
static const char *band_name(void)
{
    if (band_i == 1) return "all";
    if (band_i >= 2) return SW_BANDS[band_i - 1].name;
    int b = sw_band(radio_khz()); return b ? SW_BANDS[b].name : "dial";
}
static char *khz(char *p, uint32_t f10)
{
    char t[12], *q = pu(t, f10 / 100u); if (f10 % 100u) { *q++ = '.'; *q++ = (char)('0' + f10 / 10u % 10u); if (f10 % 10u) *q++ = (char)('0' + f10 % 10u); *q = 0; }
    for (int n = (int)(q - t); n < 7; n++) *p++ = ' ';
    return ps(p, t);
}
static void draw(void)
{
    if (VW.half) {
        gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
        gfx_text(&S, 8, 30, "SWLIST needs the full screen:", GFX_FONT_S, C_BAD);
        gfx_text(&S, 8, 48, "HOMEBREW > SETTINGS > Module region (t2exec=1)", GFX_FONT_S, C_TXT);
        view_present(&VW); dirty = 0; return;
    }
    gfx_fill(&S, 0, 0, W, S.h, C_BG);
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    char t[80], *p = ps(t, ahead ? "SW BROADCAST  IN 1 HOUR  " : "SW BROADCAST  ON AIR  ");
    if (now_hhmm >= 0) { p = p2(p, (uint32_t)now_hhmm / 100u); *p++ = ':'; p = p2(p, (uint32_t)now_hhmm % 100u); p = ps(p, utc_src == 1 ? "Z (GPS)" : "Z"); }
    gfx_text(&S, 6, 2, t, GFX_FONT_S, C_ACC);
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
    if (have_file == 0) {
        static const char *const T[] = { "SWLIST.BIN is not on the card.", "", "Make it on a PC from EiBi's schedule (free to",
                                         "copy, eibispace.de): download sked-<season>.csv,", "then: python3 tools/mkswlist.py sked-b26.csv",
                                         "SWLIST.BIN and copy it to the Apps folder." };
        for (int i = 0; i < 6; i++) gfx_text(&S, 10, 30 + i * 18, T[i], GFX_FONT_S, i ? C_DIM : C_TXT);
    } else {
        if (!nm) gfx_text(&S, 6, 28, "nothing on the air in this band now", GFX_FONT_S, C_DIM);
        for (int k = 0; k < ROWS && top + k < nm; k++) {
            const struct sw_rec *r = &M[top + k]; p = khz(t, r->f10); *p++ = ' ';
            char *c = p; for (int i = 0; r->name[i] && i < 22; i++) *p++ = r->name[i]; while (p < c + 23) *p++ = ' ';
            c = p; p = ps(p, r->lang); while (p < c + 4) *p++ = ' ';
            c = p; p = ps(p, r->tgt); while (p < c + 4) *p++ = ' ';
            p = p2(p, r->start / 100u); p = p2(p, r->start % 100u); *p++ = '-'; p = p2(p, r->end / 100u); p = p2(p, r->end % 100u);
            if (r->flags & SW_F_IRR) *p++ = '*';
            if (r->flags & (SW_F_LSB | SW_F_USB)) p = ps(p, r->flags & SW_F_LSB ? " LSB" : " USB");
            *p = 0;
            gfx_text(&S, 6, 24 + k * 17, t, GFX_FONT_S, r->flags & SW_F_IRR ? C_DIM : C_TXT);
        }
    }
    p = ps(t, "BAND "); ps(p, band_name()); btn(6, 216, 120, 22, t, C_BTN);
    btn(132, 216, 70, 22, ahead ? "NOW" : "+1H", C_BTN);
    btn(208, 216, 56, 22, "UP", C_BTN); btn(270, 216, 56, 22, "DN", C_BTN);
    gfx_fill(&S, 0, 239, W, 13, C_BG);
    if (msg[0]) gfx_text(&S, 6, 236, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
    else if (have_file == 1) {
        p = pu(t, (uint32_t)nm); if (nm == NMAX) *p++ = '+'; p = ps(p, " here, "); p = pu(p, (uint32_t)total); p = ps(p, " on air  EiBi "); p = ps(p, season);
        ps(p, CFG[C_TUNE] ? "  touch tunes" : "");
        gfx_text(&S, 6, 236, t, GFX_FONT_S, C_DIM);
    }
    view_present(&VW); dirty = 0; t_draw = icap_ticks();
}

/* ---------------------------------------------------------------- input */
static void tune_to(const struct sw_rec *r)
{
    if (!CFG[C_TUNE]) { say("tune on touch is off (SWLIST.CFG tune=0)", 1); return; }
    int fmd = CFG[C_AM] && !(r->flags & (SW_F_LSB | SW_F_USB)) ? 3 : 0;     /* 3 = AM (API 31); SSB entries: mode kept */
    int e = bicat_tune(r->f10 * 10u, fmd);
    char t[64], *p;
    if (e == 0) { char f[12]; khz(f, r->f10); const char *q = f; while (*q == ' ') q++;   /* no column padding here */
                  p = ps(t, "tuned "); p = ps(p, q); p = ps(p, " kHz"); p = ps(p, fmd ? " AM " : " "); ps(p, r->name); say(t, 0);
                  char l[48]; p = ps(l, "SWLIST tune "); ps(p, r->name); icap_decode_out(l); }
    else say(e == ICAP_E_PERM ? "this SWLIST.APP has no tune right" : e == ICAP_E_NOSYS ? "no tune service in this B-ICAT" : "the radio refused (transmitting?)", 1);
}
static void touch(int x, int y)
{
    if (y < 20) {
        if (x >= 450) {
            static const char *const AB[] = { "Shortwave broadcasts on the air now,", "from EiBi's schedule (SWLIST.BIN,",
                                              "tools/mkswlist.py). A touch tunes in", "AM. Schedule: EiBi, eibispace.de, free",
                                              "to copy and distribute. Receive only." };
            about_show(&S, "SWLIST", VERSION, "swlist", AB, 5);
        }
        dirty = 1; return;
    }
    if (y >= 24 && y < 24 + ROWS * 17) { int i = top + (y - 24) / 17; if (i < nm) tune_to(&M[i]); return; }
    if (y >= 216 && y < 238) {
        msg[0] = 0;
        if (x < 126) { band_i = (band_i + 1) % (SW_NBAND + 1); top = 0; scan(); }
        else if (x >= 132 && x < 202) { ahead = !ahead; top = 0; scan(); }
        else if (x >= 208 && x < 264) { top -= ROWS; if (top < 0) top = 0; }
        else if (x >= 270 && x < 326) { if (top + ROWS < nm) top += ROWS; }
        dirty = 1;
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&VW, 0) != 0) { icap_set_line(0, "SWLIST: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = VW.s;
    { static char b[256]; if (read_file("SWLIST.CFG", b, sizeof b) < 0) b[0] = 0; kv_load(b, SWL_CK, SWL_NCK, CFG); }
    scan();
    struct bicat_input ev; int quit = 0, last_min = now_hhmm; uint32_t last = 0, khz0 = radio_khz();
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&VW, &ev); if (y >= 0 && !VW.half) touch(ev.x, y); }
        }
        if (icap_ticks() - last >= 2000u) {                 /* a new minute, or the dial moved to another band       */
            last = icap_ticks(); uint32_t k = radio_khz();
            int hh = now_hhmm; utc_now();
            if (now_hhmm != last_min || (band_i == 0 && sw_band(k) != sw_band(khz0))) { last_min = now_hhmm; khz0 = k; scan(); }
            else if (now_hhmm != hh) dirty = 1;
        }
        if (msg[0] && !msg_bad && icap_ticks() - msg_t >= 6000u) { msg[0] = 0; dirty = 1; }
        if (dirty && icap_ticks() - t_draw >= 200u) draw();
        icap_sleep_ms(50);
    }
    view_close(&VW);
    return 0;
}
