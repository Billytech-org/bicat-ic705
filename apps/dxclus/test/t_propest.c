/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host tests of apps/common/propest.h (DXCLUS's PROP page): the ITU-R P.371 inversion against the forward equation in
 * floating point, the foF2 line and its R12 = 150 cap, band rules, storms, SOLAR.TXT round trip.
 * cc -O1 -Wall -Wextra -fsanitize=address,undefined t_propest.c -lm && ./a.out */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "../../common/propest.h"
static int fails, checks;
#define EQ(a, b) do { long long _a = (a), _b = (b); checks++; if (_a != _b) { fails++; printf("FAIL %s:%d %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static const char *N[3] = { "Poor", "Fair", "Good" };

int main(void)
{
    /* 1. P.371-9 eq. 4 inverted: for every flux, the R12 whose forward value is nearest (floating-point check) */
    for (int sfi = 64; sfi <= 300; sfi++) {
        int r = pe_r12(sfi); double best = 1e9; int want = 0;
        for (int x = 0; x <= 400; x++) { double d = fabs(63.7 + 0.728 * x + 8.9e-4 * x * x - sfi); if (d < best - 1e-9) { best = d; want = x; } }
        if (abs(r - want) > 1) { EQ(r, want); }
        checks++;
    }
    EQ(pe_r12(63), -1); EQ(pe_r12(64), 0); EQ(pe_r12(70), 9);
    EQ(pe_r12(150), 105); EQ(pe_r12(200), 157); EQ(pe_r12(100), 47);
    /* 2. foF2: the line and the cap */
    EQ(pe_fof2(0, 1), 50); EQ(pe_fof2(100, 1), 100); EQ(pe_fof2(150, 1), 125); EQ(pe_fof2(300, 1), 125);
    EQ(pe_fof2(0, 0), 25); EQ(pe_fof2(100, 0), 45); EQ(pe_fof2(-1, 0), 25);
    EQ(pe_muf(100, 1), 300); EQ(pe_muf(0, 0), 75);
    /* 3. bands: solar minimum by day 20 m (14.15 < 15.0 MHz) Fair, 15 m Poor; at maximum 10 m Good by day */
    int r0 = pe_r12(68), r1 = pe_r12(180);
    EQ(pe_band(14150, r0, 1, 1), PE_FAIR); EQ(pe_band(21200, r0, 1, 1), PE_POOR); EQ(pe_band(10120, r0, 1, 1), PE_GOOD);
    EQ(pe_band(28500, r1, 1, 1), PE_GOOD); EQ(pe_band(28500, r1, 0, 1), PE_POOR);
    /* D layer by day; open at night */
    EQ(pe_band(3600, r1, 1, 0), PE_POOR); EQ(pe_band(7100, r1, 1, 0), PE_FAIR);
    EQ(pe_band(3600, r0, 0, 0), PE_GOOD); EQ(pe_band(7100, r0, 0, 0), PE_FAIR);   /* 7.1 > 0.85 x 7.5 at minimum */
    /* storms: K 5 lowers 20 m and up, K 7 everything; never below Poor */
    EQ(pe_band(14150, r1, 1, 5), PE_FAIR); EQ(pe_band(10120, r1, 1, 5), PE_GOOD); EQ(pe_band(10120, r1, 1, 7), PE_FAIR);
    EQ(pe_band(21200, r0, 1, 9), PE_POOR);
    /* monotonic: more flux never makes a band worse; a higher band never better than a lower one by night */
    for (int day = 0; day < 2; day++) for (int b = 0; b < PE_NBAND; b++) for (int sfi = 64; sfi < 300; sfi++)
        CHECK(pe_band(PE_BANDS[b].khz, pe_r12(sfi + 1), day, 2) >= pe_band(PE_BANDS[b].khz, pe_r12(sfi), day, 2));
    for (int sfi = 64; sfi < 300; sfi += 7) for (int b = 1; b < PE_NBAND; b++)
        CHECK(pe_band(PE_BANDS[b].khz, pe_r12(sfi), 0, 2) <= pe_band(PE_BANDS[b - 1].khz, pe_r12(sfi), 0, 2));
    /* now at the station: night value with the Sun down, day value overhead, monotonic in elevation */
    EQ(pe_fof2_at(100, -500), 45); EQ(pe_fof2_at(100, 0), 45); EQ(pe_fof2_at(100, 1000), 100); EQ(pe_fof2_at(100, 2000), 100);
    EQ(pe_fof2_at(100, 500), 45 + 55 * 840 / 1000);                            /* 0.5^(1/4) = 0.8409                  */
    for (int se = 1; se <= 1000; se++) CHECK(pe_fof2_at(120, se) >= pe_fof2_at(120, se - 1));
    for (int se = 0; se <= 1000; se += 50) { double w = 25 + 20 * 1.2 + (50 + 50 * 1.2 - 25 - 20 * 1.2) * pow(se / 1000.0, 0.25); CHECK(fabs(pe_fof2_at(120, se) - w) <= 1.01); }
    EQ(pe_band(14150, r1, 1, 5), pe_band_muf(14150, pe_muf(r1, 1), 1, 5));
    /* SOLAR.TXT */
    char t[64]; int s, a, k, h;
    EQ(pe_solar_text(t, 150, 12, 3, 1800), 27); CHECK(!strcmp(t, "sfi=150 a=12 k=3 utc=1800\r\n"));
    EQ(pe_solar_read(t, &s, &a, &k, &h), 1); EQ(s, 150); EQ(a, 12); EQ(k, 3); EQ(h, 1800);
    pe_solar_text(t, -1, 7, -1, 0); CHECK(!strcmp(t, "a=7 utc=0000\r\n"));
    EQ(pe_solar_read(t, &s, &a, &k, &h), 1); EQ(s, -1); EQ(a, 7); EQ(k, -1); EQ(h, 0);
    EQ(pe_solar_read("# nothing\r\n", &s, &a, &k, &h), 0);
    EQ(pe_solar_read("xsfi=5 ka=3", &s, &a, &k, &h), 0);                 /* keys only at a word start             */
    pe_solar_text(t, 99999, 99999, 12, 9999); CHECK(!strcmp(t, "sfi=9999 a=9999 k=9\r\n"));
    /* a table to look at */
    for (int sfi = 70; sfi <= 220; sfi += 50) {
        int r = pe_r12(sfi); printf("SFI %3d R12 %3d MUF day %4.1f night %4.1f:", sfi, r, pe_muf(r, 1) / 10.0, pe_muf(r, 0) / 10.0);
        for (int b = 0; b < PE_NBAND; b++) printf(" %s %s/%s", PE_BANDS[b].name, N[pe_band(PE_BANDS[b].khz, r, 1, 2)], N[pe_band(PE_BANDS[b].khz, r, 0, 2)]);
        printf("\n");
    }
    printf("t_propest: %d checks, %s\n", checks, fails ? "FAILED" : "all pass");
    return fails != 0;
}
