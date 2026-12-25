/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host tests of apps/swlist/swl.h on a SWLIST.BIN that tools/mkswlist.py made from test/sked-test.csv (made-up
 * stations in EiBi's published CSV form): header, sort order, kept / left-out entries, day masks, midnight wrap,
 * dated ranges across the year end, bands.  t_swl SWLIST.BIN */
#include <stdio.h>
#include <string.h>
#include "../swl.h"
static int fails, checks;
#define EQ(a, b) do { long long _a = (a), _b = (b); checks++; if (_a != _b) { fails++; printf("FAIL %s:%d %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
static uint8_t B[16 + 48 * 64]; static struct sw_rec R[64]; static int n;
static int find(const char *name) { for (int i = 0; i < n; i++) if (!strcmp(R[i].name, name)) return i; return -1; }
#define ON(nm, hhmm, wd, md, pmd) sw_on(&R[find(nm)], hhmm, wd, md, pmd)

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "SWLIST.BIN", "rb"); if (!f) { perror("SWLIST.BIN"); return 1; }
    int got = (int)fread(B, 1, sizeof B, f); fclose(f);
    EQ(memcmp(B, "SWL1", 4), 0); n = B[4] | B[5] << 8; EQ(memcmp(B + 8, "TST", 4), 0); EQ(got, 16 + 48 * n);
    for (int i = 0; i < n; i++) sw_rec(B + 16 + 48 * i, &R[i]);
    EQ(n, 8);                                                   /* inactive, alt, utility, the bad line: out    */
    EQ(find("Test Inactive"), -1); EQ(find("Test Alternative"), -1); EQ(find("Test Utility Buzzer"), -1);
    for (int i = 1; i < n; i++) EQ(R[i].f10 >= R[i - 1].f10, 1);
    EQ(R[0].f10, 1720); EQ(R[find("Test Longwave One")].f10, 19800);
    int k = find("Test Night Service"); EQ(R[k].days, 0x1f); EQ(R[k].start, 2300); EQ(R[k].end, 100);
    EQ(strcmp(R[k].itu, "USA"), 0); EQ(strcmp(R[k].lang, "E"), 0); EQ(strcmp(R[k].tgt, "NAm"), 0);
    EQ(R[find("Test Radio Digits")].days, 1 | 2 | 8 | 16);
    EQ(R[find("Test Weekend Morning")].days, 0x60);
    EQ(R[find("Test Irregular")].flags & SW_F_IRR, SW_F_IRR);
    EQ(R[find("Test Pirate USB")].flags & SW_F_USB, SW_F_USB);
    k = find("N0 Test Alternator"); EQ(R[k].flags & SW_F_DATED, SW_F_DATED); EQ(R[k].from, 1224); EQ(R[k].to, 1224);
    k = find("Test Dated Summer"); EQ(R[k].from, 1210); EQ(R[k].to, 131);
    /* all day */
    EQ(ON("Test Longwave One", 0, 0, 101, 1231), 1); EQ(ON("Test Longwave One", 2359, 6, 101, 1231), 1);
    /* across midnight: Friday 23:30 on, Saturday 00:30 on (Friday's), Saturday 23:30 off, Monday 00:30 off (Sunday's) */
    EQ(ON("Test Night Service", 2330, 4, 1225, 1224), 1); EQ(ON("Test Night Service", 30, 5, 1226, 1225), 1);
    EQ(ON("Test Night Service", 2330, 5, 1226, 1225), 0); EQ(ON("Test Night Service", 30, 0, 1228, 1227), 0);
    EQ(ON("Test Night Service", 100, 1, 1229, 1228), 0); EQ(ON("Test Night Service", 2259, 1, 1229, 1228), 0);
    /* weekdays and digits */
    EQ(ON("Test Weekend Morning", 630, 5, 101, 1231), 1); EQ(ON("Test Weekend Morning", 630, 4, 101, 1231), 0);
    EQ(ON("Test Radio Digits", 1330, 2, 101, 1231), 0); EQ(ON("Test Radio Digits", 1330, 3, 101, 1231), 1);
    /* dated: one day; a range over the year end */
    EQ(ON("N0 Test Alternator", 800, 3, 1224, 1223), 1); EQ(ON("N0 Test Alternator", 800, 3, 1225, 1224), 0);
    EQ(ON("Test Dated Summer", 830, 0, 105, 104), 1); EQ(ON("Test Dated Summer", 830, 0, 1215, 1214), 1);
    EQ(ON("Test Dated Summer", 830, 0, 201, 131), 0); EQ(ON("Test Dated Summer", 830, 0, 1209, 1208), 0);
    /* bands */
    EQ(sw_band(5975), 7); EQ(strcmp(SW_BANDS[sw_band(9500)].name, "31m"), 0); EQ(sw_band(14074), 0); EQ(sw_band(198), 1);
    printf("t_swl: %d checks, %s\n", checks, fails ? "FAILED" : "all pass");
    return fails != 0;
}
