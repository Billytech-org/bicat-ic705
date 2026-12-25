/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_dmath.c - host test of apps/common/dmath.h against the C library (the reference here only, never on the radio).
 * Fails when any function is more than its ulp budget off over the ranges SGP4 and SAT.APP use. The budgets: 1-6 ulp;
 * pow = exp(y log x) carries the log's rounding times |y log x| (up to 32 ulp for x^3.5 near 0.01), 1e-14 relative,
 * far below what SGP4 needs (its own vectors, t_sgp4.c, are the real check). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../common/dmath.h"

static int fails;
static double ulp_err(double got, double want)
{
    if (got == want) return 0;
    double u = nextafter(fabs(want), INFINITY) - fabs(want);
    if (want == 0) u = 4.9e-324;
    return fabs(got - want) / u;
}
static double rnd(double lo, double hi) { return lo + (hi - lo) * ((double)rand() / RAND_MAX); }
#define CHECK(name, expr, ref, lo, hi, budget, absok) do { double w = 0; double wx = 0; \
    for (int i = 0; i < 200000; i++) { double x = rnd(lo, hi); double g = (expr), r = (ref); \
        double e = ulp_err(g, r); if (fabs(g - r) < (absok)) e = 0; if (e > w) { w = e; wx = x; } } \
    printf("%-8s [%g, %g]: worst %.2f ulp at %.17g\n", name, (double)(lo), (double)(hi), w, wx); \
    if (w > (budget)) { printf("FAIL %s\n", name); fails++; } } while (0)

int main(void)
{
    srand(705);
    CHECK("sin", dm_sin(x), sin(x), -7, 7, 2, 1e-300);
    CHECK("sin", dm_sin(x), sin(x), -1e5, 1e5, 4, 1e-16);
    CHECK("cos", dm_cos(x), cos(x), -7, 7, 2, 1e-300);
    CHECK("cos", dm_cos(x), cos(x), -1e5, 1e5, 4, 1e-16);
    CHECK("atan", dm_atan(x), atan(x), -50, 50, 4, 0);
    CHECK("atan", dm_atan(x), atan(x), -1, 1, 4, 0);
    CHECK("atan2", dm_atan2(x, 0.37), atan2(x, 0.37), -3, 3, 5, 0);
    CHECK("atan2", dm_atan2(x, -0.37), atan2(x, -0.37), -3, 3, 3, 0);
    CHECK("asin", dm_asin(x), asin(x), -1, 1, 6, 1e-16);
    CHECK("acos", dm_acos(x), acos(x), -1, 1, 4, 1e-16);
    CHECK("exp", dm_exp(x), exp(x), -700, 700, 2, 0);
    CHECK("exp", dm_exp(x), exp(x), -2, 2, 2, 0);
    CHECK("log", dm_log(x), log(x), 1e-12, 1e12, 2, 0);
    CHECK("log", dm_log(x), log(x), 0.5, 2, 2, 1e-17);
    CHECK("pow2/3", dm_pow(x, 2.0 / 3.0), pow(x, 2.0 / 3.0), 1e-4, 10, 8, 0);
    CHECK("pow1.5", dm_pow(x, 1.5), pow(x, 1.5), 0.5, 20, 8, 0);
    CHECK("pow3.5", dm_pow(x, 3.5), pow(x, 3.5), 0.01, 2, 32, 0);
    CHECK("floor", dm_floor(x), floor(x), -1e7, 1e7, 0, 0);
    CHECK("fmod2pi", dm_fmod(x, DM_TWOPI), fmod(x, DM_TWOPI), -1e5, 1e5, 0, 0);
    CHECK("fmod2pi", dm_fmod(x, DM_TWOPI), fmod(x, DM_TWOPI), -20, 20, 0, 0);
    /* edges */
    double e[] = { 0.0, -0.0, DM_PI, -DM_PI, DM_PIO2, DM_TWOPI, -DM_TWOPI, 1e-300 };
    for (unsigned i = 0; i < sizeof e / sizeof e[0]; i++) {
        if (ulp_err(dm_sin(e[i]), sin(e[i])) > 2 && fabs(dm_sin(e[i]) - sin(e[i])) > 1e-16) { printf("FAIL sin(%g)\n", e[i]); fails++; }
        if (dm_fmod(e[i], DM_TWOPI) != fmod(e[i], DM_TWOPI)) { printf("FAIL fmod(%g) %.17g %.17g\n", e[i], dm_fmod(e[i], DM_TWOPI), fmod(e[i], DM_TWOPI)); fails++; }
    }
    if (dm_atan2(0, -1) != M_PI || dm_atan2(1, 0) != M_PI / 2 || dm_atan2(-1, 0) != -M_PI / 2) { printf("FAIL atan2 axes\n"); fails++; }
    printf(fails ? "t_dmath: %d FAILED\n" : "t_dmath: ALL PASS\n", fails);
    return fails != 0;
}
