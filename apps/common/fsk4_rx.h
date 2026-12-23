/* fsk4_rx.h - receiver for the "sync bit + data bit" 4-FSK modes JT4 (A..G) and PI4: 8 kHz audio of one period in,
 * decoded messages out. Header-only, freestanding (no libc, no libm, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - WSJT-X User Guide (2.7) 18.2.4 (JT4: 206 symbols at 4.375 baud, symbol = 2 x data + sync, K = 32 r = 1/2 code)
 *     and section 7.1 (SNR in a 2500 Hz reference bandwidth); the PI4 specification (OZ2M / DJ5HG: 146 symbols of
 *     1/6 s, 234.375 Hz spacing, the same symbol mapping and code).
 *   - Non-coherent detection of orthogonal FSK and its likelihood: J. G. Proakis, "Digital Communications", 4th ed.,
 *     sections 5.4 and 14.3 (envelope detector = symbol-length matched filter, Rician likelihood with I0); the Fano
 *     metric log2(P(r|c) / P(r)) - R: S. Lin, D. J. Costello, "Error Control Coding", 2nd ed., section 13.3.
 *   - Textbook DSP: radix-2 FFT and periodogram averaging (Oppenheim / Schafer, "Discrete-Time Signal Processing",
 *     ch. 9 and 10.6), uniform quantiser step for Gaussian input (J. Max, "Quantizing for minimum distortion", IRE
 *     Trans. IT-6, 1960, table: 0.996 / 0.586 / 0.335 sigma for 4 / 8 / 16 levels).
 *   - wspr_fec.h (code, interleaver, Fano decoder; own code).
 * Own design, written from those descriptions; no other JT4 / PI4 decoder consulted.
 *
 * Pipeline: (1) capture: the period's audio as 2..4-bit samples, 64-sample blocks sharing a 1/8-octave step (Max's
 * step for Gaussian input: the noise that carries weak signals loses < 0.1 dB at 4 bits); 55 s of JT4 = 220 KB.
 * (2) candidates: periodogram of symbol-length rectangular windows (2048-point FFT, two windows per transform),
 * local noise floor, score = the four tones' excess at f, f + df, f + 2 df, f + 3 df. (3) per candidate: complex
 * dumps of 1/8 symbol at the four tone frequencies (one pass over the capture); symbol energies = |sum of 8 dumps|^2
 * after a phase ramp for the fine frequency offset and a quadratic one for linear drift; the sync vector correlated
 * over start time (1/8 symbol steps), offset, drift and (JT4) polarity. (4) soft data bits from the two tones the
 * sync bit leaves (Rician likelihood ratio), Fano decoding, the mode's unpacking, re-encoding check, SNR from the
 * decoded tones' energy over the two noise tones. */
#ifndef FSK4_RX_H
#define FSK4_RX_H
#include <stdint.h>
#include "mdsp.h"
#include "wspr_fec.h"

/* ------------------------------------------------------------------------------------------ the mode */
struct fsk4_mode {
    uint32_t sps_num, sps_den;          /* samples per symbol at 8 kHz = num / den                                 */
    int nsym, nbits;
    const uint32_t *sync_w;             /* sync vector, LSB-first words                                            */
    float df, baud;                     /* tone spacing, symbol rate (Hz)                                          */
    float t_nom, dt_min, dt_max;        /* nominal signal start in the capture, DT search range (s)                */
    float drift;                        /* +- total drift searched over the transmission (Hz)                      */
    int flip;                           /* 1: also the inverted sync vector (JT4 report messages)                  */
    float zthr;                         /* candidate score threshold (periodogram, measured on noise: max ~1.9)     */
    long fano_cyc;                      /* Fano move limit                                                          */
    int (*unpack)(const uint8_t *d, char *out);              /* bits -> text; 0 = a valid message                 */
    void (*tones)(const uint8_t *d, uint8_t *t);             /* bits -> channel symbols (re-encoding check)       */
};
static inline int fsk4__sync(const struct fsk4_mode *m, int i) { return (int)(m->sync_w[i >> 5] >> (i & 31) & 1u); }

/* ------------------------------------------------------------------------------------------ small maths */
static inline float fsk4__fl(float x) { int i = (int)x; return (float)(x < (float)i ? i - 1 : i); }
static float fsk4__exp2(float x)                                /* 2^x, |x| < 100                                  */
{
    if (x < -100.0f) return 0;
    int n = (int)fsk4__fl(x); float f = (x - (float)n) * 0.69314718f;
    float p = 1.0f + f * (1.0f + f / 2 * (1.0f + f / 3 * (1.0f + f / 4 * (1.0f + f / 5 * (1.0f + f / 6)))));
    union { float f; uint32_t u; } v; v.u = (uint32_t)(n + 127) << 23;
    return p * v.f;
}
static float fsk4__log2(float x)                                /* x > 0                                           */
{
    union { float f; uint32_t u; } v; v.f = x;
    int e = (int)((v.u >> 23) & 255u) - 127; v.u = (v.u & 0x7fffffu) | 0x3f800000u;   /* m in [1, 2)             */
    float m = v.f, t = (m - 1.0f) / (m + 1.0f), t2 = t * t;     /* ln m = 2 atanh t                                */
    return (float)e + 2.8853901f * t * (1.0f + t2 * (1.0f / 3 + t2 * (1.0f / 5 + t2 * (1.0f / 7 + t2 / 9))));
}
static inline float fsk4__ln(float x) { return 0.69314718f * fsk4__log2(x); }
static float fsk4__lni0(float x)                                /* ln I0(x), x >= 0 (series / asymptotic)          */
{
    if (x < 3.75f) {
        float t = x * x * 0.25f, s = 1.0f, a = 1.0f;
        for (int k = 1; k <= 8; k++) { a *= t / (float)(k * k); s += a; }
        return fsk4__ln(s);
    }
    return x - 0.5f * fsk4__ln(6.2831853f * x) + fsk4__ln(1.0f + 0.125f / x + 0.0703125f / (x * x));
}
static inline int fsk4__rnd(float x) { return x >= 0 ? (int)(x + 0.5f) : -(int)(0.5f - x); }
static float fsk4__db(float x) { return x > 1e-30f ? 3.0103f * fsk4__log2(x) : -300.0f; }

/* ------------------------------------------------------------------------------------------ the capture store */
#define FSK4_BLK 64
struct fsk4_store {
    uint32_t *w; uint8_t *sc;           /* packed samples, one step index per block                                */
    uint32_t cap, n; int bits;          /* capacity and fill (samples), bits per sample                             */
    int16_t pend[FSK4_BLK]; int np;
};
/* bytes for cap samples at bits per sample */
static uint32_t fsk4_store_bytes(uint32_t cap, int bits) { return ((cap * (uint32_t)bits + 31u) / 32u + 1u) * 4u + cap / FSK4_BLK + 1u; }
static void fsk4_store_init(struct fsk4_store *S, void *mem, uint32_t bytes, int bits)
{
    uint32_t cap = (uint32_t)((uint64_t)(bytes - 8u) * 512u / (uint32_t)(64 * bits + 8));   /* bits/8 + 1/64 per sample */
    while (cap && fsk4_store_bytes(cap, bits) > bytes) cap -= FSK4_BLK;
    cap -= cap % FSK4_BLK;
    S->bits = bits; S->cap = cap; S->w = (uint32_t *)mem;
    S->sc = (uint8_t *)mem + ((cap * (uint32_t)bits + 31u) / 32u + 1u) * 4u;
    S->n = 0; S->np = 0;
}
static void fsk4_store_reset(struct fsk4_store *S) { S->n = 0; S->np = 0; }
static float fsk4__step(int s) { return fsk4__exp2((float)(s - 64) * 0.125f); }   /* step of index s             */
static void fsk4__put_block(struct fsk4_store *S)
{
    static const float cmax[5] = { 0, 0, 0.996f, 0.586f, 0.335f };
    if (S->n + FSK4_BLK > S->cap) { S->np = 0; return; }
    float e = 0; for (int i = 0; i < FSK4_BLK; i++) e += (float)S->pend[i] * (float)S->pend[i];
    float d = cmax[S->bits] * md_sqrt(e / FSK4_BLK);
    int s = d > 0.01f ? (int)fsk4__fl(8.0f * fsk4__log2(d) + 64.5f) : 0;
    if (s < 0) s = 0;
    if (s > 255) s = 255;
    float inv = 1.0f / fsk4__step(s); int lim = 1 << (S->bits - 1);
    S->sc[S->n / FSK4_BLK] = (uint8_t)s;
    uint32_t mask = (1u << S->bits) - 1u;
    for (int i = 0; i < FSK4_BLK; i++) {
        int q = (int)fsk4__fl((float)S->pend[i] * inv);
        if (q < -lim) q = -lim;
        if (q > lim - 1) q = lim - 1;
        uint32_t v = (uint32_t)(q + lim), p = (S->n + (uint32_t)i) * (uint32_t)S->bits, wi = p >> 5, o = p & 31u;
        S->w[wi] = (S->w[wi] & ~(mask << o)) | v << o;
        if (o + (uint32_t)S->bits > 32u) { uint32_t sh = 32u - o; S->w[wi + 1] = (S->w[wi + 1] & ~(mask >> sh)) | v >> sh; }
    }
    S->n += FSK4_BLK; S->np = 0;
}
static void fsk4_store_feed(struct fsk4_store *S, const int16_t *x, int n)
{
    for (int i = 0; i < n; i++) { S->pend[S->np++] = x[i]; if (S->np == FSK4_BLK) fsk4__put_block(S); }
}
static void fsk4_store_zero(struct fsk4_store *S, uint32_t n)  /* n silent samples (lost audio keeps the time base) */
{
    while (n--) { S->pend[S->np++] = 0; if (S->np == FSK4_BLK) fsk4__put_block(S); }
}
/* samples of block b as floats */
static void fsk4_store_block(const struct fsk4_store *S, uint32_t b, float *out)
{
    float st = fsk4__step(S->sc[b]); int lim = 1 << (S->bits - 1); uint32_t mask = (1u << S->bits) - 1u;
    for (int i = 0; i < FSK4_BLK; i++) {
        uint32_t p = (b * FSK4_BLK + (uint32_t)i) * (uint32_t)S->bits, wi = p >> 5, o = p & 31u;
        uint32_t v = S->w[wi] >> o; if (o + (uint32_t)S->bits > 32u) v |= S->w[wi + 1] << (32u - o);
        out[i] = ((float)((int)(v & mask) - lim) + 0.5f) * st;
    }
}

/* ------------------------------------------------------------------------------------------ FFT (radix 2) */
static void fsk4__fft(float *re, float *im, int n)            /* in place, forward (e^-j), n a power of 2         */
{
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1; for (; j & b; b >>= 1) j ^= b; j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float wr = md_cos(-MD_2PI / (float)len), wi = md_sin(-MD_2PI / (float)len);
        for (int i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = a + len / 2;
                float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
}

/* ------------------------------------------------------------------------------------------ the receiver */
#define FSK4_NFFT   2048
#define FSK4_NBIN   1025
#define FSK4_MAXC   12                  /* candidates tried per period                                             */
#define FSK4_MAXSYM 206
struct fsk4_dec {
    char msg[24];
    float snr, dt, freq, drift;         /* dB in 2500 Hz, s (against the nominal start), tone 0 Hz, Hz             */
    int quality;                        /* % of the data bits the received symbols agree with                       */
    int flip;                           /* JT4: inverted sync (a report message)                                    */
    int32_t metric; long cycles;
};
struct fsk4_rx {
    const struct fsk4_mode *M;
    const struct fsk4_store *S;
    int8_t *dump; uint32_t nd;          /* work: 4 tones x nd dumps x (re, im), 8 bits; also the periodogram's buffers */
    int16_t *rot;                       /* work: the correction phasor of each dump (Q14 cos, sin)                 */
    uint32_t work_bytes;
    float flo, fhi;                     /* tone-0 search range (Hz)                                                 */
    float zthr, mthr; int qmin;         /* candidate score, sync metric, quality thresholds                         */
    int (*poll)(void *); void *poll_arg;   /* called between candidates: 1 = stop                                  */
    /* per decode */
    float cf[FSK4_MAXC], cz[FSK4_MAXC]; int nc;
    float dscale, rms;
    uint8_t map[FSK4_MAXSYM];
    int16_t m0[FSK4_MAXSYM], m1[FSK4_MAXSYM];
    float llr[FSK4_MAXSYM], pw[FSK4_MAXSYM][4]; uint8_t have[FSK4_MAXSYM];
};
/* dumps of the capture: 8 per symbol */
static uint32_t fsk4_ndumps(const struct fsk4_mode *M, uint32_t nsamp) { return (uint32_t)((uint64_t)nsamp * 8u * M->sps_den / M->sps_num); }
static inline uint32_t fsk4__dstart(const struct fsk4_mode *M, uint32_t j) { return (uint32_t)((uint64_t)j * M->sps_num / (8u * M->sps_den)); }
/* work bytes for a capture of nsamp samples */
static uint32_t fsk4_work_bytes(const struct fsk4_mode *M, uint32_t nsamp)
{
    uint32_t a = fsk4_ndumps(M, nsamp) * 12u, b = (FSK4_NFFT * 2u + FSK4_NBIN) * 4u;
    return a > b ? a : b;
}
static void fsk4_rx_init(struct fsk4_rx *R, const struct fsk4_mode *M, const struct fsk4_store *S, void *work, uint32_t bytes)
{
    R->M = M; R->S = S; R->dump = (int8_t *)work; R->work_bytes = bytes;
    R->flo = 200.0f; R->fhi = 3000.0f; R->zthr = M->zthr; R->mthr = 0.10f; R->qmin = 0; R->poll = 0; R->poll_arg = 0;
    wspr_ilv_map(M->nsym, R->map);
}

/* (2) candidates from the averaged periodogram */
static void fsk4__candidates(struct fsk4_rx *R)
{
    const struct fsk4_mode *M = R->M; const struct fsk4_store *S = R->S;
    float *re = (float *)R->dump, *im = re + FSK4_NFFT, *avg = im + FSK4_NFFT;
    uint32_t L = (M->sps_num + M->sps_den / 2) / M->sps_den;    /* window = one symbol                              */
    for (int k = 0; k < FSK4_NBIN; k++) avg[k] = 0;
    float blk[FSK4_BLK]; int nf = 0; uint32_t cb = 0xffffffffu; float e2 = 0;
    for (uint32_t p0 = 0; p0 + 2u * L <= S->n; p0 += 2u * L) {
        for (int i = 0; i < FSK4_NFFT; i++) { re[i] = 0; im[i] = 0; }
        float ew = 0;
        for (uint32_t i = 0; i < 2u * L; i++) {
            uint32_t p = p0 + i, b = p / FSK4_BLK;
            if (b != cb) { fsk4_store_block(S, b, blk); cb = b; }
            float x = blk[p % FSK4_BLK];
            if (i < L) re[i] = x; else im[i - L] = x;
            ew += x * x;
        }
        e2 += ew / (float)(2u * L);
        fsk4__fft(re, im, FSK4_NFFT);
        for (int k = 1; k < FSK4_NBIN - 1; k++) {               /* two real windows: X[k] and conj X[N - k]       */
            float ar = re[k] + re[FSK4_NFFT - k], ai = im[k] - im[FSK4_NFFT - k];
            float br = im[k] + im[FSK4_NFFT - k], bi = re[FSK4_NFFT - k] - re[k];
            avg[k] += 0.25f * (ar * ar + ai * ai + br * br + bi * bi);
        }
        nf += 2;
    }
    R->rms = nf ? md_sqrt(e2 / (float)(nf / 2)) : 0;
    R->nc = 0;
    if (nf < 8) return;
    /* noise floor: per 32-bin block the mean of its lower half, interpolated between block centres */
    float base[33];
    for (int b = 0; b < 32; b++) {
        float v[32]; for (int i = 0; i < 32; i++) v[i] = avg[b * 32 + i + 1];
        for (int i = 1; i < 32; i++) { float t = v[i]; int j = i - 1; while (j >= 0 && v[j] > t) { v[j + 1] = v[j]; j--; } v[j + 1] = t; }
        float s = 0; for (int i = 2; i < 18; i++) s += v[i];
        base[b] = s / 16.0f * 1.1f + 1e-20f;                    /* lower-half mean of an exponential ~ 0.9 x mean  */
    }
    base[32] = base[31];
    for (int k = 1; k < FSK4_NBIN - 1; k++) {
        float x = ((float)k - 16.5f) / 32.0f; int b = x < 0 ? 0 : (int)x; if (b > 31) b = 31;
        float fr = x - (float)b; if (fr < 0) fr = 0; if (fr > 1) fr = 1;
        avg[k] = avg[k] / (base[b] + (base[b + 1] - base[b]) * fr) - 1.0f;
    }
    /* score on a half-bin grid; z = score / its noise sigma (4 tones, nf windows) */
    float bin = 8000.0f / FSK4_NFFT, dfb = M->df / bin, sig = 2.0f / md_sqrt((float)nf);
    int k0 = (int)(2.0f * R->flo / bin), k1 = (int)(2.0f * R->fhi / bin);
    float prev2 = -1e9f, prev = -1e9f;
    for (int h = k0; h <= k1 + 1; h++) {
        float z = -1e9f;
        if (h <= k1) {
            z = 0; float f = 0.5f * (float)h;
            for (int t = 0; t < 4; t++) {
                float x = f + dfb * (float)t; int k = (int)x;
                if (k < 1 || k >= FSK4_NBIN - 2) { z = -1e9f; break; }
                z += avg[k] + (avg[k + 1] - avg[k]) * (x - (float)k);
            }
            z /= sig;
        }
        if (prev > prev2 && prev >= z && prev > R->zthr) {      /* local maximum at h - 1                          */
            float f = 0.5f * (float)(h - 1) * bin; int i = R->nc;
            if (i == FSK4_MAXC && prev <= R->cz[FSK4_MAXC - 1]) { prev2 = prev; prev = z; continue; }
            if (i == FSK4_MAXC) i--; else R->nc++;
            while (i > 0 && R->cz[i - 1] < prev) { R->cz[i] = R->cz[i - 1]; R->cf[i] = R->cf[i - 1]; i--; }
            R->cz[i] = prev; R->cf[i] = f;
        }
        prev2 = prev; prev = z;
    }
}

/* (3a) the four tones' complex dumps of 1/8 symbol for tone 0 at f0, scaled to int16 */
static int fsk4__dumps(struct fsk4_rx *R, float f0)
{
    const struct fsk4_mode *M = R->M; const struct fsk4_store *S = R->S;
    uint32_t nd = fsk4_ndumps(M, S->n);
    if (nd * 12u > R->work_bytes) nd = R->work_bytes / 12u;
    R->nd = nd; R->rot = (int16_t *)(void *)(R->dump + nd * 8u);   /* nd * 8 is a multiple of 8 */
    float len = (float)M->sps_num / (8.0f * (float)M->sps_den);
    R->dscale = R->rms > 0 ? 16.0f / (R->rms * md_sqrt(len)) : 1.0f;   /* noise ~11 per component: room for +20 dB */
    float cr[4], ci[4], wr[4], wi[4], ar[4], ai[4], blk[FSK4_BLK];
    for (int t = 0; t < 4; t++) {
        float w = -MD_2PI * (f0 + M->df * (float)t) / 8000.0f;
        wr[t] = md_cos(w); wi[t] = md_sin(w); cr[t] = 1.0f; ci[t] = 0.0f;
    }
    uint32_t p = 0, cb = 0xffffffffu;
    for (uint32_t j = 0; j < nd; j++) {
        uint32_t e = fsk4__dstart(M, j + 1);
        for (int t = 0; t < 4; t++) { ar[t] = 0; ai[t] = 0; }
        if ((j & 255u) == 255u && R->poll && R->poll(R->poll_arg)) return -1;
        for (; p < e; p++) {
            uint32_t b = p / FSK4_BLK; if (b != cb) { fsk4_store_block(S, b, blk); cb = b; }
            float x = blk[p % FSK4_BLK];
            for (int t = 0; t < 4; t++) {
                ar[t] += x * cr[t]; ai[t] += x * ci[t];
                float u = cr[t] * wr[t] - ci[t] * wi[t]; ci[t] = cr[t] * wi[t] + ci[t] * wr[t]; cr[t] = u;
            }
        }
        for (int t = 0; t < 4; t++) {
            float g = 1.5f - 0.5f * (cr[t] * cr[t] + ci[t] * ci[t]); cr[t] *= g; ci[t] *= g;   /* keep |c| = 1  */
            float vr = ar[t] * R->dscale, vi = ai[t] * R->dscale;
            if (vr > 127.f) vr = 127.f;
            if (vr < -127.f) vr = -127.f;
            if (vi > 127.f) vi = 127.f;
            if (vi < -127.f) vi = -127.f;
            int8_t *d = R->dump + ((uint32_t)t * nd + j) * 2u;
            d[0] = (int8_t)fsk4__rnd(vr); d[1] = (int8_t)fsk4__rnd(vi);
        }
    }
    return 0;
}
/* phase (cycles) of the correction at dump j for offset df (Hz) and total drift D (Hz) */
static inline float fsk4__phase(const struct fsk4_rx *R, uint32_t j, float df, float D)
{
    const struct fsk4_mode *M = R->M;
    float dl = (float)M->sps_num / (8.0f * (float)M->sps_den * 8000.0f);   /* dump length (s)                     */
    float t = ((float)j + 0.5f) * dl, T = (float)M->nsym / M->baud, tc = M->t_nom + 0.5f * T;
    return df * t + 0.5f * D / T * (t - tc) * (t - tc);
}
/* the correction phasors of all dumps for offset df and drift D */
static void fsk4__rot(struct fsk4_rx *R, float df, float D)
{
    for (uint32_t j = 0; j < R->nd; j++) {
        float ph = fsk4__phase(R, j, df, D); ph -= fsk4__fl(ph);
        R->rot[2 * j] = (int16_t)(16384.0f * md_cos(MD_2PI * ph)); R->rot[2 * j + 1] = (int16_t)(-16384.0f * md_sin(MD_2PI * ph));
    }
}
/* energies of the four tones of the symbol starting at dump j (8 dumps), with the phasors of fsk4__rot */
static void fsk4__sym(const struct fsk4_rx *R, int32_t j, float p[4])
{
    int32_t sr[4] = { 0, 0, 0, 0 }, si[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 8; i++) {
        uint32_t jj = (uint32_t)(j + i); int32_t c = R->rot[2 * jj], s = R->rot[2 * jj + 1];
        for (int t = 0; t < 4; t++) {
            const int8_t *d = R->dump + ((uint32_t)t * R->nd + jj) * 2u;
            sr[t] += (d[0] * c - d[1] * s) >> 6; si[t] += (d[0] * s + d[1] * c) >> 6;
        }
    }
    for (int t = 0; t < 4; t++) { float a = (float)sr[t], b = (float)si[t]; p[t] = a * a + b * b; }
}
static inline int32_t fsk4__fdiv8(int32_t a) { return a >= 0 ? a / 8 : -((-a + 7) / 8); }
/* (3b) sync search over start (dumps s0..s1) for offset df and drift D. Returns the best sync sum (energy units:
 * comparable between offsets / drifts of one candidate; the ratio to the total energy saturates on strong signals);
 * *best_s, *pol, and *norm = that sum / the total energy of its symbols (the detection threshold's measure). */
static float fsk4__search_n(struct fsk4_rx *R, int32_t s0, int32_t s1, float df, float D, int32_t *best_s, int *pol, float *norm)
{
    const struct fsk4_mode *M = R->M;
    static float q[2][320];                                     /* per phase r: Q and total energy at j = r + 8 m  */
    float best = -1e30f; *best_s = s0; *pol = 0; *norm = 0;
    int32_t nd = (int32_t)R->nd;
    fsk4__rot(R, df, D);
    for (int r = 0; r < 8; r++) {
        int32_t mlo = fsk4__fdiv8(s0 - r + 7), mhi = fsk4__fdiv8(s1 - r);   /* starts s = r + 8 m0 in s0..s1      */
        if (mhi < mlo) continue;
        int32_t jm1 = mhi + M->nsym; if (jm1 - mlo > 320) jm1 = mlo + 320;
        for (int32_t m = mlo; m < jm1; m++) {
            int32_t j = r + 8 * m; float *qq = &q[0][m - mlo], *ee = &q[1][m - mlo];
            if (j < 0 || j + 8 > nd) { *qq = 0; *ee = 0; continue; }
            float p[4]; fsk4__sym(R, j, p);
            *qq = (p[1] + p[3]) - (p[0] + p[2]); *ee = p[0] + p[1] + p[2] + p[3];
        }
        for (int32_t m0 = mlo; m0 <= mhi; m0++) {
            float a = 0, e = 0;
            for (int k = 0; k < M->nsym; k++) {
                int32_t m = m0 + k - mlo; if (m >= jm1 - mlo) break;
                a += fsk4__sync(M, k) ? q[0][m] : -q[0][m]; e += q[1][m];
            }
            float v = e > 0 ? a / e : 0;
            if (a > best) { best = a; *best_s = r + 8 * m0; *pol = 0; *norm = v; }
            if (M->flip && -a > best) { best = -a; *best_s = r + 8 * m0; *pol = 1; *norm = -v; }
        }
    }
    return best;
}
static float fsk4__search(struct fsk4_rx *R, int32_t s0, int32_t s1, float df, float D, int32_t *best_s, int *pol)
{
    float n; return fsk4__search_n(R, s0, s1, df, D, best_s, pol, &n);
}

/* (4) soft bits, Fano, checks for the candidate at start s, offset df, drift D, polarity pol */
static int fsk4__try(struct fsk4_rx *R, float f0, int32_t s, float df, float D, int pol, struct fsk4_dec *out)
{
    const struct fsk4_mode *M = R->M;
    int32_t nd = (int32_t)R->nd; float nc = 0, sg = 0; int nn = 0;
    fsk4__rot(R, df, D);
    for (int k = 0; k < M->nsym; k++) {
        int32_t j = s + 8 * k;
        R->have[k] = j >= 0 && j + 8 <= nd;
        if (!R->have[k]) continue;
        fsk4__sym(R, j, R->pw[k]);
        int sb = fsk4__sync(M, k) ^ pol;
        nc += 0.5f * (R->pw[k][1 - sb] + R->pw[k][3 - sb]); sg += R->pw[k][sb] + R->pw[k][sb + 2]; nn++;
    }
    if (nn < M->nsym / 2 || nc <= 0) return -1;
    nc /= (float)nn; sg = sg / (float)nn / nc - 2.0f;           /* signal energy / noise per symbol               */
    float g = sg < 0.3f ? 0.3f : sg;
    for (int k = 0; k < M->nsym; k++) {
        if (!R->have[k]) { R->llr[k] = 0; continue; }
        int sb = fsk4__sync(M, k) ^ pol;
        float x0 = R->pw[k][sb] / nc, x1 = R->pw[k][sb + 2] / nc;
        R->llr[k] = fsk4__lni0(2.0f * md_sqrt(g * x1)) - fsk4__lni0(2.0f * md_sqrt(g * x0));
    }
    uint8_t d[9]; int32_t met = 0; long cyc = 0; int ok = -1;
    static const float scl[2] = { 1.0f, 0.6f };
    for (int a = 0; a < 2 && ok; a++) {
        for (int p = 0; p < 2 * (M->nbits + WSPR_NTAIL); p++) {
            float L = R->llr[R->map[p]] * scl[a];
            if (L > 30) L = 30;
            if (L < -30) L = -30;
            float p1 = 1.0f / (1.0f + fsk4__exp2(-1.4426950f * L)), p0 = 1.0f - p1;
            if (p1 < 0.001f) p1 = 0.001f;
            if (p0 < 0.001f) p0 = 0.001f;
            R->m1[p] = (int16_t)(8.0f * (fsk4__log2(2.0f * p1) - 0.5f) + (p1 > 0.5f ? 0.5f : -0.5f));
            R->m0[p] = (int16_t)(8.0f * (fsk4__log2(2.0f * p0) - 0.5f) + (p0 > 0.5f ? 0.5f : -0.5f));
        }
        ok = wspr_fano_n(R->m0, R->m1, M->nbits, 16, M->fano_cyc, d, &met, &cyc);
    }
    if (ok) return -1;
    { int z = 1; for (int k = 0; k < (M->nbits + 7) / 8; k++) if (d[k]) z = 0;
      if (z) return -5; }                                       /* all zero: what a decoder two tones above a real
                                                                   signal sees (its data-1 symbols read as data 0)  */
    char txt[24];
    if (M->unpack(d, txt)) return -2;
    uint8_t tn[FSK4_MAXSYM]; M->tones(d, tn);
    int agree = 0, n = 0; float es = 0;
    for (int k = 0; k < M->nsym; k++) {
        if (!R->have[k]) continue;
        if (((tn[k] & 1) ^ fsk4__sync(M, k) ^ pol) != 0) return -3;   /* polarity as encoded                       */
        int bit = tn[k] >> 1;
        agree += (R->llr[k] > 0) == (bit == 1); n++;
        es += R->pw[k][tn[k]] - nc;
    }
    int q = n ? agree * 100 / n : 0;
    if (q < R->qmin) return -4;
    es /= (float)n;
    int i = 0; for (; txt[i] && i < 23; i++) out->msg[i] = txt[i];
    out->msg[i] = 0;
    out->snr = fsk4__db(es / nc * M->baud / 2500.0f);
    out->snr += R->S->bits == 2 ? 0.45f : R->S->bits == 3 ? 0.13f : 0.0f;   /* the coarse store's quantising noise */
    float dl = (float)M->sps_num / (8.0f * (float)M->sps_den * 8000.0f);
    out->dt = (float)s * dl - M->t_nom;
    out->freq = f0 + df; out->drift = D; out->quality = q; out->flip = pol; out->metric = met; out->cycles = cyc;
    return 0;
}

/* (1)-(4): decode the stored period. Returns the number of decodes (at most maxout) */
static int fsk4_decode(struct fsk4_rx *R, struct fsk4_dec *out, int maxout)
{
    const struct fsk4_mode *M = R->M;
    fsk4__candidates(R);
    int no = 0;
    float dl = (float)M->sps_num / (8.0f * (float)M->sps_den * 8000.0f);
    int32_t s0 = (int32_t)((M->t_nom + M->dt_min) / dl), s1 = (int32_t)((M->t_nom + M->dt_max) / dl);
    if (s0 < 0) s0 = 0;
    for (int c = 0; c < R->nc && no < maxout; c++) {
        if (R->poll && R->poll(R->poll_arg)) break;
        float f0 = R->cf[c]; int dup = 0;
        for (int i = 0; i < no; i++)                            /* a decoded signal, or its image one to three tones off */
            for (int k = -3; k <= 3; k++) { float e = out[i].freq + (float)k * M->df - f0; if (e < 0) e = -e; if (e < 3.0f) dup = 1; }
        if (dup) continue;
        if (fsk4__dumps(R, f0)) break;
        float best = -1e30f, bdf = 0, bD = 0, bn = 0; int32_t bs = s0; int bpol = 0;
        for (int i = -1; i <= 1; i++) {                         /* offset -1, 0, +1 Hz over the whole start range   */
            int32_t s; int pol; float nv, v = fsk4__search_n(R, s0, s1, (float)i, 0, &s, &pol, &nv);
            if (v > best) { best = v; bdf = (float)i; bs = s; bpol = pol; bn = nv; }
        }
        if (bn < R->mthr) continue;
        int32_t n0 = bs > 2 ? bs - 2 : 0, n1 = bs + 2;
        float b0 = bdf;
        for (int i = -1; i <= 1; i += 2) {                      /* +-0.5 Hz around it                              */
            int32_t s; int pol; float df = bdf + 0.5f * (float)i, v = fsk4__search(R, n0, n1, df, 0, &s, &pol);
            if (v > best && pol == bpol) { best = v; bs = s; b0 = df; }
        }
        bdf = b0;
        if (M->drift > 0) {                                     /* linear drift: +-drift in quarters, then offset   */
            float b2 = best; int32_t s2 = bs;
            for (int di = -4; di <= 4; di++) {
                if (!di) continue;
                float D = M->drift * 0.25f * (float)di; int32_t s; int pol;
                float v = fsk4__search(R, n0, n1, bdf, D, &s, &pol);
                if (v > b2 && pol == bpol) { b2 = v; bD = D; s2 = s; }
            }
            if (bD != 0) {
                float d2 = bdf;
                for (int i = -1; i <= 1; i += 2) {
                    int32_t s; int pol; float df = bdf + 0.25f * (float)i, v = fsk4__search(R, n0, n1, df, bD, &s, &pol);
                    if (v > b2 && pol == bpol) { b2 = v; d2 = df; s2 = s; }
                }
                bdf = d2;
            }
            bs = s2;
        }
        struct fsk4_dec d;
        int r = fsk4__try(R, f0, bs, bdf, bD, bpol, &d);
        if (r) for (int k = -1; k <= 1 && r; k += 2) r = fsk4__try(R, f0, bs + k, bdf, bD, bpol, &d);   /* timing +- */
        if (r) continue;
        for (int i = 0; i < no; i++) { int e = 1; for (int k = 0; d.msg[k] || out[i].msg[k]; k++) if (d.msg[k] != out[i].msg[k]) { e = 0; break; } if (e) { dup = 1; break; } }
        if (dup) continue;
        out[no++] = d;
    }
    return no;
}
#endif
