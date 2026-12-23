/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: "The MFSK FEC Coder", N. Porcino IZ8BLY & M. Greenman ZL1BPU, ver 1.0, 11 July 2000
 * (qsl.net/zl1bpu/MFSK/FECcoder.htm: R = 1/2, K = 7, Dibit1 = O1+O3+O4+O6+O7, Dibit2 = O1+O2+O3+O4+O7, Dibit1 sent
 * first); "The IZ8BLY Diagonal Interleaver", N. Porcino, 07 July 2000 (qsl.net/zl1bpu/MFSK/Interleaver.htm: n x n
 * diagonal tables, 10 of them concatenated, no synchronisation needed); MFSK16 specification rev 1.2, ZL1BPU, C.9;
 * A. J. Viterbi, IEEE Trans. Inf. Theory 13 (1967) and G. D. Forney, Proc. IEEE 61 (1973) for the decoder.
 *
 * The MFSK16 / THOR error-correcting layer. Header-only, freestanding, no malloc, float.
 *   encoder:  struct c7_enc E = {0}; int pair = c7_enc(&E, bit);     bit 1 = Dibit1 (first sent), bit 0 = Dibit2
 *   decoder:  struct c7_vit V; c7_vit_init(&V); int b = c7_vit_step(&V, s1, s2);
 *             soft values, + = 1, for Dibit1 and Dibit2; returns the bit decided C7_DEPTH steps ago, -1 while
 *             filling. V.agree: how often the received hard bits agree with the decoded path (about 1 on a good
 *             signal, 0.5 on noise), the squelch figure.
 *   interleaver (4 bits per symbol, L tables): out[k][r] = in[k - r L][r], row 0 = the first (heaviest) bit.
 *             c7_il_tx(&I, L, nib) -> the interleaved nibble; c7_il_rx(&I, L, soft[4]) undoes it on soft values
 *             (delay 3 L symbols).
 * Register: reg = reg << 1 | bit (O1 = the newest bit = bit 0), so the taps are 0x6d (Dibit1) and 0x4f (Dibit2).
 */
#ifndef APP_CONV7_H
#define APP_CONV7_H
#include <stdint.h>
#include "mdsp.h"

#define C7_P1 0x6d
#define C7_P2 0x4f
#define C7_DEPTH 48
#define C7_ILMAX 10

static inline int c7_par(uint32_t v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return (int)(v & 1u); }
static inline int c7_out(uint32_t reg) { return c7_par(reg & C7_P1) << 1 | c7_par(reg & C7_P2); }

struct c7_enc { uint32_t reg; };
static inline int c7_enc(struct c7_enc *e, int bit) { e->reg = (e->reg << 1 | (uint32_t)(bit & 1)) & 0x7fu; return c7_out(e->reg); }

struct c7_vit {
    float m[64];                    /* path metrics per state (the last six bits, newest = bit 0)                    */
    uint32_t dh[C7_DEPTH], dl[C7_DEPTH];   /* per step: which predecessor won, for states 32..63 / 0..31            */
    uint8_t hard[C7_DEPTH];         /* received hard decisions per step (2 bits)                                     */
    int n, p;
    uint32_t oreg;                  /* decoded bits re-encoded, for the agreement figure                              */
    float agree;
};
static void c7_vit_init(struct c7_vit *v)
{
    for (int i = 0; i < 64; i++) v->m[i] = 0;
    v->n = v->p = 0; v->oreg = 0; v->agree = 0.5f;
}
MD_HOT static int c7_vit_step(struct c7_vit *v, float s1, float s2)
{
    float nm[64], best = -1e30f; uint32_t hi = 0, lo = 0; int bs = 0;
    for (int ns = 0; ns < 64; ns++) {
        int o0 = c7_out((uint32_t)ns), o1 = c7_out((uint32_t)ns | 64u);
        float a = v->m[ns >> 1] + ((o0 & 2) ? s1 : -s1) + ((o0 & 1) ? s2 : -s2);
        float b = v->m[(ns >> 1) | 32] + ((o1 & 2) ? s1 : -s1) + ((o1 & 1) ? s2 : -s2);
        if (b > a) { a = b; if (ns & 32) hi |= 1u << (ns & 31); else lo |= 1u << ns; }
        nm[ns] = a;
        if (a > best) { best = a; bs = ns; }
    }
    for (int i = 0; i < 64; i++) v->m[i] = nm[i] - best;           /* keep the numbers small                     */
    v->dh[v->p] = hi; v->dl[v->p] = lo;
    v->hard[v->p] = (uint8_t)((s1 > 0) << 1 | (s2 > 0));
    int p = v->p; v->p = (v->p + 1) % C7_DEPTH;
    if (v->n < C7_DEPTH - 1) { v->n++; return -1; }
    int s = bs;                                                     /* trace back to the oldest step             */
    for (int k = 0; k < C7_DEPTH - 1; k++) {
        uint32_t d = (s & 32) ? (v->dh[p] >> (s & 31)) & 1u : (v->dl[p] >> s) & 1u;
        s = (s >> 1) | (int)(d << 5);
        p = (p + C7_DEPTH - 1) % C7_DEPTH;
    }
    int bit = s & 1;                                                /* the input bit of that oldest step         */
    v->oreg = (v->oreg << 1 | (uint32_t)bit) & 0x7fu;
    int e = c7_out(v->oreg), h = v->hard[p];
    v->agree += 0.03f * ((float)(((e ^ h) & 2) == 0) * 0.5f + (float)(((e ^ h) & 1) == 0) * 0.5f - v->agree);
    return bit;
}

/* IZ8BLY diagonal interleaver, 4 bits per symbol, L concatenated 4 x 4 tables: row r is delayed by r L symbols */
struct c7_il { float s[3 * C7_ILMAX + 1][4]; uint8_t t[3 * C7_ILMAX + 1]; int p, fill; };
static void c7_il_init(struct c7_il *il) { char *c = (char *)il; for (unsigned i = 0; i < sizeof *il; i++) c[i] = 0; }
static int c7_il_tx(struct c7_il *il, int L, int nib)
{
    int n = 3 * L + 1, out = 0;
    il->t[il->p] = (uint8_t)nib;
    for (int r = 0; r < 4; r++) {                                   /* row r (bit 3 - r of the nibble), r L back  */
        int q = (il->p + n - r * L) % n;
        out |= il->t[q] & (8 >> r);
    }
    il->p = (il->p + 1) % n;
    return out;
}
/* soft in (4 values, row 0 first) -> soft out for the symbol 3 L back; returns 0 while still filling */
static int c7_il_rx(struct c7_il *il, int L, float *s)
{
    int n = 3 * L + 1;
    for (int r = 0; r < 4; r++) il->s[il->p][r] = s[r];
    for (int r = 0; r < 4; r++) s[r] = il->s[(il->p + n - (3 - r) * L) % n][r];   /* row r waits (3 - r) L        */
    il->p = (il->p + 1) % n;
    if (il->fill < 3 * L) { il->fill++; return 0; }
    return 1;
}
#endif
