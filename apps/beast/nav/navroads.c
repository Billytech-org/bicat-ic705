/* BillyBEAST-NAV vector road tiles: road graph (navextract.py output) -> ROADS.MAP for the MAP's ROADS layer.
 *   navroads GRAPHDIR ROADS.MAP
 * Web-Mercator tiles at zooms 8, 10, 12, 14 (shown at the display zooms up to the next one): roads by class -
 * z8 motorway / trunk, z10 + primary / secondary, z12 + tertiary / unclassified / links, z14 everything - simplified
 * (Douglas-Peucker, half a pixel at the tile's zoom).
 * ROADS.MAP (little endian):
 *   header 128: "BRDS" u32 ver=1, u32 nz, then per zoom (at 12 + 20*k): u32 z, x0, y0, nx, ny ; index offsets at 112 + 4*k
 *   per zoom: index (nx*ny+1) x u32 = byte offset of each tile's blob (blob = [off[i], off[i+1]))
 *   blob: polylines: u8 class, u8 0, u16 n, then n x (i16 x, i16 y) in 1/16 px of the tile's zoom, relative to the
 *         tile's top-left corner (points may lie outside the tile: the line crosses it)
 * Data (c) OpenStreetMap contributors, ODbL.  SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

typedef struct { uint32_t u, v, t, len, name, goff; uint16_t gn; uint8_t cls, dir; } __attribute__((packed)) E28;
static void *slurp(const char *d, const char *f, size_t *n)
{
    char p[600]; snprintf(p, sizeof p, "%s/%s", d, f); FILE *fp = fopen(p, "rb"); if (!fp) { perror(p); exit(1); }
    fseek(fp, 0, SEEK_END); *n = (size_t)ftell(fp); fseek(fp, 0, SEEK_SET); void *b = malloc(*n); if (fread(b, 1, *n, fp) != *n) exit(1); fclose(fp); return b;
}
static double mx(int32_t lon, int z) { return (lon / 1e6 + 180.0) / 360.0 * 256.0 * (1 << z) * 16.0; }
static double my(int32_t lat, int z) { double s = sin(lat / 1e6 * M_PI / 180); return (0.5 - log((1 + s) / (1 - s)) / (4 * M_PI)) * 256.0 * (1 << z) * 16.0; }
/* Douglas-Peucker keep[] */
static void dp(const double *x, const double *y, int a, int b, double eps, uint8_t *keep)
{
    if (b <= a + 1) return;
    double dx = x[b] - x[a], dy = y[b] - y[a], L = sqrt(dx * dx + dy * dy), best = -1; int bi = -1;
    for (int i = a + 1; i < b; i++) {
        double d = L > 0 ? fabs(dy * (x[i] - x[a]) - dx * (y[i] - y[a])) / L : hypot(x[i] - x[a], y[i] - y[a]);
        if (d > best) { best = d; bi = i; }
    }
    if (best > eps) { keep[bi] = 1; dp(x, y, a, bi, eps, keep); dp(x, y, bi, b, eps, keep); }
}
typedef struct { uint32_t tile; uint32_t off, len; } Item;
static uint8_t *pool; static size_t pn, pcap; static Item *items; static size_t ni, icap;
static void put(const void *d, size_t n) { if (pn + n > pcap) { pcap = (pcap + n) * 2; pool = realloc(pool, pcap); } memcpy(pool + pn, d, n); pn += n; }
static int cmpi(const void *a, const void *b) { const Item *x = a, *y = b; return x->tile < y->tile ? -1 : x->tile > y->tile ? 1 : (x->off < y->off ? -1 : 1); }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: navroads GRAPHDIR ROADS.MAP\n"); return 2; }
    size_t ne, ng; E28 *E = slurp(argv[1], "edges.bin", &ne); int32_t *G = slurp(argv[1], "geom.bin", &ng); ne /= 28;
    int32_t la0 = 90000000, la1 = -90000000, lo0 = 180000000, lo1 = -180000000;
    for (size_t i = 0; i < ng / 8; i++) { if (G[2 * i] < la0) la0 = G[2 * i]; if (G[2 * i] > la1) la1 = G[2 * i]; if (G[2 * i + 1] < lo0) lo0 = G[2 * i + 1]; if (G[2 * i + 1] > lo1) lo1 = G[2 * i + 1]; }
    static const int Z[4] = { 8, 10, 12, 14 }, MAXC[4] = { 1, 3, 12, 12 };
    FILE *f = fopen(argv[2], "wb"); uint8_t hdr[128] = { 0 }; fwrite(hdr, 1, 128, f);
    memcpy(hdr, "BRDS", 4); uint32_t v1 = 1, nz = 4; memcpy(hdr + 4, &v1, 4); memcpy(hdr + 8, &nz, 4);
    double *xs = malloc(65536 * sizeof(double)), *ys = malloc(65536 * sizeof(double)); uint8_t *keep = malloc(65536);
    for (int k = 0; k < 4; k++) {
        int z = Z[k]; pn = 0; ni = 0;
        uint32_t x0 = (uint32_t)(mx(lo0, z) / 4096), x1 = (uint32_t)(mx(lo1, z) / 4096), y0 = (uint32_t)(my(la1, z) / 4096), y1 = (uint32_t)(my(la0, z) / 4096);
        uint32_t nx = x1 - x0 + 1, ny = y1 - y0 + 1; size_t pts = 0;
        for (size_t e = 0; e < ne; e++) {
            int c = E[e].cls;
            if (k == 0 && !(c == 0 || c == 1)) continue;
            if (k == 1 && !(c <= 3)) continue;
            if (k == 2 && !(c <= 5 || c >= 8)) continue;
            int n = E[e].gn; if (n < 2 || n > 65535) continue;
            for (int i = 0; i < n; i++) { xs[i] = mx(G[2 * (E[e].goff + i) + 1], z); ys[i] = my(G[2 * (E[e].goff + i)], z); keep[i] = 0; }
            keep[0] = keep[n - 1] = 1; dp(xs, ys, 0, n - 1, 8.0, keep);                 /* 0.5 px */
            int m = 0; for (int i = 0; i < n; i++) if (keep[i]) { xs[m] = xs[i]; ys[m] = ys[i]; m++; }
            double bx0 = 1e18, bx1 = -1e18, by0 = 1e18, by1 = -1e18;
            for (int i = 0; i < m; i++) { if (xs[i] < bx0) bx0 = xs[i]; if (xs[i] > bx1) bx1 = xs[i]; if (ys[i] < by0) by0 = ys[i]; if (ys[i] > by1) by1 = ys[i]; }
            if ((bx1 - bx0) < 4 && (by1 - by0) < 4 && k < 3) continue;                     /* under a quarter pixel */
            for (uint32_t ty = (uint32_t)(by0 / 4096); ty <= (uint32_t)(by1 / 4096); ty++)
                for (uint32_t tx = (uint32_t)(bx0 / 4096); tx <= (uint32_t)(bx1 / 4096); tx++) {
                    if (tx < x0 || ty < y0 || tx > x1 || ty > y1) continue;
                    if (ni == icap) { icap = icap ? icap * 2 : 1 << 20; items = realloc(items, icap * sizeof(Item)); }
                    items[ni].tile = (ty - y0) * nx + (tx - x0); items[ni].off = (uint32_t)pn;
                    uint8_t h[4] = { (uint8_t)c, 0, (uint8_t)m, (uint8_t)(m >> 8) }; put(h, 4);
                    for (int i = 0; i < m; i++) { double rx = xs[i] - tx * 4096.0, ry = ys[i] - ty * 4096.0;
                        int16_t q[2] = { (int16_t)(rx < -32767 ? -32767 : rx > 32767 ? 32767 : rx), (int16_t)(ry < -32767 ? -32767 : ry > 32767 ? 32767 : ry) }; put(q, 4); }
                    items[ni].len = (uint32_t)pn - items[ni].off; ni++; pts += (size_t)m;
                }
        }
        qsort(items, ni, sizeof(Item), cmpi);
        uint32_t *idx = calloc((size_t)nx * ny + 1, 4); long base = ftell(f) + 4L * ((long)nx * ny + 1); uint32_t at = (uint32_t)base; size_t j = 0;
        for (uint32_t t = 0; t < nx * ny; t++) { idx[t] = at; while (j < ni && items[j].tile == t) { at += items[j].len; j++; } }
        idx[nx * ny] = at;
        uint32_t zh[5] = { (uint32_t)z, x0, y0, nx, ny }, io = (uint32_t)ftell(f); memcpy(hdr + 12 + 20 * k, zh, 20); memcpy(hdr + 112 + 4 * k, &io, 4);
        fwrite(idx, 4, (size_t)nx * ny + 1, f);
        for (j = 0; j < ni; j++) fwrite(pool + items[j].off, 1, items[j].len, f);
        printf("z%d: %u x %u tiles, %zu polylines, %zu points, %.1f MB\n", z, nx, ny, ni, pts, (at - io) / 1e6); fflush(stdout);
        free(idx);
    }
    fseek(f, 0, SEEK_SET); fwrite(hdr, 1, 128, f); fseek(f, 0, SEEK_END); printf("%s: %.1f MB\n", argv[2], ftell(f) / 1e6); fclose(f);
    return 0;
}
