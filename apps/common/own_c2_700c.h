/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: D. Rowe, "Codec 2 Algorithm Description" (codec2/doc/codec2.pdf, rev. ff00a6e, Feb 2025):
 * s. 3.8 "Codec 2 700C" (rate K resampling on K = 20 mel-spaced points, eq. 41-46; mean removal and two-stage VQ
 * with an m-best search of 5 survivors, eq. 48; post filter p = G + Pgain (d + r) - r, R_k = 20 log10(f_k / 300),
 * eq. 50; minimum-phase synthesis phases from the magnitudes by cepstral techniques), s. 3.2 (analysis window and
 * DFT: own_c2enc.h), s. 3.4 (NLP pitch: square law, DC notch, 48-tap low-pass, decimation by 5, 512 DFT,
 * sub-multiple search with backward tracking, refinement by eq. 17), s. 3.5 (MBE voicing eq. 18-25), s. 3.3 / 3.6 (sinusoidal synthesis, excitation phase eq. 30-31; harmonics
 * below the background level measured in unvoiced frames get random phases); minimum
 * phase from the real cepstrum: Oppenheim & Schafer, "Discrete-Time Signal Processing", the cepstrum chapter.
 * Measured, not read (docs/rewrite/fdv700/JOURNAL.md, tests/golden/freedv700/codec700c): the 28-bit frame (stage 1
 * 9 bits, stage 2 9 bits, energy 4 bits, pitch 6 bits, natural binary MSB first); energy levels 10 + 2.5 e dB;
 * pitch F0 = 50 * 8^(w / 64) Hz, w = 0 unvoiced (80 Hz in the decoder); the mel end points rounded to 283 / 2072
 * mel; Pgain 1.5 with the power sum of the pre-emphasised vector kept; rate K -> rate L by 3-point Lagrange
 * interpolation over [0 Hz: 0 dB, f_k, 4000 Hz: 0 dB]; the phase spectrum from a 128-point cepstrum of the rate L
 * magnitudes (same 3-point interpolation, extrapolated); the subframe interpolation and voicing transitions; the
 * output level; the split of the two VQ stages for the encoder search (stage 2 zero mean). Encoder analysis
 * (fitted to the reference's per-subframe Wo / voicing dump and the 26 encoder probes, build journal B8): the NLP
 * works on a streaming buffer of the newest 320 samples with the decimated block windowed by a Hann j / (D - 1);
 * its coarse F0 is the peak bin (3.125 Hz grid, no interpolation); sub-multiples look for a local maximum within
 * +-20 %; the refinement searches the pitch period P0 +-5 samples in steps of 1, then +-1 in steps of 0.25; the
 * voicing SNR is total band energy over total fit error (not the sum of band ratios), and the post rules use the
 * energy below 1 kHz against the energy above 2 kHz (+-10 dB).
 *
 * Codec 2 700C decoder and encoder. Header-only, freestanding: no libc, no malloc, float. The two VQ tables are not
 * in this file: they are measured data (FDV700C.BIN on the card, tools/mkfdv700c.py) given to init as int16 dB x 256:
 * vq[0 .. 10239] = stage 1 (512 x 20, the decoded shape for (n1, n2 = 0) minus 10 dB), vq[10240 ..] = stage 2
 * (512 x 20, the decoded shape for (0, n2) minus that for (0, 0)).
 *   struct c700dec d; c700_dec_init(&d, vq);   c700_dec_frame(&d, bits4, pcm320);
 *   struct c700enc e; c700_enc_init(&e, vq);   c700_enc_frame(&e, pcm320, bits4);   bits MSB first, 28 of 32 used
 */
#ifndef OWN_C2_700C_H
#define OWN_C2_700C_H
#include <stdint.h>
#include "own_c2dsp.h"
#include "own_c2dec.h"
#include "own_c2enc.h"

#define C7_K     20                      /* rate K vector length                                                 */
#define C7_NVQ   512                     /* entries per VQ stage                                                 */
#define C7_VQN   (2 * C7_NVQ * C7_K)     /* int16 values in the VQ data                                          */
#define C7_VQS   (1.0f / 256.0f)         /* dB per int16 step                                                    */
#define C7_N     80                      /* samples per 10 ms subframe                                           */
#define C7_NPH   128                     /* phase cepstrum size                                                  */
#define C7_LMAX  80
#define C7E_QN   (C2E_NLPM + C2E_NLPT + 80)   /* NLP: newest 320 notched squares + low-pass history                  */
#define C7E_THR  0.3f                    /* NLP sub-multiple threshold (share of the global maximum)              */
#define C7E_THRP 0.15f                   /* the same within 20 % of the previous F0 (backward tracking)           */
#define C7E_SWR  0.2f                    /* NLP sub-multiple: local maximum searched within +-20 % (measured, B8)  */
#define C7E_VSNR 6.0f                    /* voicing: harmonic fit SNR to 1 kHz, dB (Rowe eq. 25)                   */
#define C7E_VTILT 10.0f                  /* voicing post rules: energy < 1 kHz vs > 2 kHz, dB (measured, B8)      */
#ifndef C7_GAIN
#define C7_GAIN  1.5f                    /* output scale (measured: level of the reference decode)               */
#endif
#ifndef C7_BGT
#define C7_BGT   6.0f                    /* phase randomisation: harmonics weaker than background + 6 dB (own fit) */
#endif
#ifndef C7_BGA
#define C7_BGA   0.1f                    /* background average weight per unvoiced subframe                      */
#endif
#ifndef C7_PGAIN
#define C7_PGAIN 1.5f
#endif
#define C7_WOUV  (OC_2PI * 80.0f / 8000.0f)   /* unvoiced subframes                                             */
#define C7_PI_L  3.1415925f              /* L = floor(pi / Wo) with pi rounded down: 80 Hz gives L = 49 (measured)    */
#ifndef C7E_EOFF
#define C7E_EOFF 0.0f                    /* encoder: harmonic power (dB) -> the reference's rate K scale         */
#endif

/* rate K sample frequencies (Hz): evenly spaced on mel(f) = 2595 log10(1 + f / 700) from 283 to 2072 mel */
static float c7_fk(int k) { return 700.0f * (oc_pow10((283.0f + (float)k * (2072.0f - 283.0f) / 19.0f) / 2595.0f) - 1.0f); }
static inline float c7_e(int e) { return 10.0f + 2.5f * (float)e; }
static inline float c7_wo(int w) { return OC_2PI * 50.0f * oc_exp((float)w * (2.07944154f / 64.0f)) / 8000.0f; }   /* 8^(w/64) */

/* 3-point Lagrange interpolation of (x[i], y[i]), i = 0..n-1 (x rising), at t: the points j, j+1, j+2 with
 * x[j] <= t < x[j+1], j clamped to 0..n-3 (so outside the range it extrapolates) */
static float c7__lag3(const float *x, const float *y, int n, float t, int *j)
{
    while (*j < n - 3 && x[*j + 1] <= t) (*j)++;
    int a = *j;
    float x0 = x[a], x1 = x[a + 1], x2 = x[a + 2];
    return y[a] * (t - x1) * (t - x2) / ((x0 - x1) * (x0 - x2)) + y[a + 1] * (t - x0) * (t - x2) / ((x1 - x0) * (x1 - x2))
         + y[a + 2] * (t - x0) * (t - x1) / ((x2 - x0) * (x2 - x1));
}

struct c7_model { float wo; int L, v; float K[C7_K]; float A[C7_LMAX]; float ph[C7_LMAX]; };   /* one subframe */

struct c700dec {
    const int16_t *vq;
    float fk[C7_K + 2], pe[C7_K];        /* 0, f_k, 4000 Hz; pre-emphasis R_k                                    */
    float prevK[C7_K], prevwo; int prevv;
    float phi1, olap[C7_N];
    float bg;                            /* background level (dB): average harmonic power of unvoiced subframes */
    uint32_t seed;
    float cs[C7_NPH];                    /* cos(2 pi i / 128)                                                    */
    float re[C2_NDFT], im[C2_NDFT];
    struct c7_model m;                   /* the last subframe's model (tests)                                    */
};

static void c700_dec_init(struct c700dec *d, const int16_t *vq)
{
    uint8_t *p = (uint8_t *)d; for (unsigned i = 0; i < sizeof *d; i++) p[i] = 0;
    d->vq = vq; d->seed = 1; d->prevwo = C7_WOUV;
    d->fk[0] = 0; d->fk[C7_K + 1] = 4000.0f;
    for (int k = 0; k < C7_K; k++) { d->fk[k + 1] = c7_fk(k); d->pe[k] = 20.0f * oc_log10(d->fk[k + 1] / 300.0f); }
    for (int i = 0; i < C7_NPH; i++) d->cs[i] = oc_cos(OC_2PI * (float)i / (float)C7_NPH);
}

/* the decoded rate K vector (dB) of a frame, post filter included */
static void c7__vector(const struct c700dec *d, int n1, int n2, int e, float *v)
{
    const int16_t *a = d->vq + n1 * C7_K, *b = d->vq + C7_NVQ * C7_K + n2 * C7_K;
    float x[C7_K], s0 = 0, s1 = 0;
    for (int k = 0; k < C7_K; k++) {
        x[k] = (float)(a[k] + b[k]) * C7_VQS + d->pe[k];     /* mean-removed shape, pre-emphasised               */
        s0 += oc_pow10(0.1f * x[k]); s1 += oc_pow10(0.1f * C7_PGAIN * x[k]);
    }
    float G = 10.0f * oc_log10(s0 / s1);
    for (int k = 0; k < C7_K; k++) v[k] = C7_PGAIN * x[k] + G - d->pe[k] + c7_e(e);
}

/* minimum phase of the rate L magnitudes at the harmonics: log magnitude on 65 bins (3-point interpolation over the
 * harmonics), real cepstrum, folded; phase(k) = -sum_{n=1}^{63} 2 c(n) sin(2 pi k n / 128) */
static void c7__phase(struct c700dec *d, struct c7_model *m)
{
    float f[C7_LMAX], lm[C7_NPH / 2 + 1], c[C7_NPH / 2];
    for (int i = 0; i < m->L; i++) f[i] = (float)(i + 1) * m->wo * (4000.0f / OC_PI);
    int j = 0;
    for (int k = 0; k <= C7_NPH / 2; k++) lm[k] = c7__lag3(f, d->re, m->L, (float)k * (8000.0f / C7_NPH), &j) * (2.30258509f / 20.0f);
    for (int n = 1; n < C7_NPH / 2; n++) {
        float s = lm[0] + ((n & 1) ? -lm[C7_NPH / 2] : lm[C7_NPH / 2]);
        for (int k = 1; k < C7_NPH / 2; k++) s += 2.0f * lm[k] * d->cs[(k * n) & (C7_NPH - 1)];
        c[n] = 2.0f * s / (float)C7_NPH;
    }
    for (int i = 0; i < m->L; i++) {
        int k = (int)((float)(i + 1) * m->wo * ((float)C7_NPH / OC_2PI) + 0.5f); if (k > C7_NPH / 2) k = C7_NPH / 2;
        float s = 0;
        for (int n = 1; n < C7_NPH / 2; n++) s += c[n] * d->cs[(k * n + 3 * C7_NPH / 4) & (C7_NPH - 1)];   /* sin = cos(x - pi/2) */
        m->ph[i] = -s;
    }
}

/* one 10 ms subframe from its model -> 80 samples (sinusoidal synthesis, IDFT + triangular overlap-add) */
static void c7__synth(struct c700dec *d, struct c7_model *m, int16_t *out)
{
    float wo = m->wo, r = wo * (float)C2_NDFT / OC_2PI;
    float thr = oc_pow10(0.1f * (d->bg + C7_BGT));            /* voiced harmonics below it get random phases     */
    d->phi1 += (float)C7_N * wo;
    while (d->phi1 > OC_PI) d->phi1 -= OC_2PI;
    for (int k = 0; k < C2_NDFT; k++) { d->re[k] = 0; d->im[k] = 0; }
    for (int i = 0; i < m->L; i++) {
        int kc = (int)((float)(i + 1) * r + 0.5f);
        if (kc >= C2_NDFT / 2) break;
        float th = m->v && m->A[i] * m->A[i] >= thr ? (float)(i + 1) * d->phi1 + m->ph[i] : OC_2PI * ((float)oc_rand(&d->seed) * (1.0f / 16777216.0f)) - OC_PI;
        d->re[kc] += m->A[i] * oc_cos(th); d->im[kc] += m->A[i] * oc_sin(th);
    }
    if (!m->v) {
        float p = 0; for (int i = 0; i < m->L; i++) p += m->A[i] * m->A[i];
        d->bg = (1.0f - C7_BGA) * d->bg + C7_BGA * 10.0f * oc_log10(p / (float)m->L + 1e-12f);
    }
    for (int k = 1; k < C2_NDFT / 2; k++) { d->re[C2_NDFT - k] = d->re[k]; d->im[C2_NDFT - k] = -d->im[k]; }
    oc_fft(d->re, d->im, C2_NDFT, 1);
    for (int n = 0; n < C7_N; n++) {
        float t = (float)n / (float)C7_N;
        float v = d->olap[n] + d->re[(n - C7_N + 1 + C2_NDFT) & (C2_NDFT - 1)] * t;
        d->olap[n] = d->re[n + 1] * (1.0f - t);
        v *= C7_GAIN;
        out[n] = (int16_t)(v > 32767.f ? 32767 : v < -32767.f ? -32767 : (int)(v + (v >= 0 ? 0.5f : -0.5f)));
    }
}

#ifndef C7_MODEL_HOOK
#define C7_MODEL_HOOK(m)
#endif
/* decode one 28-bit frame -> 320 samples */
static int c700_dec_frame(struct c700dec *d, const uint8_t *bits, int16_t *pcm)
{
    uint32_t w = (uint32_t)bits[0] << 24 | (uint32_t)bits[1] << 16 | (uint32_t)bits[2] << 8 | bits[3];
    int n1 = (int)(w >> 23), n2 = (int)(w >> 14) & 511, e = (int)(w >> 10) & 15, p = (int)(w >> 4) & 63;
    float K[C7_K], wo = p ? c7_wo(p) : C7_WOUV; int v = p != 0;
    c7__vector(d, n1, n2, e, K);
    struct c7_model *m = &d->m;
    for (int s = 0; s < 4; s++) {
        float c = (float)s * 0.25f;
        for (int k = 0; k < C7_K; k++) m->K[k] = (1.0f - c) * d->prevK[k] + c * K[k];
        if (d->prevv && v) { m->wo = (1.0f - c) * d->prevwo + c * wo; m->v = 1; }
        else if (s < 2) { m->wo = d->prevv ? d->prevwo : C7_WOUV; m->v = d->prevv; }
        else { m->wo = v ? wo : C7_WOUV; m->v = v; }
        m->L = (int)(C7_PI_L / m->wo); if (m->L > C7_LMAX) m->L = C7_LMAX;
        /* rate K -> rate L: 3-point interpolation over 0 Hz (0 dB), f_k, 4000 Hz (0 dB); d->re[] holds the dB values */
        float y[C7_K + 2]; y[0] = 0; y[C7_K + 1] = 0;
        for (int k = 0; k < C7_K; k++) y[k + 1] = m->K[k];
        int j = 0;
        for (int i = 0; i < m->L; i++) {
            float a = c7__lag3(d->fk, y, C7_K + 2, (float)(i + 1) * m->wo * (4000.0f / OC_PI), &j);
            d->re[i] = a; m->A[i] = oc_pow10(0.05f * a);
        }
        c7__phase(d, m);
        C7_MODEL_HOOK(m);
        c7__synth(d, m, pcm + C7_N * s);
    }
    for (int k = 0; k < C7_K; k++) d->prevK[k] = K[k];
    d->prevwo = wo; d->prevv = v;
    return 4 * C7_N;
}

/* ================================================================== encoder */
struct c700enc {
    struct c2enc a;                      /* analysis front end (own_c2enc.h): window, NLP, DFT, voicing          */
    const int16_t *vq;
    float fk[C7_K], cm[C7_K];            /* rate K frequencies; stage 2 column means (the split of the stages)   */
    float wo; int v;                     /* last subframe                                                       */
    float wos[4]; int vs[4];             /* every subframe of the last frame (tests)                             */
    float K[C7_K], mean;                 /* last subframe: rate K vector (dB) and its mean                       */
    int idx[4];                          /* last frame's indices: n1, n2, e, w                                  */
    float q[C7E_QN], qx, qy;             /* NLP: notched squared input (streaming), notch state                  */
    float prevf0;
};

static void c700_enc_init(struct c700enc *e, const int16_t *vq)
{
    c2enc_init(&e->a, 1300);
    for (int n = 0; n < C7E_QN; n++) e->q[n] = 0;
    e->qx = e->qy = 0; e->prevf0 = 0;
    e->vq = vq;
    for (int k = 0; k < C7_K; k++) {
        e->fk[k] = c7_fk(k);
        int32_t s = 0; for (int n = 0; n < C7_NVQ; n++) s += vq[C7_NVQ * C7_K + n * C7_K + k];
        e->cm[k] = (float)s * C7_VQS / (float)C7_NVQ;
    }
    e->wo = C2_WOMIN; e->v = 0;
}

/* analysis of the newest subframe: pitch, voicing; full = 1 also the rate K vector */
/* refine the pitch period: maximise sum |Sw(round(r m))|^2 (Rowe eq. 17) over P0 +-5 samples in steps of 1, then
 * over the best +-1 in steps of 0.25 (the grid measured on the reference analysis: every voiced Wo is 8000 / (3.125 b)
 * + 0.25 k samples, |k| <= 24; build journal B8) */
static float c7e__eval(const struct c2enc *a, float P)
{
    float wo = OC_2PI / P, r = wo * (float)C2_NDFT / OC_2PI, v = 0;
    int L = (int)(OC_PI / wo);
    for (int m = 1; m <= L; m++) {
        int k = (int)((float)m * r + 0.5f); if (k > C2_NDFT / 2) break;
        v += a->Sr[k] * a->Sr[k] + a->Si[k] * a->Si[k];
    }
    return v;
}
static float c7e__search(const struct c2enc *a, float P0, float span, float step)
{
    float bp = P0, bv = -1;
    for (float P = P0 - span; P <= P0 + span + 1e-4f; P += step) {
        if (P < 2.0f) continue;
        float v = c7e__eval(a, P); if (v > bv) { bv = v; bp = P; }
    }
    return bp;
}
static float c7e__refine(const struct c2enc *a, float f0)
{
    float P = 8000.0f / f0;
    P = c7e__search(a, P, 5.0f, 1.0f);
    P = c7e__search(a, P, 1.0f, 0.25f);
    return OC_2PI / P;
}

/* NLP (Rowe s. 3.4) on a streaming notched-square buffer: low-pass at the decimation instants, window, 512 DFT,
 * peak, sub-multiple search with backward tracking */
static float c7e__nlp(struct c700enc *e)
{
    struct c2enc *a = &e->a;
    for (int n = 0; n < C7E_QN - 80; n++) e->q[n] = e->q[n + 80];
    for (int n = 0; n < 80; n++) {
        float s = a->x[C2E_BUF - 80 + n], x2 = s * s, y = x2 - e->qx + 0.95f * e->qy;
        e->qx = x2; e->qy = y; e->q[C7E_QN - 80 + n] = y;
    }
    int M = C2E_NLPM, D = M / 5, st = C7E_QN - M;
    for (int k = 0; k < C2_NDFT; k++) { a->re[k] = 0; a->im[k] = 0; }
    for (int j = 0; j < D; j++) {
        int n = st + j * 5; float acc = 0;
        for (int k = 0; k < C2E_NLPT; k++) acc += a->lp[k] * e->q[n - k];
        float w = 0.5f - 0.5f * oc_cos(OC_2PI * (float)j / (float)(D - 1));
        a->re[j] = acc * w;
    }
    oc_fft(a->re, a->im, C2_NDFT, 0);
    float F[131]; int kmin = 16, kmax = 128, kb = kmin; float best = 0;
    for (int k = 0; k <= kmax + 2; k++) F[k] = a->re[k] * a->re[k] + a->im[k] * a->im[k];
    for (int k = kmin; k <= kmax; k++) if (F[k] > best) { best = F[k]; kb = k; }
    if (best <= 0) return 0;
    int sel = kb;
    for (int mlt = 2; mlt <= 8; mlt++) {
        int c = (int)((float)kb / (float)mlt + 0.5f);
        if (c < kmin) break;
        int lo = (int)((float)c * (1.0f - C7E_SWR)), hi = (int)((float)c * (1.0f + C7E_SWR) + 0.999f), km;
        if (lo < kmin) lo = kmin;
        km = lo;
        for (int k = lo; k <= hi; k++) if (F[k] > F[km]) km = k;
        if (!(F[km] > F[km - 1] && F[km] > F[km + 1])) continue;   /* a real local maximum only               */
        float thr = C7E_THR;
        if (e->prevf0 > 0 && oc_fabs((float)km * 3.125f - e->prevf0) < 0.2f * e->prevf0) thr = C7E_THRP;
        if (F[km] > thr * best) sel = km;
    }
    return (float)sel * 3.125f;
}

/* MBE voicing (Rowe eq. 18-25): SNR = sum of the band energies / sum of the fit errors over the bands up to 1 kHz
 * (the total ratio, not the sum of per-band ratios: measured on the probes, B8), voiced above 6 dB; then the post
 * rules fitted on the reference analysis (B8): energy below 1 kHz 10 dB over the energy above 2 kHz -> voiced,
 * 10 dB under -> unvoiced (harmonic band energies, Rowe eq. 7 bands) */
static int c7e__voicing(const struct c2enc *e, float wo, float *snr_out)
{
    float r = wo * (float)C2_NDFT / OC_2PI, sig = 0, err = 0, el = 0, eh = 0;
    int L = (int)(OC_PI / wo), m1000 = (int)((float)L * 0.25f + 0.5f);
    for (int m = 1; m <= L; m++) {
        int am = (int)(((float)m - 0.5f) * r + 0.5f), bm = (int)(((float)m + 0.5f) * r + 0.5f), b = (int)((float)m * r + 0.5f);
        if (bm > C2_NDFT / 2 + 1) bm = C2_NDFT / 2 + 1;
        float A = 0;
        for (int k = am; k < bm; k++) A += e->Sr[k] * e->Sr[k] + e->Si[k] * e->Si[k];
        float fm = (float)m * wo * (4000.0f / OC_PI);
        if (fm < 1000.0f) el += A; else if (fm > 2000.0f) eh += A;
        if (m > m1000) continue;
        float nr = 0, ni = 0, d = 0;
        for (int k = am; k < bm; k++) {
            float u = e->Wr[(k - b + C2_NDFT / 2) & (C2_NDFT - 1)];
            nr += e->Sr[k] * u; ni += e->Si[k] * u; d += u * u;
        }
        float Br = d > 0 ? nr / d : 0, Bi = d > 0 ? ni / d : 0;
        for (int k = am; k < bm; k++) {
            float u = e->Wr[(k - b + C2_NDFT / 2) & (C2_NDFT - 1)];
            float xr = e->Sr[k] - Br * u, xi = e->Si[k] - Bi * u; err += xr * xr + xi * xi;
        }
        sig += A;
    }
    float snr = 10.0f * oc_log10(sig / (err + 1e-12f) + 1e-12f);
    if (snr_out) *snr_out = snr;
    int v = snr > C7E_VSNR;
    float tilt = 10.0f * oc_log10((el + 1e-9f) / (eh + 1e-9f));
    if (tilt > C7E_VTILT) v = 1;
    if (tilt < -C7E_VTILT) v = 0;
    return v;
}

static void c7e__subframe(struct c700enc *e, int full)
{
    struct c2enc *a = &e->a;
    int c = C2E_BUF - 160;                                    /* window centre, as own_c2enc.h                  */
    float f0 = c7e__nlp(e);
    c2e__dft(a, c);
    float wo = f0 > 0 ? c7e__refine(a, f0) : C2_WOMIN;
    if (wo < C2_WOMIN) wo = C2_WOMIN; else if (wo > C2_WOMAX) wo = C2_WOMAX;   /* the 50..400 Hz range              */
    float snr; e->v = c7e__voicing(a, wo, &snr);
#ifdef C7E_HOOK
    C7E_HOOK(e, f0, wo, snr);
#endif
    e->prevf0 = wo * 8000.0f / OC_2PI;
    e->wo = wo;
    if (!full) return;
    /* harmonic amplitudes (Rowe eq. 35 on the speech DFT) in dB, then rate K by 3-point interpolation */
    float r = wo * (float)C2_NDFT / OC_2PI, f[C7_LMAX], A[C7_LMAX];
    int L = (int)(OC_PI / wo); if (L > C7_LMAX) L = C7_LMAX;
    for (int m = 1; m <= L; m++) {
        int am = (int)(((float)m - 0.5f) * r + 0.5f), bm = (int)(((float)m + 0.5f) * r + 0.5f);
        if (bm > C2_NDFT / 2) bm = C2_NDFT / 2;
        float p = 0; for (int k = am; k < bm; k++) p += a->Sr[k] * a->Sr[k] + a->Si[k] * a->Si[k];
        A[m - 1] = 10.0f * oc_log10(p + 1e-12f) + C7E_EOFF; f[m - 1] = (float)m * wo * (4000.0f / OC_PI);
    }
    int j = 0; float s = 0;
    for (int k = 0; k < C7_K; k++) { e->K[k] = c7__lag3(f, A, L, e->fk[k], &j); s += e->K[k]; }
    e->mean = s / (float)C7_K;
}

/* quantiser: energy index, pitch index, two-stage VQ (m-best, 5 survivors) of the mean-removed vector */
static void c700_quant(const struct c700enc *e, const float *K, float mean, float wo, int v, int *idx)
{
    int ei = (int)((mean - 10.0f) / 2.5f + 0.5f + 100.0f) - 100; idx[2] = ei < 0 ? 0 : ei > 15 ? 15 : ei;
    if (v) {
        float w = 64.0f * oc_log(wo * 8000.0f / OC_2PI / 50.0f) / 2.07944154f;
        int wi = (int)(w + 0.5f + 100.0f) - 100; idx[3] = wi < 1 ? 1 : wi > 63 ? 63 : wi;
    } else idx[3] = 0;
    float t[C7_K], best[5]; int bi[5], nb = 0;
    for (int k = 0; k < C7_K; k++) t[k] = K[k] - mean - e->cm[k];
    for (int n = 0; n < C7_NVQ; n++) {                        /* stage 1 against the target minus the split     */
        const int16_t *q = e->vq + n * C7_K; float err = 0;
        for (int k = 0; k < C7_K; k++) { float x = t[k] - (float)q[k] * C7_VQS; err += x * x; }
        int p = nb < 5 ? nb++ : 5;
        while (p > 0 && best[p - 1] > err) { if (p < 5) { best[p] = best[p - 1]; bi[p] = bi[p - 1]; } p--; }
        if (p < 5) { best[p] = err; bi[p] = n; }
    }
    float be = 1e30f; idx[0] = bi[0]; idx[1] = 0;
    for (int s = 0; s < nb; s++) {
        const int16_t *q1 = e->vq + bi[s] * C7_K; float u[C7_K];
        for (int k = 0; k < C7_K; k++) u[k] = K[k] - mean - (float)q1[k] * C7_VQS;
        for (int n = 0; n < C7_NVQ; n++) {
            const int16_t *q = e->vq + C7_NVQ * C7_K + n * C7_K; float err = 0;
            for (int k = 0; k < C7_K; k++) { float x = u[k] - (float)q[k] * C7_VQS; err += x * x; }
            if (err < be) { be = err; idx[0] = bi[s]; idx[1] = n; }
        }
    }
}

static inline void c700_pack(const int *idx, uint8_t *bits)
{
    uint32_t w = (uint32_t)idx[0] << 23 | (uint32_t)idx[1] << 14 | (uint32_t)idx[2] << 10 | (uint32_t)idx[3] << 4;
    bits[0] = (uint8_t)(w >> 24); bits[1] = (uint8_t)(w >> 16); bits[2] = (uint8_t)(w >> 8); bits[3] = (uint8_t)w;
}

static void c700_enc_frame(struct c700enc *e, const int16_t *pcm, uint8_t *bits)
{
    for (int j = 0; j < 4; j++) {
        for (int n = 0; n < C2E_BUF - 80; n++) e->a.x[n] = e->a.x[n + 80];
        for (int n = 0; n < 80; n++) e->a.x[C2E_BUF - 80 + n] = (float)pcm[80 * j + n];
        c7e__subframe(e, j == 3);
        e->wos[j] = e->wo; e->vs[j] = e->v;
    }
    c700_quant(e, e->K, e->mean, e->wo, e->v, e->idx);
    c700_pack(e->idx, bits);
}
#endif
