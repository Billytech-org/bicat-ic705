/* NIXIE MAP: freestanding double-precision maths (no libc): floor, sqrt, sin, cos, tan, atan, atan2, asin, acos.
 * Textbook methods only: Cody-Waite style reduction by pi/2 and Taylor series on |x| <= pi/4 (sin, cos), argument
 * halving plus the Taylor series of atan, Newton's iteration for sqrt. Accurate to about 1e-13, far beyond what a
 * 0.75-degree map pixel needs. Header-only, static functions. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXMATH_H
#define NXMATH_H
#include <stdint.h>

#define NX_FN static __attribute__((unused))
#define NX_PI 3.14159265358979323846
#define NX_D2R (NX_PI / 180.0)
#define NX_R2D (180.0 / NX_PI)

NX_FN inline double nx_floor(double x)
{
    if (x >= 2.0e9 || x <= -2.0e9) return x;              /* (int casts: no 64-bit helpers from libgcc) */
    int32_t i = (int32_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}
NX_FN inline double nx_fabs(double x) { return x < 0 ? -x : x; }
NX_FN inline double nx_fmod(double x, double m) { return x - m * nx_floor(x / m); }      /* result in [0, m) */

NX_FN double nx_sqrt(double x)
{
    if (!(x > 0)) return 0.0;
    double g = 1.0, s = x;                            /* starting guess near the root: scale by powers of 4 */
    while (s > 4.0) { s *= 0.25; g *= 2.0; }
    while (s < 0.25) { s *= 4.0; g *= 0.5; }
    g *= 0.5 * (1.0 + s);                             /* sqrt(s) ~ (1 + s) / 2 on [1/4, 4]: within 25 % */
    for (int i = 0; i < 6; i++) g = 0.5 * (g + x / g);
    return g;
}

/* sin and cos on |r| <= pi/4 */
NX_FN double nx__sin_k(double r)
{
    double r2 = r * r;
    return r * (1.0 - r2 / 6.0 * (1.0 - r2 / 20.0 * (1.0 - r2 / 42.0 * (1.0 - r2 / 72.0 * (1.0 - r2 / 110.0 * (1.0 - r2 / 156.0))))));
}
NX_FN double nx__cos_k(double r)
{
    double r2 = r * r;
    return 1.0 - r2 / 2.0 * (1.0 - r2 / 12.0 * (1.0 - r2 / 30.0 * (1.0 - r2 / 56.0 * (1.0 - r2 / 90.0 * (1.0 - r2 / 132.0 * (1.0 - r2 / 182.0))))));
}
NX_FN double nx__trig(double x, int want_cos)
{
    double q = nx_floor(x / (NX_PI / 2.0) + 0.5);     /* nearest multiple of pi/2 */
    double r = x - q * 1.57079632679489655800 - q * 6.12323399573676603587e-17;
    int32_t k = (int32_t)q;                               /* |x| < 3e9 in every caller */
    int quad = (int)(k & 3) + (want_cos ? 1 : 0);
    switch (quad & 3) {
    case 0: return nx__sin_k(r);
    case 1: return nx__cos_k(r);
    case 2: return -nx__sin_k(r);
    default: return -nx__cos_k(r);
    }
}
NX_FN inline double nx_sin(double x) { return nx__trig(x, 0); }
NX_FN inline double nx_cos(double x) { return nx__trig(x, 1); }
NX_FN inline double nx_tan(double x) { return nx_sin(x) / nx_cos(x); }
NX_FN inline double nx_sind(double d) { return nx_sin(d * NX_D2R); }
NX_FN inline double nx_cosd(double d) { return nx_cos(d * NX_D2R); }

NX_FN double nx_atan(double x)
{
    int neg = x < 0; if (neg) x = -x;
    int inv = x > 1.0; if (inv) x = 1.0 / x;
    for (int i = 0; i < 2; i++) x = x / (1.0 + nx_sqrt(1.0 + x * x));   /* atan(x) = 2 atan(x / (1 + sqrt(1 + x^2))) */
    double x2 = x * x, t = x, s = 0;                   /* |x| <= tan(pi/16) ~ 0.199: 12 terms give 1e-17 */
    for (int n = 0; n < 12; n++) { s += t / (double)(2 * n + 1); t *= -x2; }
    s *= 4.0;
    if (inv) s = NX_PI / 2.0 - s;
    return neg ? -s : s;
}
NX_FN double nx_atan2(double y, double x)
{
    if (x > 0) return nx_atan(y / x);
    if (x < 0) return y >= 0 ? nx_atan(y / x) + NX_PI : nx_atan(y / x) - NX_PI;
    return y > 0 ? NX_PI / 2.0 : y < 0 ? -NX_PI / 2.0 : 0.0;
}
NX_FN double nx_asin(double x)
{
    if (x >= 1.0) return NX_PI / 2.0;
    if (x <= -1.0) return -NX_PI / 2.0;
    return nx_atan2(x, nx_sqrt(1.0 - x * x));
}
NX_FN inline double nx_acos(double x) { return NX_PI / 2.0 - nx_asin(x); }
#endif
