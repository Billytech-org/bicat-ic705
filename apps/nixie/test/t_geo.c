/* Host test: nxgeo.h (projection, Maidenhead locators, distances).   cc -O2 -I.. t_geo.c -lm -o t_geo && ./t_geo
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "nxgeo.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b, e) (fabs((a) - (b)) <= (e))

static void grid(const char *g, int ok, double la, double lo)
{
    double a = 0, b = 0; int r = nx_grid_ll(g, (int)strlen(g), &a, &b);
    CHECK(r == ok, "%s valid %d, want %d", g, r, ok);
    if (ok) CHECK(NEAR(a, la, 1e-9) && NEAR(b, lo, 1e-9), "%s -> %.6f %.6f, want %.6f %.6f", g, a, b, la, lo);
}

int main(void)
{
    /* projection: pixel centres round-trip, edges wrap / clamp */
    int bad = 0;
    for (int y = 0; y < NX_MAP_H; y++) for (int x = 0; x < NX_MAP_W; x++) {
        int px, py; nx_ll_px(nx_px_lat(y), nx_px_lon(x), &px, &py); if (px != x || py != y) bad++;
    }
    CHECK(!bad, "pixel round trip: %d bad", bad);
    int x, y;
    nx_ll_px(90, -180, &x, &y); CHECK(x == 0 && y == 0, "NW corner %d %d", x, y);
    nx_ll_px(-90, 179.999, &x, &y); CHECK(x == 479 && y == 239, "SE corner %d %d", x, y);
    nx_ll_px(0, 180, &x, &y); CHECK(x == 0 && y == 120, "180 E wraps to x 0 (%d %d)", x, y);
    nx_ll_px(0, 0, &x, &y); CHECK(x == 240 && y == 120, "0,0 -> %d %d", x, y);
    nx_ll_px(95, 540, &x, &y); CHECK(x == 0 && y == 0, "out of range: %d %d", x, y);
    CHECK(NEAR(nx_px_lon(0), -179.625, 1e-12) && NEAR(nx_px_lat(239), -89.625, 1e-12), "pixel centres");

    /* Maidenhead */
    grid("EM73", 1, 33.5, -85.0);
    grid("em73", 1, 33.5, -85.0);
    grid("JN58td", 1, 48.0 + 3.0 / 24 + 1.0 / 48, 10.0 + 19 * 2.0 / 24 + 1.0 / 24);
    grid("JN58TD", 1, 48.0 + 3.0 / 24 + 1.0 / 48, 10.0 + 19 * 2.0 / 24 + 1.0 / 24);
    grid("AA00", 1, -89.5, -179.0);                         /* the map's corners */
    grid("RR99", 1, 89.5, 179.0);
    grid("AA00aa", 1, -90 + 1.0 / 48, -180 + 1.0 / 24);
    grid("RR99xx", 1, 90 - 1.0 / 48, 180 - 1.0 / 24);
    grid("FN31pr45", 1, 41.0 + 17.0 / 24 + 5.0 / 240 + 1.0 / 480, -74.0 + 15 * 2.0 / 24 + 4 * 2.0 / 240 + 1.0 / 240);
    grid("SA00", 0, 0, 0); grid("AS00", 0, 0, 0); grid("EM7", 0, 0, 0); grid("EM", 0, 0, 0); grid("EM73a", 0, 0, 0);
    grid("EM73ay", 0, 0, 0); grid("EMA3", 0, 0, 0); grid("EM73ab1", 0, 0, 0); grid("EM73abc1", 0, 0, 0);

    /* distance: London - New York 5,570 km, a quarter meridian 10,008 km, zero, antipodes */
    CHECK(NEAR(nx_km(51.5074, -0.1278, 40.7128, -74.0060), 5570.2, 1.0), "LON-NYC %.1f", nx_km(51.5074, -0.1278, 40.7128, -74.0060));
    CHECK(NEAR(nx_km(0, 0, 90, 0), 6371.0 * M_PI / 2, 0.01), "quarter meridian");
    CHECK(nx_km(33.5, -85, 33.5, -85) < 1e-6, "zero");
    CHECK(NEAR(nx_km(10, 20, -10, -160), 6371.0 * M_PI, 0.01), "antipodes %.3f", nx_km(10, 20, -10, -160));
    printf("t_geo: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
