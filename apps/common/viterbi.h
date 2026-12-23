/* Rate-1/2 convolutional code: encoder + soft-decision Viterbi decoder, K <= 7 (64 states), house style (no libc, no
 * malloc, fixed arrays). Register convention as the amateur-radio modems use it (fldigi's encoder / viterbi, checked
 * against its source): reg = (reg << 1) | bit, the newest bit lowest; output bit 0 = parity(reg & poly1), bit 1 =
 * parity(reg & poly2). QPSK31: K = 5, polys 0x17 / 0x19. THOR / MFSK use K = 7, 0x6d / 0x4f.
 *   struct vit V; vit_init(&V, 5, 0x17, 0x19, 40);
 *   int b = vit_step(&V, s0, s1);   soft symbols -1..+1 (+ = 1) for output bits 0 and 1; returns the decoded bit
 *                                   from depth symbols ago, or -1 while the trace is still filling
 *   enc: vit_enc_init(&E, 5, 0x17, 0x19); int sym = vit_enc(&E, bit);   (2 bits: b0 poly1, b1 poly2)
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_VITERBI_H
#define APP_VITERBI_H
#include <stdint.h>
#ifndef VIT_MAXS
#define VIT_MAXS  64                      /* states (K = 7); a K = 5 user may define 16 first                   */
#endif
#ifndef VIT_MAXD
#define VIT_MAXD  64                      /* traceback depth                                                    */
#endif
struct vit {
    int k, ns, depth, n, ptr;
    float gain;                           /* last step's best-path gain / (|s0| + |s1|): ~1 clean code, lower for noise */
    uint8_t out[2 * VIT_MAXS];            /* output bits for each K-bit register value                          */
    float m[VIT_MAXS];
    uint8_t hist[VIT_MAXD][VIT_MAXS];     /* previous state for each state, per symbol (ring)                   */
};
struct vit_enc { int k; uint32_t reg; uint8_t out[2 * VIT_MAXS]; };
static int vit__par(uint32_t v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return (int)(v & 1u); }
static void vit__table(uint8_t *out, int k, int p1, int p2)
{
    for (int i = 0; i < (1 << k); i++) out[i] = (uint8_t)(vit__par((uint32_t)(i & p1)) | vit__par((uint32_t)(i & p2)) << 1);
}
static void vit_enc_init(struct vit_enc *e, int k, int p1, int p2) { e->k = k; e->reg = 0; vit__table(e->out, k, p1, p2); }
static int vit_enc(struct vit_enc *e, int bit) { e->reg = (e->reg << 1) | (uint32_t)(bit != 0); return e->out[e->reg & ((1u << e->k) - 1u)]; }

static void vit_init(struct vit *v, int k, int p1, int p2, int depth)
{
    v->k = k; v->ns = 1 << (k - 1); v->depth = depth > VIT_MAXD ? VIT_MAXD : depth; v->n = 0; v->ptr = 0;
    vit__table(v->out, k, p1, p2);
    for (int i = 0; i < VIT_MAXS; i++) v->m[i] = 0;
}
static int vit_step(struct vit *v, float s0, float s1)
{
    float met[4] = { -s0 - s1, s0 - s1, -s0 + s1, s0 + s1 };   /* correlation with output pattern 0..3      */
    float nm[VIT_MAXS]; uint8_t *h = v->hist[v->ptr];
    int ns = v->ns; float best = -1e30f; int bs = 0;
    for (int n = 0; n < ns; n++) {
        int r0 = n, r1 = n + ns;                                 /* K-bit registers ending in state n          */
        int p0 = r0 >> 1, p1 = r1 >> 1;
        float m0 = v->m[p0] + met[v->out[r0]], m1 = v->m[p1] + met[v->out[r1]];
        if (m0 >= m1) { nm[n] = m0; h[n] = (uint8_t)p0; } else { nm[n] = m1; h[n] = (uint8_t)p1; }
        if (nm[n] > best) { best = nm[n]; bs = n; }
    }
    for (int n = 0; n < ns; n++) v->m[n] = nm[n] - best;        /* keep the metrics small                     */
    {   float a = (s0 < 0 ? -s0 : s0) + (s1 < 0 ? -s1 : s1); v->gain = a > 1e-9f ? best / a : 0.f; }   /* best: gain over 0 */
    int p = v->ptr; v->ptr = (v->ptr + 1) % v->depth;
    if (++v->n < v->depth) return -1;
    int s = bs;                                                  /* trace back depth - 1 steps from the best  */
    for (int i = 0; i < v->depth - 1; i++) { s = v->hist[p][s]; p = p ? p - 1 : v->depth - 1; }
    return s & 1;                                                /* the input bit that entered that state     */
}
#endif
