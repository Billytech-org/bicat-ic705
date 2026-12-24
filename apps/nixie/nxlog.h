/* NIXIE MAP: stations heard, read from B-ICAT's logs on the card (not live: only one app runs at a time).
 *   LOGS\SPOTS.TXT     every decoder spot: "YYYY-MM-DD HHMMSS MODE DIAL_HZ text" (bicat/runtime/digi.c, UTC; FT4 and
 *                      CWDX leave MODE empty). FT8 / FT4 / Q65 / JT4 text "SNR DT FREQ ~  MSG"; WSPR "WSPR HHMM SNR
 *                      DT MHz DRIFT CALL GRID DBM".
 *   LOGS\YYMMDD.TXT    B-ICAT's daily log (bicat/runtime/log.c, the radio's clock): "HH:MM:SS APP FREQ_kHz text";
 *                      JS8 lines "JS8 HHMMSS FREQ SPEED CALL: text".
 *   LOGS\PYYMMDD.CSV   BillyBEAST's position log (apps/beast/beastlog.h, the radio's clock): "hh:mm:ss,CALL,lat,lon,...".
 *   LOGS\ICAPQSO.ADI   the QSO log (apps/common/autoseq.h as_log): one ADIF 3.1.4 record per line (CALL, GRIDSQUARE,
 *                      MODE, SUBMODE, QSO_DATE, TIME_ON).
 * A station is a message's sender with a Maidenhead locator (FT8 "CQ N0ABC EM73", "N0XYZ N0ABC EM73", WSPR "N0ABC
 * EM73 37", JS8 "N0ABC: ... EM73"), or an APRS position. RR73 is a report, never a locator. Times are kept as UTC
 * minutes from 2000-01-01; the radio-clock logs are converted with the UTC offset (NIXIE.CFG utcoff=).
 * Big logs are not read whole: nx_find() bisects by time with f_seek (a seek past the end fails, so the file size is
 * found the same way), and a rescan reads only what was appended (nx_scan from the saved offset).
 * Host tests: apps/nixie/test/t_log.c. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXLOG_H
#define NXLOG_H
#include <stdint.h>
#include "nxgeo.h"
#include "nxsun.h"

enum { NX_C_FTX, NX_C_WSPR, NX_C_JS8, NX_C_APRS, NX_C_OTHER, NX_NCLS };
#define NX_CALL 11                                     /* call sign characters kept (10 + NUL) */

struct nx_rec { char call[NX_CALL]; uint8_t cls; double lat, lon; int32_t t; };   /* t: UTC minutes from 2000 */

NX_FN inline int nx__dig(char c) { return c >= '0' && c <= '9'; }
NX_FN inline int nx__up(char c) { return c >= 'A' && c <= 'Z'; }
NX_FN int nx__num(const char *p, int n, int *v)       /* exactly n digits */
{
    int x = 0; for (int i = 0; i < n; i++) { if (!nx__dig(p[i])) return 0; x = x * 10 + p[i] - '0'; }
    *v = x; return 1;
}
NX_FN int nx__eqn(const char *a, int n, const char *b)  /* a[0..n) == b, either case */
{
    int i = 0; for (; i < n && b[i]; i++) if ((a[i] | 32) != (b[i] | 32)) return 0;
    return i == n && !b[i];
}

/* a locator token (4 or 6 characters) as a message carries it; RR73 is the FT8 report */
NX_FN int nx_is_grid(const char *t, int n)
{
    double a, b;
    if (n != 4 && n != 6) return 0;
    if (n == 4 && t[0] == 'R' && t[1] == 'R' && t[2] == '7' && t[3] == '3') return 0;
    if (!nx__up(t[0]) || !nx__up(t[1])) return 0;          /* the field in capitals (FT8, WSPR, JS8 send them so) */
    return nx_grid_ll(t, n, &a, &b);
}
/* a call-sign-like token: 3..10 of A-Z 0-9 /, at least one digit and one letter, not a locator */
NX_FN int nx_callish(const char *t, int n)
{
    if (n < 3 || n > NX_CALL - 1) return 0;
    int d = 0, l = 0;
    for (int i = 0; i < n; i++) { char c = t[i]; if (nx__dig(c)) d++; else if (nx__up(c)) l++; else if (c != '/') return 0; }
    if (!d || !l || t[0] == '/' || t[n - 1] == '/') return 0;
    return !(n == 4 && nx_is_grid(t, n)) && !(n == 6 && nx_is_grid(t, n));
}
/* the sender and locator of a decoded message: 1 = found (call, lat, lon) */
NX_FN int nx_msg_station(const char *m, int n, char *call, double *lat, double *lon)
{
    const char *ts[24]; int tn[24], k = 0;
    for (int i = 0; i < n && k < 24; ) {
        while (i < n && m[i] == ' ') i++;
        int s = i; while (i < n && m[i] != ' ') i++;
        if (i > s) { ts[k] = m + s; tn[k] = i - s; k++; }
    }
    int js8 = -1;                                          /* JS8: "CALL: text" */
    for (int i = 0; i < k; i++) if (tn[i] > 1 && ts[i][tn[i] - 1] == ':' && nx_callish(ts[i], tn[i] - 1)) { js8 = i; break; }
    int found = 0;
    for (int i = 0; i < k; i++) {
        if (!nx_is_grid(ts[i], tn[i])) continue;
        const char *c = 0; int cn = 0;
        if (js8 >= 0 && js8 < i) { c = ts[js8]; cn = tn[js8] - 1; }
        else {
            int j = i - 1;
            if (j >= 0 && tn[j] == 1 && ts[j][0] == 'R') j--;     /* "CALL1 CALL2 R GRID" */
            if (j >= 0) {
                c = ts[j]; cn = tn[j];
                if (cn > 2 && c[0] == '<' && c[cn - 1] == '>') { c++; cn -= 2; }   /* a hashed call, when shown */
                if (!nx_callish(c, cn)) c = 0;
            }
        }
        if (!c) continue;
        if (!nx_grid_ll(ts[i], tn[i], lat, lon)) continue;
        for (int q = 0; q < cn; q++) call[q] = c[q];
        call[cn] = 0; found = 1;                           /* the last one counts */
    }
    return found;
}
/* mode name (a SPOTS.TXT mode field, an app name, an ADIF MODE / SUBMODE) -> dot colour class */
NX_FN int nx_mode_class(const char *m, int n)
{
    if (n == 0 || nx__eqn(m, n, "FT8") || nx__eqn(m, n, "FT4")) return NX_C_FTX;   /* FT4's spots: empty mode */
    if (nx__eqn(m, n, "WSPR")) return NX_C_WSPR;
    if (nx__eqn(m, n, "JS8")) return NX_C_JS8;
    if (nx__eqn(m, n, "BEAST") || nx__eqn(m, n, "APRS") || nx__eqn(m, n, "PKT")) return NX_C_APRS;
    return NX_C_OTHER;
}

/* ---- the line formats. Each returns 1 for a station, 0 otherwise (malformed, no locator) ---- */
/* SPOTS.TXT time: UTC minutes from 2000 */
NX_FN int nx_spot_key(const char *l, int n, int32_t *t)
{
    int y, mo, d, h, mi;
    if (n < 17 || l[4] != '-' || l[7] != '-' || l[10] != ' ') return 0;
    if (!nx__num(l, 4, &y) || !nx__num(l + 5, 2, &mo) || !nx__num(l + 8, 2, &d) || !nx__num(l + 11, 2, &h) || !nx__num(l + 13, 2, &mi)) return 0;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59) return 0;
    *t = nx_days(y, mo, d) * 1440 + h * 60 + mi;
    return 1;
}
NX_FN int nx_spot_line(const char *l, int n, struct nx_rec *r)
{
    if (!nx_spot_key(l, n, &r->t) || n < 18 || l[17] != ' ') return 0;
    int i = 18, ms = i; while (i < n && l[i] != ' ') i++;   /* MODE (may be empty: two spaces) */
    int mn = i - ms;
    r->cls = (uint8_t)nx_mode_class(l + ms, mn);
    return nx_msg_station(l + i, n - i, r->call, &r->lat, &r->lon);
}
/* "HH:MM:SS" at the start: minutes of the day (radio clock) */
NX_FN int nx_hms_key(const char *l, int n, int32_t *t)
{
    int h, m, s;
    if (n < 8 || l[2] != ':' || l[5] != ':' || !nx__num(l, 2, &h) || !nx__num(l + 3, 2, &m) || !nx__num(l + 6, 2, &s) || h > 23 || m > 59) return 0;
    *t = h * 60 + m;
    return 1;
}
/* daily log; day = the file's day (nx_days), utcoff = minutes the radio's clock is ahead of UTC */
NX_FN int nx_daily_line(const char *l, int n, int32_t day, int utcoff, struct nx_rec *r)
{
    int32_t m;
    if (!nx_hms_key(l, n, &m) || n < 10 || l[8] != ' ') return 0;
    int i = 9, as = i; while (i < n && l[i] != ' ') i++;
    int an = i - as;
    if (!an) return 0;
    int c = nx_mode_class(l + as, an);
    if (c == NX_C_APRS) return 0;                          /* BillyBEAST: positions come from its CSV */
    if (c == NX_C_OTHER) {                                 /* an app not in the table (SCOPE3D): "FREQ FT8 ..." */
        int f = i + 1; while (f < n && l[f] != ' ') f++;   /* past the frequency */
        int ms = f + 1, me = ms; while (me < n && l[me] != ' ') me++;
        int mc = me > ms ? nx_mode_class(l + ms, me - ms) : NX_C_OTHER;
        if (mc != NX_C_OTHER && mc != NX_C_APRS) c = mc;
    }
    r->cls = (uint8_t)c;
    r->t = day * 1440 + m - utcoff;
    return nx_msg_station(l + i, n - i, r->call, &r->lat, &r->lon);
}
/* decimal degrees "-118.243700" */
NX_FN int nx__deg(const char *p, int n, double *v)
{
    int i = 0, neg = 0, nd = 0; double x = 0, f = 0.1;
    if (i < n && p[i] == '-') { neg = 1; i++; }
    for (; i < n && nx__dig(p[i]); i++, nd++) x = x * 10 + (p[i] - '0');
    if (i < n && p[i] == '.') for (i++; i < n && nx__dig(p[i]); i++, nd++) { x += (p[i] - '0') * f; f *= 0.1; }
    if (i != n || !nd) return 0;
    *v = neg ? -x : x;
    return 1;
}
NX_FN int nx_pcsv_line(const char *l, int n, int32_t day, int utcoff, struct nx_rec *r)
{
    int32_t m;
    if (!nx_hms_key(l, n, &m) || n < 10 || l[8] != ',') return 0;
    const char *f[4]; int fn[4], k = 0, i = 9;
    while (k < 4 && i <= n) { int s = i; while (i < n && l[i] != ',') i++; f[k] = l + s; fn[k] = i - s; k++; i++; }
    if (k < 3) return 0;
    const char *c = f[0]; int cn = fn[0];
    if (cn < 3 || cn > NX_CALL - 1) return 0;
    for (int q = 0; q < cn; q++) { char ch = c[q]; if (!(nx__up(ch) || nx__dig(ch) || ch == '-' || ch == '/')) return 0; }
    if (!nx__deg(f[1], fn[1], &r->lat) || !nx__deg(f[2], fn[2], &r->lon)) return 0;
    if (r->lat < -90 || r->lat > 90 || r->lon < -180 || r->lon > 180 || (r->lat == 0 && r->lon == 0)) return 0;
    for (int q = 0; q < cn; q++) r->call[q] = c[q];
    r->call[cn] = 0; r->cls = NX_C_APRS; r->t = day * 1440 + m - utcoff;
    return 1;
}
/* one ADIF field <NAME:len[:type]>value of a line; 1 = found */
NX_FN int nx_adif_get(const char *l, int n, const char *name, const char **v, int *vn)
{
    for (int i = 0; i < n; i++) {
        if (l[i] != '<') continue;
        int s = ++i; while (i < n && l[i] != ':' && l[i] != '>') i++;
        if (i >= n || l[i] != ':') continue;
        int match = nx__eqn(l + s, i - s, name), len = 0, nd = 0;
        for (i++; i < n && nx__dig(l[i]); i++, nd++) len = len * 10 + l[i] - '0';
        while (i < n && l[i] != '>') i++;
        if (i >= n || !nd) return 0;
        if (match) { if (i + 1 + len > n) return 0; *v = l + i + 1; *vn = len; return 1; }
        i += len;
    }
    return 0;
}
NX_FN int nx_adif_key(const char *l, int n, int32_t *t)
{
    const char *d, *tm; int dn, tn, y, mo, dd, h, mi;
    if (!nx_adif_get(l, n, "QSO_DATE", &d, &dn) || dn != 8 || !nx_adif_get(l, n, "TIME_ON", &tm, &tn) || (tn != 4 && tn != 6)) return 0;
    if (!nx__num(d, 4, &y) || !nx__num(d + 4, 2, &mo) || !nx__num(d + 6, 2, &dd) || !nx__num(tm, 2, &h) || !nx__num(tm + 2, 2, &mi)) return 0;
    if (mo < 1 || mo > 12 || dd < 1 || dd > 31 || h > 23 || mi > 59) return 0;
    *t = nx_days(y, mo, dd) * 1440 + h * 60 + mi;
    return 1;
}
NX_FN int nx_adif_line(const char *l, int n, struct nx_rec *r)
{
    const char *c, *g, *m; int cn, gn, mn;
    if (!nx_adif_key(l, n, &r->t) || !nx_adif_get(l, n, "CALL", &c, &cn) || !nx_adif_get(l, n, "GRIDSQUARE", &g, &gn)) return 0;
    if (cn < 3 || cn > NX_CALL - 1 || !nx_grid_ll(g, gn, &r->lat, &r->lon)) return 0;
    for (int q = 0; q < cn; q++) { char ch = c[q]; r->call[q] = ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : ch; }
    r->call[cn] = 0;
    r->cls = NX_C_OTHER;
    if ((nx_adif_get(l, n, "SUBMODE", &m, &mn) && mn) || (nx_adif_get(l, n, "MODE", &m, &mn) && mn)) r->cls = (uint8_t)nx_mode_class(m, mn);
    return 1;
}

/* ---- the dot table: one dot per call and colour, the newest position and time. Full: the oldest goes. ---- */
struct nx_dot { char call[NX_CALL]; uint8_t cls; int16_t lat, lon; int32_t t; };   /* lat / lon in 0.01 degree */
struct nx_dots { struct nx_dot *d; int n, max; };
NX_FN int nx__ceq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
NX_FN void nx_dots_add(struct nx_dots *D, const struct nx_rec *r)
{
    int k = -1, old = 0;
    for (int i = 0; i < D->n; i++) {
        if (D->d[i].cls == r->cls && nx__ceq(D->d[i].call, r->call)) { k = i; break; }
        if (D->d[i].t < D->d[old].t) old = i;
    }
    if (k >= 0 && D->d[k].t > r->t) return;               /* an older report of a station we have */
    if (k < 0) {
        if (D->n < D->max) k = D->n++;
        else { if (D->d[old].t > r->t) return; k = old; }
    }
    struct nx_dot *p = &D->d[k];
    int i = 0; for (; r->call[i] && i < NX_CALL - 1; i++) p->call[i] = r->call[i];
    p->call[i] = 0; p->cls = r->cls; p->t = r->t;
    double la = r->lat * 100.0, lo = r->lon * 100.0;
    p->lat = (int16_t)(la < 0 ? la - 0.5 : la + 0.5); p->lon = (int16_t)(lo < 0 ? lo - 0.5 : lo + 0.5);
}

/* ---- reading the files: the card through these four calls (the app: icap_open / read / bicat_f_seek / close) ---- */
struct nx_io {
    int (*open)(void *ctx, const char *name);              /* fd >= 0, or < 0 */
    int (*read)(void *ctx, int fd, void *buf, uint32_t n);  /* bytes, 0 at the end, < 0 error */
    int (*seek)(void *ctx, int fd, uint32_t off);          /* 0, or < 0 (also: past the end of the file) */
    void (*close)(void *ctx, int fd);
    void *ctx;
};
typedef int (*nx_key_fn)(const char *l, int n, int32_t *t);
#define NX_PROBE 512u
/* an offset at or before the first line whose time is >= target. Small files (< 64 KB) and files without seeks: 0. */
NX_FN uint32_t nx_find(const struct nx_io *io, int fd, nx_key_fn key, int32_t target, char *buf)
{
    uint32_t lo = 0, hi = 65536u;
    if (io->seek(io->ctx, fd, hi) != 0) return 0;
    while (hi < 0x40000000u && io->seek(io->ctx, fd, hi * 2u) == 0) hi *= 2u;
    hi *= 2u;                                              /* the file ends before hi */
    while (hi - lo > NX_PROBE) {
        uint32_t mid = lo + (hi - lo) / 2u;
        int n = io->seek(io->ctx, fd, mid) == 0 ? io->read(io->ctx, fd, buf, NX_PROBE) : -1;
        int32_t t = 0, got = 0;
        for (int i = 0; n > 0 && i < n && !got; i++) {     /* the first whole line with a time */
            if (buf[i] != '\n') continue;
            int s = i + 1, e = s; while (e < n && buf[e] != '\n') e++;
            if (e < n) got = key(buf + s, e - s - (e > s && buf[e - 1] == '\r'), &t);
            if (!got && e >= n) break;
        }
        if (got && t < target) lo = mid; else hi = mid;    /* no time found (or past the end): look earlier */
    }
    return lo;
}
/* read from off to the end, one call of cb per whole line (CR LF or LF; a last line without its LF is left for the
 * next scan). skip = the first line is a part (off is inside it). Returns the offset after the last whole line. */
typedef void (*nx_line_fn)(void *u, const char *l, int n);
NX_FN uint32_t nx_scan(const struct nx_io *io, int fd, uint32_t off, int skip, char *buf, int bn, nx_line_fn cb, void *u)
{
    if (io->seek(io->ctx, fd, off) != 0 && off) return off;   /* from 0 also after nx_find's probes */
    int have = 0, over = 0;                                /* over: inside a line longer than the buffer: drop it */
    for (;;) {
        int n = io->read(io->ctx, fd, buf + have, (uint32_t)(bn - have));
        if (n <= 0) break;
        have += n;
        int s = 0;
        for (int i = 0; i < have; i++) {
            if (buf[i] != '\n') continue;
            int len = i - s; if (len && buf[s + len - 1] == '\r') len--;
            if (!skip && !over) cb(u, buf + s, len);
            skip = 0; over = 0; off += (uint32_t)(i + 1 - s); s = i + 1;
        }
        if (s == 0 && have == bn) { over = 1; skip = 0; off += (uint32_t)have; have = 0; continue; }
        for (int i = s; i < have; i++) buf[i - s] = buf[i];
        have -= s;
    }
    return off;
}
#endif
