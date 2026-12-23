/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: QEX July/August 2020 (Franke, Somerville, Taylor) section 6 (candidates from spectral analysis,
 * per-candidate time / frequency synchronisation on the Costas arrays, soft demapping, BP then OSD); BP = sum-product in
 * the log domain (Lin & Costello, Error Control Coding, 2nd ed., ch. 17.6); OSD = Fossorier & Lin, IEEE Trans. IT 41(5)
 * 1995 (order 1); noncoherent M-FSK metric log I0 (Proakis, Digital Communications, 4th ed., 5.4); windowed-sinc
 * polyphase resampling and complex down-conversion (Lyons, Understanding DSP, 3rd ed., ch. 10, 13). Structure after
 * our own FT8 / FT4 receiver (apps/common/ftx_modem.h); JS8 constants from js8_proto.h.
 *
 * JS8 receiver (Normal / Fast / Turbo). Header-only, no libc, no malloc: the caller owns the buffers.
 *   struct js8_rx R; js8_rx_init(&R, speed, iq, scale, cap);   iq = 2 * cap bytes, scale = cap / 64 + 1 floats
 *   js8_rx_feed(&R, s16, n);                                  the slot's audio (8 kHz) from the slot start
 *   n = js8_decode(&R, &W, out, max, f_lo, f_hi);            W: struct js8_work (W.z: 2 * JS8_NZ int8 from the caller) */
#ifndef JS8_RX_H
#define JS8_RX_H
#include <stdint.h>
#include "ftx_math.h"
#include "js8_proto.h"

#if defined(__GNUC__) && !defined(__clang__)
#define JS8_HOT __attribute__((optimize("O2")))
#else
#define JS8_HOT
#endif
#define JS8_CAP 35520                       /* stored baseband: Normal 14.8 s at 2400 Hz, Fast 10 s / Turbo 6 s at 3200 */
#define JS8_NZ 3008                         /* channel samples: Normal 3000, Fast 1600, Turbo 1920                   */
#define JS8_K 80                            /* front-end half length (taps 2K + 1)                                   */
#define JS8_BLK 64
#define JS8_NFFT 1024                       /* average spectrum (3.125 Hz bins)                                      */
#define JS8_MAXCAND 80
#define JS8_NA 11040                        /* coarse table: quarter-symbol steps x JS8_NB bins (Turbo 480 x 23)      */
#define JS8_FOFF 4                          /* coarse search: +- half tones                                          */
#define JS8_NB (15 + 2 * JS8_FOFF)
#define JS8_NPK 3

/* per speed: stored baseband rate fs = 8000 * dden / dnum, its centre fc, front-end cut-off; channel decimation rdec,
 * samples per symbol ns, channel filter half length kch and cut-off */
struct js8_chan { float fs, fc, fe_cut; int dnum, dden, rdec, ns, kch; float cut; };
static const struct js8_chan JS8_CH[JS8_NSPEED] = {
    { 2400.f, 1550.f, 1150.f, 10, 3, 12, 32, 36, 90.f },
    { 3200.f, 1600.f, 1500.f, 5, 2, 20, 16, 60, 70.f },
    { 3200.f, 1600.f, 1500.f, 5, 2, 10, 16, 30, 140.f },
};
/* samples of the slot that fit in cap stored samples (capture length) */
static inline int js8_cap_samples(int speed) { int per = JS8_SPEED[speed].period_ms; float fs = JS8_CH[speed].fs; int n = (int)((float)per * fs / 1000.f); return n < JS8_CAP ? n : JS8_CAP; }

struct js8_rx {
    int speed; const struct js8_speed *S; const struct js8_chan *C;
    int8_t *iq; float *scale; int cap, n;
    float hr[256], hi[256]; uint32_t hin;
    float lo_c, lo_s, lo_wc, lo_ws;
    float coef[3][2 * JS8_K + 1];
    uint32_t nout; float br[JS8_BLK], bi[JS8_BLK]; int bn;
};
struct js8_dec { char msg[72]; uint8_t p9[9], type, kind, via, nerr; float freq, dt, snr, sync; };
struct js8_bp { float tov[174][3]; float toc[87][7]; };
struct js8_osd { uint8_t g[87][22]; uint8_t perm[174]; float rel[174]; };
struct js8_cand { float f0, score; };
struct js8_work {
    int8_t *z; float zsc[JS8_NZ / 32 + 2];  /* candidate channel (caller's buffer, 2 * JS8_NZ), one scale per 32     */
    float zb[64]; float zs;
    union {                                 /* three phases: spectrum / coarse table / per-peak demod + LDPC           */
        struct { float pr[JS8_NFFT], pi[JS8_NFFT], avg[JS8_NFFT]; };
        struct { uint8_t A[JS8_NA]; float fr[64], fi[64]; };
        struct { float xr[JS8_NN * 8], xi[JS8_NN * 8]; struct js8_bp bp; struct js8_osd osd; };
    };
    float aexp[256];
    struct js8_cand cand[JS8_MAXCAND];
    float llr[174]; uint8_t cw[174];
    float chc[2 * 64 + 1], chsum;
    int (*poll)(void *); void *poll_arg;
    int ncand, nbp, nosd;
};
#ifndef JS8_DBG
#define JS8_DBG(...) do { } while (0)
#endif

/* ---------------------------------------------------------------- FFT, filters */
static void js8_fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1; for (; j & b; b >>= 1) j ^= b; j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ws, wc; ftx_sincos_turn(-1.f / (float)len, &ws, &wc);
        for (int i = 0; i < n; i += len) {
            float cr = 1.f, ci = 0.f;
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = a + len / 2;
                float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                float t = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = t;
            }
        }
    }
}
static float js8__lp(float u, int K, float fcn)          /* Hamming-windowed sinc, cut-off fcn = fc / fs     */
{
    float x = 2.f * fcn * u, s, c, ws, wc, sn = 1.f;
    if (ftx_fabsf(x) > 1e-6f) { ftx_sincos_turn(0.5f * x, &s, &c); sn = s / (FTX_PI * x); }
    ftx_sincos_turn(u / (float)(2 * K + 2), &ws, &wc);
    return 2.f * fcn * sn * (0.54f + 0.46f * wc);
}

/* ---------------------------------------------------------------- front end: 8 kHz audio -> 2400 / 3200 Hz complex baseband */
static void js8_rx_reset(struct js8_rx *R)
{
    R->n = 0; R->hin = 0; R->nout = 0; R->bn = 0;
    for (int i = 0; i < 256; i++) R->hr[i] = R->hi[i] = 0.f;
    R->lo_c = 1.f; R->lo_s = 0.f;
}
static void js8_rx_init(struct js8_rx *R, int speed, int8_t *iq, float *scale, int cap)
{
    R->speed = speed; R->S = &JS8_SPEED[speed]; R->C = &JS8_CH[speed];
    R->iq = iq; R->scale = scale; R->cap = cap;
    const struct js8_chan *C = R->C;
    ftx_sincos_turn(-C->fc / 8000.f, &R->lo_ws, &R->lo_wc);
    for (int ph = 0; ph < C->dden; ph++) {
        float g = 0.f;
        for (int k = -JS8_K; k <= JS8_K; k++) g += R->coef[ph][k + JS8_K] = js8__lp((float)k - (float)ph / (float)C->dden, JS8_K, C->fe_cut / 8000.f);
        for (int k = 0; k <= 2 * JS8_K; k++) R->coef[ph][k] /= g;
    }
    js8_rx_reset(R);
}
static void js8__store(struct js8_rx *R)
{
    float m = 1e-12f;
    for (int i = 0; i < R->bn; i++) { float a = ftx_fabsf(R->br[i]), b = ftx_fabsf(R->bi[i]); if (a > m) m = a; if (b > m) m = b; }
    float s = m / 127.f, is = 1.f / s;
    R->scale[R->n / JS8_BLK] = s;
    for (int i = 0; i < R->bn; i++) {
        R->iq[2 * (R->n + i)] = (int8_t)ftx_lrintf(R->br[i] * is);
        R->iq[2 * (R->n + i) + 1] = (int8_t)ftx_lrintf(R->bi[i] * is);
    }
    R->n += R->bn; R->bn = 0;
}
static JS8_HOT void js8_rx_feed(struct js8_rx *R, const int16_t *x, int nx)
{
    for (int i = 0; i < nx; i++) {
        if (R->n + R->bn >= R->cap) return;
        float v = (float)x[i] * (1.f / 32768.f);
        uint32_t w = R->hin & 255u;
        R->hr[w] = v * R->lo_c; R->hi[w] = v * R->lo_s;
        float t = R->lo_c * R->lo_wc - R->lo_s * R->lo_ws; R->lo_s = R->lo_c * R->lo_ws + R->lo_s * R->lo_wc; R->lo_c = t;
        if ((R->hin & 1023u) == 0) { float a = 1.5f - 0.5f * (R->lo_c * R->lo_c + R->lo_s * R->lo_s); R->lo_c *= a; R->lo_s *= a; }
        R->hin++;
        for (;;) {                              /* output m at input time m * dnum / dden                              */
            uint32_t num = R->nout * (uint32_t)R->C->dnum, c0 = num / (uint32_t)R->C->dden; int ph = (int)(num % (uint32_t)R->C->dden);
            if (c0 + (uint32_t)JS8_K + 1u >= R->hin) break;
            float yr = 0.f, yi = 0.f; const float *h = R->coef[ph];
            for (int k = -JS8_K; k <= JS8_K; k++) {
                int64_t j = (int64_t)c0 + k; if (j < 0) continue;
                uint32_t q = (uint32_t)j & 255u;
                yr += h[k + JS8_K] * R->hr[q]; yi += h[k + JS8_K] * R->hi[q];
            }
            R->br[R->bn] = yr; R->bi[R->bn] = yi; R->bn++; R->nout++;
            if (R->bn == JS8_BLK) js8__store(R);
        }
    }
}
static void js8_rx_flush(struct js8_rx *R) { if (R->bn && R->n + R->bn <= R->cap) js8__store(R); }
static inline void js8__bb(const struct js8_rx *R, int i, float *re, float *im)
{
    if (i < 0 || i >= R->n) { *re = *im = 0.f; return; }
    float s = R->scale[i / JS8_BLK];
    *re = (float)R->iq[2 * i] * s; *im = (float)R->iq[2 * i + 1] * s;
}

/* ---------------------------------------------------------------- candidates from the average spectrum */
static float js8__sel(float *v, int n, int k)
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float p = v[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j) { while (v[i] < p) i++; while (v[j] > p) j--; if (i <= j) { float t = v[i]; v[i] = v[j]; v[j] = t; i++; j--; } }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return v[k];
}
static inline int js8__cb(int b) { return (b - JS8_NFFT / 2 + JS8_NFFT) % JS8_NFFT; }   /* centred bin -> FFT index */
static JS8_HOT int js8__candidates(const struct js8_rx *R, struct js8_work *W, float f_lo, float f_hi, float thr)
{
    const float FS = R->C->fs, FC = R->C->fc;
    const int N = JS8_NFFT, L = (int)(FS / R->S->baud + 0.5f);
    const float bw = FS / (float)N, spb = R->S->baud / bw;
    for (int k = 0; k < N; k++) W->avg[k] = 0.f;
    int frames = 0;
    for (int s = 0; s + L <= R->n; s += L / 2, frames++) {
        for (int i = 0; i < N; i++) { W->pr[i] = 0.f; W->pi[i] = 0.f; }
        for (int i = 0; i < L; i++) {
            float re, im, ws, wc; js8__bb(R, s + i, &re, &im);
            ftx_sincos_turn((float)i / (float)L, &ws, &wc);
            float w = 0.5f - 0.5f * wc; W->pr[i] = re * w; W->pi[i] = im * w;
        }
        js8_fft(W->pr, W->pi, N);
        for (int k = 0; k < N; k++) W->avg[k] += W->pr[k] * W->pr[k] + W->pi[k] * W->pi[k];
    }
    if (!frames) return 0;
    int b0 = (int)((f_lo - 60.f - FC) / bw) + N / 2, b1 = (int)((f_hi + 8.f * R->S->baud + 60.f - FC) / bw) + N / 2;
    if (b0 < 1) b0 = 1;
    if (b1 > N - 1) b1 = N - 1;
    /* floor: 30 % quantile of segments (100 / 200 / 400 Hz), linear between the segment centres */
    float *cen = W->pi + JS8_NFFT - 128, *seg = W->pi; int ns = 0;   /* segment floors at the end of pi        */
    const int sg = R->S->baud < 8.f ? 32 : R->S->baud < 15.f ? 64 : 128;   /* segment >= 4 signal widths           */
    for (int s = b0; s < b1; s += sg) {
        int e = s + sg > b1 ? b1 : s + sg, m = 0;
        for (int b = s; b < e; b++) seg[m++] = W->avg[js8__cb(b)];
        cen[ns++] = js8__sel(seg, m, m * 30 / 100);
    }
    float pk = 0.f; for (int k = 0; k < N; k++) if (W->avg[k] > pk) pk = W->avg[k];
    for (int i = 0; i < ns; i++) if (cen[i] < pk * 1e-4f + 1e-30f) cen[i] = pk * 1e-4f + 1e-30f;   /* noise-free input: the floor 40 dB under the peak */
    float *comb = W->pr; int nc = 0;
    for (int b = b0; b < b1; b++) {
        float s = 0.f, nfl = 0.f;
        for (int k = 0; k < 8; k++) {
            float x = (float)b + (float)k * spb; int i = (int)x; float fr = x - (float)i;
            if (i + 1 >= b1) { s = 0.f; break; }
            s += W->avg[js8__cb(i)] * (1.f - fr) + W->avg[js8__cb(i + 1)] * fr;
            float y = (float)(i - b0 - sg / 2) / (float)sg; int q = (int)ftx_floorf(y); float fq = y - (float)q;   /* floor at bin i */
            nfl += q < 0 ? cen[0] : q >= ns - 1 ? cen[ns - 1] : cen[q] * (1.f - fq) + cen[q + 1] * fq;
        }
        comb[b] = nfl > 0.f ? s / nfl : 0.f;
    }
    int w = (int)(spb * 0.5f + 0.5f); if (w < 1) w = 1;
    for (int b = b0 + w; b < b1 - w; b++) {
        float f = FC + (float)(b - N / 2) * bw;
        if (f < f_lo - 0.5f * bw || f > f_hi + 0.5f * bw) continue;
        float v = comb[b]; int mx = 1;
        for (int d = -w; d <= w; d++) if (d && comb[b + d] > v) { mx = 0; break; }
        if (!mx || v < thr) continue;
        float l = comb[b - 1], r = comb[b + 1], den = l - 2.f * v + r, off = den < 0.f ? 0.5f * (l - r) / den : 0.f;
        if (off > 0.5f) off = 0.5f;
        if (off < -0.5f) off = -0.5f;
        struct js8_cand c = { f + off * bw, v };
        if (nc < JS8_MAXCAND) W->cand[nc++] = c;
        else { int lo = 0; for (int i = 1; i < nc; i++) if (W->cand[i].score < W->cand[lo].score) lo = i; if (W->cand[lo].score < v) W->cand[lo] = c; }
    }
    for (int i = 1; i < nc; i++) { struct js8_cand c = W->cand[i]; int j = i - 1; while (j >= 0 && W->cand[j].score < c.score) { W->cand[j + 1] = W->cand[j]; j--; } W->cand[j + 1] = c; }
    return nc;
}

/* ---------------------------------------------------------------- one candidate: channel at fcen -> W->z */
static JS8_HOT int js8__channel(const struct js8_rx *R, struct js8_work *W, float fcen)
{
    const struct js8_chan *C = R->C;
    int K = C->kch, D = C->rdec, nz = R->n / D;
    if (nz > JS8_NZ) nz = JS8_NZ;
    float ws, wc; ftx_sincos_turn(-(fcen - C->fc) / C->fs, &ws, &wc);
    float c0, s0; ftx_sincos_turn(-(fcen - C->fc) / C->fs * (float)(-K), &s0, &c0);
    float hr[128], hi[128];
    float smax = 1e-30f; for (int b = 0; b * JS8_BLK < R->n; b++) if (R->scale[b] > smax) smax = R->scale[b];
    W->zs = smax * 127.f * W->chsum;                    /* full scale of the channel (for the coarse table) */
    int j = -K, out = 0; float lc = c0, ls = s0;
    while (out < nz) {
        int need = out * D + K;
        while (j <= need) {
            float re, im; js8__bb(R, j, &re, &im);
            int q = (j + 1024 * 128) & 127;
            hr[q] = re * lc - im * ls; hi[q] = re * ls + im * lc;
            float t = lc * wc - ls * ws; ls = lc * ws + ls * wc; lc = t;
            if ((j & 511) == 0) { float a = 1.5f - 0.5f * (lc * lc + ls * ls); lc *= a; ls *= a; }
            j++;
        }
        float yr = 0.f, yi = 0.f; int c = out * D;
        for (int k = -K; k <= K; k++) { int q = (c + k + 1024 * 128) & 127; yr += W->chc[k + K] * hr[q]; yi += W->chc[k + K] * hi[q]; }
        int o = out & 31; W->zb[2 * o] = yr; W->zb[2 * o + 1] = yi; out++;
        if ((out & 31) == 0 || out == nz) {                 /* quantise the block of 32: int8 + one scale       */
            int b0 = (out - 1) & ~31, nb = out - b0; float m = 1e-30f;
            for (int i = 0; i < 2 * nb; i++) { float a = ftx_fabsf(W->zb[i]); if (a > m) m = a; }
            float sc = m / 127.f, is = 1.f / sc; W->zsc[b0 >> 5] = sc;
            for (int i = 0; i < 2 * nb; i++) W->z[2 * b0 + i] = (int8_t)ftx_lrintf(W->zb[i] * is);
        }
    }
    return nz;
}
#define JS8_ZR(W, t) ((float)(W)->z[2 * (t)] * (W)->zsc[(t) >> 5])
#define JS8_ZI(W, t) ((float)(W)->z[2 * (t) + 1] * (W)->zsc[(t) >> 5])
/* DFT of ns samples from t at 'bin' (in tone spacings, relative to the channel centre) */
static inline JS8_HOT void js8__dft(const struct js8_work *W, int nz, int t, int ns, float bin, float *or_, float *oi)
{
    float ws, wc; ftx_sincos_turn(-bin / (float)ns, &ws, &wc);
    float cr = 1.f, ci = 0.f, ar = 0.f, ai = 0.f;
    for (int n = 0; n < ns; n++, t++) {
        if (t >= 0 && t < nz) { float zr = JS8_ZR(W, t), zi = JS8_ZI(W, t); ar += zr * cr - zi * ci; ai += zr * ci + zi * cr; }
        float x = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = x;
    }
    *or_ = ar; *oi = ai;
}
static inline uint8_t js8__acode(float p, float ip) { float l = ftx_logf(p * ip + 1e-30f) * 1.44269504f * 6.f + 255.f; return (uint8_t)(l < 0.f ? 0 : l > 255.f ? 255 : (int)(l + 0.5f)); }
static inline int js8__costas(const struct js8_rx *R, int b, int j) { return R->S->costas[b][j]; }

/* Costas power at start t0 (channel samples) and offset fb (tones) */
static float js8__sync_on(const struct js8_rx *R, const struct js8_work *W, int nz, int t0, float fb)
{
    int ns = R->C->ns; float num = 0.f;
    for (int b = 0; b < 3; b++)
        for (int j = 0; j < 7; j++) {
            int t = t0 + (36 * b + j) * ns;
            if (t < 0 || t + ns > nz) continue;
            float re, im; js8__dft(W, nz, t, ns, (float)js8__costas(R, b, j) - 3.5f + fb, &re, &im);
            num += re * re + im * im;
        }
    return num;
}
static float js8__sync_fine(const struct js8_rx *R, const struct js8_work *W, int nz, int t0, float fb)
{
    int ns = R->C->ns; float num = 0.f, den = 0.f; int used = 0;
    for (int b = 0; b < 3; b++)
        for (int j = 0; j < 7; j++) {
            int t = t0 + (36 * b + j) * ns;
            if (t < 0 || t + ns > nz) continue;
            int c = js8__costas(R, b, j); float all = 0.f, on = 0.f;
            for (int k = 0; k < 8; k++) { float re, im; js8__dft(W, nz, t, ns, (float)k - 3.5f + fb, &re, &im); float p = re * re + im * im; all += p; if (k == c) on = p; }
            num += on; den += all - on; used++;
        }
    if (used < 3 || den <= 0.f) return 0.f;
    return num / (den / 7.f);
}
static inline float js8__logi0(float x) { return x < 2.f ? x * x * 0.25f - x * x * x * x / 64.f : x - 0.5f * ftx_logf(FTX_2PI * x) + 0.125f / x; }

/* demodulate at (t0, fb) -> W->llr; returns signal / noise per bin (linear) */
static JS8_HOT float js8__demod(const struct js8_rx *R, struct js8_work *W, int nz, int t0, float fb, float *sig, float *noi)
{
    int ns = R->C->ns;
    for (int s = 0; s < JS8_NN; s++)
        for (int k = 0; k < 8; k++) js8__dft(W, nz, t0 + s * ns, ns, (float)k - 3.5f + fb, &W->xr[s * 8 + k], &W->xi[s * 8 + k]);
    float smax = 0.f, srest = 0.f; int cnt = 0;
    for (int d = 0; d < 58; d++) {
        int s = js8_data_pos(d), t = t0 + s * ns; if (t < 0 || t + ns > nz) continue;
        float mx = 0.f, tot = 0.f;
        for (int k = 0; k < 8; k++) { float p = W->xr[s * 8 + k] * W->xr[s * 8 + k] + W->xi[s * 8 + k] * W->xi[s * 8 + k]; tot += p; if (p > mx) mx = p; }
        smax += mx; srest += tot - mx; cnt++;
    }
    if (!cnt) return 0.f;
    float n0 = srest / (float)(cnt * 7) + 1e-20f, a2 = smax / (float)cnt - n0;
    if (a2 < 0.1f * n0) a2 = 0.1f * n0;
    float a = ftx_sqrtf(a2); *sig = a2; *noi = n0;
    for (int d = 0; d < 58; d++) {
        int s = js8_data_pos(d), t = t0 + s * ns; float mu[8];
        if (t < 0 || t + ns > nz) { W->llr[3 * d] = W->llr[3 * d + 1] = W->llr[3 * d + 2] = 0.f; continue; }
        for (int k = 0; k < 8; k++) mu[k] = js8__logi0(2.f * a * ftx_sqrtf(W->xr[s * 8 + k] * W->xr[s * 8 + k] + W->xi[s * 8 + k] * W->xi[s * 8 + k]) / n0);
        for (int j = 0; j < 3; j++) {
            float m0 = -1e30f, m1 = -1e30f;
            for (int v = 0; v < 8; v++) {
                float m = mu[v];
                if ((v >> (2 - j)) & 1) m1 = m1 > m ? m1 + ftx_logf(1.f + ftx_expf(m - m1)) : m + ftx_logf(1.f + ftx_expf(m1 - m));
                else m0 = m0 > m ? m0 + ftx_logf(1.f + ftx_expf(m - m0)) : m + ftx_logf(1.f + ftx_expf(m0 - m));
            }
            W->llr[3 * d + j] = m0 - m1;
        }
    }
    W->llr[JS8_ZERO1] = W->llr[JS8_ZERO2] = 50.f;           /* known zeros                                       */
    return a2 / n0;
}

/* ---------------------------------------------------------------- LDPC (174,87): BP, OSD-1 */
static int js8_syndrome(const uint8_t *cw)
{
    int bad = 0;
    for (int m = 0; m < 87; m++) { int s = 0; for (int k = 0; k < 7; k++) if (JS8_MN[m][k] != 255) s ^= cw[JS8_MN[m][k]]; bad += s; }
    return bad;
}
static inline float js8__th(float x) { if (x > 30.f) return 1.f; if (x < -30.f) return -1.f; float e = ftx_expf(x); return (e - 1.f) / (e + 1.f); }
static inline float js8__at2(float y) { if (y > 0.9999999f) y = 0.9999999f; if (y < -0.9999999f) y = -0.9999999f; return ftx_logf((1.f + y) / (1.f - y)); }
static JS8_HOT int js8_bp_decode(const float *llr, int iters, uint8_t *cw, struct js8_bp *B)
{
    for (int n = 0; n < 174; n++) B->tov[n][0] = B->tov[n][1] = B->tov[n][2] = 0.f;
    int best = 999, still = 0;
    for (int it = 0; it <= iters; it++) {
        for (int n = 0; n < 174; n++) cw[n] = (llr[n] + B->tov[n][0] + B->tov[n][1] + B->tov[n][2]) < 0.f;
        int bad = js8_syndrome(cw);
        if (bad == 0) return 0;
        if (bad < best) { best = bad; still = 0; } else if (++still > 10 && it > 15) break;
        if (it == iters) break;
        for (int m = 0; m < 87; m++)
            for (int k = 0; k < 7; k++) {
                int n = JS8_MN[m][k]; if (n == 255) continue;
                float l = llr[n];
                for (int j = 0; j < 3; j++) if (JS8_NM[n][j] != m && JS8_NM[n][j] != 255) l += B->tov[n][j];
                B->toc[m][k] = js8__th(l);
            }
        for (int m = 0; m < 87; m++)
            for (int k = 0; k < 7; k++) {
                int n = JS8_MN[m][k]; if (n == 255) continue;
                float p = 1.f;
                for (int j = 0; j < 7; j++) if (j != k && JS8_MN[m][j] != 255) p *= B->toc[m][j];
                float v = js8__at2(p);
                for (int j = 0; j < 3; j++) if (JS8_NM[n][j] == m) B->tov[n][j] = v;
            }
    }
    return best;
}
static inline int js8__g(const uint8_t *row, int c) { return (row[c >> 3] >> (7 - (c & 7))) & 1; }
static inline void js8__gx(uint8_t *row, int c) { row[c >> 3] ^= (uint8_t)(0x80u >> (c & 7)); }
/* codeword -> payload + type; 1 when the CRC matches */
static int js8_cw_ok(const uint8_t *cw, uint8_t *p9, int *type)
{
    for (int i = 0; i < 9; i++) p9[i] = 0;
    for (int i = 0; i < 72; i++) if (cw[87 + i]) p9[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
    *type = cw[159] << 2 | cw[160] << 1 | cw[161];
    uint16_t c = 0; for (int i = 0; i < 12; i++) c = (uint16_t)(c << 1 | cw[162 + i]);
    return cw[159] == 0 && c == js8_crc12(p9, *type);
}
static JS8_HOT int js8_osd_decode(const float *llr, uint8_t *cw, struct js8_osd *O, int maxflips, float *dist)
{
    for (int i = 0; i < 87; i++) {
        for (int k = 0; k < 22; k++) O->g[i][k] = 0;
        js8__gx(O->g[i], 87 + i);
        for (int r = 0; r < 87; r++) if ((JS8_GEN[r][i >> 3] >> (7 - (i & 7))) & 1u) js8__gx(O->g[i], r);
    }
    for (int i = 0; i < 174; i++) { O->perm[i] = (uint8_t)i; O->rel[i] = ftx_fabsf(llr[i]); }
    for (int i = 1; i < 174; i++) {
        uint8_t p = O->perm[i]; float r = O->rel[p]; int j = i - 1;
        while (j >= 0 && O->rel[O->perm[j]] < r) { O->perm[j + 1] = O->perm[j]; j--; }
        O->perm[j + 1] = p;
    }
    uint8_t basis[87]; int nb = 0;
    for (int pi = 0; pi < 174 && nb < 87; pi++) {
        int c = O->perm[pi], piv = -1;
        for (int r = nb; r < 87; r++) if (js8__g(O->g[r], c)) { piv = r; break; }
        if (piv < 0) continue;
        if (piv != nb) for (int k = 0; k < 22; k++) { uint8_t t = O->g[piv][k]; O->g[piv][k] = O->g[nb][k]; O->g[nb][k] = t; }
        for (int r = 0; r < 87; r++) if (r != nb && js8__g(O->g[r], c)) for (int k = 0; k < 22; k++) O->g[r][k] ^= O->g[nb][k];
        basis[nb++] = (uint8_t)c;
    }
    if (nb < 87) return 0;
    uint8_t hd[174], c0[22], ct[22];
    for (int i = 0; i < 174; i++) hd[i] = llr[i] < 0.f;
    for (int k = 0; k < 22; k++) c0[k] = 0;
    for (int r = 0; r < 87; r++) if (hd[basis[r]]) for (int k = 0; k < 22; k++) c0[k] ^= O->g[r][k];
    float bestd = 1e30f; int found = 0;
    for (int f = -1; f < maxflips && f < 87; f++) {
        for (int k = 0; k < 22; k++) ct[k] = c0[k];
        if (f >= 0) { int r = 86 - f; for (int k = 0; k < 22; k++) ct[k] ^= O->g[r][k]; }
        float d = 0.f;
        for (int i = 0; i < 174; i++) if (js8__g(ct, i) != hd[i]) d += ftx_fabsf(llr[i]);
        if (d >= bestd) continue;
        uint8_t t[174], p9[9]; int ty;
        for (int i = 0; i < 174; i++) t[i] = (uint8_t)js8__g(ct, i);
        if (!js8_cw_ok(t, p9, &ty)) continue;
        bestd = d; found = 1;
        for (int i = 0; i < 174; i++) cw[i] = t[i];
    }
    *dist = bestd;
    return found;
}

/* ---------------------------------------------------------------- plausibility of a decoded frame */
static int js8_plausible(const uint8_t *p9, int type, const char *txt, int via)
{
    (void)type;
    if (via == 2 && js8_gb(p9, 0))                        /* OSD: only data frames we can read back in full       */
        for (const char *c = txt; *c; c++) if (*c == '<') return 0;
    if (!js8_gb(p9, 0)) {
        uint32_t h = js8_getn(p9, 0, 3);
        if (h != 0u && h != 3u) return 0;                 /* frame kinds we cannot read                           */
        if (via == 2 && h == 3u) {                        /* OSD: a directed frame needs a known command           */
            int cmd = (int)js8_getn(p9, 59, 5), known = 0;
            for (int i = 0; i < JS8_NCMD; i++) if (JS8_CMDS[i].n == cmd) known = 1;
            if (!known) return 0;
        }
        for (const char *c = txt; *c; c++) if (*c == '<') return 0;   /* unknown group / number                  */
        if (h == 0u) { char g[6]; if (js8_unpack_grid(js8_getn(p9, 54, 15), g) && js8_getn(p9, 54, 15) != 32767u) return 0; }
    }
    return 1;
}

/* ---------------------------------------------------------------- decode one slot */
#ifndef JS8_SNR_CAL
#define JS8_SNR_CAL 0.f
#endif
static int js8_decode(struct js8_rx *R, struct js8_work *W, struct js8_dec *out, int maxout, float f_lo, float f_hi)
{
    js8_rx_flush(R);
    const struct js8_chan *C = R->C; const struct js8_speed *S = R->S;
    const int ns = C->ns; const float fsch = C->fs / (float)C->rdec;
    W->ncand = W->nbp = W->nosd = 0;
    { float g = 0.f; int K = C->kch; float cut = C->cut / C->fs;
      for (int k = -K; k <= K; k++) g += W->chc[k + K] = js8__lp((float)k, K, cut);
      W->chsum = 0.f; for (int k = 0; k <= 2 * K; k++) { W->chc[k] /= g; W->chsum += ftx_fabsf(W->chc[k]); } }
    for (int i = 0; i < 256; i++) W->aexp[i] = ftx_expf((float)(i - 255) * 0.693147182f / 6.f);
    int nc = js8__candidates(R, W, f_lo, f_hi, 1.10f), nd = 0;
    W->ncand = nc;
    float delay = (float)S->delay_ms / 1000.f, tsym = 1.f / S->baud;
    for (int ci = 0; ci < nc && nd < maxout; ci++) {
        if (W->poll && W->poll(W->poll_arg)) break;
        float f0 = W->cand[ci].f0, fcen = f0 + 3.5f * S->baud;
        int skip = 0;
        for (int k = 0; k < nd; k++) if (ftx_fabsf(out[k].freq - f0) < 0.4f * S->baud) skip = 1;   /* decoded already  */
        if (skip) continue;
        int nz = js8__channel(R, W, fcen);
        /* coarse table: quarter-symbol steps; half-tone bins -7-2F .. +7+2F around the channel centre */
        int q = ns / 4, nsteps = nz / q; if (nsteps * JS8_NB > JS8_NA) nsteps = JS8_NA / JS8_NB;
        float pmax = 1e-30f;
        float zs2 = W->zs * W->zs * (float)ns * (float)ns;
        float ip = 1.f / zs2;
        for (int st = 0; st < nsteps; st++) {
            int t = st * q, N2 = 2 * ns;
            for (int i = 0; i < N2; i++) { W->fr[i] = 0.f; W->fi[i] = 0.f; }
            for (int i = 0; i < ns; i++) if (t + i < nz) { W->fr[i] = JS8_ZR(W, t + i); W->fi[i] = JS8_ZI(W, t + i); }
            js8_fft(W->fr, W->fi, N2);
            for (int b = 0; b < JS8_NB; b++) {
                int hb = b - JS8_NB / 2;                 /* half tones from the centre: tone k at 2k - 7 + 2 fo       */
                int idx = (hb + N2) % N2;
                float p = W->fr[idx] * W->fr[idx] + W->fi[idx] * W->fi[idx];
                if (p > pmax) pmax = p;
                W->A[st * JS8_NB + b] = js8__acode(p, ip);
            }
        }
        /* coarse search: start from -delay - 1.4 s to +2.4 s after the delay */
        int smin = (int)ftx_floorf((delay - 1.4f) * fsch / (float)q), smax = (int)((delay + 2.4f) * fsch / (float)q);
        struct { float s; int st, fo; } pk[JS8_NPK]; int npk = 0;
        for (int i = 0; i < JS8_NPK; i++) pk[i].s = 0.f;
        for (int fo = -JS8_FOFF; fo <= JS8_FOFF; fo++)
            for (int st = smin; st <= smax; st++) {
                float num = 0.f, den = 0.f; int used = 0;
                for (int b = 0; b < 3; b++)
                    for (int j = 0; j < 7; j++) {
                        int s2 = st + (36 * b + j) * 4; if (s2 < 0 || s2 >= nsteps) continue;
                        const uint8_t *row = W->A + s2 * JS8_NB; float all = 0.f;
                        int c = js8__costas(R, b, j);
                        for (int k = 0; k < 8; k++) all += W->aexp[row[JS8_NB / 2 + 2 * k - 7 + fo]];
                        float on = W->aexp[row[JS8_NB / 2 + 2 * c - 7 + fo]];
                        num += on; den += all - on; used++;
                    }
                if (used < 7 || den <= 0.f) continue;
                float sc = num / (den / 7.f);
                sc = sc * (float)used / 21.f + (1.f - (float)used / 21.f);   /* missing symbols count as noise (1.0)   */
                /* keep the best JS8_NPK peaks at least a symbol apart */
                int near = -1;
                for (int i = 0; i < npk; i++) if ((st - pk[i].st < 4 && pk[i].st - st < 4) && (fo - pk[i].fo < 2 && pk[i].fo - fo < 2)) near = i;
                if (near >= 0) { if (sc > pk[near].s) { pk[near].s = sc; pk[near].st = st; pk[near].fo = fo; } continue; }
                if (npk < JS8_NPK) { pk[npk].s = sc; pk[npk].st = st; pk[npk].fo = fo; npk++; }
                else { int lo = 0; for (int i = 1; i < npk; i++) if (pk[i].s < pk[lo].s) lo = i; if (sc > pk[lo].s) { pk[lo].s = sc; pk[lo].st = st; pk[lo].fo = fo; } }
            }
        JS8_DBG("cand %d f0 %.1f score %.2f: peaks", ci, f0, W->cand[ci].score);
        for (int pi = 0; pi < npk; pi++) JS8_DBG(" [%.2f st %d fo %d]", pk[pi].s, pk[pi].st, pk[pi].fo);
        JS8_DBG("\n");
        for (int pi = 0; pi < npk && nd < maxout; pi++) {
            if (pk[pi].s < 1.6f) continue;
            int t0 = pk[pi].st * q; float fb = 0.5f * (float)pk[pi].fo;
            /* fine: time in 2 / 1 sample steps, frequency in 1/16 tone */
            float best = js8__sync_on(R, W, nz, t0, fb);
            for (int step = q / 2 > 1 ? q / 2 : 1; step >= 1; step /= 2) {
                int moved = 1;
                while (moved) {
                    moved = 0;
                    for (int d = -1; d <= 1; d += 2) { float v = js8__sync_on(R, W, nz, t0 + d * step, fb); if (v > best) { best = v; t0 += d * step; moved = 1; } }
                }
            }
            for (int it = 0; it < 3; it++) {
                float df = 0.25f / (float)(1 << it);
                for (int d = -1; d <= 1; d += 2) { float v = js8__sync_on(R, W, nz, t0, fb + d * df); if (v > best) { best = v; fb += d * df; } }
            }
            float sync = js8__sync_fine(R, W, nz, t0, fb);
            float sig = 0.f, noi = 1.f; js8__demod(R, W, nz, t0, fb, &sig, &noi);
            JS8_DBG("   pk %d t0 %d fb %.3f sync %.2f snr %.1f\n", pi, t0, fb, sync, 10.f * ftx_log10f(sig / noi * S->baud / 2500.f));
            int via = 0, ok = 0; float dist = 0.f;
            if (js8_bp_decode(W->llr, 40, W->cw, &W->bp) == 0) { uint8_t p9[9]; int ty; if (js8_cw_ok(W->cw, p9, &ty)) { ok = 1; via = 1; } W->nbp++; }
            if (!ok && sync > 2.6f) { W->nosd++; if (js8_osd_decode(W->llr, W->cw, &W->osd, 30, &dist)) { ok = 2; via = 2; } }
            if (!ok) continue;
            int nerr = 0; for (int i = 0; i < 174; i++) if ((W->llr[i] < 0.f) != W->cw[i]) nerr++;
            if (via == 2 && nerr > 30) continue;                 /* noise: 33+ hard errors (golden OSD decodes: <= 29) */
            struct js8_dec D; int ty;
            js8_cw_ok(W->cw, D.p9, &ty); D.type = (uint8_t)ty;
            int kind = 0; js8_frame_text(D.p9, ty, D.msg, &kind); D.kind = (uint8_t)kind;
            if (!js8_plausible(D.p9, ty, D.msg, via)) continue;
            int dup = 0; for (int k = 0; k < nd; k++) { int same = 1; for (int i = 0; i < 9; i++) if (out[k].p9[i] != D.p9[i]) same = 0; if (same && out[k].type == D.type) dup = 1; }
            if (dup) continue;
            D.via = (uint8_t)via; D.nerr = (uint8_t)nerr; D.sync = sync;
            D.freq = fcen + (fb - 3.5f) * S->baud;
            D.dt = (float)t0 / fsch - delay;
            float snr = sig / noi * S->baud / 2500.f;
            D.snr = 10.f * ftx_log10f(snr > 1e-6f ? snr : 1e-6f) + JS8_SNR_CAL;
            out[nd++] = D;
            (void)tsym;
        }
    }
    return nd;
}
#endif
