/* host preview: gcc -O2 host_test.c nixie_draw.c -o nx && ./nx THEME MODE out.raw   (MODE 0 = half 480x120, 1 = full) */
#include <stdio.h>
#include <stdlib.h>
#include "nixie_draw.h"
static uint16_t fb[480 * 256];
int main(int argc, char **argv)
{
    int th = argc > 1 ? atoi(argv[1]) : 0, full = argc > 2 ? atoi(argv[2]) : 0;
    nx_set_theme(&nx_themes[th % NX_NTHEME]);
    struct nx_surf s = { fb, 480, full ? 256 : 120, 480 };
    nx_clear(&s, nx_bg());
    if (!full) {
        static const int x0[6] = { 6, 74, 164, 232, 322, 390 }, d[6] = { 1, 2, 3, 4, 5, 6 };
        for (int i = 0; i < 6; i++) nx_tube(&s, x0[i], 2, d[i], 16);
        nx_colon(&s, 142, 2, 1, 16); nx_colon(&s, 300, 2, 1, 16);
    } else {
        static const int x0[4] = { 4, 113, 260, 369 }, d[4] = { 1, 4, 0, 7 };
        for (int i = 0; i < 4; i++) nx_tube(&s, x0[i], 30, d[i], 26);
        nx_colon(&s, 222, 30, 1, 26);
    }
    FILE *f = fopen(argc > 3 ? argv[3] : "nixie.raw", "wb"); fwrite(fb, 2, 480 * (full ? 256 : 120), f); fclose(f);
    return 0;
}
