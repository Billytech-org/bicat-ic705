/* Host test of apps/common/tzgps.h with the card file NIXTZ.BIN (tools/mktz.py):
 *   P lines: every IANA zone.tab reference point gives the cell the tool wrote (the reader against the writer)
 *   T lines: each rule's offset and summer-time flag against Python's zoneinfo, 2026-2036, both sides of each change
 *   C lines: cities that are not reference points against zoneinfo (made by run.sh from tz_cities.txt; "!" = known limit)
 *   plus a damaged copy (refused), the far sea (nautical zones), the poles and the date line.
 *   cc -O2 -I../../common t_tz.c -o t_tz && ./t_tz ../NIXTZ.BIN tz_vectors.txt cities.txt
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tzgps.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static uint8_t *file; static long flen; static int reads;
static int rd(void *ctx, uint32_t off, void *buf, uint32_t n)
{
    (void)ctx; reads++;
    if (off >= (uint32_t)flen) return 0;
    if (off + n > (uint32_t)flen) n = (uint32_t)flen - off;
    memcpy(buf, file + off, n); return (int)n;
}
static int32_t e5(double d) { return (int32_t)(d * 1e5 + (d < 0 ? -0.5 : 0.5)); }
static int local(const struct tzg *t, double lat, double lon, long umin, int *dst)
{
    struct tzg_rule r; int i = tzg_cell(t, e5(lat), e5(lon));
    if (i == TZG_SEA) tzg_nautical(e5(lon), &r);
    else if (i < 0 || tzg_rule(t, i, &r) != 0) return -9999;
    return tzg_offset(&r, (int32_t)(umin / 1440 - 10957), (int32_t)(umin % 1440), dst);
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: t_tz NIXTZ.BIN tz_vectors.txt [cities.txt]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { printf("FAIL: %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END); flen = ftell(f); fseek(f, 0, SEEK_SET); file = malloc((size_t)flen);
    if (fread(file, 1, (size_t)flen, f) != (size_t)flen) return 1;
    fclose(f);
    struct tzg t; uint8_t buf[512];
    CHECK(tzg_open(&t, rd, 0, buf, sizeof buf) == 0, "open %s", argv[1]);
    printf("NIXTZ.BIN: %ld bytes, %d rules, %u x %u cells of %u/100 degree\n", flen, t.n, t.cols, t.rows, t.cell);
    for (long k = 0; k < flen; k += flen / 7 + 1) {                       /* one byte damaged: refused */
        struct tzg d; file[k] ^= 0x10; CHECK(tzg_open(&d, rd, 0, buf, sizeof buf) != 0, "damaged byte %ld accepted", k); file[k] ^= 0x10;
        CHECK(tzg_cell(&d, 0, 0) == -1, "a refused table answers");
    }
    long saved = flen; flen -= 9; { struct tzg d; CHECK(tzg_open(&d, rd, 0, buf, sizeof buf) != 0, "truncated file accepted"); } flen = saved;
    for (int i = 0; i < t.n; i++) { struct tzg_rule r; CHECK(tzg_rule(&t, i, &r) == 0, "rule %d", i); }

    f = fopen(argv[2], "r"); if (!f) { printf("FAIL: %s\n", argv[2]); return 1; }
    char l[256]; int np = 0, nt = 0, maxreads = 0;
    while (fgets(l, sizeof l, f)) {
        if (l[0] == 'P') {
            double la, lo; int want; char z[64];
            sscanf(l + 2, "%lf %lf %d %63s", &la, &lo, &want, z);
            reads = 0; int got = tzg_cell(&t, e5(la), e5(lo)); if (reads > maxreads) maxreads = reads;
            CHECK(got == want, "%s (%.4f %.4f): cell %d, the tool wrote %d", z, la, lo, got, want); np++;
        } else if (l[0] == 'T') {
            int idx, off, dst; long um; struct tzg_rule r;
            sscanf(l + 2, "%d %ld %d %d", &idx, &um, &off, &dst);
            CHECK(tzg_rule(&t, idx, &r) == 0, "rule %d", idx);
            int d = -1, o = tzg_offset(&r, (int32_t)(um / 1440 - 10957), (int32_t)(um % 1440), &d);
            CHECK(o == off && d == dst, "rule %d (%s/%s) at unix minute %ld: %d dst %d, zoneinfo %d dst %d", idx, r.sa, r.da, um, o, d, off, dst); nt++;
        }
    }
    fclose(f);
    printf("reference points %d, rule instants %d, at most %d reads a lookup\n", np, nt, maxreads);
    CHECK(np > 400 && nt > 1000, "vector counts");

    if (argc > 3 && (f = fopen(argv[3], "r"))) {                          /* cities, offsets from zoneinfo */
        int nc = 0, known = 0;
        while (fgets(l, sizeof l, f)) {
            double la, lo; long um; int off, dst, lim = l[0] == '!'; char z[64];
            if (sscanf(l + lim, "%lf %lf %ld %d %d %63s", &la, &lo, &um, &off, &dst, z) != 6) continue;
            int d, o = local(&t, la, lo, um, &d);
            if (lim) { if (o != off) known++; continue; }
            CHECK(o == off, "%s (%.2f %.2f) at unix minute %ld: %d, zoneinfo %d", z, la, lo, um, o, off); nc++;
        }
        fclose(f);
        printf("city instants %d (known limits wrong: %d)\n", nc, known);
        CHECK(nc > 300, "city count");
    }
    /* far at sea: the nautical zone of the longitude; the poles and the date line do not leave the grid */
    int d;
    CHECK(local(&t, 0.0, -140.0, 29400000L, &d) == -540, "mid Pacific -9 h");
    CHECK(local(&t, -45.0, -20.0, 29400000L, &d) == -60, "South Atlantic -1 h");
    CHECK(local(&t, 10.0, 172.4, 29400000L, &d) == 660 || local(&t, 10.0, 172.4, 29400000L, &d) == 720, "mid Pacific west");
    CHECK(local(&t, -89.99, 0.0, 29400000L, &d) != -9999 && local(&t, 89.99, 179.999, 29400000L, &d) != -9999, "poles");
    CHECK(local(&t, 0.0, 180.0, 29400000L, &d) != -9999 && local(&t, 0.0, -180.0, 29400000L, &d) != -9999, "date line");
    struct tzg_rule r; tzg_nautical(e5(-77.0), &r); CHECK(r.std == -300 && !strcmp(r.sa, "-05"), "nautical -77: %d %s", r.std, r.sa);
    tzg_nautical(e5(7.4), &r); CHECK(r.std == 0 && !strcmp(r.sa, "+00"), "nautical 7.4");
    tzg_nautical(e5(7.6), &r); CHECK(r.std == 60, "nautical 7.6");
    tzg_nautical(e5(179.9), &r); CHECK(r.std == 720, "nautical 179.9");
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
