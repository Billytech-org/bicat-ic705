/* B-ICAT gfx: tiny drawing library for the GR3 overlay (ARGB4444, 16 bit per pixel, per-pixel alpha).
 * Same code builds for the host (tests, PNG previews) and the radio. No allocation, no libc.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef BICAT_GFX_H
#define BICAT_GFX_H
#include <stdint.h>

typedef uint16_t gfx_px;                         /* ARGB4444                                      */
struct gfx_surf { gfx_px *px; int w, h, stride; };   /* stride in pixels                          */

#define GFX_ARGB(a, r, g, b) ((gfx_px)((((a) >> 4) << 12) | (((r) >> 4) << 8) | (((g) >> 4) << 4) | ((b) >> 4)))
#define GFX_CLEAR    ((gfx_px)0)
#define GFX_FONT_S   0   /* 8 x 16  */
#define GFX_FONT_L   1   /* 12 x 24 */

gfx_px gfx_from_argb8888(uint32_t c);
void gfx_fill(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c);       /* writes c (no blend)   */
void gfx_blend_px(struct gfx_surf *s, int x, int y, gfx_px c);                  /* c over the pixel      */
void gfx_frame(struct gfx_surf *s, int x, int y, int w, int h, gfx_px c);       /* 1 px outline          */
void gfx_hline(struct gfx_surf *s, int x, int y, int w, gfx_px c);
void gfx_vline(struct gfx_surf *s, int x, int y, int h, gfx_px c);
void gfx_line(struct gfx_surf *s, int x0, int y0, int x1, int y1, gfx_px c);   /* blended          */
int  gfx_text(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c);  /* returns end x   */
int  gfx_text_w(const char *t, int font);
/* .BIC image (CLUT8+RLE or CLUT8 raw, see docs/GRAPHICS_PLAN.md). Returns 0, or <0 if not a usable .BIC. */
int  gfx_bic_info(const void *bic, uint32_t len, int *w, int *h);
int  gfx_bic_draw(struct gfx_surf *s, int x, int y, const void *bic, uint32_t len);
/* small helpers */
char *gfx_utoa(char *p, uint32_t v);                                            /* returns end, no NUL   */
#endif
