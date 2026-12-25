/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * CONTEST - B-ICAT contest logger (v1.0, docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G27). Full screen, four pages:
 *   LOG     the contest, our exchange, QSOs, the claimed score and the rate (last 10 and 60 minutes, per hour); call,
 *           exchange and reports, LOG. While the call is typed: DUPE (red), EXCH? (amber), NEW MULT / new (green).
 *           Band, frequency and mode come from the radio when LOG is touched, the time from the radio's clock (UTC).
 *   LIST    every contact, newest first: FIX (call, exchange, reports again) and DEL (touch twice).
 *   EXPORT  Cabrillo 3.0 and ADIF of the log (LOGS\FD0001.LOG / .ADI), FT8 / FT4 / JS8 contacts picked up from
 *           LOGS\ICAPQSO.ADI (the FT apps do not change; an FT contact has no exchange: BAD until FIX, GRID takes their
 *           square), NEW (touch twice) starts the next log.
 *   SETUP   the contest kind, our exchange, the Field Day power multiplier and the dupe rule; SAVE writes CONTEST.CFG
 *           (the setup wizard writes the same file, with the Cabrillo header values).
 * Logging only: CONTEST.APP never transmits, never tunes and never changes the mode.
 * Algorithm sources: apps/contest/ctlog.h, apps/common/cabrillo.h, apps/common/kvstr.h, apps/pota/potalog.h. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/osk.h"
#include "ctlog.h"
#include "../common/kvstr.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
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
#define C_RED  GFX_ARGB(0xff, 0x80, 0x28, 0x20)
#define KY 140
#define KH 110

/* ---------------------------------------------------------------- CONTEST.CFG (tools/cfgschema.py CONTEST, the drift test reads this table) */
static const struct kvs_ck CT_CK[] = {
    { "contest", 'c', "FD", 0, 0, "FD WFD SERIAL STATE CQZ ITUZ GRID" },
    { "exch", 't', "", 0, 15, "" },
    { "name", 't', "", 0, 31, "" },
    { "power", 'c', "2", 0, 0, "1 2 5" },
    { "dupe", 'c', "bm", 0, 0, "bm b 1" },
    { "cat_op", 'c', "SINGLE-OP", 0, 0, "SINGLE-OP MULTI-OP CHECKLOG" },
    { "cat_assisted", 'c', "NON-ASSISTED", 0, 0, "NON-ASSISTED ASSISTED" },
    { "cat_band", 'c', "ALL", 0, 0, "ALL 160M 80M 40M 20M 15M 10M 6M 2M 222 432" },
    { "cat_mode", 'c', "MIXED", 0, 0, "MIXED CW SSB DIGI RTTY FM" },
    { "cat_power", 'c', "LOW", 0, 0, "LOW QRP HIGH" },
    { "cat_station", 'c', "FIXED", 0, 0, "FIXED PORTABLE MOBILE ROVER EXPEDITION HQ SCHOOL" },
    { "cat_tx", 'c', "ONE", 0, 0, "ONE TWO LIMITED UNLIMITED" },
    { "location", 't', "", 0, 15, "" },
    { "operators", 't', "", 0, 47, "" },
    { "club", 't', "", 0, 31, "" },
};
enum { K_CONTEST, K_EXCH, K_NAME, K_POWER, K_DUPE, K_OP, K_ASSIST, K_BAND, K_MODE, K_PWR, K_STATION, K_TX, K_LOC, K_OPS, K_CLUB, K_N };
static char V[K_N][KVS_VMAX];
_Static_assert(sizeof(struct ct_qso) == 80 && sizeof(struct ct_qso) * CT_NREC <= 77824u, "the log fits the heap after the 20 KB stack");
static char cfgb[1024];

enum { PG_LOG, PG_LIST, PG_EXP, PG_SET };
enum { F_CALL, F_EXCH, F_RS, F_RR, F_SENT, F_NF };
static struct view VW; static struct gfx_surf S;
static struct ctlog L; static struct ct_exp E; static int exported;
static int page, foc = F_CALL, dirty = 1, fixing = -1, sel, top, setkind, setdupe;
static char fld[F_NF][CT_EXLEN];
static const uint8_t FMAX[F_NF] = { 11, 15, 3, 3, 15 };
static char msg[64]; static int msg_bad;
static uint32_t today, now_t, arm_del, arm_new;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static void say(const char *a, const char *b, int bad) { char *p = ps(msg, a); if (b) ps(p, b); msg_bad = bad; dirty = 1; }
static void vf(const char *name, char *out, int max)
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
    return e == PL_E_FULL ? "SD card full: not logged" : e == PL_E_LIST ? "the log is full: NEW starts another" : e == PL_E_CALL ? "call?"
         : e == CT_E_SENT ? "your exchange: SETUP" : "SD card error: not logged";
}
static int kidx(const char *list, const char *v)              /* the place of v among the choices (0 if none)       */
{
    int i = 0, n = pl__len(v);
    for (const char *w = list; *w; i++) {
        int k = 0; while (w[k] && w[k] != ' ') k++;
        if (k == n) { int j = 0; while (j < n && w[j] == v[j]) j++; if (j == n) return i; }
        w += k; while (*w == ' ') w++;
    }
    return 0;
}
static void word(const char *list, int i, char *out)          /* choice number i                                   */
{
    const char *w = list; while (i-- > 0 && *w) { while (*w && *w != ' ') w++; while (*w == ' ') w++; }
    int k = 0; while (w[k] && w[k] != ' ' && k < KVS_VMAX - 1) { out[k] = w[k]; k++; } out[k] = 0;
}
static void apply_cfg(int to_log)                             /* CONTEST.CFG values into the log                    */
{
    int k = ct_kind_of(V[K_CONTEST]); if (k < 0) k = CT_FD;
    L.pmult = V[K_POWER][0] - '0'; L.dupe_rule = V[K_DUPE][0] == 'b' && V[K_DUPE][1] == 'm' ? CT_DUPE_BM : V[K_DUPE][0] == 'b' ? CT_DUPE_B : CT_DUPE_ONCE;
    pl__cpy(L.name, V[K_NAME], sizeof L.name);
    if (to_log) {                                              /* an empty log takes the kind and our exchange       */
        L.kind = k; pl__cpy(L.sent, V[K_EXCH], sizeof L.sent);
        if (k == CT_GRID && !L.sent[0]) { pl__cpy(L.sent, L.grid, 5); }
        char x[CT_EXLEN]; if (!ct_exch(k, L.sent, x)) pl__cpy(L.sent, x, sizeof L.sent);
    }
}
static int live(void) { int n = 0; for (int i = 0; i < L.nq; i++) n += !L.q[i].del; return n; }

/* ---------------------------------------------------------------- actions */
static void pickup(void)
{
    uint32_t d, t; if (now(&d, &t)) return;
    int n = ct_pickup(&L, d, t);
    if (n > 0) { char b[8]; pu(b, (uint32_t)n); say(b, n == 1 ? " FT / JS8 contact picked up" : " FT / JS8 contacts picked up", 0); }
    else if (n < 0) say("pick-up: ", err_text(n), 1);
    else if (page == PG_EXP) say("no new FT / JS8 contacts", 0, 0);
    ct_stats(&L);
}
static void clear_fields(void) { fld[F_CALL][0] = fld[F_EXCH][0] = fld[F_RS][0] = fld[F_RR][0] = 0; foc = F_CALL; fixing = -1; }
static void log_it(void)
{
    if (fixing >= 0) {
        int r = ct_fix(&L, fixing, fld[F_CALL], fld[F_EXCH], fld[F_RS], fld[F_RR]);
        if (r) { say(err_text(r), 0, 1); return; }
        const struct ct_qso *o = &L.q[fixing]; char l[64], *p = ps(l, "fixed #"); p = pu(p, o->nr); *p++ = ' '; ps(p, o->call);
        icap_decode_out(l); say(l, o->bad ? " (exchange still BAD)" : 0, o->bad); clear_fields(); ct_stats(&L); return;
    }
    uint32_t d, t, khz; char mode[13], sub[8];
    if (now(&d, &t)) { say("no clock: set the radio's clock", 0, 1); return; }
    today = d; radio(&khz, mode, sub);
    if (!pl_band(khz)) { say("the radio is outside the amateur bands", 0, 1); return; }
    struct ct_qso q; memset(&q, 0, sizeof q);
    pl__cpy(q.call, fld[F_CALL], sizeof q.call); pl__cpy(q.exch, fld[F_EXCH], sizeof q.exch);
    pl__cpy(q.rs, fld[F_RS], sizeof q.rs); pl__cpy(q.rr, fld[F_RR], sizeof q.rr);
    pl__cpy(q.mode, mode, sizeof q.mode); pl__cpy(q.sub, sub, sizeof q.sub); q.date = d; q.time = t; q.khz = khz;
    int r = ct_log(&L, &q);
    if (r < 0) { say(err_text(r), 0, 1); return; }
    const struct ct_qso *o = &L.q[r]; ct_stats(&L);
    char l[80], *p = ps(l, "#"); p = pu(p, o->nr); *p++ = ' '; p = ps(p, o->call); *p++ = ' '; p = ps(p, pl_band_name(o->band)); *p++ = ' ';
    p = ps(p, o->sub[0] ? o->sub : o->mode); *p++ = ' '; p = ps(p, o->exch);
    if (o->dupe) p = ps(p, " DUPE"); else if (o->bad) p = ps(p, " BAD");
    icap_decode_out(l);                                       /* B-ICAT adds "CONTEST"                              */
    p = ps(l, o->dupe ? "DUPE (no points): " : o->bad ? "logged, exchange BAD: FIX in LIST: " : "logged: "); p = ps(p, o->call);
    if (!o->dupe && !o->bad) { p = ps(p, ", "); p = pu(p, (uint32_t)ct_points(&L, o)); ps(p, ct_points(&L, o) == 1 ? " point" : " points"); }
    say(l, 0, o->dupe || o->bad); clear_fields();
}
static void export_it(void)
{
    if (!L.me[0]) { say("set your call first (HOMEBREW > SETTINGS)", 0, 1); return; }
    pickup();
    struct ct_hdrv h = { V[K_OP], V[K_ASSIST], V[K_BAND], V[K_MODE], V[K_PWR], V[K_STATION], V[K_TX], V[K_LOC], V[K_OPS], V[K_CLUB] };
    int r = ct_export(&L, &h, &E); exported = 1;
    if (r) { say("export: ", err_text(r), 1); return; }
    char l[64], *p = ps(l, "export: "); p = ps(p, E.cab + 5); *p++ = ' '; p = pu(p, (uint32_t)E.n); ps(p, " QSOs"); icap_decode_out(l);
    say(E.cab + 5, E.left ? " written; BAD ones left out: FIX them" : " and .ADI written", E.left != 0);
}
static void new_log(void)
{
    uint32_t d, t; if (now(&d, &t)) { say("no clock: set the radio's clock", 0, 1); return; }
    if (icap_ticks() - arm_new > 4000u) { arm_new = icap_ticks(); say("touch NEW again within 4 s to start log ", 0, 1); pu(msg + pl__len(msg), L.logno + 1); return; }
    arm_new = 0; apply_cfg(1);
    int r = ct_new(&L, L.kind, L.sent, d, t); ct_stats(&L); exported = 0; sel = top = 0; clear_fields();
    char l[40], *p = ps(l, "new log "); pu(p, L.logno); icap_decode_out(l);
    say(r ? "CONTEST.STA not written: " : l, r ? err_text(r) : 0, r != 0);
}
static void save_setup(void)
{
    word(CT_CK[K_CONTEST].choices, setkind, V[K_CONTEST]); pl__cpy(V[K_EXCH], fld[F_SENT], 16);
    word(CT_CK[K_DUPE].choices, setdupe, V[K_DUPE]);
    int k = ct_kind_of(V[K_CONTEST]); char x[CT_EXLEN];
    if (k != CT_SERIAL && V[K_EXCH][0] && ct_exch(k, V[K_EXCH], x)) { say("your exchange? like ", CT_KIND[k].hint, 1); return; }
    if (k != CT_SERIAL && V[K_EXCH][0]) pl__cpy(V[K_EXCH], x, 16);
    int r = kvs_save("CONTEST.CFG", "# CONTEST.APP settings (also the setup wizard's). Written by CONTEST.APP SETUP.\r\n", CT_CK, K_N, V, cfgb, sizeof cfgb);
    int empty = !live(); apply_cfg(empty);
    if (empty) { ct_save_sta(&L); ct_stats(&L); }
    if (r) say("CONTEST.CFG not written: ", err_text(r), 1);
    else say(empty ? "saved; this log is " : "saved for the next log (NEW); this log stays ", CT_KIND[L.kind].name, 0);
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
static const int TX[5] = { 70, 106, 150, 206, 256 };
static void title(void)
{
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "CONTEST", GFX_FONT_S, C_ACC);
    static const char *const T[4] = { "LOG", "LIST", "EXPORT", "SETUP" };
    for (int i = 0; i < 4; i++) {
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
static void keyboard(void) { osk_draw(&S, 0, KY, W, KH); }
static void line(int y, const struct ct_qso *o, int hi)
{
    char t[80], *p = ps(t, "#"); uint32_t tm = o->time;
    p = pu(p, o->nr); while (p < t + 5) *p++ = ' ';
    *p++ = (char)('0' + tm / 100000u); *p++ = (char)('0' + tm / 10000u % 10u); *p++ = ':'; *p++ = (char)('0' + tm / 1000u % 10u); *p++ = (char)('0' + tm / 100u % 10u); *p++ = ' ';
    char *c = p; p = ps(p, o->call); while (p < c + 11) *p++ = ' ';
    p = ps(p, pl_band_name(o->band)); *p++ = ' '; c = p; p = ps(p, o->sub[0] ? o->sub : o->mode); while (p < c + 5) *p++ = ' ';
    if (ct_has_rst(L.kind)) { p = ps(p, o->rr[0] ? o->rr : "-"); *p++ = ' '; }
    p = ps(p, o->exch[0] ? o->exch : "-");
    if (o->src == PL_SRC_FT) p = ps(p, " FT");
    if (o->dupe) p = ps(p, " DUPE"); else if (o->bad) p = ps(p, " BAD");
    *p = 0;
    if (hi) gfx_fill(&S, 0, y - 1, W, 17, C_BTN);
    gfx_text(&S, 6, y, t, GFX_FONT_S, o->dupe || o->bad ? C_BAD : C_TXT);
}
static int nth_live(int k)                                   /* the k-th contact from the newest (not deleted)       */
{
    for (int i = L.nq - 1; i >= 0; i--) if (!L.q[i].del && k-- == 0) return i;
    return -1;
}
static void info(void)
{
    char t[80], *p = ps(t, CT_KIND[L.kind].id); *p++ = ' ';
    if (L.kind == CT_SERIAL) { p = ps(p, "next #"); p = pu(p, (uint32_t)ct_next_nr(&L)); } else p = ps(p, L.sent[0] ? L.sent : "(set yours: SETUP)");
    gfx_text(&S, 6, 24, t, GFX_FONT_S, L.sent[0] || L.kind == CT_SERIAL ? C_ACC : C_BAD);
    p = pu(t, (uint32_t)L.nqso); p = ps(p, " QSO  "); p = pu(p, L.score); p = ps(p, " pts  ");
    p = pu(p, (uint32_t)(ct_rate(&L, today, now_t, 10) * 6)); p = ps(p, "/h "); p = pu(p, (uint32_t)ct_rate(&L, today, now_t, 60)); ps(p, "/h");
    gfx_text(&S, 474 - gfx_text_w(t, GFX_FONT_S), 24, t, GFX_FONT_S, C_TXT);
}
static void draw(void)
{
    if (VW.half) {
        gfx_fill(&S, 0, 0, S.w, S.h, C_BG); title();
        gfx_text(&S, 8, 30, "CONTEST needs the full screen:", GFX_FONT_S, C_BAD);
        gfx_text(&S, 8, 48, "HOMEBREW > SETTINGS > Module region (t2exec=1)", GFX_FONT_S, C_TXT);
        gfx_text(&S, 8, 66, "is off, or the radio is transmitting. EXIT ends.", GFX_FONT_S, C_DIM);
        view_present(&VW); dirty = 0; return;
    }
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG); title();
    char t[80], *p;
    if (page == PG_LOG) {
        info();
        uint32_t khz; char m[13], sb[8]; radio(&khz, m, sb);
        int dup = fixing < 0 && fld[F_CALL][0] && ct_is_dupe(&L, fld[F_CALL], khz, m);
        char x[CT_EXLEN]; int xbad = fld[F_EXCH][0] && ct_exch(L.kind, fld[F_EXCH], x);
        int rst = ct_has_rst(L.kind), g = pl_mgroup(m);
        field(F_CALL, 6, 48, 150, "Call", "", dup);
        field(F_EXCH, 160, 48, rst ? 140 : 248, "Exch", CT_KIND[L.kind].hint, xbad);
        if (rst) { field(F_RS, 304, 48, 52, "S", g == PL_CW ? "599" : g == PL_PH ? "59" : "", 0); field(F_RR, 360, 48, 52, "R", g == PL_CW ? "599" : g == PL_PH ? "59" : "", 0); }
        btn(414, 48, 60, 22, fixing >= 0 ? "FIX" : "LOG", C_GO);
        if (fixing >= 0) { p = ps(t, "FIX #"); p = pu(p, L.q[fixing].nr); ps(p, ": change, touch FIX (here: cancel)"); gfx_text(&S, 6, 72, t, GFX_FONT_S, C_FOC); }
        else if (dup) { p = ps(t, "DUPE "); p = ps(p, pl_band_name(pl_band(khz))); *p++ = ' '; ps(p, g == PL_CW ? "CW" : g == PL_PH ? "phone" : "data"); gfx_text(&S, 6, 72, t, GFX_FONT_S, C_BAD); }
        else if (xbad) { p = ps(t, "EXCH? like "); ps(p, CT_KIND[L.kind].hint); gfx_text(&S, 6, 72, t, GFX_FONT_S, C_ACC); }
        else if (fld[F_CALL][0]) gfx_text(&S, 6, 72, fld[F_EXCH][0] && ct_new_mult(&L, khz, fld[F_EXCH]) ? "NEW MULT" : "new", GFX_FONT_S, C_OK);
        for (int k = 0, y = 89; k < 2; k++, y += 17) { int i = nth_live(k); if (i < 0) { if (!k) gfx_text(&S, 6, y, "no contacts yet", GFX_FONT_S, C_DIM); break; } line(y, &L.q[i], 0); }
    } else if (page == PG_LIST) {
        int n = live();
        if (!n) gfx_text(&S, 6, 26, "no contacts yet", GFX_FONT_S, C_DIM);
        if (sel >= n) sel = n ? n - 1 : 0;
        if (sel < top) top = sel;
        if (sel >= top + 11) top = sel - 10;
        for (int k = top, y = 24; k < n && k < top + 11; k++, y += 17) line(y, &L.q[nth_live(k)], k == sel);
        btn(6, 216, 70, 22, "UP", C_BTN); btn(82, 216, 70, 22, "DOWN", C_BTN);
        btn(250, 216, 100, 22, "FIX", C_GO); btn(356, 216, 118, 22, arm_del && icap_ticks() - arm_del < 4000u ? "DEL again" : "DEL", C_RED);
    } else if (page == PG_EXP) {
        btn(6, 24, 110, 22, "EXPORT", C_GO); btn(122, 24, 140, 22, "PICK UP FT", C_BTN);
        btn(374, 24, 100, 22, arm_new && icap_ticks() - arm_new < 4000u ? "NEW again" : "NEW", C_RED);
        p = ps(t, "log "); p = pu(p, L.logno); p = ps(p, ": "); p = pu(p, (uint32_t)L.nqso); p = ps(p, " QSOs, "); p = pu(p, (uint32_t)L.ndupe);
        p = ps(p, " dupes, "); p = pu(p, (uint32_t)L.nbad); p = ps(p, " BAD, score "); pu(p, L.score);
        gfx_text(&S, 6, 54, t, GFX_FONT_S, C_TXT);
        p = ps(t, "CONTEST: "); ps(p, ct_contest_id(&L));
        gfx_text(&S, 6, 71, t, GFX_FONT_S, L.name[0] || CT_KIND[L.kind].cab[0] ? C_TXT : C_ACC);
        if (!L.name[0] && !CT_KIND[L.kind].cab[0]) gfx_text(&S, 6, 88, "set the sponsor's name in CONTEST.CFG name= (wizard)", GFX_FONT_S, C_ACC);
        if (exported && !E.err) {
            p = ps(t, E.cab + 5); p = ps(p, " (Cabrillo 3.0), "); p = ps(p, E.adi + 5); ps(p, " (ADIF)");
            gfx_text(&S, 6, 108, t, GFX_FONT_S, C_OK);
            p = pu(t, (uint32_t)(E.n - E.left)); p = ps(p, " in Cabrillo, "); p = pu(p, (uint32_t)E.n); p = ps(p, " in ADIF");
            if (E.left) { p = ps(p, "; "); p = pu(p, (uint32_t)E.left); ps(p, " BAD left out"); }
            gfx_text(&S, 6, 125, t, GFX_FONT_S, E.left ? C_ACC : C_TXT);
        } else {
            gfx_text(&S, 6, 108, "EXPORT writes LOGS\\<kind><log>.LOG (Cabrillo 3.0)", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 125, "and .ADI. PICK UP FT takes FT8 / FT4 / JS8 contacts", GFX_FONT_S, C_DIM);
            gfx_text(&S, 6, 142, "made in their apps since the log started.", GFX_FONT_S, C_DIM);
        }
        gfx_text(&S, 6, 176, "NEW keeps this log in LOGS\\CONTEST.ADI and starts", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 193, "the next one (the kind and exchange from SETUP).", GFX_FONT_S, C_DIM);
    } else {
        p = ps(t, "Contest  "); ps(p, CT_KIND[setkind].name);
        btn(6, 24, 230, 22, t, C_BTN);
        static const char *const DR[3] = { "Dupes: band + mode", "Dupes: band", "Dupes: once" };
        btn(244, 24, 230, 22, DR[setdupe], C_BTN);
        field(F_SENT, 6, 50, 300, "Mine", CT_KIND[setkind].hint, 0);
        p = ps(t, "Power x"); ps(p, V[K_POWER]); btn(314, 50, 76, 22, t, C_BTN);
        btn(396, 50, 78, 22, "SAVE", C_GO);
        gfx_text(&S, 6, 78, setkind == CT_SERIAL ? "Mine: nothing to set, CONTEST sends 599 and the number." :
                            setkind == CT_FD || setkind == CT_WFD ? "Mine: your class and section, like the hint." :
                            setkind == CT_GRID ? "Mine: your square (empty: your locator's)." : "Mine: what you send after the report.", GFX_FONT_S, C_DIM);
        gfx_text(&S, 6, 98, "Power x: FD multiplier (rules). Cabrillo values: wizard.", GFX_FONT_S, C_DIM);
    }
    if (page == PG_LOG || page == PG_SET) {
        gfx_fill(&S, 0, KY - 18, W, 17, C_BG);
        if (msg[0]) gfx_text(&S, 6, KY - 18, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
        else if (!L.me[0]) gfx_text(&S, 6, KY - 18, "no call set: HOMEBREW > SETTINGS > Call sign", GFX_FONT_S, C_BAD);
        keyboard();
    } else {
        gfx_fill(&S, 0, 238, W, 14, C_BG);
        if (msg[0]) gfx_text(&S, 6, page == PG_LIST ? 196 : 158, msg, GFX_FONT_S, msg_bad ? C_BAD : C_OK);
        gfx_text(&S, 6, 236, "Logging only: CONTEST never transmits or tunes.", GFX_FONT_S, C_DIM);
    }
    view_present(&VW); dirty = 0;
}

/* ---------------------------------------------------------------- input */
static void ch(int c)
{
    if (page == PG_EXP) { if (c == 0x0d) export_it(); return; }
    if (page == PG_LIST) return;
    if (page == PG_SET) foc = F_SENT; else if (foc == F_SENT) foc = F_CALL;
    char *f = fld[foc]; int n = pl__len(f);
    if (c == 0x0d) { if (page == PG_SET) save_setup(); else log_it(); return; }
    if (c == 0x08) { if (n) f[n - 1] = 0; dirty = 1; return; }
    if (c == 0x1b) { f[0] = 0; dirty = 1; return; }
    if (c == ' ' && (foc == F_CALL || foc == F_RS || foc == F_RR)) {
        foc = foc == F_CALL ? F_EXCH : foc == F_RS ? F_RR : F_CALL; dirty = 1; return;
    }
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < ' ' || c > '~' || n >= FMAX[foc]) return;
    if (foc == F_RS || foc == F_RR) { if (!(c >= '0' && c <= '9')) return; }
    else if (foc == F_CALL) { if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/')) return; }
    else if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ')) return;
    if (c == ' ' && (!n || f[n - 1] == ' ')) return;
    f[n] = (char)c; f[n + 1] = 0; msg[0] = 0; dirty = 1;
}
static void start_fix(int i)
{
    const struct ct_qso *o = &L.q[i]; fixing = i;
    pl__cpy(fld[F_CALL], o->call, sizeof fld[F_CALL]); pl__cpy(fld[F_EXCH], o->exch, sizeof fld[F_EXCH]);
    pl__cpy(fld[F_RS], o->rs, sizeof fld[F_RS]); pl__cpy(fld[F_RR], o->rr, sizeof fld[F_RR]);
    page = PG_LOG; foc = F_EXCH; msg[0] = 0; dirty = 1;
}
static void touch(int x, int y)
{
    if (y < 20) {
        int np = page;
        for (int i = 0; i < 4; i++) if (x >= TX[i] - 4 && x < TX[i + 1] - 4) np = i;
        if (x >= 300 && x < 450) bicat_rx_panel();
        else if (x >= 450) {
            static const char *const AB[] = { "Contest log: Field Day, Winter FD,", "serial, state, zone and grid contests;",
                                              "dupes as you type, serials, score,", "rate, FT8 / FT4 / JS8 picked up,",
                                              "Cabrillo 3.0 and ADIF export.", "Logging only: never transmits." };
            about_show(&S, "CONTEST", VERSION, "contest", AB, 6);
        }
        if (np != page) { page = np; msg[0] = 0; if (page == PG_SET) { setkind = L.kind; setdupe = L.dupe_rule; pl__cpy(fld[F_SENT], V[K_EXCH], sizeof fld[F_SENT]); foc = F_SENT; } else if (foc == F_SENT) foc = F_CALL; }
        dirty = 1; return;
    }
    if ((page == PG_LOG || page == PG_SET) && y >= KY) { int k = osk_hit(0, KY, W, KH, x, y); if (k == '?' || k == ',' || k == '.') k = 0; if (k) ch(k); return; }
    if (page == PG_LOG) {
        if (y >= 48 && y < 70) {
            if (x >= 414) { log_it(); return; }
            foc = x < 158 ? F_CALL : (!ct_has_rst(L.kind) || x < 302) ? F_EXCH : x < 358 ? F_RS : F_RR; dirty = 1;
        } else if (y >= 70 && y < 88 && fixing >= 0) { clear_fields(); msg[0] = 0; dirty = 1; }
        return;
    }
    if (page == PG_LIST) {
        int n = live();
        if (y >= 24 && y < 24 + 11 * 17) { int k = top + (y - 24) / 17; if (k < n) sel = k; arm_del = 0; }
        else if (y >= 216 && y < 238) {
            if (x < 76) { if (sel > 0) sel--; }
            else if (x >= 82 && x < 152) { if (sel < n - 1) sel++; }
            else if (x >= 250 && x < 350 && n) start_fix(nth_live(sel));
            else if (x >= 356 && n) {
                if (!arm_del || icap_ticks() - arm_del > 4000u) { arm_del = icap_ticks(); say("touch DEL again within 4 s", 0, 1); }
                else { int i = nth_live(sel); arm_del = 0; int r = ct_del(&L, i); ct_stats(&L);
                       if (r) say("DEL: ", err_text(r), 1); else { char l[40], *p = ps(l, "deleted #"); p = pu(p, L.q[i].nr); *p++ = ' '; ps(p, L.q[i].call); icap_decode_out(l); say(l, 0, 0); } }
            }
        }
        dirty = 1; return;
    }
    if (page == PG_EXP) {
        if (y >= 24 && y < 46) { if (x < 116) export_it(); else if (x >= 122 && x < 262) pickup(); else if (x >= 374) new_log(); }
        return;
    }
    if (y >= 24 && y < 46) {                                 /* SETUP                                              */
        if (x < 236) { if (live()) say("this log has contacts: the kind applies from NEW", 0, 1); setkind = (setkind + 1) % CT_NKIND; }
        else if (x >= 244) setdupe = (setdupe + 1) % 3;
        dirty = 1;
    } else if (y >= 50 && y < 72) {
        if (x >= 396) save_setup();
        else if (x >= 314) { int i = (kidx(CT_CK[K_POWER].choices, V[K_POWER]) + 1) % 3; word(CT_CK[K_POWER].choices, i, V[K_POWER]); dirty = 1; }
        else { foc = F_SENT; dirty = 1; }
    }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&VW, 0) != 0) { icap_set_line(0, "CONTEST: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S = VW.s;
    char me[12], grid[8]; vf("@MYCALL", me, sizeof me); vf("@MYLOC", grid, sizeof grid);
    uint32_t need = (uint32_t)sizeof(struct ct_qso) * CT_NREC, hs = icap_heap_size();
    int maxq = hs >= need ? CT_NREC : (int)(hs / sizeof(struct ct_qso));
    ct_init(&L, (struct ct_qso *)icap_heap(), maxq, me, grid);
    kvs_load("CONTEST.CFG", CT_CK, K_N, V, cfgb, sizeof cfgb);
    if (now(&today, &now_t)) today = now_t = 0;
    if (!ct_load_sta(&L)) { L.logno = 0; apply_cfg(1); ct_new(&L, L.kind, L.sent, today, now_t); }
    int n = ct_load(&L);
    apply_cfg(!live());
    if (!live()) ct_save_sta(&L);
    pickup(); ct_stats(&L);
    if (!msg[0]) { char b[48], *p = ps(b, "log "); p = pu(p, L.logno); p = ps(p, ": "); p = pu(p, (uint32_t)n); ps(p, " contacts read back"); say(b, 0, 0); }
    if (!today) say("no clock: set the radio's clock (UTC)", 0, 1);
    struct bicat_input ev; uint32_t last = 0; int quit = 0;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_CHAR) ch(ev.code);
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&VW, &ev); if (y >= 0 && !VW.half) touch(ev.x, y); }
        }
        if (dirty || icap_ticks() - last >= 1000u) { uint32_t d, t; if (!now(&d, &t)) { today = d; now_t = t; } last = icap_ticks(); draw(); }
        icap_sleep_ms(20);
    }
    view_close(&VW);
    return 0;
}
