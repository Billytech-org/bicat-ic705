/* host: ../../common/sstv_rx.h on a WAV (16-bit mono 8 kHz); writes the picture as PPM and compares it with the
 * generator's source picture (mksstv.py writes NAME.ppm next to NAME.wav: the picture as an ideal receiver shows it).
 *   sstvhost in.wav out.ppm [src.ppm] [--force MODE --at SECONDS] [--each PREFIX]
 *   (--force: manual start, no VIS needed; --each: every picture in the recording to PREFIX_NN_MODE.ppm)
 * Prints the mode, lines, the mean absolute error and the PSNR (dB) against the source scaled to the received size. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../common/sstv_rx.h"
static uint8_t img[SRX_WMAX * 616 * 3]; static int H = 0, W = 0, got = 0, ended = 0, pics = 0;
static struct sstv_rx R; static const char *each; static int t_start;
static void save(const char *path) { FILE *o = fopen(path, "wb"); if (!o) return; fprintf(o, "P6 %d %d 255\n", W, H); fwrite(img, 1, (size_t)W * H * 3, o); fclose(o); }
static void line(void *ctx, int y, const uint8_t *rgb, int w, int h)
{
    (void)ctx;
    if (y == -1) { if (pics++) { ended = 0; } H = h; W = w; got = 0; memset(img, 0, sizeof img); t_start = (int)R.n;
                   printf("start: %s (%d x %d), offset %.0f Hz, at %.2f s\n", SSTV_MODES[R.mode].name, w, h, R.off, R.n / 8000.0); return; }
    if (y == -2) { ended = 1; printf("end: %d syncs found of %d, period %.3f ms (nominal %.3f), %d lines, %.1f s\n", R.sync_n, R.nsync, R.T / 8.f, R.Tn / 8.f, got, (R.n - t_start) / 8000.0);
                   if (each) { char p[512], m[32]; int k = 0; for (const char *q = SSTV_MODES[R.mode].name; *q && k < 31; q++) m[k++] = *q == ' ' ? '_' : *q; m[k] = 0;
                               snprintf(p, sizeof p, "%s_%02d_%s.ppm", each, pics, m); save(p); } return; }
    memcpy(img + (size_t)y * w * 3, rgb, (size_t)w * 3); got++;
}
int main(int argc, char **argv)
{
    int force = -1; double at = 0; const char *src = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--force") && i + 1 < argc) force = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) at = atof(argv[++i]);
        else if (!strcmp(argv[i], "--each") && i + 1 < argc) each = argv[++i];
        else src = argv[i];
    }
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 44, SEEK_SET);
    int16_t *x = malloc((size_t)n); size_t ns = fread(x, 2, (size_t)(n - 44) / 2, f); fclose(f);
    sstv_rx_init(&R, line, 0);
    size_t fat = (size_t)(at * 8000);
    for (size_t i = 0; i < ns; i += 256) {
        if (force >= 0 && i >= fat) { sstv_rx_start(&R, force); force = -1; }
        sstv_rx_feed(&R, x + i, (int)(ns - i < 256 ? ns - i : 256));
    }
    printf("lines %d, ended %d\n", got, ended);
    if (!H) return 1;
    save(argv[2]);
    if (src) {                                        /* errors against the source, scaled to W x H (nearest) */
        FILE *s = fopen(src, "rb"); int w, h, mx; if (!s || fscanf(s, "P6 %d %d %d", &w, &h, &mx) != 3) return 1; fgetc(s);
        uint8_t *sp = malloc((size_t)w * h * 3); if (fread(sp, 1, (size_t)w * h * 3, s) != (size_t)w * h * 3) return 1; fclose(s);
        double e = 0, e2 = 0; long c = 0; int m = W / 80;            /* skip the outer 1/80 at both sides       */
        for (int y = 0; y < H; y++) for (int xx = m; xx < W - m; xx++) for (int ch = 0; ch < 3; ch++) {
            int sy = y * h / H, sx = xx * w / W;
            int d = (int)img[((size_t)y * W + xx) * 3 + ch] - (int)sp[((size_t)sy * w + sx) * 3 + ch];
            e += abs(d); e2 += (double)d * d; c++;
        }
        printf("mean abs error %.1f / 255, PSNR %.2f dB\n", e / c, 10 * log10(255.0 * 255.0 / (e2 / c + 1e-9)));
    }
    return 0;
}
