/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (settings form, B-ICAT API 9 forms; the keys of apps/common/autoseq.h, docs/AUTOSEQ.md).
 *
 * AUTOSET: the QSO automation settings of FT8, FT4, Q65, JT4, JS8, JT65 and JT9 (full screen, B-ICAT's form). Started by the
 * app's SET button (FT4, Q65), its SETTINGS page (JS8) or a touch on its "SET:" line (FT8, JT4, JT65, JT9 on B-ICAT's decoder
 * panel); it edits that app's <APP>.CFG (B-ICAT's app_prev says which), SAVE keeps the file's other lines (JS8.CFG
 * dec=, JT4.CFG sub=), EXIT starts the app again. The last line, ABOUT, shows the ABOUT screen.
 * 1.2 (2026-12-09): USER SLOTS - eight texts per app (slot1= .. slot8=), each checked against the app's protocol
 * (apps/common/autoslot.h: FT8 / FT4 / Q65 77-bit, JT4 72-bit, JS8) with a plain reason when it cannot be sent; "CQ
 * uses" (cqslot=: CQ POTA, CQ DX ...), "Closing 73 uses" (endslot=), "Send once at next CQ" (AUTOSEND.TXT, taken by the
 * app's autoseq.h). A touch on a slot opens AUTOSET's own editor (osk.h + + - @ keys; B-ICAT's form keyboard has no
 * + ? @), which shows the check as you type. Starter slots while the file has none. */
#include "bicat.h"
#include "gfx.h"
#include "../common/about.h"
#include "../common/autoseq.h"
#include "../common/osk.h"
#include "../common/autoslot.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }   /* gcc's zeroing */
#define VERSION "1.2"
struct sk { const char *key, *label; uint8_t kind, max; const char *opts; };
static const struct sk SK[] = {
    { 0, "STYLE AND OPERATION", BICAT_FK_HEAD, 0, 0 },
    { "classic", "Style", BICAT_FK_OPT, 1, "Automation|Classic (as before)" },
    { "auto", "Mode", BICAT_FK_OPT, 1, "Manual|Semi-auto|Full auto" },
    { "tries", "Attempts (1-15)", BICAT_FK_NUM, 2, 0 },
    { "after", "After no answer", BICAT_FK_OPT, 1, "Next station|Call CQ|Stop" },
    { "queue", "QSO queue (touch more)", BICAT_FK_OPT, 1, "Off|On" },
    { 0, "STATION CHOICE (FULL AUTO)", BICAT_FK_HEAD, 0, 0 },
    { "pri", "Priority", BICAT_FK_OPT, 1, "Order heard|Strongest|Farthest" },
    { "inc", "Only prefixes", BICAT_FK_TEXT, 30, 0 },
    { "exc", "Skip prefixes", BICAT_FK_TEXT, 30, 0 },
    { "cqw", "Only CQ words", BICAT_FK_TEXT, 22, 0 },
    { "cool", "Cooldown, no answer", BICAT_FK_OPT, 1, "Rest of day|10 min|30 min|60 min" },
    { "band", "Cooldown / worked", BICAT_FK_OPT, 1, "Any band|Per band" },
    { 0, "WATCH LIST", BICAT_FK_HEAD, 0, 0 },
    { "watch", "Calls / prefixes", BICAT_FK_TEXT, 30, 0 },
    { "alert", "Alert + call first", BICAT_FK_OPT, 1, "Off|On" },
    { 0, "CQ SCHEDULE AND REST", BICAT_FK_HEAD, 0, 0 },
    { "sched", "CQ every (min, 0 off)", BICAT_FK_NUM, 3, 0 },
    { "slen", "CQ window (min)", BICAT_FK_NUM, 3, 0 },
    { "run", "Run (min, 0 = off)", BICAT_FK_NUM, 3, 0 },
    { "rest", "Rest (min, receive)", BICAT_FK_NUM, 2, 0 },
    { 0, "SCREEN, LOG, TX AUDIO", BICAT_FK_HEAD, 0, 0 },
    { "strip", "TX state strip", BICAT_FK_OPT, 1, "Off|On" },
    { "qline", "QSO line in the log", BICAT_FK_OPT, 1, "Off|On" },
    { "stats", "Statistics", BICAT_FK_OPT, 1, "Off|On" },
    { "dx", "DX marker from (km)", BICAT_FK_NUM, 5, 0 },
    { "hzlo", "TX audio low (Hz)", BICAT_FK_NUM, 4, 0 },
    { "hzhi", "TX audio high (Hz)", BICAT_FK_NUM, 4, 0 },
    { 0, "USER SLOTS (TOUCH ONE TO EDIT)", BICAT_FK_HEAD, 0, 0 },
    { "slot1", "Slot 1", BICAT_FK_OPT, 1, 0 }, { "slot2", "Slot 2", BICAT_FK_OPT, 1, 0 }, { "slot3", "Slot 3", BICAT_FK_OPT, 1, 0 },
    { "slot4", "Slot 4", BICAT_FK_OPT, 1, 0 }, { "slot5", "Slot 5", BICAT_FK_OPT, 1, 0 }, { "slot6", "Slot 6", BICAT_FK_OPT, 1, 0 },
    { "slot7", "Slot 7", BICAT_FK_OPT, 1, 0 }, { "slot8", "Slot 8", BICAT_FK_OPT, 1, 0 },
    { "cqslot", "CQ uses", BICAT_FK_OPT, 1, 0 },
    { "endslot", "Closing 73 uses", BICAT_FK_OPT, 1, 0 },
    { "~once", "Send once at next CQ", BICAT_FK_OPT, 1, 0 },
    { 0, "ABOUT", BICAT_FK_HEAD, 0, 0 },
    { "", "About AUTOSET (touch)", BICAT_FK_OPT, 1, "-|-" },
};
#define NSK (int)(sizeof SK / sizeof SK[0])
#define ABOUT_ROW (NSK - 1)
static char cfgt[1024], sv[NSK][32], app[16], cfg[16], title[32];
static struct bicat_field sf[NSK];
/* user slots: the texts (the form shows each as the name of a two-entry option, so a touch comes back as a change),
 * the option lists of the three slot uses, the protocol, our call and locator */
static char slt[AS_NSLOT][SL_MAX + 1], sopt[AS_NSLOT][2 * (SL_MAX + 1) + 8], uopt[3][AS_NSLOT * 20 + 16], swas[AS_NSLOT];
static int s0 = -1, proto, appk;                         /* s0: row of slot 1 (rows s0 .. s0 + 7, then the three uses) */
static char me[16], grid[8], stat[80];
static struct gfx_surf S;

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int is_key(int i) { return SK[i].key && SK[i].key[0] && SK[i].key[0] != '~'; }
static int is_slot(int i) { return s0 >= 0 && i >= s0 && i < s0 + AS_NSLOT; }

static void read_cfg(void) { int fd = icap_open(cfg, ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, cfgt, sizeof cfgt - 1); icap_close(fd); } if (n < 0) n = 0; cfgt[n] = 0; }
/* the form's values from the file's settings (defaults and clamps: autoseq.h) */
static void cfg_get(void)
{
    struct as_cfg c; as_cfg_parse_raw(&c, cfgt, 1);           /* the stored values (classic keeps them for later)   */
    for (int i = 0; i < NSK; i++) {
        sv[i][0] = 0; if (!is_key(i)) { if (SK[i].key) { sv[i][0] = '0'; sv[i][1] = 0; } continue; }
        const char *k = SK[i].key;
        if (SK[i].kind == BICAT_FK_TEXT) { as_cfg_get(cfgt, k, sv[i], sizeof sv[i]); continue; }   /* inc / exc / watch */
        if (is_slot(i)) { sv[i][0] = '0'; sv[i][1] = 0; continue; }                               /* the text: slt[]   */
        for (int j = 0; j < AS_NKEYS; j++) if (as__eq(AS_KEYS[j].k, k)) {
            const uint8_t *d = (const uint8_t *)&c + AS_KEYS[j].off;
            pu(sv[i], AS_KEYS[j].w == 1 ? *d : *(const uint16_t *)d);
        }
    }
}
/* the form's values into the file (its other lines kept), clamped by a parse of the result */
static int cfg_put(void)
{
    read_cfg();
    for (int i = 0; i < NSK; i++) if (is_key(i)) {
        char v[32]; int n = 0; for (const char *s = is_slot(i) ? slt[i - s0] : sv[i]; *s && n < 31; s++) if (*s != '\r' && *s != '\n') v[n++] = *s;
        while (n && v[n - 1] == ' ') n--;
        v[n] = 0; as_cfg_put(cfgt, sizeof cfgt, SK[i].key, v);
    }
    cfg_get();                                                      /* show what autoseq will use (clamped)        */
    for (int i = 0; i < NSK; i++) if (is_key(i) && SK[i].kind == BICAT_FK_NUM) as_cfg_put(cfgt, sizeof cfgt, SK[i].key, sv[i]);
    return as_cfg_write(cfg, cfgt);
}

/* ---------------------------------------------------------------- user slots */
static void slots_load(void)                            /* slot1= .. slot8= of the file; none at all: the starters */
{
    int any = 0; char k[6] = { 's', 'l', 'o', 't', '0', 0 };
    for (int j = 0; j < AS_NSLOT; j++) { k[4] = (char)('1' + j); slt[j][0] = 0; any |= as_cfg_get(cfgt, k, slt[j], sizeof slt[j]); }
    if (!any) { const char *const *st = proto == SL_JS8 ? SL_START_JS8 : proto == SL_JT4 ? SL_START_JT4 : SL_START_FT;
                for (int j = 0; j < AS_NSLOT; j++) { int n = 0; while (st[j][n] && n < SL_MAX) { slt[j][n] = st[j][n]; n++; } slt[j][n] = 0; } }
}
static void slots_opts(void)                            /* the form's names: the slot texts; the uses' lists   */
{
    static const char *const U0[3] = { "Plain CQ", "73", "No" };
    for (int u = 0; u < 3; u++) { char *p = ps(uopt[u], U0[u]);
        for (int j = 0; j < AS_NSLOT; j++) { *p++ = '|'; p = pu(p, (uint32_t)j + 1u); *p++ = ' ';
            int n = 0; for (const char *q = slt[j][0] ? slt[j] : "(empty)"; *q && n < 14; q++, n++) *p++ = *q;
            *p = 0; } }
    for (int j = 0; j < AS_NSLOT; j++) { const char *t = slt[j][0] ? slt[j] : "(empty)"; char *p = ps(sopt[j], t); *p++ = '|'; ps(p, t); }
}
/* every slot against the protocol, then the three uses: 0 = fine; else stat[] holds a short reason (the form's status
 * line has room for about 32 characters) and the result is the slot to open (its editor shows the full reason) or -1 */
static int slots_check(void)
{
    char why[80], *p;
    for (int j = 0; j < AS_NSLOT; j++) if (sl_check(proto, slt[j], me, grid, why)) {
        p = ps(stat, "slot "); p = pu(p, (uint32_t)j + 1u); ps(p, " cannot be sent"); return j + 1; }
    static const char *const UN[3] = { "CQ uses", "Closing 73", "Send once" };
    for (int u = 0; u < 3; u++) { int k = sv[s0 + AS_NSLOT + u][0] - '0';
        if (k < 1 || k > AS_NSLOT || !sl_use(proto, slt[k - 1], u + 1, me, grid, why)) continue;
        p = ps(stat, UN[u]); p = ps(p, ": ");
        ps(p, !slt[k - 1][0] ? "the slot is empty" : u == 0 ? "not a CQ slot" : sl_kind(slt[k - 1]) == SL_CQ ? "a CQ slot" : "CALL text (JS8)");
        return -1; }
    return 0;
}
/* "Send once": "<APP> text" into AUTOSEND.TXT for the app's next CQ / AUTO (autoseq.h takes and empties it) */
static int send_once(int k)
{
    char l[48], *p = ps(l, app); p[-4] = ' '; p = ps(p - 3, slt[k - 1]); p = ps(p, "\r\n");
    int fd = icap_open(AS_SEND, ICAP_O_WRITE); if (fd < 0) return fd;
    int n = (int)(p - l), w = icap_write(fd, l, (uint32_t)n); icap_close(fd);
    return w == n ? 0 : w < 0 ? w : -3;
}
/* the slot editor (own page: osk.h keyboard + the characters B-ICAT's form keyboard lacks); 1 = changed */
static int slot_edit(int j)
{
    char b[SL_MAX + 1], why[80]; int n = 0; while (slt[j][n] && n < SL_MAX) { b[n] = slt[j][n]; n++; } b[n] = 0;
    int maxn = proto == SL_JS8 ? SL_MAX : 20, redraw = 1;
    static const char *const X[6] = { "+", "-", "@", "CLR", "CANCEL", "OK" };
    const gfx_px BG = GFX_ARGB(0xff, 0x10, 0x14, 0x18), ACC = GFX_ARGB(0xff, 0xff, 0x9a, 0x2e), TXT = GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0),
                 BTN = GFX_ARGB(0xff, 0x2c, 0x34, 0x40), EDGE = GFX_ARGB(0xff, 0x60, 0x6c, 0x78), GRN = GFX_ARGB(0xff, 0x40, 0xd0, 0x60),
                 RED = GFX_ARGB(0xff, 0xff, 0x50, 0x40), DIM = GFX_ARGB(0xff, 0x98, 0xa0, 0xa8);
    for (;;) {
        if (redraw) {
            redraw = 0; char t[80], *p;
            gfx_fill(&S, 0, 0, S.w, S.h, BG); gfx_fill(&S, 0, 0, S.w, 20, GFX_ARGB(0xff, 0x20, 0x28, 0x30)); gfx_hline(&S, 0, 19, S.w, ACC);
            p = ps(t, app); p[-4] = 0; p = ps(p - 4, " SLOT "); p = pu(p, (uint32_t)j + 1u);
            ps(p, proto == SL_JS8 ? ": CQ form, CALL text, or text" : proto == SL_JT4 ? ": text (13)" : ": CQ <word>, or text (13)");
            gfx_text(&S, 6, 2, t, GFX_FONT_S, ACC);
            gfx_fill(&S, 2, 24, 476, 22, BTN); gfx_frame(&S, 2, 24, 476, 22, EDGE);
            b[n] = 0; int x = gfx_text(&S, 8, 27, b, GFX_FONT_S, TXT); gfx_fill(&S, x + 1, 27, 2, 16, ACC);
            char c[SL_MAX + 1]; for (int i = 0; i <= n; i++) c[i] = b[i];
            const char *e = sl_check(proto, c, me, grid, why);
            if (e) as__cpy(t, e, (int)sizeof t);               /* the reason (59 characters fit the line)          */
            else if (!c[0]) ps(t, "empty (not used)");
            else if (sl_kind(c) == SL_CQ) { p = ps(t, "ok: "); p = ps(p, c); *p++ = ' '; p = ps(p, me[0] ? me : "CALL"); *p++ = ' '; as__cpy(p, grid[0] ? grid : "GRID", 5); }
            else ps(t, proto == SL_JS8 ? "ok: JS8 text" : "ok: sent as it is (standard message or free text)");
            gfx_text(&S, 6, 50, t, GFX_FONT_S, e ? RED : c[0] ? GRN : DIM);
            for (int k = 0; k < 6; k++) { gfx_fill(&S, k * 80 + 1, 70, 78, 28, k == 5 ? GFX_ARGB(0xff, 0x20, 0x90, 0x40) : BTN); gfx_frame(&S, k * 80 + 1, 70, 78, 28, EDGE);
                gfx_text(&S, k * 80 + (80 - gfx_text_w(X[k], GFX_FONT_S)) / 2, 76, X[k], GFX_FONT_S, TXT); }
            gfx_text(&S, 6, 101, "PC keyboard: type, Enter = OK, Esc = CANCEL", GFX_FONT_S, DIM);
            osk_draw(&S, 0, 118, 480, 134);
        }
        struct bicat_input e; int c = 0;
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_CHAR) c = e.code;
            else if (e.type == BICAT_IN_KEY && !(e.flags & BICAT_INF_HOLD) && e.code == BICAT_KEYC_EXIT) c = 0x1b;
            else if (e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_GRAB)) {
                int x = e.x, y = e.y - BICAT_SCREEN_Y;
                if (y >= 70 && y < 98) { int k = x / 80; c = k == 0 ? '+' : k == 1 ? '-' : k == 2 ? '@' : k == 3 ? 0x7f : k == 4 ? 0x1b : 0x0d; }
                else c = osk_hit(0, 118, 480, 134, x, y);
            }
            if (!c) continue;
            redraw = 1;
            if (c == 0x1b) return 0;
            if (c == 0x7f) { n = 0; continue; }
            if (c == 0x08) { if (n) n--; continue; }
            if (c == 0x0d) {                                     /* OK: only a slot that can be sent (or empty)      */
                char t[SL_MAX + 1]; b[n] = 0; for (int i = 0; i <= n; i++) t[i] = b[i];
                if (sl_check(proto, t, me, grid, why)) continue;
                int i = 0; do slt[j][i] = t[i]; while (t[i++]);   /* with its NUL (a shorter text over a longer one) */
                return 1;
            }
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c >= ' ' && c <= '~' && n < maxn) b[n++] = (char)c;
        }
        if (icap_should_stop()) return 0;
        icap_sleep_ms(20);
    }
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    struct bicat_gfx g;
    if (!bicat_present() || bicat_screen_open(&g) != 0) {
        icap_set_line(0, "AUTOSET: needs B-ICAT (forms, API 9) and t2exec=1");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    struct gfx_surf s = { g.px, g.w, g.h, g.stride }; S = s;
    /* which app: the one that started us (FT8 / FT4 / Q65 / JT4 / JS8 / JT65 / JT9), its .CFG */
    char prev[16]; prev[0] = 0; if (bicat_app_prev(prev, sizeof prev) != 0) prev[0] = 0;
    static const char *const KNOWN[7] = { "FT8", "FT4", "Q65", "JT4", "JS8", "JT65", "JT9" };   /* JT65 / JT9: 72-bit as JT4 */
    int a = 0;
    for (int k = 0; k < 7; k++) { const char *n = KNOWN[k]; int j = 0;          /* case-blind letters, digits as they are */
        while (n[j] && (prev[j] >= 'a' && prev[j] <= 'z' ? prev[j] - 32 : prev[j]) == n[j]) j++;
        if (!n[j] && (prev[j] == '.' || !prev[j])) a = k; }
    appk = a; proto = a == 3 || a >= 5 ? SL_JT4 : a == 4 ? SL_JS8 : SL_FT;
    { int fd = icap_open("@MYCALL", ICAP_O_READ), n = 0; if (fd >= 0) { n = icap_read(fd, me, sizeof me - 1); icap_close(fd); }
      me[n < 0 ? 0 : n] = 0; for (int i = 0; me[i]; i++) { if (me[i] <= ' ') { me[i] = 0; break; } if (me[i] >= 'a' && me[i] <= 'z') me[i] -= 32; }
      fd = icap_open("@MYLOC", ICAP_O_READ); n = 0; if (fd >= 0) { n = icap_read(fd, grid, sizeof grid - 1); icap_close(fd); }
      grid[n < 0 ? 0 : n] = 0; for (int i = 0; grid[i]; i++) { if (grid[i] <= ' ') { grid[i] = 0; break; } if (grid[i] >= 'a' && grid[i] <= 'z') grid[i] -= 32; } }
    for (int i = 0; i < NSK && s0 < 0; i++) if (SK[i].key && as__eq(SK[i].key, "slot1")) s0 = i;   /* (not "slen") */
    char *p = ps(app, KNOWN[a]); ps(p, ".APP");
    p = ps(cfg, KNOWN[a]); ps(p, ".CFG");
    p = ps(title, KNOWN[a]); ps(p, " AUTO SEQUENCE");
    read_cfg(); cfg_get(); slots_load(); slots_opts();
    for (int i = 0; i < NSK; i++) { sf[i].label = SK[i].label; sf[i].val = sv[i]; sf[i].max = SK[i].max; sf[i].kind = SK[i].kind; sf[i].rsv = 0; sf[i].opts = SK[i].opts; }
    for (int j = 0; j < AS_NSLOT; j++) { sf[s0 + j].opts = sopt[j]; swas[j] = '0'; }
    for (int u = 0; u < 3; u++) sf[s0 + AS_NSLOT + u].opts = uopt[u];
    sv[s0 + AS_NSLOT + 2][0] = '0'; sv[s0 + AS_NSLOT + 2][1] = 0;                  /* send once: never stored          */
    /* B-ICAT redraws a form only after an input event or when the form pointer changes: after SAVE (the result or the
     * refusal), ABOUT and the slot editor the state moves to the other struct of FA so the new text shows at once */
    static struct bicat_form FA[2]; int fi = 0; struct bicat_form *fp = &FA[0];
    for (unsigned i = 0; i < sizeof FA; i++) ((char *)FA)[i] = 0;
    #define f (*fp)
    #define REDRAW() do { for (unsigned i_ = 0; i_ < sizeof FA[0]; i_++) ((char *)&FA[fi ^ 1])[i_] = ((char *)&FA[fi])[i_]; fi ^= 1; fp = &FA[fi]; } while (0)
    f.title = title; f.fld = sf; f.n = (uint8_t)NSK; f.sel = 1;
    { char k[6] = { 's', 'l', 'o', 't', '1', 0 }, v[4]; if (!as_cfg_get(cfgt, k, v, sizeof v)) { f.dirty = 1; f.status = "starter slots: SAVE keeps them"; } }
    char about_was = sv[ABOUT_ROW][0];
    for (;;) {
        int r = bicat_form_poll(fp);
        if (sv[ABOUT_ROW][0] != about_was) {                             /* the ABOUT line was touched            */
            sv[ABOUT_ROW][0] = about_was;
            static const char *const L[] = { "QSO automation of FT8, FT4, Q65, JT4", "and JS8: classic or manual / semi /",
                                             "full auto, queue, filters, watch list,", "cooldowns per band, CQ schedule, rest,",
                                             "strip, stats; 8 user slots: CQ word,", "closing 73, send once. SAVE: <APP>.CFG." };
            about_show(&s, "AUTOSET", VERSION, "autoseq", L, 6);
            REDRAW();
        }
        for (int j = 0; j < AS_NSLOT; j++) if (sv[s0 + j][0] != swas[j]) {      /* a slot was touched: its editor        */
            sv[s0 + j][0] = swas[j];
            if (slot_edit(j)) { slots_opts(); f.dirty = 1; }
            REDRAW();
        }
        if (r == BICAT_FORM_SAVE) {
            int once = sv[s0 + AS_NSLOT + 2][0] - '0', e = slots_check();
            if (e) { f.status = stat; f.dirty = 1; if (e > 0 && slot_edit(e - 1)) slots_opts(); }   /* the reason in full */
            else {
                e = cfg_put(); f.status = e == 0 ? "saved" : e == ICAP_E_FULL ? "SD card full: not saved" : "SD card: not saved"; if (e) f.dirty = 1;
                if (!e && once >= 1 && once <= AS_NSLOT) {
                    int w = send_once(once); char *p = ps(stat, w ? "saved; once: SD card error" : "saved; slot ");
                    if (!w) { p = pu(p, (uint32_t)once); ps(p, " at the next CQ"); }
                    f.status = stat; sv[s0 + AS_NSLOT + 2][0] = '0';
                }
            }
            REDRAW();
        }
        if (r == BICAT_FORM_EXIT || icap_should_stop()) break;
        icap_sleep_ms(20);
    }
    #undef f
    bicat_screen_close();
    if (!icap_should_stop()) bicat_app_start(app);                       /* back to the app, with the new settings */
    return 0;
}
