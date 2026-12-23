/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of ../../common/navtex_rx.h: a WAV (8 kHz s16 mono) in blocks of 256, the character stream to stdout.
 *   nvxhost in.wav [rev] [-v]      -v: lock / state / AFC trace on stderr */
#include <stdio.h>
#include <stdlib.h>
#include <stdio.h>
#define NVX_TRACE(...) fprintf(stderr, __VA_ARGS__)
#include "../../common/navtex_rx.h"
static void out(void *c, char ch) { (void)c; putchar(ch); }
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "nvxhost in.wav [rev] [-v]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 44, SEEK_SET);
    int16_t *x = malloc(n); size_t ns = fread(x, 2, (n - 44) / 2, f); fclose(f);
    int rev = argc > 2 ? atoi(argv[2]) : 0, v = argc > 3;
    static struct nvx_rx R; nvx_init(&R, rev, out, 0);
    int st = -1;
    for (size_t i = 0; i < ns; i += 256) {
        nvx_feed(&R, x + i, ns - i < 256 ? (int)(ns - i) : 256);
        if (v && R.state != st) { st = R.state; fprintf(stderr, "[t=%.2f s state %d al %d afc %.1f q %.2f]\n", i / 8000.0, st, R.al, R.afc, R.q); }
    }
    if (v) fprintf(stderr, "chars %u errs %u locks %u afc %.1f\n", R.chars, R.errs, R.locks, R.afc);
    return 0;
}
