/* BillyBEAST-NAV step 2: road graph (navextract.py) -> Contraction Hierarchies -> ROUTE.NAV for the SD card.
 *   navch GRAPHDIR OUT.NAV [witness_limit]
 * Node ids are CH ranks, highest first (see the write step); OUT.NAV.map holds old -> new ids for navq --verify.
 * CH: nodes contracted in order of (edge difference + contracted neighbours), lazy updates, witness searches limited
 * to witness_limit settled nodes (default 60). A shortcut stores only its middle node: the radio unpacks u->w via v by
 * reading v's record (arc v<-u in v's backward list, v->w in its forward list).
 *
 * ROUTE.NAV version 4 (little endian; all offsets from the file start):
 *   header 128: "BNAV" u32 ver=4 u32 N (nodes) u32 A (arcs) u32 E (edges) u32 G (geometry points) u32 nnames
 *               u32 off_blocks, blocks_size, off_edges, off_geom, off_nameidx, off_names
 *               grid major: i32 lat0 lon0 u32 cell_e6 nx ny off_cells off_list ; grid all: same
 *   node blocks: u16 nf, u16 nb, then nf forward up-arcs and nb backward up-arcs, 12 B each.  A node's handle is the byte
 *          offset of its block (from off_blocks).  Order: the 65536 highest-ranked nodes, then the rest on a Hilbert curve.
 *          arc: u32 target handle, u32 time_ds, u32 via: bit31 = original edge (bits 0-29 edge id, bit30 = the arc runs
 *          against the edge's geometry), else the shortcut's middle node (handle)
 *   edge blocks (8-aligned): u32 u, v (end node handles; geometry runs u -> v), u16 n, u8 cls, u8 dir (1 u->v allowed,
 *          2 v->u allowed), u32 name, u32 len_m, u32 time_ds, then n points (i32 lat_e6, lon_e6).  An edge is known by
 *          its block's byte offset from off_edges (arcs, grid lists).  Ordered on a Hilbert curve (midpoint).  Record
 *          and points together: the radio's FS walks the cluster chain on every seek (apps/seekt), so what is read
 *          together must lie together.  off_geom = 0.
 *   nameidx nnames x u32 (offset into names) ; names: NUL-terminated strings
 *   grids  cells nx*ny+1 x u32 (start index into list), list u32 edge ids; major = classes 0-4 and links, all = every edge
 * OUT.NAV.map: u32 per original node (navextract order) = its handle (navq --verify).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

typedef struct { uint32_t u, v, t, len, name, goff; uint16_t gn; uint8_t cls, dir; } Edge;
typedef struct { uint32_t from, to, w, via; } Arc;              /* via: bit31 original (edge | bit30 reversed), else mid */
typedef struct { uint32_t *a; uint32_t n, cap; } Vec;
static void vpush(Vec *v, uint32_t x) { if (v->n == v->cap) { v->cap = v->cap ? v->cap * 2 : 4; v->a = realloc(v->a, v->cap * 4); } v->a[v->n++] = x; }
static void vdel(Vec *v, uint32_t x) { for (uint32_t i = 0; i < v->n; i++) if (v->a[i] == x) { v->a[i] = v->a[--v->n]; return; } }

static uint32_t N, E, NA, CAPA; static Arc *arcs; static Vec *out, *in; static uint8_t *done; static uint32_t *rank_, *level;
static int32_t *lat, *lon; static Edge *edges;
static uint32_t new_arc(uint32_t f, uint32_t t, uint32_t w, uint32_t via)
{
    if (NA == CAPA) { CAPA = CAPA ? CAPA * 2 : 1 << 20; arcs = realloc(arcs, (size_t)CAPA * sizeof(Arc)); }
    arcs[NA] = (Arc){ f, t, w, via }; vpush(&out[f], NA); vpush(&in[t], NA); return NA++;
}
/* ---- witness search: Dijkstra from s over uncontracted nodes, not through x, bounded */
static uint32_t *dist, *stamp, cur_stamp; static uint32_t *heap, hn; static uint32_t *hpos;
static void hup(uint32_t i) { uint32_t x = heap[i]; while (i && dist[heap[(i - 1) / 2]] > dist[x]) { heap[i] = heap[(i - 1) / 2]; hpos[heap[i]] = i; i = (i - 1) / 2; } heap[i] = x; hpos[x] = i; }
static void hdown(uint32_t i) { uint32_t x = heap[i]; for (;;) { uint32_t c = 2 * i + 1; if (c >= hn) break; if (c + 1 < hn && dist[heap[c + 1]] < dist[heap[c]]) c++; if (dist[heap[c]] >= dist[x]) break; heap[i] = heap[c]; hpos[heap[i]] = i; i = c; } heap[i] = x; hpos[x] = i; }
static void relax(uint32_t v, uint32_t d) {
    if (stamp[v] != cur_stamp) { stamp[v] = cur_stamp; dist[v] = d; heap[hn] = v; hpos[v] = hn; hn++; hup(hn - 1); }
    else if (d < dist[v] && hpos[v] != UINT32_MAX) { dist[v] = d; hup(hpos[v]); }
}
static void witness(uint32_t s, uint32_t x, uint32_t maxd, int limit)
{
    cur_stamp++; hn = 0; relax(s, 0); int settled = 0;
    while (hn && settled < limit) {
        uint32_t u = heap[0]; heap[0] = heap[--hn]; if (hn) { hpos[heap[0]] = 0; hdown(0); } hpos[u] = UINT32_MAX; settled++;
        if (dist[u] > maxd) break;
        for (uint32_t i = 0; i < out[u].n; i++) { Arc *a = &arcs[out[u].a[i]]; if (done[a->to] || a->to == x) continue; relax(a->to, dist[u] + a->w); }
    }
}
static uint32_t wdist(uint32_t v) { return stamp[v] == cur_stamp ? dist[v] : UINT32_MAX; }
/* shortcuts needed to contract x (count only, or add them) */
static int contract(uint32_t x, int add, int limit)
{
    int sc = 0;
    for (uint32_t i = 0; i < in[x].n; i++) {
        Arc *ai = &arcs[in[x].a[i]]; uint32_t u = ai->from; if (done[u]) continue;
        uint32_t maxd = 0;
        for (uint32_t j = 0; j < out[x].n; j++) { Arc *ao = &arcs[out[x].a[j]]; if (done[ao->to] || ao->to == u) continue; if (ai->w + ao->w > maxd) maxd = ai->w + ao->w; }
        if (!maxd) continue;
        witness(u, x, maxd, limit);
        for (uint32_t j = 0; j < out[x].n; j++) {
            Arc *ao = &arcs[out[x].a[j]]; uint32_t w = ao->to; if (done[w] || w == u) continue;
            uint32_t via = ai->w + ao->w;
            if (wdist(w) <= via) continue;
            sc++;
            if (add) {                                              /* replace a longer parallel arc, or add one       */
                int found = 0;
                for (uint32_t k = 0; k < out[u].n; k++) { Arc *p = &arcs[out[u].a[k]]; if (p->to == w) { found = 1; if (p->w > via) { p->w = via; p->via = x; } break; } }
                if (!found) new_arc(u, w, via, x);
                ai = &arcs[in[x].a[i]]; ao = &arcs[out[x].a[j]];   /* arcs may have moved (realloc)                 */
            }
        }
    }
    return sc;
}
static int32_t prio(uint32_t x, int limit)
{
    int deg = 0; for (uint32_t i = 0; i < in[x].n; i++) deg += !done[arcs[in[x].a[i]].from]; for (uint32_t i = 0; i < out[x].n; i++) deg += !done[arcs[out[x].a[i]].to];
    return 2 * (contract(x, 0, limit) - deg) + (int32_t)level[x] * 1;
}
/* ---- lazy priority queue (binary heap of (prio, node)) */
static int64_t *pq; static uint32_t pqn;
static void pq_push(int32_t p, uint32_t v) { int64_t k = ((int64_t)p << 32) | v; uint32_t i = pqn++; while (i && pq[(i - 1) / 2] > k) { pq[i] = pq[(i - 1) / 2]; i = (i - 1) / 2; } pq[i] = k; }
static int64_t pq_pop(void) { int64_t top = pq[0], x = pq[--pqn]; uint32_t i = 0; for (;;) { uint32_t c = 2 * i + 1; if (c >= pqn) break; if (c + 1 < pqn && pq[c + 1] < pq[c]) c++; if (pq[c] >= x) break; pq[i] = pq[c]; i = c; } if (pqn) pq[i] = x; return top; }

static void *slurp(const char *dir, const char *f, size_t *n)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, f); FILE *fp = fopen(p, "rb"); if (!fp) { perror(p); exit(1); }
    fseek(fp, 0, SEEK_END); *n = (size_t)ftell(fp); fseek(fp, 0, SEEK_SET); void *b = malloc(*n + 1); fread(b, 1, *n, fp); fclose(fp); ((char *)b)[*n] = 0; return b;
}
static int32_t BB[4] = { 24000000, -95000000, 40000000, -78000000 };      /* Hilbert box (lat0, lon0, lat1, lon1), set in main */
static uint32_t hilbert(int32_t la, int32_t lo)                         /* 16-bit grid over BB -> 32-bit curve index */
{
    int64_t X = ((int64_t)lo - BB[1]) * 65535 / (BB[3] - BB[1] + 1), Y = ((int64_t)la - BB[0]) * 65535 / (BB[2] - BB[0] + 1);
    uint32_t x = X < 0 ? 0 : X > 65535 ? 65535 : (uint32_t)X, y = Y < 0 ? 0 : Y > 65535 ? 65535 : (uint32_t)Y, d = 0;
    for (uint32_t s = 32768; s; s >>= 1) { uint32_t rx = (x & s) > 0, ry = (y & s) > 0; d += s * s * ((3 * rx) ^ ry);
        if (!ry) { if (rx) { x = 65535 - x; y = 65535 - y; } uint32_t t = x; x = y; y = t; } }
    return d;
}
static int cmp64(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static void w32(FILE *f, uint32_t x) { fwrite(&x, 4, 1, f); }

/* grid index of edges by geometry bounding box */
static void grid(FILE *f, int major, uint32_t *hdr, uint32_t cell)
{
    int32_t la0 = 90000000, lo0 = 180000000, la1 = -90000000, lo1 = -180000000;
    for (uint32_t i = 0; i < N; i++) { if (lat[i] < la0) la0 = lat[i]; if (lat[i] > la1) la1 = lat[i]; if (lon[i] < lo0) lo0 = lon[i]; if (lon[i] > lo1) lo1 = lon[i]; }
    uint32_t nx = (uint32_t)(lo1 - lo0) / cell + 1, ny = (uint32_t)(la1 - la0) / cell + 1;
    uint32_t *cnt = calloc((size_t)nx * ny + 1, 4);
    int32_t *g = (int32_t *)0;
    extern int32_t *GEO; extern uint32_t *EH;
    for (int pass = 0; pass < 2; pass++) {
        static uint32_t *list, *pos; size_t tot = 0;
        if (pass == 1) { pos = malloc(((size_t)nx * ny + 1) * 4); for (size_t c = 0; c <= (size_t)nx * ny; c++) { pos[c] = (uint32_t)tot; tot += c < (size_t)nx * ny ? cnt[c] : 0; } list = malloc(tot * 4 + 4); memcpy(cnt, pos, ((size_t)nx * ny + 1) * 4); }
        for (uint32_t e = 0; e < E; e++) {
            Edge *d = &edges[e]; if (major && !(d->cls <= 4 || d->cls >= 8)) continue;
            int32_t a0 = 90000000, b0 = 180000000, a1 = -90000000, b1 = -180000000;
            for (uint32_t k = 0; k < d->gn; k++) { int32_t la = GEO[2 * (d->goff + k)], lo = GEO[2 * (d->goff + k) + 1];
                if (la < a0) a0 = la; if (la > a1) a1 = la; if (lo < b0) b0 = lo; if (lo > b1) b1 = lo; }
            for (uint32_t y = (uint32_t)(a0 - la0) / cell; y <= (uint32_t)(a1 - la0) / cell && y < ny; y++)
                for (uint32_t x = (uint32_t)(b0 - lo0) / cell; x <= (uint32_t)(b1 - lo0) / cell && x < nx; x++) {
                    size_t c = (size_t)y * nx + x; if (pass == 0) cnt[c]++; else list[cnt[c]++] = EH[e]; }
        }
        if (pass == 1) {
            hdr[0] = (uint32_t)la0; hdr[1] = (uint32_t)lo0; hdr[2] = cell; hdr[3] = nx; hdr[4] = ny;
            hdr[5] = (uint32_t)ftell(f); fwrite(pos, 4, (size_t)nx * ny + 1, f);
            hdr[6] = (uint32_t)ftell(f); fwrite(list, 4, tot, f);
            printf("  grid %s: %u x %u cells of %.3f deg, %zu entries\n", major ? "major" : "all", nx, ny, cell / 1e6, tot);
            free(list); free(pos);
        }
    }
    free(cnt); (void)g;
}
int32_t *GEO; uint32_t *EH;

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: navch GRAPHDIR OUT.NAV [witness_limit]\n"); return 2; }
    int limit = argc > 3 ? atoi(argv[3]) : 60; size_t n; clock_t t0 = clock();
    int32_t *nodes = slurp(argv[1], "nodes.bin", &n); N = (uint32_t)(n / 8);
    lat = malloc(N * 4); lon = malloc(N * 4); for (uint32_t i = 0; i < N; i++) { lat[i] = nodes[2 * i]; lon[i] = nodes[2 * i + 1]; }
    uint8_t *eb = slurp(argv[1], "edges.bin", &n); E = (uint32_t)(n / 28); edges = malloc(E * sizeof(Edge));
    for (uint32_t i = 0; i < E; i++) { uint8_t *p = eb + 28 * (size_t)i; uint32_t w[6]; memcpy(w, p, 24);
        edges[i] = (Edge){ w[0], w[1], w[2], w[3], w[4], w[5], (uint16_t)(p[24] | p[25] << 8), p[26], p[27] }; }
    size_t gn; GEO = slurp(argv[1], "geom.bin", &gn); size_t nn; char *names = slurp(argv[1], "names.txt", &nn);
    printf("graph: %u nodes, %u edges\n", N, E);
    BB[0] = BB[1] = 0x7fffffff; BB[2] = BB[3] = -0x7fffffff;
    for (uint32_t v = 0; v < N; v++) { if (lat[v] < BB[0]) BB[0] = lat[v]; if (lon[v] < BB[1]) BB[1] = lon[v]; if (lat[v] > BB[2]) BB[2] = lat[v]; if (lon[v] > BB[3]) BB[3] = lon[v]; }
    out = calloc(N, sizeof(Vec)); in = calloc(N, sizeof(Vec)); done = calloc(N, 1); rank_ = calloc(N, 4); level = calloc(N, 4);
    for (uint32_t i = 0; i < E; i++) {
        Edge *e = &edges[i];
        for (int d = 0; d < 2; d++) {
            if (!(e->dir & (1 << d))) continue;
            uint32_t f = d ? e->v : e->u, t = d ? e->u : e->v, via = 0x80000000u | i | (d ? 0x40000000u : 0);
            int found = 0;
            for (uint32_t k = 0; k < out[f].n; k++) { Arc *p = &arcs[out[f].a[k]]; if (p->to == t) { found = 1; if (p->w > e->t) { p->w = e->t; p->via = via; } break; } }
            if (!found) new_arc(f, t, e->t, via);
        }
    }
    uint32_t orig = NA; printf("arcs: %u\n", NA);
    dist = malloc(N * 4); stamp = calloc(N, 4); heap = malloc(N * 4); hpos = malloc(N * 4); pq = malloc((size_t)N * 2 * 8);
    for (uint32_t v = 0; v < N; v++) pq_push(prio(v, limit), v);
    uint32_t r = 0;
    while (pqn) {
        int64_t k = pq_pop(); uint32_t v = (uint32_t)k; int32_t p = (int32_t)(k >> 32);
        if (done[v]) continue;
        int32_t np = prio(v, limit);
        if (pqn && np > p && ((int64_t)np << 32 | v) > pq[0]) { pq_push(np, v); continue; }
        contract(v, 1, limit); done[v] = 1; rank_[v] = r++;
        for (uint32_t i = 0; i < in[v].n; i++) { uint32_t u = arcs[in[v].a[i]].from; if (!done[u] && level[u] < level[v] + 1) level[u] = level[v] + 1; }
        for (uint32_t i = 0; i < out[v].n; i++) { uint32_t u = arcs[out[v].a[i]].to; if (!done[u] && level[u] < level[v] + 1) level[u] = level[v] + 1; }
        if (r % 200000 == 0) { printf("  contracted %u / %u, arcs %u, %.0f s\n", r, N, NA, (double)(clock() - t0) / CLOCKS_PER_SEC); fflush(stdout); }
    }
    printf("CH: %u arcs (%u shortcuts), %.0f s\n", NA, NA - orig, (double)(clock() - t0) / CLOCKS_PER_SEC);
    /* ---- file order for few SD seeks.  Node ids: the NTOP highest-ranked nodes first (rank order: every query climbs
     * into this upper hierarchy), the rest along a Hilbert curve (the low, local part of a search stays in a few sectors).
     * Edges and their geometry along the Hilbert curve too (snapping, steps, guidance and drawing read neighbouring roads).
     * OUT.NAV.map holds old -> new node ids for navq --verify. */
    uint32_t *nid = malloc(N * 4);
    {
        uint64_t *key = malloc((size_t)N * 8); uint32_t ntop = N < 65536 ? N : 65536;
        for (uint32_t v = 0; v < N; v++) { uint32_t rk = N - 1 - rank_[v];
            key[v] = rk < ntop ? ((uint64_t)rk << 32 | v) : ((uint64_t)(0x80000000u | (hilbert(lat[v], lon[v]) >> 1)) << 32 | v); }
        qsort(key, N, 8, cmp64); for (uint32_t k = 0; k < N; k++) nid[(uint32_t)key[k]] = k; free(key);
    }
    uint32_t *rk2 = malloc(N * 4); for (uint32_t v = 0; v < N; v++) rk2[nid[v]] = rank_[v];
    uint32_t *eid = malloc(E * 4);                                         /* edges by the Hilbert index of their midpoint */
    {
        uint64_t *key = malloc((size_t)E * 8);
        for (uint32_t i = 0; i < E; i++) { uint32_t m = edges[i].goff + edges[i].gn / 2; key[i] = (uint64_t)hilbert(GEO[2 * m], GEO[2 * m + 1]) << 32 | i; }
        qsort(key, E, 8, cmp64);
        Edge *e2 = malloc(E * sizeof(Edge)); int32_t *g2 = malloc(gn); uint32_t go = 0;
        for (uint32_t k = 0; k < E; k++) { uint32_t i = (uint32_t)key[k]; eid[i] = k; e2[k] = edges[i];
            memcpy(g2 + 2 * go, GEO + 2 * (size_t)edges[i].goff, 8 * (size_t)edges[i].gn); e2[k].goff = go; go += edges[i].gn; }
        free(edges); edges = e2; free(GEO); GEO = g2; free(key);
    }
    for (uint32_t a = 0; a < NA; a++) { Arc *x = &arcs[a]; x->from = nid[x->from]; x->to = nid[x->to];
        x->via = (x->via & 0x80000000u) ? (0x80000000u | (x->via & 0x40000000u) | eid[x->via & 0x3fffffffu]) : nid[x->via]; }
    for (uint32_t i = 0; i < E; i++) { edges[i].u = nid[edges[i].u]; edges[i].v = nid[edges[i].v]; }
    { int32_t *la2 = malloc(N * 4), *lo2 = malloc(N * 4); for (uint32_t v = 0; v < N; v++) { la2[nid[v]] = lat[v]; lo2[nid[v]] = lon[v]; } free(lat); free(lon); lat = la2; lon = lo2; }
#define UP(x) (rk2[(x)->to] > rk2[(x)->from])
    /* ---- search graph: forward up-arcs at the tail, backward up-arcs at the head */
    uint32_t *nf = calloc(N, 4), *nb = calloc(N, 4);
    for (uint32_t a = 0; a < NA; a++) { Arc *x = &arcs[a]; if (UP(x)) nf[x->from]++; else nb[x->to]++; }
    /* node blocks: u16 nf, u16 nb, then nf forward + nb backward arcs (12 B).  A node is known by its block's byte offset
     * (its handle): one read gives the counts and the arcs.  Arc target / mid node / edge ends are handles. */
    uint32_t *first = malloc(N * 4); uint32_t A = 0; for (uint32_t v = 0; v < N; v++) { first[v] = A; A += nf[v] + nb[v]; }
    uint32_t *fill = calloc(N, 4); uint32_t *ar = malloc((size_t)A * 12);
    for (uint32_t a = 0; a < NA; a++) { Arc *x = &arcs[a];
        if (UP(x)) { uint32_t i = first[x->from] + fill[x->from]++; ar[3 * i] = x->to; ar[3 * i + 1] = x->w; ar[3 * i + 2] = x->via; } }
    for (uint32_t v = 0; v < N; v++) fill[v] = nf[v];
    for (uint32_t a = 0; a < NA; a++) { Arc *x = &arcs[a];
        if (!UP(x)) { uint32_t i = first[x->to] + fill[x->to]++; ar[3 * i] = x->from; ar[3 * i + 1] = x->w; ar[3 * i + 2] = x->via; } }
    uint32_t *hd = malloc(N * 4); { uint64_t o = 0; for (uint32_t v = 0; v < N; v++) { hd[v] = (uint32_t)o; o += 4 + 12ull * (nf[v] + nb[v]); }
        if (o >= 0x40000000u) { fprintf(stderr, "node blocks exceed 1 GB\n"); return 1; } }
    for (uint32_t i = 0; i < A; i++) { ar[3 * i] = hd[ar[3 * i]]; if (!(ar[3 * i + 2] & 0x80000000u)) ar[3 * i + 2] = hd[ar[3 * i + 2]]; }
    /* edge blocks: 24-byte record + its points (one read gets both); an edge is known by its block's byte offset */
    EH = malloc(E * 4); { uint64_t o = 0; for (uint32_t i = 0; i < E; i++) { EH[i] = (uint32_t)o; o += 24 + 8ull * edges[i].gn; }
        if (o >= 0x40000000u) { fprintf(stderr, "edge blocks exceed 1 GB\n"); return 1; } }
    for (uint32_t i = 0; i < A; i++) if (ar[3 * i + 2] & 0x80000000u) ar[3 * i + 2] = 0x80000000u | (ar[3 * i + 2] & 0x40000000u) | EH[ar[3 * i + 2] & 0x3fffffffu];
    for (uint32_t i = 0; i < E; i++) { edges[i].u = hd[edges[i].u]; edges[i].v = hd[edges[i].v]; }
    { char p[600]; snprintf(p, sizeof p, "%s.map", argv[2]); FILE *m = fopen(p, "wb"); for (uint32_t v = 0; v < N; v++) w32(m, hd[nid[v]]); fclose(m); }
    /* ---- write: hot part first (node blocks), then grids, edges, names, geometry */
    FILE *f = fopen(argv[2], "wb"); uint32_t hdr[32] = { 0 }; fwrite(hdr, 4, 32, f);
    uint32_t nnames = 0; for (size_t i = 0; i < nn; i++) if (names[i] == '\n') nnames++;
    hdr[1] = 4; hdr[2] = N; hdr[3] = A; hdr[4] = E; hdr[5] = (uint32_t)(gn / 8); hdr[6] = nnames;
    hdr[7] = (uint32_t)ftell(f); for (uint32_t v = 0; v < N; v++) { uint16_t c[2] = { (uint16_t)nf[v], (uint16_t)nb[v] }; fwrite(c, 2, 2, f); fwrite(ar + 3 * (size_t)first[v], 12, nf[v] + nb[v], f); }
    hdr[8] = (uint32_t)ftell(f) - hdr[7];
    grid(f, 1, hdr + 13, 100000); grid(f, 0, hdr + 20, 5000);        /* major 0.1 deg (map display), all 0.005 deg (snapping) */
    while (ftell(f) & 7) fputc(0, f);
    hdr[9] = (uint32_t)ftell(f); hdr[10] = 0;                         /* geometry sits in the edge blocks: off_geom 0 */
    for (uint32_t i = 0; i < E; i++) { Edge *e = &edges[i]; w32(f, e->u); w32(f, e->v); uint16_t g = e->gn; fwrite(&g, 2, 1, f); fputc(e->cls, f); fputc(e->dir, f);
        w32(f, e->name); w32(f, e->len); w32(f, e->t); fwrite(GEO + 2 * (size_t)e->goff, 8, e->gn, f); }
    hdr[11] = (uint32_t)ftell(f); { uint32_t o = 0, start = 0; for (size_t i = 0; i < nn; i++) if (names[i] == '\n') { w32(f, o); o += (uint32_t)(i - start) + 1; start = (uint32_t)i + 1; } }
    hdr[12] = (uint32_t)ftell(f); for (size_t i = 0; i < nn; i++) fputc(names[i] == '\n' ? 0 : names[i], f);
    memcpy(hdr, "BNAV", 4); fseek(f, 0, SEEK_SET); fwrite(hdr, 4, 32, f); long sz; fseek(f, 0, SEEK_END); sz = ftell(f); fclose(f);
    printf("%s: %.1f MB, %u nodes, %u search arcs, %u edges; %.0f s\n", argv[2], sz / 1e6, N, A, E, (double)(clock() - t0) / CLOCKS_PER_SEC);
    return 0;
}
