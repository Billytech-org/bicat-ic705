/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: repeat-accumulate codes, Jin, Khandekar & McEliece, "Irregular repeat-accumulate codes", Turbo
 * Codes Symposium 2000 (parity p_j = p_(j-1) + data bits of check j: H = [Hd | dual diagonal]); belief propagation /
 * min-sum decoding, Gallager 1963, MacKay "Information Theory, Inference, and Learning Algorithms" ch. 47,
 * Richardson & Urbanke "Modern Coding Theory" (normalised min-sum, the layered / serial check schedule).
 * Measured, not read (tests/golden/freedv700/structure/ldpc_700D.json, ldpc_700E.json; spec journal S4): the two
 * codes of FreeDV 700D (224,112) and 700E (112,56): systematic (data, then parity), each check = three data bits
 * plus parity bits j and j-1; the three data bits of every check (tables below, from "accumulator_form.rows").
 *
 * LDPC encoder and decoder for the two repeat-accumulate codes. Header-only, freestanding: no libc, no malloc, float.
 *   ldpc_ra_encode(&LDPC_700D, data, cw)           data[k] bits (0/1) -> cw[2k] = data, parity
 *   n = ldpc_ra_decode(&LDPC_700D, &dec, llr, maxit, cw)   llr[2k] (> 0: bit 0) -> cw[2k]; n = unsatisfied checks
 *       dec.iters = iterations used (stops early when every check holds)
 */
#ifndef OWN_LDPC_RA_H
#define OWN_LDPC_RA_H
#include <stdint.h>
#include "own_c2dsp.h"

#define LDPC_RA_KMAX 112
#ifndef LDPC_RA_ALPHA
#define LDPC_RA_ALPHA 0.95f              /* normalised min-sum scale (fitted on the golden set)                                          */
#endif

struct ldpc_ra { int k; const uint8_t (*rows)[3]; };

static const uint8_t ldpc_rows_700d[112][3] = {
    {21,58,76}, {17,20,32}, {14,64,84}, {62,71,104}, {15,33,105}, {12,36,74}, {0,25,55}, {1,54,70}, {28,46,78},
    {24,47,58}, {27,33,51}, {3,4,104}, {35,43,78}, {9,46,89}, {37,67,92}, {6,95,99}, {59,81,87}, {22,110,111},
    {10,60,85}, {37,73,79}, {27,29,64}, {0,16,41}, {11,54,105}, {30,97,99}, {56,80,92}, {44,65,93}, {56,88,98},
    {29,34,96}, {22,73,92}, {58,81,100}, {66,90,110}, {13,50,98}, {15,54,82}, {3,50,52}, {13,29,84}, {61,88,94},
    {14,60,107}, {49,74,106}, {6,39,40}, {69,70,108}, {63,72,83}, {5,10,77}, {41,55,103}, {47,53,100}, {8,18,68},
    {30,46,109}, {18,93,97}, {39,68,102}, {48,63,79}, {1,19,82}, {24,63,76}, {2,11,70}, {40,53,75}, {48,76,77},
    {35,41,86}, {8,87,101}, {28,35,103}, {38,51,94}, {30,89,95}, {4,62,82}, {16,69,86}, {0,26,49}, {28,31,109},
    {24,72,102}, {10,90,111}, {20,31,44}, {17,55,57}, {1,45,69}, {7,8,93}, {21,77,90}, {38,50,88}, {14,67,80},
    {7,87,100}, {21,66,81}, {12,19,62}, {2,42,71}, {18,39,99}, {3,13,96}, {20,65,75}, {61,85,111}, {33,38,52},
    {42,96,104}, {5,37,48}, {23,26,74}, {16,49,108}, {59,83,101}, {7,53,65}, {73,91,110}, {5,60,67}, {43,45,86},
    {59,66,91}, {9,23,78}, {32,57,95}, {11,34,42}, {25,57,89}, {23,36,43}, {44,97,109}, {80,84,98}, {68,72,101},
    {79,83,91}, {40,47,102}, {27,34,105}, {22,56,61}, {4,15,52}, {9,25,26}, {19,36,45}, {51,64,107}, {17,31,103},
    {12,71,106}, {85,94,107}, {2,106,108}, {6,32,75}
};
static const uint8_t ldpc_rows_700e[56][3] = {
    {3,13,40}, {32,45,54}, {21,38,46}, {1,26,43}, {6,42,55}, {11,21,45}, {14,18,19}, {40,44,54}, {5,15,20}, {1,22,39},
    {7,30,36}, {3,51,52}, {0,2,12}, {6,7,31}, {19,50,51}, {9,12,21}, {1,30,31}, {0,10,23}, {27,30,43}, {6,35,41},
    {2,10,48}, {24,27,37}, {17,29,47}, {18,20,23}, {16,37,55}, {14,25,47}, {7,41,49}, {12,28,38}, {8,22,25},
    {11,32,49}, {38,44,53}, {5,18,25}, {16,27,36}, {31,39,55}, {2,9,13}, {5,22,26}, {9,40,45}, {17,24,43}, {3,28,44},
    {33,35,42}, {0,28,52}, {13,48,51}, {8,37,39}, {4,10,20}, {14,29,50}, {11,41,46}, {4,15,29}, {34,36,49}, {4,48,50},
    {16,34,42}, {15,17,26}, {35,46,53}, {19,23,52}, {8,24,47}, {33,53,54}, {32,33,34}
};
static const struct ldpc_ra LDPC_700D = { 112, ldpc_rows_700d };
static const struct ldpc_ra LDPC_700E = { 56, ldpc_rows_700e };

static void ldpc_ra_encode(const struct ldpc_ra *c, const uint8_t *data, uint8_t *cw)
{
    uint8_t p = 0;
    for (int i = 0; i < c->k; i++) cw[i] = data[i] & 1;
    for (int j = 0; j < c->k; j++) {
        p ^= (uint8_t)((data[c->rows[j][0]] ^ data[c->rows[j][1]] ^ data[c->rows[j][2]]) & 1);
        cw[c->k + j] = p;
    }
}

/* the variables of check j: three data bits, parity j, parity j-1 (not for j = 0) */
static inline int ldpc__vars(const struct ldpc_ra *c, int j, int *v)
{
    v[0] = c->rows[j][0]; v[1] = c->rows[j][1]; v[2] = c->rows[j][2]; v[3] = c->k + j;
    if (j == 0) return 4;
    v[4] = c->k + j - 1; return 5;
}

static int ldpc_ra_unsat(const struct ldpc_ra *c, const uint8_t *cw)
{
    int n = 0, v[5];
    for (int j = 0; j < c->k; j++) {
        int m = ldpc__vars(c, j, v), s = 0;
        for (int i = 0; i < m; i++) s ^= cw[v[i]];
        n += s;
    }
    return n;
}

#ifndef LDPC_RA_SP
#define LDPC_RA_SP 0                     /* 1: sum-product check update (needs LLRs on their true scale)         */
#endif
/* phi(x) = ln((e^x + 1) / (e^x - 1)), its own inverse (sum-product in the log domain) */
static inline float ldpc__phi(float x)
{
    if (x < 1e-6f) x = 1e-6f;
    if (x > 30.0f) return 1e-13f;
    float e = oc_exp(x); return oc_log((e + 1.0f) / (e - 1.0f));
}

struct ldpc_ra_dec { float L[2 * LDPC_RA_KMAX]; float R[LDPC_RA_KMAX][5]; int iters; };

/* layered normalised min-sum: checks in order, each updates its variables' totals at once */
static int ldpc_ra_decode(const struct ldpc_ra *c, struct ldpc_ra_dec *d, const float *llr, int maxit, uint8_t *cw)
{
    int n = 2 * c->k, v[5], bad = c->k;
    for (int i = 0; i < n; i++) d->L[i] = llr[i];
    for (int j = 0; j < c->k; j++) for (int i = 0; i < 5; i++) d->R[j][i] = 0;
    d->iters = 0;
    for (int i = 0; i < n; i++) cw[i] = d->L[i] < 0;
    if ((bad = ldpc_ra_unsat(c, cw)) == 0) return 0;
    for (int it = 0; it < maxit; it++) {
        for (int j = 0; j < c->k; j++) {
            int m = ldpc__vars(c, j, v);
            float q[5], m1 = 1e30f, m2 = 1e30f; int i1 = 0, neg = 0;
            for (int i = 0; i < m; i++) {
                q[i] = d->L[v[i]] - d->R[j][i];
                float a = q[i] < 0 ? -q[i] : q[i];
                if (q[i] < 0) neg ^= 1;
                if (a < m1) { m2 = m1; m1 = a; i1 = i; } else if (a < m2) m2 = a;
            }
#if LDPC_RA_SP
            float ph[5], sp = 0;
            for (int i = 0; i < m; i++) { ph[i] = ldpc__phi(q[i] < 0 ? -q[i] : q[i]); sp += ph[i]; }
            (void)i1; (void)m2;
#endif
            for (int i = 0; i < m; i++) {
#if LDPC_RA_SP
                float mag = ldpc__phi(sp - ph[i]);
#else
                float mag = LDPC_RA_ALPHA * (i == i1 ? m2 : m1);
#endif
                int s = neg ^ (q[i] < 0);
                d->R[j][i] = s ? -mag : mag;
                d->L[v[i]] = q[i] + d->R[j][i];
            }
        }
        d->iters = it + 1;
        for (int i = 0; i < n; i++) cw[i] = d->L[i] < 0;
        if ((bad = ldpc_ra_unsat(c, cw)) == 0) break;
    }
    return bad;
}
#endif
