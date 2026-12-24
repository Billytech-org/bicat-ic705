/* BillyBEAST-NAV search on SEARCH.NAV (navsearch.py): towns, ZIP codes, points of interest by name or category,
 * streets and house-number addresses (TIGER ranges, interpolated). Freestanding: reads through a callback; ~3 KB stack.
 *   ns_query(&S, "123 main st, huntsville", mylat, mylon, hits, 8)   ->  number of hits, nearest / best first
 * Query forms: "fuel" (category: nearest), "Huntsville", "35801", "Waffle House", "Main St", "Main St, Athens",
 * "123 Main St", "123 Main St, Huntsville", "123 Main St 35801", "123 Main St Huntsville" (town found by trying splits).
 * SPDX-License-Identifier: MIT */
#ifndef BEAST_NAVSEARCH_H
#define BEAST_NAVSEARCH_H
#include <stdint.h>
#ifndef NAV_OVL
#define NAV_OVL                                                      /* BEAST: section(".ovl") - the search runs from NAV.OVL */
#endif

typedef int (*ns_read_fn)(void *u, uint32_t off, void *buf, uint32_t n);
struct nsearch {
    ns_read_fn rd; void *u;
    uint32_t nrec, off_rec, off_text, off_rng, nrng; int32_t gla0, glo0; uint32_t gcell, gnx, gny, gcells, gpoi, npoi;
};
struct ns_hit { uint8_t type, cat, exact, pad; int32_t lat, lon; uint32_t dist_m, house; char text[56]; };
enum { NS_PLACE = 1, NS_POI = 2, NS_STREET = 3, NS_ZIP = 4, NS_ADDR = 5 };

static uint32_t ns_le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int ns_open(struct nsearch *s, ns_read_fn rd, void *u)
{
    uint8_t h[60]; s->rd = rd; s->u = u;
    if (rd(u, 0, h, 60) || h[0] != 'B' || h[1] != 'S' || h[2] != 'R' || h[3] != 'C') return -1;
    s->nrec = ns_le32(h + 8); s->off_rec = ns_le32(h + 12); s->off_text = ns_le32(h + 16); s->off_rng = ns_le32(h + 20); s->nrng = ns_le32(h + 24);
    s->gla0 = (int32_t)ns_le32(h + 28); s->glo0 = (int32_t)ns_le32(h + 32); s->gcell = ns_le32(h + 36); s->gnx = ns_le32(h + 40); s->gny = ns_le32(h + 44);
    s->gcells = ns_le32(h + 48); s->gpoi = ns_le32(h + 52); s->npoi = ns_le32(h + 56);
    return 0;
}

/* ---------------------------------------------------------------- normalising (as navsearch.py norm) */
static const char *const NS_ABBR[][2] = { {"STREET","ST"},{"AVENUE","AVE"},{"ROAD","RD"},{"DRIVE","DR"},{"BOULEVARD","BLVD"},
    {"LANE","LN"},{"COURT","CT"},{"CIRCLE","CIR"},{"PLACE","PL"},{"PARKWAY","PKWY"},{"HIGHWAY","HWY"},{"TRAIL","TRL"},
    {"TERRACE","TER"},{"NORTH","N"},{"SOUTH","S"},{"EAST","E"},{"WEST","W"},{"NORTHEAST","NE"},{"NORTHWEST","NW"},
    {"SOUTHEAST","SE"},{"SOUTHWEST","SW"},{"COUNTY","CO"},{"MOUNT","MT"},{"FORT","FT"},{"EXPRESSWAY","EXPY"},{"FREEWAY","FWY"},
    {"POINT","PT"},{"SQUARE","SQ"},{"CROSSING","XING"},{"RIDGE","RDG"},{"CREEK","CRK"},{"COVE","CV"},{"MOUNTAIN","MTN"},
    {"CENTER","CTR"},{"PLAZA","PLZ"},{"HEIGHTS","HTS"},{"SPRINGS","SPGS"},{"LAKE","LK"},{"VALLEY","VLY"},{"HOLLOW","HOLW"},
    {"ALLEY","ALY"},{"BRIDGE","BRG"},{"CR","CO RD"},{"STATE","ST"},{"ROUTE","RTE"},{"SAINT","ST"},{"INTERSTATE","I"} };
static int ns_streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
/* text -> normalised words in out (upper case, single spaces); returns length */
NAV_OVL static int ns_norm(const char *in, char *out, int on)
{
    int o = 0; char w[24];
    while (*in) {
        int n = 0;
        while (*in) { char c = *in; if (c >= 'a' && c <= 'z') c -= 32; if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) break; in++; }
        while (*in) { char c = *in; if (c >= 'a' && c <= 'z') c -= 32; if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) break; if (n < 23) w[n++] = c; in++; }
        if (!n) break; w[n] = 0;
        const char *r = w; for (unsigned k = 0; k < sizeof NS_ABBR / sizeof NS_ABBR[0]; k++) if (ns_streq(w, NS_ABBR[k][0])) { r = NS_ABBR[k][1]; break; }
        if (o && o < on - 1) out[o++] = ' ';
        while (*r && o < on - 1) out[o++] = *r++;
    }
    out[o] = 0; return o;
}

/* ---------------------------------------------------------------- records */
struct ns_rec { char key[36]; uint8_t type, cat; int32_t lat, lon; uint32_t text, rng, nrng; };
static int ns_rec_rd(struct nsearch *s, uint32_t i, struct ns_rec *r)
{
    uint8_t b[64]; if (s->rd(s->u, s->off_rec + 64u * i, b, 64)) return -1;
    for (int k = 0; k < 36; k++) r->key[k] = (char)b[k]; r->key[35] = 0;
    r->type = b[36]; r->cat = b[37]; r->lat = (int32_t)ns_le32(b + 40); r->lon = (int32_t)ns_le32(b + 44);
    r->text = ns_le32(b + 48); r->rng = ns_le32(b + 52); r->nrng = ns_le32(b + 56); return 0;
}
NAV_OVL static int ns_cmp_prefix(const char *key, const char *p)          /* <0 key before p, 0 key starts with p, >0 after */
{
    while (*p) { if (!*key || (uint8_t)*key < (uint8_t)*p) return -1; if ((uint8_t)*key > (uint8_t)*p) return 1; key++; p++; }
    return 0;
}
static uint32_t ns_lower(struct nsearch *s, const char *p)        /* first record whose key is >= p (prefix order) */
{
    uint32_t lo = 0, hi = s->nrec; char k[36];
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2; if (s->rd(s->u, s->off_rec + 64u * mid, k, 36)) return s->nrec; k[35] = 0;
        if (ns_cmp_prefix(k, p) < 0) lo = mid + 1; else hi = mid;
    }
    return lo;
}
static float ns_cos(float x) { float x2 = x * x; return 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30)); }
NAV_OVL static uint32_t ns_dist(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)        /* metres (flat earth: fine for ranking) */
{
    float dy = (float)(la2 - la1) * 0.11119f, dx = (float)(lo2 - lo1) * 0.11119f * ns_cos((float)la1 * 1.745329e-8f);
    float d2 = dx * dx + dy * dy; return d2 > 0 ? (uint32_t)__builtin_sqrtf(d2) : 0;
}
/* keep the best maxh hits: exact matches first, then by distance */
static void ns_cp(struct ns_hit *d, const struct ns_hit *s_)        /* no memcpy in a freestanding app */
{
    uint32_t *a = (uint32_t *)(void *)d; const uint32_t *b = (const uint32_t *)(const void *)s_;
    for (unsigned k = 0; k < sizeof *d / 4; k++) a[k] = b[k];
}
NAV_OVL static void ns_keep(struct ns_hit *hits, int *n, int maxh, const struct ns_hit *h)
{
    int i = *n;
    if (i == maxh) { struct ns_hit *w = &hits[maxh - 1]; if (w->exact > h->exact || (w->exact == h->exact && w->dist_m <= h->dist_m)) return; i = maxh - 1; } else (*n)++;
    while (i > 0 && (hits[i - 1].exact < h->exact || (hits[i - 1].exact == h->exact && hits[i - 1].dist_m > h->dist_m))) { ns_cp(&hits[i], &hits[i - 1]); i--; }
    ns_cp(&hits[i], h);
}
static void ns_text(struct nsearch *s, uint32_t off, char *o, int on)
{
    o[0] = 0; if (!off || s->rd(s->u, off, o, (uint32_t)on - 1)) { int i = 0; while (off && i < on - 1 && !s->rd(s->u, off + (uint32_t)i, o + i, 1) && o[i]) i++; o[i < on ? i : on - 1] = 0; return; }
    o[on - 1] = 0;
}
/* records with key prefix p (exact: key == p); types: bitmask of 1 << type; anchor point for distances */
NAV_OVL static int ns_scan(struct nsearch *s, const char *p, uint32_t types, int32_t ala, int32_t alo, struct ns_hit *hits, int *n, int maxh, int limit)
{
    uint32_t i = ns_lower(s, p); int seen = 0, pl = 0; while (p[pl]) pl++;
    uint8_t b[64 * 16];
    for (; i < s->nrec && seen < limit; i += 16) {
        uint32_t m = s->nrec - i < 16 ? s->nrec - i : 16; if (s->rd(s->u, s->off_rec + 64u * i, b, 64 * m)) break;
        for (uint32_t q = 0; q < m; q++, seen++) {
            const uint8_t *r = b + 64 * q; char k[36]; for (int j = 0; j < 36; j++) k[j] = (char)r[j]; k[35] = 0;
            if (ns_cmp_prefix(k, p)) return seen;
            if (!(types & (1u << r[36]))) continue;
            struct ns_hit h; h.type = r[36]; h.cat = r[37]; h.exact = (uint8_t)(k[pl] == 0); h.lat = (int32_t)ns_le32(r + 40); h.lon = (int32_t)ns_le32(r + 44);
            h.dist_m = ns_dist(ala, alo, h.lat, h.lon); h.house = ns_le32(r + 52); h.pad = 0;      /* house: range index for streets */
            if (h.type == NS_PLACE && h.exact) h.dist_m /= (uint32_t)(5 - r[37]);                      /* cities before hamlets */
            *(uint32_t *)(void *)h.text = ns_le32(r + 48); *(uint32_t *)(void *)(h.text + 4) = ns_le32(r + 56);   /* text off, nrng */
            ns_keep(hits, n, maxh, &h);
        }
    }
    return seen;
}
/* house number on a street record: interpolated position, 1 found / 0 not (nearest number given) */
static int ns_house(struct nsearch *s, uint32_t r0, uint32_t nr, uint32_t num, int32_t *la, int32_t *lo)
{
    uint8_t b[24 * 16]; uint32_t best = 0xffffffffu;
    for (uint32_t i = 0; i < nr && i < 2000; i += 16) {
        uint32_t m = nr - i < 16 ? nr - i : 16; if (s->rd(s->u, s->off_rng + 24u * (r0 + i), b, 24 * m)) break;
        for (uint32_t q = 0; q < m; q++) {
            const uint8_t *g = b + 24 * q; uint32_t f = ns_le32(g), t = ns_le32(g + 4), par = f >> 31; f &= 0x7fffffffu;
            uint32_t a = f < t ? f : t, z = f < t ? t : f;
            int32_t la1 = (int32_t)ns_le32(g + 8), lo1 = (int32_t)ns_le32(g + 12), la2 = (int32_t)ns_le32(g + 16), lo2 = (int32_t)ns_le32(g + 20);
            if (num >= a && num <= z && (!par || (num & 1) == (f & 1))) {
                float x = z > a ? (float)(num - f) / (float)((int32_t)t - (int32_t)f) : 0.5f; if (x < 0) x = -x;
                *la = la1 + (int32_t)((float)(la2 - la1) * x); *lo = lo1 + (int32_t)((float)(lo2 - lo1) * x); return 1;
            }
            uint32_t d = num < a ? a - num : num - z;
            if (d < best) { best = d; *la = (num < a ? (f <= t ? la1 : la2) : (f <= t ? la2 : la1)); *lo = (num < a ? (f <= t ? lo1 : lo2) : (f <= t ? lo2 : lo1)); }
        }
    }
    return 0;
}

/* category words -> poi category (navsearch.py poi_cat) */
static int ns_category(const char *q)
{
    static const struct { const char *w; uint8_t c; } C[] = { {"FUEL",1},{"GAS",1},{"GAS STATION",1},{"FOOD",2},{"RESTAURANT",2},{"EAT",2},
        {"COFFEE",3},{"CAFE",3},{"HOTEL",4},{"MOTEL",4},{"LODGING",4},{"HOSPITAL",5},{"ER",5},{"PHARMACY",6},{"DRUGSTORE",6},
        {"POLICE",7},{"GROCERY",9},{"SUPERMARKET",9},{"CAMPING",10},{"CAMPGROUND",10},{"REST AREA",11},{"REST STOP",11},{"ATM",12},
        {"BANK",12},{"CHARGING",13},{"EV",13},{"EV CHARGING",13},{"FIRE ST",14},{"FIRE STATION",14},{"AIRPORT",15},{"MUSEUM",16},{"SIGHTS",16} };
    for (unsigned i = 0; i < sizeof C / sizeof C[0]; i++) if (ns_streq(q, C[i].w)) return C[i].c;
    return 0;
}
static int ns_cat_search(struct nsearch *s, int cat, int32_t la, int32_t lo, struct ns_hit *hits, int maxh)
{
    int n = 0; int cy = (la - s->gla0) / (int32_t)s->gcell, cx = (lo - s->glo0) / (int32_t)s->gcell; uint8_t b[16 * 32];
    for (int ring = 0; ring <= 6; ring++) {
        if (n == maxh && hits[n - 1].dist_m < (uint32_t)(ring - 1) * 9000u) break;         /* the rest is farther */
        for (int dy = -ring; dy <= ring; dy++) for (int dx = -ring; dx <= ring; dx++) {
            if (dy != -ring && dy != ring && dx != -ring && dx != ring) continue;
            int y = cy + dy, x = cx + dx; if (y < 0 || x < 0 || y >= (int)s->gny || x >= (int)s->gnx) continue;
            uint8_t c8[8]; if (s->rd(s->u, s->gcells + 4u * ((uint32_t)y * s->gnx + (uint32_t)x), c8, 8)) continue;
            uint32_t a = ns_le32(c8), z = ns_le32(c8 + 4);
            for (uint32_t i = a; i < z; i += 32) {
                uint32_t m = z - i < 32 ? z - i : 32; if (s->rd(s->u, s->gpoi + 16u * i, b, 16 * m)) break;
                for (uint32_t q = 0; q < m; q++) { const uint8_t *p = b + 16 * q; if (p[0] != cat) continue;
                    struct ns_hit h; h.type = NS_POI; h.cat = (uint8_t)cat; h.exact = 0; h.pad = 0; h.lat = (int32_t)ns_le32(p + 4); h.lon = (int32_t)ns_le32(p + 8);
                    h.dist_m = ns_dist(la, lo, h.lat, h.lon); h.house = 0; *(uint32_t *)(void *)h.text = ns_le32(p + 12); *(uint32_t *)(void *)(h.text + 4) = 0;
                    ns_keep(hits, &n, maxh, &h); }
            }
        }
    }
    return n;
}
/* town (or ZIP) -> anchor point; 0 when unknown */
static int ns_town(struct nsearch *s, const char *t, int32_t mla, int32_t mlo, int32_t *la, int32_t *lo)
{
    struct ns_hit h[1]; int n = 0;
    ns_scan(s, t, (1u << NS_PLACE) | (1u << NS_ZIP), mla, mlo, h, &n, 1, 200);
    if (!n || !h[0].exact) return 0;
    *la = h[0].lat; *lo = h[0].lon; return 1;
}
NAV_OVL static int ns_query(struct nsearch *s, const char *q, int32_t mla, int32_t mlo, struct ns_hit *hits, int maxh)
{
    char main_[64], town[40], nq[64]; int n = 0, i = 0, j = 0;
    while (q[i] && q[i] != ',' && j < 63) main_[j++] = q[i++]; main_[j] = 0; j = 0;
    if (q[i] == ',') { i++; while (q[i] && j < 39) town[j++] = q[i++]; } town[j] = 0;
    ns_norm(main_, nq, sizeof nq); char nt[40]; ns_norm(town, nt, sizeof nt);
    if (!nq[0]) return 0;
    int cat = ns_category(nq);
    if (cat && !nt[0]) n = ns_cat_search(s, cat, mla, mlo, hits, maxh);
    if (n) goto texts;
    /* house number? */
    uint32_t num = 0; const char *st = nq;
    if (nq[0] >= '0' && nq[0] <= '9') { const char *p = nq; while (*p >= '0' && *p <= '9') num = num * 10 + (uint32_t)(*p++ - '0');
        if (*p == ' ' && p[1]) st = p + 1; else num = 0; }
    int32_t ala = mla, alo = mlo; int anchored = 0;
    if (nt[0]) anchored = ns_town(s, nt, mla, mlo, &ala, &alo);
    char sk[64]; int sl = 0; while (st[sl] && sl < 63) { sk[sl] = st[sl]; sl++; } sk[sl] = 0;
    if (!nt[0]) {                                     /* "123 Main St Huntsville": try the last words as the town */
        for (int cut = sl; cut > 0 && !anchored; cut--) {
            if (sk[cut] != ' ' && sk[cut] != 0) continue;
            if (cut == sl) continue;
            int32_t tla, tlo; if (ns_town(s, sk + cut + 1, mla, mlo, &tla, &tlo)) { char x[64]; int k; for (k = 0; k < cut; k++) x[k] = sk[k]; x[k] = 0;
                struct ns_hit t1[1]; int tn = 0; ns_scan(s, x, 1u << NS_STREET, tla, tlo, t1, &tn, 1, 50);
                if (tn && t1[0].exact) { sk[cut] = 0; ala = tla; alo = tlo; anchored = 1; } }
        }
    }
    if (num) {
        struct ns_hit G[8]; int g = 0; ns_scan(s, sk, 1u << NS_STREET, ala, alo, G, &g, 8, 600);
        for (int k = 0; k < g; k++) {
            uint32_t r0 = G[k].house, nr = *(uint32_t *)(void *)(G[k].text + 4); int32_t la = G[k].lat, lo = G[k].lon;
            int ok = ns_house(s, r0, nr, num, &la, &lo);
            if (!ok && !G[k].exact) continue;
            G[k].type = NS_ADDR; G[k].lat = la; G[k].lon = lo; G[k].house = num; G[k].exact = (uint8_t)(G[k].exact + ok); G[k].pad = (uint8_t)ok;   /* pad: number found */
            G[k].dist_m = ns_dist(ala, alo, la, lo); ns_keep(hits, &n, maxh, &G[k]);
        }
    } else n = 0, ns_scan(s, sk, 0x3eu, ala, alo, hits, &n, maxh, 800);
    for (int k = 0; k < n; k++) hits[k].dist_m = ns_dist(mla, mlo, hits[k].lat, hits[k].lon);   /* from you: not the anchor, not the rank score */
texts:
    for (int k = 0; k < n; k++) {                    /* display line: "123 " + text */
        uint32_t off = *(uint32_t *)(void *)hits[k].text; char *o = hits[k].text; int at = 0;
        if (hits[k].type == NS_ADDR) { char t[12]; int tn = 0; uint32_t v = hits[k].house; do { t[tn++] = (char)('0' + v % 10); v /= 10; } while (v); while (tn) o[at++] = t[--tn]; o[at++] = ' '; }
        ns_text(s, off, o + at, (int)sizeof hits[k].text - at);
        if (hits[k].type == NS_ADDR && !hits[k].pad && at + 2 < (int)sizeof hits[k].text) { int e = 0; while (o[e]) e++; if (e < (int)sizeof hits[k].text - 3) { o[e] = ' '; o[e + 1] = '?'; o[e + 2] = 0; } }
    }
    return n;
}
#endif
