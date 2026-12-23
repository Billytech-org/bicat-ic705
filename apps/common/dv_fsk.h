/* dv_fsk.h - 4-level FSK / C4FM symbol front end for the digital-voice receivers: 8 -> 24 kHz interpolation, root-
 * raised-cosine receive filters for 4800 Bd and 2400 Bd, filtered-sample rings, sync correlation with gain / DC / polarity
 * estimation (least squares against the known sync symbols), fractional timing (parabolic peak), symbol interpolation,
 * soft-bit mapping. All receivers share one front end; each keeps its own state (dv_rx.h).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: matched filtering and symbol timing (J. G. Proakis, Digital Communications, ch. 5 / 9; F. M.
 * Gardner, "Interpolation in digital modems", IEEE Trans. Comm. 1993, linear interpolator); dibit <-> symbol mapping
 * TIA-102.BAAA-A table 9-1 / ETSI TS 102 361-1 10.2.1 (01 = +3, 00 = +1, 10 = -1, 11 = -3). Header-only, no libc.
 */
#ifndef DV_FSK_H
#define DV_FSK_H
#include <stdint.h>
#include "dv_taps.h"

#define DV_RING     2048                     /* filtered samples kept per family (85 ms at 24 kHz)              */
#define DV_RMASK    (DV_RING - 1)
#define DV_N48      41                       /* taps of dv_rrc4800                                               */
#define DV_N24      81                       /* taps of dv_rrc2400                                               */
#define DV_DELAY48  20                       /* group delays (24 kHz samples)                                    */
#define DV_DELAY24  40

struct dv_front {
    int rate;                                /* input rate: 24000 or 8000                                         */
    long n;                                  /* 24 kHz samples produced so far (absolute index of the next one)    */
    float x[128]; int xp;                    /* 24 kHz input history (circular, for both FIRs)                    */
    float x8[16]; int x8p;                   /* 8 kHz input history for the interpolator                          */
    float r48[DV_RING], r24[DV_RING];        /* filtered outputs; r48[n & mask] = sample n                        */
    float lev;                               /* slow input level (mean |x|) for the level bar                     */
};

static inline void dv_front_init(struct dv_front *f, int rate)
{
    uint8_t *p = (uint8_t *)f; for (unsigned i = 0; i < sizeof *f; i++) p[i] = 0;
    f->rate = rate == 8000 ? 8000 : 24000;
}
/* push one 24 kHz sample; runs both FIRs */
static inline void dv__front24(struct dv_front *f, float v)
{
    f->x[f->xp] = v;
    float a = 0, b = 0;
    int p = f->xp;
    for (int i = 0; i < DV_N48; i++) a += dv_rrc4800[i] * f->x[(p - i) & 127];
    for (int i = 0; i < DV_N24; i++) b += dv_rrc2400[i] * f->x[(p - i) & 127];
    f->xp = (f->xp + 1) & 127;
    f->r48[f->n & DV_RMASK] = a;
    f->r24[(f->n - (DV_DELAY24 - DV_DELAY48)) & DV_RMASK] = b;   /* align both families to the same delay        */
    f->n++;
    float av = v < 0 ? -v : v; f->lev += (av - f->lev) * 0.0005f;
}
/* one input sample (at f->rate) -> 1 (24 kHz) or 3 (8 kHz, interpolated) 24 kHz samples in out[];
 * the caller pushes each through dv_front_step() and runs the receivers after every one */
static inline int dv_front_input(struct dv_front *f, int16_t s, float *out)
{
    float v = (float)s;
    if (f->rate == 24000) { out[0] = v; return 1; }
    f->x8[f->x8p] = v; f->x8p = (f->x8p + 1) & 15;
    for (int ph = 0; ph < 3; ph++) {                               /* polyphase: tap index ph + 3 k               */
        float a = 0;
        for (int k = 0; k < 16; k++) a += dv_interp3[ph + 3 * k] * f->x8[(f->x8p - 1 - k) & 15];
        out[ph] = a;
    }
    return 3;
}
static inline void dv_front_step(struct dv_front *f, float v) { dv__front24(f, v); }
/* the 24 kHz filtered sample at fractional absolute time t (linear interpolation) */
static inline float dv_ring_at(const float *ring, double t)
{
    long i = (long)t; if ((double)i > t) i--;
    float fr = (float)(t - (double)i);
    return ring[i & DV_RMASK] * (1.f - fr) + ring[(i + 1) & DV_RMASK] * fr;
}
/* delay from input to the filtered rings, in 24 kHz samples (filter + interpolator) */
static inline int dv_front_delay(const struct dv_front *f) { return DV_DELAY48 + (f->rate == 8000 ? 22 : 0); }

/* ---- sync patterns as symbol levels ---- */
struct dv_sync { int L, sps; int8_t p[24]; float pm, pv; };    /* pm = mean, pv = sum (p - pm)^2              */
static inline void dv_sync_init(struct dv_sync *s, uint64_t bits, int nbits, int sps)
{
    static const int8_t lv[4] = { 1, 3, -1, -3 };
    s->L = nbits / 2; s->sps = sps;
    float sum = 0, sq = 0;
    for (int k = 0; k < s->L; k++) { int d = (int)((bits >> (nbits - 2 - 2 * k)) & 3u); s->p[k] = lv[d]; sum += lv[d]; sq += (float)(lv[d] * lv[d]); }
    s->pm = sum / (float)s->L; s->pv = sq - sum * sum / (float)s->L;
}
/* correlation of the sync whose last symbol is at absolute sample t (integer): returns a signed peak proxy
 * cov * |cov| / var_x (scale-free in level, sign = sign of the gain) and the LS gain / DC */
struct dv_corr { float q, a, b, rho2; };
static inline void dv_sync_corr(const struct dv_sync *s, const float *ring, double t, struct dv_corr *c)
{
    float sx = 0, sxx = 0, sxp = 0, x0 = dv_ring_at(ring, t);     /* centred on one sample: no cancellation  */
    for (int k = 0; k < s->L; k++) {
        float x = dv_ring_at(ring, t - (double)((s->L - 1 - k) * s->sps)) - x0;
        sx += x; sxx += x * x; sxp += x * (float)s->p[k];
    }
    float L = (float)s->L, cov = sxp - sx * s->pm, vx = sxx - sx * sx / L;
    if (vx < 1e-6f) vx = 1e-6f;
    c->q = cov * (cov < 0 ? -cov : cov) / vx;
    c->rho2 = cov * cov / (vx * s->pv);
    c->a = cov / s->pv;
    c->b = (sx - c->a * s->pm * L) / L + x0;
}
/* hard symbol errors of the sync at t with gain a, dc b */
static inline int dv_sync_errs(const struct dv_sync *s, const float *ring, double t, float a, float b)
{
    int e = 0;
    for (int k = 0; k < s->L; k++) {
        float v = (dv_ring_at(ring, t - (double)((s->L - 1 - k) * s->sps)) - b) / a;
        int d = v >= 2 ? 3 : v >= 0 ? 1 : v >= -2 ? -1 : -3;
        e += d != s->p[k];
    }
    return e;
}
/* symbol value -> soft bits (> 0 means 1): first bit = sign (1 for negative levels), second = outer (1 for +-3) */
static inline void dv_sym_soft(float v, float *s0, float *s1)
{                                                  /* clipped: FM clicks must not look like very sure bits         */
    float a = -v, b = (v < 0 ? -v : v) - 2.f;
    *s0 = a > 2.f ? 2.f : a < -2.f ? -2.f : a;
    *s1 = b > 1.5f ? 1.5f : b < -1.5f ? -1.5f : b;
}
#endif
