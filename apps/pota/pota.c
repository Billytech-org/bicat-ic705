/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * POTA - B-ICAT Parks and Summits on the Air log (v1.1, docs/superpowers/specs/2026-12-24-eight-features-design.md
 * feature 8; SOTA v1.1: docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G26). The file stays POTA.APP; the screen and the
 * launcher say POTA/SOTA. A reference is a park (US-1234) or a summit (W4C/CM-001), told apart by its form. Full
 * screen, three pages:
 *   ACTIVATE  type the park (two for a two-fer: US-1234,US-5678), the summit (W4C/CM-001) or a summit and its parks,
 *             START; then call, reports and an optional park-to-park / summit-to-summit reference or state per
 *             contact, LOG. The counter shows the contacts toward the 10 a valid activation needs (per park, UTC day)
 *             and the different stations toward a summit's 4; a dupe (same call, band, mode group, reference, day) is
 *             marked red and not counted; a station already worked on a summit is marked amber (counts for a park only).
 *             FT8 / FT4 / JS8 contacts made in their own apps while the activation runs are picked up from
 *             LOGS\ICAPQSO.ADI when POTA starts again and at STOP (the FT apps do not change). STOP ends it.
 *   HUNT      parks hunted and summits chased from home: call and their reference; dupes by park, band and day, or by
 *             summit and day (any band).
 *   EXPORT    one ADIF file per park and UTC day in LOGS (8.3 names, P261224A.ADI); LOGS\POTAEXP.TXT gives each one's
 *             name for POTA's uploader (N0ABC@US-1234-20261224.adi): rename on the PC, then upload. Summits: S261224A.ADI
 *             (MY_SOTA_REF), for SOTA's database as it is.
 * Band and mode come from the radio when LOG is touched; the time is the radio's clock (UTC). No park list is shipped
 * (owner decision D15), nor a summit list: the reference is typed. Receive only: POTA.APP never transmits.
 * Algorithm sources: apps/pota/potalog.h (ADIF 3.1.4, POTA rules), apps/common/adifrd.h. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/osk.h"
#include "potalog.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }   /* gcc's zeroing */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_FLD  GFX_ARGB(0xff, 0x1c, 0x22, 0x2a)
#define C_FOC  GFX_ARGB(0xff, 0x00, 0xbb, 0xff)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_GO   GFX_ARGB(0xff, 0x20, 0x90, 0x40)
#define KY 140                                   /* the keyboard: y 140..249, 10 x 48 px keys, 5 rows of 22 px       */
#define KH 110
enum { PG_ACT, PG_HUNT, PG_EXP };
enum { F_PARK, F_CALL, F_RS, F_RR, F_X, F_NF };   /* F_X: park-to-park / state (ACTIVATE), their park (HUNT)        */
static struct view V; static struct gfx_surf S;
static struct potalog P; static struct pl_exp E[PL_NEXP]; static int nexp = -1;
static int page, foc = F_PARK, dirty = 1;
static char fld[F_NF][32];
static const uint8_t FMAX[F_NF] = { 31, 11, 4, 4, 11 };
static char msg[64]; static int msg_bad;
static uint32_t today;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static void say(const char *a, const char *b, int bad) { char *p = ps(msg, a); if (b) ps(p, b); msg_bad = bad; dirty = 1; }
static void vf(const char *name, char *out, int max)        /* B-ICAT's @MYCALL / @MYLOC (BICAT.CFG)               */
{
    int fd = icap_open(name, ICAP_O_READ), n = 0; out[0] = 0;
    if (fd >= 0) { n = icap_read(fd, out, (uint32_t)(max - 1)); icap_close(fd); }
    if (n < 0) n = 0;
    out[n] = 0; for (int i = 0; out[i]; i++) if (out[i] <= ' ') { out[i] = 0; break; }
}
static int now(uint32_t *date, uint32_t *time)
{
    struct icap_time t; if (icap_clock_now(&t) != 0 || t.year < 2000) return -1;
    *date = (uint32_t)t.year * 10000u + t.mon * 100u + t.day; *time = t.hour * 10000u + t.min * 100u + t.sec;
    return 0;
}
static void radio(uint32_t *khz, char *mode, char *sub)
{
    struct icap_radio r; *khz = 0; pl__ps(mode, "SSB"); sub[0] = 0;
    if (icap_radio_state(&r) != 0) return;
    *khz = r.freq_hz / 1000u; pl_mode_of_radio(r.mode >> 4, r.mode & 0x0f, r.freq_hz, mode, sub);
}
static const char *err_text(int e)
{
    return e == PL_E_FULL ? "SD card full: not logged" : e == PL_E_LIST ? "today's list is full" : e == PL_E_CALL ? "call?"
         : e == PL_E_PARK ? "ref? US-1234, W4C/CM-001 (2 parks, 1 summit)" : "SD card error: not logged";
}

/* ---------------------------------------------------------------- actions */
static void pickup(void)
{
    uint32_t d, t; if (!P.active || now(&d, &t)) return;
    int n = pl_pickup(&P, d, t);
    if (n > 0) { char b[8]; pu(b, (uint32_t)n); say(b, n == 1 ? " FT / JS8 contact picked up" : " FT / JS8 contacts picked up", 0); }
    else if (n < 0) say("pick-up: ", err_text(n), 1);
}
static void start(void)
{
    uint32_t d, t; if (now(&d, &t)) { say("no clock: set the radio's clock", 0, 1); return; }
    int r = pl_start(&P, fld[F_PARK], d, t);
    if (r) { say(err_text(r), 0, 1); return; }
    char l[64], *p = ps(l, "start "); ps(p, fld[F_PARK]); icap_decode_out(l);
    say("activation started: ", fld[F_PARK], 0); foc = F_CALL; fld[F_CALL][0] = fld[F_X][0] = 0;
}
/* the activation's counters: per program the smallest count of its references today, and the number needed */
static int counter(int kind, int *need)
{
    int c = -1;
    for (int i = 0; i < P.npark; i++) if ((P.amask >> i & 1) && pl_ref_kind(P.parks[i]) == kind) { int k = pl_count(&P, i, today); if (c < 0 || k < c) c = k; }
    *need = kind == PL_SOTA ? PL_VALID_SOTA : PL_VALID;
    return c;
}
/* "7/10", "3/4" or "7/10 3/4" (a summit with its parks); 1 = every reference has its count */
static int counters(char *p)
{
    int ok = 1, any = 0; *p = 0;
    for (int kind = PL_POTA; kind <= PL_SOTA; kind++) {
        int need, c = counter(kind, &need); if (c < 0) continue;
        if (any++) *p++ = ' ';
        p = pu(p, (uint32_t)c); *p++ = '/'; p = pu(p, (uint32_t)need); ok &= c >= need;
    }
    return ok;
}
static void stop(void)
{
    pickup();
    char c[24]; counters(c);
    char l[64], *p = ps(l, "stop, counted "); ps(p, c); icap_decode_out(l);   /* B-ICAT adds "POTA" */
    pl_stop(&P); say(l, 0, 0); foc = F_PARK;
}
static void log_it(void)
{
    uint32_t d, t, khz; char mode[13], sub[8];
    if (now(&d, &t)) { say("no clock: set the radio's clock", 0, 1); return; }
    if (d != today) today = d;
    radio(&khz, mode, sub);
    if (!pl_band(khz)) { say("the radio is outside the amateur bands", 0, 1); return; }
    int kind = page == PG_HUNT ? PL_HUNT : PL_ACT;
    if (kind == PL_ACT && !P.active) { say("type the park or summit, touch START first", 0, 1); return; }
    struct pl_qso q; pl_qso_new(&q, kind, fld[F_CALL], d, t, khz, mode, sub);
    if (!pl_call_ok(q.call)) { say("call?", 0, 1); return; }
    if (fld[F_RS][0]) pl__cpy(q.rs, fld[F_RS], sizeof q.rs);
    if (fld[F_RR][0]) pl__cpy(q.rr, fld[F_RR], sizeof q.rr);
    char x[24]; pl__cpy(x, fld[F_X], sizeof x); pl__upper(x);
    if (kind == PL_HUNT) { if (!pl_ref_kind(x)) { say("their ref? US-1234 or W4C/CM-001", 0, 1); return; } pl_set_ref(&q, x); }
    else if (x[0]) {
        if (pl_ref_kind(x)) pl_set_ref(&q, x);
        else if (x[0] >= 'A' && x[0] <= 'Z' && x[1] >= 'A' && x[1] <= 'Z' && !x[2]) { q.st[0] = x[0]; q.st[1] = x[1]; q.st[2] = 0; }
        else { say("P2P: park K-4567, summit W7W/KG-001, state AL", 0, 1); return; }
    }
    int r = pl_log(&P, &q);
    if (r < 0) { say(err_text(r), 0, 1); return; }
    const struct pl_qso *o = &P.q[r];
    char l[80], *p = l; *p = 0; p = ps(p, kind == PL_HUNT ? "hunt " : ""); p = ps(p, o->call); *p++ = ' ';
    p = ps(p, pl_band_name(o->band)); *p++ = ' '; p = ps(p, o->sub[0] ? o->sub : o->mode);
    if (o->ref[0]) { p = ps(p, pl_sota_ok(o->ref) ? " summit " : " park "); p = ps(p, o->ref); }
    if (o->dupe) p = ps(p, " DUPE");
    else if (kind == PL_ACT) { p = ps(p, " ("); counters(p); p += pl__len(p); p = ps(p, ")"); }
    icap_decode_out(l);
    say(o->dupe ? "logged as a DUPE (not counted): " : "logged: ", o->call, o->dupe);
    fld[F_CALL][0] = fld[F_X][0] = fld[F_RS][0] = fld[F_RR][0] = 0; foc = F_CALL;
}
static void export_all(void)
{
    if (!P.me[0]) { say("set your call first (HOMEBREW > SETTINGS)", 0, 1); return; }
    nexp = pl_export(&P, E, PL_NEXP);
    char b[48], *p = pu(b, (uint32_t)nexp); ps(p, nexp == 1 ? " file written to LOGS" : " files written to LOGS");
    int bad = 0; for (int i = 0; i < nexp; i++) bad |= E[i].err != 0;
    say(nexp ? b : "nothing to export: no activator contacts", bad ? " (with errors)" : 0, bad);
    char l[48]; p = ps(l, "export: "); p = pu(p, (uint32_t)nexp); ps(p, " files"); icap_decode_out(l);
}

/* ---------------------------------------------------------------- screen */
static void btn(int x, int y, int w, int h, const char *t, gfx_px c)
{
    gfx_fill(&S, x, y, w, h, c); gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (h - 16) / 2, t, GFX_FONT_S, C_TXT);
}
static void field(int f, int x, int y, int w, const char *label, const char *hint, int red)
{
    if (label) { gfx_text(&S, x, y + 3, label, GFX_FONT_S, C_DIM); int lw = gfx_text_w(label, GFX_FONT_S) + 4; x += lw; w -= lw; }
    gfx_fill(&S, x, y, w, 22, red ? GFX_ARGB(0xff, 0x50, 0x18, 0x18) : C_FLD);
    gfx_frame(&S, x, y, w, 22, foc == f ? C_FOC : C_BTN);
    const char *t = fld[f][0] ? fld[f] : hint;
    gfx_text(&S, x + 4, y + 3, t, GFX_FONT_S, fld[f][0] ? C_TXT : C_DIM);
    if (foc == f) { int cx = x + 4 + (fld[f][0] ? gfx_text_w(fld[f], GFX_FONT_S) : 0); gfx_fill(&S, cx, y + 4, 2, 14, C_FOC); }
}
static void title(void)
{
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "POTA/SOTA", GFX_FONT_S, C_ACC);
    static const char *const T[3] = { "ACTIVATE", "HUNT", "EXPORT" };
    static const int TX[4] = { 86, 166, 214, 270 };
    for (int i = 0; i < 3; i++) {
        if (i == page) gfx_fill(&S, TX[i] - 4, 1, TX[i + 1] - TX[i] - 2, 18, C_BTN);
        gfx_text(&S, TX[i], 2, T[i], GFX_FONT_S, i == page ? C_ACC : C_TXT);
    }
    uint32_t khz; char m[13], s[8], t[40]; radio(&khz, m, s);
    char *p = pu(t, khz / 1000u); *p++ = '.'; uint32_t r = khz % 1000u;
    *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); *p++ = ' ';
    p = ps(p, pl_band(khz) ? pl_band_name(pl_band(khz)) : "--"); *p++ = ' '; ps(p, s[0] ? s : m);
    gfx_text(&S, 316, 2, t, GFX_FONT_S, pl_band(khz) ? C_TXT : C_BAD);
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void keyboard(void)
{
    osk_draw(&S, 0, KY, W, KH);
    osk__key(&S, 9 * (W / 10), KY + 3 * (KH / 5), W / 10, KH / 5, "-", OSK_KEY);   /* '?' is '-' here (US-1234)   */
}
static void line(int y, const struct pl_qso *o)
{
    char t[80], *p = t; uint32_t tm = o->time;
    *p++ = (char)('0' + tm / 100000u); *p++ = (char)('0' + tm / 10000u % 10u); *p++ = ':'; *p++ = (char)('0' + tm / 1000u % 10u); *p++ = (char)('0' + tm / 100u % 10u); *p++ = ' ';
    p = ps(p, o->call); while (p < t + 18) *p++ = ' ';
    p = ps(p, o->rs[0] ? o->rs : "-"); *p++ = '/'; p = ps(p, o->rr[0] ? o->rr : "-"); *p++ = ' ';
    p = ps(p, pl_band_name(o->band)); *p++ = ' '; p = ps(p, o->sub[0] ? o->sub : o->mode);
    if (o->ref[0]) { *p++ = ' '; p = ps(p, o->ref); } else if (o->st[0]) { *p++ = ' '; p = ps(p, o->st); }
    if (o->src == PL_SRC_FT) p = ps(p, " FT");
    if (o->dupe) p = ps(p, " DUPE");
    *p = 0; gfx_text(&S, 6, y, t, GFX_FONT_S, o->dupe ? C_BAD : C_TXT);
}
static void list(int kind, int y0, int n)                    /* the last n contacts of this kind (today's first)   */
{
    int idx[8], k = 0;
    for (int i = P.nq - 1; i >= 0 && k < n; i--) if (P.q[i].kind == kind && (kind == PL_HUNT || (P.q[i].pk & P.amask))) idx[k++] = i;
    if (!k) { gfx_text(&S, 6, y0, kind == PL_HUNT ? "no parks hunted today" : "no contacts yet", GFX_FONT_S, C_DIM); return; }
    for (int i = 0; i < k; i++) line(y0 + i * 17, &P.q[idx[i]]);
}
static void draw(void)
{
    if (V.half) {                                            /* no full screen: POTA needs it                       */
        gfx_fill(&S, 0, 0, S.w, S.h, C_BG); title();
        gfx_text(&S, 8, 30, "POTA needs the full screen:", GFX_FONT_S, C_BAD);
        gfx_text(&S, 8, 48, "HOMEBREW > SETTINGS > Module region (t2exec=1)", GFX_FONT_S, C_TXT);
        gfx_text(&S, 8, 66, "is off, or the radio is transmitting. EXIT ends.", GFX_FONT_S, C_DIM);
        view_present(&V); dirty = 0; return;
    }
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG); title();
    char t[80], *p;
    if (page == PG_ACT && !P.active) {
        field(F_PARK, 6, 24, 376, "Ref", "US-1234 / W4C/CM-001 (more: ,)", 0);
        btn(390, 24, 84, 22, "START", C_GO);
        gfx_text(&S, 6, 52, "Park US-1234 (two-fer US-1234,US-5678), summit", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 69, "W4C/CM-001 or both, then START. FT8 / FT4 / JS8", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 86, "contacts made meanwhile are picked up later.", GFX_FONT_S, C_DIM);
        int any = 0, y = 106;                                /* today's park- and summit-days so far                */
        for (int i = 0; i < P.npark && y < 122; i++) { int c = pl_count(&P, i, today), need = pl_need(P.parks[i]); if (!c) continue;
            p = ps(t, any++ ? "      " : "today "); p = ps(p, P.parks[i]); *p++ = ' '; p = pu(p, (uint32_t)c);
            if (c >= need) ps(p, " (valid)"); else { *p++ = '/'; pu(p, (uint32_t)need); }
            gfx_text(&S, 6, y, t, GFX_FONT_S, c >= need ? C_OK : C_TXT); y += 17; }
    } else if (page == PG_ACT) {
        p = t; for (int i = 0, k = 0; i < P.npark; i++) if (P.amask >> i & 1) { if (k++) *p++ = ','; p = ps(p, P.parks[i]); }
        p = ps(p, " since "); uint32_t s = P.act_time;
        *p++ = (char)('0' + s / 100000u); *p++ = (char)('0' + s / 10000u % 10u); *p++ = ':'; *p++ = (char)('0' + s / 1000u % 10u); *p++ = (char)('0' + s / 100u % 10u); *p = 0;
        gfx_text(&S, 6, 26, t, GFX_FONT_S, C_TXT);
        int ok = counters(t), tw = gfx_text_w(t, GFX_FONT_L);
        if (330 + tw > 404) gfx_text(&S, 402 - gfx_text_w(t, GFX_FONT_S), 26, t, GFX_FONT_S, ok ? C_OK : C_ACC);   /* "7/10 3/4" */
        else gfx_text(&S, 330, 22, t, GFX_FONT_L, ok ? C_OK : C_ACC);
        btn(408, 23, 66, 22, "STOP", GFX_ARGB(0xff, 0x80, 0x28, 0x20));
        uint32_t khz; char m[13], sb[8]; radio(&khz, m, sb);
        int dup = fld[F_CALL][0] && pl_is_dupe(&P, PL_ACT, fld[F_CALL], 0, khz, m, today);
        int again = 0;                                       /* on a summit: this station already counted       */
        if (!dup && fld[F_CALL][0]) for (int i = 0; i < P.npark; i++) if ((P.amask >> i & 1) && pl_sota_ok(P.parks[i])) again = pl_worked(&P, fld[F_CALL], today);
        field(F_CALL, 6, 48, 150, "Call", "", dup); field(F_RS, 160, 48, 62, "S", pl_mgroup(m) == PL_CW ? "599" : pl_mgroup(m) == PL_PH ? "59" : "", 0);
        field(F_RR, 226, 48, 62, "R", pl_mgroup(m) == PL_CW ? "599" : pl_mgroup(m) == PL_PH ? "59" : "", 0);
        field(F_X, 292, 48, 118, "P2P", "ref/ST", 0); btn(414, 48, 60, 22, "LOG", C_GO);
        if (dup) { gfx_text(&S, 6, 72, "DUPE: worked on this band and mode today", GFX_FONT_S, C_BAD); list(PL_ACT, 89, 2); }
        else if (again) { gfx_text(&S, 6, 72, "worked today: not a new station for the summit", GFX_FONT_S, C_ACC); list(PL_ACT, 89, 2); }
        else list(PL_ACT, 72, 3);                            /* 72 / 89 / 106: the status line is at KY - 18       */
    } else if (page == PG_HUNT) {
        int np = 0; for (int i = 0; i < P.nq; i++) if (P.q[i].kind == PL_HUNT && P.q[i].date == today && !P.q[i].dupe) np++;
        p = ps(t, "parks / summits worked today: "); pu(p, (uint32_t)np); gfx_text(&S, 6, 26, t, GFX_FONT_S, C_TXT);
        uint32_t khz; char m[13], sb[8]; radio(&khz, m, sb);
        char x[24]; pl__cpy(x, fld[F_X], sizeof x); pl__upper(x);
        int dup = pl_ref_kind(x) && pl_is_dupe(&P, PL_HUNT, fld[F_CALL], x, khz, m, today);
        field(F_CALL, 6, 48, 140, "Call", "", 0); field(F_X, 150, 48, 128, "Ref", "US-1234", dup);
        field(F_RS, 282, 48, 62, "S", "", 0); field(F_RR, 348, 48, 62, "R", "", 0); btn(414, 48, 60, 22, "LOG", C_GO);
        if (dup) { gfx_text(&S, 6, 72, pl_sota_ok(x) ? "DUPE: this summit today (any band)" : "DUPE: this park on this band today", GFX_FONT_S, C_BAD); list(PL_HUNT, 89, 2); }
        else list(PL_HUNT, 72, 3);
    } else {
        btn(6, 24, 120, 22, "EXPORT", C_GO);
        gfx_text(&S, 134, 26, "one ADIF file per park / summit and UTC day", GFX_FONT_S, C_DIM);
        if (nexp < 0) {
            gfx_text(&S, 6, 56, "EXPORT writes LOGS\\P<yymmdd><A-Z>.ADI per park-day", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 73, "(S...ADI per summit-day) and LOGS\\POTAEXP.TXT with", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 90, "the name for pota.app (call@park-yyyymmdd.adi).", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 107, "S files go to SOTA's database as they are.", GFX_FONT_S, C_TXT);
        }
        int first = nexp > 9 ? nexp - 9 : 0;
        for (int i = first; i < nexp; i++) {
            const struct pl_exp *e = &E[i]; int y = 52 + (i - first) * 20;
            int need = e->kind == PL_SOTA ? PL_VALID_SOTA : PL_VALID;
            p = ps(t, e->file + 5); p = ps(p, "  "); p = ps(p, e->longname); p = ps(p, "  "); p = pu(p, (uint32_t)e->valid);
            if (e->err) ps(p, " ERROR"); else if (e->valid >= need) ps(p, " valid"); else { *p++ = '/'; pu(p, (uint32_t)need); }
            gfx_text(&S, 6, y, t, GFX_FONT_S, e->err ? C_BAD : e->valid >= need ? C_OK : C_TXT);
        }
    }
    gfx_fill(&S, 0, KY - 18, W, 17, C_BG);
    if (msg[0]) gfx_text(&S, 6, KY - 18, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
    else if (!P.me[0]) gfx_text(&S, 6, KY - 18, "no call set: HOMEBREW > SETTINGS > Call sign", GFX_FONT_S, C_BAD);
    if (page != PG_EXP) keyboard();
    else { gfx_text(&S, 6, 232, "Receive only. No park or summit list: type the reference.", GFX_FONT_S, C_DIM); }
    view_present(&V); dirty = 0;
}

/* ---------------------------------------------------------------- input */
static void ch(int c)
{
    if (page == PG_EXP) { if (c == 0x0d) export_all(); return; }
    if (page == PG_ACT && !P.active) foc = F_PARK;
    else if (foc == F_PARK) foc = F_CALL;
    char *f = fld[foc]; int n = pl__len(f);
    if (c == 0x0d) { if (foc == F_PARK) start(); else log_it(); return; }
    if (c == 0x08) { if (n) f[n - 1] = 0; dirty = 1; return; }
    if (c == 0x1b) { f[0] = 0; dirty = 1; return; }
    if (c == ' ' && foc != F_PARK) { foc = foc == F_CALL ? F_RS : foc == F_RS ? F_RR : foc == F_RR ? F_X : F_CALL; dirty = 1; return; }
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < ' ' || c > '~' || n >= FMAX[foc]) return;
    if (foc == F_RS || foc == F_RR) { if (!((c >= '0' && c <= '9') || c == '-' || c == '+')) return; }
    else if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-' || (foc == F_PARK && (c == ',' || c == ' ')))) return;
    f[n] = (char)c; f[n + 1] = 0; msg[0] = 0; dirty = 1;
}
static void touch(int x, int y)
{
    if (y < 20) {
        if (x >= 82 && x < 162) page = PG_ACT; else if (x >= 162 && x < 210) page = PG_HUNT; else if (x >= 210 && x < 300) page = PG_EXP;
        else if (x >= 300 && x < 450) { bicat_rx_panel(); }
        else if (x >= 450) {
            static const char *const AB[] = { "Parks and Summits on the Air log:", "activator, hunter and chaser, dupes,",
                                              "10 QSOs a park, 4 stations a summit,", "FT8 / FT4 / JS8 contacts picked up,",
                                              "one ADIF file per park / summit and", "UTC day. No park or summit list:",
                                              "type the reference. Receive only." };
            about_show(&S, "POTA/SOTA", VERSION, "pota", AB, 7);
        }
        if (page == PG_ACT && !P.active) foc = F_PARK; else if (page != PG_EXP && foc == F_PARK) foc = F_CALL;
        msg[0] = 0; dirty = 1; return;
    }
    if (page != PG_EXP && y >= KY) { int k = osk_hit(0, KY, W, KH, x, y); if (k == '?') k = '-'; if (k) ch(k); return; }
    if (page == PG_EXP) { if (y >= 24 && y < 46 && x < 126) export_all(); return; }
    if (page == PG_ACT && !P.active) { if (y >= 24 && y < 46) { if (x >= 390) start(); else foc = F_PARK; dirty = 1; } return; }
    if (page == PG_ACT && y >= 23 && y < 45 && x >= 408) { stop(); return; }
    if (y >= 48 && y < 70) {
        if (x >= 414) { log_it(); return; }
        if (page == PG_ACT) foc = x < 158 ? F_CALL : x < 224 ? F_RS : x < 290 ? F_RR : F_X;
        else foc = x < 148 ? F_CALL : x < 280 ? F_X : x < 346 ? F_RS : F_RR;
        dirty = 1;
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0) { icap_set_line(0, "POTA: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = V.s;
    char me[12], grid[8]; vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid);
    uint32_t need = (uint32_t)sizeof(struct pl_qso) * PL_NREC, hs = icap_heap_size();
    int maxq = hs >= need ? PL_NREC : (int)(hs / sizeof(struct pl_qso));
    pl_init(&P, (struct pl_qso *)icap_heap(), maxq, me, "", grid);
    uint32_t t; if (now(&today, &t)) today = 0;
    int n = today ? pl_load(&P, today) : 0;
    if (pl_resume(&P)) { page = PG_ACT; foc = F_CALL; pickup(); if (!msg[0]) say("activation resumed", 0, 0); }
    else if (n) { char b[40], *p = pu(b, (uint32_t)n); ps(p, " contacts today"); say(b, 0, 0); }
    if (!today) say("no clock: set the radio's clock (UTC)", 0, 1);
    struct bicat_input ev; uint32_t last = 0; int quit = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_CHAR) ch(ev.code);
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&V, &ev); if (y >= 0 && !V.half) touch(ev.x, y); }
        }
        if (dirty || icap_ticks() - last >= 1000u) { uint32_t d; if (!now(&d, &t)) today = d; last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    view_close(&V);
    return 0;
}
