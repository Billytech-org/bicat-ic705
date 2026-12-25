/* propest.h - an own HF band estimate from the solar values a DX cluster's WWV lines carry (SFI, A, K): Good / Fair /
 * Poor per band by day and by night. An ESTIMATE for a mid-latitude path of about 3,000 km, not a forecast and not
 * anyone's band table. Header-only, freestanding (no libc, whole numbers only).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. The model, step by step, with its sources:
 *  1. Sunspot number from the solar flux: ITU-R P.371-9 (2023) eq. 4, Phi12 = 63.7 + 0.728 R12 + 8.9e-4 R12^2,
 *     solved for R12 (search over whole numbers 0..400). The day's SFI stands in for Phi12 (a short-term estimate).
 *  2. foF2 linear in R12, R12 above 150 taken as 150: ITU-R P.1239-2 (2009) section 3 ("for most purposes it is
 *     adequate to assume a linear relationship with R12 ... values greater than 150 ... effectively 150").
 *     The two ends of the line are OUR OWN round mid-latitude values (not from P.1239's maps): midday foF2 5.0 MHz
 *     at R12 = 0 and 10.0 MHz at R12 = 100; night (before dawn) 2.5 MHz and 4.5 MHz.
 *  3. MUF for a 3,000 km hop = foF2 x M(3000)F2 (the definition in ITU-R P.1239), M(3000)F2 taken as 3.0 (the secant
 *     law for a 3,000 km F2 hop; P.1239's maps give about 2.8-3.4).
 *  4. A band at or under 85 % of that MUF: Good; under the MUF: Fair; above it: Poor. By day the D layer absorbs the
 *     low bands: below 5 MHz Poor, below 8 MHz at most Fair (an own rule of thumb, no source claimed).
 *  5. Geomagnetic storms: K >= 5 lowers 14 MHz and up one step, K >= 7 every band one step (an own rule of thumb
 *     after NOAA's G-scale, where K 5 is a minor storm, G1).
 *   pe_r12(sfi)                   R12 (0..400), -1 for a flux under 64 (none)
 *   pe_fof2(r12, day)             foF2 in 0.1 MHz
 *   pe_muf(r12, day)              MUF(3000) in 0.1 MHz
 *   pe_band(khz, r12, day, k)     PE_GOOD / PE_FAIR / PE_POOR
 *   pe_fof2_at(r12, se)           foF2 now for the Sun's elevation at the station (se = sin(elevation) x 1000, -1000..
 *                                 1000): the night value plus (day - night) x cos(zenith)^(1/4) while the Sun is up,
 *                                 Chapman's layer theory (S. Chapman 1931: peak density ~ cos^(1/2) of the zenith
 *                                 angle, so the critical frequency ~ cos^(1/4)); the night value with the Sun down
 *   pe_band_muf(khz, muf, day, k) the band rule of step 4 / 5 for a given MUF (0.1 MHz)
 *   PE_BANDS[] / PE_NBAND         the bands shown (80-10 m)
 *   pe_solar_text(out, sfi, a, k, hhmm)   the SOLAR.TXT line "sfi=150 a=12 k=3 utc=1800\r\n" (-1 = not known: left out)
 *   pe_solar_read(text, &sfi, &a, &k, &hhmm)   that line back (missing values -1); 1 when any value was there */
#ifndef PROPEST_H
#define PROPEST_H
#include <stdint.h>
#if defined(__arm__)
#define PE_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define PE_FN static __attribute__((unused))
#endif
enum { PE_POOR, PE_FAIR, PE_GOOD };
static const struct { const char *name; uint32_t khz; } PE_BANDS[] = {
    { "80m", 3600 }, { "40m", 7100 }, { "30m", 10120 }, { "20m", 14150 }, { "17m", 18110 }, { "15m", 21200 },
    { "12m", 24940 }, { "10m", 28500 },
};
#define PE_NBAND 8

PE_FN int pe_r12(int sfi)
{
    if (sfi < 64) return -1;
    int32_t want = sfi * 1000, best = 0, bd = 0x7fffffff;
    for (int32_t r = 0; r <= 400; r++) {                    /* Phi x 1000 = 63700 + 728 R + 0.89 R^2               */
        int32_t phi = 63700 + 728 * r + 89 * r * r / 100, d = phi > want ? phi - want : want - phi;
        if (d < bd) { bd = d; best = r; }
    }
    return (int)best;
}
PE_FN int pe_fof2(int r12, int day)
{
    if (r12 < 0) r12 = 0;
    if (r12 > 150) r12 = 150;
    return day ? 50 + 50 * r12 / 100 : 25 + 20 * r12 / 100;
}
PE_FN int pe_muf(int r12, int day) { return 3 * pe_fof2(r12, day); }
PE_FN int pe__isqrt(int32_t x) { int32_t r = 0; while ((r + 1) * (r + 1) <= x) r++; return (int)r; }   /* x <= 10^6 */
PE_FN int pe_fof2_at(int r12, int se)
{
    int lo = pe_fof2(r12, 0), hi = pe_fof2(r12, 1);
    if (se <= 0) return lo;
    if (se > 1000) se = 1000;
    int q = pe__isqrt(pe__isqrt(se * 1000) * 1000);       /* (se / 1000)^(1/4) x 1000                               */
    return lo + (hi - lo) * q / 1000;
}
PE_FN int pe_band_muf(uint32_t khz, int muf, int day, int k)
{
    int f = (int)(khz / 100u);                            /* both in 0.1 MHz                                         */
    int c = f * 100 <= muf * 85 ? PE_GOOD : f <= muf ? PE_FAIR : PE_POOR;
    if (day && khz < 5000u) c = PE_POOR;
    else if (day && khz < 8000u && c > PE_FAIR) c = PE_FAIR;
    if (k >= 7 || (k >= 5 && khz >= 14000u)) { if (c > PE_POOR) c--; }
    return c;
}
PE_FN int pe_band(uint32_t khz, int r12, int day, int k) { return pe_band_muf(khz, pe_muf(r12, day), day, k); }
PE_FN char *pe__kv(char *p, const char *k, int v, int w)
{
    if (v < 0) return p;
    if (p[-1] != 0 && p[-1] != '\n') *p++ = ' ';
    while (*k) *p++ = *k++;
    char t[8]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v || n < w);
    while (n) *p++ = t[--n];
    return p;
}
PE_FN int pe_solar_text(char *o, int sfi, int a, int k, int hhmm)
{
    char *p = o + 1; o[0] = 0;                                /* o[0] = 0: no blank before the first pair           */
    p = pe__kv(p, "sfi=", sfi > 9999 ? 9999 : sfi, 1); p = pe__kv(p, "a=", a > 9999 ? 9999 : a, 1);
    p = pe__kv(p, "k=", k > 9 ? 9 : k, 1); p = pe__kv(p, "utc=", hhmm > 2359 ? -1 : hhmm, 4);
    *p++ = '\r'; *p++ = '\n'; *p = 0;
    int n = (int)(p - o - 1);
    for (int i = 0; i <= n; i++) o[i] = o[i + 1];
    return n;
}
PE_FN int pe__val(const char *t, const char *k)
{
    for (const char *p = t; *p; p++) {
        if (p != t && p[-1] != ' ') continue;
        int i = 0; while (k[i] && p[i] == k[i]) i++;
        if (k[i] || p[i] < '0' || p[i] > '9') continue;
        int v = 0, nd = 0; p += i;
        while (*p >= '0' && *p <= '9' && nd < 5) { v = v * 10 + (*p++ - '0'); nd++; }
        return v;
    }
    return -1;
}
PE_FN int pe_solar_read(const char *t, int *sfi, int *a, int *k, int *hhmm)
{
    *sfi = pe__val(t, "sfi="); *a = pe__val(t, "a="); *k = pe__val(t, "k="); *hhmm = pe__val(t, "utc=");
    return *sfi >= 0 || *a >= 0 || *k >= 0;
}
#endif /* PROPEST_H */
