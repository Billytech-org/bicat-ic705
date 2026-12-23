/* FRANKEN-Verter™ on-radio UI (see frank_ui.h). Layout, 480 x 120:
 *   y 0..21    banner: name, mode badge, RX/TX state
 *   y 24..95   last heard (left): call sign 12x24, destination, mode detail, duration | eye view 96 x 64 (right)
 *   y 102..117 lock / level / BER bar
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include "frank_ui.h"

static const struct { const char *name; uint32_t argb; } mode_tab[] = {
    { "----", 0xff505860 }, { "NXDN", 0xff2e9e4f }, { "YSF", 0xff2a7fd4 },
    { "P25", 0xffe07a1f }, { "DMR", 0xff8a4fd0 }, { "D-STAR", 0xffd4b02a }, { "M17", 0xffd04a8a },
};

#define C_BG     GFX_ARGB(0xf8, 0x10, 0x14, 0x18)
#define C_BANNER GFX_ARGB(0xf0, 0x1c, 0x22, 0x2a)
#define C_TEXT   GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM    GFX_ARGB(0xff, 0x90, 0x9a, 0xa4)
#define C_ACCENT GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_GRID   GFX_ARGB(0x90, 0x50, 0x5a, 0x64)
#define C_OK     GFX_ARGB(0xff, 0x40, 0xd0, 0x60)
#define C_BAD    GFX_ARGB(0xff, 0xe0, 0x40, 0x30)
#define C_TX     GFX_ARGB(0xff, 0xff, 0x30, 0x20)

static void eye_view(struct gfx_surf *s, int x0, int y0, int w, int h, const struct frank_ui *u)
{
    gfx_fill(s, x0, y0, w, h, GFX_ARGB(0xf0, 0x06, 0x08, 0x0a));
    gfx_frame(s, x0, y0, w, h, C_GRID);
    for (int k = -3; k <= 3; k += 2)                       /* the four 4FSK levels: +3 +1 -1 -3          */
        for (int x = x0 + 2; x < x0 + w - 2; x += 4)
            gfx_blend_px(s, x, y0 + h / 2 - k * (h / 2 - 4) / 3, C_GRID);
    gfx_vline(s, x0 + w / 2, y0 + 1, h - 2, C_GRID);       /* symbol centre (eye = 2 symbol periods)    */
    if (!u->eye || !u->sps_q8 || u->eye_scale <= 0) return;
    gfx_px tr = GFX_ARGB(0x48, 0x60, 0xff, 0x90);
    uint32_t span = 2 * u->sps_q8;                          /* two symbols, q8                           */
    int lim = h / 2 - 2, px = -1, py = 0;
    for (uint32_t i = 0; i < u->eye_n; i++) {
        uint32_t ph = (i << 8) % span;
        int x = x0 + 1 + (int)(ph * (uint32_t)(w - 2) / span);
        int32_t v = u->eye[i] * (h / 2 - 4) / u->eye_scale;
        if (v > lim) v = lim;
        if (v < -lim) v = -lim;
        int y = y0 + h / 2 - (int)v;
        if (px >= 0 && x > px) gfx_line(s, px, py, x, y, tr);   /* trace; restart at the wrap        */
        else gfx_blend_px(s, x, y, tr);
        px = x; py = y;
    }
}

static char *cpy(char *p, const char *t) { while (*t) *p++ = *t++; return p; }

void frank_ui_draw(struct gfx_surf *s, const struct frank_ui *u)
{
    unsigned m = u->mode < sizeof mode_tab / sizeof mode_tab[0] ? u->mode : 0;
    gfx_px mc = gfx_from_argb8888(mode_tab[m].argb);
    char buf[32], *p;

    gfx_fill(s, 0, 0, s->w, s->h, C_BG);

    /* banner */
    gfx_fill(s, 0, 0, s->w, 22, C_BANNER);
    gfx_hline(s, 0, 22, s->w, mc);
    if (!u->logo || gfx_bic_draw(s, 4, 1, u->logo, u->logo_len) != 0) {
        int x = gfx_text(s, 6, 3, "Billy-O-Matic ", GFX_FONT_S, C_DIM);
        x = gfx_text(s, x, 3, "FRANKEN", GFX_FONT_S, C_ACCENT);
        gfx_text(s, x, 3, "-Verter\x7f", GFX_FONT_S, C_TEXT);
    }
    int bx = 262;
    if (!u->badge || gfx_bic_draw(s, bx, 1, u->badge, u->badge_len) != 0) {
        int tw = gfx_text_w(mode_tab[m].name, GFX_FONT_S);
        int bw = tw + 12 > 48 ? tw + 12 : 48;
        gfx_fill(s, bx, 2, bw, 18, mc);
        gfx_text(s, bx + (bw - tw) / 2, 3, mode_tab[m].name, GFX_FONT_S, C_TEXT);
    }
    if (u->tx) {
        gfx_fill(s, s->w - 44, 3, 38, 16, C_TX);
        gfx_text(s, s->w - 41, 3, "TX", GFX_FONT_S, C_TEXT);
    } else {
        gfx_frame(s, s->w - 44, 3, 38, 16, u->locked ? C_OK : C_DIM);
        gfx_text(s, s->w - 33, 3, "RX", GFX_FONT_S, u->locked ? C_OK : C_DIM);
    }

    /* last heard */
    const int ex = s->w - 104, ey = 28, ew = 96, eh = 64;
    if (u->src[0]) {
        gfx_text(s, 8, 28, u->src, GFX_FONT_L, C_TEXT);
        p = cpy(buf, "> "); p = cpy(p, u->dst); *p = 0;
        gfx_text(s, 8, 56, buf, GFX_FONT_S, C_ACCENT);
        gfx_text(s, 8, 76, u->info, GFX_FONT_S, C_DIM);
        p = gfx_utoa(buf, u->dur_ms / 1000); *p++ = '.'; p = gfx_utoa(p, (u->dur_ms / 100) % 10); *p++ = 's'; *p = 0;
        gfx_text(s, ex - 8 - gfx_text_w(buf, GFX_FONT_S), 28, buf, GFX_FONT_S, C_DIM);
    } else {
        gfx_text(s, 8, 36, "listening...", GFX_FONT_L, C_DIM);
    }
    eye_view(s, ex, ey, ew, eh, u);

    /* lock / level / BER bar */
    const int by = 102;
    gfx_fill(s, 8, by + 4, 10, 10, u->locked ? C_OK : C_BAD);
    gfx_text(s, 22, by, u->locked ? "SYNC" : "----", GFX_FONT_S, u->locked ? C_OK : C_DIM);
    gfx_frame(s, 64, by + 3, 122, 12, C_GRID);
    unsigned lv = u->level > 100 ? 100 : u->level;
    gfx_fill(s, 65, by + 4, (int)(lv * 120 / 100), 10, lv > 20 ? C_OK : C_BAD);
    if (u->mode == FUI_NONE) {
        gfx_text(s, 196, by, "FER --", GFX_FONT_S, C_DIM);
        gfx_text(s, ex, by, "eye --", GFX_FONT_S, C_DIM);
        return;
    }
    p = cpy(buf, "FER "); p = gfx_utoa(p, u->ber_x10 / 10); *p++ = '.'; p = gfx_utoa(p, u->ber_x10 % 10);
    *p++ = '%'; *p = 0;
    gfx_text(s, 196, by, buf, GFX_FONT_S, u->ber_x10 < 50 ? C_OK : u->ber_x10 < 150 ? C_ACCENT : C_BAD);
    p = cpy(buf, "eye "); p = gfx_utoa(p, u->sps_q8 >> 8); *p++ = '.'; p = gfx_utoa(p, ((u->sps_q8 & 255) * 10) >> 8);
    p = cpy(p, " sps"); *p = 0;
    gfx_text(s, ex, by, buf, GFX_FONT_S, C_DIM);
}
