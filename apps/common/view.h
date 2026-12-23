/* HALF / FULL for B-ICAT apps (owner's A6, docs/APP_LAYOUT.md). FULL = the 480 x 252 full screen (API 28) (bicat_screen_*),
 * HALF = B-ICAT's 480 x 120 panel under Icom's main screen (bicat_gfx_*). One surface at a time; switching clears it
 * and the app redraws. If the full screen cannot open (t2exec off, transmitting) the app stays half.
 *   struct view V;  view_open(&V, 0 / 1);  ... draw into V.s ...  view_present(&V);  view_close(&V);
 * Touches: full screen ones carry BICAT_INF_GRAB (y from the screen top: e.y - V.g.y), panel ones BICAT_INF_PANEL
 * (y from the panel top: e.y - V.g.y). Header-only. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_VIEW_H
#define APP_VIEW_H
#include "bicat.h"
#include "gfx.h"
struct view { struct bicat_gfx g; struct gfx_surf s; int half, open; };
static int view_open(struct view *v, int half)
{
    if (v->open) { if (v->half) bicat_gfx_close(); else bicat_screen_close(); v->open = 0; }
    int r = half ? bicat_gfx_open(&v->g) : bicat_screen_open(&v->g);
    if (r != 0 && !half) { half = 1; r = bicat_gfx_open(&v->g); }
    if (r != 0) return r;
    v->half = half; v->open = 1;
    v->s.px = v->g.px; v->s.w = v->g.w; v->s.h = v->g.h; v->s.stride = v->g.stride;
    return 0;
}
static void view_present(struct view *v) { if (!v->open) return; if (v->half) bicat_gfx_present(); else bicat_screen_present(); }
static void view_close(struct view *v) { if (!v->open) return; if (v->half) bicat_gfx_close(); else bicat_screen_close(); v->open = 0; }
/* the touch's y on the current surface, or -1 if it is not for this view */
static inline int view_y(const struct view *v, const struct bicat_input *e)
{
    if (!v->half && (e->flags & BICAT_INF_GRAB)) return e->y - v->g.y;
    if (v->half && (e->flags & BICAT_INF_PANEL)) return e->y - v->g.y;
    return -1;
}
#endif
