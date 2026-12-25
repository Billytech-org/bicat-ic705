/* wwvtxt.h - the numbers of NOAA SWPC's Geophysical Alert Message (wwv.txt, the text WWV and WWVH read on the air):
 * the day's 10.7 cm solar flux, the estimated planetary A index and the latest estimated planetary K index with its
 * time. Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Source: the product's published form (NOAA SWPC, "Geophysical Alert Message wwv.txt": ":Issued:" header,
 * "Solar flux NN and estimated planetary A-index NN.", "The estimated planetary K-index at HHMM UTC on D Month was
 * K.KK."). US Government work, public domain; credit "NOAA SWPC".
 *   ww_read(text, n, &W)   1 when the flux, A or K was found (missing ones -1); W.issued = "YYYY Mon DD HHMM" */
#ifndef WWVTXT_H
#define WWVTXT_H
#include <stdint.h>
#if defined(__arm__)
#define WW_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define WW_FN static __attribute__((unused))
#endif
struct ww { int sfi, a, k100, k_hhmm; char issued[18]; };

WW_FN int ww__lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* the position after phrase k (any case) in t[0..n), from i; -1 */
WW_FN int ww__find(const char *t, int n, int i, const char *k)
{
    for (; i < n; i++) { int j = 0; while (k[j] && i + j < n && ww__lc(t[i + j]) == k[j]) j++; if (!k[j]) return i + j; }
    return -1;
}
/* a number at t[i] (blanks skipped): whole part, and hundredths when frac; -1 */
WW_FN int ww__num(const char *t, int n, int i, int frac)
{
    while (i < n && t[i] == ' ') i++;
    if (i >= n || t[i] < '0' || t[i] > '9') return -1;
    int v = 0, d = 0; while (i < n && t[i] >= '0' && t[i] <= '9') { v = v * 10 + (t[i++] - '0'); if (++d > 5) return -1; }
    if (!frac) return v;
    v *= 100;
    if (i + 1 < n && t[i] == '.' && t[i + 1] >= '0' && t[i + 1] <= '9') { v += (t[i + 1] - '0') * 10; if (i + 2 < n && t[i + 2] >= '0' && t[i + 2] <= '9') v += t[i + 2] - '0'; }
    return v;
}
WW_FN int ww_read(const char *t, int n, struct ww *W)
{
    W->sfi = W->a = W->k100 = W->k_hhmm = -1; W->issued[0] = 0;
    int i = ww__find(t, n, 0, ":issued:");
    if (i >= 0) { while (i < n && t[i] == ' ') i++; int k = 0; while (i < n && t[i] != '\r' && t[i] != '\n' && t[i] != 'U' && k < 16) W->issued[k++] = t[i++]; while (k && W->issued[k - 1] == ' ') k--; W->issued[k] = 0; }
    if ((i = ww__find(t, n, 0, "solar flux")) >= 0) W->sfi = ww__num(t, n, i, 0);
    if ((i = ww__find(t, n, 0, "a-index")) >= 0) W->a = ww__num(t, n, i, 0);
    if ((i = ww__find(t, n, 0, "k-index at")) >= 0) {
        W->k_hhmm = ww__num(t, n, i, 0); if (W->k_hhmm > 2359) W->k_hhmm = -1;
        int w = ww__find(t, i + 80 < n ? i + 80 : n, i, " was ");                 /* in the same sentence          */
        if (w >= 0) W->k100 = ww__num(t, n, w, 1);
    }
    return W->sfi >= 0 || W->a >= 0 || W->k100 >= 0;
}
#endif /* WWVTXT_H */
