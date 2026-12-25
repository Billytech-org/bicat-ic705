/* cabrillo.h - a Cabrillo 3.0 log writer: the header tags, QSO: lines and END-OF-LOG:. Header-only, freestanding (no
 * libc). Used by CONTEST.APP (apps/contest/ctlog.h).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Source: the Cabrillo 3.0 specification as published by WWROF (wwrof.org/cabrillo, "Cabrillo v3 Header" and
 * "Cabrillo QSO Data"): a log is text lines TAG: value, starting with START-OF-LOG: 3.0 and ending with END-OF-LOG:;
 * each contact is QSO: freq mo date time call-sent exch-sent call-rcvd exch-rcvd, fields separated by spaces; freq in
 * kHz below 30 MHz, the band designator from 50 MHz (50, 70, 144, 222, 432, 902, 1.2G ...); mo CW, PH, FM, RY, DG;
 * date yyyy-mm-dd, time hhmm UTC. Lines end CR LF here (the specification allows either).
 *   n = cab_header(b, max, &h)    the header block (tags with an empty value are left out, except the required ones)
 *   n = cab_qso(b, max, khz, "CW", 20260627, 180100, "N0TEST", "1B AL", "K1ABC", "3A CT")
 *   n = cab_end(b, max)
 * Each returns the bytes written (NUL-terminated) or -1 when max is too small. */
#ifndef CABRILLO_H
#define CABRILLO_H
#include <stdint.h>

#if defined(__arm__)
#define CAB_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define CAB_FN static __attribute__((unused))
#endif

struct cab_hdr {
    const char *contest, *call, *location, *cat_op, *cat_assisted, *cat_band, *cat_mode, *cat_power, *cat_station,
               *cat_tx, *operators, *club, *grid, *created;
    uint32_t score;
};

static __attribute__((unused)) int cab__len(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
CAB_FN char *cab__ps(char *p, char *e, const char *s) { while (p && s && *s) { if (p >= e) return 0; *p++ = *s++; } return p; }
CAB_FN char *cab__pu(char *p, char *e, uint32_t v, int w)
{
    char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n < w) t[n++] = '0';
    while (p && n) { if (p >= e) return 0; *p++ = t[--n]; }
    return p;
}
CAB_FN char *cab__pad(char *p, char *e, const char *s, int w)       /* s, then blanks to w characters, then one blank */
{
    int n = cab__len(s); p = cab__ps(p, e, s);
    while (p && n < w) { if (p >= e) return 0; *p++ = ' '; n++; }
    if (p && p < e) *p++ = ' '; else p = 0;
    return p;
}
/* the mo field of an ADIF mode: CW, PH (SSB / AM / digital voice), FM, RY (RTTY), DG (every other data mode) */
CAB_FN const char *cab_mode(const char *m)
{
    if (!m || !m[0]) return "PH";
    if (m[0] == 'C' && m[1] == 'W' && !m[2]) return "CW";
    if (m[0] == 'F' && m[1] == 'M' && !m[2]) return "FM";
    if (m[0] == 'R' && m[1] == 'T' && m[2] == 'T' && m[3] == 'Y' && !m[4]) return "RY";
    if ((m[0] == 'S' && m[1] == 'S' && m[2] == 'B' && !m[3]) || (m[0] == 'A' && m[1] == 'M' && !m[2])) return "PH";
    const char *dv = "DIGITALVOICE"; int i = 0; while (dv[i] && m[i] == dv[i]) i++;
    if (!dv[i] && !m[i]) return "PH";
    return "DG";
}
/* the freq field: kHz below 30 MHz, the band designator from 50 MHz (the bands of the IC-705, and 902 / 1.2G) */
CAB_FN void cab_freq(char *o, uint32_t khz)
{
    static const struct { uint32_t lo, hi; const char *d; } V[] = {
        { 50000, 54000, "50" }, { 70000, 71000, "70" }, { 144000, 148000, "144" }, { 222000, 225000, "222" },
        { 420000, 450000, "432" }, { 902000, 928000, "902" }, { 1240000, 1300000, "1.2G" } };
    if (khz >= 30000u) for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++) if (khz >= V[i].lo && khz <= V[i].hi) { cab__ps(o, o + 8, V[i].d)[0] = 0; return; }
    char *p = cab__pu(o, o + 11, khz, 1); *p = 0;
}
CAB_FN char *cab__tag(char *p, char *e, const char *tag, const char *v, int always)
{
    if (!p || (!always && !cab__len(v))) return p;
    p = cab__ps(p, e, tag); p = cab__ps(p, e, ": "); p = cab__ps(p, e, v); p = cab__ps(p, e, "\r\n");
    return p;
}
CAB_FN int cab_header(char *b, int max, const struct cab_hdr *h)
{
    char *p = b, *e = b + max - 1, sc[12];
    p = cab__tag(p, e, "START-OF-LOG", "3.0", 1);
    p = cab__tag(p, e, "CREATED-BY", h->created, 0);
    p = cab__tag(p, e, "CONTEST", h->contest, 1);
    p = cab__tag(p, e, "CALLSIGN", h->call, 1);
    p = cab__tag(p, e, "LOCATION", h->location, 0);
    p = cab__tag(p, e, "CATEGORY-OPERATOR", h->cat_op, 0);
    p = cab__tag(p, e, "CATEGORY-ASSISTED", h->cat_assisted, 0);
    p = cab__tag(p, e, "CATEGORY-BAND", h->cat_band, 0);
    p = cab__tag(p, e, "CATEGORY-MODE", h->cat_mode, 0);
    p = cab__tag(p, e, "CATEGORY-POWER", h->cat_power, 0);
    p = cab__tag(p, e, "CATEGORY-STATION", h->cat_station, 0);
    p = cab__tag(p, e, "CATEGORY-TRANSMITTER", h->cat_tx, 0);
    *cab__pu(sc, sc + 11, h->score, 1) = 0;
    p = cab__tag(p, e, "CLAIMED-SCORE", sc, 1);
    p = cab__tag(p, e, "OPERATORS", h->operators, 0);
    p = cab__tag(p, e, "CLUB", h->club, 0);
    p = cab__tag(p, e, "GRID-LOCATOR", h->grid, 0);
    if (!p) return -1;
    *p = 0; return (int)(p - b);
}
/* one QSO: line; sent / rcvd: the exchange tokens separated by single blanks (each padded to 3 for the columns) */
CAB_FN char *cab__exch(char *p, char *e, const char *x)
{
    char t[16]; int k = 0;
    for (;; x++) {
        if (*x && *x != ' ') { if (k < 15) t[k++] = *x; continue; }
        if (k) { t[k] = 0; p = cab__pad(p, e, t, 3); k = 0; }
        if (!*x) break;
    }
    return p;
}
CAB_FN int cab_qso(char *b, int max, uint32_t khz, const char *mo, uint32_t date, uint32_t time, const char *mycall,
                   const char *sent, const char *call, const char *rcvd)
{
    char *p = b, *e = b + max - 1, f[12];
    cab_freq(f, khz);
    p = cab__ps(p, e, "QSO: "); p = cab__pad(p, e, f, 5); p = cab__pad(p, e, mo, 2);
    p = cab__pu(p, e, date / 10000u, 4); p = cab__ps(p, e, "-"); p = cab__pu(p, e, date / 100u % 100u, 2); p = cab__ps(p, e, "-");
    p = cab__pu(p, e, date % 100u, 2); p = cab__ps(p, e, " ");
    p = cab__pu(p, e, time / 10000u, 2); p = cab__pu(p, e, time / 100u % 100u, 2); p = cab__ps(p, e, " ");
    p = cab__pad(p, e, mycall, 13); p = cab__exch(p, e, sent);
    p = cab__pad(p, e, call, 13); p = cab__exch(p, e, rcvd);
    if (!p) return -1;
    while (p > b && p[-1] == ' ') p--;                                   /* no trailing blank                    */
    p = cab__ps(p, e, "\r\n"); if (!p) return -1;
    *p = 0; return (int)(p - b);
}
CAB_FN int cab_end(char *b, int max) { char *p = cab__ps(b, b + max - 1, "END-OF-LOG:\r\n"); if (!p) return -1; *p = 0; return (int)(p - b); }
#endif
