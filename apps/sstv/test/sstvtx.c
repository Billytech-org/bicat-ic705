/* host: ../../common/sstv_tx.h (the app's transmit code) -> 8 kHz audio [+ noise] -> ../../common/sstv_rx.h; compare.
 *   sstvtx MODE_INDEX [--snr DB] [--wav OUT.wav] [--ppm RX.ppm] [--src SRC.ppm] [--classic] [--raw OUT.raw]
 * Source: the test picture (colour bars, ramp, red / blue, grid) at the mode's own size, as the app gives card
 * pictures; --classic: the 320 x 256 source of SSTV 0.4 (the built-in test images). --raw: the bare TX samples (no
 * pre / post silence, no noise) for the bit-compatibility check (compat.sh). Prints PSNR against the source. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../common/sstv_tx.h"
static uint8_t *pic, rx[SRX_WMAX * 616 * 3]; static int SW, SH, H, W;
static int16_t *out; static long n, cap = 8000L * 420; static double ph, carry;
static void tone(double hz, double ms) { double ns = ms * 8.0 + carry; long k = (long)ns; carry = ns - k; for (long i = 0; i < k && n < cap; i++) { out[n++] = (int16_t)(sin(ph) * 16000); ph += 2 * M_PI * hz / 8000; } }
static const uint8_t *line(int y) { return pic + (size_t)(y < 0 ? 0 : y > SH - 1 ? SH - 1 : y) * SW * 3; }
static void rxl(void *c, int y, const uint8_t *rgb, int w, int h) { (void)c; if (y >= 0) { memcpy(rx + (size_t)y * w * 3, rgb, (size_t)w * 3); H = h; W = w; } }
static double gauss(void) { double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }
int main(int argc, char **argv)
{
    int m = atoi(argv[1]); double snr = 1e9; const char *wav = 0, *ppm = 0, *srcp = 0, *raw = 0; int classic = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--snr")) snr = atof(argv[++i]); else if (!strcmp(argv[i], "--wav")) wav = argv[++i];
        else if (!strcmp(argv[i], "--ppm")) ppm = argv[++i]; else if (!strcmp(argv[i], "--src")) srcp = argv[++i];
        else if (!strcmp(argv[i], "--raw")) raw = argv[++i]; else if (!strcmp(argv[i], "--classic")) classic = 1;
    }
    SW = classic ? STX_W : sstv_out_w(m); SH = classic ? STX_H : sstv_out_h(m);
    pic = malloc((size_t)SW * SH * 3);
    static const uint8_t bars[8][3] = { {255,255,255},{255,255,0},{0,255,255},{0,255,0},{255,0,255},{255,0,0},{0,0,255},{0,0,0} };
    for (int y = 0; y < SH; y++) for (int x = 0; x < SW; x++) {
        uint8_t *p = pic + ((size_t)y * SW + x) * 3;
        if (y < SH / 2) memcpy(p, bars[x * 8 / SW], 3); else if (y < SH * 3 / 4) p[0] = p[1] = p[2] = (uint8_t)(x * 255 / (SW - 1));
        else { p[0] = x < SW / 2 ? 220 : 30; p[1] = 30; p[2] = x < SW / 2 ? 30 : 220; }
    }
    out = malloc(cap * 2);
    if (!raw) tone(0, 500);
    struct sstv_tx_cb cb = { tone, line, 0, SW, SH }; sstv_tx_send(m, &cb);
    if (raw) { FILE *f = fopen(raw, "wb"); fwrite(out, 2, (size_t)n, f); fclose(f); printf("%s %ld samples\n", SSTV_MODES[m].name, n); return 0; }
    tone(0, 1000);
    if (snr < 1e8) {                                  /* SNR in 3 kHz: signal power (16000/32768)^2 / 2           */
        double p = 0.5 * (16000.0 / 32768) * (16000.0 / 32768), sd = sqrt(p / pow(10, snr / 10) * 4000.0 / 3000.0) * 32768; srand(1);
        for (long i = 0; i < n; i++) { double v = out[i] + sd * gauss(); out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
    }
    if (wav) { FILE *f = fopen(wav, "wb"); uint32_t b = (uint32_t)n * 2; uint8_t h[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data....";
               uint32_t r = 36 + b; memcpy(h + 4, &r, 4); memcpy(h + 40, &b, 4); fwrite(h, 1, 44, f); fwrite(out, 2, (size_t)n, f); fclose(f); }
    if (srcp) { FILE *f = fopen(srcp, "wb"); fprintf(f, "P6 %d %d 255\n", SW, SH); fwrite(pic, 1, (size_t)SW * SH * 3, f); fclose(f); }
    static struct sstv_rx R; sstv_rx_init(&R, rxl, 0); sstv_rx_feed(&R, out, (int)n);
    double e2 = 0, e1 = 0; long c = 0; int mg = W / 80, bw = SSTV_MODES[m].kind == SRX_BW;   /* B/W: against the luminance */
    for (int y = 0; y < H; y++) for (int x = mg; x < W - mg; x++) for (int k = 0; k < 3; k++) {
        const uint8_t *s = pic + ((size_t)(y * SH / H) * SW + x * SW / W) * 3;
        int ref = bw ? (77 * s[0] + 150 * s[1] + 29 * s[2]) >> 8 : s[k];
        int d = rx[((size_t)y * W + x) * 3 + k] - ref; e2 += (double)d * d; e1 += abs(d); c++; }
    printf("%-14s TX %6.1f s (table %6.1f s): received %-14s %3d x %3d, MAE %5.1f, PSNR %5.2f dB\n", SSTV_MODES[m].name, n / 8000.0, sstv_tx_seconds(m),
           H ? SSTV_MODES[R.mode].name : "-", W, H, c ? e1 / c : 0.0, c ? 10 * log10(255.0 * 255 / (e2 / c + 1e-9)) : 0.0);
    if (ppm && H) { FILE *f = fopen(ppm, "wb"); fprintf(f, "P6 %d %d 255\n", W, H); fwrite(rx, 1, (size_t)W * H * 3, f); fclose(f); }
    return H ? 0 : 1;
}
