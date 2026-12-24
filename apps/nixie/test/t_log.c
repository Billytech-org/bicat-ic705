/* Host test: nxlog.h - every log format NIXIE MAP reads (synthetic lines as B-ICAT's writers make them, malformed
 * lines, locators at the map's edges), the dot table, and the time bisection / incremental scan on an in-memory
 * "card" whose seeks past the end fail as Icom's file system does.   cc -O2 -I.. t_log.c -lm -o t_log && ./t_log
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nxlog.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static int32_t T(int y, int mo, int d, int h, int mi) { return nx_days(y, mo, d) * 1440 + h * 60 + mi; }

/* kind: 0 spot, 1 daily (day 2026-12-24, radio clock 6 h behind UTC: utcoff -360), 2 position CSV, 3 ADIF */
static void line(int kind, const char *l, int ok, const char *call, int cls, double lat, double lon, int32_t t)
{
    struct nx_rec r; memset(&r, 0, sizeof r);
    int32_t day = nx_days(2026, 12, 24), n = (int32_t)strlen(l);
    int got = kind == 0 ? nx_spot_line(l, n, &r) : kind == 1 ? nx_daily_line(l, n, day, -360, &r)
            : kind == 2 ? nx_pcsv_line(l, n, day, -360, &r) : nx_adif_line(l, n, &r);
    CHECK(got == ok, "[%d] %s: got %d, want %d (%s)", kind, l, got, ok, r.call);
    if (!ok || !got) return;
    CHECK(!strcmp(r.call, call), "[%d] %s: call %s, want %s", kind, l, r.call, call);
    CHECK(r.cls == cls, "[%d] %s: class %d, want %d", kind, l, r.cls, cls);
    CHECK(fabs(r.lat - lat) < 1e-6 && fabs(r.lon - lon) < 1e-6, "[%d] %s: %.4f %.4f, want %.4f %.4f", kind, l, r.lat, r.lon, lat, lon);
    CHECK(r.t == t, "[%d] %s: t %d, want %d", kind, l, r.t, t);
}

static void t_tokens(void)
{
    CHECK(nx_is_grid("EM73", 4) && nx_is_grid("FN31pr", 6) && nx_is_grid("AA00", 4) && nx_is_grid("RR99", 4), "grids");
    CHECK(!nx_is_grid("RR73", 4) && !nx_is_grid("em73", 4) && !nx_is_grid("EM7", 3) && !nx_is_grid("-12", 3) && !nx_is_grid("R-12", 4), "not grids");
    CHECK(nx_callish("N0ABC", 5) && nx_callish("PJ4/N0ABC", 9) && nx_callish("N0ABC/P", 7) && nx_callish("9A1AA", 5), "calls");
    CHECK(!nx_callish("CQ", 2) && !nx_callish("73", 2) && !nx_callish("EM73", 4) && !nx_callish("N0ABCDEFGHIJ", 12) &&
          !nx_callish("/N0A", 4) && !nx_callish("R-12", 4) && !nx_callish("...", 3), "not calls");
    char c[NX_CALL]; double la, lo;
    CHECK(nx_msg_station("CQ N0ABC EM73", 13, c, &la, &lo) && !strcmp(c, "N0ABC"), "CQ");
    CHECK(nx_msg_station("CQ POTA N0ABC EM73", 18, c, &la, &lo) && !strcmp(c, "N0ABC"), "CQ POTA");
    CHECK(!nx_msg_station("N0XYZ N0ABC RR73", 16, c, &la, &lo), "RR73");
    CHECK(!nx_msg_station("N0XYZ N0ABC -12", 15, c, &la, &lo), "report");
    CHECK(!nx_msg_station("CQ EM73", 7, c, &la, &lo), "no sender");
    CHECK(!nx_msg_station("", 0, c, &la, &lo), "empty");
}

static void t_lines(void)
{
    double la, lo;
    nx_grid_ll("EM73", 4, &la, &lo);
    line(0, "2026-12-24 120015 FT8 14074000 -12  0.3 1234 ~  CQ N0ABC EM73", 1, "N0ABC", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 0));
    nx_grid_ll("FN31", 4, &la, &lo);
    line(0, "2026-12-24 120015 FT8 14074000  -5  0.1  812 ~  N0XYZ N0DEF FN31", 1, "N0DEF", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 0));
    line(0, "2026-12-24 120015 FT8 14074000  -5  0.1  812 ~  N0XYZ N0DEF RR73", 0, 0, 0, 0, 0, 0);
    nx_grid_ll("JO22", 4, &la, &lo);
    line(0, "2026-12-24 120030  14080000 -12 +0.3 1234 ~  CQ N0FT4 JO22", 1, "N0FT4", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 0));
    nx_grid_ll("DM79", 4, &la, &lo);
    line(0, "2026-12-24 120200 WSPR 14095600 WSPR 1200 -20  0.3 14.097100  0 N0WSP DM79 37", 1, "N0WSP", NX_C_WSPR, la, lo, T(2026, 12, 24, 12, 2));
    nx_grid_ll("RR99", 4, &la, &lo);
    line(0, "2026-12-24 120215 Q65 50313000 -20 0.2 1500 ~  CQ N0QSF RR99", 1, "N0QSF", NX_C_OTHER, la, lo, T(2026, 12, 24, 12, 2));
    nx_grid_ll("AA00", 4, &la, &lo);
    line(0, "2026-12-24 235959 FT8 14074000 -1 0.1 900 ~  CQ DX N0DX AA00", 1, "N0DX", NX_C_FTX, la, lo, T(2026, 12, 24, 23, 59));
    nx_grid_ll("EM74", 4, &la, &lo);
    line(0, "2026-12-24 120245 FT8 14074000 -1 0.1 900 ~  N0ABC <N0HSH> R EM74", 1, "N0HSH", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 2));
    line(0, "2026-12-24 120300  7030000 CW N0CW CQ 22WPM tone 600 pitch 600 CWDX", 0, 0, 0, 0, 0, 0);
    line(0, "2026-13-24 120015 FT8 14074000 -12  0.3 1234 ~  CQ N0ABC EM73", 0, 0, 0, 0, 0, 0);
    line(0, "2026-12-24 1200 FT8 14074000 -12 ~ CQ N0ABC EM73", 0, 0, 0, 0, 0, 0);
    line(0, "garbage", 0, 0, 0, 0, 0, 0);
    line(0, "", 0, 0, 0, 0, 0, 0);
    /* daily log: the radio's clock is 6 h behind UTC (utcoff -360): 06:00 local = 12:00 UTC */
    nx_grid_ll("EM73", 4, &la, &lo);
    line(1, "06:00:15 FT8 14074.00 060015 -12  0.3 1234 ~  CQ N0ABC EM73 |DX 9120km", 1, "N0ABC", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 0));
    nx_grid_ll("EM64", 4, &la, &lo);
    line(1, "06:01:00 JS8 7078.00 JS8 060100 1500 N N0JS: @ALLCALL CQ CQ EM64 #", 1, "N0JS", NX_C_JS8, la, lo, T(2026, 12, 24, 12, 1));
    nx_grid_ll("JO22", 4, &la, &lo);
    line(1, "23:59:00 FT4 7047.50 FT4 235900 -12 +0.3 1234 + CQ N0FT4 JO22", 1, "N0FT4", NX_C_FTX, la, lo, T(2026, 12, 25, 5, 59));
    /* an app the class table does not know (SCOPE3D) names the mode as the text's first word: its class, so the
       line merges with the same decode in SPOTS.TXT (empty mode: FT8 / FT4) instead of making a second, white dot */
    nx_grid_ll("EM63", 4, &la, &lo);
    line(1, "04:31:31 SCOPE3D 14100.00 FT8 043115  -5 -0.9 2380 ~  CQ N0DIG EM63", 1, "N0DIG", NX_C_FTX, la, lo, T(2026, 12, 24, 10, 31));
    line(1, "04:31:31 SCOPE3D 14100.00 FT4 043115  -5 -0.9 2380 + CQ N0DIG EM63", 1, "N0DIG", NX_C_FTX, la, lo, T(2026, 12, 24, 10, 31));
    nx_grid_ll("JO22", 4, &la, &lo);
    line(1, "04:31:31 Q65 50313.00 CQ N0QSF JO22", 1, "N0QSF", NX_C_OTHER, la, lo, T(2026, 12, 24, 10, 31));
    line(1, "06:01:30 BEAST 144.39 N0APR-9>APRS: !3331.20N/08648.00W>", 0, 0, 0, 0, 0, 0);
    line(1, "--:--:-- FT8 14074.00 CQ N0ABC EM73", 0, 0, 0, 0, 0, 0);
    line(1, "06:02:00 FT8", 0, 0, 0, 0, 0, 0);
    line(1, "06:02:00  14074.00 CQ N0ABC EM73", 0, 0, 0, 0, 0, 0);
    /* BillyBEAST positions */
    line(2, "06:03:00,N0APR-9,33.520000,-86.800000,180,40,90,>", 1, "N0APR-9", NX_C_APRS, 33.52, -86.8, T(2026, 12, 24, 12, 3));
    line(2, "06:03:10,N0SOU,-33.870000,151.210000,0,0,0,/", 1, "N0SOU", NX_C_APRS, -33.87, 151.21, T(2026, 12, 24, 12, 3));
    line(2, "06:03:00,N0APR-9,0.000000,0.000000,0,0,0,/", 0, 0, 0, 0, 0, 0);
    line(2, "06:03:00,N0APR-9,95.000000,10.000000,0,0,0,/", 0, 0, 0, 0, 0, 0);
    line(2, "06:03:00,N0APR-9,abc,10.0,0,0,0,/", 0, 0, 0, 0, 0, 0);
    line(2, "06:03:00,n0 bad,33.5,10.0,0,0,0,/", 0, 0, 0, 0, 0, 0);
    line(2, "--:--:--,N0APR-9,33.5,-86.8,0,0,0,/", 0, 0, 0, 0, 0, 0);
    /* the QSO log */
    nx_grid_ll("FN31pr", 6, &la, &lo);
    line(3, "<CALL:5>N0ADI <GRIDSQUARE:6>FN31pr <MODE:4>MFSK <SUBMODE:3>FT4 <RST_SENT:3>-10 <QSO_DATE:8>20261224 <TIME_ON:6>120400 "
            "<TIME_OFF:6>120500 <FREQ:9>14.080000 <STATION_CALLSIGN:4>N0ME <MY_GRIDSQUARE:4>EM73 <EOR>", 1, "N0ADI", NX_C_FTX, la, lo, T(2026, 12, 24, 12, 4));
    nx_grid_ll("EM73", 4, &la, &lo);
    line(3, "<CALL:5>n0low <MY_GRIDSQUARE:4>JO22 <GRIDSQUARE:4>EM73 <MODE:3>JS8 <SUBMODE:0> <QSO_DATE:8>20261224 <TIME_ON:4>1205 <EOR>", 1, "N0LOW", NX_C_JS8, la, lo, T(2026, 12, 24, 12, 5));
    line(3, "<CALL:5>N0NOG <GRIDSQUARE:0> <MODE:3>FT8 <QSO_DATE:8>20261224 <TIME_ON:6>120400 <EOR>", 0, 0, 0, 0, 0, 0);
    line(3, "B-ICAT QSO log", 0, 0, 0, 0, 0, 0);
    line(3, "<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>", 0, 0, 0, 0, 0, 0);
    line(3, "<CALL:9>N0ABC <GRIDSQUARE:4>EM73", 0, 0, 0, 0, 0, 0);
}

static void t_dots(void)
{
    struct nx_dot d[3]; struct nx_dots D = { d, 0, 3 }; struct nx_rec r; memset(&r, 0, sizeof r);
    strcpy(r.call, "N0A"); r.cls = 0; r.lat = 33.5; r.lon = -85; r.t = 100; nx_dots_add(&D, &r);
    r.t = 90; r.lat = 10; nx_dots_add(&D, &r);                     /* older report: ignored */
    CHECK(D.n == 1 && d[0].lat == 3350 && d[0].t == 100, "older ignored");
    r.t = 110; r.lat = -12.345; r.lon = 179.996; nx_dots_add(&D, &r);   /* newer: moves */
    CHECK(D.n == 1 && d[0].lat == -1235 && d[0].lon == 18000 && d[0].t == 110, "newer moves (%d %d)", d[0].lat, d[0].lon);
    r.cls = 3; nx_dots_add(&D, &r); CHECK(D.n == 2, "same call, other mode: own dot");
    strcpy(r.call, "N0B"); r.cls = 0; r.t = 50; nx_dots_add(&D, &r); CHECK(D.n == 3, "third");
    strcpy(r.call, "N0C"); r.t = 40; nx_dots_add(&D, &r);           /* full, older than all: dropped */
    CHECK(D.n == 3 && strcmp(d[2].call, "N0C"), "full: older than all dropped");
    strcpy(r.call, "N0D"); r.t = 200; nx_dots_add(&D, &r);          /* full: the oldest (N0B, 50) goes */
    CHECK(D.n == 3 && !strcmp(d[2].call, "N0D") && d[2].t == 200, "full: oldest replaced");
    strcpy(r.call, "N0LONGCALL9"); nx_dots_add(&D, &r);             /* cut to 10 */
}

/* ---- an in-memory card ---- */
static char *FB; static uint32_t FN, POS; static int nseek, nread;
static int m_open(void *c, const char *n) { (void)c; (void)n; POS = 0; return 0; }
static int m_read(void *c, int fd, void *b, uint32_t n) { (void)c; (void)fd; nread++; if (POS >= FN) return 0; if (n > FN - POS) n = FN - POS; memcpy(b, FB + POS, n); POS += n; return (int)n; }
static int m_seek(void *c, int fd, uint32_t o) { (void)c; (void)fd; nseek++; if (o > FN) { POS = FN; return -5; } POS = o; return 0; }
static void m_close(void *c, int fd) { (void)c; (void)fd; }
static const struct nx_io IO = { m_open, m_read, m_seek, m_close, 0 };
struct cnt { int n, bad; int32_t first, last, prev; };
static void cb_spot(void *u, const char *l, int n)
{
    struct cnt *c = u; struct nx_rec r;
    if (!nx_spot_line(l, n, &r)) { c->bad++; return; }
    if (!c->n) c->first = r.t;
    if (r.t < c->prev) c->bad++;
    c->prev = c->last = r.t; c->n++;
}

static void t_card(void)
{
    /* 3 days of FT8 spots, a line every 15 s: about 1 MB */
    size_t cap = 4u << 20; FB = malloc(cap); FN = 0;
    int32_t t0 = T(2026, 12, 22, 0, 0); int lines = 0;
    for (int s = 0; s < 3 * 86400; s += 15) {
        int32_t m = t0 + s / 60; int y, mo, d; nx_civil(m / 1440, &y, &mo, &d);
        FN += (uint32_t)sprintf(FB + FN, "%04d-%02d-%02d %02d%02d%02d FT8 14074000 -12  0.3 1234 ~  CQ N0%c%c%c EM73\r\n",
                                y, mo, d, m % 1440 / 60, m % 60, s % 60, 'A' + lines % 26, 'A' + lines / 26 % 26, 'A' + lines / 676 % 26);
        lines++;
        if (lines == 1000) FN += (uint32_t)sprintf(FB + FN, "a malformed line in the middle\r\n");
    }
    char buf[2048]; int32_t target = T(2026, 12, 24, 9, 0);          /* the last 15 hours */
    nseek = nread = 0;
    uint32_t off = nx_find(&IO, 0, nx_spot_key, target, buf);
    int fs = nseek, fr = nread;
    struct cnt c = { 0, 0, 0, 0, 0 };
    uint32_t end = nx_scan(&IO, 0, off, off != 0, buf, sizeof buf, cb_spot, &c);
    printf("card: %u bytes, %d lines; bisection %d seeks %d reads -> offset %u, scan %d lines from %d min before the target\n",
           FN, lines, fs, fr, off, c.n, target - c.first);
    CHECK(end == FN, "scan to the end (%u of %u)", end, FN);
    CHECK(c.first <= target && target - c.first <= 5, "starts just before the target (%d min)", target - c.first);
    CHECK(c.last == t0 + (3 * 86400 - 15) / 60 && !c.bad, "every line after, in order (%d bad)", c.bad);
    CHECK(fs < 40 && fr < 20, "cheap: %d seeks %d reads", fs, fr);
    /* append: the rescan reads only the new lines; a last line without LF waits */
    uint32_t was = FN;
    const char *l1 = "2026-12-25 000000 FT8 14074000 -1 0.1 900 ~  CQ N0NEW EM73\r\n";
    FN += (uint32_t)sprintf(FB + FN, "%s2026-12-25 000015 FT8 14074000 -1 0.1 900 ~  CQ N0HAL", l1);
    struct cnt c2 = { 0, 0, 0, 0, 0 };
    uint32_t e2 = nx_scan(&IO, 0, end, 0, buf, sizeof buf, cb_spot, &c2);
    CHECK(c2.n == 1 && e2 == was + strlen(l1), "append: %d new lines, end %u (want %u)", c2.n, e2, was + (uint32_t)strlen(l1));
    /* small file: no bisection; a line longer than the buffer is dropped, the next one read */
    FN = (uint32_t)sprintf(FB, "2026-12-24 120015 FT8 14074000 -12  0.3 1234 ~  CQ N0ABC EM73\n");
    memset(FB + FN, 'x', 5000); FN += 5000; FB[FN++] = '\n';
    FN += (uint32_t)sprintf(FB + FN, "2026-12-24 120030 FT8 14074000 -12  0.3 1234 ~  CQ N0DEF EM73\n");
    CHECK(nx_find(&IO, 0, nx_spot_key, target, buf) == 0, "small file: from 0");
    struct cnt c3 = { 0, 0, 0, 0, 0 };
    uint32_t e3 = nx_scan(&IO, 0, 0, 0, buf, sizeof buf, cb_spot, &c3);
    CHECK(c3.n == 2 && !c3.bad && e3 == FN, "long line dropped: %d lines %d bad, end %u of %u", c3.n, c3.bad, e3, FN);
    /* a file whose seeks always fail (no f_seek): read whole */
    free(FB);
}

int main(void)
{
    t_tokens(); t_lines(); t_dots(); t_card();
    printf("t_log: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
