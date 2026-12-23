/* On-screen keyboard for B-ICAT full-screen apps (shared): typing on the radio's touch screen, for apps whose text
 * otherwise comes only from a PC / phone keyboard over CI-V. Five rows of ten keys:
 *     1 2 3 4 5 6 7 8 9 0 / Q W E R T Y U I O P / A S D F G H J K L / / Z X C V B N M , . ? / SPACE  DEL  OK
 * Keys give the same codes as a PC keyboard (BICAT_IN_CHAR): letters upper case, 0x08 = DEL, 0x0d = OK (Enter).
 *   osk_draw(surf, x, y, w, h)   draw it in the given area (w / 10 per key, h / 5 per row)
 *   osk_hit(x, y, w, h, tx, ty)  touch at tx, ty -> key code, or 0 outside a key
 * Header-only, no libc. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_OSK_H
#define APP_OSK_H
#include "gfx.h"

static const char OSK_ROWS[4][11] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM,.?" };
#define OSK_BG   GFX_ARGB(0xff, 0x14, 0x18, 0x1c)
#define OSK_KEY  GFX_ARGB(0xff, 0x34, 0x3c, 0x48)
#define OSK_EDGE GFX_ARGB(0xff, 0x60, 0x6c, 0x78)
#define OSK_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define OSK_OK   GFX_ARGB(0xff, 0x20, 0x90, 0x40)

static void osk__key(struct gfx_surf *s, int x, int y, int w, int h, const char *l, gfx_px c)
{
    gfx_fill(s, x + 1, y + 1, w - 2, h - 2, c); gfx_frame(s, x + 1, y + 1, w - 2, h - 2, OSK_EDGE);
    gfx_text(s, x + (w - gfx_text_w(l, GFX_FONT_S)) / 2, y + (h - 16) / 2, l, GFX_FONT_S, OSK_TXT);
}
static void osk_draw(struct gfx_surf *s, int x, int y, int w, int h)
{
    int kw = w / 10, kh = h / 5;
    gfx_fill(s, x, y, w, h, OSK_BG);
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 10; k++) { char l[2] = { OSK_ROWS[r][k], 0 }; osk__key(s, x + k * kw, y + r * kh, kw, kh, l, OSK_KEY); }
    osk__key(s, x, y + 4 * kh, 6 * kw, kh, "SPACE", OSK_KEY);
    osk__key(s, x + 6 * kw, y + 4 * kh, 2 * kw, kh, "DEL", OSK_KEY);
    osk__key(s, x + 8 * kw, y + 4 * kh, 2 * kw, kh, "OK", OSK_OK);
}
static int osk_hit(int x, int y, int w, int h, int tx, int ty)
{
    int kw = w / 10, kh = h / 5;
    if (tx < x || ty < y || tx >= x + 10 * kw || ty >= y + 5 * kh) return 0;
    int k = (tx - x) / kw, r = (ty - y) / kh;
    if (r < 4) return OSK_ROWS[r][k];
    return k < 6 ? ' ' : k < 8 ? 0x08 : 0x0d;
}
#endif
