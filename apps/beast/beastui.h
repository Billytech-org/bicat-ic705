/* beastui.h - BillyBEAST restyle (BEAST_UI): themes, anti-aliased fonts and icons from the card pack BFONT.PAK
 * (tools/mkui.py), rounded buttons, the status strip, the icon tab bar, and the restyled screens (map overlays, turn
 * card, station card, line of sight, HEARD, SETTINGS, BEACON). Design: docs/superpowers/specs/2026-12-25-beast-ui-restyle-design.md.
 * PHASE 1 (mockups): built only with -DBEAST_UI (web/build.sh BEAST_UI=1); the radio build does not include it.
 * Without the pack (fontsize=0, no file, or it does not fit) every screen keeps B-ICAT's 8x16 / 12x24 fonts, with the
 * theme colours and the new layout.
 * The pack lives in UI_RAM bytes: on the radio the tail of the module region behind the 480 x 252 full screen
 * (0x208ab100..0x208ae000, free while the full screen is open: bicat/runtime/screen.c, mod.c); in the web demo a static.
 * Included by beast.c after beastx.h. SPDX-License-Identifier: MIT */
#define UI_RAM 12032u
enum { UF_BODY, UF_BOLD, UF_SMALL, UF_BIG };
enum { UI_MAP, UI_NAV, UI_HEARD, UI_STATIONS, UI_MSG, UI_BEACON, UI_EXIT, UI_GPS, UI_RX, UI_TX, UI_IS, UI_PLUS, UI_MINUS,
       UI_LAYERS, UI_FOLLOW, UI_BACK, UI_UP, UI_DOWN, UI_NORTH, UI_WARN, UI_CHECK, UI_GEAR, UI_SEARCH, UI_SPEAKER,
       UI_PLAY, UI_STOP, UI_SEND, UI_LOS, UI_PIN, UI_CLOCK, UI_STAR, UI_DOT, UI_M_STRAIGHT, UI_M_SLIGHT, UI_M_TURN,
       UI_M_SHARP, UI_M_UTURN, UI_M_KEEP, UI_M_ARRIVE, UI_NICON };
#ifdef BEAST_WEB
static uint8_t ui_ram[UI_RAM] __attribute__((aligned(4)));
#define UI_BASE() ui_ram
#else
#define UI_BASE() ((uint8_t *)(S.px + S.stride * S.h))         /* 0x208ab100: checked in ui_init */
#endif
static const uint8_t *UP;                                          /* the pack, 0: built-in fonts */
static int ui_th = -1;                                             /* the theme in use (ui_theme, ui_fsize: beast.c) */
static int ui_tx = -1, ui_ty, ui_kick; static uint32_t ui_tt;       /* the last touch (pressed state) */
static gfx_px TH[14]; static int ui_repal;
enum { T_BG, T_SURF, T_KEY, T_TXT, T_DIM, T_ACC, T_GRN, T_RED, T_SEL, T_LINE, T_INFO, T_ONACC, T_HALO, T_MAPBG };
#define G(r, g, b) GFX_ARGB(0xff, r, g, b)
static const gfx_px THEMES[3][14] = {
    { G(0x0e, 0x12, 0x18), G(0x1a, 0x21, 0x2b), G(0x2a, 0x33, 0x40), G(0xf2, 0xf2, 0xf2), G(0x98, 0xa4, 0xb2), G(0xff, 0x9a, 0x2e),
      G(0x4c, 0xe0, 0x70), G(0xff, 0x5a, 0x50), G(0x2c, 0x4c, 0x7c), G(0x30, 0x3a, 0x48), G(0x40, 0xb8, 0xff), G(0x10, 0x10, 0x10),
      GFX_ARGB(0xc0, 0, 0, 0), G(0x20, 0x24, 0x2c) },                                                     /* dark (default) */
    { G(0xf4, 0xf4, 0xf0), G(0xdc, 0xe2, 0xea), G(0xc8, 0xd0, 0xdc), G(0x00, 0x00, 0x00), G(0x40, 0x4c, 0x58), G(0xc0, 0x48, 0x00),
      G(0x00, 0x80, 0x30), G(0xc8, 0x10, 0x10), G(0xff, 0xd0, 0xa0), G(0xa0, 0xa8, 0xb4), G(0x00, 0x60, 0xc0), G(0xff, 0xff, 0xff),
      GFX_ARGB(0xe0, 0xff, 0xff, 0xff), G(0xe8, 0xe8, 0xe0) },                                           /* day: sunlight */
    { G(0x00, 0x00, 0x00), G(0x18, 0x00, 0x00), G(0x30, 0x04, 0x04), G(0xe8, 0x30, 0x20), G(0x90, 0x18, 0x10), G(0xff, 0x50, 0x10),
      G(0xff, 0x90, 0x30), G(0xff, 0x10, 0x10), G(0x50, 0x08, 0x04), G(0x30, 0x00, 0x00), G(0xc0, 0x40, 0x20), G(0x00, 0x00, 0x00),
      GFX_ARGB(0xe0, 0, 0, 0), G(0x10, 0x00, 0x00) } };                                                  /* night: red, dim */
#undef G
static int ui_night(void) { return ui_th == 2; }
static void ui_set_theme(void)                                     /* auto: night 20:00-06:00 by the radio clock (Phase 2: the sun) */
{
    int t = ui_theme;
    if (t == 3) { struct icap_time c; t = icap_clock_now(&c) == 0 && (c.hour >= 20 || c.hour < 6) ? 2 : 1; }
    if (t == ui_th) return;
    ui_th = t; for (int i = 0; i < 14; i++) TH[i] = THEMES[t][i];
    ui_repal = 1;                                                  /* draw_map reads the map palette again (night: red) */
}
static gfx_px ui_tint(gfx_px c)                                    /* night: a map / symbol colour to red */
{
    if (!ui_night() || !(c >> 12)) return c;
    uint32_t l = (3 * (c >> 8 & 15) + 6 * (c >> 4 & 15) + (c & 15)) / 10;
    return (gfx_px)((c & 0xf000) | (l * 3 / 4) << 8 | (l / 8) << 4);
}

/* ---- the pack */
static uint32_t ui_rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static void ui_init(void)
{
    UP = 0; ui_set_theme(); if (!ui_fsize) return;
    uint8_t *b = UI_BASE();
#ifndef BEAST_WEB
    if ((uint32_t)S.px != 0x20870000u || S.stride != W || (uint32_t)b + UI_RAM > 0x208ae000u) return;   /* not the layout we know */
#endif
    int fd = icap_open(ui_fsize == 2 ? "BFONTL.PAK" : "BFONT.PAK", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, UI_RAM); icap_close(fd);
    if (n < 8 || b[0] != 'B' || b[1] != 'F' || b[2] != 'N' || b[3] != '1' || (int)ui_rd16(b + 6) != n || b[4] < 4 || b[5] < UI_NICON) return;
    UP = b;
}
static const uint8_t *ui_font(int f) { return UP + ui_rd16(UP + 8 + 2 * f); }
static int ui_cell(int f) { return UP ? ui_font(f)[0] : f == UF_BIG ? 24 : 16; }

/* ---- pixels: coverage a (0..15) of colour c */
#ifdef UI_COUNT
static uint32_t ui_n_px, ui_n_blend;
#endif
static void ui_px(int x, int y, int a, gfx_px c)
{
#ifdef UI_COUNT
    ui_n_px++;
#endif
    if (a <= 0 || (unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
#ifdef UI_COUNT
    if ((c >> 12) * (uint32_t)a / 15u < 15) ui_n_blend++;
#endif
    uint32_t ca = (c >> 12) * (uint32_t)a / 15u;
    if (ca >= 15) S.px[y * S.stride + x] = c; else if (ca) gfx_blend_px(&S, x, y, (gfx_px)((c & 0x0fff) | ca << 12));
}
static int ui_glyph(const uint8_t *F, int ch, int x, int y, gfx_px c)   /* y: the cell top; returns the advance */
{
    if (ch == ' ') return F[6];
    unsigned i = (unsigned)(ch - F[2]);
    if (i >= F[3] && ch >= 'a' && ch <= 'z') i -= 32;              /* a capitals-only font: capitals */
    if (i >= F[3]) { i = (unsigned)('?' - F[2]); if (i >= F[3]) return F[6]; }
    const uint8_t *g = F + 8 + 7 * i; int w = g[2], h = g[3];
    if (c >> 12 && w) {
        const uint8_t *b = F + ui_rd16(F + 4) + ui_rd16(g); int n = 0; x += (int8_t)g[4]; y += g[5];
        for (int j = 0; j < h; j++) for (int k = 0; k < w; k++, n++) { int v = n & 1 ? b[n >> 1] & 15 : b[n >> 1] >> 4; if (v) ui_px(x + k, y + j, v, c); }
    }
    return g[6];
}
/* text in font f, y the cell top; snap: after 2+ spaces the next character goes to x0 + 8 * index at least (the old
 * monospaced tables keep their columns); returns the end x. c with alpha 0: measure only */
static int ui_clipx = W - 2;                                       /* no glyph crosses it (lists cut cleanly at the edge) */
static int ui_run(int x, int y, const char *t, int f, gfx_px c, int snap)
{
    const uint8_t *F = ui_font(f); int x0 = x;
    for (int i = 0; t[i]; i++) {
        if (snap && t[i] == ' ' && t[i + 1] == ' ') { while (t[i + 1] == ' ') i++; if (x < x0 + 8 * (i + 1)) x = x0 + 8 * (i + 1); continue; }
        if (c >> 12 && x + ui_glyph(F, (unsigned char)t[i], x, y, 0) > ui_clipx) break;   /* measure first: whole glyphs only */
        x += ui_glyph(F, (unsigned char)t[i], x, y, c);
    }
    return x;
}
static int ui_text(int x, int y, const char *t, int f, gfx_px c)
{
    if (!UP) return (gfx_text)(&S, x, y + (ui_cell(f) - 16) / 2, t, f == UF_BIG ? GFX_FONT_L : GFX_FONT_S, c);
    return ui_run(x, y, t, f, c, 0);
}
static int ui_w(const char *t, int f) { return UP ? ui_run(0, 0, t, f, 0, 0) : (gfx_text_w)(t, f == UF_BIG ? GFX_FONT_L : GFX_FONT_S); }
static int ui_fit(const char *t, int w) { return ui_w(t, UF_BOLD) <= w ? UF_BOLD : UF_SMALL; }
static void ui_halo(int x, int y, const char *t, int f, gfx_px c)  /* map labels: a dark (day: light) rim */
{
    static const int8_t O[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
    for (int k = 0; k < 8; k++) ui_text(x + O[k][0], y + O[k][1], t, f, TH[T_HALO]);
    ui_text(x, y, t, f, c);
}
/* the compatibility layer: every old gfx_text / gfx_text_w call (beast.c defines them to these) */
static int ui_gtext(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c)
{
    if (!UP) return (gfx_text)(s, x, y, t, font, c);
    int f = font == GFX_FONT_L ? UF_BOLD : UF_BODY;
    return ui_run(x, y + ((font == GFX_FONT_L ? 24 : 16) - ui_font(f)[0]) / 2, t, f, c, 1);
}
static int ui_gtext_w(const char *t, int font)
{
    if (!UP) return (gfx_text_w)(t, font);
    return ui_run(0, 0, t, font == GFX_FONT_L ? UF_BOLD : UF_BODY, 0, 1);
}

/* ---- shapes: anti-aliased by distance (pixel centres at +0.5) */
static void ui_seg(float x0, float y0, float x1, float y1, float r, gfx_px c)   /* round-capped stroke, radius r */
{
    float dx = x1 - x0, dy = y1 - y0, ll = dx * dx + dy * dy;
    int xa = (int)((x0 < x1 ? x0 : x1) - r - 1), xb = (int)((x0 > x1 ? x0 : x1) + r + 2);
    int ya = (int)((y0 < y1 ? y0 : y1) - r - 1), yb = (int)((y0 > y1 ? y0 : y1) + r + 2);
    for (int y = ya; y < yb; y++) for (int x = xa; x < xb; x++) {
        float px = x + 0.5f - x0, py = y + 0.5f - y0, t = ll < 1e-6f ? 0 : (px * dx + py * dy) / ll;
        if (t < 0) t = 0; if (t > 1) t = 1;
        float ex = px - t * dx, ey = py - t * dy, cv = r + 0.5f - bm_sqrt(ex * ex + ey * ey);
        if (cv > 0) ui_px(x, y, cv >= 1 ? 15 : (int)(cv * 15 + 0.5f), c);
    }
}
static void ui_ring(float cx, float cy, float R, float r, gfx_px c)
{
    for (int y = (int)(cy - R - r - 1); y < (int)(cy + R + r + 2); y++) for (int x = (int)(cx - R - r - 1); x < (int)(cx + R + r + 2); x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = bm_sqrt(dx * dx + dy * dy) - R, cv = r + 0.5f - (d < 0 ? -d : d);
        if (cv > 0) ui_px(x, y, cv >= 1 ? 15 : (int)(cv * 15 + 0.5f), c);
    }
}
static void ui_poly(const float *p, int n, gfx_px c)               /* convex, either winding, n <= 8 */
{
    float e[8][4], a = 0, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; a += p[2 * i] * p[2 * j + 1] - p[2 * j] * p[2 * i + 1];
        if (p[2 * i] < x0) x0 = p[2 * i]; if (p[2 * i] > x1) x1 = p[2 * i]; if (p[2 * i + 1] < y0) y0 = p[2 * i + 1]; if (p[2 * i + 1] > y1) y1 = p[2 * i + 1]; }
    float s = a > 0 ? 1 : -1;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; float ex = p[2 * j] - p[2 * i], ey = p[2 * j + 1] - p[2 * i + 1], l = bm_sqrt(ex * ex + ey * ey);
        if (l < 1e-6f) l = 1; e[i][0] = p[2 * i]; e[i][1] = p[2 * i + 1]; e[i][2] = -ey * s / l; e[i][3] = ex * s / l; }
    for (int y = (int)y0 - 1; y < (int)y1 + 2; y++) for (int x = (int)x0 - 1; x < (int)x1 + 2; x++) {
        float m = 1e9f;
        for (int i = 0; i < n; i++) { float d = (x + 0.5f - e[i][0]) * e[i][2] + (y + 0.5f - e[i][1]) * e[i][3]; if (d < m) m = d; }
        m += 0.5f; if (m > 0) ui_px(x, y, m >= 1 ? 15 : (int)(m * 15 + 0.5f), c);
    }
}
/* icon k at (x, y), n px square; colour c, accent a; mirror: left-right (left turns from right ones) */
static void ui_icon(int k, int x, int y, int n, gfx_px c, gfx_px a, int mirror)
{
    if (!UP || k >= UP[5]) return;
    const uint8_t *d = UP + ui_rd16(UP + 8 + 2 * (UP[4] + k)); float u = n / 256.0f, P[16];
    #define IX(v) (x + (mirror ? 255 - (v) : (v)) * u)
    #define IY(v) (y + (v) * u)
    while (*d != 0xff) {
        gfx_px col = *d & 1 ? a : c; int kind = *d & 0xf0;
        if (kind == 0x10) { ui_seg(IX(d[1]), IY(d[2]), IX(d[3]), IY(d[4]), d[5] * u / 2, col); d += 6; }
        else if (kind == 0x30) { ui_ring(IX(d[1]), IY(d[2]), d[3] * u, d[4] * u / 2, col); d += 5; }
        else if (kind == 0x20) { int m = d[1] > 8 ? 8 : d[1]; for (int i = 0; i < m; i++) { P[2 * i] = IX(d[2 + 2 * i]); P[2 * i + 1] = IY(d[3 + 2 * i]); } ui_poly(P, m, col); d += 2 + 2 * d[1]; }
        else if (kind == 0x40) { int m = d[1]; for (int i = 0; i + 1 < m; i++) ui_seg(IX(d[3 + 2 * i]), IY(d[4 + 2 * i]), IX(d[5 + 2 * i]), IY(d[6 + 2 * i]), d[2] * u / 2, col); d += 3 + 2 * m; }
        else return;
    }
    #undef IX
    #undef IY
}
static void ui_rrect(int x, int y, int w, int h, int r, gfx_px c)  /* filled, anti-aliased corners */
{
    if (r * 2 > h) r = h / 2; if (r * 2 > w) r = w / 2;
    gfx_fill(&S, x, y + r, w, h - 2 * r, c);
    for (int j = 0; j < r; j++) {
        gfx_fill(&S, x + r, y + j, w - 2 * r, 1, c); gfx_fill(&S, x + r, y + h - 1 - j, w - 2 * r, 1, c);
        for (int i = 0; i < r; i++) {
            float dx = r - i - 0.5f, dy = r - j - 0.5f, cv = r + 0.5f - bm_sqrt(dx * dx + dy * dy); if (cv <= 0) continue;
            int a = cv >= 1 ? 15 : (int)(cv * 15 + 0.5f);
            ui_px(x + i, y + j, a, c); ui_px(x + w - 1 - i, y + j, a, c); ui_px(x + i, y + h - 1 - j, a, c); ui_px(x + w - 1 - i, y + h - 1 - j, a, c);
        }
    }
}
static void ui_chip(int x, int y, const char *t, int f, gfx_px fg, gfx_px bg)   /* a pill with text, y the top */
{
    int h = ui_cell(f) + 4; ui_rrect(x, y, ui_w(t, f) + 12, h, h / 2, bg); ui_text(x + 6, y + 2, t, f, fg);
}

static void ui_map_label(int x, int y, const char *call, gfx_px c)   /* x, y: the label's left, vertical centre */
{
    if (!UP) { int w = gfx_text_w(call, GFX_FONT_S); gfx_fill(&S, x - 1, y - 8, w + 2, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, x, y - 8, call, GFX_FONT_S, c); return; }
    ui_halo(x, y - ui_cell(UF_SMALL) / 2, call, UF_SMALL, c);
}
/* the screens (beastui_scr.h, after beastovl.h) */
static void title(void); static void tabs(void); static void button(int i, int n, const char *t, gfx_px c); static int btn_at(int x, int y, int n);
static void draw_card(void); static void draw_los(int i); static void ui_map_chrome(void); static void ui_me(int sx, int sy);
static int ui_body(void); static int ui_set_touch(int x, int y, int r);
