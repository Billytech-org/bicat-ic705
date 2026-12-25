/* NIXIE MAP face: the gray-line world map (480 x 240 under a 12-line top margin, full screen 480 x 252).
 * Night shading by the Sun's elevation (nxsun.h: day, civil, nautical, astronomical twilight, night), the sub-solar
 * point, stations heard as coloured dots (nxlog.h), the own station as a cross, UTC, local time and the date on a
 * darkened top band, a legend on a bottom band, and the touched station's details. Host preview: test/map_preview.c.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NIXIE_MAP_H
#define NIXIE_MAP_H
#include <stdint.h>
#include "gfx.h"
#include "nxlog.h"

#define NX_MAP_Y0   12                   /* surface row of map row 0                                         */
#define NX_BAND_TOP 28                   /* map rows 0..27 under the darkened top band (screen rows 0..39)   */
#define NX_BAND_BOT 224                  /* map rows 224..239 under the bottom band (screen rows 236..251)   */

struct nx_world { uint16_t w, h; uint32_t pal[4]; const uint8_t *rle; uint32_t rlen; };
/* a NIXWORLD.BIC image (tools/mkworld.py: BIC1, 480 x 240, CLUT8 + RLE, classes 1 sea 2 land 3 coast) -> 0 */
int nx_world_parse(struct nx_world *w, const uint8_t *b, uint32_t n);

struct nx_face {
    const struct nx_world *world;        /* 0: no map file (a plain sea with the grid lines)                 */
    struct nx_sun sun;
    const struct nx_dot *dot; int ndot;  /* stations                                                         */
    int32_t now; int hours;              /* UTC minutes from 2000; dots of the last hours                     */
    uint8_t cls_mask;                    /* 1 << NX_C_*: the classes shown                                   */
    int own; double own_lat, own_lon;    /* own station                                                      */
    int moon; double moon_lat, moon_lon; /* the sub-lunar point (HAM face, v0.4)                              */
    int sel;                             /* touched dot (index in dot[]) or -1                               */
    const char *t_utc, *t_line1, *t_line2;   /* top band: big UTC, two small lines at the right              */
    const char *t_hint;                  /* bottom band, right                                               */
};
/* the dot's position on the surface; 0 = not shown (too old, class hidden) */
int nx_dot_xy(const struct nx_face *f, int i, int *x, int *y);
/* the dot nearest a touch within r pixels (surface coordinates), or -1 */
int nx_dot_at(const struct nx_face *f, int x, int y, int r);
/* draw map rows [r0, r1) and everything over them (dots, markers, bands, text, the selection box) */
void nx_map_draw(struct gfx_surf *s, const struct nx_face *f, int r0, int r1);
/* the HAM face's half-size map (v0.4): 240 x 120 at x0, y0 (every second pixel of every second row), the same
 * shading, the Sun, the Moon, the own station and the dots; no bands, no text */
#define NX_MINI_W 240
#define NX_MINI_H 120
void nx_map_mini(struct gfx_surf *s, int x0, int y0, const struct nx_face *f);
/* number of dots shown */
int nx_dots_shown(const struct nx_face *f);
extern const uint32_t nx_cls_rgb[NX_NCLS];
extern const char *const nx_cls_name[NX_NCLS];
#endif
