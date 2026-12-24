/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: ITU-R M.1677-1 (10/2009) Annex 1 Part I 1.1 (code) and 2.1-2.4 (timing 1:3, gaps 1 / 3 / 7);
 * matched filtering of an on/off keyed carrier and the halfway amplitude decision (Proakis & Salehi, Digital
 * Communications 5th ed., 4.1-4.3, 4.5 non-coherent envelope detection); Butterworth low-pass by the bilinear
 * transform with pre-warping (Oppenheim & Schafer, Discrete-Time Signal Processing 3rd ed., 7.1.2-7.2); radix-2
 * FFT (Cooley & Tukey 1965); quadratic interpolation of a spectral peak on a log scale (J. O. Smith, Spectral Audio
 * Signal Processing, "Quadratic Interpolation of Spectral Peaks"); duration likelihoods on a log scale, maximum
 * likelihood over the code table (docs/rewrite/cwdx.md 4).
 *
 * CWDX core: every CW signal in a window of the 8 kHz receive audio, decoded at once. Header-only, no libc, no
 * malloc, float. Design and measurements: docs/rewrite/cwdx.md.
 *
 *  finder   512-point FFT (Hann) every 256 samples (32 ms); per bin a ~0.8 s average of the power P and of P^2.
 *           Every 0.256 s: bins that are a local peak (+-2 bins), det_db over the window's median and KEYED
 *           (E[P^2] / E[P]^2 above what a steady carrier at that level gives) for two searches in a row become a
 *           channel, at least CDX_SEP Hz from every other channel; the tone from a parabola through the log power.
 *  channel  NCO -> 16-sample sum -> 500 Hz; 4th-order Butterworth low-pass on I and Q with its cut-off matched to
 *           the measured dot (CDX_KF / dot); AFC from the phase step during key-down; envelope |I + jQ|.
 *           A new channel first replays the last 2 s of audio (pass 1: levels and a first speed from a wide
 *           filter; pass 2: the decoder), so the start of a transmission heard before the finder saw it is read.
 *  slicer   halfway in amplitude between the mark level and the noise level, with hysteresis and a minimum run
 *           (a fraction of a dot); squelch when mark / noise < sql_db.
 *  timing   dot unit from the dot / dash marks and the inner gaps of decoded letters (the slicer lengthens marks
 *           and shortens gaps by the same amount, which the unit (dash - dot) / 2 and (dot + gap) / 2 cancel);
 *           letter and word gaps are learned too (some senders space letters 5 dots, words 11).
 *  letters  at a letter gap, the best entry of the code table by duration likelihood (log scale), also trying a
 *           dropout inside a dash (merge), a noise mark (drop), and two letters (split at the longest gap).
 *
 *  cdx_init(&x, &cfg, put, user);  cdx_feed(&x, samples, n);  put(user, channel, char) for every decoded character.
 *  Per channel: x.ch[k].used, .hz, .txt (last characters), cdx_wpm(), cdx_snr_db().  x.spec[]: the newest spectrum.
 */
#ifndef CWDX_CORE_H
#define CWDX_CORE_H
#include <stdint.h>
#include "../common/morse.h"                    /* CW_TAB, CW_PRO: the shared ITU-R M.1677 table          */

/* the table as the letter decision uses it: code (leading 1, MSB first, 1 = dash), elements, prior class, text */
#define CDX_NSYM   (CW_NTAB + CW_NPRO)
#define CDX_SYMEL  8
struct cdx_sym { uint16_t code; uint8_t len, rare; char txt[5]; };

#define CDX_FS     8000
#define CDX_DEC    16                    /* 8 kHz -> 500 Hz ticks (2 ms)                                      */
#define CDX_TPS    500
#define CDX_NFFT   512
#define CDX_HOP    256
#define CDX_NB     192                   /* bins 0..3000 Hz                                                   */
#define CDX_BINHZ  15.625f
#ifndef CDX_MAXCH
#define CDX_MAXCH  24
#endif
#ifndef CDX_HIST
#define CDX_HIST   16000                 /* audio kept for the replay into a new channel (2 s)               */
#endif
#define CDX_TXT    48
#ifndef CDX_DBG
#define CDX_DBG(...) do { } while (0)
#endif
#define CDX_MAXEL  10
#define CDX_SEP    40.0f                 /* Hz between channels                                               */
#ifndef CDX_HYS
#define CDX_HYS    0.08f                 /* slicer hysteresis, fraction of mark - noise                       */
#endif
#ifndef CDX_DMIN
#define CDX_DMIN   0.12f                 /* shortest mark / gap the slicer accepts, x dot                     */
#endif
#ifndef CDX_TPRINT
#define CDX_TPRINT 9.0f                  /* shortest dot printed, ticks (66 WPM)                               */
#endif
#ifndef CDX_KF
#define CDX_KF     0.55f                 /* low-pass cut-off x dot length                                    */
#endif

struct cdx_cfg { float lo_hz, hi_hz, det_db, sql_db; int maxch; };

struct cdx_ch {
    uint8_t  used, wait, tries, sq, key, ne, wsent, any;   /* wait: no speed yet, probing again */
    uint16_t gen;                        /* allocations of this slot (a new "lane" for the host test)        */
    float    hz, hz0;                    /* tone now (AFC), at allocation                                     */
    float    cr, ci, wr, wi;             /* NCO rotator, step                                                 */
    float    ai, aq; int dn;             /* decimator                                                         */
    float    bq[2][5];                   /* two Butterworth sections: b0 b1 b2 a1 a2                          */
    float    z[2][2][2];                 /* [section][I, Q][state]                                            */
    float    fct;                        /* dot length (ticks) the filter is designed for                     */
    float    pi, pq;                     /* previous filtered sample (AFC)                                    */
    float    sig, nse;                   /* mark level, noise level (amplitude)                               */
    uint32_t t, edge, last_act, born;
    uint16_t dbn;
    float    T, ld, lh, gi, cg;          /* dot unit; dot / dash marks, inner / letter gaps (ticks, as sliced)  */
    uint16_t lg[8]; uint8_t nlg, plg;    /* the last gaps between letters or words                            */
    uint8_t  nm, pm, ng, pg, nw, poor;   /* recent raw marks / gaps (speed watchdog)                          */
    float    mk[16], gk[16], q;          /* q: how the last 8 marks + gaps fit the timing (quality squelch)    */
    uint16_t em[CDX_MAXEL], eg[CDX_MAXEL];   /* marks of the letter, the gap before each                     */
    char     txt[CDX_TXT]; uint8_t ntxt;
    uint32_t nchar;
};

struct cdx {
    struct cdx_cfg cfg;
    void (*put)(void *u, int ch, char c); void *u;
    struct cdx_sym sym[CDX_NSYM];
    float win[CDX_NFFT], tc[CDX_NFFT / 2], ts[CDX_NFFT / 2], re[CDX_NFFT], im[CDX_NFFT];
    float pm[CDX_NB], p2[CDX_NB], spec[CDX_NB];
    uint8_t cand[CDX_NB];
    uint32_t frames, samples;
    int16_t hist[CDX_HIST]; int hp, hn;
    float tmp[CDX_HIST / CDX_DEC], tmp2[CDX_HIST / CDX_DEC];   /* replay pass 1: envelope, its sorted copy */
    struct cdx_ch ch[CDX_MAXCH];
};

/* ---------------------------------------------------------------- maths (no libm) */
static inline float cdx__sqrt(float x) { return x > 0 ? __builtin_sqrtf(x) : 0.0f; }
static inline float cdx__abs(float x) { return x < 0 ? -x : x; }
static inline float cdx__sin(float x)
{
    const float PI = 3.14159265f;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x;
    return x * (1 - x2 * (1.0f / 6 - x2 * (1.0f / 120 - x2 * (1.0f / 5040 - x2 * (1.0f / 362880)))));
}
static inline float cdx__cos(float x) { return cdx__sin(x + 1.57079633f); }
static inline float cdx__ln(float x)                 /* natural log, ~1e-6 relative                                 */
{
    if (x <= 1e-30f) return -69.0f;
    union { float f; uint32_t u; } v = { x };
    int e = (int)((v.u >> 23) & 0xff) - 127;
    v.u = (v.u & 0x7fffffu) | 0x3f800000u;
    float m = v.f;
    if (m > 1.41421356f) { m *= 0.5f; e++; }
    float s = (m - 1) / (m + 1), s2 = s * s;
    return 2 * s * (1 + s2 * (1.0f / 3 + s2 * (1.0f / 5 + s2 * (1.0f / 7 + s2 * (1.0f / 9))))) + 0.69314718f * (float)e;
}
static inline float cdx__db(float ratio) { return 4.34294482f * cdx__ln(ratio); }   /* 10 log10                    */

/* k-th smallest of a[0..n-1] (a is reordered) */
static float cdx__select(float *a, int n, int k)
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float p = a[(lo + hi) >> 1]; int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < p) i++;
            while (a[j] > p) j--;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return a[k];
}

/* ---------------------------------------------------------------- channel filter */
static void cdx__design(struct cdx_ch *c, float T)          /* 4th-order Butterworth, fc = CDX_KF / dot           */
{
    float fc = CDX_KF * CDX_TPS / T;
    if (fc < 3.0f) fc = 3.0f;
    if (fc > 60.0f) fc = 60.0f;
    c->fct = T;
    float w = 3.14159265f * fc / CDX_TPS, k = cdx__sin(w) / cdx__cos(w), k2 = k * k;
    static const float IQ[2] = { 1.0f / 0.54119610f, 1.0f / 1.30656296f };   /* 1 / Q of the two sections         */
    for (int s = 0; s < 2; s++) {
        float n = 1.0f / (1 + k * IQ[s] + k2), *b = c->bq[s];
        b[0] = k2 * n; b[1] = 2 * b[0]; b[2] = b[0];
        b[3] = 2 * (k2 - 1) * n; b[4] = (1 - k * IQ[s] + k2) * n;
    }
}
static inline float cdx__bq(struct cdx_ch *c, int s, int q, float x)
{
    const float *b = c->bq[s]; float *z = c->z[s][q];
    float y = b[0] * x + z[0];
    z[0] = b[1] * x - b[3] * y + z[1];
    z[1] = b[2] * x - b[4] * y;
    return y;
}
static void cdx__nco(struct cdx_ch *c, float hz)
{
    float w = 6.28318531f * hz / CDX_FS;
    c->wr = cdx__cos(w); c->wi = -cdx__sin(w);
    c->hz = hz;
}

/* ---------------------------------------------------------------- timing */
static void cdx__set_T(struct cdx_ch *c, float T)
{
    if (T < 8) T = 8;                                       /* 75 WPM                                             */
    if (T > 160) T = 160;                                   /* 3.75 WPM                                           */
    c->T = T;
    float r = T / c->fct;
    if (r < 0.88f || r > 1.12f) cdx__design(c, T);
}
static void cdx__timing_seed(struct cdx_ch *c, float T, float bias)
{
    c->ld = T + bias; c->lh = 3 * T + bias; c->gi = T - bias;
    c->cg = 3.6f * T - bias; c->nlg = c->plg = 0;
    c->fct = 0; cdx__set_T(c, T);
}
/* speed from scratch: 2-means of the first marks (dots and dashes differ by 2 units) */
static int cdx__speed_from(const float *m, int n, float *T, float *bias)
{
    float lo = 1e9f, hi = 0;
    for (int i = 0; i < n; i++) { if (m[i] < lo) lo = m[i]; if (m[i] > hi) hi = m[i]; }
    if (n < 3 || hi < 1) return 0;
    float c1 = lo, c2 = hi; int n1 = 0, n2 = 0;
    for (int it = 0; it < 6; it++) {
        float s1 = 0, s2 = 0; n1 = n2 = 0;
        for (int i = 0; i < n; i++) {
            if (cdx__abs(m[i] - c1) <= cdx__abs(m[i] - c2)) { s1 += m[i]; n1++; } else { s2 += m[i]; n2++; }
        }
        if (n1) c1 = s1 / n1;
        if (n2) c2 = s2 / n2;
    }
    if (n1 && n2 && c2 > 1.8f * c1) {
        float t = 0.5f * (c2 - c1), b = c1 - t;
        if (b < -0.3f * t) b = -0.3f * t;
        if (b > 0.5f * t) { b = 0.5f * t; }
        *T = t; *bias = b; return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- letters */
#ifndef CDX_SM
#define CDX_SM 0.35f
#endif
/* ^ duration spread on a log scale (marks, gaps)                      */
static inline float cdx__lc(float obs, float want)    /* -log likelihood of a duration (units) given the ideal  */
{
    float d = cdx__ln(obs / want);
    return d * d * (0.5f / (CDX_SM * CDX_SM));
}
static const float CDX_PRIOR[4] = { 0.0f, 0.6f, 1.5f, 3.5f };

static inline int cdx__el(const struct cdx *x, int i, int k) { return (x->sym[i].code >> (x->sym[i].len - 1 - k)) & 1; }

/* best table entry for marks mm[0..n-1] (units); its cost (inf if none) */
static int cdx__best1(const struct cdx *x, const float *mm, int n, float *cost)
{
    int best = -1; float bc = 1e30f;
    if (n < 1 || n > CDX_SYMEL) { *cost = bc; return -1; }
    for (int i = 0; i < CDX_NSYM; i++) {
        if (x->sym[i].len != n) continue;
        float c = CDX_PRIOR[x->sym[i].rare];
        for (int k = 0; k < n && c < bc; k++) c += cdx__lc(mm[k], cdx__el(x, i, k) ? 3.0f : 1.0f);
        if (c < bc) { bc = c; best = i; }
    }
    *cost = bc; return best;
}

static void cdx__emit(struct cdx *x, int k, const char *s)
{
    struct cdx_ch *c = &x->ch[k];
    for (; *s; s++) {
        if (c->ntxt >= CDX_TXT - 1) { for (int i = 1; i < CDX_TXT - 1; i++) c->txt[i - 1] = c->txt[i]; c->ntxt--; }
        c->txt[c->ntxt++] = *s; c->txt[c->ntxt] = 0;
        if (*s != ' ') c->nchar++;
        if (x->put) x->put(x->u, k, *s);
    }
}

/* decide the letter(s) of the pending marks; update the timing from what was decided */
#define CDX_PEN_MERGE 2.5f
#define CDX_PEN_DROP  3.0f
#define CDX_PEN_SPLIT 1.0f
static void cdx__letter(struct cdx *x, int k)
{
    struct cdx_ch *c = &x->ch[k];
    int n = c->ne; c->ne = 0;
    if (!n) return;
    float T = c->T, bias = c->ld - T;
    float mm[CDX_MAXEL], gg[CDX_MAXEL];                      /* units; gg[i] = gap before mark i (i >= 1)          */
    for (int i = 0; i < n; i++) {
        float m = ((float)c->em[i] - bias) / T; mm[i] = m < 0.15f ? 0.15f : m;
        float g = ((float)c->eg[i] + bias) / T; gg[i] = g < 0.15f ? 0.15f : g;
    }
    /* hypotheses: 0 as sliced, 1 merge over the shortest gap, 2 drop the shortest mark, 3 split at the longest gap */
    float best = 1e30f; int how = 0, at = 0, s1 = -1, s2 = -1;
    float gcost = 0; int gmin = 0, gmax = 0, mmin = 0;
    for (int i = 1; i < n; i++) {
        gcost += cdx__lc(gg[i], 1.0f);
        if (gg[i] < gg[gmin] || !gmin) gmin = i;
        if (gg[i] > gg[gmax] || !gmax) gmax = i;
    }
    for (int i = 1; i < n; i++) if (mm[i] < mm[mmin]) mmin = i;
    float c0; int e0 = cdx__best1(x, mm, n, &c0);
    if (e0 >= 0) { best = c0 + gcost; how = 0; s1 = e0; }
    if (gmin) {                                              /* a dropout inside one element                        */
        float m2[CDX_MAXEL], cc; int j = 0;
        for (int i = 0; i < n; i++) {
            if (i == gmin) { m2[j - 1] = ((float)(c->em[i - 1] + c->eg[i] + c->em[i]) - bias) / T; continue; }
            m2[j++] = mm[i];
        }
        int e = cdx__best1(x, m2, j, &cc);
        float tot = cc + gcost - cdx__lc(gg[gmin], 1.0f) + CDX_PEN_MERGE;
        if (e >= 0 && tot < best) { best = tot; how = 1; s1 = e; at = gmin; }
    }
    if (n > 1 && mm[mmin] < 0.8f) {                          /* a noise mark                                        */
        float m2[CDX_MAXEL], cc; int j = 0;
        for (int i = 0; i < n; i++) if (i != mmin) m2[j++] = mm[i];
        int e = cdx__best1(x, m2, j, &cc);
        float gc = 0;                                        /* the gaps around it become one                       */
        for (int i = 1; i < n; i++) if (i != mmin && i != mmin + 1) gc += cdx__lc(gg[i], 1.0f);
        if (mmin > 0 && mmin < n - 1) gc += cdx__lc(gg[mmin] + mm[mmin] + gg[mmin + 1], 1.0f);
        float tot = cc + gc + CDX_PEN_DROP;
        if (e >= 0 && tot < best) { best = tot; how = 2; s1 = e; at = mmin; }
    }
    if (gmax && gg[gmax] > 1.4f) {                           /* the longest gap was a letter gap                     */
        float ca, cb; int ea = cdx__best1(x, mm, gmax, &ca), eb = cdx__best1(x, mm + gmax, n - gmax, &cb);
        float cgu = ((c->cg + bias) / T);
        float tot = ca + cb + gcost - cdx__lc(gg[gmax], 1.0f) + cdx__lc(gg[gmax], cgu > 2 ? cgu : 2) + CDX_PEN_SPLIT;
        if (ea >= 0 && eb >= 0 && tot < best) { best = tot; how = 3; s1 = ea; s2 = eb; at = gmax; }
    }
    CDX_DBG("%7.1f t=%5.2f T=%5.1f b=%5.1f cg=%5.1f sq=%d n=%d m=[", c->hz0, c->t / 500.0, T, bias, c->cg, c->sq, n);
    for (int i = 0; i < n; i++) CDX_DBG(" %d/%d", c->eg[i], c->em[i]);
    CDX_DBG("] -> %s%s how=%d cost=%.1f\n", s1 >= 0 ? x->sym[s1].txt : "-", how == 3 && s2 >= 0 ? x->sym[s2].txt : "", how, best);
    if (n > CDX_SYMEL && s1 < 0) return;                   /* nothing sensible (a long noise burst)              */
    if (s1 < 0) return;
    if (!c->sq) return;                                      /* squelched: the timing learns nothing either        */
    /* a dot at the fastest the timing follows (75 WPM): no real station; the intermodulation of two keyed stations
     * (in a clipped or overdriven audio path, 2 x 840 - 700 Hz in the manual tour) gives such short fragments, which
     * printed lines of E, I and T. Nothing is printed while the dot is under CDX_TPRINT. */
    if (c->T < CDX_TPRINT) return;
    cdx__emit(x, k, x->sym[s1].txt);
    if (how == 3) cdx__emit(x, k, x->sym[s2].txt);
    c->any = 1; c->wsent = 0; c->last_act = c->t;
    /* decision-directed timing: the marks and gaps of a confident letter */
    if (best > 4.0f + 1.5f * n) return;
    int j = 0;                                               /* j: element of the decided code(s)                  */
    for (int i = 0; i < n; i++) {
        float m = (float)c->em[i];
        if (how == 2 && i == at) continue;
        if (how == 1 && i == at) continue;                   /* merged into the previous one                       */
        if (how == 1 && i == at - 1) m = (float)(c->em[i] + c->eg[i + 1] + c->em[i + 1]);
        int sym = s1, kk = j;
        if (how == 3 && i >= at) { sym = s2; kk = j - at; }
        int dah = cdx__el(x, sym, kk);
        if (dah) { if (m > 1.8f * T && m < 5 * T) c->lh += 0.12f * (m - c->lh); }
        else if (m > 0.4f * T && m < 2.2f * T) c->ld += 0.12f * (m - c->ld);
        if (i > 0 && !(how == 3 && i == at) && !(how == 2 && (i == at + 1)) && !(how == 1 && i == at)) {
            float g = (float)c->eg[i];
            if (g > 0.3f * T && g < 2.0f * T) c->gi += 0.12f * (g - c->gi);
        }
        j++;
    }
    float t1 = 0.5f * (c->lh - c->ld), t2 = 0.5f * (c->ld + c->gi);
    float Tn = 0.5f * (t1 + t2);
    if (Tn > 0.6f * T && Tn < 1.6f * T) cdx__set_T(c, Tn);
}

/* letter gaps: the lower quarter of the recent gaps between letters / words (most of them are letter gaps); some
 * senders space letters 3 dots, some 5 (and words 7 / 11): the word threshold follows */
static void cdx__gap(struct cdx_ch *c, float d)
{
    c->lg[c->plg] = (uint16_t)d; c->plg = (uint8_t)((c->plg + 1) & 7); if (c->nlg < 8) c->nlg++;
    if (c->nlg < 3) return;
    float a[8]; int n = c->nlg;
    for (int i = 0; i < n; i++) {                            /* insertion sort                                      */
        float v = c->lg[i]; int j = i;
        while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
    float cg = a[n / 4], T = c->T;
    if (cg < 1.6f * T) cg = 1.6f * T;
    if (cg > 7.0f * T) cg = 7.0f * T;
    c->cg = cg;
}
static inline float cdx__wthr(const struct cdx_ch *c)
{
    float a = 1.55f * c->cg, b = c->cg + 2.2f * c->T;
    return a > b ? a : b;
}

/* how well marks and gaps fit 1 : 3 timing with dot T and slicer bias b (mean squared log error) */
static float cdx__fit(const float *m, int nm, const float *g, int ng, float t, float b)
{
    float err = 0;
    for (int i = 0; i < nm; i++) {
        float u = (m[i] - b) / t; if (u < 0.1f) u = 0.1f;
        float e1 = cdx__ln(u), e3 = cdx__ln(u / 3); e1 *= e1; e3 *= e3;
        err += e1 < e3 ? e1 : e3;
    }
    for (int i = 0; i < ng; i++) {
        float u = (g[i] + b) / t; if (u < 0.1f) u = 0.1f;
        float e1 = cdx__ln(u); e1 *= e1;
        if (u > 2.5f) e1 = 0;                                /* letter / word gaps and pauses: any length         */
        else if (u > 1.6f) { float e3 = cdx__ln(u / 3); e3 *= e3; if (e3 < e1) e1 = e3; }
        err += e1;
    }
    return nm + ng ? err / (float)(nm + ng) : 1e9f;
}
/* speed watchdog: every 4 marks, the last 16 raw marks from scratch (2-means); a speed that fits much better than
 * the one in use replaces it (a channel that started on noise or on a wrong probe); if nothing fits and the filter
 * may be too narrow to show the marks, it is widened */
static void cdx__watch(struct cdx_ch *c, float d)
{
    c->mk[c->pm] = d; c->pm = (c->pm + 1) & 15; if (c->nm < 16) c->nm++;
    if (c->nm >= 6) {                                        /* quality: the newest 8 marks and gaps               */
        float m8[8], g8[8]; int n = c->nm < 8 ? c->nm : 8, ng = c->ng < 8 ? c->ng : 8;
        for (int i = 0; i < n; i++) m8[i] = c->mk[(c->pm - 1 - i) & 15];
        for (int i = 0; i < ng; i++) g8[i] = c->gk[(c->pg - 1 - i) & 15];
        c->q = cdx__fit(m8, n, g8, ng, c->T, c->ld - c->T);
    }
    if (++c->nw < 4 || c->nm < 8) return;
    c->nw = 0;
    float T = c->T, b = c->ld - T, T1, b1;
    float f0 = cdx__fit(c->mk, c->nm, c->gk, c->ng, T, b);
    if (cdx__speed_from(c->mk, c->nm, &T1, &b1)) {
        float f1 = cdx__fit(c->mk, c->nm, c->gk, c->ng, T1, b1);
        if (c->sq && f1 < 0.08f && f1 < 0.5f * f0 && (T1 > 1.25f * T || T1 < 0.8f * T)) {
            CDX_DBG("%7.1f watchdog T %.1f -> %.1f (fit %.3f -> %.3f)\n", c->hz0, T, T1, f0, f1);
            c->ld = T1 + b1; c->lh = 3 * T1 + b1; c->gi = T1 - b1;
            c->cg = 3.6f * T1 - b1; c->nlg = c->plg = 0;
            cdx__set_T(c, T1); c->poor = 0;
            return;
        }
    }
    if (c->sq && f0 > 0.25f && T > 12) {
        if (++c->poor >= 3) {
            CDX_DBG("%7.1f watchdog widen T %.1f (fit %.3f)\n", c->hz0, T, f0);
            float Tn = 0.6f * T;
            c->ld = Tn + 0.1f * Tn; c->lh = 3.1f * Tn; c->gi = 0.9f * Tn;
            cdx__set_T(c, Tn); c->poor = 0; c->nm = 0; c->ng = 0;
        }
    } else c->poor = 0;
}

/* ---------------------------------------------------------------- one 500 Hz tick of a channel */
static void cdx__tick(struct cdx *x, int k, float xi, float xq)
{
    struct cdx_ch *c = &x->ch[k];
    float yi = cdx__bq(c, 1, 0, cdx__bq(c, 0, 0, xi)), yq = cdx__bq(c, 1, 1, cdx__bq(c, 0, 1, xq));
    float a = cdx__sqrt(yi * yi + yq * yq);
    c->t++;
    float span = c->sig - c->nse;
    /* AFC: phase step of the filtered signal while keyed and well above the noise */
    if (c->key && a > c->nse + 0.7f * span && c->t - c->edge > 4) {
        float re = yi * c->pi + yq * c->pq, im = yq * c->pi - yi * c->pq, mag = cdx__sqrt(re * re + im * im);
        if (mag > 0) {
            float dhz = im / mag * (CDX_TPS / 6.28318531f);
            if (cdx__abs(dhz) < 30) {
                float nh = c->hz + 0.003f * dhz;
                if (cdx__abs(nh - c->hz0) < 40) cdx__nco(c, nh);
            }
        }
    }
    c->pi = yi; c->pq = yq;
    /* levels */
    uint32_t run = c->t - c->edge;
    if (c->key) {
        if (run > 2) c->sig += 0.03f * (a - c->sig);
        if (run > (uint32_t)(10 * c->T)) c->nse += 0.002f * (a - c->nse);   /* a carrier: let the noise level rise */
    } else {
        if (a > c->sig) c->sig += 0.05f * (a - c->sig);
        c->nse += (a < c->nse ? 0.03f : 0.006f) * (a - c->nse);
    }
    c->sig += 0.0003f * (c->nse - c->sig);
    if (c->sig < 1.2f * c->nse) c->sig = 1.2f * c->nse;
    span = c->sig - c->nse;
    /* squelch on the mark / noise separation */
    if ((c->t & 31) == 0) {
        float r = c->nse > 0 ? c->sig / c->nse : 1;
        float db = 2 * cdx__db(r);
        int fits = c->nm < 6 || c->q < 0.25f;              /* marks and gaps that look like Morse timing          */
        if (!c->sq && db >= x->cfg.sql_db && fits) c->sq = 1;
        else if (c->sq && (db < x->cfg.sql_db - 2.0f || c->q > 0.4f)) c->sq = 0;
    }
    /* slicer */
    int want = c->key ? a > c->nse + (0.5f - CDX_HYS) * span : a > c->nse + (0.5f + CDX_HYS) * span;
    int dmin = (int)(CDX_DMIN * c->T); if (dmin < 2) dmin = 2;
    if (want != c->key) {
        if (++c->dbn >= dmin) {
            uint32_t te = c->t - c->dbn, d = te - c->edge;
            if (c->key) {                                    /* a mark ended                                       */
                if (d > (uint32_t)(12 * c->T)) c->ne = 0;    /* a carrier, not a letter                             */
                else {
                    if (c->ne >= CDX_MAXEL) cdx__letter(x, k);
                    c->em[c->ne++] = (uint16_t)(d < 65535 ? d : 65535);
                    cdx__watch(c, (float)d);
                }
            } else {                                         /* a gap ended                                        */
                if (d < (uint32_t)(3 * c->T)) { c->gk[c->pg] = (float)d; c->pg = (c->pg + 1) & 15; if (c->ng < 16) c->ng++; }
                if (c->ne >= CDX_MAXEL) cdx__letter(x, k);   /* no room for another element: decide now          */
                if (c->ne) c->eg[c->ne] = (uint16_t)(d < 65535 ? d : 65535);   /* inside a letter                    */
                else if (c->any && d < (uint32_t)(20 * c->T)) cdx__gap(c, (float)d);   /* letter or word gap  */
            }
            c->key = (uint8_t)want; c->edge = te; c->dbn = 0;
            if (want) c->last_act = c->t;
        }
    } else c->dbn = 0;
    /* in a gap: letter and word decisions */
    if (!c->key) {
        float el = (float)(c->t - c->edge);
        if (c->ne && el > 0.5f * (c->gi + c->cg)) cdx__letter(x, k);
        if (!c->wsent && c->any && el > cdx__wthr(c)) { cdx__emit(x, k, " "); c->wsent = 1; }
    }
}

/* run samples through a channel's mixer and decimator */
static void cdx__run(struct cdx *x, int k, const int16_t *s, int n, float *env)
{
    struct cdx_ch *c = &x->ch[k];
    float cr = c->cr, ci = c->ci, wr = c->wr, wi = c->wi, ai = c->ai, aq = c->aq; int dn = c->dn;
    for (int i = 0; i < n; i++) {
        float v = (float)s[i];
        float r = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = r;
        ai += v * cr; aq += v * ci;
        if (++dn == CDX_DEC) {
            dn = 0;
            float g = 1.5f - 0.5f * (cr * cr + ci * ci); cr *= g; ci *= g;   /* stay on the unit circle            */
            float xi = ai * (1.0f / (CDX_DEC * 32768.0f)), xq = aq * (1.0f / (CDX_DEC * 32768.0f));
            ai = aq = 0;
            if (env) {                                       /* replay pass 1: envelope only                       */
                float yi = cdx__bq(c, 1, 0, cdx__bq(c, 0, 0, xi)), yq = cdx__bq(c, 1, 1, cdx__bq(c, 0, 1, xq));
                *env++ = cdx__sqrt(yi * yi + yq * yq);
            } else {
                c->cr = cr; c->ci = ci;
                float hz = c->hz;
                cdx__tick(x, k, xi, xq);
                if (c->hz != hz) { wr = c->wr; wi = c->wi; }
            }
        }
    }
    c->cr = cr; c->ci = ci; c->ai = ai; c->aq = aq; c->dn = dn;
}

static void cdx__hist_run(struct cdx *x, int k, float *env)  /* the kept audio through channel k, oldest first      */
{
    int start = (x->hp - x->hn + CDX_HIST) % CDX_HIST, n1 = CDX_HIST - start;
    if (n1 > x->hn) n1 = x->hn;
    cdx__run(x, k, x->hist + start, n1, env);
    if (x->hn > n1) cdx__run(x, k, x->hist, x->hn - n1, env ? env + n1 / CDX_DEC : 0);
}

/* replay pass 1 with the filter designed for dot Td: levels and, if the marks show dots and dashes, a speed and
 * how well the marks and gaps fit 1 : 3 timing (mean squared log error; noise marks and smeared letters fit badly) */
static float cdx__probe(struct cdx *x, int k, float Td, int ne, float *T, float *bias, float *lo, float *hi)
{
    struct cdx_ch *c = &x->ch[k];
    c->ai = c->aq = 0; c->dn = 0; c->cr = 1; c->ci = 0; cdx__nco(c, c->hz0);
    for (int s = 0; s < 2; s++) for (int q = 0; q < 2; q++) c->z[s][q][0] = c->z[s][q][1] = 0;
    cdx__design(c, Td);
    cdx__hist_run(x, k, x->tmp);
    float *cpy = x->tmp2;                                    /* percentiles on a copy (select reorders)           */
    for (int i = 0; i < ne; i++) cpy[i] = x->tmp[i];
    *lo = cdx__select(cpy, ne, ne / 4); *hi = cdx__select(cpy, ne, ne * 92 / 100);
    float th_on = *lo + 0.58f * (*hi - *lo), th_off = *lo + 0.42f * (*hi - *lo), m[24], g[24];
    int nm = 0, ng = 0, key = 0, e = -1;
    int skip = (int)(Td * 0.8f);                             /* the filter's start-up                             */
    for (int i = skip; i < ne && nm < 24; i++) {
        if (!key && x->tmp[i] > th_on) { if (e >= 0 && ng < 24) g[ng++] = (float)(i - e); key = 1; e = i; }
        else if (key && x->tmp[i] < th_off) { key = 0; m[nm++] = (float)(i - e); e = i; }
    }
    CDX_DBG("  probe Td=%.0f lo=%.4f hi=%.4f marks", Td, *lo, *hi);
    for (int i = 0; i < nm; i++) CDX_DBG(" %.0f", m[i]);
    CDX_DBG("\n");
    if (nm < 2) return 1e9f;
    if (!cdx__speed_from(m, nm, T, bias)) {
        /* one kind of mark so far (the dots of a V): the gaps between them say whether they are dots or dashes */
        if (ng < 2) return 1e9f;
        float mc = 0, gs[24]; int n = 0;
        for (int i = 0; i < nm; i++) mc += m[i];
        mc /= (float)nm;
        for (int i = 0; i < ng; i++) if (g[i] < 2.2f * mc) gs[n++] = g[i];
        if (n < 2) return 1e9f;
        float gm = cdx__select(gs, n, n / 2);
        if (gm > 0.55f * mc) { *T = 0.5f * (mc + gm); *bias = 0.5f * (mc - gm); }
        else if (gm > 0.2f * mc) { *T = 0.5f * (mc / 3 + gm); *bias = mc - 3 * *T; }
        else return 1e9f;
    }
    return cdx__fit(m, nm, g, ng, *T, *bias);
}

/* start decoding on channel k: probe the speed on the kept audio, then replay it through the decoder. Without a
 * speed (too few marks yet) it waits for the next search, unless forced (then: a wide filter, speed from the marks) */
static int cdx__start(struct cdx *x, int k, int force)
{
    struct cdx_ch *c = &x->ch[k];
    float hz = c->hz0;
    int ne = x->hn / CDX_DEC, have = 0;
    if (ne >= 100) {
        /* three filters (~60, 30, 15 WPM): keep the speed whose marks and gaps fit 1 : 3 timing best */
        static const float TD[3] = { 7.0f, 14.0f, 28.0f };
        float bm = 0.12f, bT = 0, bb = 0, blo = 0, bhi = 0, lo0 = 0, hi0 = 0;
        for (int i = 0; i < 3; i++) {
            float T = 0, b = 0, lo, hi;
            float fit = cdx__probe(x, k, TD[i], ne, &T, &b, &lo, &hi);
            CDX_DBG("probe %7.1f Td=%4.1f fit=%.3f T=%.1f b=%.1f\n", hz, TD[i], fit, T, b);
            if (i == 0) { lo0 = lo; hi0 = hi; }
            if (fit > 1e8f || T < 0.5f * TD[i]) continue;      /* marks shorter than the filter can show: noise    */
            fit -= 0.01f * (float)i;                             /* the narrower filter, at equal fit               */
            if (fit < bm) { bm = fit; bT = T; bb = b; blo = lo; bhi = hi; }
        }
        if (bT > 0) { cdx__timing_seed(c, bT, bb); have = 1; c->sig = bhi; c->nse = blo; }
        else { c->sig = hi0; c->nse = lo0; }
    }
    if (!have && !force) return 0;
    c->wait = 0;
    c->ai = c->aq = 0; c->dn = 0;
    for (int s = 0; s < 2; s++) for (int q = 0; q < 2; q++) c->z[s][q][0] = c->z[s][q][1] = 0;
    c->cr = 1; c->ci = 0; cdx__nco(c, hz);
    if (have) { c->fct = 0; cdx__set_T(c, c->T); } else cdx__timing_seed(c, 14.0f, 1.5f);   /* no speed yet: wide */
    if (ne >= 100) cdx__hist_run(x, k, 0);                  /* pass 2: decode what was heard before              */
    c->born = c->t; c->last_act = c->t;
    return 1;
}

static void cdx__open(struct cdx *x, int k, float hz)
{
    struct cdx_ch *c = &x->ch[k];
    uint16_t gen = c->gen;
    char *p = (char *)c; for (unsigned i = 0; i < sizeof *c; i++) p[i] = 0;
    c->gen = (uint16_t)(gen + 1); c->used = 1; c->hz0 = hz; c->wait = 1;
    c->cr = 1; cdx__nco(c, hz);
    cdx__timing_seed(c, 30.0f, 3.0f);
    cdx__start(x, k, 0);
}

/* ---------------------------------------------------------------- finder */
static void cdx__fft(struct cdx *x)
{
    float *re = x->re, *im = x->im;
    for (int i = 1, j = 0; i < CDX_NFFT; i++) {
        int b = CDX_NFFT >> 1; while (j & b) { j ^= b; b >>= 1; } j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= CDX_NFFT; len <<= 1) {
        int hl = len >> 1, st = CDX_NFFT / len;
        for (int i = 0; i < CDX_NFFT; i += len)
            for (int j = 0; j < hl; j++) {
                float wr = x->tc[j * st], wi = x->ts[j * st];
                float *ar = re + i + j, *ai = im + i + j, *br = ar + hl, *bi = ai + hl;
                float tr = *br * wr - *bi * wi, ti = *br * wi + *bi * wr;
                *br = *ar - tr; *bi = *ai - ti; *ar += tr; *ai += ti;
            }
    }
}

static int cdx__chan_near(const struct cdx *x, float hz, float d)
{
    for (int k = 0; k < x->cfg.maxch && k < CDX_MAXCH; k++)
        if (x->ch[k].used && cdx__abs(x->ch[k].hz - hz) < d) return k;
    return -1;
}

static void cdx__search(struct cdx *x)
{
    int lo = (int)(x->cfg.lo_hz / CDX_BINHZ + 0.5f), hi = (int)(x->cfg.hi_hz / CDX_BINHZ + 0.5f);
    if (lo < 3) lo = 3;
    if (hi > CDX_NB - 3) hi = CDX_NB - 3;
    if (hi <= lo + 4) return;
    int maxch = x->cfg.maxch < CDX_MAXCH ? x->cfg.maxch : CDX_MAXCH;
    /* retire: silent channels, channels outside the window, a channel that ran onto another */
    for (int k = 0; k < maxch; k++) {
        struct cdx_ch *c = &x->ch[k];
        if (!c->used) continue;
        if (c->wait) { cdx__start(x, k, ++c->tries >= 6); continue; }
        uint32_t idle = c->t - c->last_act;
        if (idle > (c->nchar ? 20u : 8u) * CDX_TPS || c->hz < x->cfg.lo_hz - 30 || c->hz > x->cfg.hi_hz + 30) { c->used = 0; continue; }
        for (int j = 0; j < k; j++) if (x->ch[j].used && cdx__abs(x->ch[j].hz - c->hz) < 0.5f * CDX_SEP) {
            struct cdx_ch *o = &x->ch[j];
            if (o->nchar >= c->nchar) { c->used = 0; break; } else o->used = 0;
        }
    }
    float tmp[CDX_NB]; int n = 0;
    for (int b = lo; b <= hi; b++) tmp[n++] = x->pm[b];
    float floor = cdx__select(tmp, n, n / 2);
    if (floor <= 0) return;
    /* bias correction of the averages started from zero */
    float bc = 1, a1 = 1 - 0.04f; for (uint32_t i = 0; i < x->frames && i < 200; i++) bc *= a1;
    bc = 1 - bc;
    for (int b = lo; b <= hi; b++) {
        float m = x->pm[b] / bc, r = m / floor;
        int ok = cdx__db(r) >= x->cfg.det_db;
        for (int d = -2; ok && d <= 2; d++) if (d && x->pm[b + d] > x->pm[b]) ok = 0;
        if (ok) {                                           /* keyed? a steady carrier gives 1 + (2r - 1) / r^2  */
            float ratio = x->p2[b] / bc / (m * m), car = 1 + (2 * r - 1) / (r * r);
            ok = ratio > car + 0.25f;
        }
        x->cand[b] = (uint8_t)(ok ? (x->cand[b] < 3 ? x->cand[b] + 1 : 3) : 0);
    }
    for (;;) {                                               /* strongest first                                     */
        int best = -1; float bs = 0;
        for (int b = lo; b <= hi; b++) if (x->cand[b] >= 2 && x->pm[b] > bs) {
            float l = cdx__ln(x->pm[b - 1] + 1e-20f), cc = cdx__ln(x->pm[b] + 1e-20f), r = cdx__ln(x->pm[b + 1] + 1e-20f);
            float den = l - 2 * cc + r, d = den < 0 ? 0.5f * (l - r) / den : 0;
            if (d > 0.5f) d = 0.5f;
            if (d < -0.5f) d = -0.5f;
            float hz = ((float)b + d) * CDX_BINHZ;
            if (cdx__chan_near(x, hz, CDX_SEP) >= 0) continue;
            best = b; bs = x->pm[b];
        }
        if (best < 0) break;
        float l = cdx__ln(x->pm[best - 1] + 1e-20f), cc = cdx__ln(x->pm[best] + 1e-20f), r = cdx__ln(x->pm[best + 1] + 1e-20f);
        float den = l - 2 * cc + r, d = den < 0 ? 0.5f * (l - r) / den : 0;
        if (d > 0.5f) d = 0.5f;
        if (d < -0.5f) d = -0.5f;
        float hz = ((float)best + d) * CDX_BINHZ;
        x->cand[best] = 0;
        int slot = -1;
        for (int k = 0; k < maxch; k++) if (!x->ch[k].used) { slot = k; break; }
        if (slot < 0) {                                      /* full: the longest-silent channel                    */
            uint32_t worst = 0;
            for (int k = 0; k < maxch; k++) { uint32_t idle = x->ch[k].t - x->ch[k].last_act; if (idle > worst && idle > 5 * CDX_TPS) { worst = idle; slot = k; } }
        }
        if (slot < 0) break;
        cdx__open(x, slot, hz);
    }
}

static void cdx__frame(struct cdx *x)
{
    int start = (x->hp - CDX_NFFT + CDX_HIST) % CDX_HIST;
    for (int i = 0; i < CDX_NFFT; i++) { x->re[i] = (float)x->hist[(start + i) % CDX_HIST] * x->win[i] * (1.0f / 32768); x->im[i] = 0; }
    cdx__fft(x);
    const float a = 0.04f;
    for (int b = 0; b < CDX_NB; b++) {
        float p = x->re[b] * x->re[b] + x->im[b] * x->im[b];
        x->spec[b] = p;
        x->pm[b] += a * (p - x->pm[b]);
        x->p2[b] += a * (p * p - x->p2[b]);
    }
    x->frames++;
    if ((x->frames & 7) == 0 && x->frames >= 16) cdx__search(x);
}

/* ---------------------------------------------------------------- API */
static void cdx_init(struct cdx *x, const struct cdx_cfg *cfg, void (*put)(void *, int, char), void *u)
{
    char *p = (char *)x; for (unsigned i = 0; i < sizeof *x; i++) p[i] = 0;
    x->cfg = *cfg; x->put = put; x->u = u;
    if (x->cfg.maxch < 1 || x->cfg.maxch > CDX_MAXCH) x->cfg.maxch = CDX_MAXCH;
    for (int i = 0; i < CDX_NSYM; i++) {                    /* CW_TAB, then the procedure signals              */
        struct cdx_sym *y = &x->sym[i]; int code = i < CW_NTAB ? CW_TAB[i].code : CW_PRO[i - CW_NTAB].code, n = 0;
        while ((code >> n) > 1) n++;
        y->code = (uint16_t)code; y->len = (uint8_t)n;
        if (i < CW_NTAB) { y->txt[0] = CW_TAB[i].c; y->txt[1] = 0; y->rare = (uint8_t)cw_rare(CW_TAB[i].c); }
        else { const char *t = CW_PRO[i - CW_NTAB].txt; int j = 0; for (; t[j] && j < 4; j++) y->txt[j] = t[j]; y->txt[j] = 0; y->rare = 3; }
    }
    for (int i = 0; i < CDX_NFFT; i++) x->win[i] = 0.5f - 0.5f * cdx__cos(6.28318531f * (float)i / CDX_NFFT);
    for (int i = 0; i < CDX_NFFT / 2; i++) { x->tc[i] = cdx__cos(6.28318531f * (float)i / CDX_NFFT); x->ts[i] = -cdx__sin(6.28318531f * (float)i / CDX_NFFT); }
}
static void cdx_set_window(struct cdx *x, float lo, float hi) { x->cfg.lo_hz = lo; x->cfg.hi_hz = hi; }

static void cdx_feed(struct cdx *x, const int16_t *s, int n)
{
    while (n > 0) {
        int m = n > CDX_HOP ? CDX_HOP : n;
        /* history first (a channel opened inside this block replays it), then the channels */
        int f = -1;
        for (int i = 0; i < m; i++) {
            x->hist[x->hp] = s[i]; x->hp = (x->hp + 1) % CDX_HIST; if (x->hn < CDX_HIST) x->hn++;
            x->samples++;
            if ((x->samples % CDX_HOP) == 0) { f = i; break; }
        }
        int done = f >= 0 ? f + 1 : m;
        for (int k = 0; k < CDX_MAXCH; k++) if (x->ch[k].used && !x->ch[k].wait) cdx__run(x, k, s, done, 0);
        if (f >= 0) cdx__frame(x);                           /* a new channel replays the history up to here        */
        s += done; n -= done;
    }
}

static inline float cdx_wpm(const struct cdx_ch *c) { return 1200.0f / (c->T * (1000.0f / CDX_TPS)); }
static inline int cdx_snr_db(const struct cdx_ch *c) { return c->nse > 0 ? (int)(2 * cdx__db(c->sig / c->nse) + 0.5f) : 0; }
/* the selected signal's line: the second decoder's (CW-lab engine's) copy only while the signal is weak, under
 * CDX_ENG_DB mark / noise in the channel filter (+-1 dB hysteresis; was: whether it is shown now). Measured
 * 2026-12-23 (test/cw_cer.py): the core copies a good signal better (0.0 % vs NN 1.8 % clean) and keeps a sender's
 * word spaces (the engines split 5-dot letter gaps: "N0X YZ"); NN copies a weak one better (-9 dB: 20 % vs 36 %). */
#ifndef CDX_ENG_DB
#define CDX_ENG_DB 16
#endif
static inline int cdx_eng_shown(const struct cdx_ch *c, int was) { return cdx_snr_db(c) < CDX_ENG_DB + (was ? 1 : -1); }
#endif
