/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none of its own (test harness): ITU-R M.1677-1 timing for the test keyer (dash 3 dots, element
 * gap 1; letter / word gaps 3 / 7 dots, or 5 / 11 as B-BIT's keyer sends); Box-Muller Gaussian noise; edit distance.
 *
 * Host test of B-BIT 2's CW receiver (../../common/morse.h cw_rx, the code the app runs): the noise characters it
 * printed around calls (manual tour 2026-12-23, "N0ABC" at 22 WPM with a second station 80 Hz below).
 *   gcc -O2 -Wall -Wno-unused-function -o t_cwrx t_cwrx.c -lm && ./t_cwrx [-v]
 * The receiver starts at 20 WPM (B-BIT 2's default speed) tuned to the station, as after a tap on the waterfall.
 * Known limits the checks allow: a station far faster than the starting speed (35-40 WPM) can lose its first word
 * (the dot / dash split needs 6 marks); a station 80 Hz away that is on before ours can leak one letter through the
 * half-dot decision boxcar before ours starts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../common/morse.h"

static int fails, checks, verbose;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define MAXS (8000 * 90)
static float A[MAXS];
static int16_t S[MAXS];

/* ---------------------------------------------------------------- signals */
static const char *morse(int c)
{
    static const char *const L[26] = { ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.." };
    static const char *const D[10] = { "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----." };
    return c >= 'A' && c <= 'Z' ? L[c - 'A'] : c >= '0' && c <= '9' ? D[c - '0'] : "";
}
/* key the text at wpm from second t0 on a tone; letter / word gaps cg / wg dots; amplitude a; returns the end (s) */
static double key(const char *txt, double wpm, int cg, int wg, double t0, double hz, double a)
{
    double T = 1.2 / wpm, t = t0, ph = 0;
    for (const char *p = txt; *p; p++) {
        if (*p == ' ') { t += (wg - cg) * T; continue; }
        const char *m = morse(*p);
        for (int e = 0; m[e]; e++) {
            double d = (m[e] == '-' ? 3 : 1) * T; int i0 = (int)(t * 8000), n = (int)(d * 8000), r = 32;
            for (int i = 0; i < n && i0 + i < MAXS; i++) {
                int k = i < n - 1 - i ? i : n - 1 - i; double g = k >= r ? 1 : 0.5 - 0.5 * cos(M_PI * k / r);
                A[i0 + i] += (float)(a * g * sin(ph + 2 * M_PI * hz * (i0 + i) / 8000.0));
            }
            t += d + (m[e + 1] ? T : 0);
        }
        t += cg * T;
    }
    (void)ph;
    return t;
}
static uint32_t rs;
static double gauss(void)
{
    rs = rs * 1664525u + 1013904223u; double u = ((rs >> 8) + 0.5) / 16777216.0;
    rs = rs * 1664525u + 1013904223u; double v = ((rs >> 8) + 0.5) / 16777216.0;
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}
/* amplitude of a carrier SNR dB over noise sigma in 2500 Hz (tests/golden convention) */
static double amp(double snr, double sigma) { return sqrt(2 * sigma * sigma * 0.625 * pow(10, snr / 10)); }
static int start(uint32_t seed, double sigma, int n)
{
    rs = seed; for (int i = 0; i < n; i++) A[i] = (float)(sigma * gauss());
    return n;
}
static void finish(int n) { for (int i = 0; i < n; i++) { float v = A[i]; S[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); } }

/* ---------------------------------------------------------------- receiver */
static char out[4096]; static int on;
static void put(void *c, int ch) { (void)c; if (on < (int)sizeof out - 1) out[on++] = (char)ch; out[on] = 0; }
static struct cw_rx R;
static const char *rx(int n, float hz)
{
    on = 0; out[0] = 0;
    cw_rx_init(&R, hz, 20);
    for (int i = 0; i < n; i += 256) cw_rx_feed(&R, S + i, n - i < 256 ? n - i : 256, put, 0);
    cw_rx_flush(&R, put, 0);
    return out;
}
static void norm(const char *s, char *d)                   /* single spaces, none at the ends */
{
    int n = 0;
    for (; *s; s++) { if (*s == ' ') { if (n && d[n - 1] != ' ') d[n++] = ' '; } else d[n++] = *s; }
    while (n && d[n - 1] == ' ') n--;
    d[n] = 0;
}
static int lev(const char *a, const char *b)
{
    int la = (int)strlen(a), lb = (int)strlen(b), *p = malloc(sizeof(int) * (lb + 1)), *c = malloc(sizeof(int) * (lb + 1));
    for (int j = 0; j <= lb; j++) p[j] = j;
    for (int i = 1; i <= la; i++) {
        c[0] = i;
        for (int j = 1; j <= lb; j++) { int x = p[j] + 1, y = c[j - 1] + 1, z = p[j - 1] + (a[i - 1] != b[j - 1]); c[j] = x < y ? (x < z ? x : z) : (y < z ? y : z); }
        int *t = p; p = c; c = t;
    }
    int r = p[lb]; free(p); free(c); return r;
}
/* character errors (spaces count: "N0X YZ" for "N0XYZ" is one) of the decoded text against the truth */
static int errs(const char *got, const char *truth, const char *what)
{
    static char g[4096], t[4096]; norm(got, g); norm(truth, t);
    int e = lev(g, t);
    if (verbose || e) printf("  %-34s %2d errors  [%s]\n", what, e, g);
    return e;
}

/* ---------------------------------------------------------------- cases */
static const char *M1 = "CQ CQ DE N0ABC N0ABC K", *M2 = "N0XYZ DE N0LOC TNX FER CALL UR 579 579 BK";

/* one station, two overs 4 s apart, receiver started at 20 WPM; *over2: the second over came out intact */
static int over2;
static int one(double wpm, int cg, int wg, double snr, uint32_t seed, const char *what)
{
    double sg = 1000; int n = start(seed, sg, MAXS);
    double t = key(M1, wpm, cg, wg, 1.5, 700, amp(snr, sg));
    t = key(M2, wpm, cg, wg, t + 4, 700, amp(snr, sg));
    n = (int)((t + 2.5) * 8000); finish(n);
    char truth[256]; snprintf(truth, sizeof truth, "%s %s", M1, M2);
    int e = errs(rx(n, 703), truth, what);
    static char g[4096]; norm(out, g); over2 = strstr(g, M2) != 0;
    return e;
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    char w[64];
    /* speed: a station faster or slower than the receiver's starting 20 WPM, clean (+20 dB) */
    static const double SP[] = { 12, 18, 22, 26, 30, 35, 40 };
    for (int i = 0; i < 7; i++) {
        int lim = SP[i] >= 35 ? 4 : 1;
        snprintf(w, sizeof w, "%2.0f WPM ITU 3/7 +20 dB", SP[i]);
        CHECK(one(SP[i], 3, 7, 20, 11 + i, w) <= lim && over2, "%s", w);
        snprintf(w, sizeof w, "%2.0f WPM wide 5/11 +20 dB", SP[i]);
        CHECK(one(SP[i], 5, 11, 20, 31 + i, w) <= lim && over2, "%s", w);
    }
    /* noisy (0 dB in 2500 Hz): a few errors are the noise's; no split calls, no runs of noise letters */
    for (int i = 0; i < 7; i++) {
        snprintf(w, sizeof w, "%2.0f WPM ITU 3/7 0 dB", SP[i]);
        CHECK(one(SP[i], 3, 7, 0, 51 + i, w) <= 4, "%s", w);
        snprintf(w, sizeof w, "%2.0f WPM wide 5/11 0 dB", SP[i]);
        CHECK(one(SP[i], 5, 11, 0, 71 + i, w) <= 4, "%s", w);
    }
    /* a second station 80 Hz away (3 dB weaker, 26 WPM) keeps sending while ours (22 WPM) pauses 6 s */
    for (int k = 0; k < 4; k++) {
        double sg = 1000, dn = k & 1 ? 80 : -80; int cg = k & 2 ? 5 : 3, wg = k & 2 ? 11 : 7;
        int n = start(91 + k, sg, MAXS);
        double t = key(M1, 22, cg, wg, 1.5, 700, amp(20, sg));
        t = key("CQ TEST N0WX N0WX TEST", 22, cg, wg, t + 6, 700, amp(20, sg));
        key("N0XYZ DE N0LOC TNX FER CALL UR 579 579 BK N0ABC DE N0DIG R TU 73 N0DIG SK", 26, cg, wg, 0.4, 700 + dn, amp(17, sg));
        n = (int)((t + 2.5) * 8000); finish(n);
        snprintf(w, sizeof w, "neighbour %+.0f Hz %s", dn, cg == 5 ? "wide" : "ITU");
        int e = errs(rx(n, 703), "CQ CQ DE N0ABC N0ABC K CQ TEST N0WX N0WX TEST", w);
        CHECK(e <= 2, "%s: %d errors", w, e);
        CHECK(!strstr(out, "579") && !strstr(out, "BK") && !strstr(out, "TNX") && !strstr(out, "N0XYZ"), "%s: the other station's text", w);
        CHECK(fabsf(R.hz - 700) < 20, "%s: the receiver left the station: %.0f Hz", w, R.hz);
    }
    /* noise only, 10 x 60 s: at most a stray letter every 2 minutes (it was about one a minute) */
    { int tot = 0; static char g[4096];
      for (int k = 0; k < 10; k++) { int n = start(201 + k, 1000, 60 * 8000); finish(n); rx(n, 700); norm(out, g);
          for (char *p = g; *p; p++) tot += *p != ' ';
          if (verbose && g[0]) printf("  noise %d: [%s]\n", k, g); }
      CHECK(tot <= 5, "noise only: %d characters in 10 minutes", tot);
      if (verbose) printf("  noise only: %d characters in 10 minutes\n", tot); }
    printf("t_cwrx: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
