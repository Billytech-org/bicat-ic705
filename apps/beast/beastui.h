/* beastui.h - BillyBEAST restyle: themes, anti-aliased fonts and icons from the card pack BFONT.PAK (tools/mkui.py),
 * rounded buttons, the status strip, the icon tab bar, the map overlays (halo labels that avoid each other, scale bar,
 * north arrow, own position), the turn card, station card, line of sight, HEARD, STATIONS, BEACON and SETTINGS.
 * Design: docs/superpowers/specs/2026-12-25-beast-ui-restyle-design.md.
 *
 * ALL of this runs from NAV.OVL (beastovl.h): every function is NAV_OVL (section .ovl), every string and table it
 * owns is in .ovl.* too (OS(), UI_RO), so the window keeps only its classic drawing code plus one-line hooks that call
 * these through OVL_TAB when the overlay is loaded (UIO). No NAV.OVL, or fontsize=0: the classic look.
 * The pack lives in UI_RAM bytes: on the radio the tail of the module region behind the 480 x 252 full screen
 * (0x208ab100..0x208ae000: bicat/runtime/screen.c, mod.c), checked before use; in the web demo a static buffer.
 * Night: the frame is drawn in the dark palette and ui_post turns it dim red (map, symbols and all) before present.
 * Included by beast.c from beastovl.h. SPDX-License-Identifier: MIT */
#define UI_FN NAV_OVL static
#define UI_WF static __attribute__((noinline))                   /* the kit's primitives: in the window (hot, and the overlay calls them) */
#define UI_RO __attribute__((section(".ovl.ro")))
#define OS(s) ({ static const char _os[] __attribute__((section(".ovl.str"))) = s; _os; })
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
#define UI_BASE() ((uint8_t *)(S.px + S.stride * S.h))         /* 0x208ab100: checked in ui_start */
#define UI_T2_END 0x208ae000u                                      /* Icom's GR2 frame starts here: never past it */
#endif
static const uint8_t *UP;                                          /* the pack, 0: built-in fonts */
static int ui_th = -1; static uint32_t ui_sun_t;                   /* the theme in use; last sun check (auto) */

/* ---- the sun (auto theme): NIXIE's NOAA / Meeus equations (apps/nixie/nxsun.h nx_days, nx_sun_at, nx_sun_elev) in
 * single precision on BEAST's own sin / cos / atan (NIXIE's double library would be 2.9 KB of the overlay): the Sun's
 * elevation within 0.5 degree, sunrise / sunset within ~2 minutes (test/t_ui.c checks it against nxsun.h) */
UI_FN float ui_asin(float x) { float c = 1 - x * x; return fatan2(x, bm_sqrt(c > 0 ? c : 0)); }
UI_FN float ui_sun_elev(int y, int m, int d, float sec, float lat, float lon)   /* degrees; lat / lon degrees, east + */
{
    y -= m <= 2; int32_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t day = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 730425;                  /* nx_days: from 2000-01-01 */
    const float R = 0.017453293f; float T = ((float)day - 0.5f + sec / 86400.0f) / 36525.0f;
    float L0 = 280.46646f + T * 36000.76983f, M = 357.52911f + T * 35999.05029f, e = 0.016708634f - T * 0.000042037f;
    L0 -= 360.0f * (float)(int)(L0 / 360.0f);
    float C = bm_sin(M * R) * (1.914602f - T * 0.004817f) + bm_sin(2 * M * R) * 0.019993f + bm_sin(3 * M * R) * 0.000289f;
    float om = (125.04f - 1934.136f * T) * R, lam = (L0 + C - 0.00569f - 0.00478f * bm_sin(om)) * R;
    float eps = (23.4392911f - T * 0.0130042f + 0.00256f * bm_cos(om)) * R, dec = ui_asin(bm_sin(eps) * bm_sin(lam));
    float yy = bm_sin(eps / 2) / bm_cos(eps / 2); yy *= yy;
    float eot = 4.0f / R * (yy * bm_sin(2 * L0 * R) - 2 * e * bm_sin(M * R) + 4 * e * yy * bm_sin(M * R) * bm_cos(2 * L0 * R)
                - 0.5f * yy * yy * bm_sin(4 * L0 * R) - 1.25f * e * e * bm_sin(2 * M * R));              /* minutes */
    float sslon = -(sec / 240.0f - 180.0f + eot / 4.0f);
    float h = bm_sin(lat * R) * bm_sin(dec) + bm_cos(lat * R) * bm_cos(dec) * bm_cos((lon - sslon) * R);
    return ui_asin(h) / R;
}

/* ---- the pack */
UI_WF uint32_t ui_rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
/* the pack is only data in a region nothing else of ours writes while the screen is open; if anything did (a module,
 * a runtime change), the header is gone and the built-in fonts take over at the next frame */
UI_WF int ui_ok(void) { if (UP && (UP[0] != 'B' || UP[1] != 'F' || UP[2] != 'N' || UP[3] != '1')) UP = 0; return UP != 0; }
UI_WF const uint8_t *ui_font(int f) { return UP + ui_rd16(UP + 8 + 2 * f); }
UI_WF int ui_cell(int f) { return UP ? ui_font(f)[0] : f == UF_BIG ? 24 : 16; }

/* ---- pixels: coverage a (0..15) of colour c; an opaque destination is blended here without a division (the
 * runtime's gfx_blend_px divides four times: ~250 A9 cycles) */
#ifdef UI_COUNT
static uint32_t ui_n_px, ui_n_blend;                               /* host bench (test/t_ui.c) */
#define UI_CNT(e) (e)
#else
#define UI_CNT(e) ((void)0)
#endif
UI_WF void ui_px(int x, int y, int a, gfx_px c)
{
    UI_CNT(ui_n_px++);
    if (a <= 0 || (unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
    uint32_t ca = (c >> 12) * (uint32_t)a / 15u;                    /* constant divisor: a multiply */
    gfx_px *p = S.px + y * S.stride + x;
    if (ca >= 15) { *p = c; return; }
    if (!ca) return;
    UI_CNT(ui_n_blend++);
    uint32_t d = *p;
    if ((d >> 12) != 15) { gfx_blend_px(&S, x, y, (gfx_px)((c & 0x0fff) | ca << 12)); return; }
    uint32_t r = 0xf000, na = 15 - ca;
    for (int sh = 0; sh <= 8; sh += 4) r |= ((((c >> sh) & 15) * ca + ((d >> sh) & 15) * na) * 4369u + 32768u) >> 16 << sh;   /* /15 */
    *p = (gfx_px)r;
}
UI_WF int ui_glyph(const uint8_t *F, int ch, int x, int y, gfx_px c)   /* y: the cell top; returns the advance */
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
 * monospaced tables keep their columns); no glyph crosses W - 2; returns the end x. c with alpha 0: measure only */
UI_WF int ui_run(int x, int y, const char *t, int f, gfx_px c, int snap)
{
    const uint8_t *F = ui_font(f); int x0 = x;
    for (int i = 0; t[i]; i++) {
        if (snap && t[i] == ' ' && t[i + 1] == ' ') { while (t[i + 1] == ' ') i++; if (x < x0 + 8 * (i + 1)) x = x0 + 8 * (i + 1); continue; }
        if (c >> 12 && x + ui_glyph(F, (unsigned char)t[i], x, y, 0) > W - 2) break;
        x += ui_glyph(F, (unsigned char)t[i], x, y, c);
    }
    return x;
}
UI_WF int ui_text(int x, int y, const char *t, int f, gfx_px c)
{
    if (!UP) return (gfx_text)(&S, x, y + (ui_cell(f) - 16) / 2, t, f == UF_BIG ? GFX_FONT_L : GFX_FONT_S, c);
    return ui_run(x, y, t, f, c, 0);
}
UI_WF int ui_w(const char *t, int f) { return UP ? ui_run(0, 0, t, f, 0, 0) : (gfx_text_w)(t, f == UF_BIG ? GFX_FONT_L : GFX_FONT_S); }
UI_WF void ui_halo(int x, int y, const char *t, int f, gfx_px c)   /* map labels: a dark (day: light) rim, 4 diagonals */
{
    for (int k = 0; k < 4; k++) ui_text(x + (k & 1 ? 1 : -1), y + (k & 2 ? 1 : -1), t, f, TH[T_HALO]);
    ui_text(x, y, t, f, c);
}
/* the compatibility layer: every old gfx_text / gfx_text_w call of the window (beast.c's macros, UIO set) */
UI_WF int ui_gtext(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c)
{
    if (!ui_ok()) return (gfx_text)(s, x, y, t, font, c);
    int f = font == GFX_FONT_L ? UF_BOLD : UF_BODY;
    return ui_run(x, y + ((font == GFX_FONT_L ? 24 : 16) - ui_font(f)[0]) / 2, t, f, c, 1);
}
UI_WF int ui_gtext_w(const char *t, int font)
{
    if (!ui_ok()) return (gfx_text_w)(t, font);
    return ui_run(0, 0, t, font == GFX_FONT_L ? UF_BOLD : UF_BODY, 0, 1);
}

/* ---- shapes: anti-aliased by distance (pixel centres at +0.5) */
UI_WF void ui_seg(float x0, float y0, float x1, float y1, float r, gfx_px c)   /* round-capped stroke, radius r */
{
    float dx = x1 - x0, dy = y1 - y0, ll = dx * dx + dy * dy;
    int xa = (int)((x0 < x1 ? x0 : x1) - r - 1), xb = (int)((x0 > x1 ? x0 : x1) + r + 2);
    int ya = (int)((y0 < y1 ? y0 : y1) - r - 1), yb = (int)((y0 > y1 ? y0 : y1) + r + 2);
    for (int y = ya; y < yb; y++) for (int x = xa; x < xb; x++) {
        float px = x + 0.5f - x0, py = y + 0.5f - y0, t = ll < 1e-6f ? 0 : (px * dx + py * dy) / ll;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        float ex = px - t * dx, ey = py - t * dy, cv = r + 0.5f - bm_sqrt(ex * ex + ey * ey);
        if (cv > 0) ui_px(x, y, cv >= 1 ? 15 : (int)(cv * 15 + 0.5f), c);
    }
}
UI_WF void ui_ring(float cx, float cy, float R, float r, gfx_px c)
{
    for (int y = (int)(cy - R - r - 1); y < (int)(cy + R + r + 2); y++) for (int x = (int)(cx - R - r - 1); x < (int)(cx + R + r + 2); x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = bm_sqrt(dx * dx + dy * dy) - R, cv = r + 0.5f - (d < 0 ? -d : d);
        if (cv > 0) ui_px(x, y, cv >= 1 ? 15 : (int)(cv * 15 + 0.5f), c);
    }
}
UI_WF void ui_poly(const float *p, int n, gfx_px c)                /* convex, either winding, n <= 8 */
{
    float e[8][4], a = 0, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; a += p[2 * i] * p[2 * j + 1] - p[2 * j] * p[2 * i + 1];
        if (p[2 * i] < x0) x0 = p[2 * i];
        if (p[2 * i] > x1) x1 = p[2 * i];
        if (p[2 * i + 1] < y0) y0 = p[2 * i + 1];
        if (p[2 * i + 1] > y1) y1 = p[2 * i + 1]; }
    float s = a > 0 ? 1 : -1;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; float ex = p[2 * j] - p[2 * i], ey = p[2 * j + 1] - p[2 * i + 1], l = bm_sqrt(ex * ex + ey * ey);
        if (l < 1e-6f) l = 1;
        e[i][0] = p[2 * i]; e[i][1] = p[2 * i + 1]; e[i][2] = -ey * s / l; e[i][3] = ex * s / l; }
    for (int y = (int)y0 - 1; y < (int)y1 + 2; y++) for (int x = (int)x0 - 1; x < (int)x1 + 2; x++) {
        float m = 1e9f;
        for (int i = 0; i < n; i++) { float d = (x + 0.5f - e[i][0]) * e[i][2] + (y + 0.5f - e[i][1]) * e[i][3]; if (d < m) m = d; }
        m += 0.5f; if (m > 0) ui_px(x, y, m >= 1 ? 15 : (int)(m * 15 + 0.5f), c);
    }
}
/* icon k at (x, y), n px square; colour c, accent a; mirror: left-right (left turns from right ones) */
UI_WF void ui_icon(int k, int x, int y, int n, gfx_px c, gfx_px a, int mirror)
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
UI_WF void ui_rrect(int x, int y, int w, int h, int r, gfx_px c)   /* filled, anti-aliased corners */
{
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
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
UI_WF void ui_chip(int x, int y, const char *t, int f, gfx_px fg, gfx_px bg)   /* a pill with text, y the top */
{
    int h = ui_cell(f) + 4; ui_rrect(x, y, ui_w(t, f) + 12, h, h / 2, bg); ui_text(x + 6, y + 2, t, f, fg);
}
UI_WF void ui_tile(int x, int y, int w, const char *label, const char *v, gfx_px c)   /* small label, bold value */
{
    ui_rrect(x, y, w, 36, 6, TH[T_SURF]); ui_text(x + 8, y + 2, label, UF_SMALL, TH[T_DIM]); ui_text(x + 8, y + 16, v, UF_BOLD, c);
}
static int ui_kv_y;
UI_WF void ui_kv(const char *k, const char *v, gfx_px c)           /* label column + value, from ui_kv_y down */
{
    if (ui_kv_y + 18 > BTN_Y - 2) return;
    ui_text(8, ui_kv_y + 3, k, UF_SMALL, TH[T_DIM]); ui_text(84, ui_kv_y + 1, v, UF_BODY, c); ui_kv_y += 18;
}
UI_FN int ui_rty(int f) { return (ROW_H - ui_cell(f)) / 2; }          /* text offset in a list row */
UI_WF void ui_stripe(int r) { if (r & 1) gfx_fill(&S, 0, LIST_Y + 1 + r * ROW_H, W, ROW_H, TH[T_SURF]); }   /* zebra rows */
UI_WF void ui_scrollbar(int n, int vis)                            /* a thin thumb on the right edge of a list */
{
    if (n <= vis) return;
    int y0 = LIST_Y + 2, h = vis * ROW_H - 4, th = h * vis / n; if (th < 12) th = 12;
    int sc = scroll > n - vis ? n - vis : scroll; ui_rrect(W - 5, y0 + (h - th) * sc / (n - vis), 3, th, 1, TH[T_LINE]);
}
UI_FN const char *ui_compass(int deg) { static const char N[8][3] UI_RO = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" }; return N[((deg + 22) / 45) & 7]; }
UI_WF void ui_arrow(int cx, int cy, int deg, int len, gfx_px c)   /* a small filled arrow pointing deg */
{
    float a = deg * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a), l = (float)len, w = l * 0.7f;
    float P[6] = { cx + sn * l, cy - cs * l, cx - sn * w + cs * w, cy + cs * w + sn * w, cx - sn * w - cs * w, cy + cs * w - sn * w }; ui_poly(P, 3, c);
}

