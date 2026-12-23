/* B-ICAT mouse cursor (API 15; docs/BLUETOOTH_HID.md section 4).
 *
 * Input: CI-V 12 25 (civ.c): groups of 4 bytes {dx+64, dy+64, buttons, wheel+64} (all < 0x80), from a PC, a phone or
 * the ESP32 Bluetooth bridge (BT keyboard + mouse -> SPP data device -> CI-V). The CI-V handler only accumulates;
 * this file runs in B-ICAT's task (20 Hz).
 *
 * Drawing: VDC5 GR3 shows one rectangle at a time and is already used by the B-ICAT panel, the HOMEBREW button and
 * full-screen apps, so the cursor is not a GR3 window. Each of its pixels is written into whichever plane is on top
 * at that point: our GR3 buffer where the GR3 window is shown, else Icom's GR2 frame (RGB565). The pixels underneath
 * are saved; a cursor pixel is restored only if it still holds our colour (if Icom or an app redrew it, theirs
 * stays). Every tick the cursor pixels are checked and re-applied over anything redrawn on top, so the cursor stays
 * visible. The colours are a near-white and a near-black that Icom's UI does not use, so "still ours" is reliable.
 * Hidden 5 s after the last movement or click.
 *
 * Buttons: left = touch at the cursor (the injected-touch path, so Icom's GUI and B-ICAT screens both respond),
 * held = drag; right = EXIT (to the app when it holds the screen, else to Icom's key path); wheel = BICAT_IN_WHEEL
 * for apps. Cursor size 12 x 19 px with the hot spot at the tip. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"

#define VDC5      0xFCFF7400u
#define R(off)    (*(volatile uint32_t *)(VDC5 + (off)))
#define GR2       0x300u
#define GR3       0x380u
#define FLM_RD    0x04u
#define FLM2      0x0cu
#define FLM3      0x10u
#define AB1       0x20u
#define AB2       0x24u
#define AB3       0x28u
#define SCR_W     480
#define SCR_H     272
#define HIDE_TICKS 100u                               /* 5 s at 20 Hz                                       */

static const char *const ARROW[] = {
    "B...........", "BB..........", "BWB.........", "BWWB........", "BWWWB.......", "BWWWWB......",
    "BWWWWWB.....", "BWWWWWWB....", "BWWWWWWWB...", "BWWWWWWWWB..", "BWWWWWWWWWB.", "BWWWWWWBBBBB",
    "BWWWBWWB....", "BWWBBWWB....", "BWB..BWWB...", "BB...BWWB...", "B.....BWWB..", "......BWWB..",
    ".......BB...",
};
#define CW 12
#define CH 19
#define W565 0xf7beu                                  /* near-white / near-black: not Icom UI colours        */
#define B565 0x0841u
#define W4444 0xfeeeu
#define B4444 0xf111u

/* written by the CI-V handler (Icom's CI-V task), read by the task */
static volatile int32_t acc_dx, acc_dy, acc_wheel;
static volatile uint32_t btn_now, btn_seq;
void bicat_mouse_rel(int dx, int dy, uint32_t buttons, int wheel)
{
    acc_dx += dx; acc_dy += dy; acc_wheel += wheel; btn_now = buttons; btn_seq++;
}
static volatile int16_t abs_x = -1, abs_y = -1;
void bicat_mouse_abs(int x, int y) { abs_x = (int16_t)x; abs_y = (int16_t)y; }   /* 12 22 also shows the cursor */

extern volatile int16_t bicat_inj_x, bicat_inj_y;
void bicat_input_inject(uint8_t type, uint16_t code);
void bicat_icom_key_inject(uint8_t code);

struct px { uint16_t *a; uint16_t bg, ours; };
#define NPX 118                                       /* non-transparent pixels in ARROW                     */
#define P ((struct px *)0x20830400u)                  /* 944 B in the Tier-0 carve after the task stack (bicat_ctl.h) */
static int np, vis, cx = SCR_W / 2, cy = SCR_H / 2;
static uint32_t last_act, last_btn;

static void dclean(const void *p)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"((uint32_t)p & ~31u));      /* DCCMVAC                 */
}
/* the plane on top at panel pixel (x, y): address and our colours for it */
static uint16_t *top_px(int x, int y, int white, uint16_t *col)
{
    uint32_t vs = R(GR2 + AB2) >> 16 & 0x7ff, hs = R(GR2 + AB3) >> 16 & 0x7ff;
    if (R(GR3 + FLM_RD) & 1 && (R(GR3 + AB1) & 3) == 3) {
        int wy = (int)(R(GR3 + AB2) >> 16 & 0x7ff) - (int)vs, wh = (int)(R(GR3 + AB2) & 0x7ff);
        int wx = (int)(R(GR3 + AB3) >> 16 & 0x7ff) - (int)hs, ww = (int)(R(GR3 + AB3) & 0x7ff);
        if (x >= wx && x < wx + ww && y >= wy && y < wy + wh) {
            uint8_t *b = (uint8_t *)R(GR3 + FLM2); uint32_t st = R(GR3 + FLM3) >> 16 & 0x7fff;
            if (!b || !st) return 0;
            *col = white ? W4444 : B4444;
            return (uint16_t *)(b + (uint32_t)(y - wy) * st + (uint32_t)(x - wx) * 2);
        }
    }
    uint8_t *b = (uint8_t *)R(GR2 + FLM2); uint32_t st = R(GR2 + FLM3) >> 16 & 0x7fff;
    if (!b || !st) return 0;
    *col = white ? W565 : B565;
    return (uint16_t *)(b + (uint32_t)y * st + (uint32_t)x * 2);
}
static void erase(void)
{
    for (int i = 0; i < np; i++) if (P[i].a && *P[i].a == P[i].ours) { *P[i].a = P[i].bg; dclean(P[i].a); }
    np = 0;
}
static void draw(void)
{
    np = 0;
    for (int r = 0; r < CH; r++) for (int k = 0; k < CW; k++) {
        char ch = ARROW[r][k];
        int x = cx + k, y = cy + r;
        if (ch == '.' || x >= SCR_W || y >= SCR_H) continue;
        uint16_t col, *a = top_px(x, y, ch == 'W', &col);
        if (!a || np >= NPX) continue;
        P[np].a = a; P[np].bg = *a; P[np].ours = col; *a = col; dclean(a); np++;
    }
}
/* keep the cursor on top: a pixel redrawn underneath (or a plane change) is saved again and covered again */
static void repair(void)
{
    int i = 0;
    for (int r = 0; r < CH; r++) for (int k = 0; k < CW; k++) {
        char ch = ARROW[r][k];
        int x = cx + k, y = cy + r;
        if (ch == '.' || x >= SCR_W || y >= SCR_H) continue;
        if (i >= np) return;
        uint16_t col, *a = top_px(x, y, ch == 'W', &col);
        if (a != P[i].a) {                                   /* GR3 window appeared / went: move to the new plane */
            if (P[i].a && *P[i].a == P[i].ours) { *P[i].a = P[i].bg; dclean(P[i].a); }
            P[i].a = a; P[i].ours = col;
            if (a) { P[i].bg = *a; *a = col; dclean(a); }
        } else if (a && *a != P[i].ours) { P[i].bg = *a; *a = col; dclean(a); }
        i++;
    }
}

void bicat_cursor_task(struct bicat_ctl *c)
{
    int dx = acc_dx, dy = acc_dy, wh = acc_wheel; acc_dx -= dx; acc_dy -= dy; acc_wheel -= wh;
    uint32_t b = btn_now, seq = btn_seq;
    static uint32_t seen_seq;
    int moved = dx || dy;
    int ax = abs_x, ay = abs_y;
    if (ax >= 0) { abs_x = -1; if (ax != cx || ay != cy) { dx = ax - cx; dy = ay - cy; moved = 1; } }
    if (!moved && seq == seen_seq && !wh) {
        if (vis) { if (c->heartbeat - last_act > HIDE_TICKS) { erase(); vis = 0; c->cur_vis = 0; } else repair(); }
        return;
    }
    seen_seq = seq; last_act = c->heartbeat;
    int nx = cx + dx, ny = cy + dy;
    if (nx < 0) nx = 0;
    if (nx > SCR_W - 1) nx = SCR_W - 1;
    if (ny < 0) ny = 0;
    if (ny > SCR_H - 1) ny = SCR_H - 1;
    if (vis && (nx != cx || ny != cy)) erase();
    cx = nx; cy = ny;
    if (!vis || moved) { if (!vis) np = 0; draw(); vis = 1; }
    else repair();
    __asm__ volatile("dsb" ::: "memory");
    /* buttons */
    uint32_t down = b & ~last_btn, up = last_btn & ~b;
    if (b & 1) { bicat_inj_x = (int16_t)cx; bicat_inj_y = (int16_t)cy; }          /* left: touch / drag          */
    else if (up & 1) { bicat_inj_x = 9999; bicat_inj_y = 9999; }
    if ((down & 2) && c->bi_screen) { void bicat_builtin_close(void); bicat_builtin_close(); }
    else if (down & 2) { if (c->in_grab) bicat_input_inject(BICAT_IN_KEY, BICAT_KEYC_EXIT); else bicat_icom_key_inject(BICAT_KEYC_EXIT); }
    if (wh) bicat_input_inject(BICAT_IN_WHEEL, (uint16_t)(int16_t)wh);
    last_btn = b;
    c->cur_x = (uint32_t)cx; c->cur_y = (uint32_t)cy; c->cur_vis = 1; c->cur_moves++;
}
