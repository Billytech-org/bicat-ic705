/* B-ICAT GR3 overlay (milestone "gfx"): a 480 x 120 ARGB4444 window on the VDC5's top graphics plane GR3, over
 * Icom's UI on GR2. Icom never programs GR3 (register dump 2026-11-25), so nothing of Icom's is changed.
 *
 * Hardware-safe setup: GR3 copies GR2's own working read settings (FLM1, and FLM6's low half: read swap etc.)
 * and GR2's area origin; only format (ARGB4444), size, position and buffer address are ours. Off = DISP_SEL 1
 * (show the lower layers) + read disabled.
 *
 * Guard (owner requirement 2026-11-25: nothing Icom shows may ever be hidden): the overlay may only cover pixels
 * that are blank in Icom's own frame. Every tick (50 ms) the window's area in GR2's displayed buffer is scanned;
 * any pixel that differs from the background colour hides the overlay at once (menus, popups, scope, lists,
 * messages, on any screen, without a list of screens). It comes back only after OV_CLEAR_NEED blank checks in a row.
 * GR2 is read from memory, so Icom's content is visible to the guard even while GR3 is on top.
 *
 * Driven by B-ICAT's task (M2) every 50 ms, or from the audio hook when no task runs. Emulator-verified only. */
#include <stdint.h>
#include "frank_ui.h"
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
void bicat_digi_draw(struct gfx_surf *s);
int  bicat_digi_view(void);

#define VDC5      0xFCFF7400u
#define R(off)    (*(volatile uint32_t *)(VDC5 + (off)))
#define GR2       0x300u
#define GR3       0x380u
#define UPDATE    0x00u
#define FLM_RD    0x04u
#define FLM1      0x08u
#define FLM2      0x0cu
#define FLM3      0x10u
#define FLM4      0x14u
#define FLM5      0x18u
#define FLM6      0x1cu
#define AB1       0x20u
#define AB2       0x24u
#define AB3       0x28u
#define FMT_ARGB4444 3u

#define OV_BUF    ((gfx_px *)0x20810000)       /* Tier-0 carve, after the 128 KB audio ring; 112.5 KB      */
#define OV_W      FRANK_UI_W
#define OV_H      FRANK_UI_H


#define OV_CLEAR_NEED 6        /* 6 x 50 ms = 300 ms of blank screen before the overlay shows again           */
#define OV_BG         0x0000u  /* Icom's background under the DECODE area (RGB565 black)                      */
#define OV_MARGIN     24u      /* fallback only (unknown firmware): blank lines also required above the window */
/* Icom's display-state struct (screen_goto 0x2008014c loads it from the literal at 0x2007f6c4): +0x14 = scope shown
 * (found by RAM diff 2026-11-25: 0 home, 1 scope, stays 1 with a menu over the scope). The scope's waterfall can be
 * pure black, so the blank test alone cannot see it. Trusted only if the literal still points where E140's does. */
#define ICOM_DISP_LIT     ICOM_LIT_DISP         /* icom_addr.h: E140 0x2007f6c4, J140 0x2007f75c */
#define ICOM_DISP_STRUCT  0x203e84bfu
#define ICOM_DISP_SCOPE   (ICOM_DISP_STRUCT + 0x14u)

/* 1 if every pixel of GR2's displayed frame under the overlay window, plus `margin` lines above it, is background. */
static int gr2_area_blank(struct bicat_ctl *c, uint32_t y0, uint32_t margin)
{
    const uint16_t *fb = (const uint16_t *)R(GR2 + FLM2);
    uint32_t stride = (R(GR2 + FLM3) >> 16 & 0x7fffu) / 2;          /* in pixels                               */
    uint32_t w = (R(GR2 + FLM6) >> 16 & 0x7ffu) + 1;
    if (!fb || !stride || w < OV_W) return 0;                       /* unknown layout: never cover            */
    for (uint32_t y = y0 > margin ? y0 - margin : 0; y < y0 + OV_H; y++) {
        const uint32_t *row = (const uint32_t *)(fb + y * stride); /* two pixels per read                     */
        for (uint32_t x = 0; x < OV_W / 2; x++)
            if (row[x] != (OV_BG | OV_BG << 16)) {
                c->ov_first_px = y << 16 | (x * 2 + ((row[x] & 0xffffu) == OV_BG));
                return 0;
            }
    }
    return 1;
}

static void gr3_on(uint32_t y)
{
    uint32_t vs = R(GR2 + AB2) >> 16 & 0x7ff, hs = R(GR2 + AB3) >> 16 & 0x7ff;
    if (y > 272 - OV_H) y = 272 - OV_H;
    R(GR3 + FLM_RD) = 0;
    R(GR3 + FLM1) = R(GR2 + FLM1);
    R(GR3 + FLM2) = (uint32_t)OV_BUF;
    R(GR3 + FLM3) = (uint32_t)(OV_W * 2) << 16;
    R(GR3 + FLM4) = 0;
    R(GR3 + FLM5) = (uint32_t)(OV_H - 1) << 16 | (OV_H - 1);
    R(GR3 + FLM6) = FMT_ARGB4444 << 28 | (uint32_t)(OV_W - 1) << 16 | (R(GR2 + FLM6) & 0xffffu);
    R(GR3 + AB2)  = (vs + y) << 16 | OV_H;
    R(GR3 + AB3)  = hs << 16 | OV_W;
    R(GR3 + AB1)  = (R(GR3 + AB1) & ~3u) | 3u;        /* DISP_SEL = blend with the lower layers             */
    R(GR3 + FLM_RD) = 1;
    R(GR3 + UPDATE) = 0x111;                           /* IBUS_VEN | P_VEN | UPDATE at the next vsync         */
}

static void gr3_off(void)
{
    R(GR3 + AB1) = (R(GR3 + AB1) & ~3u) | 1u;        /* lower layers only                                  */
    R(GR3 + FLM_RD) = 0;
    R(GR3 + UPDATE) = 0x111;
}

static void draw_console(struct bicat_ctl *c)
{
    struct gfx_surf s = { OV_BUF, OV_W, OV_H, OV_W };
    char st[32]; char *p = st;
    gfx_fill(&s, 0, 0, OV_W, OV_H, GFX_ARGB(0xf8, 0x10, 0x14, 0x18));
    gfx_hline(&s, 0, 17, OV_W, GFX_ARGB(0xff, 0xff, 0x9a, 0x2e));
    /* B-ICAT status, top right: rate and state */
    const char *r = c->rate == 8000 ? "8k" : c->rate == 24000 ? "24k" : "48k";
    for (const char *q = "B-ICAT "; *q; ) *p++ = *q++;
    for (const char *q = r; *q; ) *p++ = *q++;
    if (c->app_state == 3) for (const char *q = " ended"; *q; ) *p++ = *q++;
    if (c->app_state == 4) for (const char *q = " !"; *q; ) *p++ = *q++;
    *p = 0;
    int w = gfx_text_w(st, GFX_FONT_S);
    for (int i = 0; i < 7; i++) {
        const char *t = bicat_con[i];
        char cut[64];
        if (i == 0) {                                 /* the title stops before the status (owner: PARROT ran under it) */
            int max = (OV_W - w - 16) / 8, n = 0;
            while (t[n] && n < 63) n++;
            if (n > max) { for (int k = 0; k < max - 2; k++) cut[k] = t[k]; cut[max - 2] = cut[max - 1] = '.'; cut[max] = 0; t = cut; }
        }
        gfx_text(&s, 4, 1 + i * 16 + (i ? 2 : 0), t, GFX_FONT_S,
                 i ? GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0) : GFX_ARGB(0xff, 0xff, 0x9a, 0x2e));
    }
    gfx_fill(&s, OV_W - w - 8, 0, w + 8, 17, GFX_ARGB(0xf8, 0x10, 0x14, 0x18));
    gfx_text(&s, OV_W - w - 4, 1, st, GFX_FONT_S, GFX_ARGB(0xff, 0x90, 0x9a, 0xa4));
    c->ov_frames++;
}

static void draw(struct bicat_ctl *c)
{
    if (c->gfx_owner) return;                         /* the app draws this surface itself          */
    if (c->app_state == 2 && bicat_digi_on()) {                /* ICAP decoder: touchable decode list   */
        struct gfx_surf s = { OV_BUF, OV_W, OV_H, OV_W };
        bicat_digi_draw(&s); c->ov_frames++; return;
    }
    if (c->app_state >= 2 && c->app_state <= 4) draw_console(c);   /* running, or a failure message           */
}

/* ---- HOMEBREW button on Icom's MENU screen (API 12) ----
 * MENU (both pages) is recognised from Icom's own frame: the page dots at (185,243) / (268,243) are one white and one
 * grey, black between them, the back button grey at (437,245), and the corner where the button goes is black.
 * The button is a small GR3 window over that empty corner; its pixels borrow the last rows of the overlay buffer
 * (the panel is hidden anyway while MENU is up). Touching it starts LAUNCH.APP (input.c, task.c). */
#define MB_X 6
#define MB_Y 228
#define MB_W 136
#define MB_H 34
static uint16_t gr2_px(int x, int y)
{
    const uint16_t *fb = (const uint16_t *)R(GR2 + FLM2);
    uint32_t stride = (R(GR2 + FLM3) >> 16 & 0x7fffu) / 2;
    return fb && stride ? fb[y * stride + x] : 0xffffu;
}
static int grey(uint16_t p) { int r = p >> 11, g = p >> 5 & 63, b = p & 31; return r >= 5 && r <= 13 && b >= 5 && b <= 13 && g >= 10 && g <= 27; }
static int icom_menu(void)
{
    uint16_t d1 = gr2_px(185, 243), d2 = gr2_px(268, 243);
    if (!((d1 == 0xffffu && grey(d2)) || (d2 == 0xffffu && grey(d1)))) return 0;
    if (gr2_px(226, 243) || !grey(gr2_px(437, 245))) return 0;
    for (int y = MB_Y; y < MB_Y + MB_H; y += 6) for (int x = MB_X; x < MB_X + MB_W; x += 8) if (gr2_px(x, y)) return 0;
    return 1;
}
/* FRNK on Icom's MODE panel (frnk.c): grey SSB / FM / DATA buttons, "MODE" in white, the slot above the back arrow
 * black (E140, measured). The FRNK button fills that slot. */
#define FB_X 400
#define FB_Y 170
#define FB_W 68
#define FB_H 30
int bicat_mode_panel(void)
{
    if (!grey(gr2_px(20, 175)) || !grey(gr2_px(20, 225)) || !grey(gr2_px(310, 225))) return 0;
    if (gr2_px(218, 152) != 0xffffu || gr2_px(229, 152) != 0xffffu || gr2_px(248, 152) != 0xffffu || gr2_px(223, 152) == 0xffffu) return 0;
    for (int y = FB_Y + 2; y < FB_Y + FB_H; y += 7) for (int x = FB_X; x < FB_X + FB_W; x += 9) if (gr2_px(x, y)) return 0;
    return 1;
}
/* QUICK MENU (Icom's QUICK key, every context: E140 has 32 QUICK descriptors, 0x202e6718 + n * 0x48, all titled
 * "QUICK MENU" at 0x20355994; docs/UI_STYLES.md). Recognised from Icom's own frame: white strokes of the title's
 * Q, U, I, M, the dark hollow of the Q, the gap after the C, and the title bar's empty left part, where the B-ICAT
 * button goes (menu_btn 4; Icom-integrated and both UI styles only). Points: x, y, 1 = bright / 0 = dark. */
static int bright(uint16_t p) { return (p >> 11) >= 24 && (p & 31) >= 24; }
static const uint16_t QSIG[] = { 191, 14, 1,  204, 14, 1,  215, 10, 1,  215, 18, 1,  245, 14, 1,  195, 14, 0,  226, 14, 0 };
static int icom_quick(void)
{
    for (unsigned i = 0; i < sizeof QSIG / sizeof QSIG[0]; i += 3) if (bright(gr2_px(QSIG[i], QSIG[i + 1])) != QSIG[i + 2]) return 0;
    for (int y = 5; y < 23; y += 4) for (int x = 64; x < 176; x += 6) if (bright(gr2_px(x, y))) return 0;
    return 1;
}
/* Icom's mode box (the blue "USB" box, main and scope screens, E140 measured): blue at its four inner corners, black
 * right of it. Holding it 0.8 s opens the digital-mode apps (input.c, Icom-integrated and both UI styles). */
static int blue(uint16_t p) { int r = p >> 11, b = p & 31; return b >= 8 && b > r + 4 && (p >> 5 & 63) < 32; }
int bicat_mode_box(void)
{
    return blue(gr2_px(6, 28)) && blue(gr2_px(80, 28)) && blue(gr2_px(6, 50)) && blue(gr2_px(80, 50)) && !gr2_px(88, 40);
}
/* small GR3 buttons, pixels in the last rows of the overlay buffer: 1 HOMEBREW (MENU), 2 FRNK (MODE panel), 3 the
 * hidden app's restore button (MENU's corner), 4 B-ICAT (QUICK MENU title bar) */
static const struct { uint16_t x, y; uint8_t w, h; } BTN[5] = {
    { 0, 0, 0, 0 }, { MB_X, MB_Y, MB_W, MB_H }, { FB_X, FB_Y, FB_W, FB_H }, { MB_X, MB_Y, MB_W, MB_H }, { 64, 3, 112, 20 } };
static void menu_btn(struct bicat_ctl *c, int on)
{
    gfx_px *buf = OV_BUF + (OV_H - 10) * OV_W;
    if (on) {
        int f = on == 2, w = BTN[on].w, h = BTN[on].h;
        int act = f && ((c->app_state == 2 && c->app_file[0] == 'F' && c->app_file[1] == 'R') || c->frnk_dv);   /* FRNK mode */
        struct gfx_surf s = { buf, w, h, w };
        gfx_fill(&s, 0, 0, w, h, act ? GFX_ARGB(0xff, 0xff, 0x9a, 0x2e) : GFX_ARGB(0xff, 0x2a, 0x2e, 0x34));
        gfx_frame(&s, 0, 0, w, h, GFX_ARGB(0xff, 0x70, 0x76, 0x7e));
        if (f) gfx_text(&s, 10, 7, "FRANK", GFX_FONT_S, act ? GFX_ARGB(0xff, 0x10, 0x14, 0x18) : GFX_ARGB(0xff, 0xff, 0x9a, 0x2e));
        else if (on == 4) gfx_text(&s, 12, 2, "B-ICAT  >", GFX_FONT_S, GFX_ARGB(0xff, 0xff, 0x9a, 0x2e));
        else {
            gfx_fill(&s, 6, 7, 20, 20, GFX_ARGB(0xff, 0xff, 0x9a, 0x2e));
            gfx_text(&s, 12, 9, on == 3 ? "^" : "B", GFX_FONT_S, GFX_ARGB(0xff, 0x10, 0x14, 0x18));
            char t[13]; int k = 0;
            if (on == 3) for (; k < 12 && c->app_name[k] > ' '; k++) t[k] = c->app_name[k];       /* the app's own name */
            t[k] = 0;
            gfx_text(&s, 34, 9, on == 3 ? t : "HOMEBREW", GFX_FONT_S, GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0));
        }
        uint32_t vs = R(GR2 + AB2) >> 16 & 0x7ff, hs = R(GR2 + AB3) >> 16 & 0x7ff;
        R(GR3 + FLM_RD) = 0;
        R(GR3 + FLM1) = R(GR2 + FLM1);
        R(GR3 + FLM2) = (uint32_t)buf;
        R(GR3 + FLM3) = (uint32_t)(w * 2) << 16;
        R(GR3 + FLM4) = 0;
        R(GR3 + FLM5) = (uint32_t)(h - 1) << 16 | (h - 1);
        R(GR3 + FLM6) = FMT_ARGB4444 << 28 | (uint32_t)(w - 1) << 16 | (R(GR2 + FLM6) & 0xffffu);
        R(GR3 + AB2)  = (vs + BTN[on].y) << 16 | h;
        R(GR3 + AB3)  = (hs + BTN[on].x) << 16 | w;
        R(GR3 + AB1)  = (R(GR3 + AB1) & ~3u) | 3u;
        R(GR3 + FLM_RD) = 1;
        R(GR3 + UPDATE) = 0x111;
    } else gr3_off();
    c->menu_btn = (uint32_t)on; c->ov_on = 0; c->ov_clear = 0;
}
int bicat_icom_menu(void) { return icom_menu(); }
int bicat_menu_btn_hit(int x, int y)                  /* the button shown now, if (x, y) is on it */
{
    uint32_t b = bicat_ctl.menu_btn;
    if (bicat_ctl.in_grab || (bicat_ctl.scr_on && !bicat_ctl.scr_hidden) || b > 4) return 0;   /* a full screen covers it */
    return x >= BTN[b].x && x < BTN[b].x + BTN[b].w && y >= BTN[b].y && y < BTN[b].y + BTN[b].h ? (int)b : 0;
}

void bicat_overlay_tick(struct bicat_ctl *c)
{
    static uint8_t con_ok;                                /* console lives in carve RAM: clear it once      */
    if (!con_ok) { for (int i = 0; i < CON_LINES; i++) bicat_con[i][0] = 0; con_ok = 1; }
    if (c->bi_screen) return;                            /* a built-in pop-up owns GR3 (builtin.c)         */
    {   int st = c->ui_style;                            /* 0 launcher, 1 Icom-integrated, 2 both (cfg.c uistyle=) */
        int m = c->scr_hidden ? 3 : st != 1 && icom_menu() ? 1 : bicat_mode_panel() ? 2 : st && icom_quick() ? 4 : 0;
        if (m != (int)c->menu_btn) menu_btn(c, m);
        if (m) return;                                   /* MENU / MODE / QUICK up: only the button; no panel  */
    }
    uint32_t y = c->ov_y > 272 - OV_H ? 272 - OV_H : c->ov_y;
    c->ov_checks++;
    /* stock look until something is chosen: the panel shows only for a running app, or for 10 s after a failure */
    static uint32_t fail_at, last_state;
    if (c->app_state == 4 && last_state != 4) fail_at = c->heartbeat;
    last_state = c->app_state;
    int want = c->app_state == 2 || c->gfx_owner || (c->app_state == 4 && c->heartbeat - fail_at < 200);
    if (!c->ov_req || !want) {
        if (c->ov_on) { gr3_off(); c->ov_on = 0; }
        c->ov_clear = 0;
        return;
    }
    int known = *(volatile uint32_t *)ICOM_DISP_LIT == ICOM_DISP_STRUCT;
    int scope = known && *(volatile uint8_t *)ICOM_DISP_SCOPE != 0;
    if (scope && (bicat_digi_view() == 2 || c->scope_panel)) scope = 0;   /* view C / API 20 apps: under the scope */  /* view C: the panel sits below Icom's scope (blank check stays) */
    if (scope || !gr2_area_blank(c, y, known ? 0 : OV_MARGIN)) {   /* Icom wants this area: step aside now  */
        c->ov_blocked = 1; c->ov_clear = 0;
        if (c->ov_on) { gr3_off(); c->ov_on = 0; c->ov_hides++; }
        return;
    }
    c->ov_blocked = 0;
    if (!c->ov_on) {
        if (++c->ov_clear < OV_CLEAR_NEED) return;   /* wait for a settled, empty screen                     */
        if (c->gfx_owner && !c->gfx_frames) return;  /* app surface: show once it has a frame                */
        draw(c); gr3_on(y); c->ov_on = 1;
        return;
    }
    if (c->ov_checks & 1) draw(c);                   /* redraw at 10 Hz, guard at 20 Hz                       */
}
