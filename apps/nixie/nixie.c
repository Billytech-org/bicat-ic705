/* NIXIE -- Billy-O-Matic nixie tube clock for the IC-705 (B-ICAT app, also runs on ICAP as a text clock).
 * Time from the radio's own clock (icap_clock_now). Original procedural tube art (nixie_draw.c, glyphs.h).
 *
 * v0.2 (owner's test 2026-11-29):
 *   HALF  six tubes HH:MM:SS in the B-ICAT overlay (shown while the screen area under it is empty)
 *   FULL  full screen: four big tubes HH:MM (or six, setting), the date, seconds, the radio's frequency
 *   short touch: HALF <-> FULL;  hold 0.7 s and release: SETTINGS (B-ICAT form): theme, start in, full screen after
 *   idle, full screen shows, 12 / 24 h, ABOUT.  Idle = no touch and no frequency / mode / TX change.
 *   Themes: five built in + Custom (NIXIE.CFG custom_* colours, the template for your own; see README.md).
 * Settings in \IC-705\Apps\NIXIE.CFG. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "bicat.h"
#include "gfx.h"
#include "nixie_draw.h"
#include "../common/about.h"

#define VERSION "0.2"
#define LONG_MS 700u
static void two(char *p, unsigned v) { p[0] = (char)('0' + v / 10); p[1] = (char)('0' + v % 10); }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* ---- settings (NIXIE.CFG) ---- */
static char v_theme[2] = "0", v_start[2] = "0", v_idle[6] = "0", v_shows[2] = "0", v_h12[2] = "0";
static struct nx_theme custom = { "Custom", 0xffecc4, 0xffb25c, 0xff7a1e, 0xff6010, 0x4a3426, 0x100c0a, 0x111111 };
static const char *const CKEY[7] = { "custom_core", "custom_hot", "custom_neon", "custom_halo", "custom_cathode", "custom_glass", "custom_bg" };
static uint32_t *cval(int i) { uint32_t *v[7] = { &custom.core, &custom.hot, &custom.neon, &custom.halo, &custom.cathode, &custom.glass, &custom.bg }; return v[i]; }
static int num(const char *p) { int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0'); return v; }
static int hexv(const char *p, uint32_t *o)
{
    uint32_t v = 0; int n = 0;
    for (; n < 6; n++, p++) { int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1; if (d < 0) break; v = v << 4 | (uint32_t)d; }
    if (n == 6) *o = v;
    return n == 6;
}
static void cfg_load(void)
{
    static char b[1024];
    int fd = icap_open("NIXIE.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char sv = *e; *e = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && *l != '#') {
            *v++ = 0;
            if (seq(l, "theme")) v_theme[0] = (char)('0' + (num(v) % (NX_NTHEME + 1)));
            else if (seq(l, "start")) v_start[0] = *v == 'f' || *v == '1' ? '1' : '0';
            else if (seq(l, "idle")) { int k = 0; while (v[k] >= '0' && v[k] <= '9' && k < 5) { v_idle[k] = v[k]; k++; } v_idle[k ? k : 1] = 0; if (!k) v_idle[0] = '0'; }
            else if (seq(l, "shows")) v_shows[0] = *v == '1' ? '1' : '0';
            else if (seq(l, "h12")) v_h12[0] = *v == '1' ? '1' : '0';
            else for (int i = 0; i < 7; i++) if (seq(l, CKEY[i])) hexv(v, cval(i));
        }
        *e = sv; l = *e ? e + 1 : e;
    }
}
static int cfg_save(void)
{
    static char b[1024]; char *p = b;
    p = ps(p, "# NIXIE settings (written by NIXIE's SETTINGS). theme: 0-4 built in, 5 = the custom_* colours below.\n");
    p = ps(p, "# Custom theme: change the custom_* colours (RRGGBB hex), set theme=5. core = centre of the lit wire,\n");
    p = ps(p, "# hot / neon / halo = the glow outward, cathode = unlit wires, glass = tube body, bg = background.\n");
    p = ps(p, "theme="); p = ps(p, v_theme); p = ps(p, "\nstart="); p = ps(p, v_start[0] == '1' ? "full" : "half");
    p = ps(p, "\nidle="); p = ps(p, v_idle); p = ps(p, "\nshows="); p = ps(p, v_shows); p = ps(p, "\nh12="); p = ps(p, v_h12); *p++ = '\n';
    for (int i = 0; i < 7; i++) {
        p = ps(p, CKEY[i]); *p++ = '=';
        for (int k = 20; k >= 0; k -= 4) *p++ = "0123456789ABCDEF"[*cval(i) >> k & 15];
        *p++ = '\n';
    }
    int fd = icap_open("NIXIE.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd);
    return w == p - b ? 0 : -1;
}
static void apply_theme(void) { int t = v_theme[0] - '0'; nx_set_theme(t < NX_NTHEME ? &nx_themes[t] : &custom); }

/* ---- the two views ---- */
static struct bicat_gfx G; static struct nx_surf S; static struct gfx_surf GS;
static int full, open_ok, shown[6], colon;
static void reset_shown(void) { for (int i = 0; i < 6; i++) shown[i] = -2; colon = -1; }
static int view_open(int want_full)
{
    if (open_ok) { if (full) bicat_screen_close(); else bicat_gfx_close(); open_ok = 0; }
    full = want_full;
    int r = full ? bicat_screen_open(&G) : bicat_gfx_open(&G);
    if (r != 0 && full) { full = 0; r = bicat_gfx_open(&G); }              /* no full screen (t2exec, TX): half */
    if (r != 0) return -1;                             /* both surfaces are ARGB4444 (B-ICAT before 2026-11-29 said 1) */
    if (G.format != BICAT_GFX_ARGB4444 && !(full && G.format == 1)) { if (full) bicat_screen_close(); else bicat_gfx_close(); return -1; }
    open_ok = 1;
    S.px = G.px; S.w = G.w; S.h = G.h; S.stride = G.stride;
    GS.px = G.px; GS.w = G.w; GS.h = G.h; GS.stride = G.stride;
    nx_clear(&S, nx_bg()); reset_shown();
    return 0;
}
static void present(void) { if (full) bicat_screen_present(); else bicat_gfx_present(); }

#define FULL_SC 26                         /* big tubes: 107 x 188                                              */
static const char *const DAY[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
static const char *const MON[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
static int dow(int y, int m, int d) { static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; if (m < 3) y--; return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; }
static void draw_clock(const struct icap_time *t)
{
    unsigned hr = t->hour;
    if (v_h12[0] == '1') { hr %= 12; if (!hr) hr = 12; }
    int d[6] = { (int)hr / 10, (int)hr % 10, t->min / 10, t->min % 10, t->sec / 10, t->sec % 10 };
    if (v_h12[0] == '1' && d[0] == 0) d[0] = -1;                          /* 12 h: dark leading tube           */
    int c = !(t->sec & 1);
    if (!full || v_shows[0] == '1') {                                     /* six tubes HH:MM:SS                 */
        static const int x0[6] = { 6, 74, 164, 232, 322, 390 }, cx[2] = { 142, 300 };
        int y = full ? 50 : 2;
        for (int i = 0; i < 6; i++) if (d[i] != shown[i]) { nx_tube(&S, x0[i], y, d[i], 16); shown[i] = d[i]; }
        if (c != colon) { for (int k = 0; k < 2; k++) nx_colon(&S, cx[k], y, c, 16); colon = c; }
    } else {                                                              /* four big tubes HH:MM               */
        static const int x0[4] = { 4, 113, 260, 369 };
        int y = 30;
        for (int i = 0; i < 4; i++) if (d[i] != shown[i]) { nx_tube(&S, x0[i], y, d[i], FULL_SC); shown[i] = d[i]; }
        if (c != colon) { nx_colon(&S, 222, y, c, FULL_SC); colon = c; }
    }
    if (full) {                                                           /* date, seconds, the radio           */
        gfx_px fg = GFX_ARGB(0xff, 0xc0, 0xb0, 0xa0), dim = GFX_ARGB(0xff, 0x80, 0x78, 0x70);
        gfx_fill(&GS, 0, 0, 480, 26, nx_bg());
        char b[48], *p = ps(b, DAY[dow(t->year, t->mon, t->day)]); *p++ = ' '; p = pu(p, t->day); *p++ = ' ';
        p = ps(p, MON[(t->mon + 11) % 12]); *p++ = ' '; p = pu(p, t->year); *p = 0;
        gfx_text(&GS, 6, 2, b, GFX_FONT_L, fg);
        if (v_shows[0] != '1') { char s[4]; two(s, t->sec); s[2] = 0; gfx_text(&GS, 480 - 6 - gfx_text_w(s, GFX_FONT_L), 2, s, GFX_FONT_L, fg); }
        gfx_fill(&GS, 0, 226, 480, 26, nx_bg());
        struct icap_radio rs; p = b;
        if (icap_radio_state(&rs) == 0 && rs.freq_hz) {
            p = pu(p, rs.freq_hz / 1000000u); *p++ = '.'; uint32_t k = rs.freq_hz % 1000000u / 1000u;
            *p++ = (char)('0' + k / 100); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); p = ps(p, " MHz");
            if (rs.is_tx) p = ps(p, "  TX");
        }
        *p = 0; gfx_text(&GS, 6, 230, b, GFX_FONT_S, dim);
        const char *h = "touch: half  hold: settings  date: about"; gfx_text(&GS, 480 - 6 - gfx_text_w(h, GFX_FONT_S), 230, h, GFX_FONT_S, dim);
    }
    present();
}

/* ---- settings form, ABOUT ---- */
static struct bicat_field F[] = {
    { "CLOCK", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Theme", v_theme, 1, BICAT_FK_OPT, 0, "Classic neon|Ice blue|Phosphor|Violet argon|Red alert|Custom (NIXIE.CFG)" },
    { "Start in", v_start, 1, BICAT_FK_OPT, 0, "Half screen|Full screen" },
    { "Full after idle (s)", v_idle, 5, BICAT_FK_NUM, 0, 0 },
    { "Full screen shows", v_shows, 1, BICAT_FK_OPT, 0, "HH:MM big|HH:MM:SS" },
    { "Hours", v_h12, 1, BICAT_FK_OPT, 0, "24 h|12 h" },
    { "ABOUT", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "NIXIE v" VERSION " - Billy-O-Matic nixie clock", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Original tube art, radio clock; MIT licence", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Manual: billytech.org/ham/icom/ic705/nixie", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Own theme: NIXIE.CFG custom_* + Custom", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Touch: half/full. Hold, release: here", 0, 0, BICAT_FK_HEAD, 0, 0 },
};
static int settings(void)                         /* 1 = the app was asked to stop meanwhile                       */
{
    int was_full = full;
    if (!full && view_open(1) != 0) { view_open(0); return 0; }
    if (!full) { view_open(0); return 0; }                                /* no full screen here: no form      */
    struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.title = "NIXIE SETTINGS"; f.fld = F; f.n = (uint8_t)(sizeof F / sizeof F[0]); f.sel = 1;
    int stop = 0;
    for (;;) {
        int r = bicat_form_poll(&f);
        if (r == BICAT_FORM_SAVE) { f.status = cfg_save() == 0 ? "Saved to NIXIE.CFG" : "SD card: not saved"; f.dirty = 0; f.redraw = 1; apply_theme(); }
        if (r == BICAT_FORM_CHANGED) apply_theme();
        if (r == BICAT_FORM_EXIT) break;
        if (icap_should_stop()) { stop = 1; break; }
        icap_sleep_ms(20);
    }
    apply_theme();
    if (!stop) view_open(was_full);
    return stop;
}

int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    icap_clear();
    icap_set_line(0, "BILLY-O-MATIC NIXIE v" VERSION);
    cfg_load(); apply_theme();
    int gfx = bicat_present() && view_open(v_start[0] == '1') == 0;
    int last_sec = -1, down = 0, long_done = 0, want_set = 0; uint32_t t_down = 0, last_act = icap_ticks(), last_f = 0; uint8_t last_m = 0, last_tx = 0;
    struct bicat_input e;
    while (!icap_should_stop()) {
        struct icap_time t;
        if (icap_clock_now(&t) != 0) { icap_set_line(1, "no radio clock on this runtime"); icap_sleep_ms(1000); continue; }
        int act = 0, toggle = 0;
        while (gfx && bicat_input_get(&e)) {
            int mine = e.flags & (BICAT_INF_PANEL | BICAT_INF_GRAB);
            if (e.type == BICAT_IN_TOUCH_DOWN && mine && full && e.y - BICAT_SCREEN_Y < 26) {          /* date bar: ABOUT          */
                static const char *const L[] = { "Billy-O-Matic nixie tube clock.", "Time from the radio's own clock.", "Touch: half / full screen.",
                                                 "Hold 0.7 s: settings, five themes and", "your own (NIXIE.CFG custom_* colours).", "Original tube art, no bitmaps." };
                about_show(&GS, "NIXIE", VERSION, "nixie", L, 6);
                view_open(1); last_sec = -1; act = 1; continue;
            }
            if (e.type == BICAT_IN_TOUCH_DOWN && mine) { down = 1; long_done = 0; t_down = icap_ticks(); act = 1; }
            else if (e.type == BICAT_IN_TOUCH_UP && down) { down = 0; if (long_done) want_set = 1; else toggle = 1; act = 1; }
            else if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT && full) toggle = 1;   /* EXIT in full: half */
        }
        if (gfx && down && !long_done && icap_ticks() - t_down >= LONG_MS) {          /* held: settings on release   */
            long_done = 1;                                    /* (B-ICAT hides a full screen held 2 s: release first) */
            const char *h = "release for SETTINGS"; int w = gfx_text_w(h, GFX_FONT_L), y = full ? 2 : 48;
            gfx_fill(&GS, (480 - w) / 2 - 8, y - 2, w + 16, 28, GFX_ARGB(0xff, 0x20, 0x28, 0x30));
            gfx_text(&GS, (480 - w) / 2, y, h, GFX_FONT_L, GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)); present();
        }
        if (gfx && want_set) {
            want_set = 0;
            if (settings()) break;
            last_sec = -1; last_act = icap_ticks();
        }
        if (gfx && toggle) { view_open(!full); last_sec = -1; }
        struct icap_radio rs;
        if (icap_radio_state(&rs) == 0) { if (rs.freq_hz != last_f || rs.mode != last_m || rs.is_tx != last_tx) act = 1; last_f = rs.freq_hz; last_m = rs.mode; last_tx = rs.is_tx; }
        if (act) last_act = icap_ticks();
        int idle = num(v_idle);
        if (gfx && !full && idle > 0 && icap_ticks() - last_act >= (uint32_t)idle * 1000u) { view_open(1); last_sec = -1; last_act = icap_ticks(); }
        if (t.sec != last_sec) {
            last_sec = t.sec;
            if (gfx && open_ok) {
                draw_clock(&t);
            }
            char line[24] = "radio clock 00:00:00";
            two(line + 12, t.hour); two(line + 15, t.min); two(line + 18, t.sec);
            icap_set_line(1, line);
        }
        icap_sleep_ms(30);
    }
    if (open_ok) { if (full) bicat_screen_close(); else bicat_gfx_close(); }
    return 0;
}
