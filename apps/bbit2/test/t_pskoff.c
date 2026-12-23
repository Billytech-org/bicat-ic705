/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/psk.h off tune: our transmitter at 1500 Hz + offset -> white noise at an SNR (power in
 * 2500 Hz, as the golden README) -> our receiver tuned to 1500 Hz with AFC. Sweeps offset -10..+10 Hz (1 Hz steps) x
 * SNR -10..+20 dB (2 dB steps) for BPSK31 / 63 / 125 and QPSK31 / 63 / 125 and prints the character error rate.
 *
 * Found 2026-12-09 (docs/rewrite/LESSONS.md): QPSK31 7 Hz off tune decoded nothing at +2 dB and above. The receiver's
 * fine AFC works on d^M (M = 4 for QPSK), which cannot tell a carrier error from one a whole baud / M away (QPSK31:
 * 7.81 Hz); on a strong signal it started at once and pulled to that false point, and the coarse search was not
 * allowed to move a "locked" receiver by less than 0.35 baud (QPSK's false point is 0.25 baud). The same false lock
 * hit QPSK63 / 125 on tune after the receiver had wandered on noise. The preamble's phase reversals added a third
 * trap: their M-th power side line nearest our frequency is as strong as the carrier's line (psk__search).
 *
 * Must pass, from each mode's threshold SNR up (where it decodes on tune too): no case over MAXCASE (20 %: a lost
 * decode, the bug, is 100 %) and the mean over the 21 offsets at most MAXMEAN (2 %) at every SNR. Before the fix
 * QPSK31 failed 128 cases (100 % at 7-9 Hz from -4 dB up), QPSK63 / 125 had 100 % cases on tune.
 *
 *   gcc -O2 -Wall -Wno-unused-function -o t_pskoff t_pskoff.c -lm && ./t_pskoff     (exit 1 on a failure)
 *   ./t_pskoff -v          print the whole table;   ./t_pskoff QPSK31 7 10   one case, with the decoded text */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../common/psk.h"

static const char *TEXT = "CQ CQ de N0CALL pse k\nThe quick brown fox 0123456789 /?.\n";
static char got[1024]; static int gn;
static void put(void *c, int ch) { (void)c; if (gn < 1023) got[gn++] = (char)ch; got[gn] = 0; }
static uint32_t rs;
static double gauss(void) { double a = 0; for (int i = 0; i < 12; i++) { rs = rs * 1664525u + 1013904223u; a += (rs >> 8) / 16777216.0; } return a - 6; }
/* character errors of the sent text a in the received b: edit distance against the best-matching part of b (a
 * character or two of noise printed before the signal or after it is the squelch's matter, not decoding) */
static int lev(const char *a, const char *b)
{
    int la = (int)strlen(a), lb = (int)strlen(b); static int d[2][1024];
    for (int j = 0; j <= lb; j++) d[0][j] = 0;
    for (int i = 1; i <= la; i++) {
        int *p = d[(i - 1) & 1], *c = d[i & 1]; c[0] = i;
        for (int j = 1; j <= lb; j++) { int x = p[j - 1] + (a[i - 1] != b[j - 1]); if (p[j] + 1 < x) x = p[j] + 1; if (c[j - 1] + 1 < x) x = c[j - 1] + 1; c[j] = x; }
    }
    int best = la; for (int j = 0; j <= lb; j++) if (d[la & 1][j] < best) best = d[la & 1][j];
    return best;
}
static void norm(const char *s, char *o)                    /* CR dropped, blanks / newlines folded (as loop.py) */
{
    int n = 0, sp = 1;
    for (; *s; s++) { char c = *s; if (c == '\r') continue; if (c == '\n' || c == ' ' || c < ' ' || c > '~') { if (!sp) o[n++] = ' '; sp = 1; continue; } o[n++] = c; sp = 0; }
    while (n && o[n - 1] == ' ') n--;
    o[n] = 0;
}
#define SEED(o, snr) (4711u + (unsigned)((o) + 10) * 97u + (unsigned)((snr) + 10) * 13u)
static int16_t tx[8000 * 40], rx[8000 * 48];

/* character error rate (%) of one case */
static double run(int baud, int q, double off, double snr, unsigned seed, int show)
{
    static struct psk_tx T; psk_tx_init(&T, baud, q, (float)(1500 + off));
    for (const char *p = TEXT; *p; p++) psk_tx_put(&T, *p);
    psk_tx_finish(&T);
    int n = 0, k; while ((k = psk_tx_audio(&T, tx + n, 4096)) > 0 && n < (int)(sizeof tx / 2) - 4096) n += k;
    double ps = 0; for (int i = 0; i < n; i++) ps += (double)tx[i] * tx[i]; ps /= n;
    double sigma = 1000, g = sqrt(sigma * sigma * 2500.0 / 4000.0 * pow(10, snr / 10) / ps);
    rs = seed; int N = 8000 + n + 12000;
    for (int i = 0; i < N; i++) {
        double v = sigma * gauss(); if (i >= 8000 && i < 8000 + n) v += g * tx[i - 8000];
        rx[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
    }
    static struct psk_rx R; psk_rx_init(&R, baud, q, 1500); gn = 0; got[0] = 0;
    for (int i = 0; i < N; i += 256) psk_rx_feed(&R, rx + i, N - i < 256 ? N - i : 256, put, 0);
    char a[256], b[1024]; norm(TEXT, a); norm(got, b);
    if (show) printf("%s%d off %+g Hz snr %+g dB: AFC %.2f Hz, got '%s'\n", q ? "QPSK" : "BPSK", baud, off, snr, R.hz - 1500, b);
    return 100.0 * lev(a, b) / (double)strlen(a);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int baud, q, thr; } M[] = {   /* thr: SNR (dB) from which every offset must decode */
        { "BPSK31", 31, 0, -8 }, { "BPSK63", 63, 0, -4 }, { "BPSK125", 125, 0, -2 },
        { "QPSK31", 31, 1, -4 }, { "QPSK63", 63, 1, -4 }, { "QPSK125", 125, 1, -2 },
    };
    const double MAXCASE = 20.0, MAXMEAN = 2.0;
    if (argc == 4) {
        for (unsigned i = 0; i < sizeof M / sizeof *M; i++) if (!strcmp(argv[1], M[i].name)) {
            int o = atoi(argv[2]), snr = atoi(argv[3]);
            double c = run(M[i].baud, M[i].q, o, snr, SEED(o, snr), 1); printf("CER %.1f %%\n", c); return 0; }
        return 2;
    }
    int verbose = argc > 1 && !strcmp(argv[1], "-v"), fails = 0, cases = 0;
    for (unsigned m = 0; m < sizeof M / sizeof *M; m++) {
        int bad = 0, below = 0;
        if (verbose) { printf("%-8s", M[m].name); for (int o = -10; o <= 10; o++) printf(" %+4d", o); printf("   mean  (CER %%, offset Hz)\n"); }
        for (int snr = 20; snr >= -10; snr -= 2) {
            double sum = 0;
            if (verbose) printf("%+3d dB  ", snr);
            for (int o = -10; o <= 10; o++) {
                double c = run(M[m].baud, M[m].q, o, snr, SEED(o, snr), 0); sum += c;
                if (verbose) printf(" %4.0f", c);
                if (snr >= M[m].thr) { cases++; if (c > MAXCASE) { bad++; if (!verbose) printf("FAIL %s off %+d Hz snr %+d dB: CER %.1f %%\n", M[m].name, o, snr, c); } }
                else if (c > MAXCASE) below++;
            }
            if (verbose) printf("  %5.1f\n", sum / 21);
            if (snr >= M[m].thr && sum / 21 > MAXMEAN) { bad++; if (!verbose) printf("FAIL %s snr %+d dB: mean CER %.1f %%\n", M[m].name, snr, sum / 21); }
        }
        fails += bad;
        printf("%-8s from %+d dB: %s (%d failures); below it %d cases over %.0f %%\n", M[m].name, M[m].thr, bad ? "FAIL" : "ok", bad, below, MAXCASE);
    }
    printf("%s: %d cases (offset -10..+10 Hz x SNR threshold..+20 dB), %d failures\n", fails ? "FAIL" : "PASS", cases, fails);
    return fails != 0;
}
