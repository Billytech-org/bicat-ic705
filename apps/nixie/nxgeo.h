/* NIXIE MAP: the map's projection and the station positions. Equirectangular (plate carree) 480 x 240: 0.75 degree
 * per pixel, x = 0 at 180 W, y = 0 at 90 N. Maidenhead locators (IARU Region 1, 1980: field 20 x 10 degrees, square
 * 2 x 1, subsquare 5' x 2.5', extended square 30" x 15") to the centre of the area. Great-circle distance (haversine,
 * mean Earth radius 6371 km). Host tests: apps/nixie/test/t_geo.c. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXGEO_H
#define NXGEO_H
#include "nxmath.h"

#define NX_MAP_W 480
#define NX_MAP_H 240
#define NX_PX_DEG 0.75

/* map pixel of a position (x 0..479, y 0..239; longitudes wrap, latitudes clamp) */
NX_FN inline void nx_ll_px(double lat, double lon, int *x, int *y)
{
    double fx = nx_fmod(lon + 180.0, 360.0) / NX_PX_DEG, fy = (90.0 - lat) / NX_PX_DEG;
    int ix = (int)fx, iy = (int)fy;
    if (ix >= NX_MAP_W) ix = NX_MAP_W - 1;
    if (iy < 0) iy = 0;
    if (iy >= NX_MAP_H) iy = NX_MAP_H - 1;
    *x = ix; *y = iy;
}
/* the centre of a map pixel */
NX_FN inline double nx_px_lon(int x) { return (x + 0.5) * NX_PX_DEG - 180.0; }
NX_FN inline double nx_px_lat(int y) { return 90.0 - (y + 0.5) * NX_PX_DEG; }

/* Maidenhead locator of 4, 6 or 8 characters (either case) -> the centre of its area; 1 = valid. Anything else
 * (2 characters, odd lengths, letters out of range) is refused: a 2-character field is 2,000 km wide. */
NX_FN int nx_grid_ll(const char *g, int n, double *lat, double *lon)
{
    if (n != 4 && n != 6 && n != 8) return 0;
    int c0 = g[0] & ~32, c1 = g[1] & ~32;
    if (c0 < 'A' || c0 > 'R' || c1 < 'A' || c1 > 'R') return 0;
    if (g[2] < '0' || g[2] > '9' || g[3] < '0' || g[3] > '9') return 0;
    double lo = (c0 - 'A') * 20.0 - 180.0 + (g[2] - '0') * 2.0, la = (c1 - 'A') * 10.0 - 90.0 + (g[3] - '0') * 1.0;
    double wlo = 2.0, wla = 1.0;
    if (n >= 6) {
        int s0 = g[4] | 32, s1 = g[5] | 32;
        if (s0 < 'a' || s0 > 'x' || s1 < 'a' || s1 > 'x') return 0;
        wlo /= 24.0; wla /= 24.0;
        lo += (s0 - 'a') * wlo; la += (s1 - 'a') * wla;
    }
    if (n == 8) {
        if (g[6] < '0' || g[6] > '9' || g[7] < '0' || g[7] > '9') return 0;
        wlo /= 10.0; wla /= 10.0;
        lo += (g[6] - '0') * wlo; la += (g[7] - '0') * wla;
    }
    *lon = lo + wlo / 2.0; *lat = la + wla / 2.0;
    return 1;
}

/* great-circle distance in km */
NX_FN double nx_km(double la1, double lo1, double la2, double lo2)
{
    double a = nx_sind((la2 - la1) / 2.0), b = nx_sind((lo2 - lo1) / 2.0);
    double h = a * a + nx_cosd(la1) * nx_cosd(la2) * b * b;
    if (h > 1.0) h = 1.0;
    return 2.0 * 6371.0 * nx_asin(nx_sqrt(h));
}
#endif
