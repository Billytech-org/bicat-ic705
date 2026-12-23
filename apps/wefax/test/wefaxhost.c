/* host: ../../common/wefax_rx.h on a WAV (8 kHz mono); writes the chart as PGM, compares with the source PGM.
 *   wefaxhost in.wav out.pgm [src.pgm] [ppm] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/wefax_rx.h"
static uint8_t img[3000][WEFAX_W]; static int H, started, ended;
static struct wefax_rx R;
static void line(void *c, int y, const uint8_t *g, int w) { (void)c; if (y == -1) { started = 1; printf("start: IOC %d\n", R.ioc); return; } if (y == -2) { ended = 1; return; } memcpy(img[y], g, w); H = y + 1; }
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 44, SEEK_SET);
    int16_t *x = malloc(n); size_t ns = fread(x, 2, (n - 44) / 2, f); fclose(f);
    wefax_rx_init(&R, line, 0); if (argc > 4) R.ppm = atoi(argv[4]);
    for (size_t i = 0; i < ns; i += 256) wefax_rx_feed(&R, x + i, ns - i < 256 ? (int)(ns - i) : 256);
    printf("started %d ended %d lines %d\n", started, ended, H);
    FILE *o = fopen(argv[2], "wb"); fprintf(o, "P5 %d %d 255\n", WEFAX_W, H); for (int y = 0; y < H; y++) fwrite(img[y], 1, WEFAX_W, o); fclose(o);
    if (argc > 3 && H) {
        FILE *s = fopen(argv[3], "rb"); int w, h, m; if (fscanf(s, "P5 %d %d %d", &w, &h, &m) != 3) return 1; fgetc(s);
        uint8_t *src = malloc(w * h); if (fread(src, 1, w * h, s) != (size_t)(w * h)) return 1; fclose(s);
        double e = 0; long c = 0; for (int y = 0; y < H && y < h; y++) for (int i = 8; i < w - 8; i++) { e += abs(img[y][i] - src[y * w + i]); c++; }
        printf("mean abs error %.1f / 255 over %d lines\n", e / c, H < h ? H : h);
    }
    return 0;
}
