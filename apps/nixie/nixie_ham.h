/* NIXIE HAM face (v0.4, gap G21 / the HamClock-style face): two rows of small tubes, UTC and local time, the
 * half-size gray-line map with the Sun, the Moon and the stations heard, a Sun and Moon panel (next rise and set in
 * local time, elevation and azimuth now, the Moon's phase, lit fraction and age, a drawn Moon), and the own station.
 * Full screen 480 x 252. Host preview: apps/nixie/test/ham_preview.c. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NIXIE_HAM_H
#define NIXIE_HAM_H
#include "gfx.h"
#include "nixie_draw.h"
#include "nixie_map.h"

struct nx_ham_in {
    int32_t utc_day; int utc_sod;        /* UTC: days from 2000, seconds of the day                           */
    int loc_off;                         /* minutes local time is ahead of UTC                                */
    const char *loc_abbr;                /* "CST", "+0530" or "" (a manual offset)                             */
    int loc_src;                         /* 0 the manual offset, 1 the position (NIXTZ.BIN), 2 the sea zone   */
    int own; double lat, lon;            /* own position (GPS or the locator)                                 */
    int gps;                             /* the position is the GPS fix                                       */
    const char *call, *grid;             /* "" when unknown                                                   */
    struct nx_face *map;                 /* the mini map (dots, world); 0 = none. sun / moon are filled here  */
};
/* draw; full = 1 redraws everything, else the tubes that changed and, once a minute, the panels and the map */
void nx_ham_draw(struct gfx_surf *gs, struct nx_surf *s, const struct nx_ham_in *in, int full);
#endif
