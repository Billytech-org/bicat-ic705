/* Host test: nxmath.h against libm, nxsun.h against the US Naval Observatory (usno_2026.txt: declination and GHA of
 * the Sun at 12:00 UTC on 6 dates incl. both solstices and equinoxes; sunrise, sunset and civil twilight at 6 places).
 *   cc -O2 -I.. t_sun.c -lm -o t_sun && ./t_sun usno_2026.txt
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nxsun.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void t_math(void)
{
    double e_sin = 0, e_cos = 0, e_atan = 0, e_asin = 0, e_sqrt = 0, e_tan = 0;
    for (double x = -20; x <= 20; x += 0.00731) {
        e_sin = fmax(e_sin, fabs(nx_sin(x) - sin(x))); e_cos = fmax(e_cos, fabs(nx_cos(x) - cos(x)));
        if (fabs(cos(x)) > 0.05) e_tan = fmax(e_tan, fabs(nx_tan(x) - tan(x)) / fmax(1, fabs(tan(x))));
        for (double y = -3; y <= 3; y += 0.77) e_atan = fmax(e_atan, fabs(nx_atan2(y, x) - atan2(y, x)));
    }
    for (double x = -1; x <= 1; x += 0.0013) e_asin = fmax(e_asin, fabs(nx_asin(x) - asin(x)));
    for (double x = 1e-6; x < 1e7; x *= 1.37) e_sqrt = fmax(e_sqrt, fabs(nx_sqrt(x) - sqrt(x)) / sqrt(x));
    printf("math max errors: sin %.1e cos %.1e tan %.1e atan2 %.1e asin %.1e sqrt(rel) %.1e\n", e_sin, e_cos, e_tan, e_atan, e_asin, e_sqrt);
    CHECK(e_sin < 1e-12 && e_cos < 1e-12, "sin/cos");
    CHECK(e_tan < 1e-10, "tan");
    CHECK(e_atan < 1e-12, "atan2");
    CHECK(e_asin < 1e-10, "asin");
    CHECK(e_sqrt < 1e-14, "sqrt");
    CHECK(nx_floor(-0.5) == -1 && nx_floor(2.0) == 2 && nx_floor(-3.0) == -3 && nx_fmod(-90, 360) == 270, "floor/fmod");
}

static void t_days(void)
{
    CHECK(nx_days(2000, 1, 1) == 0, "2000-01-01");
    CHECK(nx_days(2000, 3, 1) == 60, "2000-03-01 (leap year)");
    CHECK(nx_days(1999, 12, 31) == -1, "1999-12-31");
    CHECK(nx_days(2026, 12, 24) == 9854, "2026-12-24 = %d", nx_days(2026, 12, 24));
    int bad = 0;
    for (int32_t z = -40000; z < 40000; z += 7) { int y, m, d; nx_civil(z, &y, &m, &d); if (nx_days(y, m, d) != z) bad++; }
    CHECK(!bad, "civil round trip: %d bad", bad);
}

static int hm(const char *s) { if (s[0] == '-') return -1; return atoi(s) * 60 + atoi(s + 3); }

static void t_usno(const char *path)
{
    FILE *f = fopen(path, "r"); if (!f) { printf("FAIL: %s\n", path); fails++; return; }
    char l[256]; int ncel = 0, nrs = 0, nev = 0; double wdec = 0, wlon = 0, wel = 0, wev = 0;
    while (fgets(l, sizeof l, f)) {
        int y, m, d;
        if (!strncmp(l, "celnav ", 7)) {
            double dec, gha; sscanf(l + 7, "%d-%d-%d %*s %lf %lf", &y, &m, &d, &dec, &gha);
            struct nx_sun s; nx_sun_at(&s, nx_days(y, m, d), 12 * 3600.0);
            double ssl = -gha; while (ssl < -180) ssl += 360; while (ssl > 180) ssl -= 360;
            double edec = fabs(s.dec - dec), elon = fabs(s.ss_lon - ssl); if (elon > 180) elon = 360 - elon;
            wdec = fmax(wdec, edec); wlon = fmax(wlon, elon); ncel++;
            CHECK(edec < 0.02, "%d-%02d-%02d declination %.4f, USNO %.4f", y, m, d, s.dec, dec);
            CHECK(elon < 0.02, "%d-%02d-%02d sub-solar longitude %.4f, USNO %.4f", y, m, d, s.ss_lon, ssl);
        } else if (!strncmp(l, "rs ", 3)) {
            double la, lo; char r[8], st[8], bc[8], ec[8];
            sscanf(l + 3, "%d-%d-%d %lf %lf %7s %7s %7s %7s", &y, &m, &d, &la, &lo, r, st, bc, ec);
            int32_t day = nx_days(y, m, d);
            const char *tm[4] = { r, st, bc, ec }; const double el[4] = { -0.833, -0.833, -6.0, -6.0 };
            for (int k = 0; k < 4; k++) {
                int t = hm(tm[k]); if (t < 0) continue;
                struct nx_sun s0, s1, s2;
                nx_sun_at(&s0, day, t * 60.0); nx_sun_at(&s1, day, t * 60.0 - 60); nx_sun_at(&s2, day, t * 60.0 + 60);
                double e = nx_sun_elev(&s0, la, lo), rate = fabs(nx_sun_elev(&s2, la, lo) - nx_sun_elev(&s1, la, lo)) / 2;
                double off = fabs(e - el[k]) / rate;               /* minutes away from USNO's (rounded) minute   */
                wel = fmax(wel, off); nrs++;
                CHECK(off < 0.75, "%s elevation %.3f at USNO's %s (%s), want %.3f: %.2f min off", l, e, tm[k], k & 1 ? "set" : "rise", el[k], off);
                double best = 1e9, bv = 0;                          /* the event finder: the local day whose event */
                for (int dd = -1; dd <= 1; dd++) {                  /* falls on this UTC day (USNO lists by UTC)   */
                    double ri, se;
                    if (nx_sun_event(day + dd, la, lo, el[k], &ri, &se) != 0) continue;
                    double v = ((k & 1) ? se : ri) + dd * 1440.0;
                    if (v >= 0 && v < 1440 && fabs(v - t) < best) { best = fabs(v - t); bv = v; }
                }
                if (best < 30) { wev = fmax(wev, best); nev++; CHECK(best < 1.0, "%s event %.1f min, USNO %d", l, bv, t); }
            }
        }
    }
    fclose(f);
    printf("USNO: %d almanac points (worst declination %.4f deg, sub-solar longitude %.4f deg), %d rise/set/civil times "
           "(worst %.2f min), event finder %d (worst %.2f min)\n", ncel, wdec, wlon, nrs, wel, nev, wev);
    CHECK(ncel == 6 && nrs >= 100 && nev >= 90, "fixture coverage %d %d %d", ncel, nrs, nev);
}

static void t_classes(void)
{
    CHECK(nx_sh_class(10) == 0 && nx_sh_class(-0.5) == 0 && nx_sh_class(-1) == 1 && nx_sh_class(-6.5) == 2 &&
          nx_sh_class(-12.5) == 3 && nx_sh_class(-18.5) == 4 && nx_sh_class(-90) == 4, "shading classes");
    struct nx_sun s; nx_sun_at(&s, nx_days(2026, 6, 21), 12 * 3600.0);   /* June solstice: polar day at the pole */
    CHECK(nx_sun_elev(&s, 89.9, 0) > 23, "polar day");
    CHECK(nx_sun_elev(&s, s.ss_lat, s.ss_lon) > 89.99, "sub-solar point at the zenith");
    double r, t; CHECK(nx_sun_event(nx_days(2026, 6, 21), 80, 0, -0.833, &r, &t) == 1, "midnight sun at 80 N");
    CHECK(nx_sun_event(nx_days(2026, 12, 21), 80, 0, -0.833, &r, &t) == -1, "polar night at 80 N");
}

int main(int argc, char **argv)
{
    t_math(); t_days(); t_usno(argc > 1 ? argv[1] : "usno_2026.txt"); t_classes();
    printf("t_sun: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
