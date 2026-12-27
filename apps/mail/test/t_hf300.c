/* t_hf300 - HF packet (300 Bd AFSK, 1600 / 1800 Hz) receive test of BillyBEAST's demodulator (afsk1200.h
 * bm_cfg_hf300, also used by MAIL with hf=1) in white noise, with tuning offsets:
 *   t_hf300 [RATE] [N]       decode rate per SNR (dB in 2500 Hz, the WSJT reference) and offset (Hz), JSON lines
 *   t_hf300 eb [RATE] [N]    the same against Eb/N0
 * Frames: APRS position reports with random calls / positions / comments (40-80 B info), each on its own, a random
 * pause before it; signal = our modulator (aprs_tx.h tx_set_hf(1)) at a fixed level, Gaussian noise added; the SNR is
 * the signal power while keyed over the noise power in 2500 Hz.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#define BM_NSLICE 9
#include "../../beast/afsk1200.h"
#include "../../beast/aprs_parse.h"
#include "../../beast/aprs_tx.h"

static float *buf; static int nb, cap; static uint64_t rs = 0x9e3779b97f4a7c15ull;
static double ur(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (double)(rs >> 11) / 9007199254740992.0; }
static double gs(void) { double u = ur() + 1e-12, v = ur(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }
static void out(void *u, int16_t s) { (void)u; if (nb < cap) buf[nb++] = s; }
static char want[64]; static int got, bad;
static void on(void *u, const uint8_t *f, int n, int s, int fx)
{
    (void)u; struct aprs_pkt k;
    if (!aprs_parse(f, n, &k)) return;
    if (!strncmp(k.src.c, want, strlen(want))) got = 1; else { bad++; if (getenv("WHY")) fprintf(stderr, "false: %s (want %s) slicer %d fixed %d len %d\n", k.src.c, want, s, fx, n); }
}
/* shift the whole signal by off Hz: analytic signal via a Hilbert FIR, then a complex mix (a mistuned USB dial) */
static void shift(float *x, int n, float fs, float off)
{
    if (off == 0) return;
    enum { H = 63 }; static float h[H]; for (int i = 0; i < H; i++) { int k = i - H / 2; h[i] = (k & 1) ? 2.0f / (float)(M_PI * k) * (0.54f - 0.46f * cosf(2 * (float)M_PI * i / (H - 1))) : 0; }
    float *y = malloc(sizeof(float) * n); double ph = 0, w = 2 * M_PI * off / fs;
    for (int i = 0; i < n; i++) {
        float q = 0; for (int k = 0; k < H; k++) { int j = i - k + H / 2; if (j >= 0 && j < n) q += h[k] * x[j]; }
        y[i] = (float)(x[i] * cos(ph) - q * sin(ph)); ph += w;
    }
    memcpy(x, y, sizeof(float) * n); free(y);
}
int main(int argc, char **argv)
{
    int eb = argc > 1 && !strcmp(argv[1], "eb"); if (eb) { argc--; argv++; }
    float fs = argc > 1 ? (float)atof(argv[1]) : 8000; int N = argc > 2 ? atoi(argv[2]) : 50;
    cap = (int)(fs * 6); buf = malloc(sizeof(float) * cap); int16_t *tmp = 0; (void)tmp;
    static const float OFF[] = { 0, 15, -15, 30, -30, 50, -50 };
    int rc = 0; long tot_ok = 0, tot_false = 0;
    for (unsigned o = 0; o < sizeof OFF / sizeof OFF[0]; o++) {
        printf("{\"rate\": %.0f, \"offset_hz\": %.0f, \"points\": [", fs, OFF[o]);
        for (float snr = eb ? 4 : -2; snr <= (eb ? 16 : 14) + 0.01f; snr += 2) {
            int ok = 0, fals = 0;
            for (int t = 0; t < N; t++) {
                tx_set_hf(1); struct tx_mod m; tx_mod_init(&m, fs, 10000); nb = 0;
                int pre = (int)(fs * (0.2 + 0.3 * ur())); for (int i = 0; i < pre; i++) out(0, 0);
                int s0 = nb;
                char info[120], call[10], cmt[60]; int cl = 10 + (int)(ur() * 40);
                for (int i = 0; i < cl; i++) cmt[i] = (char)('A' + (int)(ur() * 26)); cmt[cl] = 0;
                snprintf(call, sizeof call, "N0%c%c%c", 'A' + (int)(ur() * 26), 'A' + (int)(ur() * 26), 'A' + (int)(ur() * 26));
                int n = tx_pos_plain(info, (int32_t)(30000000 + ur() * 10000000), (int32_t)(-80000000 - ur() * 20000000), '/', '>', -1, -1, -9999, cmt, 0);
                uint8_t f[300]; n = tx_frame(f, sizeof f, call, "APZBST", "WIDE2-1", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0);
                int s1 = nb; for (int i = 0; i < (int)(fs * 0.3); i++) out(0, 0);
                double p = 0; for (int i = s0; i < s1; i++) p += (double)buf[i] * buf[i]; p /= (s1 - s0);
                shift(buf, nb, fs, OFF[o]);
                /* noise: snr in 2500 Hz -> sigma^2 = p / snr * (fs / 2) / 2500; Eb/N0: N0 = sigma^2 / (fs / 2) */
                double snr_lin = pow(10, snr / 10), s2 = eb ? p / 300.0 / snr_lin * (fs / 2) : p / snr_lin * (fs / 2) / 2500.0;
                double sg = sqrt(s2);
                struct bm_cfg c = bm_cfg_hf300(); static struct bm_modem dm; bm_init_cfg(&dm, fs, on, 0, &c);
                strcpy(want, call); got = 0; bad = 0;
                for (int i = 0; i < nb; i++) { double v = buf[i] + sg * gs(); bm_sample(&dm, (float)(v / 32768.0)); }
                ok += got; fals += bad;
            }
            printf("%s{\"snr\": %.0f, \"ok\": %d, \"n\": %d, \"false\": %d}", snr == (eb ? 4 : -2) ? "" : ", ", snr, ok, N, fals);
            fflush(stdout);
            tot_ok += ok; tot_false += fals;
        }
        printf("]}\n");
    }
    if (tot_false * 500 > tot_ok) rc = 1;                        /* wrong frames (Chase repairs gone wrong): < 1 in 500 */
    fprintf(stderr, "t_hf300: %ld decoded, %ld wrong (repairs)\n", tot_ok, tot_false);
    return rc;
}
