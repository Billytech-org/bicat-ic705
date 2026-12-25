/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: textbook argument reduction (Cody and Waite, "Software Manual for the Elementary Functions",
 * Prentice-Hall 1980: x = k * c + r with c split into parts whose products with k are exact), Taylor series evaluated
 * by Horner's rule on the reduced ranges, atan by the half-angle identity atan(x) = 2 atan(x / (1 + sqrt(1 + x^2))),
 * log by atanh: log(m) = 2 atanh((m - 1) / (m + 1)). IEEE 754 binary64 layout for the exponent tricks.
 *
 * Double-precision math for apps (no libm): SGP4 (sgp4.h) needs about 1e-16 relative accuracy, more than the float
 * routines of ftx_math.h give. sqrt is the VFP instruction (__builtin_sqrt with -fno-math-errno).
 *   dm_sin dm_cos dm_sincos dm_atan dm_atan2 dm_asin dm_acos dm_exp dm_log dm_pow dm_floor dm_fmod dm_fabs dm_sqrt
 * Accuracy (host test apps/sat/test/t_dmath.c against the C library): about 2 ulp for |x| < 1e5 (sin, cos, fmod),
 * 1-3 ulp elsewhere. Arguments past 1e5 radians lose accuracy (SGP4 reduces its angles first). Header-only. */
#ifndef APP_DMATH_H
#define APP_DMATH_H
#include <stdint.h>

#define DM_PI     3.14159265358979323846
#define DM_TWOPI  6.28318530717958647692
#define DM_PIO2   1.57079632679489661923

static inline double dm_fabs(double x) { return x < 0 ? -x : x; }
static inline double dm_sqrt(double x) { return x > 0 ? __builtin_sqrt(x) : 0.0; }
static inline uint64_t dm__bits(double x) { union { double d; uint64_t u; } v; v.d = x; return v.u; }
static inline double dm__dbl(uint64_t u) { union { double d; uint64_t u; } v; v.u = u; return v.d; }

/* floor for any finite x: values of 2^52 and more are integers already */
static inline double dm_floor(double x)
{
    if (!(dm_fabs(x) < 4503599627370496.0)) return x;
    double t = (double)(int64_t)x;                       /* truncates toward zero                                    */
    return t > x ? t - 1.0 : t;
}
static inline double dm_trunc(double x) { return dm_fabs(x) < 4503599627370496.0 ? (double)(int64_t)x : x; }

/* C's fmod(x, y) for y = 2 pi (the only modulus SGP4 uses), x - trunc(x / 2pi) * 2pi with the product kept exact:
 * 2 pi split into a 33-bit head and the rest, so k * head is exact for |k| < 2^20 (|x| < 6.5e6). */
static inline double dm_fmod2pi(double x)
{
    const double hi = dm__dbl(dm__bits(DM_TWOPI) & ~0xfffffull), lo = DM_TWOPI - hi;   /* 33-bit head, exact rest  */
    double k = dm_trunc(x / DM_TWOPI);
    double r = (x - k * hi) - k * lo;
    if (x >= 0 && r < 0) r += DM_TWOPI;                   /* the quotient was rounded up by one                       */
    if (x < 0 && r > 0) r -= DM_TWOPI;
    if (x >= 0 && r >= DM_TWOPI) r -= DM_TWOPI;
    if (x < 0 && r <= -DM_TWOPI) r += DM_TWOPI;
    return r;
}
/* general fmod (any y != 0): x - trunc(x / y) * y; exact while x / y < 2^20 and y has at most 33 significant bits,
 * else a few ulp of x */
static inline double dm_fmod(double x, double y)
{
    if (y == DM_TWOPI) return dm_fmod2pi(x);
    double k = dm_trunc(x / y), r = x - k * y;
    if (y > 0) { if (x >= 0 && r < 0) r += y; if (x < 0 && r > 0) r -= y; }
    return r;
}

/* sin / cos on |r| <= pi / 4 (Taylor to x^19 / x^18: truncation below 1e-19) */
static inline double dm__sin_k(double r)
{
    double z = r * r;
    return r + r * z * (-1.0 / 6 + z * (1.0 / 120 + z * (-1.0 / 5040 + z * (1.0 / 362880 + z * (-1.0 / 39916800 +
           z * (1.0 / 6227020800.0 + z * (-1.0 / 1307674368000.0 + z * (1.0 / 355687428096000.0 + z * (-1.0 / 121645100408832000.0)))))))));
}
static inline double dm__cos_k(double r)
{
    double z = r * r;
    return 1.0 + z * (-0.5 + z * (1.0 / 24 + z * (-1.0 / 720 + z * (1.0 / 40320 + z * (-1.0 / 3628800 + z * (1.0 / 479001600.0 +
           z * (-1.0 / 87178291200.0 + z * (1.0 / 20922789888000.0 + z * (-1.0 / 6402373705728000.0)))))))));
}
/* x = k pi/2 + r, pi/2 in three parts of 33 bits each (k * part exact for |k| < 2^20) */
static inline double dm__rem_pio2(double x, int *q)
{
    static const double p1 = 1.57079632673412561417e+00, p2 = 6.07710050630396597660e-11, p3 = 2.02226624871116645580e-21,
                        p3t = 8.47842766036889956997e-32;
    double k = dm_floor(x * 0.63661977236758134308 + 0.5);
    *q = (int)((int64_t)k & 3);
    return ((x - k * p1) - k * p2) - k * p3 - k * p3t;
}
static inline void dm_sincos(double x, double *s, double *c)
{
    int q; double r = dm__rem_pio2(x, &q), sr = dm__sin_k(r), cr = dm__cos_k(r);
    switch (q) {
    case 0: *s = sr; *c = cr; break;
    case 1: *s = cr; *c = -sr; break;
    case 2: *s = -sr; *c = -cr; break;
    default: *s = -cr; *c = sr; break;
    }
}
static inline double dm_sin(double x) { double s, c; dm_sincos(x, &s, &c); return s; }
static inline double dm_cos(double x) { double s, c; dm_sincos(x, &s, &c); return c; }

/* atan: |x| > 1 -> pi/2 - atan(1/x); two half-angle steps bring |x| <= 1 to |t| <= 0.199 -> 0.0985; series to t^27 */
static inline double dm_atan(double x)
{
    int neg = x < 0; if (neg) x = -x;
    int inv = x > 1.0; if (inv) x = 1.0 / x;
    double t = x / (1.0 + __builtin_sqrt(1.0 + x * x));
    t = t / (1.0 + __builtin_sqrt(1.0 + t * t));
    double z = t * t, s = 0;
    for (int k = 27; k >= 3; k -= 2) s = (((k >> 1) & 1) ? -1.0 : 1.0) / k + z * s;   /* -1/3 + z (1/5 - z ...) */
    double a = 4.0 * (t + t * z * s);
    if (inv) a = DM_PIO2 - a;
    return neg ? -a : a;
}
static inline double dm_atan2(double y, double x)
{
    if (x == 0) return y > 0 ? DM_PIO2 : y < 0 ? -DM_PIO2 : 0.0;
    double a = dm_atan(y / x);
    if (x < 0) a += (y >= 0 ? DM_PI : -DM_PI);
    return a;
}
static inline double dm_asin(double x) { if (x >= 1) return DM_PIO2; if (x <= -1) return -DM_PIO2; return dm_atan2(x, __builtin_sqrt((1 - x) * (1 + x))); }
static inline double dm_acos(double x) { if (x >= 1) return 0; if (x <= -1) return DM_PI; return dm_atan2(__builtin_sqrt((1 - x) * (1 + x)), x); }

/* exp: x = k ln2 + r (ln2 in two parts), |r| <= 0.347, Taylor to r^14; 2^k from the exponent bits */
static inline double dm_exp(double x)
{
    if (x > 709.0) return dm__dbl(0x7ff0000000000000ull);
    if (x < -745.0) return 0.0;
    static const double ln2_hi = 6.93147180369123816490e-01, ln2_lo = 1.90821492927058770002e-10;
    double k = dm_floor(x * 1.44269504088896340736 + 0.5);
    double r = (x - k * ln2_hi) - k * ln2_lo;
    double p = 1.0 / 87178291200.0;                                       /* 1/14!                                 */
    static const double F[14] = { 1.0 / 6227020800.0, 1.0 / 479001600.0, 1.0 / 39916800.0, 1.0 / 3628800.0, 1.0 / 362880.0,
                                  1.0 / 40320.0, 1.0 / 5040.0, 1.0 / 720.0, 1.0 / 120.0, 1.0 / 24.0, 1.0 / 6.0, 0.5, 1.0, 1.0 };
    for (int i = 0; i < 14; i++) p = F[i] + r * p;
    int ki = (int)k;
    if (ki < -1021) { p *= dm__dbl((uint64_t)(ki + 1021 + 1023) << 52); return p * dm__dbl((uint64_t)(1023 - 1021) << 52); }
    if (ki > 1023) { p *= dm__dbl((uint64_t)(1023 + 1023) << 52); ki -= 1023; }
    return p * dm__dbl((uint64_t)(ki + 1023) << 52);
}
/* log: x = 2^e m, m in [sqrt(1/2), sqrt(2)); log m = 2 atanh(s), s = (m - 1) / (m + 1), |s| <= 0.1716, to s^25 */
static inline double dm_log(double x)
{
    if (!(x > 0)) return x == 0 ? -dm__dbl(0x7ff0000000000000ull) : dm__dbl(0x7ff8000000000000ull);
    uint64_t b = dm__bits(x); int e = (int)((b >> 52) & 0x7ff);
    if (e == 0) { x *= 4503599627370496.0; b = dm__bits(x); e = (int)((b >> 52) & 0x7ff) - 52; }   /* subnormal          */
    e -= 1023;
    double m = dm__dbl((b & 0x000fffffffffffffull) | 0x3ff0000000000000ull);
    if (m > 1.41421356237309504880) { m *= 0.5; e++; }
    double s = (m - 1.0) / (m + 1.0), z = s * s, p = 0;
    for (int k = 25; k >= 3; k -= 2) p = 1.0 / k + z * p;
    static const double ln2_hi = 6.93147180369123816490e-01, ln2_lo = 1.90821492927058770002e-10;
    return e * ln2_hi + (2.0 * (s + s * z * p) + e * ln2_lo);
}
/* x^y for x > 0 (SGP4: 2/3, 1.5, 3.5, 4); 0 for x <= 0 */
static inline double dm_pow(double x, double y) { return x > 0 ? dm_exp(y * dm_log(x)) : 0.0; }

#endif /* APP_DMATH_H */
