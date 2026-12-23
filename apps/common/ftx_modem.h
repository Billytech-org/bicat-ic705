/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: QEX July/August 2020 (Franke, Somerville, Taylor): section 4 (Costas sync arrays, symbol layout),
 * section 5 (GFSK pulse, eq. 1-3, ramps), section 6 (candidates from spectral analysis, per-candidate synchronisation
 * in time and frequency, soft-decision demapping, BP then OSD, regenerate - estimate the complex channel gain with a
 * low-pass filter - subtract, multi-pass decoding). DSP building blocks from the textbooks: windowed-sinc polyphase
 * resampling and complex down-conversion (Lyons, Understanding DSP, 3rd ed., ch. 10 and 13), radix-2 FFT (Cooley-Tukey),
 * noncoherent M-FSK soft metrics (Proakis, Digital Communications, 4th ed., 5.4: log I0 of the envelope).
 *
 * FT8 / FT4 receiver and GFSK synthesiser. Header-only, no libc, no malloc: the caller owns the buffers.
 *   struct ftx_rx R; ftx_rx_init(&R, FTX_FT8, iq, scale, cap);   iq = 2 * cap bytes, scale = cap / 64 floats
 *   ftx_rx_feed(&R, s16, n);                                   period audio (8 kHz), from the period start
 *   n = ftx_decode(&R, &W, out, maxout, hashtab);              W: struct ftx_work (about 40 KB, static)
 *   ftx_synth_init(&S, mode, tones, f0, fs); ftx_synth_next(&S, &env) -> phase (turns, 0..1); TX audio */
#ifndef FTX_MODEM_H
#define FTX_MODEM_H
#include <stdint.h>
#include "ftx_math.h"
#include "ftx_proto.h"

#if defined(__GNUC__) && !defined(__clang__)
#define FTX_HOT __attribute__((optimize("O2")))      /* the inner loops stay fast when the app is built with -Os           */
#else
#define FTX_HOT
#endif

/* ---------------------------------------------------------------- per-mode receiver constants */
struct ftx_cfg {
    float fs_bb, fc;            /* stored complex baseband: rate, centre (Hz of the audio)                               */
    int   dnum, dden;           /* 8000 / fs_bb = dnum / dden                                                             */
    int   kfe;                  /* front-end filter half length (taps = 2 kfe + 1)                                        */
    float fe_cut;               /* front-end cut-off (Hz)                                                                 */
    int   rdec, ns;             /* baseband -> channel decimation, channel samples per symbol                             */
    int   kch;                  /* channel filter half length                                                             */
    float ch_cut;
    int   lsym, nfft;           /* baseband samples per symbol, FFT size of the average spectrum                         */
    float dt_lo, dt_hi;         /* DT search range (s, relative to 0.5 s)                                                 */
};
static const struct ftx_cfg FTX_CFG[2] = {
    { 3200.f, 1622.f, 5, 2, 40, 1600.f, 16, 32, 36, 100.f, 512, 1024, -2.5f, 2.7f },
    { 4000.f, 1642.f, 2, 1, 12, 2000.f, 12, 16, 29, 166.f, 192, 512, -1.2f, 1.6f },
};
#ifndef FTX_DBG
#define FTX_DBG(...) do { } while (0)
#endif
#define FTX_BLK 64                                  /* complex samples per stored block (one scale each)               */
#define FTX_KMAX 40

/* ---------------------------------------------------------------- radix-2 complex FFT (in place, forward) */
static void ftx_fft(float *re, float *im, int n)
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

/* windowed-sinc low-pass tap: Hamming window, half length K, cut-off fc / fs */
static float ftx__lp(float u, int K, float fcn)
{
    float x = 2.f * fcn * u, s, c, ws, wc;
    float sn = 1.f;
    if (ftx_fabsf(x) > 1e-6f) { ftx_sincos_turn(0.5f * x, &s, &c); sn = s / (FTX_PI * x); }
    ftx_sincos_turn(u / (float)(2 * K + 2), &ws, &wc);
    return 2.f * fcn * sn * (0.54f + 0.46f * wc);
}

/* ---------------------------------------------------------------- receiver state */
struct ftx_rx {
    int mode; const struct ftx_mode *M; const struct ftx_cfg *C;
    int8_t *iq; float *scale; int cap, n;           /* stored baseband: n of cap complex samples                         */
    /* front end */
    float hr[128], hi[128]; uint32_t hin;           /* mixed input history (ring) and input count                        */
    float lo_c, lo_s, lo_wc, lo_ws;                 /* local oscillator rotator                                          */
    float coef[2][2 * FTX_KMAX + 1];                /* polyphase taps: phase 0 and (FT8) phase 1/2                       */
    uint32_t nout;                                  /* outputs produced                                                  */
    float br[FTX_BLK], bi[FTX_BLK]; int bn;         /* block being collected                                             */
    float pulse[3 * 64 + 1];                        /* GFSK frequency pulse, 3 symbols at 64 points per symbol            */
};

static void ftx_pulse_table(float *p, float bt)       /* QEX eq. 3: p(t) = (erf(k BT (t/T + 0.5)) - erf(k BT (t/T - 0.5))) / 2 */
{
    const float k = 5.336446f;                      /* pi sqrt(2 / ln 2)                                                 */
    for (int i = 0; i <= 3 * 64; i++) {
        float t = (float)i / 64.f - 1.5f;
        p[i] = 0.5f * (ftx_erff(k * bt * (t + 0.5f)) - ftx_erff(k * bt * (t - 0.5f)));
    }
}

static void ftx_rx_reset(struct ftx_rx *R)
{
    R->n = 0; R->hin = 0; R->nout = 0; R->bn = 0;
    for (int i = 0; i < 128; i++) R->hr[i] = R->hi[i] = 0.f;
    R->lo_c = 1.f; R->lo_s = 0.f;
}
static void ftx_rx_init(struct ftx_rx *R, int mode, int8_t *iq, float *scale, int cap)
{
    R->mode = mode; R->M = &FTX_MODES[mode]; R->C = &FTX_CFG[mode];
    R->iq = iq; R->scale = scale; R->cap = cap;
    const struct ftx_cfg *C = R->C;
    ftx_sincos_turn(-C->fc / 8000.f, &R->lo_ws, &R->lo_wc);
    float g = 0.f;
    for (int ph = 0; ph < C->dden; ph++)
        for (int k = -C->kfe; k <= C->kfe; k++) R->coef[ph][k + C->kfe] = ftx__lp((float)k - (float)ph / (float)C->dden, C->kfe, C->fe_cut / 8000.f);
    for (int k = 0; k <= 2 * C->kfe; k++) g += R->coef[0][k];
    for (int ph = 0; ph < C->dden; ph++) for (int k = 0; k <= 2 * C->kfe; k++) R->coef[ph][k] /= g;
    ftx_pulse_table(R->pulse, R->M->bt);
    ftx_rx_reset(R);
}
static void ftx__store_block(struct ftx_rx *R)
{
    float m = 1e-12f;
    for (int i = 0; i < R->bn; i++) { float a = ftx_fabsf(R->br[i]), b = ftx_fabsf(R->bi[i]); if (a > m) m = a; if (b > m) m = b; }
    int blk = R->n / FTX_BLK; float s = m / 127.f, is = 1.f / s;
    R->scale[blk] = s;
    for (int i = 0; i < R->bn; i++) {
        R->iq[2 * (R->n + i)] = (int8_t)ftx_lrintf(R->br[i] * is);
        R->iq[2 * (R->n + i) + 1] = (int8_t)ftx_lrintf(R->bi[i] * is);
    }
    R->n += R->bn; R->bn = 0;
}
/* audio of the period (8 kHz s16 from the period start) -> stored baseband */
static void ftx_rx_feed(struct ftx_rx *R, const int16_t *x, int nx)
{
    const struct ftx_cfg *C = R->C;
    for (int i = 0; i < nx; i++) {
        if (R->n + R->bn >= R->cap) return;
        float v = (float)x[i] * (1.f / 32768.f);
        uint32_t w = R->hin & 127u;
        R->hr[w] = v * R->lo_c; R->hi[w] = v * R->lo_s;
        float t = R->lo_c * R->lo_wc - R->lo_s * R->lo_ws; R->lo_s = R->lo_c * R->lo_ws + R->lo_s * R->lo_wc; R->lo_c = t;
        if ((R->hin & 1023u) == 0) { float a = 1.5f - 0.5f * (R->lo_c * R->lo_c + R->lo_s * R->lo_s); R->lo_c *= a; R->lo_s *= a; }
        R->hin++;
        /* output m sits at input time m * dnum / dden; it needs inputs up to floor(that) + kfe */
        for (;;) {
            uint32_t num = R->nout * (uint32_t)C->dnum, c0 = num / (uint32_t)C->dden; int ph = (int)(num % (uint32_t)C->dden);
            if (c0 + (uint32_t)C->kfe + (ph ? 1u : 0u) >= R->hin) break;
            float yr = 0.f, yi = 0.f;
            const float *h = R->coef[ph];
            /* tap k (index k + kfe) multiplies input c0 + k (phase: u = k - ph/dden) */
            for (int k = -C->kfe; k <= C->kfe; k++) {
                int64_t j = (int64_t)c0 + k;
                if (j < 0) continue;
                uint32_t q = (uint32_t)j & 127u;
                yr += h[k + C->kfe] * R->hr[q]; yi += h[k + C->kfe] * R->hi[q];
            }
            R->br[R->bn] = yr; R->bi[R->bn] = yi; R->bn++; R->nout++;
            if (R->bn == FTX_BLK) ftx__store_block(R);
        }
    }
}
static void ftx_rx_flush(struct ftx_rx *R) { if (R->bn && R->n + R->bn <= R->cap) ftx__store_block(R); }
static inline void ftx__bb(const struct ftx_rx *R, int i, float *re, float *im)
{
    if (i < 0 || i >= R->n) { *re = *im = 0.f; return; }
    float s = R->scale[i / FTX_BLK];
    *re = (float)R->iq[2 * i] * s; *im = (float)R->iq[2 * i + 1] * s;
}

/* ---------------------------------------------------------------- decoder work area */
#define FTX_NZ 3072                                 /* channel samples: FT8 46720 / 16 = 2920, FT4 30000 / 12 = 2500     */
#define FTX_NG 216                                  /* gain steps of the subtraction: FT8 160, FT4 212                    */
#define FTX_NX 640                                  /* demodulated tones: FT8 79 x 8, FT4 105 x 4                         */
#define FTX_NA 5120                                 /* coarse table: FT8 182 x 23, FT4 312 x 15                            */
#define FTX_NPK 3                                   /* coarse peaks tried per candidate                                   */
#define FTX_FOFF 2                                  /* coarse search: +-2 tones around the candidate                      */
#define FTX_NBIN 1024
#define FTX_MAXCAND 160
struct ftx_cand { float f0, score; };
struct ftx_dec {                                    /* one decode                                                         */
    char msg[40]; float snr, dt, freq, sync, ps, snr_exact; uint8_t via, nerr;
};
/* The caller owns the channel buffer (int16 I/Q, 2 * FTX_NZ; the apps put it in the heap next to the baseband).
 * The rest is scratch, shared between the candidate search (spectrum) and the per-candidate work. */
struct ftx_work {
    int16_t *z; float zs;                           /* candidate channel: value = z * zs                                  */
    union {
        struct { float pr[FTX_NBIN], pi[FTX_NBIN], avg[FTX_NBIN], nf[FTX_NBIN]; };      /* average spectrum phase    */
        struct {                                                                        /* per-candidate phase       */
            uint8_t A[FTX_NA];                      /* half-symbol x half-tone powers, 1/6 octave log code (coarse sync)  */
            float fr64[64], fi64[64];               /* coarse FFT                                                         */
            float xr[FTX_NX], xi[FTX_NX];           /* demodulated symbols: [symbol * ntones + tone]                      */
            float g[6][FTX_NG];                     /* subtraction gains                                                  */
            struct ftx_bp bp; struct ftx_osd osd;
        };
    };
    float aexp[256];                                /* A code -> power                                                    */
    struct ftx_cand cand[FTX_MAXCAND];
    float llr[174]; uint8_t cw[174];
    float chc[2 * 48 + 1], chsum;                   /* channel filter, sum |h|                                            */
    int (*poll)(void *); void *poll_arg;            /* called between candidates: 1 = stop decoding                       */
    int ncand_tried, nbp, nosd;                     /* statistics                                                         */
};
#define FTX_ZR(W, t) ((float)(W)->z[2 * (t)] * (W)->zs)
#define FTX_ZI(W, t) ((float)(W)->z[2 * (t) + 1] * (W)->zs)
/* power -> 1/6-octave code relative to the channel's full scale (ip = 1 / full-scale power): 255 = full scale */
static inline uint8_t ftx__acode(float p, float ip) { float l = ftx_logf(p * ip + 1e-30f) * 1.44269504f * 6.f + 255.f; return (uint8_t)(l < 0.f ? 0 : l > 255.f ? 255 : (int)(l + 0.5f)); }

/* ---------------------------------------------------------------- average spectrum and candidates */
static float ftx__sel(float *v, int n, int k)       /* k-th smallest (partial selection, destroys order)                  */
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float p = v[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j) { while (v[i] < p) i++; while (v[j] > p) j--; if (i <= j) { float t = v[i]; v[i] = v[j]; v[j] = t; i++; j--; } }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return v[k];
}
/* average spectrum (Hann, half-overlapped symbol windows) -> W->avg, and its floor -> W->nf (centred bin order);
 * returns the number of frames; *pb0 / *pb1 = the centred bin range covered */
static int ftx__spectrum(const struct ftx_rx *R, struct ftx_work *W, float f_lo, float f_hi, int *pb0, int *pb1, int qpct, int sg)
{
    const struct ftx_cfg *C = R->C; const struct ftx_mode *M = R->M;
    int N = C->nfft, L = C->lsym;
    for (int k = 0; k < N; k++) W->avg[k] = 0.f;
    int frames = 0;
    for (int s = 0; s + L <= R->n; s += L / 2, frames++) {
        for (int i = 0; i < N; i++) { W->pr[i] = 0.f; W->pi[i] = 0.f; }
        for (int i = 0; i < L; i++) {
            float re, im, ws, wc; ftx__bb(R, s + i, &re, &im);
            ftx_sincos_turn((float)i / (float)L, &ws, &wc);
            float w = 0.5f - 0.5f * wc;
            W->pr[i] = re * w; W->pi[i] = im * w;
        }
        ftx_fft(W->pr, W->pi, N);
        for (int k = 0; k < N; k++) W->avg[k] += W->pr[k] * W->pr[k] + W->pi[k] * W->pi[k];
    }
    if (!frames) return 0;
    /* noise floor: 30 % quantile of segments of 32 bins, linear between segment centres (in frequency order) */
    float bw = C->fs_bb / (float)N;
    int b0 = (int)((f_lo - 40.f - C->fc) / bw) + N / 2, b1 = (int)((f_hi + 8 * M->df + 40.f - C->fc) / bw) + N / 2;   /* index in "centred" order */
    if (b0 < 0) b0 = 0;
    if (b1 > N) b1 = N;
    float *cen = W->pr, *seg = W->pi; int ns = 0;
    for (int s = b0; s < b1; s += sg) {
        int e = s + sg > b1 ? b1 : s + sg, m = 0;
        for (int b = s; b < e; b++) seg[m++] = W->avg[(b - N / 2 + N) % N];
        cen[ns++] = ftx__sel(seg, m, m * qpct / 100);
    }
    float pk = 0.f; for (int k = 0; k < N; k++) if (W->avg[k] > pk) pk = W->avg[k];
    for (int i = 0; i < ns; i++) if (cen[i] < pk * 1e-9f + 1e-30f) cen[i] = pk * 1e-9f + 1e-30f;   /* noise-free input */
    for (int b = b0; b < b1; b++) {
        float x = (float)(b - b0 - sg / 2) / (float)sg; int i = (int)ftx_floorf(x); float fr = x - (float)i;
        float v = i < 0 ? cen[0] : i >= ns - 1 ? cen[ns - 1] : cen[i] * (1.f - fr) + cen[i + 1] * fr;
        W->nf[b] = v;                               /* nf in centred order                                               */
    }
    *pb0 = b0; *pb1 = b1;
    return frames;
}
static int ftx__candidates(const struct ftx_rx *R, struct ftx_work *W, float f_lo, float f_hi, float thr)
{
    const struct ftx_cfg *C = R->C; const struct ftx_mode *M = R->M;
    int N = C->nfft, b0, b1;
    if (!ftx__spectrum(R, W, f_lo, f_hi, &b0, &b1, 30, 32)) return 0;
    float bw = C->fs_bb / (float)N;
    /* comb: sum over the tones, relative to the floor */
    float spb = M->df / bw; int nc = 0;
    float *comb = W->pr;                            /* reuse: comb in centred order                                       */
    for (int b = b0; b < b1; b++) {
        float s = 0.f, nfl = 0.f;
        for (int k = 0; k < M->ntones; k++) {
            float x = (float)b + (float)k * spb; int i = (int)x; float fr = x - (float)i;
            if (i + 1 >= b1) { s = 0.f; break; }
            s += W->avg[(i - N / 2 + N) % N] * (1.f - fr) + W->avg[(i + 1 - N / 2 + N) % N] * fr;
            nfl += W->nf[i];
        }
        comb[b] = nfl > 0.f ? s / nfl : 0.f;
    }
    int w = (int)(spb * 0.5f + 0.5f); if (w < 1) w = 1;
    for (int b = b0 + w; b < b1 - w; b++) {
        float f = C->fc + (float)(b - N / 2) * bw;
        if (f < f_lo - 0.5f * bw || f > f_hi + 0.5f * bw) continue;
        float v = comb[b]; int mx = 1;
        for (int d = -w; d <= w; d++) if (d && comb[b + d] > v) { mx = 0; break; }
        if (!mx || v < thr) continue;
        /* parabolic interpolation of the peak */
        float l = comb[b - 1], r = comb[b + 1], den = l - 2.f * v + r, off = den < 0.f ? 0.5f * (l - r) / den : 0.f;
        if (off > 0.5f) off = 0.5f;
        if (off < -0.5f) off = -0.5f;
        struct ftx_cand c = { f + off * bw, v };
        if (nc < FTX_MAXCAND) W->cand[nc++] = c;
        else { int lo = 0; for (int i = 1; i < nc; i++) if (W->cand[i].score < W->cand[lo].score) lo = i; if (W->cand[lo].score < v) W->cand[lo] = c; }
    }
    for (int i = 1; i < nc; i++) { struct ftx_cand c = W->cand[i]; int j = i - 1; while (j >= 0 && W->cand[j].score < c.score) { W->cand[j + 1] = W->cand[j]; j--; } W->cand[j + 1] = c; }
    return nc;
}

/* noise density (power per Hz of the stored complex baseband) at audio frequency f, from the floor of the last
 * ftx__spectrum(..., 20): the 20 % quantile of a 32-bin segment of averaged Hann periodograms, de-biased */
#ifndef FTX_SNR_SEG
#define FTX_SNR_SEG 64
#endif
#ifndef FTX_Q20
#define FTX_Q20 0.904f
#endif                              /* 20 % quantile of a noise segment / its mean (calibrated on the golden snr set) */
#ifndef FTX_SNR_CAL
#define FTX_SNR_CAL 0.f
#endif

static float ftx__density(const struct ftx_rx *R, const struct ftx_work *W, int frames, float f)
{
    const struct ftx_cfg *C = R->C; int N = C->nfft, L = C->lsym;
    int b = ftx_lrintf((f - C->fc) / (C->fs_bb / (float)N)) + N / 2; if (b < 0) b = 0; if (b >= N) b = N - 1;
    float w2 = 0.375f * (float)L;                   /* sum of the squared Hann window                                    */
    return W->nf[b] / ((float)frames * FTX_Q20 * w2 * C->fs_bb);
}

/* ---------------------------------------------------------------- one candidate: channel, sync, demod */
static FTX_HOT int ftx__channel(const struct ftx_rx *R, struct ftx_work *W, float fcen)   /* -> W->z; returns samples */
{
    const struct ftx_cfg *C = R->C;
    int K = C->kch, D = C->rdec, nz = R->n / D;
    if (nz > FTX_NZ) nz = FTX_NZ;
    float ws, wc; ftx_sincos_turn(-(fcen - C->fc) / C->fs_bb, &ws, &wc);
    /* mixing phase for input sample j: rotator started at j = -K */
    float c0, s0; ftx_sincos_turn(-(fcen - C->fc) / C->fs_bb * (float)(-K), &s0, &c0);
    float hr[128], hi[128];                         /* ring of mixed inputs                                               */
    float smax = 1e-30f; for (int b = 0; b * FTX_BLK < R->n; b++) if (R->scale[b] > smax) smax = R->scale[b];
    W->zs = smax * 127.f * W->chsum * 1.42f / 32000.f; float izs = 1.f / W->zs;   /* worst case of the filter output */
    int j = -K, out = 0;
    float lc = c0, ls = s0;
    while (out < nz) {
        int need = out * D + K;                     /* output 'out' centred on input out*D                                */
        while (j <= need) {
            float re, im; ftx__bb(R, j, &re, &im);
            int q = (j + 1024 * 128) & 127;
            hr[q] = re * lc - im * ls; hi[q] = re * ls + im * lc;
            float t = lc * wc - ls * ws; ls = lc * ws + ls * wc; lc = t;
            if ((j & 511) == 0) { float a = 1.5f - 0.5f * (lc * lc + ls * ls); lc *= a; ls *= a; }
            j++;
        }
        float yr = 0.f, yi = 0.f; int c = out * D;
        for (int k = -K; k <= K; k++) { int q = (c + k + 1024 * 128) & 127; yr += W->chc[k + K] * hr[q]; yi += W->chc[k + K] * hi[q]; }
        W->z[2 * out] = (int16_t)ftx_lrintf(yr * izs); W->z[2 * out + 1] = (int16_t)ftx_lrintf(yi * izs); out++;
    }
    return nz;
}
/* complex DFT of one symbol window at tone k + frac (bins of the channel's ns-point grid) */
static inline FTX_HOT void ftx__dft(const struct ftx_work *W, int nz, int t, int ns, float bin, float *or_, float *oi)
{
    float ws, wc; ftx_sincos_turn(-bin / (float)ns, &ws, &wc);
    float cr = 1.f, ci = 0.f, ar = 0.f, ai = 0.f;
    for (int n = 0; n < ns; n++, t++) {
        if (t >= 0 && t < nz) { float zr = FTX_ZR(W, t), zi = FTX_ZI(W, t); ar += zr * cr - zi * ci; ai += zr * ci + zi * cr; }
        float x = cr * wc - ci * ws; ci = cr * ws + ci * wc; cr = x;
    }
    *or_ = ar; *oi = ai;
}
/* sync score at sample t0 (start of symbol 0), frequency offset fb (bins): Costas power / mean other-tone power */
static float ftx__sync_on(const struct ftx_rx *R, const struct ftx_work *W, int nz, int t0, float fb)   /* Costas power only */
{
    const struct ftx_mode *M = R->M; int ns = R->C->ns; float num = 0.f;
    for (int b = 0; b < M->nsync_blk; b++)
        for (int j = 0; j < M->sync_len; j++) {
            int t = t0 + (M->sync_pos[b] + j) * ns;
            if (t < 0 || t + ns > nz) continue;
            float re, im; ftx__dft(W, nz, t, ns, (float)ftx_sync_tone(R->mode, b, j) - 0.5f * (float)(M->ntones - 1) + fb, &re, &im);
            num += re * re + im * im;
        }
    return num;
}
static float ftx__sync_fine(const struct ftx_rx *R, const struct ftx_work *W, int nz, int t0, float fb)
{
    const struct ftx_mode *M = R->M; int ns = R->C->ns;
    float num = 0.f, den = 0.f; int used = 0;
    for (int b = 0; b < M->nsync_blk; b++)
        for (int j = 0; j < M->sync_len; j++) {
            int t = t0 + (M->sync_pos[b] + j) * ns;
            if (t < 0 || t + ns > nz) continue;
            int c = ftx_sync_tone(R->mode, b, j); float all = 0.f, on = 0.f;
            for (int k = 0; k < M->ntones; k++) {
                float re, im; ftx__dft(W, nz, t, ns, (float)k - 0.5f * (float)(M->ntones - 1) + fb, &re, &im);
                float p = re * re + im * im; all += p; if (k == c) on = p;
            }
            num += on; den += all - on; used++;
        }
    if (used < 3 || den <= 0.f) return 0.f;
    return num / (den / (float)(M->ntones - 1));
}

/* power in the known tones over the whole transmission at fractional start t (channel samples) and offset fb */
static float ftx__known_power(const struct ftx_rx *R, struct ftx_work *W, int nz, float t, float fb, const uint8_t *tones)
{
    const struct ftx_mode *M = R->M; int ns = R->C->ns; float p = 0.f;
    int ti = (int)ftx_floorf(t); float fr = t - (float)ti;
    for (int s = 0; s < M->nn; s++) {
        int a = ti + s * ns; if (a < 0 || a + ns + 1 > nz) continue;
        float bin = (float)tones[s] - 0.5f * (float)(M->ntones - 1) + fb, r0, i0, r1, i1;
        ftx__dft(W, nz, a, ns, bin, &r0, &i0); ftx__dft(W, nz, a + 1, ns, bin, &r1, &i1);
        /* the window one sample later is phase-advanced by the tone: undo before interpolating */
        float ws, wc; ftx_sincos_turn(-bin / (float)ns, &ws, &wc);   /* undo e^{+j 2 pi bin / ns}                 */
        float r1u = r1 * wc - i1 * ws, i1u = r1 * ws + i1 * wc;
        float re = r0 + (r1u - r0) * fr, im = i0 + (i1u - i0) * fr;
        p += re * re + im * im;
    }
    return p;
}
static float ftx__parab(float l, float c, float r) { float d = l - 2.f * c + r; if (d >= 0.f) return 0.f; float x = 0.5f * (l - r) / d; return x > 0.5f ? 0.5f : x < -0.5f ? -0.5f : x; }

/* noncoherent soft metric: log I0(x) */
static inline float ftx__logi0(float x) { return x < 2.f ? x * x * 0.25f - x * x * x * x / 64.f : x - 0.5f * ftx_logf(FTX_2PI * x) + 0.125f / x; }

/* demodulate at (t0, fb) -> llr[174]; returns the signal / noise per bin estimate (linear) */
static float ftx__demod(const struct ftx_rx *R, struct ftx_work *W, int nz, int t0, float fb, float *sig, float *noi)
{
    const struct ftx_mode *M = R->M; int ns = R->C->ns, nt = M->ntones;
    for (int s = 0; s < M->nn; s++)
        for (int k = 0; k < nt; k++) ftx__dft(W, nz, t0 + s * ns, ns, (float)k - 0.5f * (float)(M->ntones - 1) + fb, &W->xr[s * nt + k], &W->xi[s * nt + k]);
    /* amplitude and noise from the data symbols: strongest tone vs the rest */
    int nd = 174 / M->bits; float smax = 0.f, srest = 0.f; int cnt = 0;
    for (int d = 0; d < nd; d++) {
        int s = ftx_data_pos(R->mode, d); float mx = 0.f, tot = 0.f;
        int t = t0 + s * ns; if (t < 0 || t + ns > nz) continue;
        for (int k = 0; k < nt; k++) { float p = W->xr[s * nt + k] * W->xr[s * nt + k] + W->xi[s * nt + k] * W->xi[s * nt + k]; tot += p; if (p > mx) mx = p; }
        smax += mx; srest += tot - mx; cnt++;
    }
    if (!cnt) return 0.f;
    float n0 = srest / (float)(cnt * (nt - 1)) + 1e-20f;                  /* noise power per bin                       */
    float a2 = smax / (float)cnt - n0; if (a2 < 0.1f * n0) a2 = 0.1f * n0; /* signal power                             */
    float a = ftx_sqrtf(a2);
    *sig = a2; *noi = n0;
    for (int d = 0; d < nd; d++) {
        int s = ftx_data_pos(R->mode, d), t = t0 + s * ns;
        float mu[8];
        if (t < 0 || t + ns > nz) { for (int j = 0; j < M->bits; j++) W->llr[d * M->bits + j] = 0.f; continue; }
        for (int k = 0; k < nt; k++) mu[k] = ftx__logi0(2.f * a * ftx_sqrtf(W->xr[s * nt + k] * W->xr[s * nt + k] + W->xi[s * nt + k] * W->xi[s * nt + k]) / n0);
        for (int j = 0; j < M->bits; j++) {
            float m0 = -1e30f, m1 = -1e30f;
            for (int v = 0; v < nt; v++) {        /* bits value v -> tone gray[v]                                       */
                int tone = nt == 8 ? FTX_GRAY8[v] : FTX_GRAY4[v];
                int bit = (v >> (M->bits - 1 - j)) & 1;
                float m = mu[tone];
                if (bit) { m1 = m1 > m ? m1 + ftx_logf(1.f + ftx_expf(m - m1)) : m + ftx_logf(1.f + ftx_expf(m1 - m)); }
                else     { m0 = m0 > m ? m0 + ftx_logf(1.f + ftx_expf(m - m0)) : m + ftx_logf(1.f + ftx_expf(m0 - m)); }
            }
            W->llr[d * M->bits + j] = m0 - m1;
        }
    }
    return a2 / n0;
}

/* ---------------------------------------------------------------- GFSK reference and subtraction */
struct ftx_synth {                                  /* phase generator, also the TX modulator                            */
    const float *pulse; const uint8_t *tones; int nn, sps, n, total, ramp; float f0, fs, df, ph, toff;
};
static void ftx_synth_init(struct ftx_synth *S, const struct ftx_rx *R_or_null, const float *pulse, int mode, const uint8_t *tones, float f0, float fs)
{
    (void)R_or_null;
    const struct ftx_mode *M = &FTX_MODES[mode];
    S->pulse = pulse; S->tones = tones; S->nn = M->nn; S->f0 = f0; S->fs = fs; S->df = M->df;
    S->sps = (int)(M->tsym * fs + 0.5f); S->n = 0; S->total = S->nn * S->sps; S->ph = 0.f;
    S->ramp = mode == FTX_FT8 ? S->sps / 8 : S->sps; S->toff = 0.f;
}
/* next sample: returns the phase (turns, 0..1) and the envelope 0..1 */
static FTX_HOT float ftx_synth_next(struct ftx_synth *S, float *env)
{
    int n = S->n++;
    float tn = (float)n - S->toff, ts = (tn + 0.5f) / (float)S->sps;   /* time in symbols (toff: start, samples) */
    int s = (int)ts; float fd = 0.f;
    for (int q = s - 1; q <= s + 1; q++) {
        if (q < 0 || q >= S->nn) { /* dummy symbols before / after hold the first / last tone */
            int qq = q < 0 ? 0 : S->nn - 1; float u = ts - (float)q;   /* pulse centred at q + 0.5                  */
            float x = (u - 0.5f + 1.5f) * 64.f; int i = (int)x; if (i < 0 || i >= 3 * 64) continue;
            float pv = S->pulse[i] + (S->pulse[i + 1] - S->pulse[i]) * (x - (float)i);
            fd += (float)S->tones[qq] * pv; continue;
        }
        float u = ts - (float)q;
        float x = (u - 0.5f + 1.5f) * 64.f; int i = (int)x; if (i < 0 || i >= 3 * 64) continue;
        float pv = S->pulse[i] + (S->pulse[i + 1] - S->pulse[i]) * (x - (float)i);
        fd += (float)S->tones[q] * pv;
    }
    float ph = S->ph;
    S->ph += (S->f0 + fd * S->df) / S->fs; S->ph -= ftx_floorf(S->ph);
    float e = 1.f;
    if (tn < 0.f || tn > (float)(S->total - 1)) e = 0.f;
    else if (tn < (float)S->ramp) { float s2, c2; ftx_sincos_turn(0.5f * tn / (float)S->ramp, &s2, &c2); e = 0.5f - 0.5f * c2; }
    else if (tn > (float)(S->total - 1 - S->ramp)) { float s2, c2; ftx_sincos_turn(0.5f * ((float)(S->total - 1) - tn) / (float)S->ramp, &s2, &c2); e = 0.5f - 0.5f * c2; }
    *env = e;
    return ph;
}
/* subtract the decoded signal (tones, tone-0 frequency f0, start at baseband sample i0) from the stored baseband */
#ifndef FTX_GAIN_SYM
#define FTX_GAIN_SYM 1                              /* gain estimate: blocks of half a symbol x this               */
#endif
#ifndef FTX_GSMOOTH
#define FTX_GSMOOTH 4                               /* gain smoothing: +- blocks (triangular)                      */
#endif
static void ftx__subtract(struct ftx_rx *R, struct ftx_work *W, const uint8_t *tones, float f0, float i0)
{
    const struct ftx_cfg *C = R->C;
    struct ftx_synth S; ftx_synth_init(&S, R, R->pulse, R->mode, tones, f0 - C->fc, C->fs_bb);
    int st = (int)ftx_floorf(i0), len = S.total + 1, hw = C->lsym * FTX_GAIN_SYM / 2;
    S.toff = i0 - (float)st;   /* gain filter: moving average over one symbol     */
    /* reference r[n] for n = st .. st + len - 1 into W->zr/zi in chunks would need len floats; we instead generate on the
     * fly twice: pass 1 accumulates the windowed gain at block resolution (one gain per 'hw' samples, interpolated) */
    int ng = len / hw + 2; if (ng > FTX_NG) ng = FTX_NG;
    float *gr = W->g[0], *gi = W->g[1], *gw = W->g[2];
    for (int g = 0; g < ng; g++) { gr[g] = gi[g] = gw[g] = 0.f; }
    for (int n = 0; n < len; n++) {
        float e, ph = ftx_synth_next(&S, &e), sn, cs;
        ftx_sincos_turn(ph, &sn, &cs);
        float rr = e * cs, ri = e * sn, xr, xi; ftx__bb(R, st + n, &xr, &xi);
        int g = n / hw; if (g >= ng) g = ng - 1;
        gr[g] += xr * rr + xi * ri; gi[g] += xi * rr - xr * ri; gw[g] += rr * rr + ri * ri;   /* s * conj(r)        */
    }
    for (int g = 0; g < ng; g++) if (gw[g] > 0.f) { gr[g] /= gw[g]; gi[g] /= gw[g]; }
    /* smooth: remove the mean phase step between blocks (residual frequency error), triangular average over
     * +-FTX_GSMOOTH blocks weighted by the reference energy, put the phase step back */
    { float rr = 0.f, ri = 0.f;
      for (int g = 0; g + 1 < ng; g++) if (gw[g] > 0.f && gw[g + 1] > 0.f) { rr += gr[g + 1] * gr[g] + gi[g + 1] * gi[g]; ri += gi[g + 1] * gr[g] - gr[g + 1] * gi[g]; }
      float m = ftx_sqrtf(rr * rr + ri * ri), cr = m > 0.f ? rr / m : 1.f, ci = m > 0.f ? ri / m : 0.f;   /* e^{j phi} */
      float *tr = W->g[3], *ti = W->g[4], *tw = W->g[5];
      float pr = 1.f, pi = 0.f;                                          /* e^{-j phi g}                             */
      for (int g = 0; g < ng; g++) { tr[g] = gr[g] * pr - gi[g] * pi; ti[g] = gr[g] * pi + gi[g] * pr; tw[g] = gw[g];
          float x = pr * cr + pi * ci; pi = pi * cr - pr * ci; pr = x; }
      pr = 1.f; pi = 0.f;
      for (int g = 0; g < ng; g++) {
          float ar = 0.f, ai = 0.f, aw = 0.f;
          for (int k = -FTX_GSMOOTH; k <= FTX_GSMOOTH; k++) { int q = g + k; if (q < 0 || q >= ng || tw[q] <= 0.f) continue;
              float w = (float)(FTX_GSMOOTH + 1 - (k < 0 ? -k : k)) * tw[q]; ar += w * tr[q]; ai += w * ti[q]; aw += w; }
          if (aw > 0.f) { ar /= aw; ai /= aw; }
          gr[g] = ar * pr - ai * pi; gi[g] = ar * pi + ai * pr;          /* x e^{+j phi g}                          */
          float x = pr * cr - pi * ci; pi = pr * ci + pi * cr; pr = x;
      } }
    ftx_synth_init(&S, R, R->pulse, R->mode, tones, f0 - C->fc, C->fs_bb); S.toff = i0 - (float)st;
    /* pass 2: subtract, block by block (requantise each touched block) */
    int bfirst = st < 0 ? 0 : st / FTX_BLK, blast = (st + len - 1) / FTX_BLK;
    if (blast >= (R->n + FTX_BLK - 1) / FTX_BLK) blast = (R->n + FTX_BLK - 1) / FTX_BLK - 1;
    int n = 0;
    for (int b = bfirst; b <= blast; b++) {
        float br[FTX_BLK], bi[FTX_BLK]; int i0b = b * FTX_BLK, cnt = 0;
        for (int i = 0; i < FTX_BLK && i0b + i < R->n; i++, cnt++) ftx__bb(R, i0b + i, &br[i], &bi[i]);
        for (int i = 0; i < cnt; i++) {
            int a = i0b + i; if (a < st || a >= st + len) continue;
            while (n < a - st) { float e; ftx_synth_next(&S, &e); n++; }
            float e, ph = ftx_synth_next(&S, &e), sn, cs; n++;
            ftx_sincos_turn(ph, &sn, &cs);
            float rr = e * cs, ri = e * sn;
            float x = (float)(a - st) / (float)hw - 0.5f; int g = (int)ftx_floorf(x); float fr = x - (float)g;
            float g0r, g0i, g1r, g1i;
            if (g < 0) { g0r = g1r = gr[0]; g0i = g1i = gi[0]; }
            else if (g >= ng - 1) { g0r = g1r = gr[ng - 1]; g0i = g1i = gi[ng - 1]; }
            else { g0r = gr[g]; g0i = gi[g]; g1r = gr[g + 1]; g1i = gi[g + 1]; }
            float Gr = g0r + (g1r - g0r) * fr, Gi = g0i + (g1i - g0i) * fr;
            br[i] -= Gr * rr - Gi * ri; bi[i] -= Gr * ri + Gi * rr;
        }
        float m = 1e-12f;
        for (int i = 0; i < cnt; i++) { float x1 = ftx_fabsf(br[i]), x2 = ftx_fabsf(bi[i]); if (x1 > m) m = x1; if (x2 > m) m = x2; }
        float s = m / 127.f, is = 1.f / s; R->scale[b] = s;
        for (int i = 0; i < cnt; i++) { R->iq[2 * (i0b + i)] = (int8_t)ftx_lrintf(br[i] * is); R->iq[2 * (i0b + i) + 1] = (int8_t)ftx_lrintf(bi[i] * is); }
    }
}

/* Reported SNR = measured SNR + the offset a half-tone x half-symbol waterfall grid shows (from the period start, at
 * multiples of df / 2 in frequency): the receiver this one replaces reported its SNR that way, so the reports stay
 * comparable. Black-box fit to its output on the golden vectors (u = signed grid offset in steps, -0.5..0.5). */
static const float FTX_GRID_BIAS[2][6] = {
    { 0.6755f, -4.5752f, -3.3870f, 4.7123f, -0.8334f, 4.9503f },     /* FT8: fitted 2026-12-04, 463 decodes, resid sd 0.26 dB */
    { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f },                                 /* FT4: see ft4.c (sync-score report)                     */
};
static float ftx__grid_bias(int mode, float f, float dt)
{
    const struct ftx_mode *M = &FTX_MODES[mode]; const float *c = FTX_GRID_BIAS[mode];
    float uf = f / (0.5f * M->df), ut = (dt + 0.5f) / (0.5f * M->tsym);
    uf -= ftx_floorf(uf + 0.5f); ut -= ftx_floorf(ut + 0.5f);
    float f2 = uf * uf, t2 = ut * ut;
    return c[0] + c[1] * f2 + c[2] * t2 + c[3] * f2 * f2 + c[4] * t2 * t2 + c[5] * f2 * t2;
}

/* energy of the channel captured by the GFSK reference (tones, start t in channel samples, tone-0 offset fb in tones),
 * coherent over half symbols: the quantity the subtraction removes; sharp in time, used to place the reference */
static float ftx__ref_energy(const struct ftx_rx *R, const struct ftx_work *W, int nz, float t, float fb, const uint8_t *tones)
{
    const struct ftx_mode *M = R->M; int ns = R->C->ns, h = ns / 2;
    struct ftx_synth S; ftx_synth_init(&S, R, R->pulse, R->mode, tones, (fb - 0.5f * (float)(M->ntones - 1)) * M->df, R->C->fs_bb / (float)R->C->rdec);
    int st = (int)ftx_floorf(t); S.toff = t - (float)st;
    float J = 0.f, ar = 0.f, ai = 0.f;
    for (int n = 0; n <= S.total; n++) {
        float e, ph = ftx_synth_next(&S, &e), sn, cs; int z = st + n;
        if (z >= 0 && z < nz && e > 0.f) { ftx_sincos_turn(ph, &sn, &cs); float zr = FTX_ZR(W, z), zi = FTX_ZI(W, z); ar += e * (zr * cs + zi * sn); ai += e * (zi * cs - zr * sn); }
        if ((n + 1) % h == 0) { J += ar * ar + ai * ai; ar = ai = 0.f; }
    }
    return J + ar * ar + ai * ai;
}

/* ---------------------------------------------------------------- the decoder */
struct ftx_opts { float f_lo, f_hi; int max_pass, bp_iters, osd; float min_sync, comb_thr; };
static const struct ftx_opts FTX_OPTS_DEFAULT = { 200.f, 3000.f, 3, 40, 1, 1.6f, 1.12f };

static int ftx_decode(struct ftx_rx *R, struct ftx_work *W, struct ftx_dec *out, int maxout, struct ftx_hashtab *ht, const struct ftx_opts *o)
{
    const struct ftx_mode *M = R->M; const struct ftx_cfg *C = R->C;
    if (!o) o = &FTX_OPTS_DEFAULT;
    ftx_rx_flush(R);
    for (int k = -C->kch; k <= C->kch; k++) W->chc[k + C->kch] = ftx__lp((float)k, C->kch, C->ch_cut / C->fs_bb);
    { float g = 0.f; for (int k = 0; k <= 2 * C->kch; k++) g += W->chc[k]; for (int k = 0; k <= 2 * C->kch; k++) W->chc[k] /= g; }
    W->chsum = 0.f; for (int k = 0; k <= 2 * C->kch; k++) W->chsum += ftx_fabsf(W->chc[k]);
    for (int i = 0; i < 256; i++) W->aexp[i] = ftx_expf(((float)i - 255.f) / 6.f * 0.693147182f);
    int nout = 0, ns = C->ns, nt = M->ntones;
    float fs_c = C->fs_bb / (float)C->rdec;
    W->ncand_tried = W->nbp = W->nosd = 0;
    for (int pass = 0; pass < o->max_pass; pass++) {
        int nc = ftx__candidates(R, W, o->f_lo, o->f_hi + 60.f, o->comb_thr), newd = 0;   /* a little past f_hi: subtract neighbours */
        for (int ci = 0; ci < nc && nout < maxout; ci++) {
            if (W->poll && W->poll(W->poll_arg)) return nout;
            float f0 = W->cand[ci].f0, fcen = f0 + 0.5f * (float)(nt - 1) * M->df;
            W->ncand_tried++;
            int nz = ftx__channel(R, W, fcen);
            /* coarse: half-symbol time steps x half-tone frequency steps, one zero-padded FFT per step */
            int h = ns / 2, nfc = 2 * ns, nb = 2 * (nt + 2 * FTX_FOFF) - 1, b_lo = -(nb / 2);
            int nh = nz / h - 1; if (nh * nb > FTX_NA) nh = FTX_NA / nb;
            float fsc = (float)ns * 32767.f * 1.4143f * W->zs, ipf = 1.f / (fsc * fsc);
            for (int t = 0; t < nh; t++) {
                for (int i = 0; i < nfc; i++) { int z = t * h + i; int ok = i < ns && z < nz; W->fr64[i] = ok ? FTX_ZR(W, z) : 0.f; W->fi64[i] = ok ? FTX_ZI(W, z) : 0.f; }
                ftx_fft(W->fr64, W->fi64, nfc);
                for (int b = 0; b < nb; b++) { int k = (b + b_lo + nfc) % nfc; W->A[t * nb + b] = ftx__acode(W->fr64[k] * W->fr64[k] + W->fi64[k] * W->fi64[k], ipf); }
            }
            int t_lo = (int)((0.5f + C->dt_lo) * fs_c) / h, t_hi = (int)((0.5f + C->dt_hi) * fs_c) / h;
            /* the best FTX_NPK coarse peaks (distinct: more than one step apart in time or frequency) */
            float pks[FTX_NPK]; int pkt[FTX_NPK], pkf[FTX_NPK], npk = 0;
            for (int fo = -2 * FTX_FOFF; fo <= 2 * FTX_FOFF; fo++) {
                for (int t0 = t_lo; t0 <= t_hi; t0++) {
                    float num = 0.f, den = 0.f; int used = 0;
                    for (int b = 0; b < M->nsync_blk; b++)
                        for (int j = 0; j < M->sync_len; j++) {
                            int t = t0 + (M->sync_pos[b] + j) * 2;
                            if (t < 0 || t >= nh) continue;
                            int c = ftx_sync_tone(R->mode, b, j); float all = 0.f, on = 0.f;
                            for (int k = 0; k < nt; k++) { float v = W->aexp[W->A[t * nb + (2 * k - (nt - 1) + fo) - b_lo]]; all += v; if (k == c) on = v; }
                            num += on; den += all - on; used++;
                        }
                    if (used < 3 || den <= 0.f) continue;
                    float sc = num / (den / (float)(nt - 1));
                    if (sc < o->min_sync) continue;
                    int near = -1;
                    for (int q = 0; q < npk; q++) if (pkt[q] - t0 <= 2 && t0 - pkt[q] <= 2 && pkf[q] - fo <= 1 && fo - pkf[q] <= 1) { near = q; break; }
                    if (near >= 0) { if (sc > pks[near]) { pks[near] = sc; pkt[near] = t0; pkf[near] = fo; } continue; }
                    int q = npk < FTX_NPK ? npk++ : -1;
                    if (q < 0) { q = 0; for (int r = 1; r < FTX_NPK; r++) if (pks[r] < pks[q]) q = r; if (pks[q] >= sc) continue; }
                    pks[q] = sc; pkt[q] = t0; pkf[q] = fo;
                }
            }
            for (int a = 1; a < npk; a++) for (int b = a; b > 0 && pks[b] > pks[b - 1]; b--) {   /* strongest first */
                float x = pks[b]; pks[b] = pks[b - 1]; pks[b - 1] = x; int y = pkt[b]; pkt[b] = pkt[b - 1]; pkt[b - 1] = y; y = pkf[b]; pkf[b] = pkf[b - 1]; pkf[b - 1] = y; }
            int fresh = 1;
            for (int pk = 0; pk < npk && nout < maxout; pk++) {
            if (!fresh) nz = ftx__channel(R, W, fcen);   /* a signal was subtracted: refresh the channel        */
            fresh = 1;
            float best = pks[pk]; (void)best; int bt = pkt[pk] * h; float bf = 0.5f * (float)pkf[pk];
            /* fine (Costas power): time (2 then 1 sample), frequency (1/16 tone), time again; then the full score */
            float fon = ftx__sync_on(R, W, nz, bt, bf); int ft = bt; float ff = bf;
            for (int dt = -h / 2; dt <= h / 2; dt += 2) { if (!dt) continue; float sc = ftx__sync_on(R, W, nz, bt + dt, bf); if (sc > fon) { fon = sc; ft = bt + dt; } }
            { int t1 = ft; for (int dt = -1; dt <= 1; dt += 2) { float sc = ftx__sync_on(R, W, nz, t1 + dt, ff); if (sc > fon) { fon = sc; ft = t1 + dt; } } }
            { float f1 = ff; for (int df = -6; df <= 6; df++) { if (!df) continue; float sc = ftx__sync_on(R, W, nz, ft, f1 + (float)df / 16.f); if (sc > fon) { fon = sc; ff = f1 + (float)df / 16.f; } } }
            { int t1 = ft; for (int dt = -1; dt <= 1; dt += 2) { float sc = ftx__sync_on(R, W, nz, t1 + dt, ff); if (sc > fon) { fon = sc; ft = t1 + dt; } } }
            float fbest = ftx__sync_fine(R, W, nz, ft, ff);
            float sig = 0.f, noi = 1.f;
            ftx__demod(R, W, nz, ft, ff, &sig, &noi);
            W->nbp++;
            int bad = ftx_bp_decode(W->llr, o->bp_iters, W->cw, &W->bp);
            FTX_DBG("cand %d f0 %.2f comb %.3f coarse %.2f t %d fb %.2f -> fine %.2f t %d fb %.3f snr %.1f bp %d\n", ci, f0, W->cand[ci].score, best, bt, bf, fbest, ft, ff, 10.f * ftx_log10f(sig / noi) - 26.f, bad);
            uint8_t a91[12];
            int ok = bad == 0 && ftx_cw_to_a91(W->cw, a91);
            int via = 0;
            if (!ok && o->osd && fbest > 3.2f) { W->nosd++; ok = ftx_osd_decode(W->llr, W->cw, &W->osd, 40) && ftx_cw_to_a91(W->cw, a91); via = 1; }
            if (!ok) continue;
            int nerr = 0; for (int i = 0; i < 174; i++) nerr += (W->llr[i] < 0.f) != W->cw[i];
            if (via && nerr > 32) continue;              /* OSD: only close to the hard decisions (noise: 40+)              */
            uint8_t a77[10]; for (int i = 0; i < 10; i++) a77[i] = (uint8_t)(a91[i] ^ (R->mode == FTX_FT4 ? FTX_FT4_RVEC[i] : 0u));
            a77[9] &= 0xf8u;
            int allz = 1; for (int i = 0; i < 10; i++) if (a77[i]) allz = 0;
            if (allz) continue;
            char txt[40];
            if (ftx_unpack(a77, txt, ht) != 0) continue;
            struct ftx_dec d; uint8_t tones[FTX_MAXNN]; for (int i = 0; i < 40; i++) d.msg[i] = txt[i];
            ftx_tones(R->mode, a77, tones);
            /* refine time and frequency on the whole transmission with the GFSK reference (sub-sample start) */
            float tf = (float)ft;
            { int t2 = ft; float bj = ftx__ref_energy(R, W, nz, (float)ft, ff, tones);
              for (int q = -h / 2; q <= h / 2; q += 2) { if (!q) continue; float j = ftx__ref_energy(R, W, nz, (float)(ft + q), ff, tones); if (j > bj) { bj = j; t2 = ft + q; } }
              ft = t2; float bt2 = (float)ft;
              for (int q = -4; q <= 4; q++) { if (!q) continue; float j = ftx__ref_energy(R, W, nz, (float)ft + 0.25f * (float)q, ff, tones); if (j > bj) { bj = j; bt2 = (float)ft + 0.25f * (float)q; } }
              float pl = ftx__ref_energy(R, W, nz, bt2 - 0.25f, ff, tones), pr = ftx__ref_energy(R, W, nz, bt2 + 0.25f, ff, tones);
              tf = bt2 + 0.25f * ftx__parab(pl, bj, pr);
              const float st = 1.f / 32.f;
              float fl = ftx__ref_energy(R, W, nz, tf, ff - st, tones), fc2 = ftx__ref_energy(R, W, nz, tf, ff, tones), fr2 = ftx__ref_energy(R, W, nz, tf, ff + st, tones);
              ff += st * ftx__parab(fl, fc2, fr2); }
            float f0d = fcen - 0.5f * (float)(nt - 1) * M->df + ff * M->df;
            float tstart = tf / fs_c;
            int dup = 0;
            for (int i = 0; i < nout; i++) if (ftx__eq(out[i].msg, txt)) dup = 1;
            ftx__subtract(R, W, tones, f0d, tstart * C->fs_bb);
            fresh = 0;
            if (dup) continue;
            d.freq = f0d; d.dt = tstart - 0.5f; d.sync = fbest; d.via = (uint8_t)via; d.nerr = (uint8_t)nerr;
            /* signal: mean power in the decoded tones (channel DFT units); SNR from the residual floor at the end */
            { int cnt = 0; float tz = tf;   /* refined start (channel samples) */
              for (int sy = 0; sy < M->nn; sy++) { int t = (int)ftx_floorf(tz) + sy * ns; if (t >= 0 && t + ns + 1 <= nz) cnt++; }
              d.ps = cnt ? ftx__known_power(R, W, nz, tz, ff, tones) / (float)cnt : 0.f; }
            d.snr = 10.f * ftx_log10f(sig / noi) - 10.f * ftx_log10f(2500.f / (fs_c / (float)ns));
            out[nout++] = d; newd++;
            }
        }
        if (!newd) break;
    }
    if (nout) {
        int b0, b1, fr = ftx__spectrum(R, W, o->f_lo, o->f_hi + 60.f, &b0, &b1, 20, FTX_SNR_SEG);   /* the floor for the SNR: 20 % quantile */
        for (int i = 0; i < nout; i++) {
            float den = ftx__density(R, W, fr, out[i].freq + 0.5f * (float)(nt - 1) * M->df);
            float nbin = (float)ns * den * fs_c, sp = (out[i].ps - nbin) / (float)(ns * ns);
            if (sp < 1e-30f) sp = 1e-30f;
            float snr = 10.f * ftx_log10f(sp / (den * 2500.f)) + FTX_SNR_CAL;
            out[i].snr_exact = snr;
            snr += ftx__grid_bias(R->mode, out[i].freq, out[i].dt);
            out[i].snr = snr < -24.f ? -24.f : snr;
        }
    }
    return nout;
}
#endif
