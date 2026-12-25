/* wspr_rx.h - WSPR receiver: 8 kHz audio in, decoded messages out. Header-only, freestanding (no libc, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - G4JNT, "Non-normative specification of WSPR protocol" (2009): 162 symbols of 8192 / 12000 s, 4-FSK with
 *     12000 / 8192 Hz spacing, symbol = sync + 2 * data, transmission starts 1 s after the even minute.
 *   - K1JT, WSPR / WSJT-X documentation: SNR in a 2500 Hz reference bandwidth, DT, drift, the 200 Hz search window.
 *   - Textbook DSP (A. V. Oppenheim, R. W. Schafer, "Discrete-Time Signal Processing", ch. 4 multirate, ch. 7
 *     window-method FIR design, ch. 9 radix-2 FFT); non-coherent FSK detection and its likelihood (J. G. Proakis,
 *     "Digital Communications", 4th ed., sections 5.4 / 14.3: envelope detection, Rician likelihood with I0).
 *   - wspr_fec.h (Fano decoder) and wspr_msg.h (unpacking).
 * Own design, written from those descriptions; no other WSPR decoder consulted.
 *
 * Pipeline: (1) front end, in real time: complex mix of the audio by -1500 Hz, polyphase FIR resampler 8000 -> 375 Hz
 * (x 3 / 64, 960-tap Blackman windowed sinc at 24 kHz), stored as 6-bit block-floating I/Q (64 samples share an
 * exponent), 114 s = 42752 samples in 64.8 KB. (2) at the end of the period: average spectrum (512-point FFT, Hann,
 * 0.73 Hz bins), noise floor from a low percentile, candidates = peaks of the 4-tone sum. (3) per candidate: mix to
 * 0 Hz, decimate by 16 (23.4375 Hz, 16 samples per symbol), coarse search of start time and frequency with the sync
 * vector, fine search of time, frequency and linear drift, then per-symbol tone correlations, soft bits from the
 * Rician likelihood ratio, Fano decoding, unpacking and checks, SNR from the decoded tones. */
#ifndef WSPR_RX_H
#define WSPR_RX_H
#include <stdint.h>
#include "wspr_fec.h"
#include "wspr_msg.h"

#define WSPR_BLK      64                         /* samples per stored block (one exponent)                       */
#define WSPR_NBLK     668
#define WSPR_N1       (WSPR_NBLK * WSPR_BLK)     /* 42752 samples at 375 Hz = 114.0 s                             */
#define WSPR_BB_BYTES (WSPR_NBLK * 97)           /* 64,796 B: the app gives this from its heap                    */
#define WSPR_R1       375.0f
#define WSPR_DECIM    16
#define WSPR_NZ       (WSPR_N1 / WSPR_DECIM)     /* 2672 samples at 23.4375 Hz                                    */
#define WSPR_Z_BYTES  (WSPR_NZ * 4)              /* int16 I/Q of one candidate: 10,688 B                          */
#define WSPR_R2       23.4375f
#define WSPR_DF       1.46484375f                /* tone spacing = symbol rate                                    */
#define WSPR_FEP      320                        /* front-end taps per phase                                       */
#define WSPR_FEL      (3 * WSPR_FEP)
#define WSPR_D1       (479.5f / 24000.0f)        /* front-end group delay (s)                                      */
#define WSPR_H2       80                         /* decimator: 2 * 80 + 1 taps                                     */
#define WSPR_NU       ((WSPR_NZ - 16) / 4 + 1)   /* quarter-symbol positions                                       */
#define WSPR_UMIN     (-24)                      /* coarse start search, quarter symbols (DT about -5.1 .. +6.2 s) */
#define WSPR_UMAX     42
#define WSPR_KB       150                        /* candidate bins: +-150 x 0.732 Hz = +-110 Hz                    */
#define WSPR_KS       165
#define WSPR_MAXC     48                         /* candidates per period                                          */

/* ------------------------------------------------------------------------------------------- small maths */
static inline float wspr__sq(float x) { return x * x; }
static inline float wspr__sqrt(float x) { return x > 0 ? __builtin_sqrtf(x) : 0.0f; }
static inline float wspr__fl(float x) { int i = (int)x; return (float)(x < (float)i ? i - 1 : i); }
/* sin / cos of 2 pi c (c in cycles, any value) */
static void wspr__sc(float c, float *s, float *co)
{
    c -= wspr__fl(c + 0.5f);                                    /* -0.5 .. 0.5                                   */
    int q = (int)wspr__fl(c * 4.0f + 0.5f);                     /* quadrant -2 .. 2                              */
    float x = (c - 0.25f * (float)q) * 6.2831853f, x2 = x * x;  /* |x| <= pi / 4                                 */
    float sn = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
    float cs = 1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f)));
    switch (q & 3) { case 0: *s = sn; *co = cs; break; case 1: *s = cs; *co = -sn; break;
                     case 2: *s = -sn; *co = -cs; break; default: *s = -cs; *co = sn; break; }
}
static float wspr__ln(float x)
{
    if (x <= 0) return -88.0f;
    union { float f; uint32_t u; } v = { x };
    int e = (int)(v.u >> 23 & 255u) - 127; v.u = (v.u & 0x7fffffu) | 0x3f800000u;
    float m = v.f; if (m > 1.41421356f) { m *= 0.5f; e++; }
    float y = (m - 1.0f) / (m + 1.0f), y2 = y * y;
    return 2.0f * y * (1.0f + y2 * (1.0f / 3 + y2 * (1.0f / 5 + y2 * (1.0f / 7 + y2 / 9)))) + (float)e * 0.69314718f;
}
static inline float wspr__db(float x) { return 4.3429448f * wspr__ln(x); }
static float wspr__exp(float x)
{
    if (x < -80.0f) return 0.0f;
    if (x > 80.0f) x = 80.0f;
    float t = x * 1.44269504f; int n = (int)wspr__fl(t); float f = (t - (float)n) * 0.69314718f;
    float p = 1.0f + f * (1.0f + f / 2 * (1.0f + f / 3 * (1.0f + f / 4 * (1.0f + f / 5 * (1.0f + f / 6 * (1.0f + f / 7))))));
    union { float f; uint32_t u; } v; v.u = (uint32_t)(n + 127) << 23;
    return p * v.f;
}
static float wspr__lni0(float x)                                /* ln I0(x), x >= 0                              */
{
    if (x < 3.75f) {
        float t = x * x * 0.25f, s = 1.0f, a = 1.0f;
        for (int k = 1; k <= 8; k++) { a *= t / (float)(k * k); s += a; }
        return wspr__ln(s);
    }
    return x - 0.5f * wspr__ln(6.2831853f * x) + wspr__ln(1.0f + 0.125f / x + 0.0703125f / (x * x));
}

/* ------------------------------------------------------------------------------------------- the receiver */
struct wspr_model {                                             /* a decoded signal, for the subtraction         */
    float f, df, D, A, p0, p1, p2; float tr[4], ti[4]; int16_t q0; uint8_t tn[41];
};
struct wspr_dec {                                               /* one decode                                    */
    struct wspr_msg m;
    float snr, dt, freq, drift;                                 /* dB in 2500 Hz, s, audio Hz of the centre, Hz  */
    int32_t metric; int32_t cycles;
    float snr_coh, snr_sp;                                      /* the two estimates behind snr                  */
    float es, sp; int nb;                                       /* raw: coherent signal, spectral sum, bins      */
    struct wspr_model mod;
};
struct wspr_cand { float f, s; };
struct wspr_rx {
    /* front end */
    float h[WSPR_FEL];
    float xr[512], xi[512];
    float br[WSPR_BLK], bi[WSPR_BLK];
    uint32_t nin, nout;
    uint8_t *bb;                                                /* WSPR_BB_BYTES                                 */
    uint8_t e0[WSPR_NBLK];                                      /* the front end's block exponents               */
    /* decoder */
    int16_t *z;                                                 /* WSPR_Z_BYTES                                  */
    float h2[2 * WSPR_H2 + 1];
    union { struct { float re[512], im[512]; } a; struct { float v[WSPR_NU], e[WSPR_NU]; } c; } w;
    float S[2 * WSPR_KS + 1];                                   /* average spectrum of the pass                  */
    float twc[256], tws[256];
    float tc[4][16], ts[4][16];                                 /* tone phasors e^{-j 2 pi (k - 1.5) n / 16}     */
    struct wspr_cand cand[WSPR_MAXC];
    float floor, sig2, zg;                                      /* bin floor, sample noise, z gain               */
    uint8_t map[WSPR_NSYM];
    int16_t m0[WSPR_NSYM], m1[WSPR_NSYM];
    float pr[WSPR_NSYM][4];                                     /* tone powers of the best hypothesis            */
    float cr[WSPR_NSYM][4], ci[WSPR_NSYM][4];                   /* the correlations, phase-continuous reference  */
    float llr[WSPR_NSYM];                                       /* per symbol: ln P(data 1) / P(data 0)          */
    /* settings */
    float fmin, fmax;                                           /* search band, Hz from 1500                     */
    int fano_delta; long fano_cyc; float thr, llr_scale;
    int coh_iter, car_iter, passes, subtract; float snr_w, snr_cal, sub_sign;
    int8_t tries[4];                                            /* soft-bit methods in turn: W (coherent), 0 non-coherent, -1 end */
    int (*poll)(void);                                          /* called between candidates; 1 = abort         */
};

static void wspr_rx_init(struct wspr_rx *R, uint8_t *bb, int16_t *zbuf)
{
    R->bb = bb; R->z = zbuf;
    const float fc = 187.5f / 24000.0f;                         /* cutoff, cycles per sample at 24 kHz           */
    for (int k = 0; k < WSPR_FEL; k++) {
        float t = (float)k - (WSPR_FEL - 1) * 0.5f, s, c, s2, c2, sw = 0, cw;
        wspr__sc(fc * t, &s, &c);
        float sinc = t == 0 ? 2.0f * fc : s / (3.14159265f * t);
        wspr__sc((float)k / (WSPR_FEL - 1), &sw, &cw); wspr__sc(2.0f * (float)k / (WSPR_FEL - 1), &s2, &c2);
        R->h[k] = 3.0f * sinc * (0.42f - 0.5f * cw + 0.08f * c2);   /* Blackman; x 3 for the zero stuffing       */
    }
    const float f2 = 9.0f / WSPR_R1; float g = 0;
    for (int k = -WSPR_H2; k <= WSPR_H2; k++) {
        float s, c, sw, cw, s2, c2; wspr__sc(f2 * (float)k, &s, &c);
        float sinc = k == 0 ? 2.0f * f2 : s / (3.14159265f * (float)k);
        wspr__sc((float)(k + WSPR_H2) / (2 * WSPR_H2), &sw, &cw); wspr__sc(2.0f * (float)(k + WSPR_H2) / (2 * WSPR_H2), &s2, &c2);
        R->h2[k + WSPR_H2] = sinc * (0.42f - 0.5f * cw + 0.08f * c2); g += R->h2[k + WSPR_H2];
    }
    for (int k = 0; k <= 2 * WSPR_H2; k++) R->h2[k] /= g;       /* DC gain 1                                     */
    for (int k = 0; k < 256; k++) wspr__sc(-(float)k / 512.0f, &R->tws[k], &R->twc[k]);
    for (int k = 0; k < 4; k++) for (int n = 0; n < 16; n++) wspr__sc(-((float)k - 1.5f) * (float)n / 16.0f, &R->ts[k][n], &R->tc[k][n]);
    wspr_deint_map(R->map);
    R->fmin = -110.0f; R->fmax = 110.0f; R->fano_delta = 16; R->fano_cyc = 60000; R->thr = 0.08f; R->llr_scale = 1.0f; R->poll = 0;
    R->coh_iter = 2; R->car_iter = 1; R->passes = 2; R->subtract = 1; R->snr_w = 0.4f; R->snr_cal = 0.16f; R->sub_sign = 1.0f; R->tries[0] = 10; R->tries[1] = 0; R->tries[2] = -1; R->tries[3] = -1;
}
/* a new period: call at the even minute (sample 0 = second 0) */
static void wspr_rx_start(struct wspr_rx *R)
{
    R->nin = R->nout = 0;
    for (int i = 0; i < 512; i++) R->xr[i] = R->xi[i] = 0;
}
static void wspr__pack(uint8_t *d, const float *re, const float *im)
{
    float mx = 0;
    for (int i = 0; i < WSPR_BLK; i++) { float a = re[i] < 0 ? -re[i] : re[i], b = im[i] < 0 ? -im[i] : im[i]; if (a > mx) mx = a; if (b > mx) mx = b; }
    int e = 0; float s = 1.0f;
    while (mx > 31.0f * s && e < 100) { s *= 2.0f; e++; }
    while (mx <= 15.5f * s && e > -100) { s *= 0.5f; e--; }
    d[0] = (uint8_t)(e + 128); float inv = 1.0f / s; d++;
    for (int i = 0; i < WSPR_BLK; i += 2) {
        int q[4]; float v[4] = { re[i] * inv, im[i] * inv, re[i + 1] * inv, im[i + 1] * inv };
        for (int k = 0; k < 4; k++) { int x = (int)(v[k] + (v[k] < 0 ? -0.5f : 0.5f)); if (x > 31) x = 31; if (x < -31) x = -31; q[k] = x & 63; }
        uint32_t w = (uint32_t)q[0] | (uint32_t)q[1] << 6 | (uint32_t)q[2] << 12 | (uint32_t)q[3] << 18;
        d[0] = (uint8_t)w; d[1] = (uint8_t)(w >> 8); d[2] = (uint8_t)(w >> 16); d += 3;
    }
}
static void wspr__unpack(const struct wspr_rx *R, int blk, float *re, float *im)
{
    const uint8_t *d = R->bb + blk * 97;
    int e = (int)d[0] - 128; float s = 1.0f;
    for (; e > 0; e--) s *= 2.0f;
    for (; e < 0; e++) s *= 0.5f;
    d++;
    for (int i = 0; i < WSPR_BLK; i += 2, d += 3) {
        uint32_t w = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16;
        re[i] = (float)(((int)(w & 63u) ^ 32) - 32) * s; im[i] = (float)(((int)(w >> 6 & 63u) ^ 32) - 32) * s;
        re[i + 1] = (float)(((int)(w >> 12 & 63u) ^ 32) - 32) * s; im[i + 1] = (float)(((int)(w >> 18 & 63u) ^ 32) - 32) * s;
    }
}
/* mean quantisation noise per stored sample (complex variance, step^2 / 12 per part): the front end's packing, and
 * the repacking after a subtraction (rep = 1) */
static float wspr__qnoise(const struct wspr_rx *R, int rep)
{
    float q = 0;
    for (int b = 0; b < WSPR_NBLK; b++) {
        int e = (int)R->e0[b] - 128, e1 = (int)R->bb[b * 97] - 128; float s0 = 1, s1 = 1;
        for (; e > 0; e--) s0 *= 2.0f;
        for (; e < 0; e++) s0 *= 0.5f;
        for (; e1 > 0; e1--) s1 *= 2.0f;
        for (; e1 < 0; e1++) s1 *= 0.5f;
        q += (s0 * s0 + (rep ? s1 * s1 : 0.0f)) / 6.0f;
    }
    return q / (float)WSPR_NBLK;
}
/* receive audio (8 kHz s16); after 114 s the buffer is full and further samples are ignored */
static void wspr_rx_feed(struct wspr_rx *R, const int16_t *x, int n)
{
    static const float mc[16] = { 1, 0.38268343f, -0.70710678f, -0.92387953f, 0, 0.92387953f, 0.70710678f, -0.38268343f,
                                  -1, -0.38268343f, 0.70710678f, 0.92387953f, 0, -0.92387953f, -0.70710678f, 0.38268343f };
    for (int j = 0; j < n; j++) {
        if (R->nout >= WSPR_N1) return;
        uint32_t k = R->nin;                                     /* e^{-j 2 pi 1500 k / 8000} = e^{-j 2 pi 3 k / 16} */
        R->xr[k & 511u] = (float)x[j] * mc[k & 15u]; R->xi[k & 511u] = (float)x[j] * mc[(k + 12u) & 15u];
        R->nin = k + 1;
        for (;;) {
            uint32_t n64 = 64u * R->nout, J = n64 / 3u, r = n64 - 3u * J;
            if (J >= R->nin) break;
            float ar = 0, ai = 0; int lim = J < WSPR_FEP - 1 ? (int)J : WSPR_FEP - 1;
            const float *h = R->h + r;
            for (int i = 0; i <= lim; i++) { uint32_t q = (J - (uint32_t)i) & 511u; ar += h[3 * i] * R->xr[q]; ai += h[3 * i] * R->xi[q]; }
            int b = (int)(R->nout % WSPR_BLK);
            R->br[b] = ar; R->bi[b] = ai;
            if (b == WSPR_BLK - 1) { uint8_t *d = R->bb + (R->nout / WSPR_BLK) * 97; wspr__pack(d, R->br, R->bi); R->e0[R->nout / WSPR_BLK] = d[0]; }
            if (++R->nout >= WSPR_N1) return;
        }
    }
}
static int wspr_rx_full(const struct wspr_rx *R) { return R->nout >= WSPR_N1; }

static void wspr__fft512(float *re, float *im, const float *twc, const float *tws)
{
    for (int i = 1, j = 0; i < 512; i++) {
        int b = 256; for (; j & b; b >>= 1) j ^= b; j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= 512; len <<= 1) {
        int hl = len >> 1, st = 512 / len;
        for (int i = 0; i < 512; i += len)
            for (int k = 0; k < hl; k++) {
                float wr = twc[k * st], wi = tws[k * st]; int a = i + k, b = a + hl;
                float xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
            }
    }
}

/* (2) average spectrum, noise floor, candidates; returns the number of candidates */
static int wspr__search(struct wspr_rx *R)
{
    float *S = R->S, *re = R->w.a.re, *im = R->w.a.im;
    for (int k = 0; k <= 2 * WSPR_KS; k++) S[k] = 0;
    int nf = 0;
    for (int st = 0; st + 512 <= WSPR_N1; st += 256, nf++) {
        for (int b = 0; b < 8; b++) wspr__unpack(R, st / WSPR_BLK + b, re + b * WSPR_BLK, im + b * WSPR_BLK);
        for (int i = 0; i < 512; i++) { float w = 0.5f - 0.5f * (i < 256 ? R->twc[i] : -R->twc[i - 256]); re[i] *= w; im[i] *= w; }
        wspr__fft512(re, im, R->twc, R->tws);
        for (int k = -WSPR_KS; k <= WSPR_KS; k++) { int b = k & 511; S[k + WSPR_KS] += re[b] * re[b] + im[b] * im[b]; }
    }
    for (int k = 0; k <= 2 * WSPR_KS; k++) S[k] /= (float)nf;
    /* noise floor: 20th percentile of the band (signals cover at most a third), corrected to the mean of noise */
    float t[2 * WSPR_KB + 1]; int n = 0;
    for (int k = -WSPR_KB; k <= WSPR_KB; k++) {
        float v = S[k + WSPR_KS]; int i = n++;
        while (i > 0 && t[i - 1] > v) { t[i] = t[i - 1]; i--; }
        t[i] = v;
    }
    R->floor = t[n / 5] * 1.07f;
#ifdef WSPR_DEBUG
    WSPR_DEBUG("floor p5 %.0f p10 %.0f p20 %.0f p50 %.0f -> sig2 %.1f\n", t[n / 20] / 192.f, t[n / 10] / 192.f, t[n / 5] / 192.f, t[n / 2] / 192.f, R->floor / 192.f);
#endif
    if (R->floor <= 0) R->floor = 1e-6f;
    R->sig2 = R->floor / 192.0f;                                /* per-sample complex noise (Hann: sum w^2 = 192) */
    /* candidates: local maxima of the 4-tone sum */
    int nc = 0;
    float C[2 * WSPR_KB + 5];
    for (int k = -WSPR_KB - 2; k <= WSPR_KB + 2; k++) {
        int i = k + WSPR_KS;
        C[k + WSPR_KB + 2] = (S[i - 3] + S[i - 1] + S[i + 1] + S[i + 3]) / (4.0f * R->floor) - 1.0f;
    }
    for (int k = -WSPR_KB; k <= WSPR_KB; k++) {
        float *c = &C[k + WSPR_KB + 2], f = (float)k * (WSPR_R1 / 512.0f);
        if (f < R->fmin || f > R->fmax) continue;
        if (!(c[0] > R->thr && c[0] >= c[-1] && c[0] > c[1])) continue;
        float d = c[-1] - 2 * c[0] + c[1], o = d < 0 ? 0.5f * (c[-1] - c[1]) / d : 0;
        if (o > 0.5f) o = 0.5f;
        if (o < -0.5f) o = -0.5f;
        struct wspr_cand cd = { ((float)k + o) * (WSPR_R1 / 512.0f), c[0] };
        int i = nc < WSPR_MAXC ? nc++ : WSPR_MAXC;
        if (i == WSPR_MAXC) { if (cd.s <= R->cand[WSPR_MAXC - 1].s) continue; i = WSPR_MAXC - 1; }
        while (i > 0 && R->cand[i - 1].s < cd.s) { R->cand[i] = R->cand[i - 1]; i--; }
        R->cand[i] = cd;
    }
    return nc;
}

/* (3a) the candidate at f (Hz from 1500) mixed to 0 Hz and decimated to 23.4375 Hz, int16 I/Q in R->z */
static void wspr__zmake(struct wspr_rx *R, float f)
{
    float rr[256], ri[256];                                     /* mixed samples, ring by index & 255            */
    int have = 0;                                               /* samples 0 .. have - 1 are in the ring         */
    float ps, pc, ss, sc; wspr__sc(-f / WSPR_R1, &ss, &sc);     /* rotator step                                  */
    float qr = 1, qi = 0, br[WSPR_BLK], bi[WSPR_BLK];
    float h2s = 0; for (int k = 0; k <= 2 * WSPR_H2; k++) h2s += R->h2[k] * R->h2[k];
    R->zg = 128.0f / wspr__sqrt(R->sig2 * h2s * 0.5f);          /* noise: std 128 per component                  */
    (void)ps; (void)pc;
    for (int q = 0; q < WSPR_NZ; q++) {
        int c = q * WSPR_DECIM, need = c + WSPR_H2 + 1;
        if (need > WSPR_N1) need = WSPR_N1;
        while (have < need) {                                   /* next block, mixed                             */
            int b = have / WSPR_BLK;
            wspr__unpack(R, b, br, bi);
            for (int i = 0; i < WSPR_BLK; i++) {
                int m = have + i;
                rr[m & 255] = br[i] * qr - bi[i] * qi; ri[m & 255] = br[i] * qi + bi[i] * qr;
                float t = qr * sc - qi * ss; qi = qr * ss + qi * sc; qr = t;
            }
            float a = 1.5f - 0.5f * (qr * qr + qi * qi); qr *= a; qi *= a;   /* keep |rotator| = 1               */
            have += WSPR_BLK;
        }
        float ar = 0, ai = 0;
        int k0 = c - WSPR_H2 < 0 ? WSPR_H2 - c : 0, k1 = c + WSPR_H2 >= WSPR_N1 ? WSPR_N1 - 1 - c + WSPR_H2 : 2 * WSPR_H2;
        for (int k = k0; k <= k1; k++) { int m = (c + k - WSPR_H2) & 255; ar += R->h2[k] * rr[m]; ai += R->h2[k] * ri[m]; }
        ar *= R->zg; ai *= R->zg;
        R->z[2 * q] = (int16_t)(ar > 32767.f ? 32767 : ar < -32767.f ? -32767 : (int)ar);
        R->z[2 * q + 1] = (int16_t)(ai > 32767.f ? 32767 : ai < -32767.f ? -32767 : (int)ai);
    }
}

/* (3b) coarse search: start in quarter symbols, frequency offset and drift; best metric. For drift D the local
 * frequency of each quarter-symbol window is taken at its time, the signal middle assumed at DT = 0. */
static float wspr__coarse(struct wspr_rx *R, int *u_best, float *df_best, float *D_best)
{
    static const float DL[5] = { 0.0f, -2.0f, 2.0f, -4.0f, 4.0f };
    const float Ttx = 162.0f * 16.0f / WSPR_R2, tmid = 1.0f + WSPR_D1 + 0.5f * Ttx;   /* z time of the middle      */
    float best = -1e9f; *u_best = 0; *df_best = 0; *D_best = 0;
    float *v = R->w.c.v, *e = R->w.c.e;
    for (int di = 0; di < 5; di++) {
        float D = DL[di];
        for (int fi = -3; fi <= 3; fi++) {
            if (di && (fi == -3 || fi == 3)) continue;
            float df = 0.2f * (float)fi;
            for (int u = 0; u < WSPR_NU; u++) {
                float tu = (4.0f * (float)u + 8.0f) / WSPR_R2, fu = df + D * (tu - tmid) / Ttx, sr, cr;
                wspr__sc(-fu / WSPR_R2, &sr, &cr);
                float zr[16], zi[16], gr = 1, gi = 0; const int16_t *z = R->z + 8 * u;
                for (int n = 0; n < 16; n++) {
                    float a = (float)z[2 * n], b = (float)z[2 * n + 1];
                    zr[n] = a * gr - b * gi; zi[n] = a * gi + b * gr;
                    float t = gr * cr - gi * sr; gi = gr * sr + gi * cr; gr = t;
                }
                float P[4];
                for (int k = 0; k < 4; k++) {
                    float ar = 0, ai = 0;
                    for (int n = 0; n < 16; n++) { ar += zr[n] * R->tc[k][n] - zi[n] * R->ts[k][n]; ai += zr[n] * R->ts[k][n] + zi[n] * R->tc[k][n]; }
                    P[k] = ar * ar + ai * ai;
                }
                v[u] = P[1] + P[3] - P[0] - P[2]; e[u] = P[0] + P[1] + P[2] + P[3];
            }
            for (int u0 = WSPR_UMIN; u0 <= WSPR_UMAX; u0++) {
                float sv = 0, se = 0;
                for (int i = 0; i < WSPR_NSYM; i++) {
                    int u = u0 + 4 * i; if (u < 0 || u >= WSPR_NU) continue;
                    sv += wspr_sync(i) ? v[u] : -v[u]; se += e[u];
                }
                float m = se > 0 ? sv / se : 0;
                if (m > best) { best = m; *u_best = u0; *df_best = df; *D_best = D; }
            }
        }
    }
    return best;
}

/* (3c) per-symbol tone powers for start q0 (z samples), frequency offset df, drift D (Hz over the transmission);
 * returns the fit metric sum_i (max P of the sync parity - max P of the other parity) / sum_i all */
static float wspr__symp(struct wspr_rx *R, int q0, float df, float D)
{
    const float T = 16.0f / WSPR_R2, tm = 81.0f * T, k2 = D / (2.0f * 162.0f * T);
    float sm = 0, sa = 0;
    for (int i = 0; i < WSPR_NSYM; i++) {
        int n0 = q0 + 16 * i;
        float *P = R->pr[i];
        if (n0 < 0 || n0 + 16 > WSPR_NZ) { P[0] = P[1] = P[2] = P[3] = -1; continue; }
        float t0 = 16.0f * (float)i / WSPR_R2;                  /* time from the signal start                    */
        float ph = df * t0 + k2 * ((t0 - tm) * (t0 - tm) - tm * tm);   /* cycles                                 */
        float fm = df + D * ((t0 + 0.5f * T) - tm) / (162.0f * T);     /* Hz in the middle of the symbol        */
        float gr, gi, sr, si; wspr__sc(-ph, &gi, &gr); wspr__sc(-fm / WSPR_R2, &si, &sr);
        float zr[16], zi[16]; const int16_t *z = R->z + 2 * n0;
        for (int n = 0; n < 16; n++) {
            float a = (float)z[2 * n], b = (float)z[2 * n + 1];
            zr[n] = a * gr - b * gi; zi[n] = a * gi + b * gr;
            float t = gr * sr - gi * si; gi = gr * si + gi * sr; gr = t;
        }
        for (int k = 0; k < 4; k++) {
            float ar = 0, ai = 0;
            for (int n = 0; n < 16; n++) { ar += zr[n] * R->tc[k][n] - zi[n] * R->ts[k][n]; ai += zr[n] * R->ts[k][n] + zi[n] * R->tc[k][n]; }
            P[k] = ar * ar + ai * ai;
            if (i & 1) { ar = -ar; ai = -ai; }                   /* tones at half-integer offsets: pi per symbol  */
            R->cr[i][k] = ar; R->ci[i][k] = ai;
        }
        int s = wspr_sync(i);
        float a = P[s] > P[s + 2] ? P[s] : P[s + 2], b = P[1 - s] > P[3 - s] ? P[1 - s] : P[3 - s];
        sm += a - b; sa += P[0] + P[1] + P[2] + P[3];
    }
    return sa > 0 ? sm / sa : 0;
}

/* (3d) soft bits. Non-coherent: Rician likelihood ratio of the two tones the sync bit allows (g = Es / N0 per
 * symbol, estimated from the data). Coherent: the carrier phase is the same for every symbol of a phase-continuous
 * h = 1 signal, so it is estimated from a sliding window of 2 W + 1 symbols (decision-directed, iterated with soft
 * decisions) and the real parts of the two candidate correlations give a Gaussian likelihood ratio. */
static float wspr__gest(const struct wspr_rx *R, float nc)
{
    float g = 0; int ng = 0;
    for (int i = 0; i < WSPR_NSYM; i++) {
        if (R->pr[i][0] < 0) continue;
        int s = wspr_sync(i); g += (R->pr[i][s] + R->pr[i][s + 2]) / nc - 2.0f; ng++;
    }
    g = ng ? g / (float)ng : 0;
    return g < 0.3f ? 0.3f : g;
}
static void wspr__llr_nc(struct wspr_rx *R, float nc)
{
    float g = wspr__gest(R, nc);
    for (int i = 0; i < WSPR_NSYM; i++) {
        if (R->pr[i][0] < 0) { R->llr[i] = 0; continue; }
        int s = wspr_sync(i);
        float x0 = R->pr[i][s] / nc, x1 = R->pr[i][s + 2] / nc;
        R->llr[i] = wspr__lni0(2.0f * wspr__sqrt(g * x1)) - wspr__lni0(2.0f * wspr__sqrt(g * x0));
    }
}
static void wspr__llr_coh(struct wspr_rx *R, float nc, int W, int iters)
{
    float A = wspr__sqrt(wspr__gest(R, nc) * nc), ur[WSPR_NSYM], ui[WSPR_NSYM], pw[WSPR_NSYM];
    float tr[4] = { 1, 1, 1, 1 }, ti[4] = { 0, 0, 0, 0 };      /* per-tone phase correction e^{-j theta_k}      */
    for (int i = 0; i < WSPR_NSYM; i++) {                       /* first: hard decisions                         */
        if (R->pr[i][0] < 0) { ur[i] = ui[i] = 0; pw[i] = 0.5f; continue; }
        int s = wspr_sync(i), k = R->pr[i][s + 2] > R->pr[i][s] ? s + 2 : s;
        ur[i] = R->cr[i][k]; ui[i] = R->ci[i][k]; pw[i] = k == s ? 0.0f : 1.0f;
    }
    for (int it = 0; it <= iters; it++) {
        float sr = 0, si = 0, er[WSPR_NSYM], ei[WSPR_NSYM];
        for (int j = 0; j < W && j < WSPR_NSYM; j++) { sr += ur[j]; si += ui[j]; }
        for (int i = 0; i < WSPR_NSYM; i++) {                   /* carrier phase: window i - W .. i + W          */
            if (i + W < WSPR_NSYM) { sr += ur[i + W]; si += ui[i + W]; }
            if (i - W - 1 >= 0) { sr -= ur[i - W - 1]; si -= ui[i - W - 1]; }
            float m = wspr__sqrt(sr * sr + si * si);
            er[i] = m > 0 ? sr / m : 1; ei[i] = m > 0 ? -si / m : 0;   /* e^{-j phase}                           */
        }
        float ar[4] = { 0, 0, 0, 0 }, ai[4] = { 0, 0, 0, 0 };    /* per-tone residual phase (timing offset)       */
        for (int i = 0; i < WSPR_NSYM; i++) {
            if (R->pr[i][0] < 0) continue;
            int s = wspr_sync(i);
            for (int b = 0; b < 2; b++) {
                int k = s + 2 * b; float w = b ? pw[i] : 1.0f - pw[i];
                float xr = R->cr[i][k] * er[i] - R->ci[i][k] * ei[i], xi = R->cr[i][k] * ei[i] + R->ci[i][k] * er[i];
                ar[k] += w * xr; ai[k] += w * xi;
            }
        }
        for (int k = 0; k < 4; k++) { float m = wspr__sqrt(ar[k] * ar[k] + ai[k] * ai[k]); if (m > 0) { tr[k] = ar[k] / m; ti[k] = -ai[k] / m; } }
        for (int i = 0; i < WSPR_NSYM; i++) {
            if (R->pr[i][0] < 0) { R->llr[i] = 0; continue; }
            int s = wspr_sync(i), s2 = s + 2;
            float c0r = R->cr[i][s] * tr[s] - R->ci[i][s] * ti[s], c0i = R->cr[i][s] * ti[s] + R->ci[i][s] * tr[s];
            float c1r = R->cr[i][s2] * tr[s2] - R->ci[i][s2] * ti[s2], c1i = R->cr[i][s2] * ti[s2] + R->ci[i][s2] * tr[s2];
            float y0 = c0r * er[i] - c0i * ei[i], y1 = c1r * er[i] - c1i * ei[i];
            float L = 2.0f * A * (y1 - y0) / nc;
            if (L > 40) L = 40;
            if (L < -40) L = -40;
            R->llr[i] = L;
            float p1 = 1.0f / (1.0f + wspr__exp(-L)), p0 = 1.0f - p1;   /* soft decisions for the next round        */
            pw[i] = p1;
            ur[i] = p1 * c1r + p0 * c0r; ui[i] = p1 * c1i + p0 * c0i;
        }
    }
}
/* (3e) carrier refinement: the stronger allowed tone of each symbol is a sample of the carrier (decision-directed);
 * for a few drift corrections the dechirped sequence is Fourier-transformed (512 points at the symbol rate) and the
 * peak gives the residual frequency. Updates df and D; returns the coherent peak (per symbol, normalised). */
static float wspr__carrier(struct wspr_rx *R, float *df, float *D, float nc)
{
    const float T = 16.0f / WSPR_R2, Ttx = 162.0f * T, tm = 81.0f * T;
    float *re = R->w.a.re, *im = R->w.a.im, best = -1, bf = 0, bD = 0;
    for (int dk = -3; dk <= 3; dk++) {
        float dD = 0.25f * (float)dk, k2 = dD / (2.0f * Ttx);
        for (int i = 0; i < 512; i++) re[i] = im[i] = 0;
        for (int i = 0; i < WSPR_NSYM; i++) {
            if (R->pr[i][0] < 0) continue;
            int s = wspr_sync(i), k = R->pr[i][s + 2] > R->pr[i][s] ? s + 2 : s;
            float t = (float)i * T + 0.5f * T - tm, c, sn; wspr__sc(-k2 * t * t, &sn, &c);
            re[i] = R->cr[i][k] * c - R->ci[i][k] * sn; im[i] = R->cr[i][k] * sn + R->ci[i][k] * c;
        }
        wspr__fft512(re, im, R->twc, R->tws);
        int kb = 0; float pb = -1;
        for (int k = 0; k < 512; k++) { float p = re[k] * re[k] + im[k] * im[k]; if (p > pb) { pb = p; kb = k; } }
        if (pb > best) {
            int a = (kb + 511) & 511, b = (kb + 1) & 511;
            float pa = re[a] * re[a] + im[a] * im[a], pc = re[b] * re[b] + im[b] * im[b];
            float d = pa - 2 * pb + pc, o = d < 0 ? 0.5f * (pa - pc) / d : 0;
            float kk = (float)(kb >= 256 ? kb - 512 : kb) + o;
            best = pb; bf = kk * (WSPR_DF / 512.0f); bD = dD;
        }
    }
    *df += bf; *D += bD;
    return best / ((float)WSPR_NSYM * (float)WSPR_NSYM * nc);
}

static int wspr__fano_llr(struct wspr_rx *R, float scale, uint8_t data[7], int32_t *met, long *cyc)
{
    for (int p = 0; p < WSPR_NSYM; p++) {
        float L = R->llr[R->map[p]] * scale;
        if (L > 30) L = 30;
        if (L < -30) L = -30;
        float e = wspr__exp(-L), p1 = 1.0f / (1.0f + e), p0 = 1.0f - p1;   /* P(bit 1), P(bit 0)              */
        if (p1 < 0.001f) p1 = 0.001f;
        if (p0 < 0.001f) p0 = 0.001f;
        R->m1[p] = (int16_t)(8.0f * (1.4426950f * wspr__ln(2.0f * p1) - 0.5f) + (p1 > 0.5f ? 0.5f : -0.5f));
        R->m0[p] = (int16_t)(8.0f * (1.4426950f * wspr__ln(2.0f * p0) - 0.5f) + (p0 > 0.5f ? 0.5f : -0.5f));
    }
    return wspr_fano(R->m0, R->m1, R->fano_delta, R->fano_cyc, data, met, cyc);
}

/* (3f) a decoded signal's model for the subtraction: tones, amplitude, per-tone phases (they also absorb the timing
 * offset), and the carrier phase as a quadratic in the symbol number fitted to the phase smoothed over +-8 symbols. */
static void wspr__model(struct wspr_rx *R, struct wspr_dec *d, float f, int q0, float df, float D, const uint8_t *tn, float amp)
{
    float tr[4] = { 0, 0, 0, 0 }, ti[4] = { 0, 0, 0, 0 }, vr[WSPR_NSYM], vi[WSPR_NSYM], ph[WSPR_NSYM], w[WSPR_NSYM];
    for (int i = 0; i < WSPR_NSYM; i++) if (R->pr[i][0] >= 0) { int k = tn[i]; tr[k] += R->cr[i][k]; ti[k] += R->ci[i][k]; }
    for (int k = 0; k < 4; k++) { float m = wspr__sqrt(tr[k] * tr[k] + ti[k] * ti[k]); if (m > 0) { tr[k] /= m; ti[k] /= m; } else { tr[k] = 1; ti[k] = 0; } }
    for (int i = 0; i < WSPR_NSYM; i++) {
        int k = tn[i]; float a = R->pr[i][0] < 0 ? 0 : R->cr[i][k], b = R->pr[i][0] < 0 ? 0 : R->ci[i][k];
        vr[i] = a * tr[k] + b * ti[k]; vi[i] = b * tr[k] - a * ti[k];
    }
    float prev = 0;                                             /* smoothed carrier phase (cycles), unwrapped   */
    for (int i = 0; i < WSPR_NSYM; i++) {
        float sr = 0, si = 0;
        for (int j = i - 8; j <= i + 8; j++) if (j >= 0 && j < WSPR_NSYM) { sr += vr[j]; si += vi[j]; }
        float m = sr * sr + si * si, p = 0;
        if (m > 0) {                                            /* atan2 / (2 pi) by halving the angle           */
            float x = sr, y = si, r = wspr__sqrt(m), q;
            x = r + x; if (x < 1e-12f * r) { p = 0.5f; } else { q = y / x; float a = q < 0 ? -q : q, t;
                t = a <= 1 ? a / (1 + 0.28086f * a * a) : 1.5707963f - a / (a * a + 0.28086f);   /* atan, ~0.005 rad */
                p = (q < 0 ? -t : t) / 3.14159265f; }
        }
        while (p - prev > 0.5f) p -= 1.0f;
        while (p - prev < -0.5f) p += 1.0f;
        ph[i] = prev = p; w[i] = m;
    }
    double S0 = 0, S1 = 0, S2 = 0, S3 = 0, S4 = 0, Y0 = 0, Y1 = 0, Y2 = 0;   /* weighted quadratic fit (centred) */
    for (int i = 0; i < WSPR_NSYM; i++) {
        double x = (i - 80.5) / 81.0, ww = w[i] > 0 ? 1.0 : 0.0;
        S0 += ww; S1 += ww * x; S2 += ww * x * x; S3 += ww * x * x * x; S4 += ww * x * x * x * x;
        Y0 += ww * ph[i]; Y1 += ww * ph[i] * x; Y2 += ww * ph[i] * x * x;
    }
    double det = S0 * (S2 * S4 - S3 * S3) - S1 * (S1 * S4 - S3 * S2) + S2 * (S1 * S3 - S2 * S2);
    float c0 = 0, c1 = 0, c2 = 0;
    if (det > 1e-9 || det < -1e-9) {
        c0 = (float)((Y0 * (S2 * S4 - S3 * S3) - S1 * (Y1 * S4 - S3 * Y2) + S2 * (Y1 * S3 - S2 * Y2)) / det);
        c1 = (float)((S0 * (Y1 * S4 - Y2 * S3) - Y0 * (S1 * S4 - S3 * S2) + S2 * (S1 * Y2 - Y1 * S2)) / det);
        c2 = (float)((S0 * (S2 * Y2 - S3 * Y1) - S1 * (S1 * Y2 - S3 * Y0) + Y0 * (S1 * S3 - S2 * S2)) / det);
    }
    struct wspr_model *M = &d->mod;
    M->f = f; M->df = df; M->D = D; M->q0 = (int16_t)q0; M->A = amp / (16.0f * R->zg);
    for (int k = 0; k < 4; k++) { M->tr[k] = tr[k]; M->ti[k] = ti[k]; }
    M->p0 = c0; M->p1 = c1; M->p2 = c2;
    for (int i = 0; i < 41; i++) M->tn[i] = 0;
    for (int i = 0; i < WSPR_NSYM; i++) M->tn[i >> 2] |= (uint8_t)(tn[i] << (2 * (i & 3)));
}
/* subtract the models of decodes a .. b - 1 from the stored baseband: block by block, one repack per block */
static void wspr__subtract(struct wspr_rx *R, const struct wspr_dec *d, int a, int b)
{
    const float T = 16.0f / WSPR_R2, tm = 81.0f * T;
    float br[WSPR_BLK], bi[WSPR_BLK];
    for (int blk = 0; blk < WSPR_NBLK; blk++) {
        int mb = blk * WSPR_BLK, me = mb + WSPR_BLK, touched = 0;
        for (int j = a; j < b; j++) {
            const struct wspr_model *M = &d[j].mod;
            int first = 16 * M->q0 - 8;                         /* symbol i: samples first + 256 i .. + 255      */
            if (me <= first || mb >= first + 256 * WSPR_NSYM) continue;
            if (!touched) { wspr__unpack(R, blk, br, bi); touched = 1; }
            const float k2 = M->D / (2.0f * 162.0f * T);
            for (int m = mb; m < me; ) {
                int i = (m - first) >> 8; if (m < first) { m = first; continue; }
                if (i >= WSPR_NSYM) break;
                int m0 = first + 256 * i, mend = m0 + 256 < me ? m0 + 256 : me;
                int k = M->tn[i >> 2] >> (2 * (i & 3)) & 3, n0 = M->q0 + 16 * i;
                float x = ((float)i - 80.5f) / 81.0f, cp = M->p0 + x * (M->p1 + x * M->p2);   /* carrier, cycles */
                float t0 = 16.0f * (float)i / WSPR_R2, phm = M->df * t0 + k2 * ((t0 - tm) * (t0 - tm) - tm * tm);
                float fm = M->df + M->D * ((t0 + 0.5f * T) - tm) / (162.0f * T);
                float wst = fm / (16.0f * WSPR_R2) + ((float)k - 1.5f) / 256.0f + M->f / WSPR_R1;   /* cycles per sample */
                /* cycles at m: carrier + tone phase + model phase + mix; (q - n0) = (m - 16 n0) / 16 */
                float c = cp + phm + (fm / WSPR_R2 + ((float)k - 1.5f) / 16.0f) * ((float)(m - 16 * n0) / 16.0f)
                          + M->f / WSPR_R1 * (float)m + ((i & 1) ? 0.5f : 0.0f);
                float gs, gc, ss, sc; wspr__sc(c - wspr__fl(c), &gs, &gc); wspr__sc(wst, &ss, &sc);
                float ar = M->A * M->tr[k], ai = M->A * M->ti[k];
                float xr = ar * gc - ai * gs, xi = ar * gs + ai * gc;
                for (; m < mend; m++) {
                    br[m - mb] -= xr; bi[m - mb] -= xi;
                    float t = xr * sc - xi * ss; xi = xr * ss + xi * sc; xr = t;
                }
                (void)n0;
            }
        }
        if (touched) wspr__pack(R->bb + blk * 97, br, bi);
    }
}

/* (4) one candidate at f: sync, soft bits, Fano, checks; appends to out. 1 = decoded */
static int wspr__one(struct wspr_rx *R, float f, struct wspr_calls *T, struct wspr_dec *out, int *no, int maxo)
{
    wspr__zmake(R, f);
    int u0; float df, D;
    wspr__coarse(R, &u0, &df, &D);
    int q0 = 4 * u0; float best = wspr__symp(R, q0, df, D);
    for (int pass = 0; pass < 2; pass++) {
        float dstep = pass ? 0.25f : 0.5f, fstep = pass ? 0.025f : 0.05f; int dn = pass ? 2 : 4;
        float D0 = D;
        for (int k = -dn; k <= dn; k++) { float d = D0 + dstep * (float)k, m; if (k && (m = wspr__symp(R, q0, df, d)) > best) { best = m; D = d; } }
        float f0 = df;
        for (int k = -3; k <= 3; k++) { float x = f0 + fstep * (float)k, m; if (k && (m = wspr__symp(R, q0, x, D)) > best) { best = m; df = x; } }
        int qq = q0;
        for (int k = -3; k <= 3; k++) { int m0 = qq + k; float m; if (k && (m = wspr__symp(R, m0, df, D)) > best) { best = m; q0 = m0; } }
    }
    float ncor = R->sig2 * R->zg * R->zg;                       /* noise per correlator in z units^2             */
    wspr__symp(R, q0, df, D);
    for (int r = 0; r < R->car_iter; r++) { wspr__carrier(R, &df, &D, ncor); wspr__symp(R, q0, df, D); }
    uint8_t data[7]; int32_t met = 0; long cyc = 0;
    int fr = -1, how = 0;
    for (int a = 0; a < 4 && fr; a++) {
        const int mode = R->tries[a];
        if (mode < 0) break;
        if (mode == 0) wspr__llr_nc(R, ncor); else wspr__llr_coh(R, ncor, mode, R->coh_iter);
        fr = wspr__fano_llr(R, R->llr_scale, data, &met, &cyc); how = mode;
    }
#ifdef WSPR_DEBUG
    WSPR_DEBUG("cand %7.2f dt %6.3f f %8.3f D %5.2f m %.3f | fano %d cyc %ld how %d\n", 1500 + f,
               ((float)q0 - 0.5f) / WSPR_R2 - WSPR_D1 - 1.0f, 1500 + f + df, D, best, fr, cyc, how);
#endif
    (void)how;
    if (fr != 0 || *no >= maxo) return 0;
    struct wspr_dec *d = &out[*no];
#ifdef WSPR_ALT_UNPACK                                          /* the app reads other formats first (WSPR's     */
    if (!WSPR_ALT_UNPACK(data, &d->m) && !wspr_unpack(data, T, &d->m)) return 0;   /* own MarsChat: marschat.h) */
#else
    if (!wspr_unpack(data, T, &d->m)) return 0;
#endif
    uint8_t tn[WSPR_NSYM]; wspr_encode_tones(data, tn);         /* checks: the decoded tones must fit the signal */
    float es = 0; int n = 0;
    float sr[4] = { 0, 0, 0, 0 }, si[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < WSPR_NSYM; i++) {
        const float *P = R->pr[i]; if (P[0] < 0) continue;
        es += P[tn[i]] / ncor - 1.0f; n++;
        int k = tn[i]; sr[k] += R->cr[i][k]; si[k] += R->ci[i][k];
    }
    es = n ? es / (float)n : 0;
    if (n < 100 || es <= 0.05f) return 0;
    /* coherent correlator amplitude (z units): each symbol against the carrier phase of its neighbours
     * (+-8 symbols, itself left out, so noise adds no bias), tone phases corrected */
    float amp = 0;
    {   float tr[4], ti[4], vr[WSPR_NSYM], vi[WSPR_NSYM];
        for (int k = 0; k < 4; k++) { float m = wspr__sqrt(sr[k] * sr[k] + si[k] * si[k]); tr[k] = m > 0 ? sr[k] / m : 1; ti[k] = m > 0 ? si[k] / m : 0; }
        for (int i = 0; i < WSPR_NSYM; i++) {
            int k = tn[i]; float a = R->pr[i][0] < 0 ? 0 : R->cr[i][k], b = R->pr[i][0] < 0 ? 0 : R->ci[i][k];
            vr[i] = a * tr[k] + b * ti[k]; vi[i] = b * tr[k] - a * ti[k];
        }
        for (int i = 0; i < WSPR_NSYM; i++) {
            if (R->pr[i][0] < 0) continue;
            float wr = 0, wi = 0;
            for (int j = i - 8; j <= i + 8; j++) if (j != i && j >= 0 && j < WSPR_NSYM) { wr += vr[j]; wi += vi[j]; }
            float m = wspr__sqrt(wr * wr + wi * wi);
            if (m > 0) amp += (vr[i] * wr + vi[i] * wi) / m;
        }
        amp /= (float)n;
        if (amp <= 0) return 0;
    }
    d->es = amp * amp / (R->zg * R->zg);                        /* signal per correlator, stored units           */
    {   float fc = f + df, sp = 0; int kc = (int)wspr__fl(fc / (WSPR_R1 / 512.0f) + 0.5f), nb = 0;
        for (int k = kc - 5; k <= kc + 5; k++) if (k >= -WSPR_KS && k <= WSPR_KS) { sp += R->S[k + WSPR_KS]; nb++; }
        d->sp = sp; d->nb = nb; }
    d->dt = ((float)q0 - 0.5f) / WSPR_R2 - WSPR_D1 - 1.0f;
    d->freq = 1500.0f + f + df; d->drift = D;
    d->metric = met; d->cycles = (int32_t)cyc;
    for (int k = 0; k < *no; k++) {                             /* the same message at the same place: once      */
        const char *a = out[k].m.msg, *b = d->m.msg; while (*a && *a == *b) { a++; b++; }
        if (*a == *b && out[k].freq - d->freq < 3.0f && d->freq - out[k].freq < 3.0f) return 0;
    }
    if (R->subtract) wspr__model(R, d, f, q0, df, D, tn, amp);
    (*no)++;
    return 1;
}

/* (5) decode the stored period. T: heard calls (type 3), out: up to maxo decodes. Returns the number. */
static int wspr_rx_decode(struct wspr_rx *R, struct wspr_calls *T, struct wspr_dec *out, int maxo)
{
    int no = 0;
    for (int pass = 0; pass < R->passes; pass++) {
        int nc = wspr__search(R), n0 = no;
        for (int ci = 0; ci < nc && no < maxo; ci++) {
            if (R->poll && R->poll()) return no;
            float f = R->cand[ci].f; int dup = 0;
            for (int k = 0; k < no; k++) if (out[k].freq - 1500.0f - f < 1.5f && f - (out[k].freq - 1500.0f) < 1.5f) dup = 1;
            if (!dup) wspr__one(R, f, T, out, &no, maxo);
        }
        if (R->subtract && no > n0) wspr__subtract(R, out, n0, no);
        if (no == n0) break;
    }
    if (R->subtract && no) wspr__search(R);                     /* the residual: noise floor without the signals */
    float qn = wspr__qnoise(R, R->subtract && no), n0 = R->sig2 - qn;              /* the receiver's noise without the storage's    */
    if (n0 < 0.5f * R->sig2) n0 = 0.5f * R->sig2;
    for (int k = 0; k < no; k++) {                              /* SNR: coherent and spectral estimates, averaged */
        struct wspr_dec *d = &out[k];
        float coh = wspr__db(d->es / n0) - 32.32f;
        float sp = (d->sp - (float)d->nb * 192.0f * R->sig2) / (192.0f * n0); if (sp < 1e-4f) sp = 1e-4f;
        float spd = wspr__db(sp) - 35.33f + 0.13f;
        d->snr_coh = coh; d->snr_sp = spd;
        d->snr = R->snr_w * coh + (1.0f - R->snr_w) * spd + R->snr_cal;
    }
    /* type 3 decodes whose call became known in this period: once more with the call */
    for (int k = 0, n0 = no; k < n0 && no < maxo; k++) {
        const struct wspr_msg *m = &out[k].m;
        if (m->type != 3 || m->call[0]) continue;
        const char *cs = wspr_calls_find(T, m->hash); if (!cs) continue;
        out[no] = out[k]; struct wspr_msg *o = &out[no].m;
        char *q = o->msg; *q++ = '<'; q = wspr__ps(q, cs); *q++ = '>'; *q++ = ' '; q = wspr__ps(q, o->grid); *q++ = ' '; wspr__pi(q, o->dbm, 2);
        wspr__ps(o->call, cs); no++;
    }
    return no;
}
#endif
