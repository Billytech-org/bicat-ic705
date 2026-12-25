/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host tests of WX.APP's logic: apps/common/json_min.h, apps/common/httpbody.h, apps/wx/wxcore.h.
 * The answers below are made up in the shape the forecast service documents (member names, units, unixtime); no
 * real forecast is stored. cc -O1 -Wall -Wextra -fsanitize=address,undefined t_wx.c && ./a.out */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../../common/json_min.h"
#include "../../common/httpbody.h"
#include "../wxcore.h"
#include "../../common/ftpget.h"
#include "../../common/wwvtxt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define EQ(a, b) do { long long _a = (a), _b = (b); checks++; if (_a != _b) { fails++; printf("FAIL %s:%d %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
#define SEQ(a, b) do { checks++; if (strcmp((a), (b))) { fails++; printf("FAIL %s:%d %s = \"%s\", want \"%s\"\n", __FILE__, __LINE__, #a, (a), (b)); } } while (0)

static const char ANS[] =
    "{\"latitude\":34.7,\"longitude\":-86.6,\"generationtime_ms\":0.05,\"utc_offset_seconds\":-21600,"
    "\"timezone\":\"America/Chicago\",\"timezone_abbreviation\":\"CST\",\"elevation\":190.0,"
    "\"current_units\":{\"time\":\"unixtime\",\"interval\":\"seconds\",\"temperature_2m\":\"\xc2\xb0" "C\",\"relative_humidity_2m\":\"%\"},"
    "\"current\":{\"time\":1798221600,\"interval\":900,\"temperature_2m\":-3.45,\"relative_humidity_2m\":71,"
    "\"wind_speed_10m\":12.3,\"wind_direction_10m\":202,\"pressure_msl\":1013.2,\"precipitation\":0.15,\"weather_code\":61},"
    "\"hourly_units\":{\"time\":\"unixtime\"},"
    "\"hourly\":{\"time\":[1798221600,1798225200,1798228800,1798232400,1798236000,1798239600,1798243200],"
    "\"temperature_2m\":[-3.4,-3.0,-2.1,-0.5,0.0,1.25,2.0],\"precipitation\":[0.10,0.00,0.00,1.20,null,0.00,0.04],"
    "\"weather_code\":[61,3,3,63,2,1,0]}}";

static void t_json(void)
{
    const char *s = ANS; int n = (int)strlen(s);
    EQ(jm_skip(s, n, 0), n);
    int i = jm_path(s, n, "current.temperature_2m"); int32_t v = 0;
    CHECK(i > 0); EQ(jm_num(s, n, i, 10, &v), 0); EQ(v, -35);                    /* -3.45 -> -34.5 -> -35 (half away) */
    EQ(jm_num(s, n, i, 100, &v), 0); EQ(v, -345);
    EQ(jm_num(s, n, i, 1, &v), 0); EQ(v, -3);
    CHECK(jm_path(s, n, "current.nothing") < 0);
    CHECK(jm_path(s, n, "nothing.time") < 0);
    CHECK(jm_path(s, n, "current_units.time") > 0);                          /* time in two objects: the one named */
    i = jm_path(s, n, "current.time"); EQ(jm_num(s, n, i, 1, &v), 0); EQ(v, 1798221600);
    int a = jm_path(s, n, "hourly.precipitation"); EQ(jm_count(s, n, a), 7);
    EQ(jm_num(s, n, jm_elem(s, n, a, 3), 100, &v), 0); EQ(v, 120);
    EQ(jm_num(s, n, jm_elem(s, n, a, 4), 100, &v), -1);                      /* null                               */
    CHECK(jm_elem(s, n, a, 7) < 0); CHECK(jm_elem(s, n, a, -1) < 0);
    /* strings with escapes and braces, nesting, whitespace */
    const char *t = " { \"a\\\"}\" : [ 1 , {\"x\":[2,3]} , \"]\" ] ,\n \"b\" : { \"c\" : 4.5 } } ";
    int tn = (int)strlen(t);
    CHECK(jm_skip(t, tn, 0) > 0);
    i = jm_path(t, tn, "b.c"); EQ(jm_num(t, tn, i, 10, &v), 0); EQ(v, 45);
    EQ(jm_count(t, tn, jm_path(t, tn, "a\\\"}")), 3);
    EQ(jm_count(t, tn, jm_path(t, tn, "b")), -1);                            /* not an array                       */
    /* broken texts never read past n */
    const char *bad[] = { "{", "{\"a\":", "{\"a\":[1,2", "{\"a\":\"x", "[1,2]]", "{\"a\" 1}", "{\"a\":1,}", "", "{\"a\":1}}" };
    for (unsigned k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        int bn = (int)strlen(bad[k]); char *c = malloc(bn ? bn : 1); memcpy(c, bad[k], bn);
        int r = jm_skip(c, bn, 0);
        CHECK(r < 0 || r <= bn);
        jm_path(c, bn, "a"); jm_count(c, bn, 0); free(c);
    }
    EQ(jm_skip("[1,2]]", 6, 0), 5);                                          /* the value ends after the first ]    */
    /* numbers */
    struct { const char *s; int32_t sc, want; int r; } N[] = {
        { "0", 10, 0, 0 }, { "12", 10, 120, 0 }, { "0.05", 10, 1, 0 }, { "0.04", 10, 0, 0 }, { "-0.05", 10, -1, 0 },
        { "1013.25", 10, 10133, 0 }, { "7", 100, 700, 0 }, { "1.", 10, 0, -1 }, { "-", 10, 0, -1 }, { "null", 10, 0, -1 },
        { "\"5\"", 10, 0, -1 }, { "1e3", 10, 0, -1 }, { "9999999999", 1, 0, -1 }, { "214748364", 10, 2147483640, 0 }, { "214748365", 10, 0, -1 }, { "1798221600", 1, 1798221600, 0 }, { "99999999999", 1, 0, -1 }, { "21474836", 100, 2147483600, 0 },
    };
    for (unsigned k = 0; k < sizeof N / sizeof N[0]; k++) {
        int32_t x = 0; int r = jm_num(N[k].s, (int)strlen(N[k].s), 0, N[k].sc, &x);
        EQ(r, N[k].r); if (!r) EQ(x, N[k].want);
    }
}

static void t_http(void)
{
    char b[512]; int off = 0;
    /* chunked, with an extension and a trailer */
    const char *c = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTRANSFER-encoding:  gzip, Chunked \r\n\r\n"
                    "5;x=1\r\n{\"a\":\r\nB\r\n[1,2,3],\"b\"\r\n3\r\n:7}\r\n0\r\nX-T: 1\r\n\r\n";
    int n = (int)strlen(c); memcpy(b, c, n);
    int len = hb_body(b, n, 0, &off);
    EQ(len, 19); b[off + (len > 0 ? len : 0)] = 0; SEQ(b + off, "{\"a\":[1,2,3],\"b\":7}");
    /* every cut of the chunked answer: SHORT until the last chunk is in */
    for (int k = 0; k < n; k++) {
        memcpy(b, c, n); int r = hb_body(b, k, 0, &off);
        if (k < (int)(strstr(c, "0\r\nX") - c) + 3) { CHECK(r == HB_E_SHORT); CHECK(!memcmp(b, c, n)); }   /* untouched */
    }
    /* Content-Length, case-insensitive */
    const char *l = "HTTP/1.1 200 OK\r\ncontent-length: 4\r\n\r\n{}{}extra";
    n = (int)strlen(l); memcpy(b, l, n); EQ(hb_body(b, n, 0, &off), 4);
    memcpy(b, l, n); EQ(hb_body(b, (int)(strstr(l, "{}") - l) + 3, 0, &off), HB_E_SHORT);
    /* no length: to the close */
    const char *z = "HTTP/1.0 200 OK\r\nServer: t\r\n\r\nabc";
    n = (int)strlen(z); memcpy(b, z, n); EQ(hb_body(b, n, 0, &off), HB_E_SHORT); EQ(hb_body(b, n, 1, &off), 3);
    /* malformed */
    const char *m1 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n";
    n = (int)strlen(m1); memcpy(b, m1, n); EQ(hb_body(b, n, 0, &off), HB_E_BAD);
    const char *m2 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nabXY0\r\n\r\n";
    n = (int)strlen(m2); memcpy(b, m2, n); EQ(hb_body(b, n, 0, &off), HB_E_BAD);
    const char *m3 = "HTTP/1.1 200 OK\r\nContent-Length: 4x\r\n\r\nabcd";
    n = (int)strlen(m3); memcpy(b, m3, n); EQ(hb_body(b, n, 0, &off), HB_E_BAD);
    const char *m4 = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFF\r\n";
    n = (int)strlen(m4); memcpy(b, m4, n); EQ(hb_body(b, n, 0, &off), HB_E_BAD);
    EQ(hb_body(b, 10, 1, &off), HB_E_BAD);                                   /* closed before the header ended     */
    char v[8]; const char *h = "HTTP/1.1 200 OK\r\nX-Long: 0123456789\r\n\r\n";
    CHECK(hb_field(h, hb_head_end(h, (int)strlen(h)), "x-long", v, sizeof v)); SEQ(v, "0123456");
    CHECK(!hb_field(h, hb_head_end(h, (int)strlen(h)), "x-lon", v, sizeof v));
}

static void t_pos(void)
{
    int32_t la, lo;
    EQ(wx_ll("34.7,-86.6", &la, &lo), 0); EQ(la, 3470000); EQ(lo, -8660000);
    EQ(wx_ll("-33.865143,151.2099", &la, &lo), 0); EQ(la, -3386514); EQ(lo, 15120990);
    EQ(wx_ll("+1,2", &la, &lo), 0); EQ(la, 100000); EQ(lo, 200000);
    CHECK(wx_ll("91,0", &la, &lo) < 0); CHECK(wx_ll("0,181", &la, &lo) < 0); CHECK(wx_ll("34.7", &la, &lo) < 0);
    CHECK(wx_ll("34.7,-86.6x", &la, &lo) < 0); CHECK(wx_ll("a,b", &la, &lo) < 0); CHECK(wx_ll("1.,2", &la, &lo) < 0);
    EQ(wx_loc("EM73", &la, &lo), 0); EQ(la, 3350000); EQ(lo, -8500000);                 /* 33.5 N, 85.0 W          */
    EQ(wx_loc("JO62qm", &la, &lo), 0); EQ(la, 5252083); EQ(lo, 1337500);                 /* 52.5208, 13.375         */
    EQ(wx_loc("jo62QM", &la, &lo), 0); EQ(la, 5252083);
    EQ(wx_loc("AA00aa", &la, &lo), 0); EQ(la, -8997917); EQ(lo, -17995834);
    EQ(wx_loc("RR99xx", &la, &lo), 0); EQ(la, 8997916); EQ(lo, 17995833);
    CHECK(wx_loc("SS00", &la, &lo) < 0); CHECK(wx_loc("EM7", &la, &lo) < 0); CHECK(wx_loc("EM73zz", &la, &lo) < 0); CHECK(wx_loc("EMA3", &la, &lo) < 0);
    EQ(wx_round(3474999, 1), 3470000); EQ(wx_round(3475000, 1), 3480000); EQ(wx_round(-8665000, 1), -8670000);
    EQ(wx_round(-8664999, 1), -8660000); EQ(wx_round(3474999, 2), 3475000); EQ(wx_round(3449999, 0), 3400000); EQ(wx_round(3450000, 0), 3500000);
    /* the URL carries the rounded position only: no digit beyond the chosen decimals */
    char u[512];
    int m = wx_url(u, sizeof u, "http://api.open-meteo.com/v1/forecast", 3473456, -8658765, 1, 'c', "kmh", 'm');
    CHECK(m > 0);
    CHECK(strstr(u, "http://api.open-meteo.com/v1/forecast?latitude=34.7&longitude=-86.6&current=") == u);
    CHECK(!strstr(u, "unit"));                                                          /* metric: the defaults    */
    CHECK(strstr(u, "&forecast_hours=7") && strstr(u, "&timeformat=unixtime") && strstr(u, "&timezone=auto"));
    m = wx_url(u, sizeof u, "http://wx.example.net:8080/v1/forecast?apikey=K", -50000, 17995834, 2, 'f', "mph", 'i');
    CHECK(strstr(u, "?apikey=K&latitude=-0.50&longitude=179.96&") != 0);
    CHECK(strstr(u, "&temperature_unit=fahrenheit") && strstr(u, "&wind_speed_unit=mph") && strstr(u, "&precipitation_unit=inch"));
    m = wx_url(u, sizeof u, "http://x/", 0, 0, 0, 'c', "kn", 'm'); CHECK(strstr(u, "latitude=0&longitude=0&") && strstr(u, "wind_speed_unit=kn"));
    EQ(wx_url(u, 60, "http://api.open-meteo.com/v1/forecast", 0, 0, 1, 'c', "kmh", 'm'), -1);   /* never cut short */
}

static void t_read(void)
{
    struct wx W; memset(&W, 0x55, sizeof W);
    EQ(wx_read(ANS, (int)strlen(ANS), &W), 0);
    EQ(W.time, 1798221600u); EQ(W.off, -21600); EQ(W.t, -35); EQ(W.rh, 71); EQ(W.ws, 123); EQ(W.wd, 202);
    EQ(W.p, 10132); EQ(W.pr, 15); EQ(W.code, 61); EQ(W.elev, 190); EQ(W.nh, 7);
    EQ(W.h[0].time, 1798221600u); EQ(W.h[6].time, 1798243200u); EQ(W.h[5].t, 13); EQ(W.h[3].p, 120); EQ(W.h[4].p, -1);
    EQ(W.h[6].code, 0); EQ(W.h[1].t, -30);
    const char *err = "{\"error\":true,\"reason\":\"Latitude must be in range of -90 to 90\xc2\xb0. Given: 91.0.\"}";
    EQ(wx_read(err, (int)strlen(err), &W), WX_E_SVC); SEQ(W.why, "Latitude must be in range of -90 to 90??. Given");   /* cut at 47 */
    EQ(wx_read("{\"current\":{}}", 14, &W), WX_E_MISS);
    EQ(wx_read("{\"current\":{\"time\":1,", 21, &W), WX_E_JSON);
    EQ(wx_read("<html>", 6, &W), WX_E_JSON);
    /* no hourly block: the current values alone */
    const char *c = "{\"current\":{\"time\":5,\"temperature_2m\":20}}";
    EQ(wx_read(c, (int)strlen(c), &W), 0); EQ(W.nh, 0); EQ(W.t, 200); EQ(W.rh, -1); EQ(W.off, 0);
    /* more hours than kept: the first WX_NH */
    const char *h = "{\"current\":{\"time\":5,\"temperature_2m\":1},\"hourly\":{\"time\":[1,2,3,4,5,6,7,8,9],\"temperature_2m\":[1,2]}}";
    EQ(wx_read(h, (int)strlen(h), &W), 0); EQ(W.nh, WX_NH); EQ(W.h[1].t, 20); EQ(W.h[2].t, INT32_MIN); EQ(W.h[2].code, -1);
}

static void t_text(void)
{
    SEQ(wx_text(0), "clear sky"); SEQ(wx_text(99), "thunderstorm, hail"); SEQ(wx_text(4), "-"); SEQ(wx_text(-1), "-");
    for (int c = -1; c < 100; c++) { CHECK(strlen(wx_text(c)) <= 20); CHECK(strlen(wx_short(c)) <= 6); }
    SEQ(wx_compass(0), "N"); SEQ(wx_compass(11), "N"); SEQ(wx_compass(12), "NNE"); SEQ(wx_compass(202), "SSW");
    SEQ(wx_compass(349), "N"); SEQ(wx_compass(348), "NNW"); SEQ(wx_compass(360), "N"); SEQ(wx_compass(-1), "-");
    EQ(wx_inhg100(10132), 2992); EQ(wx_inhg100(10000), 2953);
}

static void t_ftp(void)
{
    char h[48], p[64], ip[16]; uint16_t port = 0; int code = 0;
    EQ(fg_url("ftp://ftp.swpc.noaa.gov/pub/latest/wwv.txt", h, sizeof h, &port, p, sizeof p), 0); SEQ(h, "ftp.swpc.noaa.gov"); EQ(port, 21); SEQ(p, "/pub/latest/wwv.txt");
    EQ(fg_url("FTP://127.0.0.1:2121/x", h, sizeof h, &port, p, sizeof p), 0); EQ(port, 2121); SEQ(h, "127.0.0.1");
    CHECK(fg_url("http://a/b", h, sizeof h, &port, p, sizeof p) < 0); CHECK(fg_url("ftp://a", h, sizeof h, &port, p, sizeof p) < 0);
    CHECK(fg_url("ftp://a/", h, sizeof h, &port, p, sizeof p) < 0); CHECK(fg_url("ftp://a:0/x", h, sizeof h, &port, p, sizeof p) < 0);
    CHECK(fg_url("ftp://a b/x", h, sizeof h, &port, p, sizeof p) < 0); CHECK(fg_url("ftp://a/x y", h, sizeof h, &port, p, sizeof p) < 0);
    const char *r1 = "220 Welcome\r\n331 next";
    EQ(fg_reply(r1, (int)strlen(r1), &code), 13); EQ(code, 220);
    const char *r2 = "220-NOAA SWPC\r\n  any text\r\n220-more\r\n220 ready\r\n";
    EQ(fg_reply(r2, (int)strlen(r2), &code), (int)strlen(r2)); EQ(code, 220);
    EQ(fg_reply(r2, (int)strlen(r2) - 3, &code), 0);                         /* last line not complete              */
    EQ(fg_reply("22", 2, &code), 0); EQ(fg_reply("HTTP/1.1 200", 12, &code), -1);
    EQ(fg_reply("226\r\n", 5, &code), 5); EQ(code, 226);
    const char *pv = "227 Entering Passive Mode (198,51,100,9,195,80).\r\n";
    EQ(fg_pasv(pv, (int)strlen(pv), ip, &port), 0); SEQ(ip, "198.51.100.9"); EQ(port, 195 * 256 + 80);
    EQ(fg_pasv("227 =127,0,0,1,8,1\r\n", 20, ip, &port), 0); SEQ(ip, "127.0.0.1"); EQ(port, 2049);
    CHECK(fg_pasv("227 (1,2,3,4,5)\r\n", 17, ip, &port) < 0); CHECK(fg_pasv("227 (1,2,3,256,5,6)\r\n", 21, ip, &port) < 0);
    CHECK(fg_pasv("200 (1,2,3,4,5,6)\r\n", 19, ip, &port) < 0); CHECK(fg_pasv("227 (1,2,3,4,0,0)\r\n", 19, ip, &port) < 0);
}
static void t_wwv(void)
{
    /* made up in the product's published form (numbers are not a real day) */
    const char *t = ":Product: Geophysical Alert Message wwv.txt\n:Issued: 2026 Dec 25 1805 UTC\n# Prepared by NOAA SWPC\n#\n"
                    "Solar-terrestrial indices for 24 December follow.\nSolar flux 137 and estimated planetary A-index 12.\n"
                    "The estimated planetary K-index at 1800 UTC on 25 December was 2.67.\n\nSpace weather for the past 24 hours has been minor.\n";
    struct ww W;
    EQ(ww_read(t, (int)strlen(t), &W), 1); EQ(W.sfi, 137); EQ(W.a, 12); EQ(W.k100, 267); EQ(W.k_hhmm, 1800); SEQ(W.issued, "2026 Dec 25 1805");
    const char *u = "The estimated planetary K-index at 0300 UTC on 1 January was 5.\n";
    EQ(ww_read(u, (int)strlen(u), &W), 1); EQ(W.sfi, -1); EQ(W.k100, 500); EQ(W.k_hhmm, 300);
    EQ(ww_read("nothing here", 12, &W), 0);
    for (int k = 0; k < (int)strlen(t); k++) ww_read(t, k, &W);              /* every cut: never reads past n        */
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--url")) {     /* --url: the request paths for wx_fakeom.py's check (run_tests.sh) */
        static const char *const WU[] = { "kmh", "mph", "ms", "kn" }; char u[512];
        for (int k = 0; k < 8; k++) { wx_url(u, sizeof u, "http://wx.example.org:8080/v1/forecast", 3473456 - k * 1111111, -8658765 + k * 2222222, k % 3, k & 1 ? 'f' : 'c', WU[k % 4], k & 2 ? 'i' : 'm'); printf("%s\n", strstr(u, "/v1/")); }
        return 0;
    }
    t_json(); t_http(); t_pos(); t_read(); t_text(); t_ftp(); t_wwv();
    printf("t_wx: %d checks, %s\n", checks, fails ? "FAILED" : "all pass");
    return fails != 0;
}
