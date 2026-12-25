/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * WX - B-ICAT weather (v1.0, docs/research/FEATURE_GAP_COMPETITORS.md G45, owner decision O23). Full screen.
 * The current conditions and the next 6 hours for the radio's position, from an Open-Meteo style forecast service
 * over the radio's Wi-Fi: one plain HTTP GET (B-ICAT's TCP client, API 13; no TLS) every every= minutes and on
 * REFRESH. Off until the user turns it on (on=1): the position leaves the radio only then, rounded to round=
 * decimals (default 1: 0.1 degree, about 11 km). Position: pos= (a locator or "lat,lon"), else the GPS fix, else
 * the locator of BICAT.CFG. url= points at the service (a paid plan or another server with the same answer).
 * Units: the service's own (temp, wind, rain); pressure in hPa or inHg.
 * PROP page: NIXIE's gray-line map (apps/nixie/nixie_map.c, nxsun.h; NIXWORLD.BIC on the card), sunrise / sunset and
 * the Sun's elevation at the station, and OUR OWN band estimate (apps/common/propest.h) for now, day and night from
 * the solar numbers: NOAA SWPC's wwv.txt fetched as sol= / solurl= say (plain FTP by default: SWPC's web services and
 * hamqsl answer HTTPS only, which waits for runtime RD), or SOLAR.TXT (DXCLUS writes it from WWV spots).
 * Receive only: WX never transmits and never tunes. Settings: WX.CFG (the setup wizard's too). Algorithm sources:
 * apps/wx/wxcore.h, apps/common/json_min.h, apps/common/httpbody.h, apps/common/httpmsg.h, apps/common/ftpget.h,
 * apps/common/wwvtxt.h, apps/common/propest.h, apps/common/kvstr.h, apps/nixie/nxsun.h. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/httpmsg.h"
#include "../common/httpbody.h"
#include "../common/kvstr.h"
#include "../common/ftpget.h"
#include "../common/wwvtxt.h"
#include "../common/propest.h"
#include "wxcore.h"
#include "wxnet.h"
#include "nixie_map.h"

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
#define C_GO   GFX_ARGB(0xff, 0x20, 0x90, 0x40)
#define C_RAIN GFX_ARGB(0xff, 0x30, 0x80, 0xe0)
#define C_COLD GFX_ARGB(0xff, 0xa0, 0xe0, 0xff)

/* ---------------------------------------------------------------- WX.CFG (tools/cfgschema.py WX, the drift test reads this table) */
static const struct kvs_ck WX_CK[] = {
    { "on", 'c', "0", 0, 0, "0 1" },
    { "url", 't', "http://api.open-meteo.com/v1/forecast", 0, 47, "" },
    { "pos", 't', "", 0, 23, "" },
    { "round", 'c', "1", 0, 0, "0 1 2" },
    { "temp", 'c', "c", 0, 0, "c f" },
    { "wind", 'c', "kmh", 0, 0, "kmh mph ms kn" },
    { "rain", 'c', "mm", 0, 0, "mm in" },
    { "press", 'c', "hpa", 0, 0, "hpa inhg" },
    { "every", 'i', "60", 15, 720, "" },
    { "sol", 'c', "swpc", 0, 0, "off swpc card" },
    { "solurl", 't', "ftp://ftp.swpc.noaa.gov/pub/latest/wwv.txt", 0, 47, "" },
};
enum { K_ON, K_URL, K_POS, K_ROUND, K_TEMP, K_WIND, K_RAIN, K_PRESS, K_EVERY, K_SOL, K_SOLURL, K_N };
static char V[K_N][KVS_VMAX];
static char cfgb[512];

static struct view VW; static struct gfx_surf S;
static struct wx X; static int have;                     /* have: X holds a forecast                              */
static char place[40];                                   /* "EM73 34.7,-86.6 (GPS)" as last asked                 */
static uint32_t got_at;                                  /* ticks when X arrived                                  */
static char msg[64]; static int msg_bad, dirty = 1; static uint32_t msg_t, t_draw;
static char myloc[8];
/* the fetch: 0 idle, 1 receiving */
static int st, h = -1, rn; static uint32_t t_st, t_next;
static int page;                                         /* 0 NOW (weather), 1 PROP (gray line, bands)             */
static uint32_t sol_next; static void sol_fetch(void);
static char rx[6144];                                    /* the whole answer (header + body), ~1.3 KB for 7 hours  */

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10u % 10u); *p++ = (char)('0' + v % 10u); *p = 0; return p; }
/* v / 10^dec with dec decimals (v may be negative) */
static char *pf(char *p, int32_t v, int dec)
{
    if (v < 0) { *p++ = '-'; v = -v; }
    int32_t q = dec == 2 ? 100 : dec == 1 ? 10 : 1;
    p = pu(p, (uint32_t)(v / q));
    if (dec) { *p++ = '.'; if (dec == 2) *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; }
    return p;
}
static void say(const char *a, const char *b, int bad) { char *p = ps(msg, a); if (b) { int k = 0; while (b[k] && p - msg < 62) *p++ = b[k++]; *p = 0; } msg_bad = bad; msg_t = icap_ticks(); dirty = 1; }
static void vf(const char *name, char *out, int max)
{
    int fd = icap_open(name, ICAP_O_READ), n = 0; out[0] = 0;
    if (fd >= 0) { n = icap_read(fd, out, (uint32_t)(max - 1)); icap_close(fd); }
    if (n < 0) n = 0;
    out[n] = 0; for (int i = 0; out[i]; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
static int on(void) { return V[K_ON][0] == '1'; }
static int dec(void) { return V[K_ROUND][0] - '0'; }
static void save(void) { if (kvs_save("WX.CFG", "# WX.APP settings (also the setup wizard's). Written by WX.APP.\r\n", WX_CK, K_N, V, cfgb, sizeof cfgb)) say("WX.CFG not written", 0, 1); }

/* ---------------------------------------------------------------- where: pos=, the GPS fix, the locator */
static int where(int32_t *lat, int32_t *lon, char *lbl)
{
    const char *src = 0;
    if (V[K_POS][0]) {
        if (wx_loc(V[K_POS], lat, lon) == 0 || wx_ll(V[K_POS], lat, lon) == 0) src = "set";
        else { say("WX.CFG pos=: a locator (EM73) or lat,lon (34.7,-86.6)", 0, 1); return -1; }
    } else {
        const struct bicat_stats *s = bicat_stats();
        if (s && s->gps_fix && (s->lat_e5 || s->lon_e5)) { *lat = s->lat_e5; *lon = s->lon_e5; src = "GPS"; }
        else if (myloc[0] && wx_loc(myloc, lat, lon) == 0) src = "locator";
    }
    if (!src) { say("no position: GPS fix, BICAT.CFG locator or WX.CFG pos=", 0, 1); return -1; }
    int d = dec(); char *p = lbl;
    *lat = wx_round(*lat, d); *lon = wx_round(*lon, d);
    p = pf(p, *lat / (d == 2 ? 1000 : d == 1 ? 10000 : 100000), d); *p++ = ',';
    p = pf(p, *lon / (d == 2 ? 1000 : d == 1 ? 10000 : 100000), d); p = ps(p, " ("); p = ps(p, src); ps(p, ")");
    return 0;
}

/* the station for the PROP page (not sent anywhere): pos=, GPS, locator; 0 or -1 */
static int station(double *la, double *lo)
{
    int32_t a, b;
    if (V[K_POS][0] && (wx_loc(V[K_POS], &a, &b) == 0 || wx_ll(V[K_POS], &a, &b) == 0)) { *la = a / 1e5; *lo = b / 1e5; return 0; }
    const struct bicat_stats *s = bicat_stats();
    if (s && s->gps_fix && (s->lat_e5 || s->lon_e5)) { *la = s->lat_e5 / 1e5; *lo = s->lon_e5 / 1e5; return 0; }
    if (myloc[0] && wx_loc(myloc, &a, &b) == 0) { *la = a / 1e5; *lo = b / 1e5; return 0; }
    return -1;
}

/* ---------------------------------------------------------------- the fetch */
static void done(const char *why, int bad, uint32_t retry_s)
{
    if (h >= 0) icap_net_close(h);
    h = -1; st = 0; t_next = icap_ticks() + retry_s * 1000u;
    if (why) say(why, 0, bad);
}
static void fetch(void)
{
    if (!on()) return;
    int ns = icap_net_status();
    if (ns != 0) { done(ns == ICAP_E_NOSYS ? "no network service in this B-ICAT" : "Wi-Fi not connected (Icom's WLAN settings)", 1, 300); return; }
    int32_t lat, lon; char lbl[40];
    if (where(&lat, &lon, lbl)) { t_next = icap_ticks() + 300000u; return; }
    static char url[480], path[440]; char host[48]; uint16_t port;
    if (wx_url(url, sizeof url, V[K_URL], lat, lon, dec(), V[K_TEMP][0], V[K_WIND], V[K_RAIN][0] == 'i' ? 'i' : 'm') < 0 ||
        hm_url(url, host, sizeof host, &port, path, sizeof path)) { done(0, 1, 3600); say(hm_url(url, host, sizeof host, &port, path, sizeof path) == HM_E_TLS ? "url=: https is not possible (plain http only)" : "url=: not an http:// address", 0, 1); return; }
    say("asking ", host, 0); view_present(&VW);
    h = icap_net_open(host, port, 0, 4000);
    if (h < 0) { int e = h; h = -1; done(e == ICAP_E_DNS ? "host not found: " : "no answer from ", 1, 300); say(e == ICAP_E_DNS ? "host not found: " : "no answer from ", host, 1); return; }
    int n = hm_request(rx, sizeof rx, 0, host, port, path, 0, "B-ICAT-WX/" VERSION);
    if (n < 0 || icap_net_send(h, rx, (uint32_t)n, 3000) < 0) { done("request not sent", 1, 300); return; }
    ps(place, lbl); st = 1; rn = 0; t_st = icap_ticks();
}
static void parse(int closed)
{
    int code = 0; char rs[24];
    int s = hm_status(rx, rn, &code, rs, sizeof rs);
    if (s <= 0) { if (closed || s < 0) done("not an HTTP answer", 1, 300); return; }
    int off, len = hb_body(rx, rn, closed, &off);
    if (len == HB_E_SHORT && !closed && rn < (int)sizeof rx) return;      /* more to come                          */
    if (len < 0) { done(rn >= (int)sizeof rx ? "answer too long" : "answer cut off", 1, 300); return; }
    static struct wx T; int r = wx_read(rx + off, len, &T);
    if (r == WX_E_SVC) { done(0, 1, 3600); say("service: ", T.why, 1); return; }
    if (code != 200) { char t[32], *p = ps(t, "service answered HTTP "); pu(p, (uint32_t)code); done(t, 1, 900); return; }
    if (r) { done(r == WX_E_MISS ? "answer has no current values" : "answer is not JSON", 1, 900); return; }
    X = T; have = 1; got_at = icap_ticks();
    uint32_t ev = 0; for (const char *c = V[K_EVERY]; *c >= '0' && *c <= '9'; c++) ev = ev * 10u + (uint32_t)(*c - '0');
    done(0, 0, (ev ? ev : 60u) * 60u);
    msg[0] = 0; dirty = 1;
}
static void service(void)
{
    if (st == 0) {
        if (on() && (int32_t)(icap_ticks() - t_next) >= 0) fetch();
        else if (on() && page == 1 && (int32_t)(icap_ticks() - sol_next) >= 0) sol_fetch();
        return;
    }
    int r = icap_net_recv(h, rx + rn, (uint32_t)(sizeof rx - 1 - (uint32_t)rn), 20);
    if (r > 0) { rn += r; rx[rn] = 0; parse(rn >= (int)sizeof rx - 1); return; }
    if (r == 0) { parse(1); return; }
    if (r != ICAP_E_TIMEOUT) { done("connection lost", 1, 300); return; }
    if (icap_ticks() - t_st > 15000u) { if (rn) parse(1); else done("no answer within 15 s", 1, 300); }
}

/* ---------------------------------------------------------------- solar numbers: wwv.txt over FTP / HTTP, or SOLAR.TXT */
static struct ww SOL; static int sol_ok, sol_card; static char sol_from[24];
static char sbuf[2048];                                  /* the solar text                                         */
static void sol_from_card(void)
{
    char t[48]; int fd = icap_open("SOLAR.TXT", ICAP_O_READ), n = 0, sfi, a, k, hh;
    if (fd >= 0) { n = icap_read(fd, t, sizeof t - 1); icap_close(fd); }
    if (n <= 0) return;
    t[n] = 0;
    if (pe_solar_read(t, &sfi, &a, &k, &hh)) { SOL.sfi = sfi; SOL.a = a; SOL.k100 = k < 0 ? -1 : k * 100; SOL.k_hhmm = hh; sol_ok = 1; sol_card = 1; ps(sol_from, "SOLAR.TXT"); }
}
static void sol_fetch(void)
{
    sol_next = icap_ticks() + 3600000u;
    if (V[K_SOL][0] == 'o') return;
    if (V[K_SOL][0] == 'c' || icap_net_status() != 0) { sol_from_card(); return; }
    say("asking NOAA SWPC for the solar numbers ...", 0, 0); view_present(&VW);
    int n = V[K_SOLURL][0] == 'f' || V[K_SOLURL][0] == 'F' ? ftp_get(V[K_SOLURL], sbuf, sizeof sbuf) : http_get(V[K_SOLURL], sbuf, sizeof sbuf);
    struct ww T;
    if (n > 0 && ww_read(sbuf, n, &T)) {
        SOL = T; sol_ok = 1; sol_card = 0; ps(sol_from, "NOAA SWPC wwv.txt");
        char t[40]; int k = T.k100 < 0 ? -1 : (T.k100 + 50) / 100;
        int w = pe_solar_text(t, T.sfi, T.a, k, T.k_hhmm), fd = icap_open("SOLAR.TXT", ICAP_O_WRITE);   /* DXCLUS's PROP too */
        if (fd >= 0) { icap_write(fd, t, (uint32_t)w); icap_close(fd); }
        msg[0] = 0;
    } else { sol_from_card(); say(n == ICAP_E_DNS ? "solar: host not found" : "solar: no answer (solurl=)", 0, 1); sol_next = icap_ticks() + 900000u; }
    dirty = 1;
}

/* ---------------------------------------------------------------- UTC now: the GPS, else the forecast's own clock */
static int utc_now(int32_t *day, uint32_t *sod)
{
    const struct bicat_stats *s = bicat_stats();
    if (s && s->utc_ok) {
        const char *d = s->utc_date, *t = s->utc_time;
        *day = nx_days(2000 + (d[4] - '0') * 10 + (d[5] - '0'), (d[2] - '0') * 10 + (d[3] - '0'), (d[0] - '0') * 10 + (d[1] - '0'));
        *sod = (uint32_t)(((t[0] - '0') * 10 + (t[1] - '0')) * 3600 + ((t[2] - '0') * 10 + (t[3] - '0')) * 60 + (t[4] - '0') * 10 + (t[5] - '0'));
        return 0;
    }
    if (!have) return -1;
    uint32_t u = X.time + (icap_ticks() - got_at) / 1000u - 946684800u;     /* seconds from 2000-01-01           */
    *day = (int32_t)(u / 86400u); *sod = u % 86400u;
    return 0;
}

/* ---------------------------------------------------------------- screen */
static void btn(int x, int y, int w, int hh, const char *t, gfx_px c)
{
    gfx_fill(&S, x, y, w, hh, c); gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (hh - 16) / 2, t, GFX_FONT_S, C_TXT);
}
static void degree(int x, int y, gfx_px c) { gfx_frame(&S, x, y, 5, 5, c); }
static const char *wunit(void) { return V[K_WIND][0] == 'm' ? (V[K_WIND][1] == 'p' ? "mph" : "m/s") : V[K_WIND][1] == 'n' ? "kn" : "km/h"; }
static char *hhmm(char *p, uint32_t t) { uint32_t s = (t + (uint32_t)X.off) % 86400u; p = p2(p, s / 3600u); *p++ = ':'; return p2(p, s / 60u % 60u); }
static char *rain(char *p, int32_t v) { if (V[K_RAIN][0] == 'i') return ps(pf(p, v, 2), " in"); return ps(pf(p, (v + (v < 0 ? -5 : 5)) / 10, 1), " mm"); }
static void title(void)
{
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_fill(&S, page ? 64 : 2, 1, page ? 50 : 60, 18, C_BTN);
    gfx_text(&S, 6, 2, "WEATHER", GFX_FONT_S, page ? C_TXT : C_ACC); gfx_text(&S, 70, 2, "PROP", GFX_FONT_S, page ? C_ACC : C_TXT);
    if (have || st) gfx_text(&S, 124, 2, place, GFX_FONT_S, C_TXT);
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void draw_off(void)
{
    static const char *const T[] = {
        "WX shows the weather for your position: now", "and the next 6 hours, over the radio's Wi-Fi.",
        "It is off until you turn it on. Then it sends", "your position, rounded to 0.1 degree (about",
        "11 km; WX.CFG round=), to the forecast service", "(url=, Open-Meteo by default) once an hour.",
        "Open-Meteo's free service is for non-commercial", "use only. WX never transmits." };
    for (int i = 0; i < 8; i++) gfx_text(&S, 10, 28 + i * 18, T[i], GFX_FONT_S, i < 2 ? C_TXT : C_DIM);
    btn(150, 188, 180, 30, "TURN ON", C_GO);
}
static uint8_t world[12288]; static struct nx_world WORLD; static int world_st;   /* NIXWORLD.BIC: 0 not read, 1 ok, -1 none */
static char *hm(char *p, double m)                       /* minutes after 00:00 UTC (+ the place's offset) -> HH:MM */
{
    int32_t t = (int32_t)(m + 0.5) + (have ? X.off / 60 : 0); t = (t % 1440 + 1440) % 1440;
    p = p2(p, (uint32_t)(t / 60)); *p++ = ':'; return p2(p, (uint32_t)(t % 60));
}
static void draw_prop(void)
{
    static const char *const CN[3] = { "Poor", "Fair", "Good" };
    static const gfx_px CC[3] = { GFX_ARGB(0xff, 0xff, 0x60, 0x50), GFX_ARGB(0xff, 0xf0, 0xd0, 0x40), GFX_ARGB(0xff, 0x50, 0xd0, 0x70) };
    if (!world_st) { int fd = icap_open("NIXWORLD.BIC", ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, world, sizeof world); icap_close(fd); }
                     world_st = n > 0 && nx_world_parse(&WORLD, world, (uint32_t)n) == 0 ? 1 : -1; }
    char t[72], *p; double la = 0, lo = 0; int32_t day; uint32_t sod;
    int pos = station(&la, &lo) == 0, tim = utc_now(&day, &sod) == 0, se = -1000;
    if (tim) {
        struct nx_face f; memset(&f, 0, sizeof f);
        f.world = world_st > 0 ? &WORLD : 0; nx_sun_at(&f.sun, day, (double)sod); f.sel = -1;
        f.own = pos; f.own_lat = la; f.own_lon = lo;
        nx_map_mini(&S, 0, 22, &f);
        if (pos) {
            double el = nx_sun_elev(&f.sun, la, lo), r = 0, z = 0; se = (int)(nx_sind(el) * 1000.0);
            int e = nx_sun_event(day, la, lo, -0.833, &r, &z);
            p = ps(t, "Sun "); p = pf(p, (int32_t)(el * 10.0), 1); p = ps(p, " deg  ");
            if (e == 0) { p = ps(p, "rise "); p = hm(p, r); p = ps(p, " set "); p = hm(p, z); } else p = ps(p, e > 0 ? "up all day" : "down all day");
            ps(p, have ? " local" : " UTC");
            gfx_text(&S, 4, 162, t, GFX_FONT_S, C_TXT);
        } else gfx_text(&S, 4, 162, "no position (GPS, locator or pos=)", GFX_FONT_S, C_BAD);
        if (world_st < 0) gfx_text(&S, 4, 26, "no NIXWORLD.BIC", GFX_FONT_S, C_DIM);
    } else gfx_text(&S, 4, 60, "no UTC time yet (GPS or a forecast)", GFX_FONT_S, C_DIM);
    if (!sol_ok || SOL.sfi < 0) {
        gfx_text(&S, 248, 30, "No solar numbers yet.", GFX_FONT_S, C_TXT);
        gfx_text(&S, 248, 48, V[K_SOL][0] == 'o' ? "sol=off in WX.CFG" : "solurl=, or DXCLUS's", GFX_FONT_S, C_DIM);
        gfx_text(&S, 248, 66, "SOLAR.TXT from WWV spots", GFX_FONT_S, C_DIM);
    } else {
        int r = pe_r12(SOL.sfi), k = SOL.k100 < 0 ? 0 : (SOL.k100 + 50) / 100, mnow = tim && pos ? 3 * pe_fof2_at(r, se) : 0;
        gfx_text(&S, 248, 22, "Band  now  day  night", GFX_FONT_S, C_ACC);
        for (int b = 0; b < PE_NBAND; b++) {
            int y = 38 + b * 15;                                   /* 8 rows end at 159, above the text lines */
            gfx_text(&S, 248, y, PE_BANDS[b].name, GFX_FONT_S, C_TXT);
            if (mnow) { int c = pe_band_muf(PE_BANDS[b].khz, mnow, se > 0, k); gfx_text(&S, 296, y, CN[c], GFX_FONT_S, CC[c]); }
            for (int dn = 0; dn < 2; dn++) { int c = pe_band(PE_BANDS[b].khz, r, !dn, k); gfx_text(&S, 336 + dn * 44, y, CN[c], GFX_FONT_S, CC[c]); }
        }
        p = ps(t, "SFI "); p = pu(p, (uint32_t)SOL.sfi); p = ps(p, " A "); p = SOL.a < 0 ? ps(p, "-") : pu(p, (uint32_t)SOL.a);
        p = ps(p, " K "); p = SOL.k100 < 0 ? ps(p, "-") : pf(p, SOL.k100, 2); p = ps(p, " R12~"); p = pu(p, (uint32_t)(r < 0 ? 0 : r));
        if (mnow) { p = ps(p, "  MUF now ~"); p = pf(p, mnow, 1); p = ps(p, " MHz"); }
        gfx_text(&S, 4, 180, t, GFX_FONT_S, C_TXT);
        p = ps(t, "Solar: "); p = ps(p, sol_from); if (SOL.k_hhmm >= 0) { p = ps(p, ", K at "); p = p2(p, (uint32_t)SOL.k_hhmm / 100u); p = p2(p, (uint32_t)SOL.k_hhmm % 100u); ps(p, "Z"); }
        gfx_text(&S, 4, 198, t, GFX_FONT_S, C_DIM);
    }
    gfx_text(&S, 4, 216, "OUR OWN ESTIMATE: ITU-R P.371 / P.1239, Chapman", GFX_FONT_S, C_ACC);
}
static void draw(void)
{
    if (VW.half) {
        gfx_fill(&S, 0, 0, S.w, S.h, C_BG); title();
        gfx_text(&S, 8, 30, "WX needs the full screen:", GFX_FONT_S, C_BAD);
        gfx_text(&S, 8, 48, "HOMEBREW > SETTINGS > Module region (t2exec=1)", GFX_FONT_S, C_TXT);
        gfx_text(&S, 8, 66, "is off, or the radio is transmitting. EXIT ends.", GFX_FONT_S, C_DIM);
        view_present(&VW); dirty = 0; return;
    }
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG); title();
    char t[72], *p;
    if (on() && page == 1) { draw_prop(); goto bottom; }
    if (!on()) draw_off();
    else if (!have) gfx_text(&S, 10, 40, st ? "asking the forecast service ..." : "no forecast yet", GFX_FONT_S, C_DIM);
    else {
        int tf = V[K_TEMP][0] == 'f';
        p = pf(t, X.t, 1); gfx_text(&S, 10, 28, t, GFX_FONT_L, X.t < (tf ? 320 : 0) ? C_COLD : C_TXT);
        int x = 10 + gfx_text_w(t, GFX_FONT_L) + 2; degree(x, 30, C_TXT); gfx_text(&S, x + 7, 28, tf ? "F" : "C", GFX_FONT_L, C_TXT);
        gfx_text(&S, 150, 28, wx_text(X.code), GFX_FONT_L, C_ACC);
        p = ps(t, "Wind "); p = ps(p, wx_compass(X.wd)); *p++ = ' '; p = X.ws >= 0 ? pf(p, X.ws, 1) : ps(p, "-"); *p++ = ' '; p = ps(p, wunit());
        p = ps(p, "   Humidity "); if (X.rh >= 0) { p = pu(p, (uint32_t)X.rh); ps(p, " %"); } else ps(p, "-");
        gfx_text(&S, 10, 58, t, GFX_FONT_S, C_TXT);
        p = ps(t, "Pressure ");
        if (X.p < 0) p = ps(p, "-"); else if (V[K_PRESS][0] == 'i') p = ps(pf(p, wx_inhg100(X.p), 2), " inHg"); else p = ps(pf(p, X.p, 1), " hPa");
        p = ps(p, "   Rain now "); if (X.pr >= 0) rain(p, X.pr); else ps(p, "-");
        gfx_text(&S, 10, 76, t, GFX_FONT_S, C_TXT);
        p = ps(t, "Updated "); p = hhmm(p, X.time); p = ps(p, " local (UTC");
        { int32_t o = X.off / 60; *p++ = o < 0 ? '-' : '+'; if (o < 0) o = -o; p = pu(p, (uint32_t)(o / 60)); if (o % 60) { *p++ = ':'; p = p2(p, (uint32_t)(o % 60)); } }
        p = ps(p, "), "); p = pu(p, (icap_ticks() - got_at) / 60000u); ps(p, " min ago");
        gfx_text(&S, 10, 94, t, GFX_FONT_S, C_DIM);
        /* the next six hours: hour, condition, temperature (a bar for the rain) */
        gfx_hline(&S, 0, 116, W, C_BTN);
        int32_t lo = 0x7fffffff, hi = -0x7fffffff;
        for (int k = 1; k < X.nh; k++) if (X.h[k].t != INT32_MIN) { if (X.h[k].t < lo) lo = X.h[k].t; if (X.h[k].t > hi) hi = X.h[k].t; }
        for (int k = 1; k < X.nh; k++) {
            const struct wx_hour *q = &X.h[k]; int cx = 6 + (k - 1) * 79;
            hhmm(t, q->time); gfx_text(&S, cx, 122, t, GFX_FONT_S, C_DIM);
            gfx_text(&S, cx, 140, wx_short(q->code), GFX_FONT_S, C_TXT);
            if (q->t != INT32_MIN) {
                p = pf(t, q->t, 1); gfx_text(&S, cx, 158, t, GFX_FONT_S, q->t < (tf ? 320 : 0) ? C_COLD : C_TXT);
                degree(cx + gfx_text_w(t, GFX_FONT_S) + 1, 160, C_TXT);
                int span = hi > lo ? hi - lo : 1, y = 210 - (q->t - lo) * 14 / span;      /* the trend: 196-210, under the rain text */
                gfx_fill(&S, cx, y, 56, 3, C_ACC);
            }
            if (q->p >= 0) {
                int bh = q->p * 2 / (V[K_RAIN][0] == 'i' ? 1 : 25); if (bh > 70) bh = 70;   /* 1 mm / 0.04 in = 8 px  */
                if (q->p > 0 && bh < 1) bh = 1;
                if (bh) gfx_fill(&S, cx + 62, 212 - bh, 8, bh, C_RAIN);                     /* a bar right of the column */
                rain(t, q->p); if (q->p > 0) gfx_text(&S, cx, 176, t, GFX_FONT_S, C_RAIN);
            }
        }
    }
    if (on()) {
bottom:
        if (page == 1) { if (msg[0]) { gfx_fill(&S, 0, 236, W, 16, C_BG); gfx_text(&S, 6, 236, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK); }
                         else { gfx_fill(&S, 0, 236, W, 16, C_BG); gfx_text(&S, 6, 236, "Solar data: NOAA SWPC. Weather: Open-Meteo.com", GFX_FONT_S, C_DIM); }
                         view_present(&VW); dirty = 0; t_draw = icap_ticks(); return; }
        btn(6, 216, 110, 22, st ? "..." : "REFRESH", C_BTN);
        btn(122, 216, 130, 22, V[K_TEMP][0] == 'f' ? "UNITS imperial" : "UNITS metric", C_BTN);
        btn(374, 216, 100, 22, "TURN OFF", C_BTN);
    }
    gfx_fill(&S, 0, 239, W, 13, C_BG);
    if (msg[0]) gfx_text(&S, 6, 236, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
    else gfx_text(&S, 6, 236, "Weather data by Open-Meteo.com (CC BY 4.0)", GFX_FONT_S, C_DIM);
    view_present(&VW); dirty = 0; t_draw = icap_ticks();
}

/* ---------------------------------------------------------------- input */
static void units(void)
{
    int imp = V[K_TEMP][0] != 'f';                          /* the button flips all four together                    */
    kvs__cpy(V[K_TEMP], imp ? "f" : "c", KVS_VMAX - 1); kvs__cpy(V[K_WIND], imp ? "mph" : "kmh", KVS_VMAX - 1);
    kvs__cpy(V[K_RAIN], imp ? "in" : "mm", KVS_VMAX - 1); kvs__cpy(V[K_PRESS], imp ? "inhg" : "hpa", KVS_VMAX - 1);
    save(); have = 0; if (!st) t_next = icap_ticks();        /* asked again in the new units                          */
}
static void touch(int x, int y)
{
    if (y < 20) {
        if (x < 62) page = 0;
        else if (x < 118 && on()) { page = 1; if (!sol_ok) sol_next = icap_ticks() + 300u; }   /* the page first, then the fetch */
        else if (x >= 450) {
            static const char *const AB[] = { "Weather now and the next 6 hours for", "your position, over the radio's Wi-Fi",
                                              "(plain HTTP). Off until turned on;", "the position is rounded first. Data:",
                                              "Open-Meteo.com, CC BY 4.0; solar: NOAA", "SWPC (public domain). PROP: own estimate." };
            about_show(&S, "WX", VERSION, "wx", AB, 6);
        }
        dirty = 1; return;
    }
    if (page == 1) return;
    if (!on()) { if (y >= 188 && y < 218 && x >= 150 && x < 330) { V[K_ON][0] = '1'; V[K_ON][1] = 0; save(); t_next = icap_ticks(); dirty = 1; } return; }
    if (y >= 216 && y < 238) {
        if (x < 116) { if (!st) { if (have && icap_ticks() - got_at < 60000u) say("asked less than a minute ago", 0, 0); else t_next = icap_ticks(); } }
        else if (x >= 122 && x < 252) units();
        else if (x >= 374) { V[K_ON][0] = '0'; V[K_ON][1] = 0; save(); if (st) done(0, 0, 0); have = 0; msg[0] = 0; }
        dirty = 1;
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&VW, 0) != 0) { icap_set_line(0, "WX: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = VW.s;
    vf("@MYLOC", myloc, sizeof myloc);
    kvs_load("WX.CFG", WX_CK, K_N, V, cfgb, sizeof cfgb);
    t_next = icap_ticks(); sol_next = icap_ticks(); sol_from_card();
    struct bicat_input ev; int quit = 0; uint32_t last = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&VW, &ev); if (y >= 0 && !VW.half) touch(ev.x, y); }
        }
        service();
        if (icap_ticks() - last >= 30000u) { last = icap_ticks(); dirty = 1; }      /* "n min ago"                  */
        if (msg[0] && !msg_bad && icap_ticks() - msg_t >= 6000u) { msg[0] = 0; dirty = 1; }
        if (dirty && icap_ticks() - t_draw >= 200u) draw();
        if (st == 0) icap_sleep_ms(50);
    }
    if (h >= 0) icap_net_close(h);
    view_close(&VW);
    return 0;
}
