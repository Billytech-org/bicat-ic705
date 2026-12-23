/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: QEX July/August 2020 (Franke, Somerville, Taylor) section 3 (the (174,91) LDPC code: generator
 * and parity-check matrices of ref. [14]) and section 6 (belief propagation, then ordered-statistics decoding);
 * BP = the sum-product algorithm in the log-likelihood domain, Lin & Costello, Error Control Coding, 2nd ed., ch. 17.6;
 * OSD = Fossorier & Lin, "Soft-decision decoding of linear block codes based on ordered statistics", IEEE Trans. IT
 * 41(5), 1995 (order-1 reprocessing; the most reliable basis by Gaussian elimination on the generator matrix).
 *
 * FT8 / FT4 (174,91) LDPC: encode, BP decode, OSD-1 fallback. Header-only, no libc, no malloc.
 *   ftx_ldpc_encode(a91, cw);                     a91 = 12 bytes (77 bits + CRC-14), cw = 174 bits as bytes 0/1
 *   int e = ftx_bp_decode(llr, iters, cw, &bp);   llr[174] = log P(0) / P(1); returns unsatisfied checks (0 = ok)
 *   int ok = ftx_osd_decode(llr, cw, &osd, n);    1 = a codeword with a valid CRC was found (n flips tried) */
#ifndef FTX_LDPC_H
#define FTX_LDPC_H
#include <stdint.h>
#include "ftx_ldpc_tab.h"
#include "ftx_math.h"
#include "ftx_pack.h"

static void ftx_ldpc_encode(const uint8_t *a91, uint8_t *cw)
{
    for (int i = 0; i < 91; i++) cw[i] = (uint8_t)((a91[i >> 3] >> (7 - (i & 7))) & 1u);
    for (int r = 0; r < 83; r++) {
        uint8_t x = 0;
        for (int k = 0; k < 12; k++) x ^= (uint8_t)(FTX_GEN[r][k] & a91[k]);
        x ^= (uint8_t)(x >> 4); x ^= (uint8_t)(x >> 2); x ^= (uint8_t)(x >> 1);
        cw[91 + r] = x & 1u;
    }
}
/* codeword bits 0..90 -> 12 bytes; 1 if the CRC-14 matches */
static int ftx_cw_to_a91(const uint8_t *cw, uint8_t *a91)
{
    for (int i = 0; i < 12; i++) a91[i] = 0;
    for (int i = 0; i < 91; i++) if (cw[i]) a91[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
    uint8_t a77[10]; for (int i = 0; i < 10; i++) a77[i] = a91[i];
    a77[9] &= 0xf8u;
    return ftx_crc14(a77) == (uint16_t)((a91[9] & 7u) << 11 | a91[10] << 3 | a91[11] >> 5);
}
static int ftx_syndrome(const uint8_t *cw)
{
    int bad = 0;
    for (int m = 0; m < 83; m++) {
        int s = 0;
        for (int k = 0; k < 7; k++) if (FTX_MN[m][k] != 255) s ^= cw[FTX_MN[m][k]];
        bad += s;
    }
    return bad;
}

static inline float ftx__tanh_half(float x)            /* tanh(x / 2)                                               */
{
    if (x > 30.f) return 1.f;
    if (x < -30.f) return -1.f;
    float e = ftx_expf(x);
    return (e - 1.f) / (e + 1.f);
}
static inline float ftx__atanh2(float y)               /* 2 atanh(y)                                                */
{
    if (y > 0.9999999f) y = 0.9999999f;
    if (y < -0.9999999f) y = -0.9999999f;
    return ftx_logf((1.f + y) / (1.f - y));
}

struct ftx_bp { float tov[174][3]; float toc[83][7]; };

static int ftx_bp_decode(const float *llr, int iters, uint8_t *cw, struct ftx_bp *B)
{
    for (int n = 0; n < 174; n++) B->tov[n][0] = B->tov[n][1] = B->tov[n][2] = 0.f;
    int best = 999, still = 0;
    for (int it = 0; it <= iters; it++) {
        int bad = 0;
        for (int n = 0; n < 174; n++) {                /* hard decision                                             */
            float l = llr[n] + B->tov[n][0] + B->tov[n][1] + B->tov[n][2];
            cw[n] = l < 0.f;
        }
        bad = ftx_syndrome(cw);
        if (bad == 0) return 0;
        if (bad < best) { best = bad; still = 0; }
        else if (++still > 10 && it > 15) break;       /* no progress: give up early                                */
        if (it == iters) break;
        for (int m = 0; m < 83; m++)                   /* variable -> check                                         */
            for (int k = 0; k < 7; k++) {
                int n = FTX_MN[m][k]; if (n == 255) continue;
                float l = llr[n];
                for (int j = 0; j < 3; j++) if (FTX_NM[n][j] != m) l += B->tov[n][j];
                B->toc[m][k] = ftx__tanh_half(l);    /* tanh(L/2), L = log P0/P1                                   */
            }
        for (int m = 0; m < 83; m++)                   /* check -> variable                                         */
            for (int k = 0; k < 7; k++) {
                int n = FTX_MN[m][k]; if (n == 255) continue;
                float p = 1.f;
                for (int j = 0; j < 7; j++) if (j != k && FTX_MN[m][j] != 255) p *= B->toc[m][j];
                float v = ftx__atanh2(p);
                for (int j = 0; j < 3; j++) if (FTX_NM[n][j] == m) B->tov[n][j] = v;
            }
    }
    return best;
}

/* ---------------------------------------------------------------- OSD (order 1) */
struct ftx_osd {
    uint8_t g[91][23];                                 /* systematic generator, columns permuted (174 bits / row)   */
    uint8_t perm[174];
    float rel[174];
};
static inline int ftx__gb(const uint8_t *row, int c) { return (row[c >> 3] >> (7 - (c & 7))) & 1; }
static inline void ftx__gx(uint8_t *row, int c) { row[c >> 3] ^= (uint8_t)(0x80u >> (c & 7)); }

/* returns 1 and the codeword in cw when a candidate with a valid CRC and a good metric is found */
static int ftx_osd_decode(const float *llr, uint8_t *cw, struct ftx_osd *W, int maxflips)
{
    /* full generator 91 x 174: identity | parity part */
    for (int i = 0; i < 91; i++) {
        for (int k = 0; k < 23; k++) W->g[i][k] = 0;
        ftx__gx(W->g[i], i);
        for (int r = 0; r < 83; r++) if ((FTX_GEN[r][i >> 3] >> (7 - (i & 7))) & 1u) ftx__gx(W->g[i], 91 + r);
    }
    /* order the positions by reliability |llr| (insertion sort, 174 entries) */
    for (int i = 0; i < 174; i++) { W->perm[i] = (uint8_t)i; W->rel[i] = ftx_fabsf(llr[i]); }
    for (int i = 1; i < 174; i++) {
        uint8_t p = W->perm[i]; float r = W->rel[p]; int j = i - 1;
        while (j >= 0 && W->rel[W->perm[j]] < r) { W->perm[j + 1] = W->perm[j]; j--; }
        W->perm[j + 1] = p;
    }
    /* Gaussian elimination: pick 91 independent most reliable columns (in perm order) */
    uint8_t basis[91]; int nb = 0;
    for (int pi = 0; pi < 174 && nb < 91; pi++) {
        int c = W->perm[pi], piv = -1;
        for (int r = nb; r < 91; r++) if (ftx__gb(W->g[r], c)) { piv = r; break; }
        if (piv < 0) continue;
        if (piv != nb) for (int k = 0; k < 23; k++) { uint8_t t = W->g[piv][k]; W->g[piv][k] = W->g[nb][k]; W->g[nb][k] = t; }
        for (int r = 0; r < 91; r++) if (r != nb && ftx__gb(W->g[r], c)) for (int k = 0; k < 23; k++) W->g[r][k] ^= W->g[nb][k];
        basis[nb++] = (uint8_t)c;
    }
    if (nb < 91) return 0;
    /* order-0: hard decisions on the basis positions -> codeword; order-1: flip each of the least reliable basis bits */
    uint8_t hd[174]; for (int i = 0; i < 174; i++) hd[i] = llr[i] < 0.f;
    uint8_t c0[23], ct[23];
    for (int k = 0; k < 23; k++) c0[k] = 0;
    for (int r = 0; r < 91; r++) if (hd[basis[r]]) for (int k = 0; k < 23; k++) c0[k] ^= W->g[r][k];
    float bestd = 1e30f; int found = 0;
    for (int f = -1; f < maxflips && f < 91; f++) {
        for (int k = 0; k < 23; k++) ct[k] = c0[k];
        if (f >= 0) { int r = 90 - f; for (int k = 0; k < 23; k++) ct[k] ^= W->g[r][k]; }
        float d = 0.f;                                 /* correlation discrepancy                                   */
        for (int i = 0; i < 174; i++) if (ftx__gb(ct, i) != hd[i]) d += ftx_fabsf(llr[i]);
        if (d >= bestd) continue;
        uint8_t t[174]; for (int i = 0; i < 174; i++) t[i] = (uint8_t)ftx__gb(ct, i);
        uint8_t a91[12];
        if (!ftx_cw_to_a91(t, a91)) continue;
        bestd = d; found = 1;
        for (int i = 0; i < 174; i++) cw[i] = t[i];
    }
    return found;
}
#endif
