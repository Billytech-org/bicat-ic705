/* wxcore.h - WX.APP's logic without the screen: where the forecast is for (a typed position, the GPS fix or the
 * locator), rounding that position before it leaves the radio, the request URL, and reading the answer of an
 * Open-Meteo style forecast service into whole numbers. Header-only, freestanding (no libc, no floats).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: Open-Meteo forecast API documentation (open-meteo.com/en/docs: the latitude / longitude,
 * current, hourly, forecast_hours, timezone, timeformat=unixtime, temperature_unit, wind_speed_unit,
 * precipitation_unit parameters and the answer's member names; the WMO weather interpretation codes it lists, from
 * WMO Manual on Codes, code table 4677); the Maidenhead locator system (IARU Region 1, field / square / subsquare);
 * 1 hPa = 0.02953 inHg (NIST SP 811, 1 inHg = 3386.389 Pa). No code from any client of that service.
 *   wx_ll(text, &lat, &lon)          "34.7,-86.6" -> 1e-5 degrees; 0, -1 when not a position
 *   wx_loc(text, &lat, &lon)         a 4- or 6-character locator -> its centre; 0, -1
 *   wx_round(v, dec)                 v (1e-5 degrees) to dec decimals (0..2), half away from zero
 *   wx_url(out, max, base, lat, lon, dec, temp, wind, rain)   the request URL; length or -1
 *   wx_read(json, n, &W)             0, or WX_E_* (the service's own error answer: WX_E_SVC, reason in W.why)
 *   wx_text(code) / wx_short(code)   the condition in words (<= 20 / <= 6 characters)
 *   wx_compass(deg)                  "N", "NNE", ... (16 points)
 *   wx_inhg100(p10)                  hPa x 10 -> inHg x 100 */
#ifndef WXCORE_H
#define WXCORE_H
#include <stdint.h>
#include "../common/json_min.h"
#if defined(__arm__)
#define WX_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define WX_FN static __attribute__((unused))
#endif
#define WX_NH 7                                   /* hourly values: this hour + 6 ahead                            */
#define WX_E_JSON (-1)
#define WX_E_SVC  (-2)
#define WX_E_MISS (-3)

struct wx_hour { int32_t t, p, code; uint32_t time; };          /* t x10, p (precipitation) x100              */
struct wx {
    uint32_t time; int32_t off;                   /* the "current" time (Unix s), the place's UTC offset (s)      */
    int32_t t, rh, ws, wd, p, pr, code;           /* t x10, rh %, ws x10, wd degrees, p (pressure) x10, pr x100  */
    int nh; struct wx_hour h[WX_NH];
    int32_t elev;                                 /* the model's height of the place (m)                         */
    char why[48];                                 /* the service's error reason                                  */
};

WX_FN int wx__num(const char *t, int32_t *v)       /* "-86.6" -> 1e-5 degrees; the index after it, or -1        */
{
    int i = 0, neg = 0;
    if (t[i] == '-' || t[i] == '+') { neg = t[i] == '-'; i++; }
    if (t[i] < '0' || t[i] > '9') return -1;
    int32_t w = 0; int nd = 0;
    while (t[i] >= '0' && t[i] <= '9') { w = w * 10 + (t[i++] - '0'); if (++nd > 3) return -1; }
    int32_t f = 0, fs = 100000;
    if (t[i] == '.') {
        i++; if (t[i] < '0' || t[i] > '9') return -1;
        while (t[i] >= '0' && t[i] <= '9') { if (fs > 1) { fs /= 10; f += (t[i] - '0') * fs; } i++; }
    }
    *v = neg ? -(w * 100000 + f) : w * 100000 + f;
    return i;
}
WX_FN int wx_ll(const char *t, int32_t *lat, int32_t *lon)
{
    int32_t a, b; int i = wx__num(t, &a);
    if (i < 0 || t[i] != ',') return -1;
    int k = wx__num(t + i + 1, &b);
    if (k < 0 || t[i + 1 + k]) return -1;
    if (a < -9000000 || a > 9000000 || b < -18000000 || b > 18000000) return -1;
    *lat = a; *lon = b;
    return 0;
}
WX_FN int wx_loc(const char *t, int32_t *lat, int32_t *lon)
{
    int n = 0; while (t[n]) n++;
    if (n != 4 && n != 6) return -1;
    int f0 = (t[0] | 32) - 'a', f1 = (t[1] | 32) - 'a', s0 = t[2] - '0', s1 = t[3] - '0';
    if (f0 < 0 || f0 > 17 || f1 < 0 || f1 > 17 || s0 < 0 || s0 > 9 || s1 < 0 || s1 > 9) return -1;
    int32_t lo = -18000000 + f0 * 2000000 + s0 * 200000, la = -9000000 + f1 * 1000000 + s1 * 100000;
    if (n == 6) {
        int u0 = (t[4] | 32) - 'a', u1 = (t[5] | 32) - 'a';
        if (u0 < 0 || u0 > 23 || u1 < 0 || u1 > 23) return -1;
        lo += (2 * u0 + 1) * 100000 / 24;           /* subsquare 5' wide: its centre 2.5' in                        */
        la += (2 * u1 + 1) * 100000 / 48;           /* 2.5' high: 1.25' in                                         */
    } else { lo += 100000; la += 50000; }
    *lat = la; *lon = lo;
    return 0;
}
WX_FN int32_t wx_round(int32_t v, int dec)
{
    int32_t q = dec >= 2 ? 1000 : dec == 1 ? 10000 : 100000;
    int32_t a = v < 0 ? -v : v, r = (a + q / 2) / q * q;
    return v < 0 ? -r : r;
}
WX_FN int wx__put(char *o, int m, int max, const char *s) { if (m < 0) return -1; while (*s) { if (m >= max - 1) return -1; o[m++] = *s++; } o[m] = 0; return m; }
WX_FN int wx__deg(char *o, int m, int max, int32_t v, int dec)    /* v already rounded to dec decimals            */
{
    char t[16]; int k = 0;
    if (v < 0) { t[k++] = '-'; v = -v; }
    int32_t w = v / 100000, f = v % 100000;
    char d[4]; int nd = 0; do { d[nd++] = (char)('0' + w % 10); w /= 10; } while (w);
    while (nd) t[k++] = d[--nd];
    if (dec > 0) { t[k++] = '.'; t[k++] = (char)('0' + f / 10000); if (dec > 1) t[k++] = (char)('0' + f / 1000 % 10); }
    t[k] = 0;
    return wx__put(o, m, max, t);
}
/* base: the url= setting (http://host[:port]/path, a '?' query of its own allowed: then '&' joins). temp 'f' =
 * Fahrenheit; wind "kmh" / "mph" / "ms" / "kn"; rain 'i' = inch. The units the service is asked for are the units
 * shown: nothing is converted on the radio except the pressure (inHg). */
WX_FN int wx_url(char *o, int max, const char *base, int32_t lat, int32_t lon, int dec, int temp, const char *wind, int rain)
{
    int m = wx__put(o, 0, max, base), q = 0;
    for (const char *p = base; *p; p++) if (*p == '?') q = 1;
    m = wx__put(o, m, max, q ? "&latitude=" : "?latitude=");
    m = wx__deg(o, m, max, wx_round(lat, dec), dec);
    m = wx__put(o, m, max, "&longitude=");
    m = wx__deg(o, m, max, wx_round(lon, dec), dec);
    m = wx__put(o, m, max, "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,wind_direction_10m,pressure_msl,"
                           "precipitation,weather_code&hourly=temperature_2m,precipitation,weather_code&forecast_hours=7"
                           "&timezone=auto&timeformat=unixtime");
    if (temp == 'f') m = wx__put(o, m, max, "&temperature_unit=fahrenheit");
    if (wind && wind[0] && !(wind[0] == 'k' && wind[1] == 'm')) { m = wx__put(o, m, max, "&wind_speed_unit="); m = wx__put(o, m, max, wind); }
    if (rain == 'i') m = wx__put(o, m, max, "&precipitation_unit=inch");
    return m;
}
WX_FN int wx__get(const char *s, int n, const char *path, int32_t scale, int32_t *v)
{
    int i = jm_path(s, n, path);
    return i < 0 ? -1 : jm_num(s, n, i, scale, v);
}
WX_FN int wx_read(const char *s, int n, struct wx *W)
{
    W->why[0] = 0; W->nh = 0;
    if (jm_skip(s, n, 0) < 0) return WX_E_JSON;
    int e = jm_path(s, n, "error");
    if (e >= 0 && e + 4 <= n && s[e] == 't') {          /* {"error":true,"reason":"..."}                           */
        int r = jm_path(s, n, "reason"), k = 0;
        if (r >= 0 && s[r] == '"') for (r++; r < n && s[r] != '"' && k < (int)sizeof W->why - 1; r++) W->why[k++] = s[r] >= ' ' && s[r] <= '~' ? s[r] : '?';
        W->why[k] = 0;
        return WX_E_SVC;
    }
    int32_t tm;
    if (wx__get(s, n, "current.time", 1, &tm) || wx__get(s, n, "current.temperature_2m", 10, &W->t)) return WX_E_MISS;
    W->time = (uint32_t)tm;
    if (wx__get(s, n, "utc_offset_seconds", 1, &W->off)) W->off = 0;
    if (wx__get(s, n, "elevation", 1, &W->elev)) W->elev = 0;
    if (wx__get(s, n, "current.relative_humidity_2m", 1, &W->rh)) W->rh = -1;
    if (wx__get(s, n, "current.wind_speed_10m", 10, &W->ws)) W->ws = -1;
    if (wx__get(s, n, "current.wind_direction_10m", 1, &W->wd)) W->wd = -1;
    if (wx__get(s, n, "current.pressure_msl", 10, &W->p)) W->p = -1;
    if (wx__get(s, n, "current.precipitation", 100, &W->pr)) W->pr = -1;
    if (wx__get(s, n, "current.weather_code", 1, &W->code)) W->code = -1;
    int ht = jm_path(s, n, "hourly.time"), hT = jm_path(s, n, "hourly.temperature_2m"),
        hP = jm_path(s, n, "hourly.precipitation"), hC = jm_path(s, n, "hourly.weather_code");
    int c = ht >= 0 ? jm_count(s, n, ht) : -1;
    for (int k = 0; k < c && k < WX_NH; k++) {
        struct wx_hour *h = &W->h[k]; int32_t v;
        if (jm_num(s, n, jm_elem(s, n, ht, k), 1, &v)) break;
        h->time = (uint32_t)v;
        if (hT < 0 || jm_num(s, n, jm_elem(s, n, hT, k), 10, &h->t)) h->t = INT32_MIN;
        if (hP < 0 || jm_num(s, n, jm_elem(s, n, hP, k), 100, &h->p)) h->p = -1;
        if (hC < 0 || jm_num(s, n, jm_elem(s, n, hC, k), 1, &h->code)) h->code = -1;
        W->nh = k + 1;
    }
    return 0;
}
WX_FN const char *wx_text(int32_t c)
{
    switch (c) {
    case 0: return "clear sky"; case 1: return "mainly clear"; case 2: return "partly cloudy"; case 3: return "overcast";
    case 45: return "fog"; case 48: return "rime fog";
    case 51: return "light drizzle"; case 53: return "drizzle"; case 55: return "dense drizzle";
    case 56: case 57: return "freezing drizzle";
    case 61: return "light rain"; case 63: return "rain"; case 65: return "heavy rain"; case 66: case 67: return "freezing rain";
    case 71: return "light snow"; case 73: return "snow"; case 75: return "heavy snow"; case 77: return "snow grains";
    case 80: return "light showers"; case 81: return "showers"; case 82: return "violent showers";
    case 85: case 86: return "snow showers";
    case 95: return "thunderstorm"; case 96: case 99: return "thunderstorm, hail";
    default: return "-";
    }
}
WX_FN const char *wx_short(int32_t c)
{
    static const struct { uint8_t lo, hi; char t[7]; } T[] = {
        { 0, 1, "clear" }, { 2, 2, "p.cld" }, { 3, 3, "cloudy" }, { 45, 48, "fog" }, { 51, 57, "drizl" }, { 61, 65, "rain" },
        { 66, 67, "f.rain" }, { 71, 77, "snow" }, { 80, 82, "shower" }, { 85, 86, "s.shwr" }, { 95, 99, "thundr" },
    };
    for (unsigned k = 0; k < sizeof T / sizeof T[0]; k++) if (c >= T[k].lo && c <= T[k].hi) return T[k].t;
    return "-";
}
WX_FN const char *wx_compass(int32_t d)
{
    static const char *const P[16] = { "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW" };
    if (d < 0) return "-";
    return P[((d % 360) * 2 + 22) / 45 % 16];
}
WX_FN int32_t wx_inhg100(int32_t p10) { return (p10 * 2953 + 5000) / 10000; }
#endif /* WXCORE_H */
