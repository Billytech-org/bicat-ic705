/* Host test: the MAP face renderer (nixie_map.c). The world map file decodes to land and sea where they are; the
 * shading classes match a terminator mask computed apart in Python (ref_mask.py) on the solstices, an equinox and
 * a gray-line hour; the touch picks the nearest shown dot; old dots and hidden classes are not drawn.
 *   cc -O2 -I.. -I../../../bicat/gfx t_map.c ../nixie_map.c ../../../bicat/gfx/gfx.c -lm -o t_map
 *   ./t_map ../NIXWORLD.BIC REF_DIR      (REF_DIR: ref_<n>.bin from ref_mask.py, see run.sh)
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nixie_map.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static uint16_t fb[480 * 252];
static struct gfx_surf S = { fb, 480, 252, 480 };

static uint8_t *slurp(const char *p, uint32_t *n)
{
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long k = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)k); *n = (uint32_t)fread(b, 1, (size_t)k, f); fclose(f); return b;
}
static void face0(struct nx_face *f, const struct nx_world *w, int y, int mo, int d, int h, int mi)
{
    memset(f, 0, sizeof *f); f->world = w; f->sel = -1; f->hours = 3; f->cls_mask = 0x1f;
    nx_sun_at(&f->sun, nx_days(y, mo, d), h * 3600.0 + mi * 60.0);
    f->now = nx_days(y, mo, d) * 1440 + h * 60 + mi;
}

static void t_world(const char *path, struct nx_world *w)
{
    uint32_t n; uint8_t *b = slurp(path, &n);
    CHECK(b && nx_world_parse(w, b, n) == 0, "%s parses", path);
    if (!b) return;
    uint8_t bad[32]; memcpy(bad, b, 32); bad[4] = 1;
    CHECK(nx_world_parse(w, bad, 32) < 0, "wrong size refused");
    CHECK(nx_world_parse(w, b, 10) < 0, "short refused");
    nx_world_parse(w, b, n);
    /* daylight everywhere is not possible; take noon at Greenwich on the March equinox and read the day colours */
    struct nx_face f; face0(&f, w, 2026, 3, 20, 12, 0);
    nx_map_draw(&S, &f, 0, 240);
    gfx_px sea = fb[(NX_MAP_Y0 + 120) * 480 + 213], land = fb[(NX_MAP_Y0 + 120) * 480 + 266];    /* 0 N 20 W, 0 N 20 E */
    CHECK(sea != land, "land and sea differ");
    static const struct { double la, lo; int land; const char *what; } P[] = {
        { 0, 20.3, 1, "Congo" }, { 3, -30.3, 0, "Atlantic" }, { 40.1, -99.8, 1, "Kansas" }, { -25.1, 134.9, 1, "Australia" },
        { 45.1, -30.1, 0, "North Atlantic" }, { 30.1, 30.9, 1, "Cairo" }, { 41.9, 50.6, 0, "Caspian (a lake)" }, { 10.1, -150.1, 0, "Pacific" },
        { 51.6, -0.1, 1, "London" }, { -33.1, -63.1, 1, "Argentina" } };
    for (unsigned i = 0; i < sizeof P / sizeof P[0]; i++) {
        int x, y; nx_ll_px(P[i].la, P[i].lo, &x, &y);
        struct nx_sun s = f.sun; double el = nx_sun_elev(&s, P[i].la, P[i].lo);
        if (el < 0) continue;                                    /* only day-side points: their colour is the day colour */
        gfx_px c = fb[(NX_MAP_Y0 + y) * 480 + x];
        int is_land = c != sea && c != fb[(NX_MAP_Y0 + 121) * 480 + 213];
        CHECK(is_land == P[i].land, "%s (%.1f %.1f) land %d", P[i].what, P[i].la, P[i].lo, is_land);
    }
}

static void t_mask(const char *dir)
{
    static const struct { int y, mo, d, h, mi; } W[] = { { 2026, 6, 21, 12, 0 }, { 2026, 12, 21, 18, 30 }, { 2026, 3, 20, 6, 0 }, { 2026, 9, 23, 23, 45 } };
    for (unsigned k = 0; k < sizeof W / sizeof W[0]; k++) {
        char p[512]; snprintf(p, sizeof p, "%s/ref_%u.bin", dir, k);
        uint32_t n; uint8_t *ref = slurp(p, &n);
        CHECK(ref && n == 480 * 240, "%s", p);
        if (!ref) continue;
        struct nx_face f; face0(&f, 0, W[k].y, W[k].mo, W[k].d, W[k].h, W[k].mi);
        nx_map_draw(&S, &f, 0, 240);
        /* colour -> class by majority over the pixels off the grid lines and bands */
        static gfx_px cv[64]; static int cn[64][5]; int nc = 0; memset(cn, 0, sizeof cn);
        int sx, sy; nx_ll_px(f.sun.ss_lat, f.sun.ss_lon, &sx, &sy);
        for (int y = NX_BAND_TOP; y < NX_BAND_BOT; y++) for (int x = 0; x < 480; x++) {
            if (y % 40 == 0 || x % 40 == 0 || ((x - sx) * (x - sx) + (y - sy) * (y - sy) < 100)) continue;   /* grid, the Sun mark */
            gfx_px c = fb[(NX_MAP_Y0 + y) * 480 + x]; int i = 0;
            while (i < nc && cv[i] != c) i++;
            if (i == nc && nc < 64) cv[nc++] = c;
            if (i < 64) cn[i][ref[y * 480 + x]]++;
        }
        int wrong = 0, total = 0, seen = 0;
        for (int i = 0; i < nc; i++) {
            int b = 0;
            for (int h = 0; h < 5; h++) { total += cn[i][h]; if (cn[i][h] > cn[i][b]) b = h; }
            for (int h = 0; h < 5; h++) if (h != b) wrong += cn[i][h];
            seen |= 1 << b;
        }
        printf("mask %d-%02d-%02d %02d:%02d: %d colours, %d of %d pixels differ from the reference\n", W[k].y, W[k].mo, W[k].d, W[k].h, W[k].mi, nc, wrong, total);
        CHECK(nc == 5 && seen == 0x1f, "five shades, one per class (%d, %x)", nc, seen);
        CHECK(wrong * 1000 < total, "within 0.1 %% of the reference (%d)", wrong);
        free(ref);
    }
}

static void t_dots(void)
{
    struct nx_dot d[4]; memset(d, 0, sizeof d);
    struct nx_face f; face0(&f, 0, 2026, 12, 24, 12, 0);
    strcpy(d[0].call, "N0NEW"); d[0].cls = NX_C_FTX; d[0].lat = 3350; d[0].lon = -8500; d[0].t = f.now - 10;
    strcpy(d[1].call, "N0OLD"); d[1].cls = NX_C_FTX; d[1].lat = 3360; d[1].lon = -8490; d[1].t = f.now - 4 * 60;   /* 4 h: hidden at 3 h */
    strcpy(d[2].call, "N0APR"); d[2].cls = NX_C_APRS; d[2].lat = 3370; d[2].lon = -8480; d[2].t = f.now - 30;
    strcpy(d[3].call, "N0WSP"); d[3].cls = NX_C_WSPR; d[3].lat = -3387; d[3].lon = 15121; d[3].t = f.now - 100;
    f.dot = d; f.ndot = 4; f.own = 1; f.own_lat = 51.5; f.own_lon = 0;
    CHECK(nx_dots_shown(&f) == 3, "3 shown (%d)", nx_dots_shown(&f));
    int x, y; nx_dot_xy(&f, 0, &x, &y);
    CHECK(nx_dot_at(&f, x + 2, y + 1, 8) == 0, "touch picks N0NEW");
    CHECK(nx_dot_at(&f, x + 30, y, 8) == -1, "nothing near");
    f.cls_mask = 1 << NX_C_APRS; CHECK(nx_dots_shown(&f) == 1 && nx_dot_at(&f, x, y, 8) == 2, "APRS only");
    f.cls_mask = 0x1f; f.hours = 24; CHECK(nx_dots_shown(&f) == 4, "24 h: all");
    f.sel = 3; nx_map_draw(&S, &f, 0, 240);                       /* the selection box draws (no crash, inside) */
}

int main(int argc, char **argv)
{
    struct nx_world w;
    t_world(argc > 1 ? argv[1] : "../NIXWORLD.BIC", &w);
    t_mask(argc > 2 ? argv[2] : ".");
    t_dots();
    printf("t_map: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
