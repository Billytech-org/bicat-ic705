/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: WSJT-X 2.6.1 User Guide, section 17.2.7 and Table 9 (periods, submodes A..E: tone spacing
 * 1..16 x the symbol rate, 85 symbols, sync = "tone 0"), Table 7 (symbol rates, 2500 Hz SNR reference); the DT reference
 * (0.5 s / 1 s into the period) and the signal layout from the golden vectors' README (tests/golden/q65); Proakis,
 * Digital Communications, 4th ed., 5.4.1 (noncoherent M-FSK: the Rician likelihood e^-rho I0(2 sqrt(rho y)));
 * Abramowitz & Stegun 9.6.12 / 9.7.1 (I0 series and asymptotic form); Lyons, Understanding DSP, 3rd ed., ch. 10
 * and 13 (complex down-conversion, windowed-sinc FIR decimation); C. Van Loan, Computational Frameworks for the FFT
 * (1992), 1.7 (Stockham autosort, mixed radix 2 / 3 / 4 / 5). *
 * Q65 receiver. Header-only, no libc, no malloc, float. The caller owns all buffers:
 *   struct q65_rx R; q65_rx_setup(&R, pidx, sub, wide, marker_hz, heap, heap_size)   (pidx 0/1/2 = 15/30/60 s)
 *   q65_rx_reset(&R);  q65_rx_feed(&R, s16, n) ...        the period's 8 kHz audio, sample 0 = the period start
 *   n = q65_decode(&R, &W, out, maxout, hashtab, poll);   W = struct q65_bp (42 KB, the shared work area)
 * The period's audio is kept as complex baseband (8- or 4-bit I/Q, one scale per 64 samples) in the heap. */
#ifndef Q65_RX_H
#define Q65_RX_H
#include <stdint.h>
#include "ftx_math.h"
#include "ftx_pack.h"
#include "q65_codec.h"

#if defined(__GNUC__) && !defined(__clang__)
#define Q65_HOT __attribute__((optimize("O2")))
#else
#define Q65_HOT
#endif
#ifndef Q65_DBG
#define Q65_DBG(...) do { } while (0)
#endif

#define Q65_BLK 64                                  /* complex samples per stored block (one scale each)             */
#define Q65_HMAX 256                                /* front-end history (>= FIR taps)                               */
#define Q65_NFMAX 1200                              /* largest FFT (2 x 600)                                         */
#define Q65_MAXC 24                                 /* candidates kept per period                                    */

struct q65_cfg {
    int pidx, sub, wide, D, bits, N, sps, K;
    float R, tsym, baud, spacing, t0, tcap, hw, dt_lo, dt_hi, snr_cap;
};
struct q65_dec { char msg[40]; float snr, dt, freq; uint8_t a77[10]; };

struct q65_rx {
    struct q65_cfg c;
    uint8_t *buf; float *scale; float *tw; int cap, n, ntw;
    float fc, marker;
    float hr[Q65_HMAX], hi[Q65_HMAX], h[Q65_HMAX]; uint32_t hin, nout;
    float lo_c, lo_s, lo_wc, lo_ws;
    float br[Q65_BLK], bi[Q65_BLK]; int bn;
    float car[4]; int ncar;                         /* steady carriers found by the search (Hz from the centre) */
};

/* ---------------------------------------------------------------- per-mode set-up
 * DEEP keeps 8-bit samples where the band fits (narrow search window, the old app's), else 4-bit; WIDE always 4-bit at
 * twice the rate and searches all the band the memory holds. Usable band = 0.8 x rate (FIR pass 0.4 R, stop 0.6 R). */
static const uint8_t Q65_DEC8[3] = { 4, 8, 15 }, Q65_DEC4[3] = { 2, 4, 8 };
static const float Q65_HW_DEEP[3][3] = { { 300.f, 100.f, 250.f }, { 170.f, 70.f, 165.f }, { 90.f, 200.f, 95.f } };
/* reports of very strong signals level off here (dB): the old app's estimator saturated at these values (golden
 * clean vectors); a soft limit keeps reports comparable, it changes a -10 dB report by < 0.15 dB */
static const float Q65_SNR_CAP[3][3] = { { 9.0f, 11.0f, 15.8f }, { 7.6f, 12.0f, 12.9f }, { 4.9f, 6.6f, 9.5f } };

static float q65__lp(int k, int K, float fcn)         /* windowed sinc (Hamming), cut-off fcn = fc / fs             */
{
    float x = 2.f * fcn * (float)k, s, c, ws, wc, sn = 1.f;
    if (k) { ftx_sincos_turn(0.5f * x, &s, &c); sn = s / (FTX_PI * x); }
    ftx_sincos_turn((float)k / (float)(2 * K + 2), &ws, &wc);
    return 2.f * fcn * sn * (0.54f + 0.46f * wc);
}
static void q65_rx_reset(struct q65_rx *R)
{
    R->n = 0; R->hin = 0; R->nout = 0; R->bn = 0; R->lo_c = 1.f; R->lo_s = 0.f;
    for (int i = 0; i < Q65_HMAX; i++) R->hr[i] = R->hi[i] = 0.f;
}
static int q65__bytes(const struct q65_cfg *c) { return c->bits == 8 ? 2 : 1; }
/* -> 0, or -1 if the heap is too small */
static int q65_rx_setup(struct q65_rx *R, int pidx, int sub, int wide, float marker, void *heap, uint32_t heap_size)
{
    struct q65_cfg *c = &R->c;
    c->pidx = pidx; c->sub = sub; c->wide = wide;
    c->sps = 1200 << pidx; c->tsym = (float)c->sps / 8000.f; c->baud = 1.f / c->tsym; c->spacing = c->baud * (float)(1 << sub);
    c->t0 = pidx == 2 ? 1.f : 0.5f;
    c->tcap = pidx == 0 ? 14.5f : pidx == 1 ? 28.f : 54.f;
    c->dt_lo = pidx == 0 ? -0.5f : -1.f; c->dt_hi = pidx == 0 ? 1.5f : 2.f;
    int deep8 = !wide && (pidx == 0 ? sub < 2 : pidx == 1 ? sub < 2 : sub < 1);
    c->D = deep8 ? Q65_DEC8[pidx] : Q65_DEC4[pidx]; c->bits = deep8 ? 8 : 4;
    c->R = 8000.f / (float)c->D; c->N = c->sps / c->D;
    c->K = (int)(66000.f / c->R) + 1; if (2 * c->K + 1 > Q65_HMAX) c->K = (Q65_HMAX - 1) / 2;
    float hmax = 0.5f * (0.8f * c->R - 65.f * c->spacing);
    c->hw = wide ? (hmax > 1000.f ? 1000.f : hmax) : Q65_HW_DEEP[pidx][sub];
    if (c->hw > hmax) c->hw = hmax;
    c->snr_cap = Q65_SNR_CAP[pidx][sub];
    R->marker = marker; R->fc = marker + 32.f * c->spacing;
    /* heap: samples, block scales, FFT twiddles (2N complex) */
    R->ntw = 2 * c->N;
    uint32_t tw = (uint32_t)R->ntw * 8u, want = (uint32_t)(c->tcap * c->R) + 1u;
    if (heap_size < tw + 1024u) return -1;
    uint32_t room = (heap_size - tw - 16u) * 16u / (16u * (uint32_t)q65__bytes(c) + 1u) - Q65_BLK;   /* + a scale per block */
    R->cap = (int)(want < room ? want : room);
    R->tw = (float *)heap;
    R->scale = R->tw + 2 * R->ntw;
    R->buf = (uint8_t *)(R->scale + R->cap / Q65_BLK + 1);
    for (int m = 0; m < R->ntw; m++) ftx_sincos_turn(-(float)m / (float)R->ntw, &R->tw[2 * m + 1], &R->tw[2 * m]);
    ftx_sincos_turn(-R->fc / 8000.f, &R->lo_ws, &R->lo_wc);
    float g = 0.f;
    for (int k = -c->K; k <= c->K; k++) { R->h[k + c->K] = q65__lp(k, c->K, 0.5f * c->R / 8000.f); g += R->h[k + c->K]; }
    for (int k = 0; k <= 2 * c->K; k++) R->h[k] /= g;
    q65_rx_reset(R);
    return 0;
}
/* the sync-tone frequencies searched (absolute Hz) */
static void q65_window(const struct q65_rx *R, float *lo, float *hi) { *lo = R->marker - R->c.hw; *hi = R->marker + R->c.hw; }

static void q65__store(struct q65_rx *R)
{
    float m = 1e-12f;
    for (int i = 0; i < R->bn; i++) { float a = ftx_fabsf(R->br[i]), b = ftx_fabsf(R->bi[i]); if (a > m) m = a; if (b > m) m = b; }
    float lim = R->c.bits == 8 ? 127.f : 7.f, s = m / lim, is = 1.f / s;
    R->scale[R->n / Q65_BLK] = s;
    for (int i = 0; i < R->bn; i++) {
        int a = ftx_lrintf(R->br[i] * is), b = ftx_lrintf(R->bi[i] * is), j = R->n + i;
        if (R->c.bits == 8) { R->buf[2 * j] = (uint8_t)(int8_t)a; R->buf[2 * j + 1] = (uint8_t)(int8_t)b; }
        else R->buf[j] = (uint8_t)(((unsigned)a & 15u) << 4 | ((unsigned)b & 15u));
    }
    R->n += R->bn; R->bn = 0;
}
/* the period's 8 kHz audio -> stored baseband (stops at the capacity) */
static Q65_HOT void q65_rx_feed(struct q65_rx *R, const int16_t *x, int nx)
{
    const int D = R->c.D, K = R->c.K;
    for (int i = 0; i < nx; i++) {
        if (R->n + R->bn >= R->cap) return;
        float v = (float)x[i] * (1.f / 32768.f);
        uint32_t w = R->hin & (Q65_HMAX - 1);
        R->hr[w] = v * R->lo_c; R->hi[w] = v * R->lo_s;
        float t = R->lo_c * R->lo_wc - R->lo_s * R->lo_ws; R->lo_s = R->lo_c * R->lo_ws + R->lo_s * R->lo_wc; R->lo_c = t;
        if ((R->hin & 1023u) == 0) { float a = 1.5f - 0.5f * (R->lo_c * R->lo_c + R->lo_s * R->lo_s); R->lo_c *= a; R->lo_s *= a; }
        R->hin++;
        uint32_t c0 = R->nout * (uint32_t)D;                  /* output m is centred on input m D                       */
        if (c0 + (uint32_t)K >= R->hin) continue;
        float yr = 0.f, yi = 0.f;
        for (int k = -K; k <= K; k++) {
            int64_t j = (int64_t)c0 + k; if (j < 0) continue;
            uint32_t q = (uint32_t)j & (Q65_HMAX - 1); float hk = R->h[k + K];
            yr += hk * R->hr[q]; yi += hk * R->hi[q];
        }
        R->br[R->bn] = yr; R->bi[R->bn] = yi; R->bn++; R->nout++;
        if (R->bn == Q65_BLK) q65__store(R);
    }
}
static void q65_rx_flush(struct q65_rx *R) { if (R->bn && R->n + R->bn <= R->cap) q65__store(R); }
/* n stored samples from a (zero outside the capture) -> x (re, im interleaved) */
static Q65_HOT void q65__get(const struct q65_rx *R, int a, int n, float *x)
{
    int i = 0;
    for (; i < n && a + i < 0; i++) x[2 * i] = x[2 * i + 1] = 0.f;
    while (i < n && a + i < R->n) {
        int j = a + i, blk = j / Q65_BLK, e = (blk + 1) * Q65_BLK - j; if (e > n - i) e = n - i; if (j + e > R->n) e = R->n - j;
        float sc = R->scale[blk];
        if (R->c.bits == 8) { const int8_t *q = (const int8_t *)R->buf + 2 * j; for (int k = 0; k < 2 * e; k++) x[2 * i + k] = (float)q[k] * sc; }
        else { const uint8_t *q = R->buf + j; for (int k = 0; k < e; k++) { int b = q[k]; x[2 * (i + k)] = (float)((int8_t)(uint8_t)(b & 0xf0) >> 4) * sc; x[2 * (i + k) + 1] = (float)((int8_t)(uint8_t)(b << 4) >> 4) * sc; } }
        i += e;
    }
    for (; i < n; i++) x[2 * i] = x[2 * i + 1] = 0.f;
}

/* ---------------------------------------------------------------- mixed-radix FFT (Stockham, radices 4 2 3 5)
 * x (re, im interleaved, n complex) -> result in x; y = n complex of scratch. Twiddles from R->tw (size ntw, n | ntw). */
static Q65_HOT void q65__fft(const struct q65_rx *Rx, float *x, float *y, int n)
{
    int ns = 1, rem = n, step0 = Rx->ntw / n;
    float *in = x, *out = y;
    while (rem > 1) {
        int r = rem % 4 == 0 ? 4 : rem % 2 == 0 ? 2 : rem % 3 == 0 ? 3 : 5;
        int m = n / r, tstep = step0 * (n / (ns * r));       /* twiddle index step for k r                           */
        for (int j = 0; j < m; j++) {
            int k = j % ns;
            float vr[5], vi[5];
            for (int q = 0; q < r; q++) {
                float ar = in[2 * (j + q * m)], ai = in[2 * (j + q * m) + 1];
                if (q && k) { int ti = k * q * tstep;             /* < ntw: k < ns, q < r */ float wr = Rx->tw[2 * ti], wi = Rx->tw[2 * ti + 1]; float t = ar * wr - ai * wi; ai = ar * wi + ai * wr; ar = t; }
                vr[q] = ar; vi[q] = ai;
            }
            float yr[5], yi[5];
            if (r == 2) { yr[0] = vr[0] + vr[1]; yi[0] = vi[0] + vi[1]; yr[1] = vr[0] - vr[1]; yi[1] = vi[0] - vi[1]; }
            else if (r == 4) {
                float t0r = vr[0] + vr[2], t0i = vi[0] + vi[2], t1r = vr[0] - vr[2], t1i = vi[0] - vi[2];
                float t2r = vr[1] + vr[3], t2i = vi[1] + vi[3], t3r = vi[1] - vi[3], t3i = vr[3] - vr[1];   /* -i (v1 - v3) */
                yr[0] = t0r + t2r; yi[0] = t0i + t2i; yr[2] = t0r - t2r; yi[2] = t0i - t2i;
                yr[1] = t1r + t3r; yi[1] = t1i + t3i; yr[3] = t1r - t3r; yi[3] = t1i - t3i;
            } else if (r == 3) {
                const float s3 = 0.866025404f;
                float t1r = vr[1] + vr[2], t1i = vi[1] + vi[2], t2r = vr[0] - 0.5f * t1r, t2i = vi[0] - 0.5f * t1i;
                float t3r = s3 * (vi[1] - vi[2]), t3i = -s3 * (vr[1] - vr[2]);
                yr[0] = vr[0] + t1r; yi[0] = vi[0] + t1i; yr[1] = t2r + t3r; yi[1] = t2i + t3i; yr[2] = t2r - t3r; yi[2] = t2i - t3i;
            } else {
                const float c1 = 0.309016994f, c2 = -0.809016994f, s1 = 0.951056516f, s2 = 0.587785252f;
                float a1r = vr[1] + vr[4], a1i = vi[1] + vi[4], b1r = vr[1] - vr[4], b1i = vi[1] - vi[4];
                float a2r = vr[2] + vr[3], a2i = vi[2] + vi[3], b2r = vr[2] - vr[3], b2i = vi[2] - vi[3];
                yr[0] = vr[0] + a1r + a2r; yi[0] = vi[0] + a1i + a2i;
                float p1r = vr[0] + c1 * a1r + c2 * a2r, p1i = vi[0] + c1 * a1i + c2 * a2i;
                float q1r = s1 * b1r + s2 * b2r, q1i = s1 * b1i + s2 * b2i;        /* y1 = p1 - i q1, y4 = p1 + i q1 */
                yr[1] = p1r + q1i; yi[1] = p1i - q1r; yr[4] = p1r - q1i; yi[4] = p1i + q1r;
                float p2r = vr[0] + c2 * a1r + c1 * a2r, p2i = vi[0] + c2 * a1i + c1 * a2i;
                float q2r = s2 * b1r - s1 * b2r, q2i = s2 * b1i - s1 * b2i;        /* y2 = p2 - i q2, y3 = p2 + i q2 */
                yr[2] = p2r + q2i; yi[2] = p2i - q2r; yr[3] = p2r - q2i; yi[3] = p2i + q2r;
            }
            int d = (j / ns) * ns * r + k;
            for (int q = 0; q < r; q++) { out[2 * (d + q * ns)] = yr[q]; out[2 * (d + q * ns) + 1] = yi[q]; }
        }
        float *t = in; in = out; out = t; ns *= r; rem /= r;
    }
    if (in != x) for (int i = 0; i < 2 * n; i++) x[i] = in[i];
}

/* ---------------------------------------------------------------- small math */
static float q65_logi0(float x)                       /* ln I0(x), x >= 0 (A&S 9.6.12 series; 9.7.1 asymptotic)   */
{
    if (x < 7.f) {
        float q = 0.25f * x * x, t = 1.f, s = 1.f;
        for (int k = 1; k < 30; k++) { t *= q / (float)(k * k); s += t; if (t < 1e-7f * s) break; }
        return ftx_logf(s);
    }
    float ix = 1.f / x;
    return x - 0.5f * ftx_logf(FTX_2PI * x) + ftx_logf(1.f + ix * (0.125f + ix * (0.0703125f + ix * 0.0732421875f)));
}

/* ---------------------------------------------------------------- sync search */
struct q65_cand { float z, s, f; };
static void q65__cand_add(struct q65_cand *C, int *nc, float z, float s, float f)
{
    int i = *nc < Q65_MAXC ? (*nc)++ : Q65_MAXC - 1;
    if (i == Q65_MAXC - 1 && *nc == Q65_MAXC && C[i].z >= z) return;
    while (i > 0 && C[i - 1].z < z) { C[i] = C[i - 1]; i--; }
    C[i].z = z; C[i].s = s; C[i].f = f;
}
static float q65__sel(const float *v, int n, int k, float *tmp)   /* k-th smallest (tmp: n floats; partial selection) */
{
    for (int i = 0; i < n; i++) tmp[i] = v[i];
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float p = tmp[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j) { while (tmp[i] < p) i++; while (tmp[j] > p) j--; if (i <= j) { float t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; i++; j--; } }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return tmp[k] + 1e-30f;
}
/* coarse grid: half a symbol in time, half a tone (baud / 2) in frequency; sync power over the 22 sync symbols against
 * the bin's mean over the period, as a z score. Works in frequency chunks that fit the work area. */
#define Q65_CAR_DB 20.f                             /* carrier: bin mean over the floor                      */
static Q65_HOT int q65__search(struct q65_rx *R, float *ws, int nws, struct q65_cand *C, float zmin, int detect)
{
    const struct q65_cfg *c = &R->c;
    int N = c->N, H = N / 2, NF = 2 * N;
    float o = (c->t0 + c->dt_lo) * c->R;
    int o0 = (int)(o < 0.f ? o - 0.5f : o + 0.5f);
    int NT = (int)((c->dt_hi - c->dt_lo) * c->R / (float)H) + 1, NR = NT + 2 * 84;
    float bw = c->R / (float)NF;                               /* Hz per bin                                         */
    float flo = R->marker - c->hw - R->fc, fhi = R->marker + c->hw - R->fc;
    int blo = (int)ftx_floorf(flo / bw), bhi = (int)ftx_floorf(fhi / bw) + 1;
    float *fx = ws, *fy = ws + 2 * N, *acc = ws + 4 * N;      /* one N-point FFT at a time: x, scratch              */
    float *ev = acc;                                           /* (the row's energies follow the accumulators)       */
    int room = nws - 4 * N, nbc = room / (NT + 3) - 4;        /* + bin means, sqrt means, the row, 2 guards a side */
    if (nbc < 8) return 0;
    int nc = 0; uint8_t cnt[64];                               /* whole sync rows per start (NT <= 64)               */
    if (NT > 64) NT = 64;
    for (int t = 0; t < NT; t++) cnt[t] = 0;
    for (int b0 = blo; b0 <= bhi; b0 += nbc) {
        int b1 = b0 + nbc; if (b1 > bhi + 1) b1 = bhi + 1;
        int lo = b0 - 2, nb = b1 - b0 + 4;                     /* bins lo .. lo + nb - 1 (guards for the peak test)  */
        float *S = acc, *M = acc + NT * nb, *Q = M + nb; ev = Q + nb;
        for (int i = 0; i < NT * nb + 2 * nb; i++) acc[i] = 0.f;
        int nm = 0;
        for (int r = 0; r < NR; r++) {
            int s0 = o0 + r * H;
            if (s0 >= R->n) break;
            /* the 2N-point spectrum of the zero-padded row: even bins = FFT_N(x), odd bins = FFT_N(x e^(-i pi n / N)) */
            for (int half = 0; half < 2; half++) {
                q65__get(R, s0, N, fx);
                if (half) for (int i = 0; i < N; i++) {
                    float wr = R->tw[2 * i], wi = R->tw[2 * i + 1], a = fx[2 * i], b = fx[2 * i + 1];   /* tw: e^(-2 pi i m / 2N) */
                    fx[2 * i] = a * wr - b * wi; fx[2 * i + 1] = a * wi + b * wr;
                }
                q65__fft(R, fx, fy, N);
                for (int b = 0; b < nb; b++) {
                    int k = (lo + b) % NF; if (k < 0) k += NF;
                    if ((k & 1) != half) continue;
                    k >>= 1;
                    ev[b] = fx[2 * k] * fx[2 * k] + fx[2 * k + 1] * fx[2 * k + 1];
                }
            }
            int full = s0 >= 0 && s0 + N <= R->n;
            if (full) for (int b = 0; b < nb; b++) { M[b] += ev[b]; Q[b] += ftx_sqrtf(ev[b]); }
            nm += full;
            for (int j = 0; full && j < 22; j++) {           /* only whole rows: a cut row smears a carrier        */
                int t = r - 2 * Q65_SYNC[j];
                if (t < 0 || t >= NT) continue;
                if (b0 == blo) cnt[t]++;
                float *row = S + t * nb;
                for (int b = 0; b < nb; b++) row[b] += ev[b];
            }
        }
        if (!nm) return 0;
        for (int b = 0; b < nb; b++) M[b] = M[b] / (float)nm + 1e-30f;
        /* noise floor: the lower quartile of the bin means (signals raise only their own bins) */
        float fl = q65__sel(M, nb, nb / 4, ev);                  /* lower quartile */
        /* steady carriers: strong, and stationary ((mean sqrt E)^2 / mean E near 1; noise pi/4, a Q65 sync tone that
         * is on in 22 of 85 symbols far less) */
        if (detect) for (int b = 1; b < nb - 1 && R->ncar < 4; b++) {
            float q = Q[b] / (float)nm;
            if (M[b] <= Q65_CAR_DB * fl || q * q < 0.9f * M[b]) continue;
            int pk = 1;                                          /* the largest within +-12 bins (not a sidelobe)      */
            for (int d = -12; d <= 12 && pk; d++) if (d && b + d >= 0 && b + d < nb && (M[b + d] > M[b] || (d < 0 && M[b + d] == M[b]))) pk = 0;
            if (pk) R->car[R->ncar++] = (float)(lo + b) * bw;
        }
        /* z = (sync mean - bin mean) / its spread * sqrt(22). The spread is the floor, except in stationary bins: an
         * energy that holds a steady component C over noise N spreads by sqrt(N^2 + 2 C N) (the cross term), i.e.
         * sqrt(fl (2 M - fl)); so a carrier cancels and stays near 0 (a Q65 sync bin is on in 22 of 85 symbols and is
         * not stationary, its peak is not flattened). Sync sidelobes of a strong signal (its data tones meeting a few sync positions) stay well below
         * its own peak. */
        for (int b = 0; b < nb; b++) {                         /* only stationary bins (carriers) get the wider spread */
            float m = M[b] > fl ? M[b] : fl, q = Q[b] / (float)nm;
            ev[b] = 4.69041576f / (q * q > 0.85f * M[b] ? ftx_sqrtf(fl * (2.f * m - fl)) : fl);
        }
        for (int t = 0; t < NT; t++) {
            float k = (float)(cnt[t] > 0 ? cnt[t] : 1), g = ftx_sqrtf(k / 22.f);
            for (int b = 0; b < nb; b++) S[t * nb + b] = cnt[t] < 11 ? 0.f : (S[t * nb + b] / k - M[b]) * ev[b] * g;
        }
        for (int t = 0; t < NT; t++)
            for (int b = 2; b < nb - 2; b++) {
                float z = S[t * nb + b];
                if (z < zmin) continue;
                int peak = 1;
                for (int dt = -2; dt <= 2 && peak; dt++) for (int db = -2; db <= 2; db++) {
                    int tt = t + dt, bb = b + db;
                    if ((dt || db) && tt >= 0 && tt < NT && S[tt * nb + bb] > z) { peak = 0; break; }
                }
                if (!peak) continue;
                float fb = (float)(lo + b);
                if (fb * bw < flo - 0.5f * bw || fb * bw > fhi + 0.5f * bw) continue;
                q65__cand_add(C, &nc, z, (float)(o0 + t * H), fb * bw);
            }
    }
    return nc;
}

/* sync energy at start sample s (rounded), frequency f (Hz from the centre); x: scratch, 2 N floats */
static Q65_HOT float q65__sync_energy(const struct q65_rx *R, float s, float f, float *x)
{
    const int N = R->c.N; float e = 0.f, ws, wc;
    int s0 = (int)ftx_floorf(s + 0.5f);
    ftx_sincos_turn(-f / R->c.R, &ws, &wc);
    for (int j = 0; j < 22; j++) {
        q65__get(R, s0 + Q65_SYNC[j] * N, N, x);
        float cr = 1.f, ci = 0.f, xr = 0.f, xi = 0.f;
        for (int n = 0; n < N; n++) {
            float br = x[2 * n], bi = x[2 * n + 1];
            xr += br * cr - bi * ci; xi += br * ci + bi * cr;
            float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
        }
        e += xr * xr + xi * xi;
    }
    return e;
}
/* fine time and frequency: the sync energy on 17 points across +-half a symbol (+-half a tone) is fitted with its
 * expected shape, (1 - |dt|)^2 in time (rectangular window) and sinc^2 in frequency; the centre of the best fit wins.
 * A shape fit uses the whole peak and is steadier near the threshold than the single largest point. */
static float q65__fit(const float *E, int np, float step, int shape)   /* np points, k - np/2 steps of step     */
{
    float best = -1e30f, bc = 0.f, em = 0.f, T[9];
    for (int k = 0; k < np; k++) em += E[k];
    em /= (float)np;
    for (int ci = -32; ci <= 32; ci++) {                       /* centre in 1/64 steps, within the scanned span       */
        float c = (float)ci / 64.f, tm = 0.f, num = 0.f, den = 0.f;
        if (ftx_fabsf(c) > step * (float)(np / 2)) continue;
        for (int k = 0; k < np; k++) {
            float d = (float)(k - np / 2) * step - c, a = ftx_fabsf(d);
            if (shape == 0) T[k] = a < 1.f ? (1.f - a) * (1.f - a) : 0.f;
            else { float sn, cs; ftx_sincos_turn(0.5f * d, &sn, &cs); T[k] = a < 1e-4f ? 1.f : (sn / (FTX_PI * d)) * (sn / (FTX_PI * d)); }
            tm += T[k];
        }
        tm /= (float)np;
        for (int k = 0; k < np; k++) { num += (E[k] - em) * (T[k] - tm); den += (T[k] - tm) * (T[k] - tm); }
        float v = num / ftx_sqrtf(den + 1e-30f);
        if (v > best) { best = v; bc = c; }
    }
    return bc;
}
static void q65__fine(const struct q65_rx *R, float *s, float *f, float *x)
{
    const float N = (float)R->c.N, b = R->c.baud; float E[9];
    for (int pass = 0; pass < 2; pass++) {
        float st = pass ? 1.f / 16.f : 1.f / 8.f;              /* +-1/2, then +-1/4 of a symbol / a tone             */
        for (int k = 0; k < 9; k++) E[k] = q65__sync_energy(R, *s + (float)(k - 4) * st * N, *f, x);
        *s += q65__fit(E, 9, st, 0) * N;
        for (int k = 0; k < 9; k++) E[k] = q65__sync_energy(R, *s, *f + (float)(k - 4) * st * b, x);
        *f += q65__fit(E, 9, st, 1) * b;
    }
}

/* one symbol's spectrum, mixed so that the sync tone is bin 0; energies of bins 0, 2^sub, ... 64 x 2^sub -> e[65] */
static Q65_HOT void q65__symbol(const struct q65_rx *R, int a, float f, float *x, float *y, float *e)
{
    const int N = R->c.N; float ws, wc, cr = 1.f, ci = 0.f;
    ftx_sincos_turn(-f / R->c.R, &ws, &wc);
    q65__get(R, a, N, x);
    for (int n = 0; n < N; n++) {
        float br = x[2 * n], bi = x[2 * n + 1];
        x[2 * n] = br * cr - bi * ci; x[2 * n + 1] = br * ci + bi * cr;
        float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
    }
    q65__fft(R, x, y, N);
    for (int k = 0; k < 65; k++) { int b = (k << R->c.sub) % N; e[k] = x[2 * b] * x[2 * b] + x[2 * b + 1] * x[2 * b + 1]; }
}
/* remove a steady carrier near f (Hz from the centre): frequency from the long DFT over the whole capture, then the
 * complex amplitude per block of about two symbols (follows slow fading / drift) is subtracted and the block
 * re-quantised. x: scratch, 2 x (block) floats. */
static Q65_HOT void q65__notch(struct q65_rx *R, float f, float *x)
{
    const int L = Q65_BLK * ((2 * R->c.N + Q65_BLK / 2) / Q65_BLK), nbk = (R->n / Q65_BLK) * Q65_BLK;
    float bw = R->c.R / (float)(2 * R->c.N), bf = f, be = -1.f;
    for (int k = -6; k <= 6; k++) {                            /* +-half a search bin in 1/12 steps                  */
        float g = f + (float)k * bw / 12.f, ws, wc, cr = 1.f, ci = 0.f, ar = 0.f, ai = 0.f;
        ftx_sincos_turn(-g / R->c.R, &ws, &wc);
        for (int a = 0; a < nbk; a += L) {
            int m = nbk - a < L ? nbk - a : L; q65__get(R, a, m, x);
            for (int n = 0; n < m; n++) {
                ar += x[2 * n] * cr - x[2 * n + 1] * ci; ai += x[2 * n] * ci + x[2 * n + 1] * cr;
                float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
            }
            float r = 1.5f - 0.5f * (cr * cr + ci * ci); cr *= r; ci *= r;
        }
        float e = ar * ar + ai * ai; if (e > be) { be = e; bf = g; }
    }
    float ws, wc; ftx_sincos_turn(bf / R->c.R, &ws, &wc);
    for (int a = 0; a < nbk; a += L) {
        int m = nbk - a < L ? nbk - a : L; q65__get(R, a, m, x);
        float cr = 1.f, ci = 0.f, ar = 0.f, ai = 0.f;          /* amplitude: x times e^(-i w n)                       */
        for (int n = 0; n < m; n++) {
            ar += x[2 * n] * cr + x[2 * n + 1] * ci; ai += x[2 * n + 1] * cr - x[2 * n] * ci;
            float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
        }
        ar /= (float)m; ai /= (float)m; cr = 1.f; ci = 0.f;
        for (int n = 0; n < m; n++) {
            x[2 * n] -= ar * cr - ai * ci; x[2 * n + 1] -= ar * ci + ai * cr;
            float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
        }
        for (int b = 0; b < m; b += Q65_BLK) {                 /* re-quantise, block by block                        */
            int j = a + b; float mx = 1e-12f, *v = x + 2 * b;
            for (int i = 0; i < 2 * Q65_BLK; i++) { float t = ftx_fabsf(v[i]); if (t > mx) mx = t; }
            float lim = R->c.bits == 8 ? 127.f : 7.f, sc = mx / lim, is = 1.f / sc;
            R->scale[j / Q65_BLK] = sc;
            for (int i = 0; i < Q65_BLK; i++) {
                int p = ftx_lrintf(v[2 * i] * is), q = ftx_lrintf(v[2 * i + 1] * is);
                if (R->c.bits == 8) { R->buf[2 * (j + i)] = (uint8_t)(int8_t)p; R->buf[2 * (j + i) + 1] = (uint8_t)(int8_t)q; }
                else R->buf[j + i] = (uint8_t)(((unsigned)p & 15u) << 4 | ((unsigned)q & 15u));
            }
        }
    }
    Q65_DBG("notch %.2f Hz\n", R->fc + bf);
}

/* ---------------------------------------------------------------- decoding */
#define Q65_ZMIN 4.5f
#define Q65_SIDE 0.15f                              /* sidelobe limit, fraction of a decoded signal's sync z */
#define Q65_ZVER 4.0f                               /* sync z after fine sync and erasure          */
#define Q65_SNR_BIAS 0.1f                           /* mean low reading against the golden truth (-10..-27 dB) */
struct q65_track { float s, f, z; uint8_t t[Q65_NN]; };   /* a decoded signal: start sample, sync tone, its 85 tones      */
/* erase (mark -1) the bins of symbol window [a, a + N) that carry a decoded signal's tone */
static void q65__erase(const struct q65_rx *R, const struct q65_track *T, int nt, int a, float f, float *e)
{
    const struct q65_cfg *c = &R->c; const float N = (float)c->N;
    for (int d = 0; d < nt; d++) {
        float rel = ((float)a - T[d].s) / N; int i0 = (int)ftx_floorf(rel);
        for (int i = i0; i <= i0 + 1; i++) {
            if (i < 0 || i >= Q65_NN) continue;
            float ov = i == i0 ? 1.f - (rel - (float)i0) : rel - (float)i0;   /* overlap of the window, in symbols   */
            if (ov < 0.125f) continue;
            float g = T[d].f + (float)T[d].t[i] * c->spacing - f;
            int k = ftx_lrintf(g / c->spacing);
            if (k < 0 || k > 64 || ftx_fabsf(g - (float)k * c->spacing) > 0.75f * c->baud) continue;
            e[k] = -1.f;
        }
    }
}
/* one candidate at (s, f): demodulate, BP; 1 = decoded into d (and its track).
 * Noise: per tone bin, the mean over the data symbols (a signal adds only ~1/64 of its energy to each); the noise level
 * is the median of the 64 bin means, and a bin more than 3x above it (a carrier, a birdie, another signal's sync) is
 * scaled by its own mean, so that a steady interferer reads as noise instead of "certainly this tone". */
#define Q65_BIRDIE 3.f
static int q65__try(struct q65_rx *R, struct q65_bp *W, float s, float f, const struct q65_track *T, int nt,
                    struct q65_dec *d, struct q65_track *tr, struct ftx_hashtab *ht, int (*poll)(void))
{
    const struct q65_cfg *c = &R->c; const int N = c->N;
    int s0 = (int)ftx_floorf(s + 0.5f);
    float *x = (float *)(void *)&W->a[0][0], *y = x + 2 * N, e[65], es = 0.f, z0 = 0.f;   /* a + r: 3200 floats */
    float bm[65], sc[65], tmp[65]; int bn[65], ns = 0, n0c = 0, j = 0;
    for (int u = 0; u < 65; u++) { bm[u] = 0.f; bn[u] = 0; }
    for (int i = 0; i < Q65_NN; i++) {
        q65__symbol(R, s0 + i * N, f, x, y, e);
        if (nt) q65__erase(R, T, nt, s0 + i * N, f, e);
        if (!q65_isdata[i]) { if (e[0] >= 0.f) { es += e[0]; ns++; } continue; }
        if (e[0] >= 0.f) { z0 += e[0]; n0c++; }                    /* the sync bin when no sync is sent            */
        float *dd = j < Q65_KM ? W->lx[j] : W->lp[j - Q65_KM];
        int um = 0; for (int u = 1; u < 64; u++) if (e[u + 1] > e[um + 1]) um = u;   /* each symbol's largest bin is left out */
        for (int u = 0; u < 64; u++) { dd[u] = e[u + 1]; if (dd[u] >= 0.f && u != um) { bm[u] += dd[u]; bn[u]++; } }
        j++;
    }
    int nb = 0;
    for (int u = 0; u < 64; u++) if (bn[u]) bm[nb++] = bm[u] / (float)bn[u];
    if (!ns || nb < 32) return 0;
    float n0 = q65__sel(bm, nb, nb / 2, tmp) / 0.940561f + 1e-30f;   /* E[noise | not the largest of 64] = (64 - H64) / 63 */
    nb = 0;
    for (int u = 0; u < 64; u++) { float m = bn[u] ? bm[nb++] / 0.940561f : n0; sc[u] = m > Q65_BIRDIE * n0 ? m : n0; }
    float r0 = n0c ? z0 / (float)n0c : n0; if (r0 < Q65_BIRDIE * n0) r0 = n0;
    float rho = (es / (float)ns - r0) / n0;
    /* the sync tone must still stand out once the decoded signals' tones are erased */
    if (rho * ftx_sqrtf((float)ns) < Q65_ZVER) { Q65_DBG("  sync z %.1f: skipped\n", rho * ftx_sqrtf((float)ns)); return 0; }
    if (rho < 0.05f) rho = 0.05f;
    if (rho > 1000.f) rho = 1000.f;
    for (int k = 0; k < Q65_ND; k++) {
        float *dd = k < Q65_KM ? W->lx[k] : W->lp[k - Q65_KM], mx = -1e30f;
        for (int u = 0; u < 64; u++) { dd[u] = q65_logi0(2.f * ftx_sqrtf(rho * (dd[u] < 0.f ? 1.f : dd[u] / sc[u]))); if (dd[u] > mx) mx = dd[u]; }
        for (int u = 0; u < 64; u++) dd[u] = ftx_expf(dd[u] - mx);
    }
    W->poll = poll;
    int ok = q65_bp(W, 40);
    Q65_DBG("  try s %.1f f %.2f rho %.2f bp %d it %d\n", s, R->fc + f, rho, ok, W->iters);
    if (!ok) return 0;
    uint8_t a77[10]; q65_sym_to_a77(W->x, a77);
    if (W->x[12] & 1u) return 0;                                       /* the 78th bit is always 0                 */
    int zero = 1; for (int i = 0; i < 10; i++) if (a77[i]) zero = 0;
    if (zero) return 0;
    char txt[48];
    if (ftx_unpack(a77, txt, ht)) return 0;
    /* SNR from the decoded tones: signal = energy at the transmitted tones, noise = the median of the per-bin means of
     * the other data bins; symbols whose tone sits on an interfered bin are left out */
    q65_tones(a77, tr->t); tr->s = s; tr->f = f;
    float sig[Q65_NN]; ns = 0;
    for (int u = 0; u < 65; u++) { bm[u] = 0.f; bn[u] = 0; }
    for (int i = 0; i < Q65_NN; i++) {
        q65__symbol(R, s0 + i * N, f, x, y, e);
        if (nt) q65__erase(R, T, nt, s0 + i * N, f, e);
        int k = tr->t[i];
        sig[i] = e[k];
        for (int u = 0; u < 65; u++) if (u != k && e[u] >= 0.f) { bm[u] += e[u]; bn[u]++; }
    }
    nb = 0;
    for (int u = 1; u < 65; u++) if (bn[u]) tmp[nb++] = bm[u] / (float)bn[u];
    if (nb < 32) return 0;
    float n1 = q65__sel(tmp, nb, nb / 2, sc) + 1e-30f, ss = 0.f;
    for (int i = 0; i < Q65_NN; i++) {
        int k = tr->t[i];
        if (sig[i] < 0.f || (bn[k] && bm[k] / (float)bn[k] > Q65_BIRDIE * n1)) continue;
        ss += sig[i]; ns++;
    }
    if (!ns) return 0;
    float r1 = ss / (float)ns / n1 - 1.f;
    float snr = r1 > 1e-4f ? 10.f * ftx_log10f(r1) - 10.f * ftx_log10f(2500.f * c->tsym) + Q65_SNR_BIAS : -40.f;
    /* real level, no ceiling (owner 2026-12-08: report the true SNR; the old app capped strong signals at Q65_SNR_CAP) */
#ifdef Q65_OLD_CEILING
    snr = -2.5f * ftx_log10f(ftx_expf(-0.921034037f * snr) + ftx_expf(-0.921034037f * c->snr_cap));
#endif
    for (int i = 0; i < 40; i++) { d->msg[i] = txt[i]; if (!txt[i]) break; }
    d->msg[39] = 0;
    for (int i = 0; i < 10; i++) d->a77[i] = a77[i];
    d->snr = snr; d->dt = s / c->R - c->t0; d->freq = R->fc + f;
    return 1;
}
static int q65_stat_nc, q65_stat_tries, q65_stat_stop;          /* last decode: candidates, BP runs, stopped by poll */
static int q65_decode(struct q65_rx *R, struct q65_bp *W, struct q65_dec *out, int maxout, struct ftx_hashtab *ht, int (*poll)(void))
{
    struct q65_cand C[Q65_MAXC]; struct q65_track T[8]; float fs[Q65_MAXC], ff[Q65_MAXC]; int tried[Q65_MAXC];
    const struct q65_cfg *c = &R->c;
    if (maxout > 8) maxout = 8;
    q65_rx_flush(R);
    int nws = (int)(sizeof(struct q65_bp) / sizeof(float));
    R->ncar = 0;
    int nc = q65__search(R, (float *)W, nws, C, Q65_ZMIN, 1), nd = 0;
    if (R->ncar) {                                               /* steady carriers: remove them, search again         */
        for (int i = 0; i < R->ncar; i++) q65__notch(R, R->car[i], (float *)(void *)W);
        nc = q65__search(R, (float *)W, nws, C, Q65_ZMIN, 0);
    }
    for (int i = 0; i < nc; i++) tried[i] = -1;
    q65_stat_nc = nc; q65_stat_tries = 0; q65_stat_stop = 0;
    /* pass 0: every candidate, strongest sync first; pass 1: failed ones in the band of a signal decoded after them */
    for (int pass = 0; pass < 2; pass++)
        for (int ci = 0; ci < nc && nd < maxout; ci++) {
            if (poll && poll()) { q65_stat_stop = 1; return nd; }
            if (pass == 1) {
                if (tried[ci] < 0 || tried[ci] >= nd) continue;
                int ov = 0;
                for (int d = tried[ci]; d < nd; d++) if (ftx_fabsf(T[d].f - ff[ci]) < 65.f * c->spacing) ov = 1;
                if (!ov) continue;
            } else { fs[ci] = C[ci].s; ff[ci] = C[ci].f; }
            int dup = 0;
            for (int i = 0; i < nd; i++) {
                float f = ff[ci];
                if (ftx_fabsf(T[i].f - f) < c->spacing && ftx_fabsf(T[i].s - fs[ci]) < 0.75f * (float)c->N) dup = 1;   /* the same signal */
                /* sync sidelobes of a decoded strong signal (its data tones meeting a few sync positions: up to ~10 % of
                 * its own sync score) inside its band are not tried */
                if (C[ci].z < Q65_SIDE * T[i].z && f > T[i].f - 3.f * c->baud && f < T[i].f + 64.f * c->spacing + 3.f * c->baud) dup = 1;
            }
            if (dup) { tried[ci] = -1; continue; }
            if (pass == 0) q65__fine(R, &fs[ci], &ff[ci], (float *)(void *)&W->a[0][0]);
            float s = fs[ci], f = ff[ci];
            Q65_DBG("cand %d pass %d z %.1f s %.0f f %.1f\n", ci, pass, C[ci].z, s, R->fc + f);
            tried[ci] = nd; q65_stat_tries++;
            if (!q65__try(R, W, s, f, T, nd, &out[nd], &T[nd], ht, poll)) continue;
            tried[ci] = -1; T[nd].z = C[ci].z;
            int same = 0;
            for (int i = 0; i < nd && !same; i++) { same = 1; for (int b = 0; b < 10; b++) if (out[i].a77[b] != out[nd].a77[b]) same = 0; }
            if (!same) nd++;
        }
    return nd;
}
#endif
