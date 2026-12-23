/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: as apps/common/q65_rx.h; Box-Muller (Knuth TAOCP vol. 2, 3.4.1) for the noise.
 * Host Monte Carlo: random standard messages as phase-continuous 65-FSK (WSJT-X User Guide: tone k at
 * f0 + k 2^sub baud; DT 0 = 0.5 s / 1 s into the period), white noise (sigma 600) at SNR in 2500 Hz, random f0 within
 * +-25 Hz of the marker and DT -0.3..+0.8 s; the receiver set up as the app does. Prints decodes / trials per SNR,
 * and false decodes (wrong message) - with SNR -99 it runs noise only. Q65MC_CARRIER=Hz adds a carrier (Q65MC_CDB dB in 2500 Hz, default +10).
 *   q65mc period sub deep snr_from snr_to step trials [seed] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "../../common/q65_rx.h"

static struct q65_bp W; static struct q65_rx R; static struct ftx_hashtab HT; static uint8_t heap[77824];
static uint64_t rs = 88172645463325252ull;
static double ur(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (double)(rs >> 11) / 9007199254740992.0; }
static double gr(void) { double u = ur() + 1e-300, v = ur(); return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v); }
static void rcall(char *c)
{
    const char *L = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    int n = 0; c[n++] = L[(int)(ur() * 26)]; if (ur() < 0.5) c[n++] = L[(int)(ur() * 26)];
    c[n++] = (char)('0' + (int)(ur() * 10)); int s = 1 + (int)(ur() * 3); while (s--) c[n++] = L[(int)(ur() * 26)]; c[n] = 0;
}
int main(int argc, char **argv)
{
    if (argc < 8) { fprintf(stderr, "usage\n"); return 2; }
    int period = atoi(argv[1]), sub = atoi(argv[2]), deep = atoi(argv[3]), trials = atoi(argv[7]);
    double s0 = atof(argv[4]), s1 = atof(argv[5]), st = atof(argv[6]);
    if (argc > 8) rs ^= (uint64_t)atoll(argv[8]) * 0x9E3779B97F4A7C15ull;
    int pidx = period == 15 ? 0 : period == 30 ? 1 : 2;
    q65_init(); ftx_hash_clear(&HT);
    if (q65_rx_setup(&R, pidx, sub, !deep, 1000.f, heap, sizeof heap)) return 1;
    int sps = 1200 << pidx, ns = period * 8000; double baud = 8000.0 / sps, sp = baud * (1 << sub), t0 = pidx == 2 ? 1.0 : 0.5;
    int16_t *a = malloc(ns * 2); double *x = malloc(ns * sizeof(double));
    long falses = 0; double tmax = 0;
    for (double snr = s0; snr <= s1 + 1e-9; snr += st) {
        int ok = 0;
        for (int tr = 0; tr < trials; tr++) {
            char m[48], c1[12], c2[12]; rcall(c1); rcall(c2);
            const char *G = "ABCDEFGHIJKLMNOPQR";
            snprintf(m, sizeof m, "%s %s %c%c%d%d", c1, c2, G[(int)(ur() * 18)], G[(int)(ur() * 18)], (int)(ur() * 10), (int)(ur() * 10));
            uint8_t a77[10], t[85]; if (ftx_pack(m, a77, FTX_RULES_ANY)) { tr--; continue; }
            q65_tones(a77, t);
            double f0 = 1000.0 + (ur() * 50.0 - 25.0), dt = -0.3 + ur() * 1.1, amp = 600.0 * sqrt(2.0 * 0.625 * pow(10.0, snr / 10.0));
            if (snr < -90) amp = 0;
            int start = (int)((t0 + dt) * 8000.0); double ph = ur() * 2 * M_PI;
            for (int i = 0; i < ns; i++) x[i] = 600.0 * gr();
            if (getenv("Q65MC_CARRIER")) {                       /* + a steady carrier, +10 dB in 2500 Hz          */
                double fc = atof(getenv("Q65MC_CARRIER")), ca = 600.0 * sqrt(2.0 * 0.625 * pow(10.0, (getenv("Q65MC_CDB") ? atof(getenv("Q65MC_CDB")) : 10.0) / 10.0));
                for (int i = 0; i < ns; i++) x[i] += ca * sin(2 * M_PI * fc * i / 8000.0);
            }
            for (int i = 0; i < 85 * sps; i++) {
                int k = start + i; double f = f0 + t[i / sps] * sp; ph += 2 * M_PI * f / 8000.0;
                double env = 1.0; if (i < 20) env = i / 20.0; if (i > 85 * sps - 20) env = (85 * sps - i) / 20.0;
                if (k >= 0 && k < ns) x[k] += amp * env * sin(ph);
            }
            for (int i = 0; i < ns; i++) { double v = x[i]; a[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v)); }
            q65_rx_reset(&R);
            for (int i = 0; i < ns; i += 256) q65_rx_feed(&R, a + i, ns - i < 256 ? ns - i : 256);
            struct q65_dec D[8];
            clock_t c0 = clock();
            int n = q65_decode(&R, &W, D, 8, &HT, 0);
            double ms = (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC; if (ms > tmax) tmax = ms;
            for (int i = 0; i < n; i++) { if (!strcmp(D[i].msg, m)) ok++; else { falses++; printf("FALSE \"%s\" (sent \"%s\") snr %.1f\n", D[i].msg, m, D[i].snr); } }
        }
        printf("%dA%d %s snr %6.1f  %3d / %d\n", period, sub, deep ? "DEEP" : "WIDE", snr, ok, trials);
        fflush(stdout);
    }
    printf("false decodes %ld, max decode %.0f ms\n", falses, tmax);
    return 0;
}
