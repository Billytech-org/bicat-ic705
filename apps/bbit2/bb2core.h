/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * B-BIT 2.2's pure logic, shared by the app (bbit2.c, Thumb-2) and its host test (test/t_core.c): no B-ICAT calls,
 * no libc. Own code.
 *   bb_iscall(w)            1 = w (upper case) looks like a call sign: K1ABC, 2E0ABC, VK2XX/P, W1AW; not 599, 5NN, 73
 *   bb_isrst(w), bb_rst_scan(text, out)   an RST (599, 579, 5NN -> 599) after UR / RST / RPT
 *   bb_free_scan(...)       FREE: the quietest run of nb bins in lo..hi (lowest peak, then sum, then nearest cur)
 *   bb_bt_fmt / bb_bt_line  BBITBAND.TXT: one entry "14070", "14071.5", "14059.3@700", "-"; one mode line
 *   bb_txm_check(text)      what the memory editor would lose on save: 0 nothing, 1 too big (read only), 2 comments
 *                           inside the groups (dropped on save) */
#ifndef BB2CORE_H
#define BB2CORE_H
#include <stdint.h>

static int bb_up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int bb_iscall(const char *w)
{
    const char *a = w, *b = w; int best = 0;          /* the longest part between '/': the call itself              */
    for (const char *s = w; ; s++) if (*s == '/' || !*s) { if (s - a > best) { best = (int)(s - a); b = a; } if (!*s) break; a = s + 1; }
    if (best < 3 || best > 9) return 0;
    int d = -1;
    for (int i = 0; i < best; i++) { char c = b[i]; if (c >= '0' && c <= '9') d = i; else if (c < 'A' || c > 'Z') return 0; }
    if (d < 1 || d > 3 || best - d - 1 < 1 || best - d - 1 > 4) return 0;   /* prefix 1-3, digit, suffix 1-4 letters */
    for (int i = 0; i < d; i++) if (b[i] >= 'A') return 1;    /* the prefix has a letter (5NN, 599 are no calls)   */
    return 0;
}
static int bb_isrst(const char *w)
{
    if (w[0] < '1' || w[0] > '5' || !w[1] || !w[2] || w[3]) return 0;
    return (w[1] >= '1' && w[1] <= '9' && w[2] >= '1' && w[2] <= '9') || (w[1] == 'N' && w[2] == 'N');
}
static int bb_isrstkey(const char *w)
{
    return (w[0] == 'U' && w[1] == 'R' && !w[2]) || (w[0] == 'R' && w[1] == 'S' && w[2] == 'T' && !w[3]) ||
           (w[0] == 'R' && w[1] == 'P' && w[2] == 'T' && !w[3]);
}
static void bb_rst_put(char *out, const char *w) { out[0] = w[0]; out[1] = w[1] == 'N' ? '9' : w[1]; out[2] = w[2] == 'N' ? '9' : w[2]; out[3] = 0; }
/* our call in a received word (upper case): its last len(me) characters equal our call with at most one character
 * wrong, and at most one stray character in front ("oN0BIC", "U0BIC" both count as N0BIC): the start of a
 * transmission often decodes wrong; a near miss only pauses the CQ repeat */
static int bb_mycall(const char *w, const char *me)
{
    int n = 0, m = 0; while (w[n]) n++; while (me[m]) m++;
    if (m < 3 || n < m || n > m + 1) return 0;
    int bad = 0; for (int i = 0; i < m; i++) if (w[n - m + i] != me[i]) bad++;
    return bad <= 1;
}
/* leading lower-case letters glued to a word in upper case or digits ("ooN0BIC": 2): decoder noise in front of a call
 * (PSK's noise prints lower case, calls are sent in capitals; emulator 2026-12-09); 0 when there are none or the whole
 * word is lower case */
static int bb_lead_lc(const char *w)
{
    int n = 0; while (w[n] >= 'a' && w[n] <= 'z') n++;
    return w[n] && ((w[n] >= 'A' && w[n] <= 'Z') || (w[n] >= '0' && w[n] <= '9')) ? n : 0;
}
/* the last RST among the three words after UR / RST / RPT in t (any case; "UR 5 D9 579": the third); out keeps its value
 * when there is none */
static void bb_rst_scan(const char *t, char *out)
{
    char w[8]; int n = 0, left = 0;
    for (;; t++) {
        int c = bb_up(*t);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) { if (n < 7) w[n++] = (char)c; continue; }
        w[n] = 0;
        if (n) {
            if (left && bb_isrst(w)) { bb_rst_put(out, w); left = 0; }
            if (left) left--;
            if (bb_isrstkey(w)) left = 3;
        }
        n = 0;
        if (!*t) break;
    }
}
/* occ[b]: the loudest level seen in bin b (0.75 dB steps above the floor); a run of nb bins inside [lo, hi): the one
 * with the lowest peak (in 1.5 dB steps), then the lowest sum, then the nearest to bin cur. Returns the first bin, or
 * -1; *peak = its peak (1.5 dB steps) */
static int bb_free_scan(const uint8_t *occ, int nbins, int nb, int lo, int hi, int cur, int *peak)
{
    if (hi > nbins) hi = nbins;
    if (lo < 0) lo = 0;
    int bs = -1, bm = 0, bsum = 0, bd = 0;
    for (int s = lo; s + nb <= hi; s++) {
        int m = 0, sum = 0; for (int b = s; b < s + nb; b++) { if (occ[b] > m) m = occ[b]; sum += occ[b]; }
        m >>= 1;
        int d = s + nb / 2 - cur; if (d < 0) d = -d;
        if (bs < 0 || m < bm || (m == bm && (sum < bsum || (sum == bsum && d < bd)))) { bs = s; bm = m; bsum = sum; bd = d; }
    }
    if (bs >= 0) *peak = bm;
    return bs;
}
/* one band-table entry: f in 100 Hz units (0 = none), a = audio Hz (0 = keep) */
static char *bb_bt_fmt(char *p, uint32_t f, int a)
{
    if (!f) { *p++ = '-'; return p; }
    char t[12]; int n = 0; uint32_t v = f / 10u; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = t[--n];
    if (f % 10u) { *p++ = '.'; *p++ = (char)('0' + f % 10u); }
    if (a) { char u[8]; int k = 0; *p++ = '@'; do { u[k++] = (char)('0' + a % 10); a /= 10; } while (a); while (k) *p++ = u[--k]; }
    return p;
}
/* one line of BBITBAND.TXT (l .. e): its row (index into names, case-blind, followed by a blank) or -1; f / a get up to
 * nb entries (entries not on the line keep their value) */
static int bb_bt_line(const char *l, const char *e, const char *const *names, int nrows, uint32_t *f, uint16_t *a, int nb)
{
    if (l >= e || *l == '#') return -1;
    int r = -1;
    for (int i = 0; i < nrows && r < 0; i++) { const char *k = names[i]; int j = 0; while (k[j] && l + j < e && bb_up(l[j]) == k[j]) j++;
        if (!k[j] && l + j < e && (l[j] == ' ' || l[j] == '\t')) r = i; }
    if (r < 0) return -1;
    const char *p = l; while (p < e && *p != ' ' && *p != '\t') p++;
    for (int b = 0; b < nb; b++) {
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (p >= e || *p == '\r') break;
        uint32_t v = 0; int au = 0;
        if (*p == '-') p++;
        else {
            while (p < e && *p >= '0' && *p <= '9') v = v * 10u + (uint32_t)(*p++ - '0');
            v *= 10u;
            if (p < e && *p == '.') { p++; if (p < e && *p >= '0' && *p <= '9') v += (uint32_t)(*p - '0'); while (p < e && *p >= '0' && *p <= '9') p++; }
            if (p < e && *p == '@') { p++; while (p < e && *p >= '0' && *p <= '9') au = au * 10 + *p++ - '0'; }
        }
        f[b] = v; a[b] = (uint16_t)(au >= 200 && au <= 2900 ? au : 0);
        while (p < e && *p != ' ' && *p != '\t' && *p != '\r') p++;
    }
    return r;
}
/* ---------------------------------------------------------------- BBITBAND.TXT starter (bbit2.c writes it if missing) */
#define BT_ROWS 8
#define BT_BANDS 11
/* the starter table (100 Hz units: dial frequency, USB-D) and its audio frequency per row (0 = keep) */
static const char *const BT_NAME[BT_ROWS] = { "PSK", "RTTY", "CW", "OLIVIA", "CONTEST", "DOMEX", "THOR", "MFSK" };
static const uint32_t BT_DEF[BT_ROWS][BT_BANDS] = {
    /*           160     80      60      40      30       20       17       15       12       10       6      */
    /* PSK  */ { 18380, 35800, 53515, 70700, 101420, 140700, 181000, 210700, 249200, 281200, 502900 },
    /* RTTY */ { 18050, 35850, 53515, 70800, 101350, 140800, 181000, 210800, 249200, 280800, 503000 },
    /* CW   */ { 18113, 35593, 53515, 70293, 101153, 140593, 180853, 210593, 249053, 280593, 500893 },
    /* OLIV */ { 18255, 35815,     0, 70385, 101415, 140715, 180975, 210715, 249215, 281215,      0 },
    /* CONT */ { 18385, 35825,     0, 70425, 101410, 140725, 181030, 210865, 249215, 280725,      0 },
    /* DOMX */ { 18385, 35825,     0, 70425, 101410, 140725, 181030, 210865, 249215, 280725,      0 },
    /* THOR */ { 18385, 35825,     0, 70425, 101410, 140725, 181030, 210865, 249215, 280725,      0 },
    /* MFSK */ { 18385, 35825,     0, 70425, 101410, 140725, 181030, 210865, 249215, 280725,      0 } };
static const uint16_t BT_AUD[BT_ROWS] = { 0, 0, 700, 1500, 0, 0, 0, 0 };
static const char BT_HDR[] =
    "# B-BIT 2 BAND table (BBITBAND.TXT). One line per mode: the DIAL frequency in kHz (USB-D) for\r\n"
    "# 160 80 60 40 30 20 17 15 12 10 6 m. - = none. kHz@Hz also sets the audio frequency (Olivia: 1500 Hz).\r\n"
    "# Edit freely; delete the file to get this starter back. Check your licence (60 m!).\r\n"
    "# Sources: IARU Region 2 band plan (Sept. 2020), ARRL band plan, K3ASI and SV1GRB lists, Olivia group\r\n"
    "# (suggested calling frequencies, 2023-07-07). CW: QRP centres minus 0.7 kHz at 700 Hz. Manual: BBIT2_MANUAL.\r\n";
/* one starter line: the row's name, then each band's entry from column 8, 12 apart; CR LF; returns its length */
static int bb_bt_starter(char *l, int r)
{
    char *p = l; const char *n = BT_NAME[r]; while (*n) *p++ = *n++;
    for (int b = 0; b < BT_BANDS; b++) { do *p++ = ' '; while (p - l < 8 + 12 * b); p = bb_bt_fmt(p, BT_DEF[r][b], BT_AUD[r]); }
    *p++ = '\r'; *p++ = '\n'; return (int)(p - l);
}
/* the TXMEM.TXT text as read (NUL-terminated, up to max - 1 bytes read): 1 = the editor cannot hold it all (more
 * than ng groups / per macros, a line over len - 1 characters, a full read buffer), 2 = comment lines inside the
 * groups (the editor keeps only the comments before the first group), 0 = a save loses nothing */
static int bb_txm_check(const char *t, int max, int ng, int per, int len)
{
    int n = 0; while (t[n]) n++;
    int g = 0, m = 0, big = n >= max - 1, com = 0, seen = 0;
    for (int i = 0; i < n; ) {
        int e = i; while (e < n && t[e] != '\n') e++;
        int j = e; while (j > i && (t[j - 1] == '\r' || t[j - 1] == ' ')) j--;
        if (j > i) {
            if (t[i] == '#') { if (seen) com = 1; }
            else if (t[i] == '[') { g++; m = 0; seen = 1; if (g > ng) big = 1; }
            else { seen = 1; if (++m > per || j - i > len - 1) big = 1; if (!g) g = 1; }
        }
        i = e + 1;
    }
    return big ? 1 : com ? 2 : 0;
}
#endif
