/* BillyBEAST-NAV on the radio: road routing (nav/navcore.h on ROUTE.NAV), turn-by-turn guidance, voice prompts
 * (VOICE.PAK), the route line on the map and a SIM drive.  Included by beast.c after its helpers.
 *   ROUTE.NAV  road graph + Contraction Hierarchies (apps/beast/nav: navextract.py, navch.c) - car, AL / MS / TN / GA first
 *   VOICE.PAK  prompt clips (nav/mkvoice.py, Piper TTS), 8 kHz mu-law; voice= in BEAST.CFG (0 off, 1 on)
 * Memory: the route search borrows the decoder's 34 KB state (APRS receive pauses for the second or two it takes); the
 * route's road edges (up to RT_EDGES per leg) sit in the heap after struct db; a longer route is re-planned on the way.
 * SPDX-License-Identifier: MIT */
#include "nav/navcore.h"
#include "nav/navsearch.h"

#define RT_EDGES 1024
#define RT_STEPS 40
#define RT_PL 160                                                  /* map line points cached */
#define OSM_CREDIT "(c) OpenStreetMap contributors"              /* ODbL 4.3: shown wherever the card's road data is */
static struct {
    int fd, fdb, ok, tried;                                       /* ROUTE.NAV: fd = node blocks (route search only), fdb = the rest */
    struct nav N;
    int active, arrived, more, sim, err_shown;
    int32_t dla, dlo;                                             /* destination */
    uint32_t *e, ne, cap;                                         /* route edges (heap) */
    uint32_t len_m, time_ds, skip_m, t_route, calc_ms, reads;
    struct nav_step S[RT_STEPS]; int ns, steps_more;
    uint32_t cur; int32_t cur_at, pos_m; int off_cnt, next, said; uint32_t off_m;
    char msg[56];
    int32_t pl[2 * RT_PL]; uint16_t pe[RT_PL]; int npl; uint32_t pl_cur;   /* map line: points, their route edge */
    float sim_m; uint32_t sim_t;
} RT = { .fd = -1, .fdb = -1 };
static int g_rate = 8000;
static uint32_t rt_drain;

static int rt_rd(void *u, uint32_t off, void *buf, uint32_t n)
{
    (void)u; RT.reads++;
    if ((RT.reads & 7) == 0) bicat_input_get(0);                    /* "still reading input": B-ICAT ends a full-screen
                                                                       grab after 3 s without (input.c), e.g. a slow card */
    if ((RT.reads & 31) == 0 && in_frame) { int16_t ab[128]; while (icap_audio_read(ab, 128) > 0) rt_drain++; }   /* route search: drain RX */
    /* two handles on the same file: the card's FS walks the cluster chain from a handle's position (forward) or from the
     * file start (backward) on every seek, so the node blocks and the edge blocks each get their own (apps/seekt) */
    int fd = (RT.fd >= 0 && off >= RT.N.off_blk && off < RT.N.off_blk + RT.N.blk_size) ? RT.fd : RT.fdb;
    if (bicat_f_seek(fd, off) < 0) return -1;
    return icap_read(fd, buf, n) == (int)n ? 0 : -1;
}
static int rt_open(void)
{
    if (RT.ok) return 1;
    if (RT.tried) return 0;
    RT.tried = 1; RT.fd = -1; RT.fdb = icap_open("ROUTE.NAV", ICAP_O_READ);
    if (RT.fdb < 0) return 0;
    if (nav_open(&RT.N, rt_rd, 0)) { icap_close(RT.fdb); RT.fdb = -1; return 0; }
    uint8_t *h = icap_heap(); uint32_t hs = icap_heap_size(), o = ((uint32_t)sizeof(struct db) + 7u) & ~7u;
    if (hs < o + 64 * 4) { icap_close(RT.fdb); RT.fdb = -1; return 0; }
    RT.e = (uint32_t *)(void *)(h + o); RT.cap = (hs - o) / 4; if (RT.cap > RT_EDGES) RT.cap = RT_EDGES;
    RT.ok = 1; return 1;
}

/* road names: 8-entry cache (the NAV page shows the same few names every redraw) */
static uint32_t nc_clock;                                          /* NC: D->NC_ (beast.c struct db) */
static const char *rt_name(uint32_t id)
{
    if (!id) return "";
    int o = 0; nc_clock++;
    for (int i = 0; i < 8; i++) { if (NC[i].id == id && NC[i].s[0]) { NC[i].age = nc_clock; return NC[i].s; } if (NC[i].age < NC[o].age) o = i; }
    NC[o].id = id; NC[o].age = nc_clock; if (!nav_name(&RT.N, id, NC[o].s, sizeof NC[o].s)) NC[o].s[0] = 0;
    for (char *q = NC[o].s; *q; q++) if (*q == ';') *q = '/';                  /* "US 11;US 78" -> "US 11/US 78" */
    return NC[o].s;
}

/* ---------------------------------------------------------------- voice prompts: queue of clips, played from the card */
#define VQ 10
static struct { int fd; uint32_t off[VQ], len[VQ]; int n, i; uint32_t pos; } VO = { .fd = -1 };
static int vo_find(const char *key, uint32_t *off, uint32_t *len)
{
    if (VO.fd < 0) { VO.fd = icap_open("VOICE.PAK", ICAP_O_READ); if (VO.fd < 0) return -1; }
    uint8_t h[16]; if (bicat_f_seek(VO.fd, 0) < 0 || icap_read(VO.fd, h, 16) != 16 || h[0] != 'B' || h[1] != 'V') return -1;
    uint32_t n = h[8] | h[9] << 8; uint8_t b[20 * 16];
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t m = n - i < 16 ? n - i : 16; if (icap_read(VO.fd, b, 20 * m) != (int)(20 * m)) return -1;
        for (uint32_t k = 0; k < m; k++) { const char *q = (const char *)b + 20 * k; int j = 0; while (j < 12 && key[j] && q[j] == key[j]) j++;
            if ((j == 12 || !key[j]) && (j == 12 || !q[j])) { *off = nav_le32(b + 20 * k + 12); *len = nav_le32(b + 20 * k + 16); return 0; } }
    }
    return -1;
}
static void say(const char *key)
{
    if (!voice_on || VO.n >= VQ) return;
    uint32_t o, l; if (vo_find(key, &o, &l)) return;
    VO.off[VO.n] = o; VO.len[VO.n] = l; VO.n++;
}
static void say_num(uint32_t n)                                    /* 0..999 as US route numbers: 459 = four fifty-nine */
{
    char k[8];
    if (n >= 100) { k[0] = 'n'; pu(k + 1, n / 100); say(k); n %= 100; if (!n) { say("hundred"); return; } if (n < 10) say("oh"); }
    if (n < 20) { k[0] = 'n'; pu(k + 1, n); say(k); return; }
    k[0] = 'n'; pu(k + 1, n / 10 * 10); say(k); if (n % 10) { pu(k + 1, n % 10); say(k); }
}
static void say_ref(uint32_t name)                                 /* "onto Interstate twenty" from the road's first route number */
{
    char nm[64], r[4][12]; if (!nav_name(&RT.N, name, nm, sizeof nm)) return;
    int n = nav_refs(nm, r); if (!n) return;
    char *s = r[0], pfx[6]; int i = 0; while (s[i] && s[i] != ' ' && i < 5) { pfx[i] = s[i]; i++; } pfx[i] = 0;
    uint32_t num = 0; const char *q = s + i + 1; if (s[i] != ' ' || *q < '0' || *q > '9') return; while (*q >= '0' && *q <= '9') num = num * 10 + (uint32_t)(*q++ - '0');
    if (num > 999) return;
    static const char *const P[] = { "I", "US", "AL", "MS", "TN", "GA", "SR", "CR" }; const char *key = "rHWY";
    char kb[8]; for (int j = 0; j < 8; j++) if (streq(pfx, P[j])) { kb[0] = 'r'; ps(kb + 1, P[j]); key = kb; break; }
    say("onto"); say(key); say_num(num);
}
static void voice_pump(void)
{
    if (!VO.n) return;
    if (VO.fd < 0) { VO.n = 0; return; }
    int room = bicat_spk_room(); uint8_t u[256]; int16_t pcm[256];
    while (room >= 256 && VO.i < VO.n) {
        uint32_t left = VO.len[VO.i] - VO.pos, m = left < 256 ? left : 256;
        if (!m) { VO.i++; VO.pos = 0; continue; }
        if (bicat_f_seek(VO.fd, VO.off[VO.i] + VO.pos) < 0 || icap_read(VO.fd, u, m) != (int)m) { VO.n = 0; break; }
        for (uint32_t k = 0; k < m; k++) {                         /* G.711 mu-law -> 16 bit */
            uint8_t c = (uint8_t)~u[k]; int e = (c >> 4) & 7, t = ((c & 0x0f) << 3) + 0x84; t <<= e; pcm[k] = (int16_t)((c & 0x80) ? 0x84 - t : t - 0x84);
        }
        bicat_spk_write(pcm, (int)m); VO.pos += m; room -= (int)m;
    }
    if (VO.i >= VO.n) { VO.n = VO.i = 0; VO.pos = 0; icap_close(VO.fd); VO.fd = -1; }
}
static void say_turn(int turn, uint32_t dist, uint32_t name)       /* "In half a mile, turn right onto Interstate twenty" */
{
    char k[10], *p = ps(k, "t"); p = pu(p, (uint32_t)turn);
    if (dist) {
        static const uint16_t D_[] = { 152, 305, 402, 805, 1609, 3219 }; int b = 0;
        for (int i = 1; i < 6; i++) if ((dist > D_[i] ? dist - D_[i] : D_[i] - dist) < (dist > D_[b] ? dist - D_[b] : D_[b] - dist)) b = i;
        *p++ = 'd'; pu(p, (uint32_t)b);
    }
    say(k); if (turn != NAV_ARRIVE && name) say_ref(name);
}

/* ---------------------------------------------------------------- route calculation */
static void rt_emit(void *u, uint32_t x) { (void)u; if (RT.ne < RT.cap) RT.e[RT.ne] = x; RT.ne++; }
NAV_OVL static int rt_plan_ovl(int32_t la, int32_t lo, int quiet)  /* NAV.OVL (beastovl.h): called through OVL_TAB */
{
    if (!rt_open()) { scpy(RT.msg, "no ROUTE.NAV on the card: straight line", sizeof RT.msg); return -1; }
    uint32_t t0 = icap_ticks(); RT.reads = 0; scpy(RT.msg, "calculating route ...", sizeof RT.msg);
    if (!quiet) { draw(); }
    struct nav_stepper T; struct nav_route R; struct nav_stats st;
    uint8_t *z = (uint8_t *)&R; for (unsigned i = 0; i < sizeof R; i++) z[i] = 0;
    RT.ne = 0; nav_steps_begin(&T, &RT.N, RT.S, RT_STEPS, 0); R.emit = rt_emit; R.T = &T;
    if (VO.fd >= 0 && !VO.n) { icap_close(VO.fd); VO.fd = -1; }
    RT.fd = icap_open("ROUTE.NAV", ICAP_O_READ);                     /* second handle for the node blocks (-1: share) */
    in_frame = 1;                                                    /* the decoder's state is the work buffer now */
    int r = nav_route(&RT.N, la, lo, RT.dla, RT.dlo, (uint8_t *)&D->m, sizeof D->m, &R, &st);
    { struct bm_cfg c = hfm ? bm_cfg_hf300() : bm_cfg_default(); bm_init_cfg(&D->m, (float)g_rate, on_frame, 0, &c); } in_frame = 0;   /* HF or VHF, as tuned */
    if (RT.fd >= 0) { icap_close(RT.fd); RT.fd = -1; }
    RT.calc_ms = icap_ticks() - t0;
    if (r) { char *p = ps(RT.msg, "no route: "); scpy(p, R.err ? R.err : "?", (int)(sizeof RT.msg - (p - RT.msg)));
        RT.ns = 0; RT.ne = 0; RT.t_route = icap_ticks(); return -1; }            /* while active: rt_guide tries again */
    RT.ns = nav_steps_end(&T, R.len_m); RT.steps_more = T.more; RT.more = RT.ne > RT.cap; if (RT.more) RT.ne = RT.cap;
    RT.len_m = R.len_m; RT.time_ds = R.time_ds; RT.skip_m = R.skip_m;
    RT.cur = 0; RT.cur_at = -(int32_t)R.skip_m; RT.pos_m = 0; RT.off_cnt = 0; RT.next = 1; RT.said = 0; RT.arrived = 0;
    RT.t_route = icap_ticks(); RT.active = 1; RT.pl_cur = 0xffffffffu; RT.sim_m = 0;
    char *p = ps(RT.msg, "route in "); p = pu(p, RT.calc_ms / 1000); *p++ = '.'; p = pu(p, RT.calc_ms / 100 % 10); p = ps(p, " s, ");
    p = pu(p, RT.reads); ps(p, " card reads");
    return 0;
}
static int rt_plan(int32_t la, int32_t lo, int quiet);              /* beastovl.h: loads NAV.OVL, then rt_plan_ovl */
static int ovl_query(struct nsearch *s, const char *q, int32_t la, int32_t lo, struct ns_hit *h, int maxh);
static const char *ovl_load(void);                                  /* beastovl.h: 0 = NAV.OVL ready, else the text */
static void rt_start(int32_t la, int32_t lo)                       /* new destination: road route when there is one */
{
    RT.dla = la; RT.dlo = lo; RT.active = 0; RT.arrived = 0; RT.sim = 0; VO.n = 0;
    if (!my_fix) { scpy(RT.msg, "waiting for a GPS fix", sizeof RT.msg); return; }
    if (rt_plan(my_lat, my_lon, 0) == 0) { say("start"); if (RT.ns > 1 && RT.S[1].turn != NAV_ARRIVE && RT.S[1].at_m < 3219) say_turn(RT.S[1].turn, RT.S[1].at_m, RT.S[1].name); }
}
static void rt_stop(void) { RT.msg[0] = 0; RT.active = 0; RT.sim = 0; RT.arrived = 0; VO.n = 0; if (RT.fdb >= 0) { icap_close(RT.fdb); RT.fdb = -1; RT.ok = 0; RT.tried = 0; } }

/* ---------------------------------------------------------------- following the route */
/* nearest point of edge x to (la, lo): distance (m) and metres along the edge in driving order */
static int rt_edge_near(uint32_t x, int32_t la, int32_t lo, float kx, float *dist, float *along, uint32_t *len)
{
    struct nav_edge e; if (nav_edge_rd(&RT.N, x & 0x7fffffffu, &e) || e.gn < 2) return -1;
    *len = e.len; int32_t p[64]; float best = 1e30f, bal = 0, acc = 0, px = 0, py = 0;
    for (uint32_t k0 = 0; k0 < e.gn; k0 += 32) {
        uint32_t n = e.gn - k0 < 32 ? e.gn - k0 : 32;
        if (nav_pts(&RT.N, &e, k0, n, p)) return -1;
        for (uint32_t k = 0; k < n; k++) {
            float x1 = (float)(p[2 * k + 1] - lo) * kx, y1 = (float)(p[2 * k] - la);
            if (k0 + k) { float sx = x1 - px, sy = y1 - py, l2 = sx * sx + sy * sy, t = l2 > 0 ? -(px * sx + py * sy) / l2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
                float qx = px + t * sx, qy = py + t * sy, d = qx * qx + qy * qy, sg = nav_sqrt(l2); if (d < best) { best = d; bal = acc + t * sg; } acc += sg; }
            px = x1; py = y1;
        }
    }
    *dist = nav_sqrt(best) * 0.11119f;
    float f = acc > 0 ? bal / acc : 0; if (x >> 31) f = 1 - f; *along = f * (float)e.len;
    return 0;
}
/* a point at route metre m (SIM drive): lat / lon and heading */
static void rt_point_at(int32_t m, int32_t *la, int32_t *lo, int *hdg)
{
    int32_t at = RT.cur_at; uint32_t i = RT.cur; struct nav_edge e;
    while (i < RT.ne) { if (nav_edge_rd(&RT.N, RT.e[i] & 0x7fffffffu, &e)) return; if (at + (int32_t)e.len > m || i + 1 == RT.ne) break; at += (int32_t)e.len; i++; }
    if (i >= RT.ne || e.gn < 2) return;
    int rev = (int)(RT.e[i] >> 31); float want = (float)(m - at); if (want < 0) want = 0;
    float kx = nav_cos((float)*la * 1.745329e-8f), acc = 0; int32_t p[64]; int32_t a0 = 0, o0 = 0;
    /* walk the geometry in driving order (reversed edges from the end), 32 points per read */
    for (uint32_t k = 0; k < e.gn; k++) {
        uint32_t j = k % 32;
        if (!j) { uint32_t n = e.gn - k < 32 ? e.gn - k : 32; if (nav_pts(&RT.N, &e, rev ? e.gn - k - n : k, n, p)) return;
            if (rev) for (uint32_t q = 0; q < n / 2; q++) { int32_t t0 = p[2 * q], t1 = p[2 * q + 1]; p[2 * q] = p[2 * (n - 1 - q)]; p[2 * q + 1] = p[2 * (n - 1 - q) + 1]; p[2 * (n - 1 - q)] = t0; p[2 * (n - 1 - q) + 1] = t1; } }
        int32_t la1 = p[2 * j], lo1 = p[2 * j + 1];
        if (k) { float dy = (float)(la1 - a0), dx = (float)(lo1 - o0) * kx, sg = nav_sqrt(dx * dx + dy * dy) * 0.11119f;
            if (acc + sg >= want || k == e.gn - 1u) { float t = sg > 0 ? (want - acc) / sg : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
                *la = a0 + (int32_t)((float)(la1 - a0) * t); *lo = o0 + (int32_t)((float)(lo1 - o0) * t);
                *hdg = (450 - nav_atan2d(dy, dx)) % 360; return; }
            acc += sg; }
        a0 = la1; o0 = lo1;
    }
}
static void rt_sim_step(void)                                      /* SIM: drive the route at the roads' speeds, 1x */
{
    uint32_t now = icap_ticks(); if (!RT.sim_t) RT.sim_t = now;
    float dt = (float)(now - RT.sim_t) / 1000.0f; RT.sim_t = now; if (dt > 2) dt = 2;
    float v = RT.time_ds ? (float)RT.len_m / ((float)RT.time_ds / 10.0f) : 20.0f;          /* mean speed of the route */
    if (RT.cur < RT.ne) { struct nav_edge e; if (!nav_edge_rd(&RT.N, RT.e[RT.cur] & 0x7fffffffu, &e) && e.t) v = (float)e.len * 10.0f / (float)e.t; }
    RT.sim_m += v * dt; int hdg = my_crs;
    int32_t la = my_lat, lo = my_lon; rt_point_at((int32_t)RT.sim_m, &la, &lo, &hdg);
    my_lat = la; my_lon = lo; my_fix = 1; my_kmh = v * 3.6f; my_crs = hdg;
}
static void rt_guide(void)
{
    if (!RT.active || RT.arrived) return;
    uint32_t now = icap_ticks();
    if (!my_fix) return;
    if (RT.dla == 0 && RT.dlo == 0) return;
    if (!RT.ns) { if (now - RT.t_route > 10000) rt_plan(my_lat, my_lon, 1); return; }        /* last re-plan failed */
    /* match: edges cur-1 .. cur+8, nearest wins (ties: further along) */
    float kx = nav_cos((float)my_lat * 1.745329e-8f), bd = 1e30f, bal = 0; uint32_t bi = RT.cur; int32_t bat = RT.cur_at;
    int32_t at = RT.cur_at; uint32_t i0 = RT.cur, len;
    if (RT.cur > 0) { struct nav_edge pe; if (!nav_edge_rd(&RT.N, RT.e[RT.cur - 1] & 0x7fffffffu, &pe)) { i0 = RT.cur - 1; at -= (int32_t)pe.len; } }
    for (uint32_t i = i0; i < RT.ne && i <= RT.cur + (RT.off_cnt ? 12u : 5u); i++) {
        float d, al; if (rt_edge_near(RT.e[i], my_lat, my_lon, kx, &d, &al, &len)) break;
        if (d <= bd + 3) { if (d < bd || i >= RT.cur) { bd = d < bd ? d : bd; bi = i; bat = at; bal = al; } }
        at += (int32_t)len;
    }
    RT.off_m = (uint32_t)bd;
    if (bd > 60) {                                                  /* off the route */
        if (++RT.off_cnt >= 3 && now - RT.t_route > 8000) { say("recalc"); if (rt_plan(my_lat, my_lon, 1) == 0) RT.off_cnt = 0; }
        return;
    }
    RT.off_cnt = 0; RT.cur = bi; RT.cur_at = bat; RT.pos_m = bat + (int32_t)bal;
    if (RT.sim && RT.sim_m < (float)RT.pos_m) RT.sim_m = (float)RT.pos_m;
    /* next step */
    int nx = 1; while (nx < RT.ns - 1 && (int32_t)RT.S[nx].at_m <= RT.pos_m + 5) nx++;
    if (nx != RT.next) { RT.next = nx; RT.said = 0; }
    int32_t dist = (int32_t)RT.S[nx].at_m - RT.pos_m;
    if ((RT.S[nx].turn == NAV_ARRIVE && dist < 25) || RT.pos_m >= (int32_t)RT.len_m - 10) {
        if (!RT.arrived) { RT.arrived = 1; say("arrived"); scpy(RT.msg, "arrived", sizeof RT.msg); }
        return;
    }
    /* a route kept short in memory (edges or steps): plan the rest on the way */
    if ((RT.more || RT.steps_more) && nx >= RT.ns - 1 && dist < 2000 && now - RT.t_route > 8000) { rt_plan(my_lat, my_lon, 1); return; }
    float v = my_kmh / 3.6f; if (v < 5) v = 5;
    int32_t prep = v > 22 ? 3219 : v > 15 ? 1609 : v > 9 ? 805 : 305, nowd = (int32_t)(v * 5) > 40 ? (int32_t)(v * 5) : 40;
    if (!(RT.said & 1) && dist <= prep && dist > nowd + 120) { RT.said |= 1; say_turn(RT.S[nx].turn, (uint32_t)dist, RT.S[nx].name); }
    if (!(RT.said & 4) && v > 22 && dist <= 900 && dist > nowd + 200 && (RT.said & 1)) { RT.said |= 4; say_turn(RT.S[nx].turn, (uint32_t)dist, RT.S[nx].name); }
    if (!(RT.said & 2) && dist <= nowd) { RT.said |= 3 | 4; say_turn(RT.S[nx].turn, 0, RT.S[nx].name);
        if (nx + 1 < RT.ns && RT.S[nx + 1].at_m - RT.S[nx].at_m < 250 && RT.S[nx + 1].turn != NAV_ARRIVE) { say("then"); say_turn(RT.S[nx + 1].turn, 0, 0); } }
}

/* ---------------------------------------------------------------- drawing helpers */
static char *p_dist(char *p, int32_t m)                            /* 0.4 mi / 800 ft */
{
    if (m < 0) m = 0;
    if (m < 305) { int32_t ft = (int32_t)((float)m * 3.28084f); ft = ft >= 100 ? (ft + 25) / 50 * 50 : (ft + 5) / 10 * 10; p = pu(p, (uint32_t)ft); return ps(p, " ft"); }
    uint32_t t = (uint32_t)((float)m / 160.9344f + 0.5f);          /* tenths of a mile */
    if (t >= 100) { p = pu(p, (t + 5) / 10); return ps(p, " mi"); }
    p = pu(p, t / 10); *p++ = '.'; p = pu(p, t % 10); return ps(p, " mi");
}
static int turn_deg(int t)                                         /* arrow direction for a maneuver (0 = ahead) */
{
    switch (t) { case NAV_SLIGHT_R: case NAV_KEEP_R: case NAV_RAMP_R: return 40; case NAV_RIGHT: return 90; case NAV_SHARP_R: return 135;
        case NAV_SLIGHT_L: case NAV_KEEP_L: case NAV_RAMP_L: return -40; case NAV_LEFT: return -90; case NAV_SHARP_L: return -135; case NAV_UTURN: return 180; }
    return 0;
}
static void turn_icon(int cx, int cy, int t, gfx_px c)             /* stem up from the bottom, then the turn */
{
    if (t == NAV_ARRIVE) { for (int r = 14; r > 0; r -= 5) gfx_frame(&S, cx - r, cy - r, 2 * r + 1, 2 * r + 1, c); gfx_fill(&S, cx - 2, cy - 2, 5, 5, c); return; }
    for (int o = -3; o <= 3; o++) gfx_line(&S, cx + o, cy + 26, cx + o, cy, c);
    int d = turn_deg(t); if (d == 180) { for (int o = -3; o <= 3; o++) gfx_line(&S, cx - 16 + o, cy, cx - 16 + o, cy + 18, c); arrow(cx - 8, cy - 4, 270, 10, c); arrow(cx - 16, cy + 10, 180, 14, c); return; }
    arrow(cx, cy, (d + 360) % 360, 24, c);
}
static void rt_road_now(char *o, int on)                           /* the road we are on */
{
    static uint32_t ci = 0xffffffffu, cn; o[0] = 0; if (RT.cur >= RT.ne) return;
    if (ci != RT.cur) { struct nav_edge e; if (nav_edge_rd(&RT.N, RT.e[RT.cur] & 0x7fffffffu, &e)) return; ci = RT.cur; cn = e.name; }
    scpy(o, rt_name(cn), on);
}
static void rt_eta(char *p, uint32_t rem_s)
{
    char h[8]; hms_now(h);                                          /* "HHMM" (radio clock), "----" without one */
    if (h[0] < '0' || h[0] > '9') { ps(p, "--:--"); return; }
    uint32_t mins = (uint32_t)((h[0] - '0') * 600 + (h[1] - '0') * 60 + (h[2] - '0') * 10 + (h[3] - '0')) + (rem_s + 30) / 60;
    mins %= 1440; *p++ = (char)('0' + mins / 600); *p++ = (char)('0' + mins / 60 % 10); *p++ = ':'; *p++ = (char)('0' + mins % 60 / 10); *p++ = (char)('0' + mins % 10); *p = 0;
}
#ifdef BEAST_UI
static void rt_banner(int y, int h, int big); static void draw_route_nav(void);   /* beastui_scr.h */
#else
/* guidance banner (NAV page top, map overlay): turn icon, distance, instruction */
static void rt_banner(int y, int h, int big)
{
    char t[96], nm[48], *p; int nx = RT.next < RT.ns ? RT.next : RT.ns - 1; if (nx < 0) return;
    struct nav_step *s = &RT.S[nx]; int32_t dist = (int32_t)s->at_m - RT.pos_m;
    gfx_fill(&S, 0, y, W, h, GFX_ARGB(0xff, 0x10, 0x30, 0x20));   /* opaque: the overlay plane shows Icom's screen through alpha */
    turn_icon(34, y + h / 2 - 8, RT.arrived ? NAV_ARRIVE : s->turn, RT.arrived ? C_GRN : C_TXT);
    p_dist(t, RT.arrived ? 0 : dist);
    int tx = gfx_text(&S, 72, y + 4, RT.arrived ? "Arrived" : t, big ? GFX_FONT_L : GFX_FONT_S, C_TXT);
    scpy(nm, rt_name(s->name), sizeof nm);
    p = ps(t, RT.arrived ? "at your destination" : nav_turn_name(s->turn)); if (nm[0] && !RT.arrived && s->turn != NAV_ARRIVE) { p = ps(p, s->turn == NAV_STRAIGHT ? " on " : " onto "); pn(p, nm, 40); }
    if (big) gfx_text(&S, 72, y + 32, t, GFX_FONT_S, C_TXT); else gfx_text(&S, tx + 12, y + 4, t, GFX_FONT_S, C_TXT);
}
#endif
/* route line on the map: points cached from the current edge on (decimated), drawn thick */
static void rt_pl_fill(void)
{
    RT.npl = 0; RT.pl_cur = RT.cur; int32_t p[64]; int32_t la0 = 0, lo0 = 0;
    for (uint32_t i = RT.cur; i < RT.ne && RT.npl < RT_PL; i++) {
        struct nav_edge e; if (nav_edge_rd(&RT.N, RT.e[i] & 0x7fffffffu, &e)) break; int rev = (int)(RT.e[i] >> 31);
        for (uint32_t k0 = 0; k0 < e.gn && RT.npl < RT_PL; k0 += 32) {
            uint32_t n = e.gn - k0 < 32 ? e.gn - k0 : 32, base = rev ? (e.gn - k0 - n) : k0;
            if (nav_pts(&RT.N, &e, base, n, p)) break;
            for (uint32_t k = 0; k < n && RT.npl < RT_PL; k++) {
                uint32_t kk = rev ? n - 1 - k : k; int32_t la = p[2 * kk], lo = p[2 * kk + 1];
                int32_t dla = la - la0, dlo = lo - lo0; if (RT.npl && dla < 250 && dla > -250 && dlo < 300 && dlo > -300 && !(i + 1 == RT.ne && k0 + k + 1 == e.gn)) continue;   /* ~30 m */
                RT.pl[2 * RT.npl] = la; RT.pl[2 * RT.npl + 1] = lo; RT.pe[RT.npl] = (uint16_t)i; RT.npl++; la0 = la; lo0 = lo;
            }
        }
    }
}
/* line clipped to the map area (Liang-Barsky): route segments can be kilometres long */
static void rt_cline(int x0, int y0, int x1, int y1, gfx_px c)
{
    float t0 = 0, t1 = 1, dx = (float)(x1 - x0), dy = (float)(y1 - y0);
    float p[4] = { -dx, dx, -dy, dy }, q[4] = { (float)x0, (float)(W - 1 - x0), (float)(y0 - MAP_Y), (float)(MAP_Y + MAP_H - 1 - y0) };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return; continue; }
        float r = q[i] / p[i]; if (p[i] < 0) { if (r > t1) return; if (r > t0) t0 = r; } else { if (r < t0) return; if (r < t1) t1 = r; }
    }
    gfx_line(&S, x0 + (int)(t0 * dx), y0 + (int)(t0 * dy), x0 + (int)(t1 * dx), y0 + (int)(t1 * dy), c);
}
static void osm_credit(void)                                       /* MAP: bottom right, above the guidance strip */
{
    int w = 8 * (int)(sizeof OSM_CREDIT - 1) + 8, y = MAP_Y + MAP_H - 16 - (RT.active ? 20 : 0);
    gfx_fill(&S, W - w, y, w, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, W - w + 4, y, OSM_CREDIT, GFX_FONT_S, C_DIM);
}
static void rt_map_draw(void)                                      /* MAP tab: route line + guidance strip */
{
    if (!RT.active || !RT.ok) return;
    int i0 = 0; while (i0 < RT.npl && RT.pe[i0] < RT.cur) i0++;
    if (RT.pl_cur == 0xffffffffu || RT.pl_cur > RT.cur || (RT.npl - i0 < RT_PL / 3 && RT.pe[RT.npl - 1] + 1u < RT.ne)) { rt_pl_fill(); i0 = 0; }
    gfx_px c = GFX_ARGB(0xe0, 0x30, 0x90, 0xff); int px = 0, py = 0;
    for (int i = i0 > 0 ? i0 - 1 : 0, first = i; i < RT.npl; i++) {
        double gx, gy; merc(RT.pl[2 * i], RT.pl[2 * i + 1], MP.z, &gx, &gy); int x = map_sx(gx), y = map_sy(gy);
        if (i > first && x > -8 * W && x < 8 * W && y > -8 * H && y < 8 * H) for (int o = -1; o <= 1; o++) { rt_cline(px + o, py, x + o, y, c); rt_cline(px, py + o, x, y + o, c); }
        px = x; py = y;
    }
    double gx, gy; merc(RT.dla, RT.dlo, MP.z, &gx, &gy); int dx = map_sx(gx), dy = map_sy(gy);
    if (dx > 4 && dx < W - 4 && dy > MAP_Y + 4 && dy < MAP_Y + MAP_H - 4) { gfx_frame(&S, dx - 5, dy - 5, 11, 11, C_GRN); gfx_frame(&S, dx - 2, dy - 2, 5, 5, C_GRN); }
    rt_banner(MAP_Y + MAP_H - 20, 20, 0);
}
#ifndef BEAST_UI
static void draw_route_nav(void)                                   /* NAV tab while a road route is active */
{
    char t[100], nm[48], *p;
    rt_banner(LIST_Y, 60, 1);
    int nx = RT.next < RT.ns ? RT.next : RT.ns - 1, r = 4;
    if (nx + 1 < RT.ns && !RT.arrived) { struct nav_step *s = &RT.S[nx + 1]; scpy(nm, rt_name(s->name), sizeof nm);
        p = ps(t, "then  "); p = ps(p, nav_turn_name(s->turn)); if (nm[0]) { *p++ = ' '; p = pn(p, nm, 30); } p = ps(p, "  after "); p_dist(p, (int32_t)(s->at_m - RT.S[nx].at_m));
        row(r, t, C_DIM); }
    r++;
    rt_road_now(nm, sizeof nm); p = ps(t, "on    "); p = pn(p, nm[0] ? nm : "(unnamed road)", 40);
    if (my_kmh > 3) { p = ps(p, "   "); p = pu(p, (uint32_t)(my_kmh / 1.609344f + 0.5f)); ps(p, " mph"); }
    row(r++, t, C_TXT);
    int32_t left = (int32_t)RT.len_m - RT.pos_m; if (left < 0) left = 0;
    uint32_t rem_s = RT.len_m ? (uint32_t)((float)RT.time_ds / 10.0f * (float)left / (float)RT.len_m) : 0;
    p = ps(t, "left  "); p = p_dist(p, left); p = ps(p, "   "); if (rem_s >= 3600) { p = pu(p, rem_s / 3600); p = ps(p, " h "); } p = pu(p, rem_s / 60 % 60); p = ps(p, " min   ETA ");
    rt_eta(p, rem_s); row(r++, t, C_TXT);
    for (int k = nx + 1; k < RT.ns && r < ROWS - 3; k++) {                    /* the steps after that (ROWS - 3: credit) */
        if (k == nx + 1) continue;
        struct nav_step *s = &RT.S[k]; scpy(nm, rt_name(s->name), sizeof nm);
        p = t; int32_t d = (int32_t)s->at_m - RT.pos_m; char ds[16]; p_dist(ds, d); int l = 0; while (ds[l]) l++; while (l++ < 9) *p++ = ' ';
        p = p_dist(p, d); p = ps(p, "  "); p = ps(p, nav_turn_name(s->turn)); if (nm[0]) { *p++ = ' '; pn(p, nm, 34); }
        row(r++, t, C_DIM);
    }
    row(ROWS - 3, "road data " OSM_CREDIT ", ODbL", C_DIM);
    if (RT.off_cnt) row(ROWS - 2, "off the route", C_RED); else if (RT.msg[0]) row(ROWS - 2, RT.msg, C_DIM);
    button(0, 5, "GO TO ...", C_TXT); button(1, 5, "MAP", C_ACC); button(2, 5, voice_on ? "VOICE: ON" : "VOICE: OFF", voice_on ? C_GRN : C_DIM);
    button(3, 5, RT.sim ? "SIM: ON" : "SIM", RT.sim ? C_GRN : C_TXT); button(4, 5, "STOP", C_RED);
}
#endif
static int cfg_save(void);
static void nav_route_touch(int x, int y)
{
    int b = btn_at(x, y, 5);
    if (b == 0) compose(3, 0);
    else if (b == 1) { MP.follow = 1; tab = 4; }
    else if (b == 2) { voice_on ^= 1; cfg_save(); if (voice_on) say("voiceon"); else { VO.n = 0; bicat_spk_stop(); } }
    else if (b == 3) { RT.sim ^= 1; RT.sim_t = 0; RT.sim_m = (float)(RT.pos_m > 0 ? RT.pos_m : 0); if (!RT.sim) pv_ok = 0; }
    else if (b == 4) { rt_stop(); NV.on = 0; }
}
static void rt_service(void)                                       /* every 0.5 s: follow the route; a moving target is re-planned */
{
    static uint32_t last; uint32_t now = icap_ticks();
    if (!RT.active || now - last < 1000) return;
    last = now; int32_t pos0 = RT.pos_m; int nx0 = RT.next, a0 = RT.arrived, off0 = RT.off_cnt;
    rt_guide();
    if (NV.on && NV.st >= 0 && NV.st < D->nst && D->st[NV.st].has_pos && !RT.arrived && icap_ticks() - RT.t_route > 60000) {
        float km; int b; gc(RT.dla, RT.dlo, D->st[NV.st].lat, D->st[NV.st].lon, &km, &b);
        if (km > 1.0f) { RT.dla = D->st[NV.st].lat; RT.dlo = D->st[NV.st].lon; rt_plan(my_lat, my_lon, 1); }
    }
    if ((tab == 5 || tab == 4) && (RT.pos_m - pos0 > 8 || pos0 - RT.pos_m > 8 || nx0 != RT.next || a0 != RT.arrived || off0 != RT.off_cnt)) dirty = 1;
}

/* ---------------------------------------------------------------- search (SEARCH.NAV): GO TO with words */
/* SR (SR_N hits): D->SR_ (beast.c struct db) */
static int sr_fd = -1;
static int sr_rd(void *u, uint32_t off, void *buf, uint32_t n)
{
    (void)u; static uint32_t k; if ((++k & 7) == 0) { bicat_input_get(0); audio_pump(); }
    if (bicat_f_seek(sr_fd, off) < 0) return -1;
    return icap_read(sr_fd, buf, n) == (int)n ? 0 : -1;
}
static void map_latlon(int x, int y, int32_t *la, int32_t *lo);
static int nav_find_text(const char *t)                             /* always 1: results or a message on the NAV page */
{
    scpy(SR.q, t, sizeof SR.q); SR.n = 0; SR.on = 1;
    const char *e = ovl_load();                                     /* first: NAV.OVL needs a free handle (4 per app) */
    if (e) { scpy(RT.msg, e, sizeof RT.msg); SR.on = 0; return 1; }
    sr_fd = icap_open("SEARCH.NAV", ICAP_O_READ);
    if (sr_fd < 0) { scpy(RT.msg, "no SEARCH.NAV on the card: grid or lat,lon only", sizeof RT.msg); SR.on = 0; return 1; }
    struct nsearch Sx; int32_t la = my_lat, lo = my_lon;
    if (!my_fix) map_latlon(W / 2, MAP_Y + MAP_H / 2, &la, &lo);    /* no GPS: from the map's centre */
    uint32_t t0 = icap_ticks();
    if (ns_open(&Sx, sr_rd, 0) == 0) { int n = ovl_query(&Sx, t, la, lo, SR.hit, SR_N); if (n < 0) SR.on = 0; else SR.n = n; }   /* < 0: NAV.OVL text in RT.msg */
    SR.ms = icap_ticks() - t0;
    icap_close(sr_fd); sr_fd = -1; dirty = 1;
    return 1;
}
static void draw_search(void)
{
    char t[100], *p = ps(t, "GO TO  \""); p = pn(p, SR.q, 30); p = ps(p, "\"  ");
    if (!SR.n) { ps(p, "- nothing found"); row(0, t, C_ACC); row(2, "Try: a town (Huntsville), a ZIP (35801), a place name,", C_DIM);
        row(3, "an address (123 Main St, Huntsville) or fuel / food / hotel /", C_DIM); row(4, "hospital / pharmacy / grocery / camping / rest area / ATM.", C_DIM); }
    else { p = pu(p, (uint32_t)SR.n); p = ps(p, " found, "); p = pu(p, SR.ms); ps(p, " ms"); row(0, t, C_ACC); }
    for (int i = 0; i < SR.n; i++) {
        p = t; char ds[16]; p_dist(ds, (int32_t)SR.hit[i].dist_m); int l = 0; while (ds[l]) l++; while (l++ < 8) *p++ = ' ';
        p = ps(p, ds); p = ps(p, "  "); pn(p, SR.hit[i].text, 48);
        row(1 + i, t, SR.hit[i].text[0] && SR.hit[i].text[0] != ' ' && (SR.hit[i].type != NS_ADDR || SR.hit[i].pad) ? C_TXT : C_DIM);
    }
    button(0, 2, "BACK", C_TXT); button(1, 2, "NEW SEARCH", C_ACC);
}
static void search_touch(int x, int y)
{
    int b = btn_at(x, y, 2);
    if (b == 0) { SR.on = 0; return; }
    if (b == 1) { compose(3, 0); return; }
    int r = (y - LIST_Y - 2) / ROW_H - 1;
    if (r >= 0 && r < SR.n) {
        struct ns_hit *h = &SR.hit[r]; SR.on = 0;
        NV.on = 1; NV.st = -1; scpy(NV.name, h->text, sizeof NV.name); NV.lat = h->lat; NV.lon = h->lon; NV.since = icap_ticks(); NV.arrived = 0; dirty = 1;
        rt_start(NV.lat, NV.lon);
    }
}

/* ---------------------------------------------------------------- ROADS layer: vector road tiles (ROADS.MAP, nav/navroads.c)
 * drawn when the layer is ROADS or no raster pack covers the map; one file open per redraw (handles are scarce) */
static int rd_draw(void)                                           /* 1 = roads drawn */
{
    int fd = icap_open("ROADS.MAP", ICAP_O_READ); if (fd < 0) return 0;
    uint8_t h[128]; uint32_t zt[4][6]; int nz = 0, k = -1;
    if (icap_read(fd, h, 128) != 128 || h[0] != 'B' || h[1] != 'R') { icap_close(fd); return 0; }
    nz = (int)nav_le32(h + 8); if (nz > 4) nz = 4;
    for (int i = 0; i < nz; i++) { for (int j = 0; j < 5; j++) zt[i][j] = nav_le32(h + 12 + 20 * i + 4 * j); zt[i][5] = nav_le32(h + 112 + 4 * i); if ((int)zt[i][0] <= MP.z) k = i; }
    if (k < 0) k = 0;
    int z = MP.z, sh = z - (int)zt[k][0];                           /* display px = tile units * 2^sh / 16 */
    float sc = sh >= 0 ? (float)(1 << sh) / 16.0f : 1.0f / 16.0f / (float)(1 << -sh);
    double gx0 = MP.cx - W / 2, gy0 = MP.cy - MAP_H / 2;            /* global display pixels of the map's corner */
    double tpx = 256.0 * (sh >= 0 ? (double)(1 << sh) : 1.0 / (double)(1 << -sh));      /* a road tile in display px */
    int tx0 = (int)(gx0 / tpx), tx1 = (int)((gx0 + W) / tpx), ty0 = (int)(gy0 / tpx), ty1 = (int)((gy0 + MAP_H) / tpx);
    static const gfx_px CC[4] = { GFX_ARGB(0xff, 0xff, 0x8c, 0x28), GFX_ARGB(0xff, 0xff, 0xc8, 0x3c), GFX_ARGB(0xff, 0xff, 0xe6, 0x78), GFX_ARGB(0xff, 0xf0, 0xf0, 0xc8) };
    for (int ty = ty0; ty <= ty1; ty++) for (int tx = tx0; tx <= tx1; tx++) {
        if (tx < (int)zt[k][1] || ty < (int)zt[k][2] || tx >= (int)(zt[k][1] + zt[k][3]) || ty >= (int)(zt[k][2] + zt[k][4])) continue;
        uint32_t i = (uint32_t)(ty - (int)zt[k][2]) * zt[k][3] + (uint32_t)(tx - (int)zt[k][1]); uint8_t ab[8];
        if (bicat_f_seek(fd, zt[k][5] + 4 * i) < 0 || icap_read(fd, ab, 8) != 8) continue;
        uint32_t a = nav_le32(ab), b = nav_le32(ab + 4), have = 0, at = 0;
        if (b <= a || bicat_f_seek(fd, a) < 0) continue;
        float ox = (float)(tx * tpx - gx0), oy = (float)(ty * tpx - gy0) + MAP_Y;
        int cls = 0, n = 0, got = 0, px = 0, py = 0;
        while (a < b || at < have) {
            if (have - at < 4) {                                    /* refill: keep the unread tail */
                uint32_t keep = have - at; for (uint32_t q = 0; q < keep; q++) mbuf[q] = mbuf[at + q];
                uint32_t want = sizeof mbuf - keep; if (want > b - a) want = b - a;
                int r = want ? icap_read(fd, mbuf + keep, want) : 0; if (r <= 0 && !keep) break;
                a += (uint32_t)(r > 0 ? r : 0); have = keep + (uint32_t)(r > 0 ? r : 0); at = 0; audio_pump();
                if (have < 4) break;
            }
            if (!n) { cls = mbuf[at]; n = mbuf[at + 2] | mbuf[at + 3] << 8; got = 0; at += 4; continue; }
            int16_t qx = (int16_t)(mbuf[at] | mbuf[at + 1] << 8), qy = (int16_t)(mbuf[at + 2] | mbuf[at + 3] << 8); at += 4;
            int x = (int)(ox + qx * sc), y = (int)(oy + qy * sc);
            int big = cls <= 1 || (cls >= 8 && cls <= 9);
            if (got) {
                gfx_px c = cls <= 3 ? CC[cls] : cls >= 8 ? CC[cls <= 9 ? 1 : 2] : GFX_ARGB(0xff, 0xa8, 0xa8, 0xa8);
                rt_cline(px, py, x, y, c);
                if (z >= 11 && (cls <= 2 || big)) { rt_cline(px + 1, py, x + 1, y, c); rt_cline(px, py + 1, x, y + 1, c); }
            }
            px = x; py = y; got++; if (got == n) n = 0;
        }
    }
    icap_close(fd); return 1;
}
