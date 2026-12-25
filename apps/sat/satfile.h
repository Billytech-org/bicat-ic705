/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * satfile.h - SAT.APP's card files and settings. No algorithm source beyond the TLE format (apps/common/sgp4.h).
 *
 *   TLE.TXT   element sets as CelesTrak and Space-Track give them: three-line (a name line, line 1, line 2) or
 *             two-line; CR LF or LF; any other line is skipped. Each pair's checksums are checked; a pair that fails
 *             is counted, not used. Read in pieces (sf_tle_feed), any size; SAT.APP keeps the sets it lists.
 *   SATS.TXT  which satellites to list, in order, and their downlinks, one per line (optional):
 *                 NORAD  MHz  MODE  [name]          # comment lines
 *             NORAD digits; MHz a decimal number (up to 6 decimals, 0.1 to 3000); MODE FM, USB, LSB, CW, AM or "-"
 *             (no downlink: passes only); name the rest of the line (15 characters kept). A satellite may be listed
 *             twice (two downlinks). Without SATS.TXT the first SF_MAX element sets are listed, with no downlink.
 *   SAT.CFG   minel= hours= utcoff= alt= pre= (SAT_CK below; tools/cfgschema.py, the setup wizard writes it).
 * Every reader takes any bytes: a binary file, a cut-off copy, very long lines give at worst fewer entries. */
#ifndef SAT_FILE_H
#define SAT_FILE_H
#include "../common/sgp4.h"
#include "../common/kvcfg.h"

static const struct kv_key SAT_CK[] = {
    { "minel", 5, 0, 60 },          /* passes whose highest point is under this many degrees are not listed            */
    { "hours", 24, 6, 72 },         /* how far ahead passes are searched                                               */
    { "utcoff", 0, -720, 840 },     /* minutes the radio's clock is ahead of UTC (used only without GPS time)         */
    { "alt", 0, 0, 9000 },          /* the station's height above the ellipsoid, metres                                */
    { "pre", 10, 0, 30 },           /* TRACK: minutes before AOS from which the AOS frequency is held                  */
};
#define SAT_NCK ((int)(sizeof SAT_CK / sizeof SAT_CK[0]))

#define SF_MAX 24
#define SF_M_NONE 0
#define SF_M_FM   1
#define SF_M_USB  2
#define SF_M_LSB  3
#define SF_M_CW   4
#define SF_M_AM   5
static const char *const SF_MODE[6] = { "-", "FM", "USB", "LSB", "CW", "AM" };

struct sf_sat { uint32_t norad; uint32_t down_hz; uint8_t mode; char name[16]; };

/* ---------------------------------------------------------------- SATS.TXT, one line (no line end) */
static int sf__sp(char c) { return c == ' ' || c == '\t'; }
static int sf__ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) { char x = a[i]; if (x >= 'a' && x <= 'z') x = (char)(x - 32); if (x != b[i]) return 0; } return b[n] == 0; }
/* 1 = an entry, 0 = blank / comment, -1 = not understood */
static int sf_sats_line(const char *l, int len, struct sf_sat *o)
{
    int i = 0;
    while (i < len && sf__sp(l[i])) i++;
    if (i >= len || l[i] == '#') return 0;
    uint32_t nr = 0; int nd = 0;
    while (i < len && l[i] >= '0' && l[i] <= '9' && nd < 7) { nr = nr * 10 + (uint32_t)(l[i] - '0'); i++; nd++; }
    if (!nd || nd > 6 || (i < len && !sf__sp(l[i]))) return -1;
    while (i < len && sf__sp(l[i])) i++;
    uint32_t mhz = 0, frac = 0; int nf = 0, ni = 0;                  /* MHz as integer + up to 6 decimals            */
    while (i < len && l[i] >= '0' && l[i] <= '9' && ni < 5) { mhz = mhz * 10 + (uint32_t)(l[i] - '0'); i++; ni++; }
    if (i < len && l[i] == '.') { i++; while (i < len && l[i] >= '0' && l[i] <= '9') { if (nf < 6) { frac = frac * 10 + (uint32_t)(l[i] - '0'); nf++; } i++; } }
    if (!ni || (i < len && !sf__sp(l[i]))) return -1;
    while (nf < 6) { frac *= 10; nf++; }
    if (mhz > 3000 || (mhz == 0 && frac < 100000)) return -1;
    uint32_t hz = mhz * 1000000u + frac;
    while (i < len && sf__sp(l[i])) i++;
    int ms = i; while (i < len && !sf__sp(l[i])) i++;
    int mode = -1;
    for (int m = 0; m < 6; m++) if (sf__ieq(l + ms, SF_MODE[m], i - ms)) mode = m;
    if (mode < 0) return -1;
    while (i < len && sf__sp(l[i])) i++;
    int k = 0; while (i < len && k < 15) { char c = l[i++]; o->name[k++] = c >= ' ' && c < 127 ? c : '?'; }
    while (k > 0 && o->name[k - 1] == ' ') k--;
    o->name[k] = 0;
    o->norad = nr; o->down_hz = mode ? hz : 0; o->mode = (uint8_t)mode;
    return 1;
}

/* ---------------------------------------------------------------- TLE.TXT, in pieces */
struct sf_tle_rd {
    char l[3][72]; int ln[3];       /* the last three lines (69 characters kept, the rest of a long line dropped)      */
    int cur;                        /* characters in the line being read                                               */
    char buf[72]; int over;
    uint32_t sets, bad;             /* pairs found, pairs with a wrong checksum or field                               */
};
/* called for each good pair: name (the line before line 1, trimmed; "" if none), the parsed elements */
typedef void (*sf_tle_cb)(void *ctx, const char *name, const struct sgp4_tle *t);
static void sf__line(struct sf_tle_rd *r, sf_tle_cb cb, void *ctx)
{
    for (int k = 0; k < 2; k++) { for (int i = 0; i < 72; i++) r->l[k][i] = r->l[k + 1][i]; r->ln[k] = r->ln[k + 1]; }
    int n = r->cur; while (n > 0 && (r->buf[n - 1] == ' ' || r->buf[n - 1] == '\r')) n--;
    for (int i = 0; i < 72; i++) r->l[2][i] = i < n ? r->buf[i] : 0;
    r->ln[2] = n; r->cur = 0; r->over = 0;
    if (r->ln[2] >= 69 && r->l[2][0] == '2' && r->l[2][1] == ' ' && r->ln[1] >= 69 && r->l[1][0] == '1' && r->l[1][1] == ' ') {
        struct sgp4_tle t; char a[70], b[70];
        for (int i = 0; i < 69; i++) { a[i] = r->l[1][i]; b[i] = r->l[2][i]; }
        a[69] = b[69] = 0;
        if (sgp4_tle_parse(a, b, &t, 1) != 0) { r->bad++; return; }
        char nm[25]; int k = 0;
        const char *p = r->l[0]; int pn = r->ln[0];
        int i = 0;
        if (pn > 0 && !(p[0] == '1' && p[1] == ' ') && !(p[0] == '2' && p[1] == ' ')) {
            if (p[0] == '0' && p[1] == ' ') i = 2;                   /* Space-Track's "0 NAME" form                    */
            for (; i < pn && k < 24; i++) nm[k++] = p[i] >= ' ' && p[i] < 127 ? p[i] : '?';
        }
        while (k > 0 && nm[k - 1] == ' ') k--;
        nm[k] = 0;
        r->sets++;
        cb(ctx, nm, &t);
        r->ln[1] = r->ln[2] = 0;                                     /* used: not line 1 of another pair               */
    }
}
static void sf_tle_init(struct sf_tle_rd *r) { for (unsigned i = 0; i < sizeof *r; i++) ((uint8_t *)r)[i] = 0; }
static void sf_tle_feed(struct sf_tle_rd *r, const char *b, int n, sf_tle_cb cb, void *ctx)
{
    for (int i = 0; i < n; i++) {
        char c = b[i];
        if (c == '\n') { sf__line(r, cb, ctx); continue; }
        if (r->cur < 71) r->buf[r->cur++] = c; else r->over = 1;
    }
}
static void sf_tle_end(struct sf_tle_rd *r, sf_tle_cb cb, void *ctx) { if (r->cur) sf__line(r, cb, ctx); }

/* ---------------------------------------------------------------- the station from a Maidenhead locator */
/* 4, 6 or 8 characters -> the centre of that square, degrees; 0 or -1 */
static int sf_locator(const char *g, double *lat, double *lon)
{
    int n = 0; while (g[n] && g[n] != ' ' && g[n] != '\r' && g[n] != '\n' && n < 9) n++;
    if (n != 4 && n != 6 && n != 8) return -1;
    char c[8]; for (int i = 0; i < n; i++) { c[i] = g[i]; if (c[i] >= 'a' && c[i] <= 'z') c[i] = (char)(c[i] - 32); }
    if (c[0] < 'A' || c[0] > 'R' || c[1] < 'A' || c[1] > 'R' || c[2] < '0' || c[2] > '9' || c[3] < '0' || c[3] > '9') return -1;
    double lo = (c[0] - 'A') * 20.0 + (c[2] - '0') * 2.0 - 180.0, la = (c[1] - 'A') * 10.0 + (c[3] - '0') - 90.0, w = 2.0, h = 1.0;
    if (n >= 6) {
        if (c[4] < 'A' || c[4] > 'X' || c[5] < 'A' || c[5] > 'X') return -1;
        lo += (c[4] - 'A') * (2.0 / 24); la += (c[5] - 'A') * (1.0 / 24); w = 2.0 / 24; h = 1.0 / 24;
    }
    if (n == 8) {
        if (c[6] < '0' || c[6] > '9' || c[7] < '0' || c[7] > '9') return -1;
        lo += (c[6] - '0') * (w / 10); la += (c[7] - '0') * (h / 10); w /= 10; h /= 10;
    }
    *lon = lo + w / 2; *lat = la + h / 2;
    return 0;
}
#endif /* SAT_FILE_H */
