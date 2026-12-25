/* Host preview of the HAM face: ham_preview NIXWORLD.BIC OUT.raw [YYYY MM DD HH MI]  (ARGB4444 480 x 252; run.sh -> PNG)
 * N0 calls only. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nixie_ham.h"
static uint16_t fb[480 * 252];
int main(int argc, char **argv)
{
    static uint8_t b[65536]; FILE *f = fopen(argv[1], "rb"); uint32_t n = f ? (uint32_t)fread(b, 1, sizeof b, f) : 0; if (f) fclose(f);
    struct nx_world w; int have = nx_world_parse(&w, b, n) == 0;
    int y = 2026, mo = 12, d = 24, h = 23, mi = 41;
    if (argc > 7) { y = atoi(argv[3]); mo = atoi(argv[4]); d = atoi(argv[5]); h = atoi(argv[6]); mi = atoi(argv[7]); }
    struct nx_face F; memset(&F, 0, sizeof F); F.world = have ? &w : 0; F.sel = -1; F.hours = 3; F.cls_mask = 0x1f;
    F.now = nx_days(y, mo, d) * 1440 + h * 60 + mi;
    static const struct { const char *c; int cls; const char *g; } S[] = {
        { "N0ABC", NX_C_FTX, "FN31" }, { "N0DEF", NX_C_FTX, "JO22" }, { "N0GHI", NX_C_FTX, "PM95" }, { "N0JKL", NX_C_FTX, "QF56" },
        { "N0MNO", NX_C_FTX, "GG66" }, { "N0PQR", NX_C_WSPR, "DM79" }, { "N0STU", NX_C_WSPR, "KP20" }, { "N0VWX", NX_C_JS8, "EN52" } };
    static struct nx_dot D[16]; int k = 0;
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) { double la = 0, lo = 0; nx_grid_ll(S[i].g, 4, &la, &lo);
        strcpy(D[k].call, S[i].c); D[k].cls = (uint8_t)S[i].cls; D[k].lat = (int16_t)(la * 100); D[k].lon = (int16_t)(lo * 100); D[k].t = F.now - (int32_t)(i * 13); k++; }
    F.dot = D; F.ndot = k;
    struct nx_ham_in in; memset(&in, 0, sizeof in);
    in.utc_day = nx_days(y, mo, d); in.utc_sod = h * 3600 + mi * 60 + 7; in.loc_off = -360; in.loc_abbr = "CST"; in.loc_src = 1;
    in.own = nx_grid_ll("EM63NM", 6, &in.lat, &in.lon); in.gps = 0; in.call = "N0CALL"; in.grid = "EM63NM"; in.map = &F;
    struct gfx_surf G = { fb, 480, 252, 480 }; struct nx_surf N = { fb, 480, 252, 480 };
    nx_ham_draw(&G, &N, &in, 1);
    FILE *o = fopen(argv[2], "wb"); fwrite(fb, 2, sizeof fb / 2, o); fclose(o);
    return 0;
}
