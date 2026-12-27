/* jt65_rx.h - receiver for JT65 (A/B/C) and JT9 (A..H slow): 8 kHz audio of one minute in (the fsk4_rx.h capture
 * store), decoded messages out. Header-only, freestanding (no libc, no libm, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - J. Taylor K1JT, "The JT65 Communications Protocol", QEX Sept./Oct. 2005, section 9 (sync search over time and
 *     frequency with the pseudo-random vector, then the 64-bin spectrum of every data interval as the soft input of
 *     the RS decoder) and Appendix C (SNR in 2500 Hz); WSJT-X User Guide (2.7) 18.2.5 / 18.2.6 and Table 8.
 *   - S. Franke K9AN, J. Taylor K1JT, QEX May/June 2016: soft-decision RS decoding by stochastic erasures (rs63.h).
 *   - Non-coherent MFSK detection and its likelihood: J. G. Proakis, "Digital Communications", 4th ed., 5.4 / 14.3
 *     (envelope detector, Rician likelihood with I0); bit likelihoods of Gray-mapped symbols by summing the symbol
 *     likelihoods (log-sum); Goertzel's recursion for single DFT bins (Oppenheim / Schafer, 9.2).
 *   - fsk4_rx.h (own): the capture store, the periodogram candidates, the 1/8-symbol complex dumps with phase
 *     correction for offset and drift, the Fano path (wspr_fec.h) - reused here unchanged.
 * Own design, written from those descriptions; no other JT65 / JT9 decoder consulted.
 *
 * Pipeline: (1) candidates from the averaged periodogram (4096-point FFT of one-symbol windows): JT65 the sync tone's
 * excess over the local floor, JT9 the nine tones' excess. (2) per candidate: complex dumps of 1/8 symbol at the sync
 * tone (JT9: all nine tones), the sync vector correlated over start, +-offset and drift (JT65 also the reversed
 * "OOO" vector). (3a) JT65: Goertzel energies of the 64 data tones in every data interval, Rician symbol
 * likelihoods, stochastic-erasure RS search (rs63.h), acceptance by the codeword's share of the hard decisions'
 * energy. (3b) JT9: Gray-mapped bit likelihoods from the eight data tones, de-interleaving, Fano decoding,
 * re-encoding check. SNR from the sync tone's energy over the noise per tone bin (2500 Hz reference). */
#ifndef JT65_RX_H
#define JT65_RX_H
#include <stdint.h>
#include "fsk4_rx.h"                     /* capture store, FFT, small maths                                         */
#include "jt65_msg.h"

#define JT_NFFT   4096
#define JT_NBIN   2049
#define JT_MAXC   24                     /* candidates tried per minute                                             */
#ifdef JT_JT9                            /* JT9.APP never decodes JT65: its image stays as it was                   */
#define JT65_GUARD 0
#else
#define JT65_GUARD 1                     /* the checks against false JT65 decodes (2026-12-26)                      */
#endif
#ifdef JT65_DEBUG
static const uint8_t *jt65_dbg_truth; static int jt65_dbg_nerr, jt65_dbg_top;
#endif
#define JT_WORK   ((JT_NFFT * 2 + JT_NBIN) * 4 + 64)   /* work bytes (the periodogram is the largest user)         */

struct jt65_dec {
    char msg[28];
    float snr, dt, freq, drift;          /* dB in 2500 Hz, s against the nominal start, sync tone Hz, Hz            */
    int pol;                             /* JT65: 1 = "OOO" (reversed sync)                                         */
    int nhard;                           /* JT65: symbols the RS decoder changed against the hard decisions         */
    int quality;                         /* JT65: codeword energy % of the hard decisions'; JT9: bit agreement %    */
    int trials;                          /* JT65: RS trials used; JT9: Fano cycles / 1000                           */
#if JT65_GUARD
    uint8_t sym[12];                     /* JT65: the message symbols (jt65_decode: images)                         */
#endif
};
struct jt65_rx {
    const struct jt65_mode *M;
    const struct fsk4_store *S;
    uint8_t *work; uint32_t work_bytes;
    float t_nom, dt_min, dt_max, drift; /* nominal start in the capture, DT search range (s), +- drift (Hz)          */
    float flo, fhi;                      /* sync-tone search range (Hz)                                             */
    float zthr, mthr;                    /* candidate score, sync correlation thresholds                            */
    int ntrial;                          /* JT65: RS trials per candidate                                           */
    float qacc;                          /* JT65: acceptance, codeword energy / hard decisions' energy              */
    long fano_cyc;
    int (*poll)(void *); void *poll_arg; /* between steps: 1 = stop                                                 */
    uint32_t seed;
    /* per decode */
    float cf[JT_MAXC], cz[JT_MAXC]; int nc;
    float rms, dscale;
    int8_t *dump; int16_t *rot; uint32_t nd; int ndt;
    float pw[JT9_NSYM][9]; uint8_t have[JT65_NSYM];
    int16_t m0[206], m1[206]; uint8_t map[206];
    float sync_v;                        /* last candidate's normalised sync correlation (tests)                    */
    int last_r; float last_q; int last_found; /* last candidate's outcome (tests)                                   */
};

static uint32_t jt65_ndumps(const struct jt65_mode *M, uint32_t nsamp) { return (uint32_t)((uint64_t)nsamp * 8u * M->sps_den / M->sps_num); }
static inline uint32_t jt65__dstart(const struct jt65_mode *M, uint32_t j) { return (uint32_t)((uint64_t)j * M->sps_num / (8u * M->sps_den)); }
static inline float jt65__dlen(const struct jt65_mode *M) { return (float)M->sps_num / (8.0f * (float)M->sps_den * 8000.0f); }

static void jt65_rx_init(struct jt65_rx *R, const struct jt65_mode *M, const struct fsk4_store *S, void *work, uint32_t bytes)
{
    R->M = M; R->S = S; R->work = (uint8_t *)work; R->work_bytes = bytes;
    R->t_nom = 2.0f; R->dt_min = -2.0f; R->dt_max = 3.0f; R->drift = M->jt9 ? 2.0f : 4.0f;
    R->flo = 200.0f; R->fhi = 2800.0f; R->zthr = M->jt9 ? 1.8f : 2.0f; R->mthr = M->jt9 ? 4.5f : 26.0f;   /* measured: noise tops z 1.5 / 1.8, sync 3.6 / 28 */
    { float top = 3500.0f - (float)(M->ntone - 1) * M->df; if (R->fhi > top) R->fhi = top; }   /* all tones < 3.5 kHz */
    R->ntrial = 4000; R->qacc = 0.60f; R->fano_cyc = 2000000; R->poll = 0; R->poll_arg = 0; R->seed = 0x9e3779b9u;
    wspr_ilv_map(206, R->map);
}

/* (1) candidates from the averaged periodogram */
static void jt65__candidates(struct jt65_rx *R)
{
    const struct jt65_mode *M = R->M; const struct fsk4_store *S = R->S;
    float *re = (float *)(void *)R->work, *im = re + JT_NFFT, *avg = im + JT_NFFT;
    uint32_t L = (M->sps_num + M->sps_den / 2) / M->sps_den; if (L > JT_NFFT) L = JT_NFFT;
    for (int k = 0; k < JT_NBIN; k++) avg[k] = 0;
    float blk[FSK4_BLK]; int nf = 0; uint32_t cb = 0xffffffffu; float e2 = 0;
    for (uint32_t p0 = 0; p0 + 2u * L <= S->n; p0 += 2u * L) {
        for (int i = 0; i < JT_NFFT; i++) { re[i] = 0; im[i] = 0; }
        float ew = 0;
        for (uint32_t i = 0; i < 2u * L; i++) {
            uint32_t p = p0 + i, b = p / FSK4_BLK;
            if (b != cb) { fsk4_store_block(S, b, blk); cb = b; }
            float x = blk[p % FSK4_BLK];
            if (i < L) re[i] = x; else im[i - L] = x;
            ew += x * x;
        }
        e2 += ew / (float)(2u * L);
        fsk4__fft(re, im, JT_NFFT);
        for (int k = 1; k < JT_NBIN - 1; k++) {
            float ar = re[k] + re[JT_NFFT - k], ai = im[k] - im[JT_NFFT - k];
            float br = im[k] + im[JT_NFFT - k], bi = re[JT_NFFT - k] - re[k];
            avg[k] += 0.25f * (ar * ar + ai * ai + br * br + bi * bi);
        }
        nf += 2;
        if ((nf & 15) == 0 && R->poll && R->poll(R->poll_arg)) break;
    }
    R->rms = nf ? md_sqrt(e2 / (float)(nf / 2)) : 0;
    R->nc = 0;
    if (nf < 8) return;
    /* noise floor: per 64-bin block the mean of its lower half, interpolated between block centres */
    float base[33];
    for (int b = 0; b < 32; b++) {
        float v[64]; for (int i = 0; i < 64; i++) v[i] = avg[b * 64 + i + 1];
        for (int i = 1; i < 64; i++) { float t = v[i]; int j = i - 1; while (j >= 0 && v[j] > t) { v[j + 1] = v[j]; j--; } v[j + 1] = t; }
        float s = 0; for (int i = 4; i < 36; i++) s += v[i];
        base[b] = s / 32.0f * 1.1f + 1e-20f;
    }
    base[32] = base[31];
    for (int k = 1; k < JT_NBIN - 1; k++) {
        float x = ((float)k - 32.5f) / 64.0f; int b = x < 0 ? 0 : (int)x; if (b > 31) b = 31;
        float fr = x - (float)b; if (fr < 0) fr = 0; if (fr > 1) fr = 1;
        avg[k] = avg[k] / (base[b] + (base[b + 1] - base[b]) * fr) - 1.0f;
    }
    float bin = 8000.0f / JT_NFFT, dfb = M->df / bin, sig = 2.0f / md_sqrt((float)nf);
    int nt = M->jt9 ? 9 : 1;
    sig *= md_sqrt((float)nt);
    int k0 = (int)(2.0f * R->flo / bin), k1 = (int)(2.0f * R->fhi / bin);
    float prev2 = -1e9f, prev = -1e9f;
    for (int h = k0; h <= k1 + 1; h++) {
        float z = -1e9f;
        if (h <= k1) {
            z = 0; float f = 0.5f * (float)h;
            for (int t = 0; t < nt; t++) {
                float x = f + dfb * (float)t; int k = (int)x;
                if (k < 1 || k >= JT_NBIN - 2) { z = -1e9f; break; }
                z += avg[k] + (avg[k + 1] - avg[k]) * (x - (float)k);
            }
            z /= sig;
        }
        if (prev > prev2 && prev >= z && prev > R->zthr) {
            float f = 0.5f * (float)(h - 1) * bin; int i = R->nc;
            if (i == JT_MAXC && prev <= R->cz[JT_MAXC - 1]) { prev2 = prev; prev = z; continue; }
            if (i == JT_MAXC) i--; else R->nc++;
            while (i > 0 && R->cz[i - 1] < prev) { R->cz[i] = R->cz[i - 1]; R->cf[i] = R->cf[i - 1]; i--; }
            R->cz[i] = prev; R->cf[i] = f;
        }
        prev2 = prev; prev = z;
    }
}

/* (2a) complex dumps of 1/8 symbol at the sync tone (JT9: the nine tones), int8 */
static int jt65__dumps(struct jt65_rx *R, float f0)
{
    const struct jt65_mode *M = R->M; const struct fsk4_store *S = R->S;
    int nt = M->jt9 ? 9 : 1; R->ndt = nt;
    uint32_t nd = jt65_ndumps(M, S->n), per = (uint32_t)nt * 2u + 4u;
    if (nd * per > R->work_bytes) nd = R->work_bytes / per;
    R->nd = nd; R->dump = (int8_t *)(void *)R->work; R->rot = (int16_t *)(void *)(R->work + ((nd * (uint32_t)nt * 2u + 3u) & ~3u));
    float len = (float)M->sps_num / (8.0f * (float)M->sps_den);
    R->dscale = R->rms > 0 ? 16.0f / (R->rms * md_sqrt(len)) : 1.0f;
    float cr[9], ci[9], wr[9], wi[9], ar[9], ai[9], blk[FSK4_BLK];
    for (int t = 0; t < nt; t++) {
        float w = -MD_2PI * (f0 + M->df * (float)t) / 8000.0f;
        wr[t] = md_cos(w); wi[t] = md_sin(w); cr[t] = 1.0f; ci[t] = 0.0f;
    }
    uint32_t p = 0, cb = 0xffffffffu;
    for (uint32_t j = 0; j < nd; j++) {
        uint32_t e = jt65__dstart(M, j + 1);
        for (int t = 0; t < nt; t++) { ar[t] = 0; ai[t] = 0; }
        if ((j & 127u) == 127u && R->poll && R->poll(R->poll_arg)) return -1;
        for (; p < e; p++) {
            uint32_t b = p / FSK4_BLK; if (b != cb) { fsk4_store_block(S, b, blk); cb = b; }
            float x = blk[p % FSK4_BLK];
            for (int t = 0; t < nt; t++) {
                ar[t] += x * cr[t]; ai[t] += x * ci[t];
                float u = cr[t] * wr[t] - ci[t] * wi[t]; ci[t] = cr[t] * wi[t] + ci[t] * wr[t]; cr[t] = u;
            }
        }
        for (int t = 0; t < nt; t++) {
            float g = 1.5f - 0.5f * (cr[t] * cr[t] + ci[t] * ci[t]); cr[t] *= g; ci[t] *= g;
            float vr = md_clamp(ar[t] * R->dscale, -127.f, 127.f), vi = md_clamp(ai[t] * R->dscale, -127.f, 127.f);
            int8_t *d = R->dump + ((uint32_t)t * nd + j) * 2u;
            d[0] = (int8_t)fsk4__rnd(vr); d[1] = (int8_t)fsk4__rnd(vi);
        }
    }
    return 0;
}
/* phase (cycles) at dump j for offset df and total drift D (over the transmission, centred) */
static inline float jt65__phase(const struct jt65_rx *R, uint32_t j, float df, float D)
{
    const struct jt65_mode *M = R->M;
    float dl = jt65__dlen(M), t = ((float)j + 0.5f) * dl, T = (float)M->nsym / M->baud, tc = R->t_nom + 0.5f * T;
    return df * t + 0.5f * D / T * (t - tc) * (t - tc);
}
static void jt65__rot(struct jt65_rx *R, float df, float D)
{
    for (uint32_t j = 0; j < R->nd; j++) {
        float ph = jt65__phase(R, j, df, D); ph -= fsk4__fl(ph);
        R->rot[2 * j] = (int16_t)(16384.0f * md_cos(MD_2PI * ph)); R->rot[2 * j + 1] = (int16_t)(-16384.0f * md_sin(MD_2PI * ph));
    }
}
/* energies of the dumped tones for the symbol starting at dump j */
static void jt65__sym(const struct jt65_rx *R, int32_t j, float *p)
{
    int32_t sr[9], si[9]; int nt = R->ndt;
    for (int t = 0; t < nt; t++) { sr[t] = 0; si[t] = 0; }
    for (int i = 0; i < 8; i++) {
        uint32_t jj = (uint32_t)(j + i); int32_t c = R->rot[2 * jj], s = R->rot[2 * jj + 1];
        for (int t = 0; t < nt; t++) {
            const int8_t *d = R->dump + ((uint32_t)t * R->nd + jj) * 2u;
            sr[t] += (d[0] * c - d[1] * s) >> 6; si[t] += (d[0] * s + d[1] * c) >> 6;
        }
    }
    for (int t = 0; t < nt; t++) { float a = (float)sr[t], b = (float)si[t]; p[t] = a * a + b * b; }
}
static inline int jt65__issync(const struct jt65_mode *M, int k) { return M->jt9 ? jt9_sync(k) : jt65_sync(k); }
/* per symbol: the sync statistic q (sync tone minus the mean data tone; JT65: the sync tone alone) and energy e (JT65: q squared) */
static inline void jt65__q(const struct jt65_rx *R, int32_t j, float *q, float *e)
{
    float p[9]; jt65__sym(R, j, p);
    if (!R->M->jt9) { *q = p[0]; *e = JT65_GUARD ? p[0] * p[0] : p[0]; return; }
    float d = 0; for (int t = 1; t < 9; t++) d += p[t];
    *q = p[0] - d * 0.125f; *e = p[0] + d * 0.125f;
}
/* (2b) sync search over start (dumps s0..s1). Returns the best correlation (energy units), *bs, *pol, *norm */
static float jt65__search(struct jt65_rx *R, int32_t s0, int32_t s1, float df, float D, int allow_flip, int32_t *bs, int *pol, float *norm)
{
    const struct jt65_mode *M = R->M;
    static float q[2][420];
    float best = -1e30f; *bs = s0; *pol = 0; *norm = 0;
    int32_t nd = (int32_t)R->nd, ns = M->nsym;
    float ws = M->jt9 ? 1.0f / 16.0f : 1.0f, wd = M->jt9 ? 1.0f / 69.0f : 1.0f;   /* JT9: balanced weights       */
    jt65__rot(R, df, D);
    for (int r = 0; r < 8; r++) {
        int32_t mlo = fsk4__fdiv8(s0 - r + 7), mhi = fsk4__fdiv8(s1 - r);
        if (mhi < mlo) continue;
        int32_t jm1 = mhi + ns; if (jm1 - mlo > 420) jm1 = mlo + 420;
        for (int32_t m = mlo; m < jm1; m++) {
            int32_t j = r + 8 * m; float *qq = &q[0][m - mlo], *ee = &q[1][m - mlo];
            if (j < 0 || j + 8 > nd) { *qq = 0; *ee = 0; continue; }
            jt65__q(R, j, qq, ee);
        }
        for (int32_t m0 = mlo; m0 <= mhi; m0++) {
            float a = 0, e = 0;
            for (int k = 0; k < ns; k++) {
                int32_t m = m0 + k - mlo; if (m >= jm1 - mlo) break;
                a += jt65__issync(M, k) ? ws * q[0][m] : -wd * q[0][m]; e += q[1][m];
            }
            /* noise sigma scale of a. JT65: from the rms, not the mean: a strong signal's data tone, hit in a few of
             * the intervals only, scored as high as a sync tone against the mean (false decodes, 2026-12-26)        */
            if (JT65_GUARD && !M->jt9) e = md_sqrt(2.0f * e / (float)ns);
            else e = e / (float)ns * (M->jt9 ? 2.0f / 16.0f : 2.0f);
            float v = e > 0 ? a / e : 0;
            if (a > best) { best = a; *bs = r + 8 * m0; *pol = 0; *norm = v; }
            if (allow_flip && -a > best) { best = -a; *bs = r + 8 * m0; *pol = 1; *norm = -v; }
        }
    }
    return best;
}

/* energies of 'nt' tones at f[t] over samples [a, a + L) (Goertzel) */
static void jt65__goertzel(const struct fsk4_store *S, uint32_t a, uint32_t L, const float *f, int nt, float *P)
{
    float c[64], s1[64], s2[64], blk[FSK4_BLK];
    for (int t = 0; t < nt; t++) { c[t] = 2.0f * md_cos(MD_2PI * f[t] / 8000.0f); s1[t] = 0; s2[t] = 0; }
    uint32_t cb = 0xffffffffu;
    for (uint32_t p = a; p < a + L; p++) {
        uint32_t b = p / FSK4_BLK;
        if (b != cb) { if (p >= S->n) break; fsk4_store_block(S, b, blk); cb = b; }
        float x = blk[p % FSK4_BLK];
        for (int t = 0; t < nt; t++) { float v = x + c[t] * s1[t] - s2[t]; s2[t] = s1[t]; s1[t] = v; }
    }
    for (int t = 0; t < nt; t++) P[t] = s1[t] * s1[t] + s2[t] * s2[t] - c[t] * s1[t] * s2[t];
}
static float jt65__lse(const float *x, int n)                   /* ln sum exp                                     */
{
    float m = x[0]; for (int i = 1; i < n; i++) if (x[i] > m) m = x[i];
    float s = 0; for (int i = 0; i < n; i++) s += fsk4__exp2(1.4426950f * (x[i] - m));
    return m + fsk4__ln(s);
}

/* (3a) JT65 at start s (dumps), offset df, drift D, polarity pol */
static int jt65__try65(struct jt65_rx *R, float f0, int32_t s, float df, float D, int pol, struct jt65_dec *out)
{
    const struct jt65_mode *M = R->M; const struct fsk4_store *S = R->S;
    float *sc = (float *)(void *)R->work;                       /* [63][64] normalised energies, codeword order  */
    uint8_t *hard = (uint8_t *)(sc + 63 * 64), *rank = hard + 64; float *rel = (float *)(void *)(rank + 64);
    if ((uint8_t *)(rel + 63) > R->work + R->work_bytes) return -9;
    float T = (float)M->nsym / M->baud, tc = R->t_nom + 0.5f * T, dl = jt65__dlen(M);
    uint32_t L = (uint32_t)(M->sps_num / M->sps_den);
    float nsum = 0, ssum = 0; int nn = 0, nsy = 0, k = 0;
    static float P[64];
    /* fine timing: the sync tone's energy at start offsets of +-1/32 and +-1/16 symbol (the dumps resolve 1/8) */
    int32_t best_o = 0; float best_e = -1;
    for (int o = -2; o <= 2; o++) {
        int32_t off = o * (int32_t)L / 32; float e = 0;
        for (int i = 0; i < JT65_NSYM; i++) {
            if (!(jt65_sync(i) ^ pol)) continue;
            int32_t j = s + 8 * i; if (j < 0) return -1;
            int32_t a = (int32_t)jt65__dstart(M, (uint32_t)j) + off;
            if (a < 0 || (uint32_t)a + L > S->n) return -1;
            float t = ((float)j + 4.0f) * dl, f = f0 + df + D / T * (t - tc);
            jt65__goertzel(S, (uint32_t)a, L, &f, 1, P); e += P[0];
        }
        if (e > best_e) { best_e = e; best_o = off; }
    }
    for (int i = 0; i < JT65_NSYM; i++) {
        int32_t j = s + 8 * i; if (j < 0) return -1;
        uint32_t a = (uint32_t)((int32_t)jt65__dstart(M, (uint32_t)j) + best_o);
        if (a + L > S->n) return -1;
        float t = ((float)j + 4.0f) * dl, fd = f0 + df + D / T * (t - tc);
        if (jt65_sync(i) ^ pol) { float f = fd; jt65__goertzel(S, a, L, &f, 1, P); ssum += P[0]; nsy++; continue; }
        float f[64]; for (int v = 0; v < 64; v++) f[v] = fd + M->df * (float)(v + 2);
        jt65__goertzel(S, a, L, f, 64, P);
        /* slot k carries gray(c) for codeword index c_k: store by codeword index and value */
        int slot = k++; int ci = slot / 9 + (slot % 9) * 7;     /* inverse of jt65_ilv                             */
        float mx = 0, sm = 0; for (int g = 0; g < 64; g++) { sm += P[g]; if (P[g] > mx) mx = P[g]; }
        nsum += sm - mx; nn += 63;
        for (int v = 0; v < 64; v++) sc[ci * 64 + v] = P[jt65_gray((uint8_t)v)];
        if ((slot & 15) == 15 && R->poll && R->poll(R->poll_arg)) return -8;
    }
    if (nn == 0 || nsum <= 0) return -1;
    float nc = nsum / (float)nn, es = ssum / (float)nsy / nc - 1.0f;
    float g = es < 0.5f ? 0.5f : es;
    for (int ci = 0; ci < 63; ci++) {                           /* normalise; likelihoods; hard decisions        */
        float *x = sc + ci * 64, ll[64]; int bi = 0;
        for (int v = 0; v < 64; v++) { x[v] /= nc; ll[v] = fsk4__lni0(2.0f * md_sqrt(g * x[v])); if (x[v] > x[bi]) bi = v; }
        hard[ci] = (uint8_t)bi; rel[ci] = ll[bi] - jt65__lse(ll, 64);   /* ln p1                                 */
    }
    for (int i = 0; i < 63; i++) rank[i] = (uint8_t)i;          /* least reliable first                           */
    for (int i = 1; i < 63; i++) { uint8_t t = rank[i]; int j = i - 1; while (j >= 0 && rel[rank[j]] > rel[t]) { rank[j + 1] = rank[j]; j--; } rank[j + 1] = t; }
#ifdef JT65_DEBUG
    if (jt65_dbg_truth) { int ne = 0, top = 0; for (int i = 0; i < 63; i++) if (hard[rank[i]] != jt65_dbg_truth[rank[i]]) { ne++; if (i >= 40) top++; }
        jt65_dbg_nerr = ne; jt65_dbg_top = top; }
#endif
    static struct rs63_soft P2;
    P2.hard = hard; P2.sc = sc; P2.rank = rank; P2.seed = R->seed; P2.ntrial = R->ntrial; P2.poll = R->poll; P2.poll_arg = R->poll_arg;
    rs63_soft_decode(&P2, 0.92f);
    R->seed = P2.seed;
    R->last_found = P2.found; R->last_q = P2.found ? P2.bscore / P2.hscore : 0;
    if (!P2.found) return -2;
    float q = P2.bscore / P2.hscore;
    if (q < R->qacc) return -3;
    uint8_t m[12], d[9]; for (int i = 0; i < 12; i++) m[i] = P2.best[51 + i];
#if JT65_GUARD
    for (int i = 0; i < 12; i++) out->sym[i] = m[i];
#endif
    jt65_s2d(m, d);
    char txt[28];
    if (jt4_unpack(d, txt)) return -4;
    int i = 0; for (; txt[i] && i < 22; i++) out->msg[i] = txt[i];
    if (pol) { const char *o = " OOO"; for (int z = 0; o[z]; z++) out->msg[i++] = o[z]; }
    out->msg[i] = 0;
    out->snr = fsk4__db(es * M->baud / 2500.0f) + (S->bits == 2 ? 0.45f : S->bits == 3 ? 0.13f : 0.0f);
    out->dt = (float)s * dl + (float)best_o / 8000.0f - R->t_nom; out->freq = f0 + df; out->drift = D; out->pol = pol;
    out->nhard = P2.bnhard; out->quality = (int)(q * 100.0f + 0.5f); out->trials = P2.trials;
    return 0;
}

/* (3b) JT9 */
static int jt65__try9(struct jt65_rx *R, float f0, int32_t s, float df, float D, struct jt65_dec *out)
{
    const struct jt65_mode *M = R->M;
    int32_t nd = (int32_t)R->nd; float nsum = 0, ssum = 0; int nn = 0, nsy = 0;
    jt65__rot(R, df, D);
    for (int k = 0; k < JT9_NSYM; k++) {
        int32_t j = s + 8 * k;
        R->have[k] = j >= 0 && j + 8 <= nd;
        if (!R->have[k]) continue;
        jt65__sym(R, j, R->pw[k]);
        if (jt9_sync(k)) { ssum += R->pw[k][0]; nsy++; continue; }
        float mx = 0, sm = 0; for (int t = 1; t < 9; t++) { sm += R->pw[k][t]; if (R->pw[k][t] > mx) mx = R->pw[k][t]; }
        nsum += sm - mx + R->pw[k][0]; nn += 8;
    }
    if (nn < 300 || nsum <= 0 || nsy < 8) return -1;
    float nc = nsum / (float)nn, es = ssum / (float)nsy / nc - 1.0f, g = es < 0.5f ? 0.5f : es;
    static float llr[207];
    for (int k = 0, i = 0; k < JT9_NSYM; k++) {
        if (jt9_sync(k)) continue;
        float ll[8];
        if (R->have[k]) for (int t = 0; t < 8; t++) ll[t] = fsk4__lni0(2.0f * md_sqrt(g * R->pw[k][t + 1] / nc));
        for (int b = 0; b < 3; b++, i++) {
            if (!R->have[k]) { llr[i] = 0; continue; }
            float a1[4], a0[4]; int n1 = 0, n0 = 0;
            for (int t = 0; t < 8; t++) { int v = jt65_igray((uint8_t)t); if (v >> (2 - b) & 1) a1[n1++] = ll[t]; else a0[n0++] = ll[t]; }
            llr[i] = jt65__lse(a1, 4) - jt65__lse(a0, 4);
        }
    }
    uint8_t d[9]; int32_t met = 0; long cyc = 0; int ok = -1;
    static const float scl[2] = { 1.0f, 0.6f };
    for (int a = 0; a < 2 && ok; a++) {
        for (int p = 0; p < 206; p++) {
            float Lv = llr[R->map[p]] * scl[a];
            Lv = md_clamp(Lv, -30.f, 30.f);
            float p1 = 1.0f / (1.0f + fsk4__exp2(-1.4426950f * Lv)), p0 = 1.0f - p1;
            if (p1 < 0.001f) p1 = 0.001f;
            if (p0 < 0.001f) p0 = 0.001f;
            R->m1[p] = (int16_t)(8.0f * (fsk4__log2(2.0f * p1) - 0.5f) + (p1 > 0.5f ? 0.5f : -0.5f));
            R->m0[p] = (int16_t)(8.0f * (fsk4__log2(2.0f * p0) - 0.5f) + (p0 > 0.5f ? 0.5f : -0.5f));
        }
        ok = wspr_fano_n(R->m0, R->m1, 72, 16, R->fano_cyc, d, &met, &cyc);
        if (R->poll && R->poll(R->poll_arg)) break;
    }
    if (ok) return -2;
    { int z = 1; for (int k = 0; k < 9; k++) if (d[k]) z = 0; if (z) return -5; }
    char txt[28]; if (jt4_unpack(d, txt)) return -4;
    uint8_t tn[JT9_NSYM]; jt9_tones(d, tn);
    int agree = 0, n = 0;
    for (int k = 0; k < JT9_NSYM; k++) {
        if (!R->have[k] || jt9_sync(k)) continue;
        int bt = 1; for (int t = 2; t < 9; t++) if (R->pw[k][t] > R->pw[k][bt]) bt = t;
        agree += bt == tn[k]; n++;
    }
    int i = 0; for (; txt[i] && i < 27; i++) out->msg[i] = txt[i];
    out->msg[i] = 0;
    out->snr = fsk4__db(es * M->baud / 2500.0f) + (R->S->bits == 2 ? 0.45f : R->S->bits == 3 ? 0.13f : 0.0f);
    out->dt = (float)s * jt65__dlen(M) - R->t_nom; out->freq = f0 + df; out->drift = D; out->pol = 0;
    out->nhard = 0; out->quality = n ? agree * 100 / n : 0; out->trials = (int)(cyc / 1000);
    return 0;
}

/* (1)-(3): decode the stored minute. Returns the number of decodes (at most maxout) */
static int jt65_decode(struct jt65_rx *R, struct jt65_dec *out, int maxout)
{
    const struct jt65_mode *M = R->M;
    jt65__candidates(R);
    R->sync_v = -1e9f;
    int no = 0; float dl = jt65__dlen(M);
    int32_t s0 = (int32_t)((R->t_nom + R->dt_min) / dl), s1 = (int32_t)((R->t_nom + R->dt_max) / dl);
    if (s0 < 0) s0 = 0;
    float cfs[JT_MAXC]; int nc = R->nc; for (int c = 0; c < nc; c++) cfs[c] = R->cf[c];   /* work is reused     */
    for (int c = 0; c < nc && no < maxout; c++) {
        if (R->poll && R->poll(R->poll_arg)) break;
        float f0 = cfs[c]; int dup = 0;
        for (int i = 0; i < no; i++) { float e = out[i].freq - f0; if (e < 0) e = -e; if (e < 1.5f * M->df + 1.0f) dup = 1; }
        if (dup) continue;
        if (jt65__dumps(R, f0)) break;
        float best = -1e30f, bdf = 0, bD = 0, bn = 0; int32_t bs = s0; int bpol = 0, flip = !M->jt9;
        for (int i = -2; i <= 2; i++) {                         /* +-1 Hz in half-Hz steps over the start range    */
            int32_t s; int pol; float nv, v = jt65__search(R, s0, s1, 0.5f * (float)i, 0, flip, &s, &pol, &nv);
            if (v > best) { best = v; bdf = 0.5f * (float)i; bs = s; bpol = pol; bn = nv; }
        }
        if (bn > R->sync_v) R->sync_v = bn;
        if (bn < R->mthr) continue;
        int32_t n0 = bs > 2 ? bs - 2 : 0, n1 = bs + 2;
        for (int i = -1; i <= 1; i += 2) {                      /* +-0.25 Hz                                       */
            int32_t s; int pol; float nv, df = bdf + 0.25f * (float)i, v = jt65__search(R, n0, n1, df, 0, 0, &s, &pol, &nv);
            if (pol == bpol && v > best) { best = v; bs = s; bdf = df; }
            if (bpol && !flip) break;
        }
        if (R->drift > 0) {
            float b2 = best; int32_t s2 = bs;
            for (int di = -4; di <= 4; di++) {
                if (!di) continue;
                float Dd = R->drift * 0.25f * (float)di; int32_t s; int pol; float nv;
                float v = bpol ? -1e30f : jt65__search(R, n0, n1, bdf, Dd, 0, &s, &pol, &nv);
                if (v > b2) { b2 = v; bD = Dd; s2 = s; }
            }
            bs = s2;
        }
        struct jt65_dec d; int r;
        if (M->jt9) {
            r = jt65__try9(R, f0, bs, bdf, bD, &d);
            for (int k = -1; k <= 1 && r && r != -8; k += 2) r = jt65__try9(R, f0, bs + k, bdf, bD, &d);
        } else {
            r = jt65__try65(R, f0, bs, bdf, bD, bpol, &d);
        }
        R->last_r = r;
        if (r == -8) break;
        if (r) continue;
        for (int i = 0; i < no; i++) { int e = 1; for (int k = 0; d.msg[k] || out[i].msg[k]; k++) if (d.msg[k] != out[i].msg[k]) { e = 0; break; } if (e) { dup = 1; break; } }
#if JT65_GUARD
        /* JT65: the image of a strong signal, heard some tones beside its sync tone: a shift by a power of two tones XORs
         * most Gray symbols with 0 or one constant, and codeword XOR constant is a codeword too (alpha^0 is no root of the
         * generator). Two real messages are related like this once in 2^66                                        */
        for (int i = 0; i < no && !M->jt9; i++) { int k = 1; uint8_t x = (uint8_t)(d.sym[0] ^ out[i].sym[0]); while (k < 12 && (d.sym[k] ^ out[i].sym[k]) == x) k++; if (k == 12) dup = 1; }
#endif
        if (dup) continue;
        out[no++] = d;
    }
    return no;
}
#endif
