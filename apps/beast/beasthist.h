/* beasthist.h - BillyBEAST station history on the card (owner's request 2026-12-03: "keep everything heard; the map
 * shows what the chosen window holds: 1 h, 3 h, 24 h, 5 days ...").
 *
 * RAM holds the stations being worked with (NST); every station with a position also lives in a sorted file on the
 * card: LOGS\STATA.DAT / LOGS\STATB.DAT, used in turn (the runtime has no in-place writes; a power cut leaves the
 * other, complete file). Header "BSTA" u32 generation; then 32-byte records sorted by call:
 *   call[10] sym symtab type rsv[1] u16 rsv  i32 lat  i32 lon  u32 t (minutes since 2000-01-01, the radio's clock)  u32 rsv
 * Every ~10 minutes and on exit hist_merge() streams old file + RAM stations into the other file (RAM wins for the
 * same call), dropping records older than 5 days. The MAP draws the file's stations that are in view, inside the SHOW
 * window and not in RAM (grey labels); touching one loads it into RAM for its card.
 * Cost: one sequential read of the file per map redraw (32 B per station: 1 000 stations = 32 KB). */

#define HREC 32
struct hrec { char call[10]; char sym, symtab; uint8_t type, r0; uint16_t r1; int32_t lat, lon; uint32_t t, r2; };
static int h_cur = -1; static uint32_t h_gen, h_last;               /* h_cur: 0 = A, 1 = B, -1 = none yet */

static uint32_t abs_min(void)                                     /* minutes since 2000-01-01 by the radio's clock */
{
    struct icap_time t; if (icap_clock_now(&t)) return 0;
    int y = t.year - (t.mon <= 2), era = y / 400, yoe = y - era * 400, mp = (t.mon + 9) % 12;
    int doy = (153 * mp + 2) / 5 + t.day - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int32_t days = era * 146097 + doe - 730425;                     /* 730425 = 2000-01-01 */
    return (uint32_t)days * 1440u + t.hour * 60u + t.min;
}
static uint32_t chash(const char *c) { uint32_t h = 2166136261u; while (*c) h = (h ^ (uint8_t)*c++) * 16777619u; return h; }
static int ccmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
static void hist_pick(void)                                         /* which file is the newer one */
{
    uint32_t g[2] = { 0, 0 }; h_cur = -1;
    for (int i = 0; i < 2; i++) { int fd = icap_open(i ? "LOGS\\STATB.DAT" : "LOGS\\STATA.DAT", ICAP_O_READ); if (fd < 0) continue;
        uint8_t h[8]; if (icap_read(fd, h, 8) == 8 && h[0] == 'B' && h[1] == 'S') g[i] = rd32(h + 4); icap_close(fd); }
    if (g[0] || g[1]) { h_cur = g[1] > g[0]; h_gen = g[h_cur]; }
}
static void hist_merge(void)
{
    uint32_t now = abs_min(); if (!now) return;
    int ord[NST], no = 0;                                           /* RAM stations with a position, sorted by call */
    for (int i = 0; i < D->nst; i++) if (D->st[i].has_pos && !streq(D->st[i].via, "tower") && !streq(D->st[i].via, "history")) {
        int j = no++; while (j > 0 && ccmp(D->st[ord[j - 1]].call, D->st[i].call) > 0) { ord[j] = ord[j - 1]; j--; } ord[j] = i; }
    if (MP.fd >= 0) { icap_close(MP.fd); MP.fd = -1; pk_cur = -1; }   /* two handles for the merge */
    int in = h_cur >= 0 ? icap_open(h_cur ? "LOGS\\STATB.DAT" : "LOGS\\STATA.DAT", ICAP_O_READ) : -1;
    int out = icap_open(h_cur == 0 ? "LOGS\\STATB.DAT" : "LOGS\\STATA.DAT", ICAP_O_WRITE); if (out < 0) { if (in >= 0) icap_close(in); return; }
    struct hrec *ib = (struct hrec *)(void *)scratch, *ob = ib + 48; int ni = 0, ii = 0, nb = 0, k = 0;
    uint8_t h[8] = { 'B', 'S', 'T', 'A' }; uint32_t g = h_gen + 1; for (int i = 0; i < 4; i++) h[4 + i] = (uint8_t)(g >> (8 * i));
    icap_write(out, h, 8);
    if (in >= 0) { uint8_t x[8]; if (icap_read(in, x, 8) != 8) { icap_close(in); in = -1; } }
    for (;;) {
        if (ii == ni && in >= 0) { int r = icap_read(in, ib, 48 * HREC); ni = r > 0 ? r / HREC : 0; ii = 0; if (!ni) { icap_close(in); in = -1; } }
        struct hrec *o = 0, r;
        int c = ii < ni ? (k < no ? ccmp(ib[ii].call, D->st[ord[k]].call) : -1) : (k < no ? 1 : 2);
        if (c == 2) break;
        if (c >= 0) {                                               /* the RAM station (newer), also replacing the file's */
            struct station *s = &D->st[ord[k++]]; uint8_t *z = (uint8_t *)&r; for (unsigned q = 0; q < sizeof r; q++) z[q] = 0;
            scpy(r.call, s->call, sizeof r.call); r.sym = s->sym[0]; r.symtab = s->symtab; r.type = s->type; r.lat = s->lat; r.lon = s->lon;
            r.t = now - (icap_ticks() - s->last) / 60000u; o = &r; if (c == 0) ii++;
        } else { o = &ib[ii++]; if (now - o->t > 7200u) o = 0; }   /* older than 5 days: dropped */
        if (o) { ob[nb++] = *o; if (nb == 32) { icap_write(out, ob, 32 * HREC); nb = 0; audio_pump(); } }
    }
    if (nb) icap_write(out, ob, (uint32_t)nb * HREC);
    icap_close(out); h_cur = h_cur == 0 ? 1 : 0; h_gen = g; h_last = icap_ticks();
}
/* the file's stations on the map: in view, inside the SHOW window, not in RAM. mode 1: find the one under (tx, ty) */
static int hist_scan(int mode, int tx, int ty, struct hrec *hit)
{
    if (h_cur < 0) return 0;
    uint32_t now = abs_min(), win = (uint32_t)trail_h * 60u, rh[NST]; int nr = 0, found = 0, bd = 14 * 14;
    for (int i = 0; i < D->nst; i++) rh[nr++] = chash(D->st[i].call);
    int fd = icap_open(h_cur ? "LOGS\\STATB.DAT" : "LOGS\\STATA.DAT", ICAP_O_READ); if (fd < 0) return 0;
    struct hrec *b = (struct hrec *)(void *)scratch; uint8_t x[8]; int n;
    if (icap_read(fd, x, 8) != 8) { icap_close(fd); return 0; }
    while ((n = icap_read(fd, b, 80 * HREC)) > 0) {
        for (int i = 0; i < n / HREC; i++) {
            struct hrec *r = &b[i]; if (now - r->t > win) continue;
            uint32_t hh = chash(r->call); int in_ram = 0; for (int q = 0; q < nr; q++) in_ram |= rh[q] == hh;
            if (in_ram) continue;
            double gx, gy; merc(r->lat, r->lon, MP.z, &gx, &gy); int sx = map_sx(gx), sy = map_sy(gy);
            if (sx < 2 || sx > W - 3 || sy < MAP_Y + 2 || sy > MAP_Y + MAP_H - 3 || (!mode && out_clip(sx, sy))) continue;
            if (mode) { int d = (sx - tx) * (sx - tx) + (sy - ty) * (sy - ty); if (d < bd) { bd = d; *hit = *r; found = 1; } continue; }
            int zn = MP.z >= 13 ? 24 : 16, lx = 6;
            if (sym_draw(r->symtab, r->sym, sx, sy, zn)) lx = zn / 2 + 2; else gfx_fill(&S, sx - 2, sy - 2, 5, 5, C_DIM);
#ifdef BEAST_UI
            if (MP.z >= 9 && sx + lx + 8 * 9 < W) ui_map_label(sx + lx, sy, r->call, C_DIM);
#else
            if (MP.z >= 9 && sx + lx + 8 * 9 < W) gfx_text(&S, sx + lx, sy - 8, r->call, GFX_FONT_S, C_DIM);
#endif
        }
        audio_pump();
    }
    icap_close(fd); return found;
}
static int hist_tap(int x, int y)                                   /* 1: a stored station's card is open */
{
    struct hrec r; if (!hist_scan(1, x, y, &r)) return 0;
    int i = st_find(r.call); struct station *s = &D->st[i];
    s->lat = r.lat; s->lon = r.lon; s->has_pos = 1; s->sym[0] = r.sym; s->symtab = r.symtab; s->type = r.type;
    s->last = icap_ticks() - (abs_min() - r.t) * 60000u; scpy(s->via, "history", sizeof s->via);
    card = i; return 1;
}
static void hist_service(void)
{
    if (h_cur < -1) return;
    if (!h_last) { hist_pick(); h_last = icap_ticks() | 1; return; }
    if (icap_ticks() - h_last >= 600000u) hist_merge();
}
