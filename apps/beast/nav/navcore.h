/* BillyBEAST-NAV routing core: Contraction-Hierarchies queries on ROUTE.NAV (written by navch.c), snapping a position
 * to the nearest road, unpacking shortcuts into road edges, and turn-by-turn steps.
 * Freestanding (no libc): the file is read through a callback (SD card on the radio, a FILE on the PC); memory is the
 * caller's work buffer (on the radio BEAST lends its decoder buffer while a route is computed) and the caller's edge
 * array for the result.  Route edges are stored as edge id | bit31 when driven against the edge geometry (v -> u).
 * SPDX-License-Identifier: MIT */
#ifndef BEAST_NAVCORE_H
#define BEAST_NAVCORE_H
#include <stdint.h>

typedef int (*nav_read_fn)(void *u, uint32_t off, void *buf, uint32_t n);
struct nav {
    nav_read_fn rd; void *u;
    uint32_t n, a, e, g, nnames, off_blk, blk_size, off_edges, off_geom, off_nameidx, off_names;
    int32_t gm_lat0, gm_lon0; uint32_t gm_cell, gm_nx, gm_ny, gm_cells, gm_list;          /* major roads grid */
    int32_t ga_lat0, ga_lon0; uint32_t ga_cell, ga_nx, ga_ny, ga_cells, ga_list;          /* all roads grid   */
};
struct nav_node { uint32_t arcs; uint16_t nf, nb; };     /* arcs: file offset of the first arc */
struct nav_edge { uint32_t u, v, goff; uint16_t gn; uint8_t cls, dir; uint32_t name, len, t; };
struct nav_stats { uint32_t settled, settled_f, settled_b, stalled, full, peak, cap; };
struct nav_stepper;
struct nav_route {
    const char *err; uint32_t time_ds, len_m;
    void (*emit)(void *eu, uint32_t x); void *eu;   /* receives the route edges in driving order (x = edge | bit31 reversed) */
    uint32_t nedges, sum_m;                  /* edges emitted; their full lengths                                    */
    struct nav_stepper *T;                   /* optional: steps built while the route is unpacked (nav_steps_begin first) */
    uint32_t skip_m, cut_m;                  /* metres of the first edge before the start, of the last after the end */
    uint32_t snap1_m, snap2_m;               /* distance from the positions to the roads                             */
};
struct nav_step { uint32_t at_m; uint8_t turn, cls; uint32_t name; int32_t lat, lon; };
struct nav_stepper {
    struct nav *v; struct nav_step *S; int max, ns, more, pend, cur_link, n, hprev; uint32_t at, skip, cur_name, prev; float kx;
    struct nav_edge e; int32_t la_end, lo_end;
};
static void nav_steps_edge(struct nav_stepper *T, uint32_t x);
enum { NAV_DEPART, NAV_STRAIGHT, NAV_SLIGHT_R, NAV_RIGHT, NAV_SHARP_R, NAV_SLIGHT_L, NAV_LEFT, NAV_SHARP_L, NAV_UTURN,
       NAV_RAMP_R, NAV_RAMP_L, NAV_MERGE, NAV_KEEP_R, NAV_KEEP_L, NAV_ARRIVE };
#define NAV_WORK_MIN 16384
#define NAV_NONE 0xffffffffu

static const char *nav_turn_name(int t)
{
    static const char *n[] = { "Depart", "Continue", "Slight right", "Turn right", "Sharp right", "Slight left", "Turn left",
        "Sharp left", "Make a U-turn", "Take the ramp right", "Take the ramp left", "Merge", "Keep right", "Keep left", "Arrive" };
    return t >= 0 && t <= NAV_ARRIVE ? n[t] : "?";
}
static uint32_t nav_le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int nav_open(struct nav *v, nav_read_fn rd, void *u)
{
    uint32_t h[32]; v->rd = rd; v->u = u;
    if (rd(u, 0, h, 128) || h[0] != 0x56414e42u || h[1] != 4) return -1;         /* "BNAV" version 4 */
    v->n = h[2]; v->a = h[3]; v->e = h[4]; v->g = h[5]; v->nnames = h[6];
    v->off_blk = h[7]; v->blk_size = h[8]; v->off_edges = h[9]; v->off_geom = h[10]; v->off_nameidx = h[11]; v->off_names = h[12];
    v->gm_lat0 = (int32_t)h[13]; v->gm_lon0 = (int32_t)h[14]; v->gm_cell = h[15]; v->gm_nx = h[16]; v->gm_ny = h[17]; v->gm_cells = h[18]; v->gm_list = h[19];
    v->ga_lat0 = (int32_t)h[20]; v->ga_lon0 = (int32_t)h[21]; v->ga_cell = h[22]; v->ga_nx = h[23]; v->ga_ny = h[24]; v->ga_cells = h[25]; v->ga_list = h[26];
    return 0;
}
/* a node's block: counts, and the first arcs into ab (up to NAV_ARCBUF; *got = how many) - one read */
#define NAV_ARCBUF 40
static int nav_blk(struct nav *v, uint32_t h, struct nav_node *o, uint8_t *ab, uint32_t *got)
{
    uint8_t b[4 + 12 * NAV_ARCBUF]; uint32_t want = 4 + 12 * NAV_ARCBUF;
    if (h + want > v->blk_size) want = v->blk_size - h;
    if (want < 4 || v->rd(v->u, v->off_blk + h, b, want)) return -1;
    o->nf = (uint16_t)(b[0] | b[1] << 8); o->nb = (uint16_t)(b[2] | b[3] << 8); o->arcs = v->off_blk + h + 4;
    uint32_t n = (uint32_t)o->nf + o->nb; if (n > (want - 4) / 12) n = (want - 4) / 12;
    for (uint32_t i = 0; i < 12 * n; i++) ab[i] = b[4 + i];
    *got = n; return 0;
}
/* arcs [j, j+m) of a node into ab: from the first read when there, else read */
static int nav_arcs(struct nav *v, const struct nav_node *nn, uint32_t got, uint8_t *first_ab, uint32_t j, uint32_t m, uint8_t **out, uint8_t *tmp)
{
    if (j + m <= got) { *out = first_ab + 12 * j; return 0; }
    *out = tmp; return v->rd(v->u, nn->arcs + 12u * j, tmp, 12 * m);
}
/* edge block: 24-byte record and its points (goff = index of the first point in 8-byte units from the file start, so
 * every geometry read is off_geom (0) + 8 * (goff + k)).  The first 8 points come with the record (one card read) and
 * stay in a one-edge cache that nav_pts serves. */
static struct { uint32_t off; int n; int32_t p[16]; } nav_ec = { 0xffffffffu, 0, { 0 } };
static int nav_edge_rd(struct nav *v, uint32_t i, struct nav_edge *o)
{
    uint8_t b[24 + 64]; uint32_t off = v->off_edges + i;
    if (v->rd(v->u, off, b, sizeof b)) { if (v->rd(v->u, off, b, 24)) return -1; nav_ec.off = 0xffffffffu; }
    else { nav_ec.off = off + 24; nav_ec.n = 8; for (int k = 0; k < 16; k++) nav_ec.p[k] = (int32_t)nav_le32(b + 24 + 4 * k); }
    o->u = nav_le32(b); o->v = nav_le32(b + 4); o->gn = (uint16_t)(b[8] | b[9] << 8); o->cls = b[10]; o->dir = b[11];
    o->name = nav_le32(b + 12); o->len = nav_le32(b + 16); o->t = nav_le32(b + 20); o->goff = (off + 24) / 8;
    if (nav_ec.n > o->gn) nav_ec.n = o->gn;
    return 0;
}
/* n points from point k0 of edge e (file order) into out: from the one-edge cache when there */
static int nav_pts(struct nav *v, const struct nav_edge *e, uint32_t k0, uint32_t n, int32_t *out)
{
    uint32_t a = v->off_geom + 8u * (e->goff + k0);
    if (a >= nav_ec.off && a + 8u * n <= nav_ec.off + 8u * (uint32_t)nav_ec.n) { const int32_t *q = nav_ec.p + (a - nav_ec.off) / 4; for (uint32_t k = 0; k < 2 * n; k++) out[k] = q[k]; return 0; }
    return v->rd(v->u, a, out, 8u * n);
}
/* road name id -> text (names are short; read up to on-1 bytes, stop at NUL) */
static int nav_name(struct nav *v, uint32_t id, char *o, int on)
{
    uint8_t b[4]; o[0] = 0; if (!id || id >= v->nnames || v->rd(v->u, v->off_nameidx + 4 * id, b, 4)) return 0;
    uint32_t off = v->off_names + nav_le32(b);
    if (v->rd(v->u, off, o, (uint32_t)on - 1)) { int i = 0; while (i < on - 1 && !v->rd(v->u, off + (uint32_t)i, o + i, 1) && o[i]) i++; o[i] = 0; return i > 0; }
    o[on - 1] = 0; return 1;
}
/* point k of edge e in driving order (rev: v -> u) */
static int nav_geo(struct nav *v, const struct nav_edge *e, int rev, uint32_t k, int32_t *lat, int32_t *lon)
{
    int32_t p[2]; uint32_t i = rev ? e->gn - 1u - k : k;
    if (nav_pts(v, e, i, 1, p)) return -1;
    *lat = p[0]; *lon = p[1]; return 0;
}

/* ---------------------------------------------------------------- search state in the work buffer */
struct nav_ent { uint32_t node, dist, parent; };                 /* parent: entry index or NAV_NONE                   */
struct nav_side { struct nav_ent *e; uint16_t *heap, *ix; uint32_t cap, hmask, n, hn; };
#define NAV_NONE16 0xffffu
static uint32_t nav_hash(uint32_t x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
static uint32_t nav_find(struct nav_side *s, uint32_t node)       /* entry index or NAV_NONE */
{
    uint32_t i = nav_hash(node) & s->hmask;
    while (s->ix[i] != NAV_NONE16) { if (s->e[s->ix[i]].node == node) return s->ix[i]; i = (i + 1) & s->hmask; }
    return NAV_NONE;
}
static void nav_hup(struct nav_side *s, uint32_t i)
{
    uint16_t x = s->heap[i];
    while (i && s->e[s->heap[(i - 1) / 2]].dist > s->e[x].dist) { s->heap[i] = s->heap[(i - 1) / 2]; i = (i - 1) / 2; }
    s->heap[i] = x;
}
static uint32_t nav_pop(struct nav_side *s)
{
    uint32_t top = s->heap[0], i = 0; uint16_t x = s->heap[--s->hn];
    if (!s->hn) return top;
    for (;;) { uint32_t c = 2 * i + 1; if (c >= s->hn) break; if (c + 1 < s->hn && s->e[s->heap[c + 1]].dist < s->e[s->heap[c]].dist) c++;
        if (s->e[s->heap[c]].dist >= s->e[x].dist) break;
        s->heap[i] = s->heap[c]; i = c; }
    s->heap[i] = x; return top;
}
/* reach 'node' at distance d from entry p: 0, or -1 when this side is full */
static int nav_relax(struct nav_side *s, uint32_t node, uint32_t d, uint32_t p)
{
    uint32_t i = nav_hash(node) & s->hmask;
    while (s->ix[i] != NAV_NONE16 && s->e[s->ix[i]].node != node) i = (i + 1) & s->hmask;
    if (s->ix[i] == NAV_NONE16) {
        if (s->n >= s->cap) return -1;
        uint32_t k = s->n++; s->ix[i] = (uint16_t)k; s->e[k].node = node; s->e[k].dist = d; s->e[k].parent = p;
        s->heap[s->hn++] = (uint16_t)k; nav_hup(s, s->hn - 1); return 0;
    }
    struct nav_ent *x = &s->e[s->ix[i]];
    if (d < x->dist) {
        x->dist = d; x->parent = p;
        for (uint32_t j = 0; j < s->hn; j++) if (s->heap[j] == s->ix[i]) { nav_hup(s, j); break; }
    }
    return 0;
}
/* bidirectional upward search with stall-on-demand.  Returns the best distance, NAV_NONE if none; *mf / *mb meeting entries */
static uint32_t nav_search(struct nav *v, const uint32_t *src, const uint32_t *sd, int ns, const uint32_t *dst, const uint32_t *dd, int nd,
                           uint8_t *work, uint32_t wsize, struct nav_side *F, struct nav_side *B, uint32_t *mf, uint32_t *mb, struct nav_stats *st)
{
    /* per side: entries (12 B) + heap (2 B) + a 16-bit hash index of H slots, nh a power of two */
    uint32_t half = (wsize / 2) & ~3u, nh = 64; while (nh * 4 <= half / 3 && nh < 65536) nh *= 2;   /* index <= 1/3 */
    uint32_t cap = (half - 2 * nh) / 14; if (cap > nh * 3 / 4) cap = nh * 3 / 4; if (cap > 65000) cap = 65000;
    uint8_t *p = work;
    for (int k = 0; k < 2; k++) {
        struct nav_side *s = k ? B : F; s->cap = cap; s->hmask = nh - 1; s->n = 0; s->hn = 0; uint8_t *q = p;
        s->e = (struct nav_ent *)(void *)q; q += 12 * cap; s->heap = (uint16_t *)(void *)q; q += 2 * cap;
        s->ix = (uint16_t *)(void *)q; for (uint32_t i = 0; i < nh; i++) s->ix[i] = NAV_NONE16;
        p += half;
    }
    st->settled_f = st->settled_b = st->stalled = st->full = 0;
    for (int i = 0; i < ns; i++) nav_relax(F, src[i], sd[i], NAV_NONE);
    for (int i = 0; i < nd; i++) nav_relax(B, dst[i], dd[i], NAV_NONE);
    uint32_t best = NAV_NONE; *mf = *mb = NAV_NONE;
    uint8_t ab[12 * NAV_ARCBUF], tb[12 * NAV_ARCBUF];
    for (;;) {
        uint32_t df = F->hn ? F->e[F->heap[0]].dist : NAV_NONE, db = B->hn ? B->e[B->heap[0]].dist : NAV_NONE;
        if (df >= best) { F->hn = 0; df = NAV_NONE; }
        if (db >= best) { B->hn = 0; db = NAV_NONE; }
        if (df == NAV_NONE && db == NAV_NONE) break;
        int side = df <= db ? 0 : 1;
        struct nav_side *s = side ? B : F, *o = side ? F : B;
        uint32_t k = nav_pop(s); struct nav_ent cur = s->e[k];
        uint32_t om = nav_find(o, cur.node);
        if (om != NAV_NONE && cur.dist + o->e[om].dist < best) { best = cur.dist + o->e[om].dist; *mf = side ? om : k; *mb = side ? k : om; }
        struct nav_node nn; uint32_t got; if (nav_blk(v, cur.node, &nn, ab, &got)) break;
        /* stall-on-demand: an arc of the opposite list (for the forward side: from a higher node into this one) that
         * reaches this node more cheaply from an entry of this side means it is not on a shortest up-path */
        uint32_t sfirst = side ? 0 : nn.nf, scnt = side ? nn.nf : nn.nb, stalled = 0;
        uint32_t ofirst = side ? nn.nf : 0, ocnt = side ? nn.nb : nn.nf;
        for (uint32_t j = 0; j < scnt && !stalled; j += NAV_ARCBUF) {
            uint32_t m = scnt - j < NAV_ARCBUF ? scnt - j : NAV_ARCBUF; uint8_t *pa;
            if (nav_arcs(v, &nn, got, ab, sfirst + j, m, &pa, tb)) break;
            for (uint32_t q = 0; q < m; q++) { uint32_t x = nav_find(s, nav_le32(pa + 12 * q));
                if (x != NAV_NONE && s->e[x].dist + nav_le32(pa + 12 * q + 4) < cur.dist) { stalled = 1; break; } }
        }
        if (stalled) { st->stalled++; continue; }
        for (uint32_t j = 0; j < ocnt; j += NAV_ARCBUF) {
            uint32_t m = ocnt - j < NAV_ARCBUF ? ocnt - j : NAV_ARCBUF; uint8_t *pa;
            if (nav_arcs(v, &nn, got, ab, ofirst + j, m, &pa, tb)) break;
            for (uint32_t q = 0; q < m; q++)
                if (nav_relax(s, nav_le32(pa + 12 * q), cur.dist + nav_le32(pa + 12 * q + 4), k)) st->full = 1;
        }
        if (side) st->settled_b++; else st->settled_f++;
    }
    st->cap = cap; st->settled = st->settled_f + st->settled_b; st->peak = F->n > B->n ? F->n : B->n;
    return best;
}
/* plain node-to-node query (verification) */
static uint32_t nav_route_nodes(struct nav *v, uint32_t s, uint32_t t, uint8_t *work, uint32_t wsize, struct nav_stats *st)
{
    struct nav_side F, B; uint32_t mf, mb, z = 0;
    return nav_search(v, &s, &z, 1, &t, &z, 1, work, wsize, &F, &B, &mf, &mb, st);
}

/* ---------------------------------------------------------------- unpacking a CH arc a -> b into road edges */
static void nav_put(struct nav *v, struct nav_route *R, uint32_t x)
{
    if (R->T) { if (!R->nedges) R->T->skip = R->skip_m; nav_steps_edge(R->T, x); R->sum_m = R->T->at + R->skip_m; }
    else { struct nav_edge e; if (!nav_edge_rd(v, x & 0x7fffffffu, &e)) R->sum_m += e.len; }
    R->nedges++; if (R->emit) R->emit(R->eu, x);
}
/* the 'via' of the arc from 'node' to 'target' (fwd: node's forward list, else its backward list) of weight w */
static int nav_arc_via(struct nav *v, uint32_t node, int fwd, uint32_t target, uint32_t w, uint32_t *via)
{
    struct nav_node nn; uint8_t ab[12 * NAV_ARCBUF], tb[12 * NAV_ARCBUF], *pa; uint32_t got;
    if (nav_blk(v, node, &nn, ab, &got)) return -1;
    uint32_t first = fwd ? 0 : nn.nf, cnt = fwd ? nn.nf : nn.nb;
    for (uint32_t j = 0; j < cnt; j += NAV_ARCBUF) {
        uint32_t m = cnt - j < NAV_ARCBUF ? cnt - j : NAV_ARCBUF;
        if (nav_arcs(v, &nn, got, ab, first + j, m, &pa, tb)) return -1;
        for (uint32_t q = 0; q < m; q++) if (nav_le32(pa + 12 * q) == target && nav_le32(pa + 12 * q + 4) == w) { *via = nav_le32(pa + 12 * q + 8); return 0; }
    }
    return -1;
}
static int nav_unpack(struct nav *v, uint32_t a, uint32_t b, uint32_t w, uint32_t via, struct nav_route *R)
{
    struct { uint32_t a, b, w, via; } stk[48]; int sp; uint8_t ab[12 * NAV_ARCBUF], tb[12 * NAV_ARCBUF];
    stk[0].a = a; stk[0].b = b; stk[0].w = w; stk[0].via = via; sp = 1;
    while (sp) {
        sp--; uint32_t xa = stk[sp].a, xb = stk[sp].b, xw = stk[sp].w, xv = stk[sp].via;
        if (xv & 0x80000000u) { nav_put(v, R, (xv & 0x3fffffffu) | (xv & 0x40000000u ? 0x80000000u : 0)); continue; }
        struct nav_node nm; uint32_t got; uint8_t *pa; if (nav_blk(v, xv, &nm, ab, &got)) return -1;
        uint32_t c1 = NAV_NONE, w1 = 0, c2 = NAV_NONE, w2 = 0, tot = (uint32_t)nm.nf + nm.nb;
        /* a -> m is in m's backward list (target a); m -> b in its forward list (target b) */
        for (uint32_t j = 0; j < tot; j += NAV_ARCBUF) {
            uint32_t n = tot - j < NAV_ARCBUF ? tot - j : NAV_ARCBUF;
            if (nav_arcs(v, &nm, got, ab, j, n, &pa, tb)) return -1;
            for (uint32_t q = 0; q < n; q++) {
                uint32_t t = nav_le32(pa + 12 * q);
                if (j + q >= nm.nf && t == xa) { c1 = nav_le32(pa + 12 * q + 8); w1 = nav_le32(pa + 12 * q + 4); }
                if (j + q < nm.nf && t == xb) { c2 = nav_le32(pa + 12 * q + 8); w2 = nav_le32(pa + 12 * q + 4); }
            }
        }
        if (c1 == NAV_NONE || c2 == NAV_NONE || w1 + w2 != xw || sp + 2 > 48) return -1;
        stk[sp].a = xv; stk[sp].b = xb; stk[sp].w = w2; stk[sp].via = c2; sp++;          /* second half, popped last */
        stk[sp].a = xa; stk[sp].b = xv; stk[sp].w = w1; stk[sp].via = c1; sp++;
    }
    return 0;
}

/* ---------------------------------------------------------------- snapping a position to the nearest road edge */
struct nav_snap { uint32_t edge; float frac; uint32_t dist_m; };
static float nav_cos(float x) { float x2 = x * x; return 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56))); }
static float nav_sqrt(float x) { return x > 0 ? __builtin_sqrtf(x) : 0; }
/* nearest road edge: cells of the 'all' grid are scanned outwards; a cell is skipped once its rectangle lies farther
 * away than the best edge found (every edge is listed in all cells its bounding box touches, so this is exact) */
static void nav_snap_edge(struct nav *v, uint32_t e, int32_t lat, int32_t lon, float kx, float *best, struct nav_snap *o)
{
    struct nav_edge ed; if (nav_edge_rd(v, e, &ed) || ed.gn < 2) return;
    int32_t pts[2 * 32]; float along = 0, bd = 1e30f, bal = 0, px0 = 0, py0 = 0;
    for (uint32_t k0 = 0; k0 < ed.gn; k0 += 32) {
        uint32_t n = ed.gn - k0 < 32 ? ed.gn - k0 : 32;
        if (nav_pts(v, &ed, k0, n, pts)) return;
        for (uint32_t k = 0; k < n; k++) {
            float x1 = (float)(pts[2 * k + 1] - lon) * kx, y1 = (float)(pts[2 * k] - lat);
            if (k0 + k > 0) {
                float sx = x1 - px0, sy = y1 - py0, l2 = sx * sx + sy * sy, t = l2 > 0 ? -(px0 * sx + py0 * sy) / l2 : 0;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                float qx = px0 + t * sx, qy = py0 + t * sy, d = qx * qx + qy * qy, seg = nav_sqrt(l2);
                if (d < bd) { bd = d; bal = along + t * seg; }
                along += seg;
            }
            px0 = x1; py0 = y1;
        }
    }
    if (along > 0 && bd < *best) { *best = bd; o->edge = e; o->frac = bal / along; }
}
#define NAV_SNAP_RINGS 8                                          /* 8 x 0.005 deg: about 4 km */
static int nav_snap_pt(struct nav *v, int32_t lat, int32_t lon, struct nav_snap *o)
{
    float kx = nav_cos((float)lat * 1.745329e-8f), best = 1e30f; o->edge = NAV_NONE; o->frac = 0;
    int32_t cs = (int32_t)v->ga_cell;
    int cy = (int)((lat - v->ga_lat0) / cs), cx = (int)((lon - v->ga_lon0) / cs);
    for (int ring = 0; ring <= NAV_SNAP_RINGS; ring++) {
        float rb = (float)(ring - 1) * (float)cs * kx; if (ring > 1 && rb * rb >= best) break;     /* whole ring too far */
        for (int dy = -ring; dy <= ring; dy++) for (int dx = -ring; dx <= ring; dx++) {
            if (dy != -ring && dy != ring && dx != -ring && dx != ring) continue;          /* perimeter only */
            int y = cy + dy, x = cx + dx; if (y < 0 || x < 0 || y >= (int)v->ga_ny || x >= (int)v->ga_nx) continue;
            int32_t ya = v->ga_lat0 + y * cs, xa = v->ga_lon0 + x * cs;                        /* cell rectangle distance */
            float ddy = (float)(lat < ya ? ya - lat : lat > ya + cs ? lat - ya - cs : 0);
            float ddx = (float)(lon < xa ? xa - lon : lon > xa + cs ? lon - xa - cs : 0) * kx;
            if (ddy * ddy + ddx * ddx >= best) continue;
            uint32_t c = (uint32_t)y * v->ga_nx + (uint32_t)x; uint8_t r8[8];
            if (v->rd(v->u, v->ga_cells + 4 * c, r8, 8)) continue;
            uint32_t r0 = nav_le32(r8), r1 = nav_le32(r8 + 4); uint8_t ids[4 * 64];
            for (uint32_t i = r0; i < r1; i += 64) {
                uint32_t m = r1 - i < 64 ? r1 - i : 64; if (v->rd(v->u, v->ga_list + 4 * i, ids, 4 * m)) break;
                for (uint32_t q = 0; q < m; q++) nav_snap_edge(v, nav_le32(ids + 4 * q), lat, lon, kx, &best, o);
            }
        }
    }
    if (o->edge == NAV_NONE) return -1;
    o->dist_m = (uint32_t)(nav_sqrt(best) * 0.11119f);
    return 0;
}

/* ---------------------------------------------------------------- route between two positions */
static int nav_route(struct nav *v, int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, uint8_t *work, uint32_t wsize, struct nav_route *R, struct nav_stats *st)
{
    struct nav_snap a, b; struct nav_edge ea, eb; struct nav_side F, B;
    R->err = 0; R->time_ds = R->len_m = R->nedges = R->sum_m = R->skip_m = R->cut_m = 0; st->settled = st->full = st->peak = 0;
    if (wsize < NAV_WORK_MIN) { R->err = "work buffer too small"; return -1; }
    if (nav_snap_pt(v, la1, lo1, &a) || nav_edge_rd(v, a.edge, &ea)) { R->err = "start: no road within 4 km"; return -1; }
    if (nav_snap_pt(v, la2, lo2, &b) || nav_edge_rd(v, b.edge, &eb)) { R->err = "destination: no road within 4 km"; return -1; }
    R->snap1_m = a.dist_m; R->snap2_m = b.dist_m;
    /* same edge, driving direction allowed: no search */
    if (a.edge == b.edge && ((b.frac >= a.frac && (ea.dir & 1)) || (b.frac < a.frac && (ea.dir & 2)))) {
        int rev = b.frac < a.frac; float f = rev ? a.frac - b.frac : b.frac - a.frac;
        R->len_m = (uint32_t)(f * (float)ea.len); R->time_ds = (uint32_t)(f * (float)ea.t);
        R->skip_m = (uint32_t)((rev ? 1 - a.frac : a.frac) * (float)ea.len); R->cut_m = ea.len - R->skip_m - R->len_m;
        nav_put(v, R, a.edge | (rev ? 0x80000000u : 0)); return 0;
    }
    uint32_t sn[2], sd[2], tn[2], td[2]; int ns = 0, nt = 0;
    if (ea.dir & 1) { sn[ns] = ea.v; sd[ns++] = (uint32_t)((1 - a.frac) * (float)ea.t); }      /* drive u -> v to v    */
    if (ea.dir & 2) { sn[ns] = ea.u; sd[ns++] = (uint32_t)(a.frac * (float)ea.t); }             /* drive v -> u to u    */
    if (eb.dir & 1) { tn[nt] = eb.u; td[nt++] = (uint32_t)(b.frac * (float)eb.t); }             /* enter at u, to point */
    if (eb.dir & 2) { tn[nt] = eb.v; td[nt++] = (uint32_t)((1 - b.frac) * (float)eb.t); }
    uint32_t mf, mb, best = nav_search(v, sn, sd, ns, tn, td, nt, work, wsize, &F, &B, &mf, &mb, st);
    if (best == NAV_NONE) { R->err = st->full ? "search memory full" : "no route between these roads"; return -1; }
    R->time_ds = best;
    /* first edge: from the start point to the root node of the forward chain */
    uint32_t r = mf; while (F.e[r].parent != NAV_NONE) r = F.e[r].parent;
    int rev1 = !(F.e[r].node == ea.v && (ea.dir & 1));
    R->skip_m = (uint32_t)((rev1 ? 1 - a.frac : a.frac) * (float)ea.len); nav_put(v, R, a.edge | (rev1 ? 0x80000000u : 0));
    /* forward chain: reverse the parent links in place, then walk from the root to the meeting node */
    uint32_t prev = NAV_NONE, cur = mf;
    while (cur != NAV_NONE) { uint32_t nx = F.e[cur].parent; F.e[cur].parent = prev; prev = cur; cur = nx; }
    for (cur = r; F.e[cur].parent != NAV_NONE; cur = F.e[cur].parent) {
        uint32_t nx = F.e[cur].parent;
        uint32_t w = F.e[nx].dist - F.e[cur].dist, via;
        if (nav_arc_via(v, F.e[cur].node, 1, F.e[nx].node, w, &via) || nav_unpack(v, F.e[cur].node, F.e[nx].node, w, via, R)) { R->err = "unpack"; return -1; }
    }
    /* backward chain: already in driving order */
    for (cur = mb; B.e[cur].parent != NAV_NONE; cur = B.e[cur].parent) {
        uint32_t nx = B.e[cur].parent;
        uint32_t w = B.e[cur].dist - B.e[nx].dist, via;
        if (nav_arc_via(v, B.e[nx].node, 0, B.e[cur].node, w, &via) || nav_unpack(v, B.e[cur].node, B.e[nx].node, w, via, R)) { R->err = "unpack"; return -1; }
    }
    int rev2 = !(B.e[cur].node == eb.u && (eb.dir & 1));
    nav_put(v, R, b.edge | (rev2 ? 0x80000000u : 0)); R->cut_m = (uint32_t)((rev2 ? b.frac : 1 - b.frac) * (float)eb.len);
    R->len_m = R->sum_m > R->skip_m + R->cut_m ? R->sum_m - R->skip_m - R->cut_m : 0;
    return 0;
}

/* ---------------------------------------------------------------- turn-by-turn steps */
static int nav_atan2d(float y, float x)                          /* degrees, -180..180 (error < 0.3 deg) */
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a;
    if (ax < 1e-9f && ay < 1e-9f) return 0;
    float z = ax > ay ? ay / ax : ax / ay;
    a = z * (45.0f - (z - 1) * (14.03f + 3.79f * z));
    if (ay > ax) a = 90 - a;
    if (x < 0) a = 180 - a;
    if (y < 0) a = -a;
    return (int)(a + (a < 0 ? -0.5f : 0.5f));
}
/* headings (deg, 0 = east, counter-clockwise) of an edge at its start and its end in driving order, each measured over
 * ~20 m of geometry so that dense points near the junction do not dominate; also its first / last point.
 * At most two reads: the first and the last 8 points. */
struct nav_eg { int hs, he; int32_t la0, lo0, la1, lo1; };
static int nav_hd(const int32_t *p, int n, int from_end, float kx)            /* p: n points in file order */
{
    int k0 = from_end ? n - 1 : 0, st = from_end ? -1 : 1, k1 = k0 + st;
    while (k1 + st >= 0 && k1 + st < n) { float dy = (float)(p[2 * k1] - p[2 * k0]), dx = (float)(p[2 * k1 + 1] - p[2 * k0 + 1]) * kx;
        if (dx * dx + dy * dy > 180.0f * 180.0f) break; k1 += st; }
    return nav_atan2d((float)(p[2 * k1] - p[2 * k0]), (float)(p[2 * k1 + 1] - p[2 * k0 + 1]) * kx);   /* direction k0 -> k1 */
}
static int nav_edge_geo(struct nav *v, const struct nav_edge *e, int rev, float kx, struct nav_eg *g)
{
    int32_t a[16], b[16]; int n = e->gn < 8 ? e->gn : 8;
    if (e->gn < 2 || nav_pts(v, e, 0, (uint32_t)n, a)) return -1;
    if (e->gn > 8) { if (nav_pts(v, e, e->gn - 8u, 8, b)) return -1; } else for (int i = 0; i < 2 * n; i++) b[i] = a[i];
    int hf = nav_hd(a, n, 0, kx), hb = nav_hd(b, n, 1, kx);                    /* file start (outward), file end (outward) */
    /* driving u -> v: start heading = hf; end heading = hb + 180.  Reversed: start = hb, end = hf + 180 */
    int hs = rev ? hb : hf, he = (rev ? hf : hb) + 180; if (he > 180) he -= 360;
    g->hs = hs; g->he = he;
    if (!rev) { g->la0 = a[0]; g->lo0 = a[1]; g->la1 = b[2 * n - 2]; g->lo1 = b[2 * n - 1]; }
    else      { g->la0 = b[2 * n - 2]; g->lo0 = b[2 * n - 1]; g->la1 = a[0]; g->lo1 = a[1]; }
    return 0;
}
static int nav_is_link(int c) { return c >= 8; }
/* same road under another name?  "I 20" / "I 20 Tom Murphy Freeway", "US 11;US 78;AL 4 1st Avenue North" / "US 11 1st
 * Avenue North": route numbers (letters, space, digits at the start of each ';' part) in common, or one name inside the other */
static int nav_refs(const char *s, char r[4][12])
{
    int n = 0;
    while (*s && n < 4) {
        while (*s == ' ') s++;
        const char *p = s; int i = 0;
        while (*p >= 'A' && *p <= 'Z' && i < 5) r[n][i++] = *p++;
        if (i && *p == ' ' && p[1] >= '0' && p[1] <= '9') { r[n][i++] = ' '; p++; while (((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z')) && i < 11) r[n][i++] = *p++;
            if (*p == ';' || *p == ' ' || !*p) { r[n][i] = 0; n++; } }
        while (*s && *s != ';') s++; if (*s) s++;
    }
    return n;
}
static int nav_streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int nav_contains(const char *h, const char *n)
{
    if (!*n) return 0;
    for (; *h; h++) { const char *a = h, *b = n; while (*b && *a == *b) a++, b++; if (!*b) return 1; }
    return 0;
}
static int nav_same_road(struct nav *v, uint32_t n1, uint32_t n2)
{
    if (n1 == n2) return 1; if (!n1 || !n2) return 0;
    char a[64], b[64], ra[4][12], rb[4][12]; nav_name(v, n1, a, sizeof a); nav_name(v, n2, b, sizeof b);
    int na = nav_refs(a, ra), nb = nav_refs(b, rb);
    for (int i = 0; i < na; i++) for (int j = 0; j < nb; j++) if (nav_streq(ra[i], rb[j])) return 1;
    return nav_contains(a, b) || nav_contains(b, a);
}
/* turn list, built while the route edges arrive (nav_route's emit can feed it directly):
 *   nav_steps_begin(&T, nav, S, max, skip_m); nav_steps_edge(&T, x) for every edge; nav_steps_end(&T, len_m) -> count.
 * A step is made where the road changes, at real turns, ramps and merges.  When S fills up, the remaining steps are
 * dropped (T.more set): the radio re-plans from where it is once it passes the last one. */
static void nav_steps_begin(struct nav_stepper *T, struct nav *v, struct nav_step *S, int max, uint32_t skip_m)
{
    T->v = v; T->S = S; T->max = max; T->ns = 0; T->more = 0; T->pend = -1; T->n = 0; T->at = 0; T->skip = skip_m; T->kx = 1;
}
static void nav_steps_edge(struct nav_stepper *T, uint32_t x)
{
    struct nav *v = T->v; struct nav_step *S = T->S; struct nav_edge f; struct nav_eg g;
    if (nav_edge_rd(v, x & 0x7fffffffu, &f)) return;
    if (!T->n) { int32_t la[2]; if (nav_pts(v, &f, 0, 1, la) == 0) T->kx = nav_cos((float)la[0] * 1.745329e-8f); }
    if (nav_edge_geo(v, &f, (int)(x >> 31), T->kx, &g)) { g.hs = g.he = 0; g.la0 = g.la1 = g.lo0 = g.lo1 = 0; }
    int link = nav_is_link(f.cls);
    if (!T->n++) {
        if (T->max > 0) { S[0].at_m = 0; S[0].turn = NAV_DEPART; S[0].name = f.name; S[0].cls = f.cls; S[0].lat = g.la0; S[0].lon = g.lo0; T->ns = 1; }
        T->cur_name = f.name; T->cur_link = link; T->at = f.len > T->skip ? f.len - T->skip : 0;
        T->e = f; T->prev = x; T->hprev = g.he; T->la_end = g.la1; T->lo_end = g.lo1; return;
    }
    if (T->pend >= 0 && !link) { if (f.name) S[T->pend].name = f.name; T->pend = -1; }      /* a ramp is named after where it leads */
    int turn = -1, gen = 0;
    int d = g.hs - T->hprev; while (d > 180) d -= 360; while (d < -180) d += 360;          /* + = left (counter-clockwise) */
    int a = d < 0 ? -d : d, renamed = f.name != T->cur_name && f.name && !nav_same_road(v, f.name, T->cur_name);
    if (!T->cur_link && link) { if (a >= 50) gen = 1; else turn = d > 0 ? NAV_RAMP_L : NAV_RAMP_R; }
    else if (T->cur_link && !link) { if (f.cls <= 1 && a < 45) turn = NAV_MERGE; else gen = 1; }
    else if (link) { if (a >= 40) gen = 1; }
    else if (renamed || a >= 50) gen = 1;
    if (gen) turn = a < 20 ? (renamed ? NAV_STRAIGHT : -1) : a < 45 ? (d < 0 ? NAV_KEEP_R : NAV_KEEP_L)
                  : a < 120 ? (d < 0 ? NAV_RIGHT : NAV_LEFT) : a < 165 ? (d < 0 ? NAV_SHARP_R : NAV_SHARP_L) : NAV_UTURN;
    if (f.name && (!link || !T->cur_name)) T->cur_name = f.name;
    T->cur_link = link;
    int ns = T->ns;
    /* the merge / continue at the end of a ramp onto the road it was announced for is not a separate step */
    if (turn >= 0 && (turn == NAV_MERGE || turn == NAV_STRAIGHT) && ns > 1 && T->at - S[ns - 1].at_m < 3000 &&
        (S[ns - 1].turn == NAV_RAMP_R || S[ns - 1].turn == NAV_RAMP_L || S[ns - 1].turn == NAV_KEEP_R || S[ns - 1].turn == NAV_KEEP_L ||
         S[ns - 1].turn == NAV_RIGHT || S[ns - 1].turn == NAV_LEFT) && nav_same_road(v, S[ns - 1].name, f.name)) turn = -1;
    if (turn >= 0 && ns == 1 && T->at < 40 && nav_same_road(v, S[0].name, f.name)) turn = -1;   /* a jog right after the start */
    if (turn >= 0) {
        if (ns >= T->max - 1) T->more = 1;
        else {
            if (ns > 1 && S[ns - 1].turn == NAV_STRAIGHT && S[ns - 1].at_m + 30 > T->at) ns--;    /* fold a tiny jog */
            if (ns > 1 && !S[ns - 1].name && (S[ns - 1].turn == NAV_RAMP_R || S[ns - 1].turn == NAV_RAMP_L)) S[ns - 1].name = f.name;
            S[ns].at_m = T->at; S[ns].turn = (uint8_t)turn; S[ns].name = f.name; S[ns].cls = f.cls; S[ns].lat = g.la0; S[ns].lon = g.lo0;
            if (link) T->pend = ns;
            T->ns = ns + 1;
        }
    }
    T->at += f.len; T->e = f; T->prev = x; T->hprev = g.he; T->la_end = g.la1; T->lo_end = g.lo1;
}
static int nav_steps_end(struct nav_stepper *T, uint32_t len_m)
{
    if (!T->n || T->ns >= T->max) return T->ns;
    struct nav_step *s = &T->S[T->ns++]; s->at_m = len_m; s->turn = NAV_ARRIVE; s->name = 0; s->cls = 0; s->lat = T->la_end; s->lon = T->lo_end;
    return T->ns;
}
#endif
