/* host test: every tile of a v3 pack (inflate.h, band by band, 1 KB ring) == the same tile of the v2 pack (PackBits)
 *   gcc -O2 -o infltest infltest.c && ./infltest V2.MAP V3.MAP */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../common/inflate.h"
static FILE *F; static long left;
static int fill(void *c, uint8_t *b, int n) { (void)c; if (n > left) n = (int)left; int g = (int)fread(b, 1, (size_t)n, F); left -= g; return g; }
static uint8_t out[65536]; static int on;
static void row(void *c, const uint8_t *r) { (void)c; memcpy(out + on, r, 256); on += 256; }
static uint32_t u32(FILE *f, long at) { uint32_t v; fseek(f, at, SEEK_SET); if (fread(&v, 4, 1, f) != 1) v = 0; return v; }
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    FILE *a = fopen(argv[1], "rb"), *b = fopen(argv[2], "rb"); if (!a || !b) return 2;
    uint8_t ha[64], hb[64]; fread(ha, 1, 64, a); fread(hb, 1, 64, b);
    if (ha[4] != 2 || hb[4] != 3) { puts("need v2 then v3"); return 2; }
    int z0 = ha[8], z1 = ha[9]; uint32_t za = u32(a, 32), zb = u32(b, 32);
    long tiles = 0, bad = 0; double us = 0; long bytes = 0; static struct infl z;
    for (int zi = 0; zi <= z1 - z0; zi++) {
        uint32_t nx = u32(a, za + 20 * zi + 8), ny = u32(a, za + 20 * zi + 12), ia = u32(a, za + 20 * zi + 16), ib = u32(b, zb + 20 * zi + 16);
        for (uint32_t k = 0; k < nx * ny; k++) {
            uint32_t oa = u32(a, ia + 4 * k), ob = u32(b, ib + 4 * k); if (!oa) { if (ob) bad++; continue; }
            static uint8_t ref[65536]; static uint32_t ro[256]; fseek(a, oa, SEEK_SET); fread(ro, 4, 256, a);
            for (int r = 0; r < 256; r++) { fseek(a, oa + ro[r], SEEK_SET); uint8_t buf[600]; fread(buf, 1, sizeof buf, a); int n = 0, p = 0;
                while (n < 256) { int c = buf[p++]; if (c < 128) { for (int i = 0; i <= c && n < 256; i++) ref[r * 256 + n++] = buf[p + i]; p += c + 1; } else { int v = buf[p++]; for (int i = 0; i < 257 - c && n < 256; i++) ref[r * 256 + n++] = (uint8_t)v; } } }
            uint32_t bo[17]; fseek(b, ob, SEEK_SET); fread(bo, 4, 17, b); on = 0;
            struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
            for (int band = 0; band < 16; band++) {
                fseek(b, ob + bo[band], SEEK_SET); F = b; left = bo[band + 1] - bo[band]; infl_init(&z, fill, 0);
                int r = infl_run(&z, row, 0, 4096); if (r != 4096) { printf("tile z%d #%u band %d: %d\n", z0 + zi, k, band, r); bad++; break; }
            }
            clock_gettime(CLOCK_MONOTONIC, &t1); us += (t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3; bytes += 65536;
            if (on == 65536 && memcmp(out, ref, 65536)) bad++;
            tiles++;
        }
    }
    printf("%ld tiles, %ld bad; inflate %.1f MB/s on this host (incl. file reads)\n", tiles, bad, bytes / us);
    return bad != 0;
}
