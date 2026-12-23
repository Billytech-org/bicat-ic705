/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/rtty.h's AFC: it must not wander on noise, and it must still pull in an off-tune signal.
 *
 * Found 2026-12-10 on the emulator: between overs the RTTY receiver's frequency walked from 1000 to 1033 and 1052 Hz on
 * noise alone (the AFC ran on every sample, signal or not, within +-0.4 x shift), and B-BIT 2 transmits on the
 * receive frequency, so its CQs and replies went out up to 68 Hz from where the operator had tuned.
 *   1. noise only, 120 s, AFC on: the frequency stays within 5 Hz of the tuned one (median of 8 seeds) and never
 *      more than 15 Hz off;
 *   2. noise, then our transmitter tuned 0 / +-20 / +-40 Hz off at +10 dB and at +3 dB: at most 5 % character errors
 *      (the AFC still pulls the signal in), and back on noise the frequency returns towards the tuned one.
 *   gcc -O2 -Wall -Wno-unused-function -o t_rttyafc t_rttyafc.c -lm && ./t_rttyafc      (exit 1 on a failure) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../common/rtty.h"

static const char *TEXT = "CQ CQ DE N0CALL N0CALL PSE K\nTHE QUICK BROWN FOX 0123456789\n";
static char got[1024]; static int gn;
static void put(void *c, int ch) { (void)c; if (gn < 1023) got[gn++] = (char)ch; got[gn] = 0; }
static uint32_t rs;
static double gauss(void) { double a = 0; for (int i = 0; i < 12; i++) { rs = rs * 1664525u + 1013904223u; a += (rs >> 8) / 16777216.0; } return a - 6; }
static int lev(const char *a, const char *b)            /* errors of a in the best-matching part of b */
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
static void norm(const char *s, char *o) { int n = 0, sp = 1; for (; *s; s++) { char c = *s; if (c == '\r') continue; if (c == '\n' || c == ' ') { if (!sp) o[n++] = ' '; sp = 1; continue; } o[n++] = c; sp = 0; } while (n && o[n - 1] == ' ') n--; o[n] = 0; }
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int16_t buf[8000 * 200];

int main(int argc, char **argv)
{
    int verbose = argc > 1;
    const double sigma = 1000;
    /* 1. noise only */
    double dev[8], worst = 0;
    for (int s = 0; s < 8; s++) {
        rs = 1000u + (unsigned)s * 77u; static struct rtty_rx R; rtty_rx_init(&R, 45, 170, 1000);
        double mx = 0;
        for (int blk = 0; blk < 120 * 8000 / 256; blk++) {
            int16_t x[256]; for (int i = 0; i < 256; i++) x[i] = (int16_t)(sigma * gauss());
            rtty_rx_feed(&R, x, 256, put, 0);
            double d = fabs(R.hz - 1000.0); if (d > mx) mx = d;
        }
        dev[s] = fabs(R.hz - 1000.0); if (mx > worst) worst = mx;
        if (verbose) printf("noise seed %d: end %+.1f Hz, max %.1f Hz\n", s, R.hz - 1000.0, mx);
    }
    for (int i = 0; i < 8; i++) for (int j = i + 1; j < 8; j++) if (dev[j] < dev[i]) { double t = dev[i]; dev[i] = dev[j]; dev[j] = t; }
    CHECK((dev[3] + dev[4]) / 2 < 5.0, "noise: median end offset %.1f Hz (limit 5)", (dev[3] + dev[4]) / 2);
    CHECK(worst < 15.0, "noise: the frequency went %.1f Hz off (limit 15)", worst);
    /* 1b. a steady signal next door (a carrier 240 Hz below, +10 dB) is not ours: the AFC stays (emulator 2026-12-10:
     *     after FREE moved B-BIT 2 between PSK31 signals, its RTTY transmission went out 68 Hz off, at the AFC's limit) */
    for (int s = 0; s < 2; s++) {
        double fo = s ? 1240.0 : 760.0;
        rs = 333u + (unsigned)s; static struct rtty_rx R; rtty_rx_init(&R, 45, 170, 1000);
        double mx = 0, g = sqrt(sigma * sigma * 2500.0 / 4000.0 * 10.0 * 2.0); long t = 0;
        for (int blk = 0; blk < 60 * 8000 / 256; blk++) {
            int16_t x[256]; for (int i = 0; i < 256; i++, t++) x[i] = (int16_t)(sigma * gauss() + g * sin(2 * M_PI * fo * t / 8000.0));
            rtty_rx_feed(&R, x, 256, put, 0);
            double d = fabs(R.hz - 1000.0); if (d > mx) mx = d;
        }
        if (verbose) printf("carrier at %.0f Hz: AFC max %.1f Hz off\n", fo, mx);
        CHECK(mx < 10.0, "a carrier at %.0f Hz pulled the AFC %.1f Hz", fo, mx);
    }
    /* 2. noise 20 s, then the signal off tune, then noise 30 s */
    static const int OFF[] = { 0, 20, -20, 40, -40 }; static const double SNR[] = { 10, 3 };
    for (unsigned si = 0; si < 2; si++) for (unsigned oi = 0; oi < 5; oi++) {
        static struct rtty_tx T; rtty_tx_init(&T, 45, 170, (float)(1000 + OFF[oi]), 0);
        for (const char *p = TEXT; *p; p++) rtty_tx_put(&T, *p);
        rtty_tx_finish(&T);
        static int16_t tx[8000 * 60]; int n = 0, k;
        while ((k = rtty_tx_audio(&T, tx + n, 4096)) > 0 && n < (int)(sizeof tx / 2) - 4096) n += k;
        double ps = 0; for (int i = 0; i < n; i++) ps += (double)tx[i] * tx[i]; ps /= n;
        double g = sqrt(sigma * sigma * 2500.0 / 4000.0 * pow(10, SNR[si] / 10) / ps);
        rs = 4711u + oi * 31u + si * 7u; int N = 20 * 8000 + n + 30 * 8000;
        for (int i = 0; i < N; i++) { double v = sigma * gauss(); int j = i - 20 * 8000; if (j >= 0 && j < n) v += g * tx[j];
                                      buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }
        static struct rtty_rx R; rtty_rx_init(&R, 45, 170, 1000); gn = 0; got[0] = 0;
        double at_end = 0;
        for (int i = 0; i < N; i += 256) { rtty_rx_feed(&R, buf + i, N - i < 256 ? N - i : 256, put, 0); if (i < 20 * 8000 + n) at_end = R.hz - 1000.0; }
        char a[256], b[1024]; norm(TEXT, a); norm(got, b);
        double cer = 100.0 * lev(a, b) / (double)strlen(a);
        if (verbose) printf("signal %+d Hz %+.0f dB: CER %.1f %%, AFC at the end of the signal %+.1f, 30 s later %+.1f  '%s'\n", OFF[oi], SNR[si], cer, at_end, R.hz - 1000.0, b);
        CHECK(cer <= 5.0, "signal %+d Hz %+.0f dB: %.1f %% character errors", OFF[oi], SNR[si], cer);
        CHECK(fabs(at_end - OFF[oi]) < 6.0, "signal %+d Hz %+.0f dB: AFC at %+.1f Hz at the end of the signal", OFF[oi], SNR[si], at_end);
    }
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
