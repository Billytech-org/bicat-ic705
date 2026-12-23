/* GPS locator (API 22): BICAT.CFG gpsloc=1 - the locator (@MYLOC for the decoders, STATUS, SYSMON) follows the
 * radio's GPS fix; without a fix the configured locator= stays. Position source: see GPS_* below (docs/SYSMON.md). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */
#include "bicat.h"
void bicat_digi_cfg(const char *k, const char *v);

/* 6-character Maidenhead locator from 1e-5 degrees */
static void maidenhead(int32_t lat_e5, int32_t lon_e5, char *o)
{
    int32_t lo = lon_e5 + 18000000, la = lat_e5 + 9000000;            /* 0..360 / 0..180 degrees, 1e-5 */
    o[0] = (char)('A' + lo / 2000000); o[1] = (char)('A' + la / 1000000);
    lo %= 2000000; la %= 1000000;
    o[2] = (char)('0' + lo / 200000); o[3] = (char)('0' + la / 100000);
    lo %= 200000; la %= 100000;
    o[4] = (char)('a' + lo * 24 / 200000); o[5] = (char)('a' + la * 24 / 100000); o[6] = 0;
}

int bicat_gps_read(int32_t *lat_e5, int32_t *lon_e5);              /* gps position source (below)       */

/* The radio's UTC offset (BI1BIF found FT8 logging local time as UTC; owner's decision: decoders log UTC). Learned
 * whenever Icom says its GPS UTC is valid (0x203813D1 bit 3): local clock minus GPS time, rounded to 15 minutes. */
static int32_t utc_off; static uint8_t utc_known;
int bicat_utc_offset(int32_t *off) { *off = utc_off; return utc_known ? 0 : -1; }
int bicat_clock(struct icap_time *t);
static void utc_learn(void)
{
    if (!(*(volatile uint8_t *)ICOM_RAM_GPS_FLAGS & 8u)) return;
    const volatile char *g = (const volatile char *)0x205dc8f2u;      /* "HHMMSS"                                 */
    for (int i = 0; i < 6; i++) if (g[i] < '0' || g[i] > '9') return;
    struct icap_time t; if (bicat_clock(&t)) return;
    int32_t gs = ((g[0] - '0') * 10 + (g[1] - '0')) * 3600 + ((g[2] - '0') * 10 + (g[3] - '0')) * 60 + (g[4] - '0') * 10 + (g[5] - '0');
    int32_t d = (int32_t)t.hour * 3600 + t.min * 60 + t.sec - gs;
    while (d > 43200) d -= 86400;
    while (d < -43200) d += 86400;
    utc_off = (d >= 0 ? d + 450 : d - 450) / 900 * 900; utc_known = 1;
}

void bicat_gps_fill(struct bicat_stats *s)
{
    utc_learn();
    int32_t la, lo;
    s->gps_fix = bicat_gps_read(&la, &lo) == 0;
    if (!s->gps_fix) return;
    s->lat_e5 = la; s->lon_e5 = lo;
    char g[8]; maidenhead(la, lo, g);
    int same = 1; for (int i = 0; i < 7; i++) if (s->locator[i] != g[i]) same = 0;
    if (!same) { for (int i = 0; i < 8; i++) s->locator[i] = g[i]; if (bicat_ctl.gpsloc) bicat_digi_cfg("l", g); }
}

/* Position source: Icom's GPS receive buffers (SCIF2 NMEA stream, E140): text windows at 0x204995a0 (288 B) and
 * 0x205da200 (512 B) always hold the last sentences, but they roll - the RMC sentence moves around (RAM dumps with
 * the emulated receiver at two positions, and live peeks). So every second B-ICAT scans both windows for complete
 * "$G?RMC" sentences ($GP / $GN / $GL), checks each one's NMEA checksum and parses the newest: status A,
 * ddmm.mmmmm N/S, dddmm.mmmmm E/W. No fix: status V, no valid RMC, or the time not moving for 10 s. */
static const struct { uint32_t a, n; } WIN[2] = { { 0x204995a0u, 288u }, { 0x205da200u, 512u } };
static char last_t[10]; static uint32_t same_n;
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
/* copy one checksummed sentence starting at p ($) into b; 0 if valid */
static int take(const volatile char *p, const volatile char *end, char *b)
{
    int n = 0; uint8_t x = 0;
    for (const volatile char *q = p + 1; q < end && n < 90; q++) {
        char ch = *q;
        if (ch == '*') {
            if (q + 2 >= end) return -1;
            int h = hexv(q[1]), l = hexv(q[2]);
            if (h < 0 || l < 0 || (uint8_t)(h * 16 + l) != x) return -1;
            b[n] = 0; return 0;
        }
        if (ch < 32 || ch > 126) return -1;
        x ^= (uint8_t)ch; b[n++] = ch;
    }
    return -1;
}
static const char *fld(const char *p, int k)                           /* start of field k (0 = talker+type) */
{
    for (; *p && k; p++) if (*p == ',') k--;
    return k ? 0 : p;
}
static int32_t coord(const char *f, int ddig)                          /* "ddmm.mmmmm" -> 1e-5 degrees         */
{
    int32_t deg = 0, mi = 0, frac = 0, fd = 0;
    for (int i = 0; i < ddig; i++) { if (f[i] < '0' || f[i] > '9') return -1; deg = deg * 10 + (f[i] - '0'); }
    f += ddig;
    for (int i = 0; i < 2; i++) { if (f[i] < '0' || f[i] > '9') return -1; mi = mi * 10 + (f[i] - '0'); }
    f += 2;
    if (*f == '.') for (f++; *f >= '0' && *f <= '9' && fd < 5; f++, fd++) frac = frac * 10 + (*f - '0');
    while (fd < 5) { frac *= 10; fd++; }
    return deg * 100000 + (mi * 100000 + frac) / 60;
}
/* Icom's own parsed fix (BI1BIF found it on J140, 2026-11; the same addresses on E140, checked in emu2 2026-11-29):
 * 0x205DC90C "ddmmmmmmN" (9 chars, minutes with 4 decimals, no dot), 0x205DC915 "dddmmmmmmE" (10), flags
 * 0x203813D1: bit 2 = position valid (GPS Select ON: live fix; Manual: always set), bit 3 = UTC valid.
 * Used first; the NMEA scan below stays as the fallback (for example on another firmware build). */
#define ICOM_GPS_FLAGS (*(volatile uint8_t *)ICOM_RAM_GPS_FLAGS)
static int32_t icom_coord(const volatile char *f, int ddig, char *hemi)
{
    int32_t deg = 0, mm = 0;
    for (int i = 0; i < ddig; i++) { if (f[i] < '0' || f[i] > '9') return -1; deg = deg * 10 + (f[i] - '0'); }
    for (int i = ddig; i < ddig + 6; i++) { if (f[i] < '0' || f[i] > '9') return -1; mm = mm * 10 + (f[i] - '0'); }   /* 1e-4 min */
    *hemi = f[ddig + 6];
    return deg * 100000 + mm / 6;                                       /* 1e-4 minute = 1e-5 deg / 6          */
}
static int icom_fix(int32_t *lat_e5, int32_t *lon_e5)          /* 0 fix, -1 no fix, -2 fields not there               */
{
    char hl, ho;
    int32_t la = icom_coord((const volatile char *)0x205DC90Cu, 2, &hl), lo = icom_coord((const volatile char *)0x205DC915u, 3, &ho);
    if (la < 0 || lo < 0 || (hl != 'N' && hl != 'S') || (ho != 'E' && ho != 'W')) return -2;
    if (!(ICOM_GPS_FLAGS & 4u)) return -1;
    *lat_e5 = hl == 'S' ? -la : la; *lon_e5 = ho == 'W' ? -lo : lo;
    return 0;
}

int bicat_gps_read(int32_t *lat_e5, int32_t *lon_e5)
{
    { int r = icom_fix(lat_e5, lon_e5); if (r != -2) return r; }
    char b[92], best[92]; int have = 0;
    for (int w = 0; w < 2; w++) {
        const volatile char *s = (const volatile char *)WIN[w].a, *e = s + WIN[w].n;
        for (const volatile char *p = s; p + 7 < e; p++) {
            if (p[0] != '$' || p[1] != 'G' || p[3] != 'R' || p[4] != 'M' || p[5] != 'C' || p[6] != ',') continue;
            if (take(p, e, b)) continue;
            const char *t = b + 6, *u = have ? best + 6 : 0;               /* newest time hhmmss wins            */
            int newer = !have;
            if (have) for (int i = 0; i < 6; i++) if (t[i] != u[i]) { newer = t[i] > u[i]; break; }
            if (newer) { for (int i = 0; i < 92; i++) best[i] = b[i]; have = 1; }
        }
    }
    if (!have) return -1;
    const char *f = fld(best, 1);                                       /* time: must keep moving             */
    int same = 1; for (int i = 0; i < 9; i++) { if (last_t[i] != f[i]) same = 0; last_t[i] = f[i]; }
    same_n = same ? same_n + 1 : 0;
    if (same_n > 10) return -1;
    f = fld(best, 2); if (!f || *f != 'A') return -1;                   /* status A = valid fix               */
    f = fld(best, 3); if (!f) return -1;
    int32_t la = coord(f, 2); if (la < 0) return -1;
    f = fld(best, 4); if (f && *f == 'S') la = -la;
    f = fld(best, 5); if (!f) return -1;
    int32_t lo = coord(f, 3); if (lo < 0) return -1;
    f = fld(best, 6); if (f && *f == 'W') lo = -lo;
    *lat_e5 = la; *lon_e5 = lo;
    return 0;
}
