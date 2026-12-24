/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * The golden run: apps/common/dtmf.h (the app's detector, unchanged) over a 16-bit mono 8 kHz WAV; prints each key
 * with its time.   dtmf_wav FILE.wav  -> "12.345 *" lines, then "keys: ..." */
#include <stdio.h>
#include <string.h>
#include "../../common/dtmf.h"
int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    unsigned char h[44]; if (fread(h, 1, 44, f) != 44 || memcmp(h + 8, "WAVE", 4)) return 1;
    struct dt_det d; dt_init(&d); int16_t b[256]; size_t n; long t = 0; char all[256]; int na = 0;
    while ((n = fread(b, 2, 256, f)) > 0) {
        char o[8]; int m = dt_feed(&d, b, (int)n, o, 8); t += (long)n;
        for (int i = 0; i < m; i++) { printf("%7.3f %c\n", t / 8000.0, o[i]); if (na < 255) all[na++] = o[i]; }
    }
    all[na] = 0; printf("keys: %s\n", all); fclose(f); return 0;
}
