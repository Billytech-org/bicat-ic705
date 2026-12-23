/* ACARS - B-ICAT VHF ACARS receiver (v0.1). Airband AM (118-137 MHz is receive-only on the IC-705: this app never
 * transmits). The radio's AM audio at 24 kHz goes to the own decoder ../common/acars_rx.h (MSK 2400 bps, ARINC 618
 * block, BCS check and repair, label decoding, ADS-C basic report). Screens: MESSAGES (newest first), FLIGHTS (one
 * row per aircraft), RADAR (positions around the radio's GPS fix), DETAIL (one block, decoded and in full), HALF
 * (B-ICAT's 480 x 120 panel), ABOUT (QR to the manual). Every block goes to B-ICAT's daily log (one line) and to
 * ACARS.TXT in the Apps folder (in full); a full card pauses ACARS.TXT (the runtime's guard refuses the write whole).
 * TUNE steps through the ACARS channels in AM when the runtime grants the tune capability (API 31, header flag
 * BICAT_CAP_TUNE; docs/rewrite/acars.md). Layout: docs/APP_LAYOUT.md.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/radio.h"
#include "../common/about.h"
#include "../common/acars_rx.h"
#include "../common/ftx_mem.h"                  /* memcpy / memset the compiler may emit */

#define VER "0.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x60, 0xd0, 0x70)
#define C_POS  GFX_ARGB(0xff, 0x70, 0xc0, 0xff)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)

/* ACARS VHF channels (MHz x 1000): 131.550 worldwide primary, 131.725 Europe, 130.025 / 129.125 / 130.450 / 131.125
 * North America, 131.450 Japan, 136.900 Europe (public channel lists, docs/rewrite/acars.md) */
static const uint32_t CHAN[] = { 131550, 131725, 130025, 129125, 130450, 131125, 131450, 136900 };
#define NCHAN ((int)(sizeof CHAN / sizeof CHAN[0]))

#define NM 48                                    /* messages kept                                                  */
#define NA 32                                    /* aircraft kept                                                  */
struct ent {
    struct acars_msg m;
    char msn[5], flight[7], sub[3], sum[48];
    int32_t lat, lon, alt; uint8_t pos, has_alt, hh, mi, ss;
    uint32_t khz;
};
struct air { char addr[8], flight[7], label[3]; uint8_t pos, hh, mi; int32_t lat, lon, alt; uint32_t n, last, seq; };
static struct ent E[NM]; static uint32_t nmsg;   /* E[(nmsg - 1) % NM] is the newest                                */
static struct air A[NA]; static int na; static uint32_t aseq;
static struct acars_rx R;
static struct view V; static struct gfx_surf S;
static int view_mode, top, dirty = 1, det_k = -1, det_top;     /* 0 messages, 1 flights, 2 radar, 3 detail       */
static char status[64]; static uint32_t status_t;
static uint32_t txt_dropped, ovr; static int txt_full, quit, touched;

/* ---------------------------------------------------------------- text helpers */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static char *p2(char *p, uint32_t v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static char *pf(char *p, const char *s, int w) { int i = 0; for (; s[i] && i < w; i++) *p++ = s[i]; for (; i < w; i++) *p++ = ' '; return p; }
static char *pkhz(char *p, uint32_t khz) { p = pu(p, khz / 1000u); *p++ = '.'; uint32_t r = khz % 1000u; *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); return p; }
static void say(const char *s) { char *p = status; for (int i = 0; s[i] && i < 63; i++) *p++ = s[i]; *p = 0; status_t = icap_ticks(); dirty = 1; }
static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void cpy(char *d, const char *s, int n) { int i = 0; for (; s[i] && i < n - 1; i++) d[i] = s[i]; d[i] = 0; }

/* the radio's GPS fix (B-ICAT statistics block), 1 = valid */
static int gps(int32_t *la, int32_t *lo)
{
    const struct bicat_stats *s = bicat_stats();
    if (!s || !s->gps_fix || (!s->lat_e5 && !s->lon_e5)) return 0;
    *la = s->lat_e5; *lo = s->lon_e5; return 1;
}
static uint32_t dial_khz(void) { struct icap_radio rs; return icap_radio_state(&rs) == 0 ? rs.freq_hz / 1000u : 0; }
static int is_am(void) { struct icap_radio rs; return icap_radio_state(&rs) == 0 && (rs.mode >> 4) == 6; }

/* ---------------------------------------------------------------- logging */
static void log_block(const struct ent *e)
{
    /* daily log (B-ICAT's LOGS\YYMMDD.TXT, through decode_out): one line */
    char l[120], *p = ps(l, "ACARS "); p = pkhz(p, e->khz); *p++ = ' ';
    p = ps(p, e->m.addr[0] ? e->m.addr : "-"); *p++ = ' ';
    if (e->flight[0]) { p = ps(p, e->flight); *p++ = ' '; }
    p = ps(p, e->m.label); *p++ = ' ';
    for (int i = 0; e->sum[i] && p < l + 110; i++) *p++ = e->sum[i];
    *p = 0; icap_decode_out(l);
    /* ACARS.TXT (Apps folder): the whole block */
    static char b[ACARS_TXT * 2 + 200]; p = b;            /* CR in the text become CR LF + indent */
    p = p2(p, e->hh); *p++ = ':'; p = p2(p, e->mi); *p++ = ':'; p = p2(p, e->ss); *p++ = ' '; p = pkhz(p, e->khz);
    p = ps(p, " MODE "); *p++ = e->m.mode; p = ps(p, " REG "); p = ps(p, e->m.addr[0] ? e->m.addr : "-");
    p = ps(p, " ACK "); if (e->m.ack == 0x15) p = ps(p, "NAK"); else *p++ = e->m.ack;
    p = ps(p, " LABEL "); p = ps(p, e->m.label); p = ps(p, " BLK "); *p++ = e->m.blk;
    if (e->msn[0]) { p = ps(p, " MSN "); p = ps(p, e->msn); }
    if (e->flight[0]) { p = ps(p, " FLT "); p = ps(p, e->flight); }
    p = ps(p, e->m.down ? " down" : " up"); if (e->m.more) p = ps(p, " ETB");
    p = ps(p, " SNR "); if (e->m.snr_db < 0) { *p++ = '-'; p = pu(p, (uint32_t)-e->m.snr_db); } else p = pu(p, (uint32_t)e->m.snr_db);
    if (e->m.fixed) { p = ps(p, " FIXED "); p = pu(p, e->m.fixed); }
    *p++ = '\r'; *p++ = '\n';
    if (e->sum[0]) { p = ps(p, "  > "); p = ps(p, e->sum); *p++ = '\r'; *p++ = '\n'; }
    if (e->m.len) { p = ps(p, "  "); for (int i = 0; i < e->m.len && p < b + sizeof b - 8; i++) { char c = e->m.text[i]; if (c == '\n') continue; *p++ = c; if (c == '\r') { *p++ = '\n'; *p++ = ' '; *p++ = ' '; } }
                    *p++ = '\r'; *p++ = '\n'; }
    int fd = icap_open("ACARS.TXT", ICAP_O_WRITE | BICAT_O_APPEND), r = fd;
    if (fd >= 0) { r = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd); }
    if (r < 0) {                                         /* refused whole (card full) or not writable: count it    */
        txt_dropped++;
        if (!txt_full) { txt_full = 1; icap_decode_out(r == ICAP_E_FULL ? "ACARS.TXT paused: SD card full" : "ACARS.TXT not writable"); }
    } else if (txt_full) { txt_full = 0; icap_decode_out("ACARS.TXT writing again"); }
}

/* ---------------------------------------------------------------- a block arrived */
static void on_msg(void *ctx, const struct acars_msg *m)
{
    (void)ctx;
    struct ent *e = &E[nmsg % NM];
    { const uint8_t *s = (const uint8_t *)m; uint8_t *d = (uint8_t *)&e->m; for (unsigned i = 0; i < sizeof *m; i++) d[i] = s[i]; }
    static struct acars_info f; acars_info(&e->m, &f);
    cpy(e->msn, f.msn, 5); cpy(e->flight, f.flight, 7); cpy(e->sub, f.sub, 3); cpy(e->sum, f.sum, 48);
    e->pos = (uint8_t)f.pos; e->lat = f.lat_e5; e->lon = f.lon_e5; e->alt = f.alt_ft; e->has_alt = (uint8_t)f.has_alt;
    struct icap_time t; if (icap_clock_now(&t) == 0) { e->hh = t.hour; e->mi = t.min; e->ss = t.sec; } else e->hh = e->mi = e->ss = 0;
    e->khz = dial_khz();
    nmsg++;
    /* aircraft table: by address (uplinks without an address are not aircraft rows) */
    if (m->addr[0] && !same(m->label, "SQ")) {
        int k = -1;
        for (int i = 0; i < na; i++) if (same(A[i].addr, m->addr)) { k = i; break; }
        if (k < 0) {
            if (na < NA) k = na++;
            else { k = 0; for (int i = 1; i < na; i++) if (A[i].seq < A[k].seq) k = i; }     /* the stalest goes   */
            uint8_t *z = (uint8_t *)&A[k]; for (unsigned i = 0; i < sizeof A[k]; i++) z[i] = 0;
            cpy(A[k].addr, m->addr, 8);
        }
        struct air *a = &A[k];
        if (e->flight[0]) cpy(a->flight, e->flight, 7);
        cpy(a->label, m->label, 3); a->n++; a->last = nmsg - 1; a->seq = ++aseq; a->hh = e->hh; a->mi = e->mi;
        if (e->pos) { a->pos = e->pos; a->lat = e->lat; a->lon = e->lon; if (e->has_alt) a->alt = e->alt; }
    }
    log_block(e);
    if (view_mode != 3) top = 0;
    dirty = 1;
}

/* ---------------------------------------------------------------- drawing */
static void title(void)
{
    char t[40], *p = t;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "ACARS", GFX_FONT_S, C_ACC);
    uint32_t k = dial_khz(); int am = is_am();
    if (k) { p = pkhz(p, k); p = ps(p, am ? " AM" : " (AM!)"); *p = 0; gfx_text(&S, 56, 2, t, GFX_FONT_S, am && k >= 118000u && k <= 137000u ? C_TXT : C_ACC); }
    { char f[32]; radio_filter(f); f[11] = 0; gfx_text(&S, 168, 2, f, GFX_FONT_S, C_DIM); }
    p = t; p = pu(p, R.frames); *p++ = '/'; p = pu(p, R.frames + R.bad); *p = 0;
    gfx_text(&S, 270, 2, t, GFX_FONT_S, C_DIM);
    if (!V.half) { gfx_fill(&S, 392, 1, 44, 17, C_BTN); gfx_text(&S, 398, 2, "HALF", GFX_FONT_S, C_TXT); }
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static const struct ent *msg_k(int k) { return k >= 0 && (uint32_t)k < nmsg && nmsg - (uint32_t)k <= NM ? &E[(uint32_t)k % NM] : 0; }
/* distance text "412km 045" from the GPS fix, or "" */
static char *dist(char *p, int32_t lat, int32_t lon)
{
    int32_t la, lo; int km, deg;
    if (!gps(&la, &lo)) return p;
    acars_dist(la, lo, lat, lon, &km, &deg);
    p = pu(p, (uint32_t)km); p = ps(p, "km "); *p++ = (char)('0' + deg / 100); *p++ = (char)('0' + deg / 10 % 10); *p++ = (char)('0' + deg % 10);
    return p;
}
static void msg_row(int y, const struct ent *e)
{
    char b[64], *p = b;
    p = p2(p, e->hh); p = p2(p, e->mi); *p++ = ' ';
    p = pf(p, e->m.addr[0] ? e->m.addr : "-", 7); *p++ = ' ';
    p = pf(p, e->flight, 6); *p++ = ' ';
    p = pf(p, e->m.label, 2); *p++ = ' ';
    char d[16], *q = d; if (e->pos) q = dist(d, e->lat, e->lon); *q = 0;
    int room = 57 - (int)(p - b) - (d[0] ? (int)(q - d) + 1 : 0);
    for (int i = 0; e->sum[i] && i < room; i++) *p++ = e->sum[i];
    *p = 0;
    gfx_text(&S, 6, y, b, GFX_FONT_S, e->m.fixed ? C_DIM : C_TXT);
    if (d[0]) gfx_text(&S, W - 6 - gfx_text_w(d, GFX_FONT_S), y, d, GFX_FONT_S, C_POS);
    if (e->pos == 2) gfx_text(&S, W - 6 - gfx_text_w(d, GFX_FONT_S) - 10, y, "?", GFX_FONT_S, C_ACC);
}
static int air_order(int *o)                     /* aircraft, newest first                                         */
{
    for (int i = 0; i < na; i++) o[i] = i;
    for (int i = 1; i < na; i++) { int v = o[i], j = i; while (j > 0 && A[o[j - 1]].seq < A[v].seq) { o[j] = o[j - 1]; j--; } o[j] = v; }
    return na;
}
static void buttons(const char *const *lab)
{
    for (int i = 0; i < 5; i++) {
        if (!lab[i][0]) continue;
        int x = i * 96; gfx_fill(&S, x + 1, 225, 94, 27, C_BTN);
        gfx_text(&S, x + 48 - gfx_text_w(lab[i], GFX_FONT_S) / 2, 230, lab[i], GFX_FONT_S, C_TXT);
    }
}
static void status_line(void)
{
    char t[72], *p = t;
    if (status[0] && icap_ticks() - status_t < 8000u) p = ps(p, status);
    else {
        p = ps(p, "blocks "); p = pu(p, R.frames); p = ps(p, "  BCS bad "); p = pu(p, R.bad); p = ps(p, "  fixed "); p = pu(p, R.fixedn);
        int32_t la, lo; p = ps(p, gps(&la, &lo) ? "  GPS ok" : "  no GPS");
        if (txt_full) p = ps(p, "  TXT FULL");
        if (ovr) { p = ps(p, "  audio lost "); p = pu(p, ovr); }
    }
    *p = 0; gfx_fill(&S, 0, 209, W, 16, C_BG); gfx_text(&S, 6, 209, t, GFX_FONT_S, txt_full ? C_BAD : C_DIM);
}
static void draw_radar(void)
{
    int32_t la, lo; int cx = 240, cy = 114, rr = 88;
    if (!gps(&la, &lo)) { gfx_text(&S, 6, 100, "RADAR needs the radio's GPS fix (GPS on, BICAT.CFG gpsloc=1)", GFX_FONT_S, C_DIM); return; }
    int rng = 400;                                                    /* km at the outer ring                   */
    for (int i = 0; i < na; i++) if (A[i].pos) { int km, deg; acars_dist(la, lo, A[i].lat, A[i].lon, &km, &deg); while (km > rng && rng < 3200) rng *= 2; }
    for (int k = 1; k <= 2; k++) {                                    /* two rings: half and full range          */
        int r = rr * k / 2;
        for (int a = 0; a < 72; a++) { float t = (float)a * 0.0872665f; gfx_fill(&S, cx + (int)((float)r * ac__sin(t)), cy - (int)((float)r * ac__cos(t)), 1, 1, C_DIM); }
    }
    gfx_hline(&S, cx - 4, cy, 9, C_ACC); gfx_vline(&S, cx, cy - 4, 9, C_ACC);
    char t[24], *p = pu(t, (uint32_t)rng / 2u); p = ps(p, " km"); *p = 0; gfx_text(&S, cx + 4, cy - rr / 2 - 16, t, GFX_FONT_S, C_DIM);
    p = pu(t, (uint32_t)rng); p = ps(p, " km"); *p = 0; gfx_text(&S, cx + 4, cy - rr - 2, t, GFX_FONT_S, C_DIM);
    gfx_text(&S, cx - 4, 22, "N", GFX_FONT_S, C_DIM);
    int shown = 0;
    for (int i = 0; i < na; i++) {
        if (!A[i].pos) continue;
        int km, deg; acars_dist(la, lo, A[i].lat, A[i].lon, &km, &deg);
        float r = (float)km * (float)rr / (float)rng, a = (float)deg * 0.0174533f;
        if (r > (float)rr + 8.f) r = (float)rr + 8.f;                 /* beyond 3200 km: on the edge          */
        int x = cx + (int)(r * ac__sin(a)), y = cy - (int)(r * ac__cos(a));
        gfx_fill(&S, x - 2, y - 2, 5, 5, A[i].pos == 2 ? C_ACC : C_POS);
        const char *l = A[i].flight[0] ? A[i].flight : A[i].addr;
        gfx_text(&S, x + 5, y - 8, l, GFX_FONT_S, C_TXT); shown++;
    }
    if (!shown) gfx_text(&S, 6, 190, "no aircraft position heard yet", GFX_FONT_S, C_DIM);
}
static void draw(void)
{
    title();
    if (V.half) {                                                     /* HALF: the newest five                  */
        gfx_fill(&S, 0, 20, W, S.h - 20, C_BG);
        for (int i = 0; i < 5; i++) { const struct ent *e = msg_k((int)nmsg - 1 - i); if (e) msg_row(22 + i * 19, e); }
        if (!nmsg) gfx_text(&S, 6, 40, "listening ... (touch for the full screen)", GFX_FONT_S, C_DIM);
        view_present(&V); dirty = 0; return;
    }
    gfx_fill(&S, 0, 20, W, 205, C_BG);
    if (view_mode == 0) {
        for (int i = 0; i < 11; i++) { const struct ent *e = msg_k((int)nmsg - 1 - top - i); if (e) msg_row(22 + i * 17, e); }
        if (!nmsg) {
            gfx_text(&S, 6, 40, "listening for ACARS ...", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 60, "131.550 / 131.725 / 130.025 / 129.125 MHz, AM", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 80, "TUNE steps through the ACARS channels.", GFX_FONT_S, C_DIM);
        }
    } else if (view_mode == 1) {
        int o[NA], n = air_order(o);
        gfx_text(&S, 6, 22, "REG     FLIGHT LBL  MSGS LAST  POSITION", GFX_FONT_S, C_ACC);
        for (int i = 0; i < 10 && top + i < n; i++) {
            const struct air *a = &A[o[top + i]]; char b[64], *p = b;
            p = pf(p, a->addr, 7); *p++ = ' '; p = pf(p, a->flight, 6); *p++ = ' '; p = pf(p, a->label, 3); *p++ = ' ';
            char c[8], *q = pu(c, a->n); *q = 0; for (int k = (int)(q - c); k < 4; k++) *p++ = ' '; p = ps(p, c); *p++ = ' ';
            p = p2(p, a->hh); p = p2(p, a->mi); *p++ = ' '; *p = 0;
            gfx_text(&S, 6, 39 + i * 17, b, GFX_FONT_S, C_TXT);
            if (a->pos) { char d[16], *r = dist(d, a->lat, a->lon); *r = 0; if (!d[0]) { r = ac__deg(d, d + 15, a->lat, 'N', 'S'); *r = 0; }
                          gfx_text(&S, W - 6 - gfx_text_w(d, GFX_FONT_S), 39 + i * 17, d, GFX_FONT_S, a->pos == 2 ? C_ACC : C_POS); }
        }
        if (!n) gfx_text(&S, 6, 60, "no aircraft heard yet", GFX_FONT_S, C_DIM);
    } else if (view_mode == 2) draw_radar();
    else {                                                            /* DETAIL                                 */
        const struct ent *e = msg_k(det_k);
        if (!e) { view_mode = 0; dirty = 1; return; }
        static char L[40][ACARS_LW]; static struct acars_info f;
        acars_info(&e->m, &f);
        int n = acars_detail(&e->m, &f, L, 38);
        if (e->pos) {                                                 /* distance from the radio                */
            int at = n < 4 ? n : 4;                                   /* after the header and summary lines  */
            for (int i = n; i > at; i--) for (int k = 0; k < ACARS_LW; k++) L[i][k] = L[i - 1][k];
            char *p = ps(L[at], "POSITION ");
            p = ac__deg(p, p + 20, e->lat, 'N', 'S'); *p++ = ' '; p = ac__deg(p, p + 20, e->lon, 'E', 'W');
            char d[16], *q = dist(d, e->lat, e->lon); *q = 0;
            if (d[0]) { p = ps(p, "  "); p = ps(p, d); } else p = ps(p, "  (no GPS)");
            if (e->pos == 2) p = ps(p, " ADS-C?");
            *p = 0; n++;
        }
        if (det_top > n - 11) det_top = n - 11 > 0 ? n - 11 : 0;
        for (int i = 0; i < 11 && det_top + i < n; i++) gfx_text(&S, 6, 22 + i * 17, L[det_top + i], GFX_FONT_S, det_top + i < 4 ? C_ACC : C_TXT);
        char t[40], *p = ps(t, "time "); p = p2(p, e->hh); *p++ = ':'; p = p2(p, e->mi); *p++ = ':'; p = p2(p, e->ss); p = ps(p, "  "); p = pkhz(p, e->khz); *p = 0;
        status[0] = 0; gfx_fill(&S, 0, 209, W, 16, C_BG); gfx_text(&S, 6, 209, t, GFX_FONT_S, C_DIM);
        static const char *const B[5] = { "BACK", "PG UP", "PG DN", "", "EXIT" };
        buttons(B); view_present(&V); dirty = 0; return;
    }
    status_line();
    static const char *const VN[3] = { "FLIGHTS", "RADAR", "MESSAGES" };
    const char *B[5] = { "TUNE", VN[view_mode], view_mode == 2 ? "" : "PG UP", view_mode == 2 ? "" : "PG DN", "EXIT" };
    buttons(B);
    view_present(&V); dirty = 0;
}
static void view_to(int half) { if (view_open(&V, half) == 0) { S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1; } }

/* ---------------------------------------------------------------- tuning (API 31 capability) */
static int chan_of(uint32_t khz) { for (int i = 0; i < NCHAN; i++) if (CHAN[i] == khz) return i; return -1; }
static void tune_to(uint32_t khz)
{
    int r = bicat_tune(khz * 1000u, BICAT_TUNE_AM);
    char t[48], *p = t;
    if (r == 0) { p = ps(p, "tuned "); p = pkhz(p, khz); p = ps(p, " AM"); }
    else p = ps(p, r == ICAP_E_PERM ? "tune not allowed by this B-ICAT (needs API 31)" : r == ICAP_E_NOSYS ? "no tune service: set the frequency by hand" : "tune refused (transmitting?)");
    *p = 0; say(t);
}
static void tune_next(void) { int c = chan_of(dial_khz()); tune_to(CHAN[c < 0 ? 0 : (c + 1) % NCHAN]); }

/* ---------------------------------------------------------------- input */
static void page(int d)                          /* list pages of 10 rows; DETAIL pages of 10 lines                */
{
    if (view_mode == 3) { det_top += 10 * d; if (det_top < 0) det_top = 0; return; }
    int lim = view_mode == 0 ? (int)(nmsg < NM ? nmsg : NM) : na;
    top += 10 * d; if (top > lim - 1) top -= 10; if (top < 0) top = 0;
}
static void touch(int x, int y)
{
    if (y < 20) {
        if (x >= 388 && x < 440) { view_to(1); return; }
        if (x >= 160 && x < 260) { bicat_rx_panel(); dirty = 1; return; }
        if (x >= 440 || x < 120) {
            static const char *const T[] = { "VHF ACARS (ARINC 618), MSK 2400 bps on", "airband AM. Tune 131.550 / 131.725 /", "130.025 / 129.125 MHz AM, or TUNE.",
                                             "Blocks: daily log + ACARS.TXT. Labels", "decoded: OOOI, H1 (#CF, POS), 5Z, ADS-C.", "Distances need the radio's GPS fix." };
            about_show(&S, "ACARS", VER, "acars", T, 6); gfx_fill(&S, 0, 0, S.w, S.h, C_BG); dirty = 1;
        }
        return;
    }
    if (y >= 225) {
        int b = x / 96;
        if (view_mode == 3) { if (b == 0) view_mode = 0; else if (b == 1) page(-1); else if (b == 2) page(1); else if (b == 4) quit = 1; }
        else if (b == 0) tune_next();
        else if (b == 1) { view_mode = (view_mode + 1) % 3; top = 0; }
        else if (b == 2 && view_mode != 2) page(-1);
        else if (b == 3 && view_mode != 2) page(1);
        else if (b == 4) quit = 1;
        dirty = 1; return;
    }
    if (y >= 22 && y < 209) {                                         /* a row: its detail                       */
        if (view_mode == 0) { int i = (y - 22) / 17, k = (int)nmsg - 1 - top - i; if (msg_k(k)) { det_k = k; det_top = 0; view_mode = 3; } }
        else if (view_mode == 1) { int o[NA], n = air_order(o), i = (y - 39) / 17; if (y >= 39 && top + i < n && msg_k((int)A[o[top + i]].last)) { det_k = (int)A[o[top + i]].last; det_top = 0; view_mode = 3; } }
        dirty = 1;
    }
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "ACARS: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s; gfx_fill(&S, 0, 0, S.w, S.h, C_BG);
    bicat_audio_set_rate(24000);
    acars_init(&R, 24000, on_msg, 0);
    /* not on an ACARS channel in AM: go to the first one (when the runtime lets this app tune) */
    if (chan_of(dial_khz()) < 0 || !is_am()) tune_to(CHAN[0]);
    static int16_t ab[480]; struct bicat_input e; uint32_t last = 0;
    while (!quit && !icap_should_stop()) {
        int n; while ((n = icap_audio_read(ab, 480)) > 0) acars_feed(&R, ab, n);
        if (n == ICAP_E_OVERRUN) { ovr++; dirty = 1; }                 /* samples were lost (shown on the status line) */
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) { if (view_mode == 3) { view_mode = 0; dirty = 1; } else quit = 1; continue; }
            if (e.type == BICAT_IN_KEY && (e.code == BICAT_KEYC_PGUP || e.code == BICAT_KEYC_UP)) { page(-1); dirty = 1; continue; }
            if (e.type == BICAT_IN_KEY && (e.code == BICAT_KEYC_PGDN || e.code == BICAT_KEYC_DOWN)) { page(1); dirty = 1; continue; }
            if (e.type == BICAT_IN_WHEEL) { page((int16_t)e.code < 0 ? 1 : -1); dirty = 1; continue; }
            if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            if (V.half) { if (e.flags & BICAT_INF_PANEL) view_to(0); continue; }
            if (!(e.flags & BICAT_INF_GRAB)) continue;
            touch(e.x, e.y - BICAT_SCREEN_Y); touched = 1;
        }
        /* no redraw while a block is coming in (a full-screen draw must not make the audio ring overrun), except for
         * a touch; otherwise on change and once a second */
        if ((dirty && !(R.state == 1 && !touched)) || (R.state != 1 && icap_ticks() - last >= 1000u)) { last = icap_ticks(); draw(); touched = 0; }
        icap_sleep_ms(20);
    }
    view_close(&V);
    return 0;
}
