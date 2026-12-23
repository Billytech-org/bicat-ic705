/* wspr_fec.h - WSPR channel coding: K = 32, r = 1/2 convolutional code, bit-reversal interleaver, sync vector, and a
 * Fano sequential decoder. Header-only, freestanding (no libc, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - G4JNT, "Non-normative specification of WSPR protocol" (2009): 50-bit source block + 31 zero tail bits, K = 32
 *     r = 1/2 code with the Layland-Lushbaugh polynomials 0xF2D05351 / 0xE4613C47 (parity of register AND polynomial,
 *     polynomial 1 first), interleaving by 8-bit bit reversal of the index (indices >= 162 skipped), 162-bit sync
 *     vector, channel symbol = sync + 2 * data.
 *   - J. W. Layland, W. A. Lushbaugh, "A flexible high-speed sequential decoder for deep space channels", IEEE Trans.
 *     Commun. Technol. COM-19 (1971): the K = 32 rate 1/2 code.
 *   - R. M. Fano, "A heuristic discussion of probabilistic decoding", IEEE Trans. IT-9 (1963), and S. Lin,
 *     D. J. Costello, "Error Control Coding" (2nd ed.), section 13.3 (the Fano algorithm, its flowchart and the
 *     Fano metric log2(P(r|c) / P(r)) - R).
 * Written from those descriptions; no other implementation consulted.
 * 2026-12-07: the code, interleaver and Fano decoder take the length (JT4: 72 bits / 206 symbols, PI4: 42 / 146; the
 * same code and interleaving rule, K1JT's WSJT-X User Guide 18.2.4 and the PI4 specification, OZ2M / DJ5HG). */
#ifndef WSPR_FEC_H
#define WSPR_FEC_H
#include <stdint.h>

#define WSPR_NSYM   162          /* channel symbols                                                    */
#define WSPR_NBITS  50           /* source bits                                                        */
#define WSPR_NTAIL  31           /* zero tail bits (K - 1)                                             */
#define WSPR_NDEC   (WSPR_NBITS + WSPR_NTAIL)   /* 81 bits through the encoder                            */
#define WSPR_POLY1  0xF2D05351u
#define WSPR_POLY2  0xE4613C47u

/* the 162-bit sync vector, symbol 0 first, packed LSB-first in 32-bit words */
static const uint32_t wspr_sync_w[6] = { 0x07a47103u, 0x58b340a4u, 0x56349558u, 0xe2cdc904u, 0x63580ca0u, 0x00000000u };
static inline int wspr_sync(int i) { return (int)(wspr_sync_w[i >> 5] >> (i & 31) & 1u); }

static inline int wspr__par(uint32_t x) { x ^= x >> 16; x ^= x >> 8; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1; return (int)(x & 1u); }
static inline int wspr__rev8(int i) { int r = 0; for (int k = 0; k < 8; k++) if (i & (1 << k)) r |= 0x80 >> k; return r; }

/* ---- the generic K = 32 r = 1/2 code (also JT4: 72 bits / 206 symbols, PI4: 42 bits / 146 symbols) ----
 * data: nbits source bits MSB first (bit 0 = data[0] bit 7); code[2 * (nbits + 31)]: the encoder output in order. */
#define WSPR_CC_MAXBITS 72
#define WSPR_CC_MAXDEC  (WSPR_CC_MAXBITS + WSPR_NTAIL)
static void wspr_cc_encode(const uint8_t *data, int nbits, uint8_t *code)
{
    uint32_t reg = 0; int k = 0;
    for (int i = 0; i < nbits + WSPR_NTAIL; i++) {
        int b = i < nbits ? (data[i >> 3] >> (7 - (i & 7))) & 1 : 0;
        reg = reg << 1 | (uint32_t)b;
        code[k++] = (uint8_t)wspr__par(reg & WSPR_POLY1);
        code[k++] = (uint8_t)wspr__par(reg & WSPR_POLY2);
    }
}
/* the bit-reversal interleaver of nsym (<= 256) symbols: map[p] = the channel symbol that carries code bit p */
static void wspr_ilv_map(int nsym, uint8_t *map)
{
    for (int i = 0, p = 0; i < 256 && p < nsym; i++) { int j = wspr__rev8(i); if (j < nsym) map[p++] = (uint8_t)j; }
}

/* data[0..6]: the 50 source bits MSB first (bit 0 of the message = data[0] bit 7). tones[162]: 0..3 */
static void wspr_encode_tones(const uint8_t data[7], uint8_t tones[WSPR_NSYM])
{
    uint8_t code[WSPR_NSYM], map[WSPR_NSYM];
    wspr_cc_encode(data, WSPR_NBITS, code); wspr_ilv_map(WSPR_NSYM, map);
    for (int p = 0; p < WSPR_NSYM; p++) tones[map[p]] = (uint8_t)(wspr_sync(map[p]) + 2 * code[p]);
}
/* the channel symbol that carries code bit p (de-interleaving map) */
static void wspr_deint_map(uint8_t map[WSPR_NSYM]) { wspr_ilv_map(WSPR_NSYM, map); }

/* ---- Fano sequential decoder ----
 * m0[p], m1[p]: integer Fano metrics of code bit p (in encoder output order) being 0 / 1. nbits: source bits
 * (<= WSPR_CC_MAXBITS), followed by the 31 tail bits. delta: threshold step. maxcyc: limit of forward + backward
 * moves. Returns 0 and data[(nbits + 7) / 8] on success, -1 when the limit is hit.
 * *metric gets the final path metric, *cycles the moves used. */
struct wspr_fnode { uint32_t reg; int32_t M; int16_t bm[2]; uint8_t tried; uint8_t best; };
static int wspr_fano_n(const int16_t *m0, const int16_t *m1, int nbits, int delta, long maxcyc, uint8_t *data, int32_t *metric, long *cycles)
{
    static struct wspr_fnode nd[WSPR_CC_MAXDEC + 1];
    const int ndec = nbits + WSPR_NTAIL;
    int i = 0; int32_t T = 0; long cyc = 0;
    /* branch metrics of node i (both branches; only 0 in the tail) */
    #define WSPR__BM(n, d) do { \
        uint32_t r0 = (n)->reg << 1, r1 = r0 | 1u; const int p = 2 * (d); \
        (n)->bm[0] = (int16_t)((wspr__par(r0 & WSPR_POLY1) ? m1[p] : m0[p]) + (wspr__par(r0 & WSPR_POLY2) ? m1[p + 1] : m0[p + 1])); \
        if ((d) < nbits) { (n)->bm[1] = (int16_t)((wspr__par(r1 & WSPR_POLY1) ? m1[p] : m0[p]) + (wspr__par(r1 & WSPR_POLY2) ? m1[p + 1] : m0[p + 1])); \
                                (n)->best = (n)->bm[1] > (n)->bm[0]; } \
        else { (n)->bm[1] = -32000; (n)->best = 0; } \
        (n)->tried = 0; } while (0)
    nd[0].reg = 0; nd[0].M = 0; WSPR__BM(&nd[0], 0);
    for (;;) {
        if (++cyc > maxcyc) { *cycles = cyc; return -1; }
        struct wspr_fnode *n = &nd[i];
        int b = n->tried ? !n->best : n->best;                      /* the branch to look at                         */
        int32_t Mn = n->M + n->bm[b];
        if (Mn >= T) {                                              /* forward                                       */
            struct wspr_fnode *q = &nd[i + 1];
            q->reg = n->reg << 1 | (uint32_t)b; q->M = Mn;
            if (n->M < T + delta) while (Mn >= T + delta) T += delta;  /* first visit: tighten                         */
            i++;
            if (i == ndec) break;
            WSPR__BM(q, i);
            continue;
        }
        for (;;) {                                                  /* look back                                     */
            if (i > 0 && nd[i - 1].M >= T) {
                i--; struct wspr_fnode *pn = &nd[i];
                if (!pn->tried && i < nbits) { pn->tried = 1; break; }   /* the next-best branch               */
                if (++cyc > maxcyc) { *cycles = cyc; return -1; }
                continue;                                           /* both tried (or tail): further back           */
            }
            T -= delta; nd[i].tried = 0; break;                     /* cannot go back: loosen, best branch again     */
        }
    }
    #undef WSPR__BM
    for (int k = 0; k < (nbits + 7) / 8; k++) data[k] = 0;
    for (int k = 0; k < nbits; k++) if (nd[k + 1].reg & 1u) data[k >> 3] |= (uint8_t)(0x80 >> (k & 7));
    *metric = nd[ndec].M; *cycles = cyc;
    return 0;
}
static int wspr_fano(const int16_t *m0, const int16_t *m1, int delta, long maxcyc, uint8_t data[7], int32_t *metric, long *cycles)
{
    return wspr_fano_n(m0, m1, WSPR_NBITS, delta, maxcyc, data, metric, cycles);
}
#endif
