/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: WSJT-X 2.6.1 User Guide, section 17.2.7 "Q65" ((65,15) block code with six-bit symbols, the two
 * CRC-12 symbols punctured -> (63,13), 22 sync symbols as "tone 0", 85 channel symbols) and Table 7 ("QRA = Q-ary
 * Repeat Accumulate", 65-FSK); QEX July/August 2020 (Franke, Somerville, Taylor) for the 77-bit message. Repeat-
 * accumulate structure and its decoding: Divsalar, Jin, McEliece, "Coding theorems for 'turbo-like' codes", Allerton
 * 1998; weighted nonbinary RA codes and their turbo-principle decoding as surveyed in arXiv:1101.5966; GF(q) belief
 * propagation with the check nodes in the Fourier (Walsh-Hadamard) domain: Davey & MacKay, IEEE Comm. Letters 2(6),
 * 1998; Lin & Costello, Error Control Coding, 2nd ed., 2.4 (GF(2^m)); Bahl, Cocke, Jelinek, Raviv, IEEE Trans. IT-20
 * (1974) (forward-backward over the accumulator chain).
 * The code's constants were MEASURED from the golden TX vectors (tests/golden/q65/tx, 16 codewords), not copied from
 * any implementation: systematic first 13 symbols; GF(64) = x^6 + x + 1 (the only field in which the accumulator steps
 * are single weighted symbols); CRC-12 = reflected, polynomial 0xF01 (x^12 + x^11 + x^3 + x^2 + x + 1), zero start, over
 * the 13 symbols LSB first; the 50 accumulator steps (which symbol, which weight) solved symbol by symbol. See
 * docs/rewrite/q65.md and apps/q65/test/derive_code.py.
 *
 * Q65 codec. Header-only, no libc, no malloc, float.
 *   q65_init();                                   GF tables
 *   q65_encode(a77, sym63);                       77-bit payload (MSB first, 10 bytes) -> 63 channel symbols 0..63
 *   q65_tones(a77, tones85);                      -> 85 tones (0 = sync, data symbol s -> tone s + 1)
 *   q65_bp(&B, iters) -> 1 decoded (B.x[0..12])   B.lx / B.lp: the channel's probability vectors (see struct) */
#ifndef Q65_CODEC_H
#define Q65_CODEC_H
#include <stdint.h>

#define Q65_Q   64
#define Q65_NN  85                                  /* channel symbols                                              */
#define Q65_ND  63                                  /* data symbols on the air                                      */
#define Q65_K   15                                  /* information symbols (13 message + 2 CRC)                     */
#define Q65_KM  13                                  /* message symbols (77 bits + 1 zero)                           */
#define Q65_NP  50                                  /* accumulator (parity) symbols                                 */

/* positions of the 22 sync symbols (0-based), measured: tone 0 in every golden codeword */
static const uint8_t Q65_SYNC[22] = { 0, 8, 11, 12, 14, 21, 22, 25, 26, 32, 34, 37, 45, 49, 54, 59, 61, 65, 68, 73, 75, 84 };
/* accumulator step k: p_k = p_(k-1) + W[k] * x_(I[k]); x_13 = CRC bits 0..5, x_14 = CRC bits 6..11 */
static const uint8_t Q65_I[Q65_NP] = { 13, 1, 3, 4, 8, 12, 9, 14, 10, 5, 0, 7, 1, 11, 8, 9, 12, 6, 3, 10, 7, 5, 2, 13, 12, 4, 8,
                                       0, 1, 11, 2, 9, 14, 5, 6, 13, 7, 12, 11, 2, 9, 0, 10, 4, 7, 14, 8, 11, 3, 6 };
static const uint8_t Q65_W[Q65_NP] = { 1, 20, 1, 1, 10, 44, 1, 14, 31, 33, 56, 1, 21, 36, 33, 16, 8, 53, 34, 1, 53, 1, 60, 48, 1, 55,
                                       42, 57, 1, 1, 1, 33, 1, 32, 1, 49, 22, 37, 49, 61, 48, 1, 56, 54, 34, 15, 1, 20, 35, 52 };

static uint8_t q65_exp[128], q65_log[64];
static uint8_t q65_isdata[Q65_NN];                  /* 1 = data symbol position                                     */
static void q65_init(void)
{
    unsigned v = 1;
    for (int i = 0; i < 63; i++) { q65_exp[i] = (uint8_t)v; q65_log[v] = (uint8_t)i; v <<= 1; if (v & 64u) v ^= 0x43u; }
    for (int i = 63; i < 128; i++) q65_exp[i] = q65_exp[i - 63];
    q65_log[0] = 0;
    for (int i = 0; i < Q65_NN; i++) q65_isdata[i] = 1;
    for (int i = 0; i < 22; i++) q65_isdata[Q65_SYNC[i]] = 0;
}
static inline unsigned q65_mul(unsigned a, unsigned b) { return a && b ? q65_exp[q65_log[a] + q65_log[b]] : 0u; }
static inline unsigned q65_inv(unsigned a) { return q65_exp[(63 - q65_log[a]) % 63]; }

static unsigned q65_crc12(const uint8_t *x)         /* reflected CRC-12 (0xF01), 13 symbols, bits LSB first        */
{
    unsigned r = 0;
    for (int i = 0; i < Q65_KM; i++)
        for (int j = 0; j < 6; j++) { unsigned fb = (r ^ ((unsigned)x[i] >> j)) & 1u; r >>= 1; if (fb) r ^= 0xF01u; }
    return r;
}
/* 13 message symbols -> 63 channel symbols (13 message + 50 accumulator) */
static void q65_encode_sym(const uint8_t *x13, uint8_t *c63)
{
    uint8_t x[Q65_K]; unsigned crc = q65_crc12(x13), p = 0;
    for (int i = 0; i < Q65_KM; i++) { x[i] = x13[i]; c63[i] = x13[i]; }
    x[13] = (uint8_t)(crc & 63u); x[14] = (uint8_t)(crc >> 6);
    for (int k = 0; k < Q65_NP; k++) { p ^= q65_mul(Q65_W[k], x[Q65_I[k]]); c63[Q65_KM + k] = (uint8_t)p; }
}
static void q65_a77_to_sym(const uint8_t *a77, uint8_t *x13)   /* 77 bits MSB first + one 0 -> 13 symbols (MSB first) */
{
    for (int i = 0; i < Q65_KM; i++) {
        unsigned v = 0;
        for (int j = 0; j < 6; j++) { int b = i * 6 + j; v = v << 1 | (b < 77 ? (a77[b >> 3] >> (7 - (b & 7))) & 1u : 0u); }
        x13[i] = (uint8_t)v;
    }
}
static void q65_sym_to_a77(const uint8_t *x13, uint8_t *a77)
{
    for (int i = 0; i < 10; i++) a77[i] = 0;
    for (int b = 0; b < 77; b++) if ((x13[b / 6] >> (5 - b % 6)) & 1u) a77[b >> 3] |= (uint8_t)(0x80u >> (b & 7));
}
static void q65_tones(const uint8_t *a77, uint8_t *tones)
{
    uint8_t x[Q65_KM], c[Q65_ND]; int j = 0;
    q65_a77_to_sym(a77, x); q65_encode_sym(x, c);
    for (int i = 0; i < Q65_NN; i++) tones[i] = q65_isdata[i] ? (uint8_t)(c[j++] + 1u) : 0u;
}

/* ---------------------------------------------------------------- belief propagation (probability domain)
 * Variables: x_0..x_14 (x_13, x_14 punctured), p_0..p_49. Check k: p_k + p_(k-1) + W_k x_(I_k) = 0 (p_-1 = 0).
 * One iteration = a forward-backward pass over the accumulator chain (the check nodes as XOR convolutions, done with
 * the Walsh-Hadamard transform), then the messages back to the information symbols. */
struct q65_bp {
    float lx[Q65_KM][Q65_Q];                        /* channel: message symbols (probabilities, any scale)          */
    float lp[Q65_NP][Q65_Q];                        /* channel: accumulator symbols                                 */
    uint16_t a[Q65_NP][Q65_Q];                      /* forward state after step k (incl. the channel of p_k), bf16  */
    uint16_t r[Q65_NP][Q65_Q];                      /* check k -> x_(I_k), in the x domain, bf16                    */
    uint8_t x[Q65_K];                               /* decision                                                     */
    int iters;                                      /* iterations used                                              */
    int (*poll)(void);                              /* optional: 1 = give up (deadline)                             */
};

/* messages are kept as bfloat16 (the upper half of a float, rounded): 8 bits of mantissa is plenty for BP and halves
 * the largest arrays */
static inline float q65__h2f(uint16_t h) { union { uint32_t u; float f; } v; v.u = (uint32_t)h << 16; return v.f; }
static inline uint16_t q65__f2h(float f) { union { uint32_t u; float f; } v; v.f = f; return (uint16_t)((v.u + 0x7fffu + ((v.u >> 16) & 1u)) >> 16); }
static inline void q65__ld(const uint16_t *h, float *f) { for (int i = 0; i < 64; i++) f[i] = q65__h2f(h[i]); }
static inline void q65__st(const float *f, uint16_t *h) { for (int i = 0; i < 64; i++) h[i] = q65__f2h(f[i]); }
static void q65__wht(float *v)                      /* unnormalised Walsh-Hadamard transform, 64 points            */
{
    for (int h = 1; h < 64; h <<= 1)
        for (int i = 0; i < 64; i += h << 1)
            for (int j = i; j < i + h; j++) { float a = v[j], b = v[j + h]; v[j] = a + b; v[j + h] = a - b; }
}
static void q65__norm(float *v)
{
    float s = 0.f; for (int i = 0; i < 64; i++) { if (v[i] < 0.f) v[i] = 0.f; s += v[i]; }
    if (s < 1e-30f) { for (int i = 0; i < 64; i++) v[i] = 1.f / 64.f; return; }
    s = 1.f / s; for (int i = 0; i < 64; i++) v[i] *= s;
}
/* out = a (*) b, the convolution over (GF(2)^6, xor); out may alias neither input */
static void q65__xconv(const float *a, const float *b, float *out, float *ta)
{
    for (int i = 0; i < 64; i++) { ta[i] = a[i]; out[i] = b[i]; }
    q65__wht(ta); q65__wht(out);
    for (int i = 0; i < 64; i++) out[i] *= ta[i];
    q65__wht(out);
    q65__norm(out);
}
/* v(W u) = q(u): the message of x as seen by the check (symbol W u) */
static void q65__to_check(const float *q, unsigned w, float *v)
{
    v[0] = q[0];
    unsigned lw = q65_log[w];
    for (unsigned u = 1; u < 64; u++) v[q65_exp[q65_log[u] + lw]] = q[u];
}
static void q65__from_check(const float *v, unsigned w, float *q)
{
    q[0] = v[0];
    unsigned lw = q65_log[w];
    for (unsigned u = 1; u < 64; u++) q[u] = v[q65_exp[q65_log[u] + lw]];
}
static int q65__argmax(const float *v) { int b = 0; for (int i = 1; i < 64; i++) if (v[i] > v[b]) b = i; return b; }

/* x -> check message of edge k: channel of x times the other checks of x */
static void q65__var_msg(const struct q65_bp *B, int k, float *q)
{
    int i = Q65_I[k];
    for (int u = 0; u < 64; u++) q[u] = i < Q65_KM ? B->lx[i][u] : 1.f;
    for (int m = 0; m < Q65_NP; m++) if (m != k && Q65_I[m] == i) for (int u = 0; u < 64; u++) q[u] *= q65__h2f(B->r[m][u]);
    q65__norm(q);
}

static int q65_bp(struct q65_bp *B, int iters)
{
    float q[64], v[64], t[64], bb[64], bp[64], am[64], ac[64];
    uint8_t c[Q65_ND], ph[Q65_NP];
    const uint16_t uni = q65__f2h(1.f / 64.f);
    for (int k = 0; k < Q65_NP; k++) for (int u = 0; u < 64; u++) B->r[k][u] = uni;
    for (int i = 0; i < Q65_KM; i++) q65__norm(B->lx[i]);
    for (int k = 0; k < Q65_NP; k++) q65__norm(B->lp[k]);
    for (int it = 1; it <= iters; it++) {
        if (B->poll && B->poll()) { B->iters = it; return 0; }
        /* forward: a_k = (a_(k-1) (*) v_k) . channel(p_k) */
        for (int k = 0; k < Q65_NP; k++) {
            q65__var_msg(B, k, q); q65__to_check(q, Q65_W[k], v);
            if (k == 0) for (int s = 0; s < 64; s++) ac[s] = v[s];
            else q65__xconv(am, v, ac, t);
            for (int s = 0; s < 64; s++) ac[s] *= B->lp[k][s];
            q65__norm(ac); q65__st(ac, B->a[k]);
            for (int s = 0; s < 64; s++) am[s] = ac[s];
        }
        /* backward: bb = message from the right into p_k */
        for (int s = 0; s < 64; s++) bb[s] = 1.f;
        for (int k = Q65_NP - 1; k >= 0; k--) {
            float post[64];
            q65__ld(B->a[k], ac);
            for (int s = 0; s < 64; s++) { bp[s] = bb[s] * B->lp[k][s]; post[s] = ac[s] * bb[s]; }
            ph[k] = (uint8_t)q65__argmax(post);
            q65__norm(bp);
            /* check k -> x: (a_(k-1) (*) bp)(W u); a_(-1) = delta(0) */
            if (k == 0) for (int s = 0; s < 64; s++) v[s] = bp[s];
            else { q65__ld(B->a[k - 1], am); q65__xconv(am, bp, v, t); }
            q65__from_check(v, Q65_W[k], q); q65__st(q, B->r[k]);
            /* check k -> p_(k-1): bp (*) v_k */
            if (k > 0) { q65__var_msg(B, k, q); q65__to_check(q, Q65_W[k], v); q65__xconv(bp, v, bb, t); }
        }
        /* decisions */
        for (int i = 0; i < Q65_K; i++) {
            for (int u = 0; u < 64; u++) q[u] = i < Q65_KM ? B->lx[i][u] : 1.f;
            for (int m = 0; m < Q65_NP; m++) if (Q65_I[m] == i) { for (int u = 0; u < 64; u++) q[u] *= q65__h2f(B->r[m][u]); q65__norm(q); }
            B->x[i] = (uint8_t)q65__argmax(q);
        }
        q65_encode_sym(B->x, c);
        int ok = 1;
        unsigned crc = q65_crc12(B->x);
        if (B->x[13] != (crc & 63u) || B->x[14] != (crc >> 6)) ok = 0;
        for (int k = 0; ok && k < Q65_NP; k++) if (ph[k] != c[Q65_KM + k]) ok = 0;
        if (ok) { B->iters = it; return 1; }
    }
    B->iters = iters;
    return 0;
}
#endif
