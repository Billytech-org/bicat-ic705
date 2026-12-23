/* gfx_shared.h - call B-ICAT's gfx library (API 26) instead of linking bicat/gfx/gfx.c into the app: the app saves
 * ~8 KB (code + the 8x16 / 12x24 fonts). Include it in ONE source file of the app (it defines the gfx_* functions
 * as small forwarders into B-ICAT's table), after bicat.h; don't link gfx.c. The app must check BICAT_HAS(gfx_tab)
 * at start (older firmware: no table) before drawing.
 * B-ICAT is built soft-float, apps hard-float: fine, none of these functions takes or returns a float.
 * SPDX-License-Identifier: MIT */
#ifndef BICAT_GFX_SHARED_H
#define BICAT_GFX_SHARED_H
#include "gfx.h"
#include "bicat.h"
#define GFX__F(i, T) ((T)BICAT__S->gfx_tab[i])
gfx_px gfx_from_argb8888(uint32_t c) { return GFX__F(BICAT_GFX_FROM_ARGB8888, gfx_px (*)(uint32_t))(c); }
void gfx_fill(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c) { GFX__F(BICAT_GFX_FILL, void (*)(struct gfx_surf *, int, int, int, int, gfx_px))(s, x, y, w, h, c); }
void gfx_blend_px(struct gfx_surf *s, int x, int y, gfx_px c) { GFX__F(BICAT_GFX_BLEND_PX, void (*)(struct gfx_surf *, int, int, gfx_px))(s, x, y, c); }
void gfx_frame(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c) { GFX__F(BICAT_GFX_FRAME, void (*)(struct gfx_surf *, int, int, int, int, gfx_px))(s, x, y, w, h, c); }
void gfx_hline(struct gfx_surf *s, int x, int y, int w, gfx_px c) { GFX__F(BICAT_GFX_HLINE, void (*)(struct gfx_surf *, int, int, int, gfx_px))(s, x, y, w, c); }
void gfx_vline(struct gfx_surf *s, int x, int y, int h, gfx_px c) { GFX__F(BICAT_GFX_VLINE, void (*)(struct gfx_surf *, int, int, int, gfx_px))(s, x, y, h, c); }
void gfx_line(struct gfx_surf *s, int x0, int y0, int x1, int y1, gfx_px c) { GFX__F(BICAT_GFX_LINE, void (*)(struct gfx_surf *, int, int, int, int, gfx_px))(s, x0, y0, x1, y1, c); }
int gfx_text(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c) { return GFX__F(BICAT_GFX_TEXT, int (*)(struct gfx_surf *, int, int, const char *, int, gfx_px))(s, x, y, t, font, c); }
int gfx_text_w(const char *t, int font) { return GFX__F(BICAT_GFX_TEXT_W, int (*)(const char *, int))(t, font); }
int gfx_bic_info(const void *b, uint32_t n, int *w, int *h) { return GFX__F(BICAT_GFX_BIC_INFO, int (*)(const void *, uint32_t, int *, int *))(b, n, w, h); }
int gfx_bic_draw(struct gfx_surf *s, int x, int y, const void *b, uint32_t n) { return GFX__F(BICAT_GFX_BIC_DRAW, int (*)(struct gfx_surf *, int, int, const void *, uint32_t))(s, x, y, b, n); }
char *gfx_utoa(char *p, uint32_t v) { return GFX__F(BICAT_GFX_UTOA, char *(*)(char *, uint32_t))(p, v); }
#endif
