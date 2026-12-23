/* BillyBEAST-NAV host query: route on ROUTE.NAV exactly as the radio will (small seeks + reads, counted).
 *   navq ROUTE.NAV LAT1 LON1 LAT2 LON2 [workKB]   route, time, distance, reads, turn list (workKB: radio work buffer)
 *   navq ROUTE.NAV --verify GRAPHDIR [pairs]       CH vs plain Dijkstra on the original graph, random node pairs
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "navcore.h"

static FILE *F; static long nreads, nbytes, nmiss, nseekfar; static uint32_t lastblk;
/* simulated radio block cache (NAVQ_CACHE=blocks of 512 B, LRU): nmiss = SD sector reads, nseekfar = jumps > 1 MB */
static int ncache; static uint32_t cblk[256], cage[256], clock_;
static void touch(uint32_t b)
{
    clock_++; for (int i = 0; i < ncache; i++) if (cblk[i] == b) { cage[i] = clock_; return; }
    nmiss++; if (b > lastblk + 2048 || b + 2048 < lastblk) nseekfar++; lastblk = b;
    int o = 0; for (int i = 1; i < ncache; i++) if (cage[i] < cage[o]) o = i;
    if (ncache) { cblk[o] = b; cage[o] = clock_; }
}
/* simulated radio FS (FatFs-like, measured with apps/seekt): a forward seek walks the cluster chain from the handle's
 * position, a backward seek from the file start.  32 KB clusters, 0.25 us per chain entry, 0.3 ms per FAT sector
 * (128 entries) and per data read.  NAVQ_FDS=n: n handles, chosen by file section (as the radio's rt_rd does). */
static int nfds = 1; static uint32_t fdpos[8], secstart[8]; static int nsec; static double simms;
static const char *fdmap;                                       /* NAVQ_MAP: handle per section, e.g. "01122" */
static int fd_for(uint32_t off) { int k = 0; for (int i = 0; i < nsec; i++) if (off >= secstart[i]) k = i; if (fdmap) return fdmap[k] - '0'; return nfds <= 1 ? 0 : k % nfds; }
static void simread(uint32_t off, uint32_t n)
{
    int f = fd_for(off); uint32_t p = fdpos[f] >> 15, o = off >> 15, walk = o >= p ? o - p : o;
    simms += walk * 0.00025 + (walk + 127) / 128 * 0.3 + 0.3; fdpos[f] = off + n;
}
static int rd(void *u, uint32_t off, void *buf, uint32_t n)
{
    (void)u; nreads++; nbytes += n; for (uint32_t b = off / 512; b <= (off + n - 1) / 512; b++) touch(b); simread(off, n);
    fseek(F, off, SEEK_SET); return (int)fread(buf, 1, n, F) == (int)n ? 0 : -1;
}

static uint32_t kept[50000], nk; static void keep(void *u, uint32_t x) { (void)u; if (nk < 50000) kept[nk++] = x; }
static void fmt_time(char *o, uint32_t ds) { uint32_t m = (ds + 300) / 600; sprintf(o, "%u h %02u min", m / 60, m % 60); }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: navq ROUTE.NAV LAT1 LON1 LAT2 LON2 | --verify GRAPHDIR [pairs]\n"); return 2; }
    F = fopen(argv[1], "rb"); if (!F) { perror(argv[1]); return 1; }
    if (getenv("NAVQ_CACHE")) { ncache = atoi(getenv("NAVQ_CACHE")); if (ncache > 256) ncache = 256; for (int i = 0; i < 256; i++) cblk[i] = 0xffffffffu; }
    static uint8_t work[256 * 1024]; uint32_t wsz = 34 * 1024;
    struct nav N_; if (nav_open(&N_, rd, 0)) { fprintf(stderr, "not a ROUTE.NAV\n"); return 1; }
    if (getenv("NAVQ_FDS")) nfds = atoi(getenv("NAVQ_FDS"));
    fdmap = getenv("NAVQ_MAP"); if (fdmap) { nfds = 0; for (const char *q = fdmap; *q; q++) if (*q - '0' + 1 > nfds) nfds = *q - '0' + 1; }
    { uint32_t h[32]; fseek(F, 0, SEEK_SET); if (fread(h, 4, 32, F) == 32) { /* sections in file order: top blocks, low blocks, grids, edge blocks, names */
        secstart[0] = 0; secstart[1] = h[7] + 8 * 1024 * 1024; secstart[2] = h[18]; secstart[3] = h[9]; secstart[4] = h[11]; nsec = 5; } }
    if (!strcmp(argv[2], "--verify")) {
        /* plain Dijkstra on the original graph (edges.bin) between random nodes, compared with nav_route_nodes */
        char p[512]; snprintf(p, sizeof p, "%s/edges.bin", argv[3]); FILE *fe = fopen(p, "rb"); fseek(fe, 0, SEEK_END); long n = ftell(fe); fseek(fe, 0, SEEK_SET);
        uint32_t E = (uint32_t)(n / 28), V = N_.n; uint8_t *eb = malloc(n); fread(eb, 1, n, fe); fclose(fe);
        uint32_t *deg = calloc(V + 1, 4), *adj, *wt;
        for (uint32_t i = 0; i < E; i++) { uint32_t *w = (uint32_t *)(eb + 28 * (size_t)i); uint8_t d = eb[28 * (size_t)i + 27]; if (d & 1) deg[w[0]]++; if (d & 2) deg[w[1]]++; }
        uint32_t *st = malloc((V + 1) * 4); st[0] = 0; for (uint32_t v = 0; v < V; v++) st[v + 1] = st[v] + deg[v];
        adj = malloc(st[V] * 4); wt = malloc(st[V] * 4); memset(deg, 0, V * 4);
        for (uint32_t i = 0; i < E; i++) { uint32_t *w = (uint32_t *)(eb + 28 * (size_t)i); uint8_t d = eb[28 * (size_t)i + 27];
            if (d & 1) { adj[st[w[0]] + deg[w[0]]] = w[1]; wt[st[w[0]] + deg[w[0]]++] = w[2]; }
            if (d & 2) { adj[st[w[1]] + deg[w[1]]] = w[0]; wt[st[w[1]] + deg[w[1]]++] = w[2]; } }
        uint32_t *dist = malloc(V * 4), *heap = malloc(V * 8 * 2); int pairs = argc > 4 ? atoi(argv[4]) : 50, ok = 0, unreach = 0, nfull = 0; long rsum = 0, smax = 0; uint32_t pmax = 0, capx = 0; if (argc > 5) wsz = (uint32_t)atoi(argv[5]) * 1024;
        uint32_t *nid = malloc(V * 4); { char q[600]; snprintf(q, sizeof q, "%s.map", argv[1]); FILE *m = fopen(q, "rb"); if (!m || fread(nid, 4, V, m) != V) { fprintf(stderr, "need %s\n", q); return 1; } fclose(m); }
        srand(7);
        for (int k = 0; k < pairs; k++) {
            uint32_t s = (uint32_t)(((uint64_t)rand() * rand()) % V), t = (uint32_t)(((uint64_t)rand() * rand()) % V);
            for (uint32_t v = 0; v < V; v++) dist[v] = UINT32_MAX;
            uint64_t *h = (uint64_t *)heap; uint32_t hn = 0; dist[s] = 0; h[hn++] = s;
            while (hn) {                                            /* simple binary heap of (dist<<32 | node)        */
                uint64_t x = h[0]; h[0] = h[--hn]; for (uint32_t i = 0;;) { uint32_t c = 2 * i + 1; if (c >= hn) break; if (c + 1 < hn && h[c + 1] < h[c]) c++; if (h[c] >= h[i]) break; uint64_t tmp = h[c]; h[c] = h[i]; h[i] = tmp; i = c; }
                uint32_t u = (uint32_t)x, du = (uint32_t)(x >> 32); if (du > dist[u]) continue; if (u == t) break;
                for (uint32_t e = st[u]; e < st[u + 1]; e++) { uint32_t v = adj[e], nd = du + wt[e]; if (nd < dist[v]) { dist[v] = nd; uint32_t i = hn++; h[i] = (uint64_t)nd << 32 | v; while (i && h[(i - 1) / 2] > h[i]) { uint64_t tmp = h[i]; h[i] = h[(i - 1) / 2]; h[(i - 1) / 2] = tmp; i = (i - 1) / 2; } } }
            }
            nreads = 0; struct nav_stats sx; uint32_t ch = nav_route_nodes(&N_, nid[s], nid[t], work, wsz, &sx); if (sx.full) nfull++; if (sx.peak > pmax) pmax = sx.peak; capx = sx.cap;
            if (dist[t] == UINT32_MAX) { unreach++; if (ch == UINT32_MAX) ok++; continue; }
            if (ch == dist[t]) ok++; else printf("  MISMATCH %u -> %u: CH %u, Dijkstra %u\n", s, t, ch, dist[t]);
            rsum += nreads; if (sx.settled > smax) smax = sx.settled;
        }
        printf("verify (%u KB work): %d / %d pairs equal (%d unreachable), mean %.0f reads per query, max %ld settled, peak %u of %u entries/side, %d hit memory limit\n", wsz / 1024, ok, pairs, unreach, (double)rsum / (pairs - unreach > 0 ? pairs - unreach : 1), smax, pmax, capx, nfull);
        return ok == pairs ? 0 : 1;
    }
    int32_t la1 = (int32_t)(atof(argv[2]) * 1e6), lo1 = (int32_t)(atof(argv[3]) * 1e6), la2 = (int32_t)(atof(argv[4]) * 1e6), lo2 = (int32_t)(atof(argv[5]) * 1e6);
    if (argc > 6) wsz = (uint32_t)atoi(argv[6]) * 1024;
    static struct nav_step S[400]; struct nav_stepper T; nav_steps_begin(&T, &N_, S, 400, 0);
    struct nav_route R = { 0 }; R.emit = keep; R.T = &T; struct nav_stats sx; nreads = 0; nbytes = 0;
    if (nav_route(&N_, la1, lo1, la2, lo2, work, wsz, &R, &sx)) { printf("no route (%s)\n", R.err); return 1; }
    char t[32]; fmt_time(t, R.time_ds);
    printf("route: %.1f mi (%.1f km), %s; %u road segments; settled %u + %u (stalled %u, peak %u/side), %ld reads, %.1f KB read, %ld sector misses (%ld far) with %d x 512 B cache; radio FS model %.1f s with %d handle(s); snapped %u m / %u m\n",
           R.len_m / 1609.344, R.len_m / 1000.0, t, R.nedges, sx.settled_f, sx.settled_b, sx.stalled, sx.peak, nreads, nbytes / 1024.0, nmiss, nseekfar, ncache, simms / 1000, nfds, R.snap1_m, R.snap2_m);
    nreads = 0; int ns = nav_steps_end(&T, R.len_m);
    for (int i = 0; i < ns; i++) { char nm[64]; nav_name(&N_, S[i].name, nm, sizeof nm);
        printf("  %6.1f mi  %-20s %s\n", S[i].at_m / 1609.344, nav_turn_name(S[i].turn), nm); }
    printf("steps: %d, %ld reads\n", ns, nreads);
    return 0;
}
