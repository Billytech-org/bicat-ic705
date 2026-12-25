/* tzgps.h -- the local time zone at a position, from NIXTZ.BIN (tools/mktz.py: Natural Earth's borders and the IANA
 * time-zone database's current rules, both public domain). Freestanding, no libc, no heap: the file is read through a
 * callback, a few dozen bytes a lookup (the header, one rule, one row offset, the row up to the column).
 *
 *   struct tzg t; tzg_open(&t, rd, ctx, buf, sizeof buf)    header checks and the CRC-32 of the whole file -> 0
 *   int i = tzg_cell(&t, lat_e5, lon_e5)                    rule index, TZG_SEA (far at sea) or -1 (read error)
 *   struct tzg_rule r; tzg_rule(&t, i, &r)                  the rule (TZG_SEA: tzg_nautical(lon_e5, &r))
 *   int off = tzg_offset(&r, utc_day, utc_min, &dst)        minutes east of UTC at that moment, dst 1 in summer time
 *
 * utc_day counts days from 2000-01-01 (as nxsun.h nx_days), utc_min the minutes of that UTC day. The rules are POSIX
 * TZ rules (std offset, dst offset, "Mm.w.d/time" start and end), so one evaluator covers every zone, the southern
 * ones (start after end in the year), Ireland's winter "daylight" time and Lord Howe's half hour alike.
 * File layout: tools/mktz.py. Host test: apps/nixie/test/t_tz.c. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef TZGPS_H
#define TZGPS_H
#include <stdint.h>

#define TZG_FN static __attribute__((unused))
#define TZG_SEA 255
#define TZG_HDR 16
#define TZG_RULE 28

typedef int (*tzg_read_fn)(void *ctx, uint32_t off, void *buf, uint32_t n);   /* bytes read, < n at the end */
struct tzg_rule {
    int16_t std, dst;                    /* minutes east of UTC; dst == std: no summer time                         */
    uint8_t sm, sw, sd; int16_t st;      /* start: month, week (5 = last), weekday (0 Sunday), minutes local std     */
    uint8_t em, ew, ed; int16_t et;      /* end: the same, minutes local summer time                                */
    char sa[6], da[6];                   /* abbreviations ("CST", "CDT", "+0530")                                   */
};
struct tzg {
    tzg_read_fn rd; void *ctx;
    uint8_t n; uint16_t cols, rows, cell;   /* rules, grid, cell size in 1/100 degree                               */
    uint32_t runs, size;                    /* where the runs start, the file's length                              */
};

TZG_FN uint32_t tzg__u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
TZG_FN uint32_t tzg__u32(const uint8_t *p) { return tzg__u16(p) | tzg__u16(p + 2) << 16; }
TZG_FN uint32_t tzg__crc(uint32_t c, const uint8_t *p, uint32_t n)
{
    c = ~c;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
/* the header, the bounds, the CRC; buf (>= 64 bytes) is only scratch -> 0, or -1 for a missing / damaged file */
TZG_FN int tzg_open(struct tzg *t, tzg_read_fn rd, void *ctx, uint8_t *buf, uint32_t bufn)
{
    t->rd = rd; t->ctx = ctx; t->n = 0;
    if (bufn < 64 || rd(ctx, 0, buf, TZG_HDR) != TZG_HDR) return -1;
    if (buf[0] != 'N' || buf[1] != 'X' || buf[2] != 'T' || buf[3] != 'Z' || buf[4] != 1) return -1;
    uint32_t n = buf[5], len = tzg__u32(buf + 12);
    t->cols = (uint16_t)tzg__u16(buf + 6); t->rows = (uint16_t)tzg__u16(buf + 8); t->cell = (uint16_t)tzg__u16(buf + 10);
    if (!n || n >= TZG_SEA || !t->cell || (uint32_t)t->cols * t->cell != 36000u || (uint32_t)t->rows * t->cell != 18000u) return -1;
    t->runs = TZG_HDR + n * TZG_RULE + 2u * t->rows; t->size = t->runs + len + 4u;
    uint32_t c = 0, o = 0;                                 /* the CRC of everything before the last 4 bytes */
    while (o < t->size - 4u) {
        uint32_t k = t->size - 4u - o; if (k > bufn) k = bufn;
        if ((uint32_t)rd(ctx, o, buf, k) != k) return -1;
        c = tzg__crc(c, buf, k); o += k;
    }
    if (rd(ctx, o, buf, 4) != 4 || tzg__u32(buf) != c) return -1;
    t->n = (uint8_t)n;
    return 0;
}
/* the rule index of the cell holding lat, lon (1e-5 degree), TZG_SEA far at sea, -1 when the table is not open */
TZG_FN int tzg_cell(const struct tzg *t, int32_t lat_e5, int32_t lon_e5)
{
    if (!t->n) return -1;
    int32_t cs = (int32_t)t->cell * 1000;                   /* cell size in 1e-5 degree */
    int32_t r = (9000000 - lat_e5) / cs, c = (lon_e5 + 18000000) / cs;
    if (r < 0) r = 0;
    if (r >= t->rows) r = t->rows - 1;
    while (c < 0) c += t->cols;
    while (c >= t->cols) c -= t->cols;
    uint8_t b[64];
    if (t->rd(t->ctx, TZG_HDR + (uint32_t)t->n * TZG_RULE + 2u * (uint32_t)r, b, 2) != 2) return -1;
    uint32_t o = t->runs + tzg__u16(b), end = t->size - 4u;
    int32_t x = 0; uint32_t have = 0, i = 0;
    for (;;) {                                              /* runs: L (+ a second length byte), the index */
        if (i + 3 > have) {                                 /* refill: keep what is left of the last read  */
            uint32_t k = 0; while (i < have) b[k++] = b[i++];
            uint32_t want = sizeof b - k; if (o + want > end) want = end - o;
            if (!want && !k) return -1;
            int g = want ? t->rd(t->ctx, o, b + k, want) : 0; if (g < 0) return -1;
            o += (uint32_t)g; have = k + (uint32_t)g; i = 0;
            if (!have) return -1;
        }
        uint32_t L = b[i++];
        if (L & 0x80) { if (i >= have) return -1; L = (L & 0x7f) << 8 | b[i++]; }
        if (i >= have) return -1;
        int v = b[i++];
        x += (int32_t)L + 1;
        if (c < x) return v == TZG_SEA || v < t->n ? v : -1;
        if (x >= t->cols) return -1;
    }
}
TZG_FN int tzg_rule(const struct tzg *t, int i, struct tzg_rule *r)
{
    uint8_t b[TZG_RULE];
    if (i < 0 || i >= t->n || t->rd(t->ctx, TZG_HDR + (uint32_t)i * TZG_RULE, b, TZG_RULE) != TZG_RULE) return -1;
    r->std = (int16_t)tzg__u16(b); r->dst = (int16_t)tzg__u16(b + 2);
    r->sm = b[4]; r->sw = b[5]; r->sd = b[6]; r->st = (int16_t)tzg__u16(b + 8);
    r->em = b[10]; r->ew = b[11]; r->ed = b[12]; r->et = (int16_t)tzg__u16(b + 14);
    for (int k = 0; k < 6; k++) { r->sa[k] = (char)b[16 + k]; r->da[k] = (char)b[22 + k]; }
    r->sa[5] = r->da[5] = 0;
    if (r->dst != r->std && (r->sm < 1 || r->sm > 12 || r->em < 1 || r->em > 12 || r->sw < 1 || r->sw > 5 || r->ew < 1 || r->ew > 5 || r->sd > 6 || r->ed > 6)) return -1;
    return 0;
}
/* the nautical zone of a longitude (15 degrees an hour, 7.5 degrees either side), as a rule without summer time */
TZG_FN void tzg_nautical(int32_t lon_e5, struct tzg_rule *r)
{
    int32_t h = (lon_e5 + (lon_e5 >= 0 ? 750000 : -750000)) / 1500000;   /* round to the nearest hour */
    if (h > 12) h = 12;
    if (h < -12) h = -12;
    for (unsigned k = 0; k < sizeof *r; k++) ((char *)r)[k] = 0;
    r->std = r->dst = (int16_t)(h * 60);
    char *p = r->sa; *p++ = h < 0 ? '-' : '+'; int a = h < 0 ? -h : h; *p++ = (char)('0' + a / 10); *p++ = (char)('0' + a % 10);
}

/* days from 2000-01-01 (proleptic Gregorian), as nxsun.h nx_days */
TZG_FN int32_t tzg__days(int y, int m, int d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 730425;
}
TZG_FN int tzg__year(int32_t day)                     /* the year a day number falls in */
{
    int y = 2000 + (int)(day / 366);
    while (tzg__days(y + 1, 1, 1) <= day) y++;
    while (tzg__days(y, 1, 1) > day) y--;
    return y;
}
/* the day of "month m, week w (5 = last), weekday wd" in year y */
TZG_FN int32_t tzg__mwd(int y, int m, int w, int wd)
{
    int32_t first = tzg__days(y, m, 1), next = m == 12 ? tzg__days(y + 1, 1, 1) : tzg__days(y, m + 1, 1);
    int dow = (int)(((first + 6) % 7 + 7) % 7);           /* 2000-01-01 was a Saturday */
    int32_t d = first + (wd - dow + 7) % 7 + (int32_t)(w - 1) * 7;
    while (d >= next) d -= 7;
    return d;
}
/* minutes east of UTC at utc_day + utc_min; *dst (may be 0) = 1 while summer time is in force */
TZG_FN int tzg_offset(const struct tzg_rule *r, int32_t utc_day, int32_t utc_min, int *dst)
{
    if (dst) *dst = 0;
    if (r->dst == r->std || !r->sm) return r->std;
    int y = tzg__year(utc_day);
    int32_t t = utc_day * 1440 + utc_min;
    int32_t on = tzg__mwd(y, r->sm, r->sw, r->sd) * 1440 + r->st - r->std;      /* UTC minute summer time starts */
    int32_t off = tzg__mwd(y, r->em, r->ew, r->ed) * 1440 + r->et - r->dst;    /* and ends                       */
    int in = on < off ? (t >= on && t < off) : !(t >= off && t < on);
    if (dst) *dst = in;
    return in ? r->dst : r->std;
}
#endif
