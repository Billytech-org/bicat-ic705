/* host test for navsearch.h: navs SEARCH.NAV MYLAT MYLON "query" ...   SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include "navsearch.h"
static FILE *F; static long nreads;
static int rd(void *u, uint32_t off, void *b, uint32_t n) { (void)u; nreads++; fseek(F, off, SEEK_SET); return fread(b, 1, n, F) == n ? 0 : -1; }
int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: navs SEARCH.NAV LAT LON query...\n"); return 2; }
    F = fopen(argv[1], "rb"); struct nsearch S; if (!F || ns_open(&S, rd, 0)) { fprintf(stderr, "not SEARCH.NAV\n"); return 1; }
    int32_t la = (int32_t)(atof(argv[2]) * 1e6), lo = (int32_t)(atof(argv[3]) * 1e6);
    for (int a = 4; a < argc; a++) {
        struct ns_hit H[8]; nreads = 0; int n = ns_query(&S, argv[a], la, lo, H, 8);
        printf("\"%s\": %d hits, %ld reads\n", argv[a], n, nreads);
        for (int i = 0; i < n; i++) printf("  %6.1f mi  t%d %c %-56s %.5f,%.5f\n", H[i].dist_m / 1609.344, H[i].type, H[i].exact ? '*' : ' ', H[i].text, H[i].lat / 1e6, H[i].lon / 1e6);
    }
    return 0;
}
