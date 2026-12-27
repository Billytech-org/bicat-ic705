/* rs63.h - the JT65 Reed-Solomon code RS(63,12) over GF(64): systematic encoder, errors-and-erasures decoder
 * (Berlekamp-Massey + Chien + Forney) and a stochastic-erasure soft-decision search on top of it.
 * Header-only, freestanding (no libc, no libm, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - J. Taylor K1JT, "The JT65 Communications Protocol", QEX Sept./Oct. 2005, sections 5 and 10: RS(63,12), 72-bit
 *     message as twelve 6-bit symbols, 51 parity symbols, its Figure 2 example vectors.
 *   - S. Franke K9AN, J. Taylor K1JT, "Open Source Soft-Decision Decoder for the JT65 (63,12) Reed-Solomon Code",
 *     QEX May/June 2016: the idea of the stochastic erasure search (symbols ranked by the reliability of their hard
 *     decision, random erasure sets weighted towards the unreliable ones, an errors-and-erasures decoder per trial,
 *     candidates judged by a soft distance). Rank weights, trial schedule and acceptance metric here are own,
 *     tuned on the host tests (apps/jt65/test).
 *   - Textbook RS decoding: S. Lin, D. J. Costello, "Error Control Coding", 2nd ed., ch. 7 (BM algorithm, Chien
 *     search, Forney's formula) and R. E. Blahut, "Algebraic Codes for Data Transmission", ch. 7 (erasures folded in
 *     by starting Berlekamp-Massey from the erasure locator).
 *   - Code parameters measured (data only) on the paper's Figure 2 vectors and on the channel symbols printed by the
 *     jt65code program of the Debian wsjtx 2.6.1 package, used as a black box (apps/jt65/test/derive.py): field
 *     polynomial x^6 + x + 1, generator roots alpha^3 .. alpha^53, codeword c(x) = x^51 d(x) + parity with message
 *     symbol i at x^(51 + i), parity at x^0 .. x^50.
 * Written from those descriptions; no other implementation consulted. */
#ifndef RS63_H
#define RS63_H
#include <stdint.h>

#define RS63_N    63
#define RS63_K    12
#define RS63_NR   51                     /* parity symbols / roots                                                  */
#define RS63_FCR  3                      /* first root alpha^3                                                      */

static uint8_t rs63_exp[2 * RS63_N + 2], rs63_log[64]; static uint8_t rs63_gen[RS63_NR + 1]; static int rs63_ready;

static void rs63_init(void)
{
    if (rs63_ready) return;
    unsigned x = 1;
    for (int i = 0; i < RS63_N; i++) { rs63_exp[i] = (uint8_t)x; rs63_log[x] = (uint8_t)i; x <<= 1; if (x & 64u) x ^= 0x43u; }
    for (int i = RS63_N; i < 2 * RS63_N + 2; i++) rs63_exp[i] = rs63_exp[i - RS63_N];
    rs63_log[0] = 0;
    /* generator g(x) = prod (x - alpha^(FCR + i)), i < 51; rs63_gen[k] = coefficient of x^k */
    for (int i = 0; i <= RS63_NR; i++) rs63_gen[i] = 0;
    rs63_gen[0] = 1;
    for (int i = 0; i < RS63_NR; i++) {
        uint8_t r = rs63_exp[(RS63_FCR + i) % RS63_N];
        for (int k = i + 1; k > 0; k--) {
            uint8_t m = rs63_gen[k] && r ? rs63_exp[rs63_log[rs63_gen[k]] + rs63_log[r]] : 0;
            rs63_gen[k] = (uint8_t)(rs63_gen[k - 1] ^ m);
        }
        rs63_gen[0] = rs63_gen[0] && r ? rs63_exp[rs63_log[rs63_gen[0]] + rs63_log[r]] : 0;
    }
    rs63_ready = 1;
}
static inline uint8_t rs63_mul(uint8_t a, uint8_t b) { return a && b ? rs63_exp[rs63_log[a] + rs63_log[b]] : 0; }
static inline uint8_t rs63_inv(uint8_t a) { return rs63_exp[RS63_N - rs63_log[a]]; }   /* a != 0              */
static inline uint8_t rs63_pow(int e) { e %= RS63_N; if (e < 0) e += RS63_N; return rs63_exp[e]; }

/* d[12] message symbols -> c[63] codeword (c[k] = coefficient of x^k; c[51 + i] = d[i]) */
static void rs63_encode(const uint8_t d[RS63_K], uint8_t c[RS63_N])
{
    rs63_init();
    uint8_t r[RS63_NR];
    for (int i = 0; i < RS63_NR; i++) r[i] = 0;
    for (int i = RS63_K - 1; i >= 0; i--) {                     /* long division of x^51 d(x) by g(x), top first   */
        uint8_t f = (uint8_t)(d[i] ^ r[RS63_NR - 1]);
        for (int k = RS63_NR - 1; k > 0; k--) r[k] = (uint8_t)(r[k - 1] ^ rs63_mul(f, rs63_gen[k]));
        r[0] = rs63_mul(f, rs63_gen[0]);
    }
    for (int i = 0; i < RS63_NR; i++) c[i] = r[i];
    for (int i = 0; i < RS63_K; i++) c[RS63_NR + i] = d[i] & 63u;
}

/* syndromes S[j] = r(alpha^(FCR + j)); returns 1 if any is non-zero */
static int rs63_syn(const uint8_t r[RS63_N], uint8_t S[RS63_NR])
{
    rs63_init();
    int nz = 0;
    for (int j = 0; j < RS63_NR; j++) {
        uint8_t a = 0; int e = RS63_FCR + j;
        for (int k = RS63_N - 1; k >= 0; k--) a = (uint8_t)(rs63_mul(a, rs63_pow(e)) ^ r[k]);
        S[j] = a; nz |= a;
    }
    return nz != 0;
}

/* errors-and-erasures decoding of r with syndromes S (rs63_syn of r) and ne erased positions er[] (distinct).
 * On success writes the corrected word to c and returns the number of symbols changed; -1 if not decodable. */
static int rs63_decode_ee(const uint8_t r[RS63_N], const uint8_t S[RS63_NR], const uint8_t *er, int ne, uint8_t c[RS63_N])
{
    uint8_t lam[RS63_NR + 2], B[RS63_NR + 2], T[RS63_NR + 2];
    if (ne > RS63_NR) return -1;
    for (int i = 0; i < RS63_NR + 2; i++) { lam[i] = 0; B[i] = 0; }
    lam[0] = 1;
    for (int k = 0; k < ne; k++) {                              /* erasure locator: prod (1 - X_k x)              */
        uint8_t X = rs63_pow(er[k]);
        for (int i = k + 1; i > 0; i--) lam[i] = (uint8_t)(lam[i] ^ rs63_mul(X, lam[i - 1]));
    }
    for (int i = 0; i <= ne; i++) B[i] = lam[i];
    int L = ne;
    for (int r1 = ne + 1; r1 <= RS63_NR; r1++) {                /* Berlekamp-Massey from the erasure locator      */
        uint8_t dis = 0;
        for (int i = 0; i < r1 && i <= RS63_NR; i++) if (lam[i] && r1 - 1 - i >= 0) dis ^= rs63_mul(lam[i], S[r1 - 1 - i]);
        for (int i = RS63_NR + 1; i > 0; i--) B[i] = B[i - 1];   /* B <- x B                                       */
        B[0] = 0;
        if (dis) {
            for (int i = 0; i < RS63_NR + 2; i++) T[i] = (uint8_t)(lam[i] ^ rs63_mul(dis, B[i]));
            if (2 * L <= r1 + ne - 1) {
                L = r1 + ne - L;
                uint8_t di = rs63_inv(dis);
                for (int i = 0; i < RS63_NR + 2; i++) B[i] = rs63_mul(lam[i], di);
            }
            for (int i = 0; i < RS63_NR + 2; i++) lam[i] = T[i];
        }
    }
    int deg = 0; for (int i = 0; i < RS63_NR + 2; i++) if (lam[i]) deg = i;
    if (deg == 0) { for (int k = 0; k < RS63_N; k++) c[k] = r[k]; return 0; }   /* no errors: S was zero          */
    if (deg > RS63_NR) return -1;
    /* Omega = S * lam mod x^51 */
    uint8_t om[RS63_NR];
    for (int i = 0; i < RS63_NR; i++) { uint8_t a = 0; for (int j = 0; j <= i && j <= deg; j++) a ^= rs63_mul(lam[j], S[i - j]); om[i] = a; }
    int nroot = 0; uint8_t loc[RS63_NR + 1];
    for (int k = 0; k < RS63_N && nroot <= deg; k++) {          /* Chien: lam(alpha^-k) == 0 -> error at k        */
        uint8_t a = 0;
        for (int i = 0; i <= deg; i++) if (lam[i]) a ^= rs63_exp[(rs63_log[lam[i]] + (RS63_N - k) * i) % RS63_N];
        if (!a) { if (nroot == RS63_NR + 1) return -1; loc[nroot++] = (uint8_t)k; }
    }
    if (nroot != deg) return -1;
    for (int k = 0; k < RS63_N; k++) c[k] = r[k];
    int nchg = 0;
    for (int n = 0; n < nroot; n++) {                           /* Forney: e = X^(1 - FCR) om(X^-1) / lam'(X^-1)  */
        int k = loc[n]; int xi = (RS63_N - k) % RS63_N;         /* log of X^-1                                     */
        uint8_t num = 0, den = 0;
        for (int i = 0; i < RS63_NR; i++) if (om[i]) num ^= rs63_exp[(rs63_log[om[i]] + xi * i) % RS63_N];
        for (int i = 1; i <= deg; i += 2) if (lam[i]) den ^= rs63_exp[(rs63_log[lam[i]] + xi * (i - 1)) % RS63_N];
        if (!den) return -1;
        uint8_t e = rs63_mul(num, rs63_inv(den));
        e = rs63_mul(e, rs63_pow(k * (1 - RS63_FCR)));
        if (e) { c[k] ^= e; nchg++; }
    }
    { uint8_t S2[RS63_NR]; if (rs63_syn(c, S2)) return -1; }   /* belt and braces: a codeword                   */
    return nchg;
}

/* ---------------------------------------------------------------- soft decision: stochastic erasures */
/* The caller gives per symbol (codeword order) the hard decision, its reliability rank and a score function over
 * the 64 values (sc[k * 64 + v], e.g. normalised tone energy). The search returns the best codeword by soft score
 * sum_k sc[k][c_k] found within ntrial trials (0 = none) and its score. */
#ifndef RS63_MLO
#define RS63_MLO   20u                   /* erasure depth range (rank where the erasure probability is one half)     */
#define RS63_MSPAN 29u
#define RS63_EDGE  12                    /* ranks over which it falls from ~1 to ~0                                 */
#endif
struct rs63_soft {
    const uint8_t *hard;                 /* [63]                                                                     */
    const float *sc;                     /* [63 * 64]                                                                */
    const uint8_t *rank;                 /* [63] positions, least reliable first                                    */
    uint32_t seed;
    int ntrial;
    int (*poll)(void *); void *poll_arg; /* every 256 trials: 1 = stop                                              */
    /* out */
    uint8_t best[RS63_N]; float bscore; int bnhard, trials, found;
    float hscore;                        /* the hard decisions' score (upper bound of any codeword's)               */
};
static inline uint32_t rs63__rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static float rs63__score(const struct rs63_soft *P, const uint8_t c[RS63_N], int *nh)
{
    float s = 0; int n = 0;
    for (int k = 0; k < RS63_N; k++) { s += P->sc[k * 64 + c[k]]; n += c[k] != P->hard[k]; }
    *nh = n; return s;
}
/* all 63 symbols alike: a codeword (alpha^0 is no root), but what a steady carrier or another signal's sync tone inside the
 * data tones looks like; a real message has twelve equal symbols once in 2^66 */
#ifndef JT_JT9
static int rs63__flat(const uint8_t c[RS63_N]) { for (int k = 1; k < RS63_N; k++) if (c[k] != c[0]) return 0; return 1; }
#else
#define rs63__flat(c) 0                  /* JT9.APP: not used */
#endif
/* stop early once a codeword scores at least stop_frac of the hard decisions' score */
static int rs63_soft_decode(struct rs63_soft *P, float stop_frac)
{
    uint8_t S[RS63_NR], c[RS63_N], er[RS63_NR];
    P->found = 0; P->bscore = -1e30f; P->bnhard = 99; P->trials = 0;
    { float h = 0; for (int k = 0; k < RS63_N; k++) h += P->sc[k * 64 + P->hard[k]]; P->hscore = h; }
    if (!rs63_syn(P->hard, S) && !rs63__flat(P->hard)) {         /* the hard decisions are a codeword            */
        for (int k = 0; k < RS63_N; k++) P->best[k] = P->hard[k];
        P->bscore = P->hscore; P->bnhard = 0; P->found = 1; P->trials = 1; return 1;
    }
    for (int t = 0; t < P->ntrial; t++) {
        int ne = 0;
        if (t) {
            /* erasure weights by rank: the least reliable third almost always, the middle often, the best rarely;
             * the per-trial depth m (where the probability falls to one half) wanders over 20..48 */
            uint32_t m = RS63_MLO + rs63__rnd(&P->seed) % RS63_MSPAN;
            for (int i = 0; i < RS63_N && ne < RS63_NR - 1; i++) {
                uint32_t u = rs63__rnd(&P->seed) & 1023u, th;
                int d = (int)m - i;                             /* > 0 inside the depth                           */
                th = d >= RS63_EDGE ? 1000u : d <= -RS63_EDGE ? 24u : (uint32_t)(512 + d * 488 / RS63_EDGE);
                if (u < th) er[ne++] = P->rank[i];
            }
        }
        P->trials = t + 1;
        int r = rs63_decode_ee(P->hard, S, er, ne, c);
        if (r >= 0 && !rs63__flat(c)) {
            int nh; float s = rs63__score(P, c, &nh);
            if (s > P->bscore) { P->bscore = s; P->bnhard = nh; for (int k = 0; k < RS63_N; k++) P->best[k] = c[k]; P->found = 1; }
            if (P->bscore >= stop_frac * P->hscore) break;
        }
        if ((t & 255) == 255 && P->poll && P->poll(P->poll_arg)) break;
    }
    return P->found;
}
#endif
