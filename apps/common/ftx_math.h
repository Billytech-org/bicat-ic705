/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: textbook range reduction + minimax-style polynomials (exp via 2^k * e^r; log via the exponent and
 * the series of atanh; sin/cos on [-pi/4, pi/4] Taylor-Horner); erf after Abramowitz & Stegun, Handbook of
 * Mathematical Functions, 7.1.26.
 * Small float math for the FT8 / FT4 core (no libm). Accuracy about 1e-6 relative (erf 1.5e-7 absolute). */
#ifndef FTX_MATH_H
#define FTX_MATH_H
#include <stdint.h>

#define FTX_PI 3.14159265358979f
#define FTX_2PI 6.28318530717959f

static inline float ftx_sqrtf(float x) { return x > 0.f ? __builtin_sqrtf(x) : 0.f; }
static inline float ftx_fabsf(float x) { return x < 0.f ? -x : x; }
static inline int ftx_lrintf(float x) { return (int)(x < 0.f ? x - 0.5f : x + 0.5f); }
static inline float ftx_floorf(float x) { int i = (int)x; return (float)(x < (float)i ? i - 1 : i); }

static inline float ftx_expf(float x)
{
    if (x > 88.f) x = 88.f;
    if (x < -87.f) return 0.f;
    float k = ftx_floorf(x * 1.44269504f + 0.5f);              /* x = k ln2 + r, |r| <= ln2/2                    */
    float r = x - k * 0.693145752f - k * 1.42860677e-6f;
    float p = 1.f + r * (1.f + r * (0.5f + r * (0.166666672f + r * (0.0416666679f + r * (0.00833333377f + r * 0.00138888892f)))));
    union { float f; int32_t i; } u; u.i = (int32_t)(k + 127.f) << 23;
    return p * u.f;
}
static inline float ftx_logf(float x)
{
    if (x <= 0.f) return -88.f;
    union { float f; int32_t i; } u; u.f = x;
    int e = ((u.i >> 23) & 0xff) - 127;
    u.i = (u.i & 0x007fffff) | 0x3f800000;                     /* m in [1, 2)                                     */
    float m = u.f;
    if (m > 1.41421356f) { m *= 0.5f; e++; }
    float s = (m - 1.f) / (m + 1.f), s2 = s * s;               /* ln m = 2 atanh(s)                               */
    float l = 2.f * s * (1.f + s2 * (0.333333343f + s2 * (0.2f + s2 * (0.142857149f + s2 * 0.111111112f))));
    return l + (float)e * 0.693147182f;
}
static inline float ftx_log10f(float x) { return ftx_logf(x) * 0.434294482f; }
/* sin and cos of 2 pi t (t in turns, any value) */
static inline void ftx_sincos_turn(float t, float *s, float *c)
{
    t -= ftx_floorf(t);                                        /* [0, 1)                                          */
    int q = (int)(t * 4.f); float r = (t - (float)q * 0.25f) * FTX_2PI;   /* r in [0, pi/2)                       */
    if (r > 0.785398163f) { r -= 1.57079633f; q++; }           /* |r| <= pi/4                                     */
    float r2 = r * r;
    float sn = r * (1.f - r2 * (0.166666667f - r2 * (0.00833333333f - r2 * 0.000198412698f)));
    float cs = 1.f - r2 * (0.5f - r2 * (0.0416666667f - r2 * (0.00138888889f - r2 * 0.0000248015873f)));
    switch (q & 3) {
    case 0: *s = sn; *c = cs; break;
    case 1: *s = cs; *c = -sn; break;
    case 2: *s = -sn; *c = -cs; break;
    default: *s = -cs; *c = sn; break;
    }
}
static inline float ftx_erff(float x)                          /* A&S 7.1.26                                      */
{
    float s = x < 0.f ? -1.f : 1.f; x = ftx_fabsf(x);
    float t = 1.f / (1.f + 0.3275911f * x);
    float y = 1.f - t * (0.254829592f + t * (-0.284496736f + t * (1.421413741f + t * (-1.453152027f + t * 1.061405429f)))) * ftx_expf(-x * x);
    return s * y;
}
#endif
