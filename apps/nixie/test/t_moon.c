/* Host test: nxmoon.h against the US Naval Observatory (usno_moon_2026.txt, fetch_usno_moon.py): the Moon's
 * declination and Greenwich hour angle at 00:00 and 12:00 UTC on 8 dates, moonrise, moonset and the illuminated
 * fraction at 4 places; the phase names on the 2026 eclipse days (new Moon 17 Feb and 12 Aug, full 3 Mar and 28 Aug).
 *   cc -O2 -I.. t_moon.c -lm -o t_moon && ./t_moon usno_moon_2026.txt
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nxmoon.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static int hm(const char *s) { if (s[0] == '-') return -1; return atoi(s) * 60 + atoi(s + 3); }
static double tdiff(double a, double b) { double d = fabs(a - b); return d > 720 ? 1440 - d : d; }

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "usno_moon_2026.txt", "r"); if (!f) { printf("FAIL: no USNO file\n"); return 1; }
    char l[256]; double wdec = 0, wgha = 0, wev = 0, wil = 0; int nc = 0, ne = 0;
    while (fgets(l, sizeof l, f)) {
        int y, m, d;
        if (!strncmp(l, "mcel ", 5)) {
            int hh; double dec, gha; sscanf(l + 5, "%d-%d-%d %d:%*d:%*d %lf %lf", &y, &m, &d, &hh, &dec, &gha);
            struct nx_moon mo; nx_moon_at(&mo, nx_days(y, m, d), hh * 3600.0);
            double ed = fabs(mo.dec - dec), eg = fabs(fmod(-mo.sl_lon - gha + 720.0, 360.0)); if (eg > 180) eg = 360 - eg;
            wdec = fmax(wdec, ed); wgha = fmax(wgha, eg); nc++;
            CHECK(ed < 0.4, "%d-%02d-%02d %02d h declination %.3f, USNO %.3f", y, m, d, hh, mo.dec, dec);
            CHECK(eg < 0.5, "%d-%02d-%02d %02d h GHA %.3f, USNO %.3f", y, m, d, hh, -mo.sl_lon, gha);
        } else if (!strncmp(l, "mrs ", 4)) {
            double la, lo; char rs[8], st[8]; int il;
            sscanf(l + 4, "%d-%d-%d %lf %lf %7s %7s %d", &y, &m, &d, &la, &lo, rs, st, &il);
            int32_t day = nx_days(y, m, d); double r, s; nx_moon_event(day, la, lo, &r, &s);
            int R = hm(rs), S = hm(st);
            CHECK((R < 0) == (r < 0) && (S < 0) == (s < 0), "%d-%02d-%02d %.2f %.2f: rise/set present %d %d, USNO %d %d", y, m, d, la, lo, r >= 0, s >= 0, R >= 0, S >= 0);
            if (R >= 0 && r >= 0) { wev = fmax(wev, tdiff(r, R)); CHECK(tdiff(r, R) < 8, "%d-%02d-%02d %.2f %.2f moonrise %.1f, USNO %d", y, m, d, la, lo, r, R); }
            if (S >= 0 && s >= 0) { wev = fmax(wev, tdiff(s, S)); CHECK(tdiff(s, S) < 8, "%d-%02d-%02d %.2f %.2f moonset %.1f, USNO %d", y, m, d, la, lo, s, S); }
            /* USNO's fraction is for 12:00 in the time zone asked (tz=0: 12:00 UTC) */
            struct nx_moon mo; struct nx_sun su; struct nx_phase ph;
            nx_moon_at(&mo, day, 43200.0); nx_sun_at(&su, day, 43200.0); nx_moon_phase(&mo, &su, &ph);
            wil = fmax(wil, fabs(ph.illum * 100 - il));
            CHECK(fabs(ph.illum * 100 - il) < 2, "%d-%02d-%02d %.2f %.2f illuminated %.1f %%, USNO %d %%", y, m, d, la, lo, ph.illum * 100, il);
            ne++;
        }
    }
    fclose(f);
    printf("Moon vs USNO: %d positions (dec %.3f, GHA %.3f degree worst), %d places x days (rise/set %.1f min, illuminated %.1f %% worst)\n",
           nc, wdec, wgha, ne, wev, wil);
    CHECK(nc >= 16 && ne >= 32, "USNO lines");
    static const struct { int m, d, hh, name; } PH[] = { { 2, 17, 12, 0 }, { 3, 3, 11, 4 }, { 8, 12, 17, 0 }, { 8, 28, 4, 4 } };
    for (unsigned i = 0; i < sizeof PH / sizeof PH[0]; i++) {
        struct nx_moon mo; struct nx_sun su; struct nx_phase ph; int32_t day = nx_days(2026, PH[i].m, PH[i].d);
        nx_moon_at(&mo, day, PH[i].hh * 3600.0); nx_sun_at(&su, day, PH[i].hh * 3600.0); nx_moon_phase(&mo, &su, &ph);
        CHECK(nx_phase_name(&ph) == PH[i].name, "2026-%02d-%02d phase %d (elongation %.1f), want %d", PH[i].m, PH[i].d, nx_phase_name(&ph), ph.elong, PH[i].name);
        CHECK(PH[i].name ? ph.age > 13.5 && ph.age < 16 : ph.age < 1 || ph.age > 28.5, "2026-%02d-%02d age %.2f", PH[i].m, PH[i].d, ph.age);
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
