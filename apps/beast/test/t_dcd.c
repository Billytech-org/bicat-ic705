/* DCD: fraction of time busy on noise only vs on APRS audio */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#define BM_NSLICE 9
#include "../afsk1200.h"
int main(int argc, char **argv)
{
    static struct bm_modem M; bm_init(&M, 8000, 0, 0); long busy = 0, n = 0;
    if (argc > 1) {                                                  /* a WAV (8 kHz mono, 16 bit): skip header */
        FILE *f = fopen(argv[1], "rb"); fseek(f, 44, SEEK_SET); short s;
        while (fread(&s, 2, 1, f) == 1) { bm_sample(&M, s / 32768.0f); busy += bm_dcd(&M); n++; }
    } else {
        srand(1); for (n = 0; n < 8000 * 60; n++) { float u = 0; for (int k = 0; k < 12; k++) u += rand() / (float)RAND_MAX; bm_sample(&M, (u - 6) * 0.1f); busy += bm_dcd(&M); }
    }
    printf("%s: busy %.1f %% of %.0f s\n", argc > 1 ? argv[1] : "white noise", 100.0 * busy / n, n / 8000.0);
    return 0;
}
