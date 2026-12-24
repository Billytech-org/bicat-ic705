/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * POTA - B-ICAT Parks on the Air log (v1.0, docs/superpowers/specs/2026-12-24-eight-features-design.md feature 8). Full
 * screen, three pages:
 *   ACTIVATE  type the park (two for a two-fer: US-1234,US-5678), START; then call, reports and an optional park-to-
 *             park reference or state per contact, LOG. The counter shows the contacts toward the 10 a valid activation
 *             needs (per park, UTC day); a dupe (same call, band, mode group, park, day) is marked red and not counted.
 *             FT8 / FT4 / JS8 contacts made in their own apps while the activation runs are picked up from
 *             LOGS\ICAPQSO.ADI when POTA starts again and at STOP (the FT apps do not change). STOP ends it.
 *   HUNT      parks worked from home: call and their park; dupes by park, band and day.
 *   EXPORT    one ADIF file per park and UTC day in LOGS (8.3 names, P261224A.ADI); LOGS\POTAEXP.TXT gives each one's
 *             name for POTA's uploader (N0ABC@US-1234-20261224.adi): rename on the PC, then upload.
 * Band and mode come from the radio when LOG is touched; the time is the radio's clock (UTC). No park list is shipped
 * (owner decision D15): the reference is typed. Receive only: POTA.APP never transmits.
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
#define VERSION "1.0"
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
static char fld[F_NF][24];
static const uint8_t FMAX[F_NF] = { 23, 11, 4, 4, 11 };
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
         : e == PL_E_PARK ? "park? like US-1234 (two: US-1234,US-5678)" : "SD card error: not logged";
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
static void stop(void)
{
    pickup();
    int c = pl_count(&P, 0, today);
    for (int i = 0; i < P.npark; i++) if (P.amask >> i & 1) { c = pl_count(&P, i, today); break; }
    char l[64], *p = ps(l, "stop, "); p = pu(p, (uint32_t)c); ps(p, " contacts counted"); icap_decode_out(l);   /* B-ICAT adds "POTA" */
    pl_stop(&P); say(l, 0, 0); foc = F_PARK;
}
/* the activation's counter: the smallest count of its parks today */
static int counter(void)
{
    int c = -1;
    for (int i = 0; i < P.npark; i++) if (P.amask >> i & 1) { int k = pl_count(&P, i, today); if (c < 0 || k < c) c = k; }
    return c < 0 ? 0 : c;
}
static void log_it(void)
{
    uint32_t d, t, khz; char mode[13], sub[8];
    if (now(&d, &t)) { say("no clock: set the radio's clock", 0, 1); return; }
    if (d != today) today = d;
    radio(&khz, mode, sub);
    if (!pl_band(khz)) { say("the radio is outside the amateur bands", 0, 1); return; }
    int kind = page == PG_HUNT ? PL_HUNT : PL_ACT;
    if (kind == PL_ACT && !P.active) { say("type the park and touch START first", 0, 1); return; }
    struct pl_qso q; pl_qso_new(&q, kind, fld[F_CALL], d, t, khz, mode, sub);
    if (!pl_call_ok(q.call)) { say("call?", 0, 1); return; }
    if (fld[F_RS][0]) pl__cpy(q.rs, fld[F_RS], sizeof q.rs);
    if (fld[F_RR][0]) pl__cpy(q.rr, fld[F_RR], sizeof q.rr);
    char x[24]; pl__cpy(x, fld[F_X], sizeof x); pl__upper(x);
    if (kind == PL_HUNT) { if (!pl_ref_ok(x)) { say("their park? like US-1234", 0, 1); return; } pl_set_ref(&q, x); }
    else if (x[0]) {
        if (pl_ref_ok(x)) pl_set_ref(&q, x);
        else if (x[0] >= 'A' && x[0] <= 'Z' && x[1] >= 'A' && x[1] <= 'Z' && !x[2]) { q.st[0] = x[0]; q.st[1] = x[1]; q.st[2] = 0; }
        else { say("P2P / ST: a park (K-4567) or a state (AL)", 0, 1); return; }
    }
    int r = pl_log(&P, &q);
    if (r < 0) { say(err_text(r), 0, 1); return; }
    const struct pl_qso *o = &P.q[r];
    char l[80], *p = l; *p = 0; p = ps(p, kind == PL_HUNT ? "hunt " : ""); p = ps(p, o->call); *p++ = ' ';
    p = ps(p, pl_band_name(o->band)); *p++ = ' '; p = ps(p, o->sub[0] ? o->sub : o->mode);
    if (o->ref[0]) { p = ps(p, " park "); p = ps(p, o->ref); }
    if (o->dupe) p = ps(p, " DUPE");
    else if (kind == PL_ACT) { p = ps(p, " ("); p = pu(p, (uint32_t)counter()); p = ps(p, "/10)"); }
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
    gfx_text(&S, 6, 2, "POTA", GFX_FONT_S, C_ACC);
    static const char *const T[3] = { "ACTIVATE", "HUNT", "EXPORT" };
    static const int TX[4] = { 48, 132, 188, 252 };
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
        field(F_PARK, 6, 24, 376, "Park", "US-1234 (two-fer: US-1234,US-5678)", 0);
        btn(390, 24, 84, 22, "START", C_GO);
        gfx_text(&S, 6, 52, "Type the park reference, then START. Band and", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 69, "mode come from the radio; FT contacts made in", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 86, "FT8 / FT4 / JS8 meanwhile are picked up later.", GFX_FONT_S, C_DIM);
        int any = 0, y = 106;                                /* today's park-days so far                            */
        for (int i = 0; i < P.npark && y < 122; i++) { int c = pl_count(&P, i, today); if (!c) continue;
            p = ps(t, any++ ? "      " : "today "); p = ps(p, P.parks[i]); *p++ = ' '; p = pu(p, (uint32_t)c); ps(p, c >= PL_VALID ? " (valid)" : "/10");
            gfx_text(&S, 6 + (any - 1) * 0, y, t, GFX_FONT_S, c >= PL_VALID ? C_OK : C_TXT); y += 17; }
    } else if (page == PG_ACT) {
        p = t; for (int i = 0, k = 0; i < P.npark; i++) if (P.amask >> i & 1) { if (k++) *p++ = ','; p = ps(p, P.parks[i]); }
        p = ps(p, " since "); uint32_t s = P.act_time;
        *p++ = (char)('0' + s / 100000u); *p++ = (char)('0' + s / 10000u % 10u); *p++ = ':'; *p++ = (char)('0' + s / 1000u % 10u); *p++ = (char)('0' + s / 100u % 10u); *p = 0;
        gfx_text(&S, 6, 26, t, GFX_FONT_S, C_TXT);
        int c = counter(); p = pu(t, (uint32_t)c); ps(p, "/10");
        gfx_text(&S, 330, 22, t, GFX_FONT_L, c >= PL_VALID ? C_OK : C_ACC);
        btn(408, 23, 66, 22, "STOP", GFX_ARGB(0xff, 0x80, 0x28, 0x20));
        uint32_t khz; char m[13], sb[8]; radio(&khz, m, sb);
        int dup = fld[F_CALL][0] && pl_is_dupe(&P, PL_ACT, fld[F_CALL], 0, khz, m, today);
        field(F_CALL, 6, 48, 150, "Call", "", dup); field(F_RS, 160, 48, 62, "S", pl_mgroup(m) == PL_CW ? "599" : pl_mgroup(m) == PL_PH ? "59" : "", 0);
        field(F_RR, 226, 48, 62, "R", pl_mgroup(m) == PL_CW ? "599" : pl_mgroup(m) == PL_PH ? "59" : "", 0);
        field(F_X, 292, 48, 118, "P2P", "park/ST", 0); btn(414, 48, 60, 22, "LOG", C_GO);
        if (dup) { gfx_text(&S, 6, 72, "DUPE: worked on this band and mode today", GFX_FONT_S, C_BAD); list(PL_ACT, 89, 2); }
        else list(PL_ACT, 72, 3);                            /* 72 / 89 / 106: the status line is at KY - 18       */
    } else if (page == PG_HUNT) {
        int np = 0; for (int i = 0; i < P.nq; i++) if (P.q[i].kind == PL_HUNT && P.q[i].date == today && !P.q[i].dupe) np++;
        p = ps(t, "parks hunted today: "); pu(p, (uint32_t)np); gfx_text(&S, 6, 26, t, GFX_FONT_S, C_TXT);
        uint32_t khz; char m[13], sb[8]; radio(&khz, m, sb);
        char x[24]; pl__cpy(x, fld[F_X], sizeof x); pl__upper(x);
        int dup = pl_ref_ok(x) && pl_is_dupe(&P, PL_HUNT, fld[F_CALL], x, khz, m, today);
        field(F_CALL, 6, 48, 140, "Call", "", 0); field(F_X, 150, 48, 128, "Park", "US-1234", dup);
        field(F_RS, 282, 48, 62, "S", "", 0); field(F_RR, 348, 48, 62, "R", "", 0); btn(414, 48, 60, 22, "LOG", C_GO);
        if (dup) { gfx_text(&S, 6, 72, "DUPE: this park on this band today", GFX_FONT_S, C_BAD); list(PL_HUNT, 89, 2); }
        else list(PL_HUNT, 72, 3);
    } else {
        btn(6, 24, 120, 22, "EXPORT", C_GO);
        gfx_text(&S, 134, 26, "one ADIF file per park and UTC day", GFX_FONT_S, C_DIM);
        if (nexp < 0) {
            gfx_text(&S, 6, 56, "EXPORT writes LOGS\\P<yymmdd><A-Z>.ADI for every", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 73, "park-day in LOGS\\POTALOG.ADI, and LOGS\\POTAEXP.TXT", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 90, "with the name to give each one before you upload", GFX_FONT_S, C_TXT);
            gfx_text(&S, 6, 107, "it at pota.app (call@park-yyyymmdd.adi).", GFX_FONT_S, C_TXT);
        }
        int first = nexp > 9 ? nexp - 9 : 0;
        for (int i = first; i < nexp; i++) {
            const struct pl_exp *e = &E[i]; int y = 52 + (i - first) * 20;
            p = ps(t, e->file + 5); p = ps(p, "  "); p = ps(p, e->longname); p = ps(p, "  "); p = pu(p, (uint32_t)e->valid);
            ps(p, e->err ? " ERROR" : e->valid >= PL_VALID ? " valid" : "/10");
            gfx_text(&S, 6, y, t, GFX_FONT_S, e->err ? C_BAD : e->valid >= PL_VALID ? C_OK : C_TXT);
        }
    }
    gfx_fill(&S, 0, KY - 18, W, 17, C_BG);
    if (msg[0]) gfx_text(&S, 6, KY - 18, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
    else if (!P.me[0]) gfx_text(&S, 6, KY - 18, "no call set: HOMEBREW > SETTINGS > Call sign", GFX_FONT_S, C_BAD);
    if (page != PG_EXP) keyboard();
    else { gfx_text(&S, 6, 232, "Receive only. Park list not included: type the reference.", GFX_FONT_S, C_DIM); }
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
        if (x >= 44 && x < 128) page = PG_ACT; else if (x >= 128 && x < 184) page = PG_HUNT; else if (x >= 184 && x < 300) page = PG_EXP;
        else if (x >= 300 && x < 450) { bicat_rx_panel(); }
        else if (x >= 450) {
            static const char *const AB[] = { "Parks on the Air log: activator and", "hunter, dupes, the 10-contact counter,",
                                              "FT8 / FT4 / JS8 contacts picked up,", "one ADIF file per park and UTC day.",
                                              "No park list included: type the", "reference. Receive only." };
            about_show(&S, "POTA", VERSION, "pota", AB, 6);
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
