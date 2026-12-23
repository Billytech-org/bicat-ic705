/* rxwav: decode a WAV (8 kHz mono 16-bit, or 48 kHz stereo: channel L, decimated) with BEAST's demodulator; prints
 * every frame as TNC2 text.   gcc -O2 -o rxwav rxwav.c -lm && ./rxwav rec.wav */
#include <stdio.h>
#include <string.h>
#include <math.h>
#define BM_NSLICE 9
#include "../afsk1200.h"
#include "../aprs_parse.h"
static void on(void *u, const uint8_t *f, int n, int s, int fx)
{
    (void)u; (void)s; (void)fx; struct aprs_pkt k; if (!aprs_parse(f, n, &k)) return;
    printf("%s>%s", k.src.c, k.dst.c); for (int i = 0; i < k.nvia; i++) printf(",%s%s", k.via[i].c, k.via[i].h ? "*" : "");
    printf(":%.*s\n", k.infolen, (const char *)k.info);
}
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    unsigned char h[44]; if (fread(h, 1, 44, f) != 44) return 2;
    int ch = h[22], fs = h[24] | h[25] << 8 | h[26] << 16, dec = fs / 8000; if (dec < 1) dec = 1;
    static struct bm_modem m; bm_init(&m, 8000, on, 0);
    short s[2]; float acc = 0; int k = 0;
    while (fread(s, 2, (size_t)ch, f) == (size_t)ch) { acc += s[0]; if (++k == dec) { bm_sample(&m, acc / dec / 32768.0f); acc = 0; k = 0; } }
    fclose(f); return 0;
}
