/* Nixie tube renderer (ARGB4444 surface). Original procedural art: wire cathodes from glyphs.h, distance-field
 * glow, glass, mesh. Integer maths only. Themes (v0.2): the glow, glass, cathode and background colours; any scale.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NIXIE_DRAW_H
#define NIXIE_DRAW_H
#include <stdint.h>
struct nx_surf { uint16_t *px; int w, h, stride; };
#define NX_TUBE_W 66                  /* at scale 16 (1.0)                                                    */
#define NX_TUBE_H 116
#define NX_COLON_W 22
/* colours as 0xRRGGBB: core (white-hot centre), hot, neon (the glow), halo, cathode (unlit wires), glass, bg */
struct nx_theme { const char *name; uint32_t core, hot, neon, halo, cathode, glass, bg; };
#define NX_NTHEME 5
extern const struct nx_theme nx_themes[NX_NTHEME];
void nx_set_theme(const struct nx_theme *t);                       /* before drawing; default: themes[0]   */
uint16_t nx_bg(void);                                              /* the theme's background, ARGB4444     */
/* scale in 1/16: 16 = 66 x 116 px tube; the tube is NX_TUBE_W * scale / 16 wide */
void nx_tube(struct nx_surf *s, int x, int y, int digit, int scale);   /* digit -1 = all cathodes dark       */
void nx_colon(struct nx_surf *s, int x, int y, int lit, int scale);
void nx_clear(struct nx_surf *s, uint16_t argb4444);
#endif
