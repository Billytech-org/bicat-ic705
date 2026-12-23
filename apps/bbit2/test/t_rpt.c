/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of B-BIT 2.4's measured report (../bbrpt.h, the code the app runs):
 *   gcc -O2 -Wall -o t_rpt t_rpt.c -lm && ./t_rpt            known SNR / quality inputs -> the expected RST / RSQ
 *   ./t_rpt --bench [MODE ...]                               the calibration bench: our own transmitter + white
 *        noise at a known SNR in 2.5 kHz -> our receiver, fed in 256-sample blocks as the app does; every 512 samples a
 *        waterfall line (wf.h's FFT: 512-point Hann, log2 power) goes to rp_line with the gate and the quality figure
 *        bbit2.c uses. Prints per SNR: the SNR measured, the mean quality figure, the character error rate (Levenshtein
 *        over the sent text) and the report. RP_R's thresholds are read off this table. */
#include <math.h>
#define main bb_host_main
#include "bb_host.c"
#undef main
#include "../bbrpt.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the bench */
static float wl2(float v) { union { float f; uint32_t u; } q = { v }; return (float)((int)(q.u >> 23) - 127) + (float)(q.u & 0x7fffff) * (1.0f / 8388608.0f); }
static void wf_lp(const int16_t *x, float *lp)                 /* wf.h's line: Hann, 512-point FFT, log2 |X|^2 */
{
    static float re[512], im[512];
    for (int i = 0; i < 512; i++) { re[i] = x[i] * (1.f / 32768) * (0.5f - 0.5f * cosf(2 * (float)M_PI * i / 512)); im[i] = 0; }
    for (int i = 1, j = 0; i < 512; i++) { int b = 256; while (j & b) { j ^= b; b >>= 1; } j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
    for (int len = 2; len <= 512; len <<= 1) for (int i = 0; i < 512; i += len) for (int k = 0; k < len / 2; k++) {
        float wr = cosf(2 * (float)M_PI * k / len), wi = -sinf(2 * (float)M_PI * k / len);
        float xr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi, xi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
        re[i + k + len / 2] = re[i + k] - xr; im[i + k + len / 2] = im[i + k] - xi; re[i + k] += xr; im[i + k] += xi; }
    for (int b = 0; b < 192; b++) lp[b] = wl2(re[b] * re[b] + im[b] * im[b] + 1e-12f);
}
static int lev(const char *a, const char *b)
{
    int nb = (int)strlen(b), *p = malloc((nb + 1) * sizeof(int)), *c = malloc((nb + 1) * sizeof(int));
    for (int j = 0; j <= nb; j++) p[j] = j;
    for (int i = 1; a[i - 1]; i++) { c[0] = i; for (int j = 1; j <= nb; j++) { int v = p[j] + 1; if (c[j - 1] + 1 < v) v = c[j - 1] + 1; if (p[j - 1] + (a[i - 1] != b[j - 1]) < v) v = p[j - 1] + (a[i - 1] != b[j - 1]); c[j] = v; }
        int *t = p; p = c; c = t; }
    int r = p[nb]; free(p); free(c); return r;
}
static void norm(const char *s, char *d, int up)                /* printable, single spaces, upper case if asked */
{
    int sp = 1; char *o = d;
    for (; *s; s++) { int c = (unsigned char)*s; if (c < ' ' || c > '~') c = ' ';
        if (c == ' ') { if (!sp) *o++ = ' '; sp = 1; } else { *o++ = (char)(up && c >= 'a' && c <= 'z' ? c - 32 : c); sp = 0; } }
    if (o > d && o[-1] == ' ') o--;
    *o = 0;
}
static double gauss(void) { static int h; static double v; if (h) { h = 0; return v; } double u, w, r; do { u = 2.0 * rand() / RAND_MAX - 1; w = 2.0 * rand() / RAND_MAX - 1; r = u * u + w * w; } while (r >= 1 || r == 0); r = sqrt(-2 * log(r) / r); v = w * r; h = 1; return u * r; }

static const char *TEXT = "K1ABC DE N0BIC TNX FER CALL UR 579 579 NAME BOB QTH EM73 HW CPY? K1ABC DE N0BIC KN\n"
                          "N0BIC DE K1ABC R R TNX RPT UR 559 OP JIM RIG IC705 5W ANT DIPOLE WX SUNNY 73 SK\n";
/* the app's feed (bbit2.c rpt_line): family, signal width, gate and quality per decoder */
static void bench(const char *mode, double snr)
{
    static int16_t tx[8000 * 400], x[8000 * 420];
    float hz = 1000; int baud, q, kind, speed, cont, tones, bw, fam, width;
    int ol = ol_mode_of(mode, &cont, &tones, &bw), mf = mf_mode_of(mode, &kind, &speed);
    if (ol || mf) hz = 1500;
    int n = tx_audio(mode, hz + 7, 170, 20, TEXT, tx, 8000 * 400);
    if (getenv("CLIP")) {                                       /* a distorted transmitter: clipped at CLIP x the peak */
        int pk = 0; for (int i = 0; i < n; i++) if (abs(tx[i]) > pk) pk = abs(tx[i]);
        int c = (int)(atof(getenv("CLIP")) * pk); for (int i = 0; i < n; i++) tx[i] = (int16_t)(tx[i] > c ? c : tx[i] < -c ? -c : tx[i]);
    }
    double ps = 0; for (int i = 0; i < n; i++) ps += (double)tx[i] * tx[i]; ps /= n;
    double sigma = 1000, g = sqrt(sigma * sigma * 2500.0 / 4000.0 * pow(10, snr / 10) / ps);
    int m = 0; for (int i = 0; i < 8000; i++) x[m++] = (int16_t)(sigma * gauss());
    for (int i = 0; i < n; i++) { double v = g * tx[i] + sigma * gauss(); x[m++] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }
    for (int i = 0; i < 12000; i++) x[m++] = (int16_t)(sigma * gauss());
    static struct psk_rx P; static struct rtty_rx R; static struct cw_rx C; static struct ol_rx O; static struct mf_rx M;
    if (mf) { mf_rx_init(&M, kind, speed, hz); fam = RP_MF; struct mf_mode mm; mf_mode(kind, speed, &mm); width = (int)(mm.ntones * mm.baud * mm.spacing + 0.5f); }
    else if (ol) { ol_rx_init(&O, cont, tones, bw, hz); fam = RP_OL; width = bw; }
    else if (psk_mode(mode, &baud, &q)) { psk_rx_init(&P, baud, q, hz); fam = q ? RP_QPSK : RP_PSK; width = 2 * baud; }
    else if (!strncmp(mode, "RTTY", 4)) { rtty_rx_init(&R, atoi(mode + 4), 170, hz); fam = RP_RTTY; width = 170 + 2 * atoi(mode + 4); }
    else { cw_rx_init(&C, hz, 20); fam = RP_CW; width = 100; }
    on = 0; struct rp acc = { 0 }; acc.fresh = 1; float lp[192];
    for (int i = 0; i + 256 <= m; i += 256) {
        const int16_t *a = x + i;
        if (mf) mf_rx_feed(&M, a, 256, put, 0); else if (ol) ol_rx_feed(&O, a, 256, put, 0);
        else if (fam <= RP_QPSK) psk_rx_feed(&P, a, 256, put, 0); else if (fam == RP_RTTY) rtty_rx_feed(&R, a, 256, put, 0);
        else cw_rx_feed(&C, a, 256, put, 0);
        if ((i / 256) & 1) {
            wf_lp(x + i - 256, lp);
            float f = mf ? M.hz : ol ? O.hz : fam <= RP_QPSK ? P.hz : fam == RP_RTTY ? R.hz : C.hz, qq; int gate;
            if (mf) { gate = M.sig; qq = (float)M.dcd; } else if (ol) { gate = O.lock; qq = (float)O.dcd; }
            else if (fam <= RP_QPSK) { gate = P.open; qq = (float)P.dcd; } else if (fam == RP_RTTY) { gate = R.open; qq = (float)R.dcd; }
            else { gate = C.snr_ok; qq = C.pk > C.nf ? 4.f * rp__db(C.pk / C.nf) * 2.f : 0; }   /* envelope ratio in dB (20 log) x 4 */
            rp_line(&acc, lp, 192, f / 15.625f, width * 0.5f / 15.625f, fam <= RP_QPSK ? 2 + (int)(width / 62.5f) : 6, gate, qq);
        }
    }
    if (fam == RP_CW) cw_rx_flush(&C, put, 0);
    out[on] = 0;
    static char a1[4096], b1[4096]; int up = fam == RP_CW || fam == RP_RTTY || (ol && cont);
    norm(TEXT, a1, up); norm(out, b1, up);
    double cer = 100.0 * lev(a1, b1) / strlen(a1); if (cer > 100) cer = 100;
    float ms, mq, mi = 0; char r[4] = "-", r2[4] = "-";
    if (rp_get(&acc, &ms, &mq, &mi)) { rp_fmt(r, fam, 0, ms, mq, mi); rp_fmt(r2, fam, 1, ms, mq, mi); } else ms = mq = NAN;
    printf("%-16s %+6.1f dB  measured %+6.1f  imd %+5.1f  q %5.1f  CER %5.1f %%  lines %4d  RST %s  RSQ %s\n", mode, snr, ms, mi, mq, cer, acc.k, r, r2);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--bench")) {
        static const char *const ALL[] = { "PSK31", "PSK63", "PSK125", "QPSK31", "QPSK63", "RTTY45", "CW", "OLIVIA-8-250",
            "OLIVIA-16-500", "CONTESTIA-8-250", "DOMEX16", "THOR16", "MFSK16", 0 };
        const char *const *ms = argc > 2 ? (const char *const *)argv + 2 : ALL;
        double lo = getenv("LO") ? atof(getenv("LO")) : -20, hi = getenv("HI") ? atof(getenv("HI")) : 20, st = getenv("ST") ? atof(getenv("ST")) : 2.5;
        srand(4711);
        for (; *ms; ms++) { for (double s = lo; s <= hi + 0.01; s += st) bench(*ms, s); printf("\n"); }
        return 0;
    }
    char b[8];
    /* strength: SNR in 2.5 kHz -> S, 5 dB a step (RST), the odd steps (RSQ) */
    static const struct { float snr; char s, sq; } ST[] = { { -30, '1', '1' }, { -15.1f, '1', '1' }, { -15, '2', '3' }, { -12, '2', '3' },
        { -10, '3', '3' }, { -5, '4', '5' }, { -0.1f, '4', '5' }, { 0, '5', '5' }, { 4.9f, '5', '5' }, { 5, '6', '7' }, { 10, '7', '7' },
        { 15, '8', '9' }, { 19.9f, '8', '9' }, { 20, '9', '9' }, { 45, '9', '9' } };
    for (unsigned i = 0; i < sizeof ST / sizeof *ST; i++) {
        rp_fmt(b, RP_CW, 0, ST[i].snr, 99, -40); CHECK(b[1] == ST[i].s && b[0] == '5' && b[2] == '9', "RST S at %+.1f dB: %s", ST[i].snr, b);
        rp_fmt(b, RP_PSK, 1, ST[i].snr, 99, -40); CHECK(b[1] == ST[i].sq && b[0] == '5' && b[2] == '9', "RSQ S at %+.1f dB: %s", ST[i].snr, b);
    }
    /* readability from the quality figure, per family (RP_R): at each threshold and just under it */
    for (int f = 0; f < RP_NF; f++) for (int k = 0; k < 4; k++) {
        float t = RP_R[f][k];
        rp_fmt(b, f, 0, 10, t, -40); CHECK(b[0] == '5' - k, "fam %d q %.0f: R %c", f, t, b[0]);
        rp_fmt(b, f, 0, 10, t - 0.5f, -40); CHECK(b[0] == '4' - k, "fam %d q %.1f: R %c", f, t - 0.5f, b[0]);
    }
    /* RSQ quality from the IMD figure: Q9 up to -23 dB, Q7 -20, Q5 -17.5, Q3 -15, else Q1 */
    static const struct { float imd; char q; } QT[] = { { -40, '9' }, { -26, '9' }, { -23, '9' }, { -22.9f, '7' }, { -20, '7' },
        { -19.9f, '5' }, { -17.5f, '5' }, { -17.4f, '3' }, { -15, '3' }, { -14.9f, '1' }, { -5, '1' } };
    for (unsigned i = 0; i < sizeof QT / sizeof *QT; i++) { rp_fmt(b, RP_PSK, 1, 20, 99, QT[i].imd); CHECK(b[2] == QT[i].q, "IMD %.1f dB: Q %c", QT[i].imd, b[2]); }
    /* known cases, the bench's figures (t_rpt --bench): PSK31 +10 dB clean (q 99.6, IMD -26) and -5 dB (q 90.5, IMD -24),
     * PSK31 +20 dB clipped at 50 % (IMD -19.6), -14 dB (q 52, 40 % errors), RTTY -8 dB (q 49, 40 %), CW -11 dB (q 58.6,
     * 38 %), Olivia 8/250 -16 dB (q 99, 4 %), MFSK16 -13 dB (q 36.7, 40 %), THOR16 nothing heard */
    rp_fmt(b, RP_PSK, 0, 10, 99.6f, -26); CHECK(!strcmp(b, "579"), "PSK31 +10 dB RST %s", b);
    rp_fmt(b, RP_PSK, 1, 10, 99.6f, -26); CHECK(!strcmp(b, "579"), "PSK31 +10 dB RSQ %s", b);
    rp_fmt(b, RP_PSK, 0, -5, 90.5f, -24); CHECK(!strcmp(b, "549"), "PSK31 -5 dB RST %s", b);
    rp_fmt(b, RP_PSK, 1, -5, 90.5f, -24); CHECK(!strcmp(b, "559"), "PSK31 -5 dB RSQ %s", b);
    rp_fmt(b, RP_PSK, 1, -5.2f, 90.5f, -24); CHECK(!strcmp(b, "539"), "PSK31 -5.2 dB RSQ %s", b);
    rp_fmt(b, RP_PSK, 1, 20, 99.7f, -19.6f); CHECK(!strcmp(b, "595"), "PSK31 +20 dB clipped RSQ %s", b);
    rp_fmt(b, RP_PSK, 0, 20, 99.7f, -19.6f); CHECK(!strcmp(b, "599"), "the same as RST (rsq=0) %s", b);
    rp_fmt(b, RP_PSK, 1, -14, 52, -40); CHECK(!strcmp(b, "439"), "PSK31 -14 dB RSQ %s", b);
    rp_fmt(b, RP_QPSK, 1, -5, 97, -40); CHECK(!strcmp(b, "559"), "QPSK31 -5 dB RSQ %s", b);
    rp_fmt(b, RP_RTTY, 1, -8, 49.4f, -40); CHECK(!strcmp(b, "339"), "RTTY -8 dB (never RSQ) %s", b);
    rp_fmt(b, RP_CW, 0, -11, 58.6f, -40); CHECK(!strcmp(b, "329"), "CW -11 dB %s", b);
    rp_fmt(b, RP_OL, 1, -16, 99, -40); CHECK(!strcmp(b, "519"), "Olivia -16 dB %s", b);
    rp_fmt(b, RP_MF, 0, -13, 36.7f, -40); CHECK(!strcmp(b, "229"), "MFSK16 -13 dB %s", b);
    rp_fmt(b, RP_MF, 0, 3, 0, -40); CHECK(!strcmp(b, "159"), "no SIG %s", b);
    /* {SNR} */
    static const struct { float v; const char *s; } SN[] = { { -12.4f, "-12" }, { -12.6f, "-13" }, { 3.2f, "+3" }, { 0.2f, "0" }, { -0.4f, "0" }, { 25, "+25" }, { -30, "-30" } };
    for (unsigned i = 0; i < sizeof SN / sizeof *SN; i++) { rp_snr(b, SN[i].v); CHECK(!strcmp(b, SN[i].s), "{SNR} %.1f -> %s", SN[i].v, b); }
    /* the measurement: synthetic lines, noise 1.0 per bin, a signal of 2000 over bins 60-67 (c 63.5, hw 1.5: core 62-65) */
    {
        struct rp a = { 0 }; a.fresh = 1; float lp[192], snr, q, imd;
        CHECK(!rp_get(&a, &snr, &q, &imd), "nothing measured yet");
        for (int b2 = 0; b2 < 192; b2++) lp[b2] = 0;                 /* log2 1 = 0: noise 1 per bin                      */
        for (int b2 = 60; b2 <= 67; b2++) lp[b2] = wl2(1.f + 2000.f / 8.f);   /* signal 2000 spread over 8 bins        */
        for (int k = 0; k < RP_MIN - 1; k++) rp_line(&a, lp, 192, 63.5f, 1.5f, 2, 1, 95);
        CHECK(!rp_get(&a, &snr, &q, &imd), "less than 1 s: not yet");
        rp_line(&a, lp, 192, 63.5f, 1.5f, 2, 1, 95);
        CHECK(rp_get(&a, &snr, &q, &imd) && fabsf(snr - 10.97f) < 0.1f && fabsf(q - 95) < 0.01f, "SNR %.2f (10log10(2000/160) = 10.97) q %.1f", snr, q);
        CHECK(fabsf(imd) < 0.1f, "shoulders = 4 of the 8 bins, core 4: %.2f dB", imd);
        rp_line(&a, lp, 192, 63.5f, 1.5f, 2, 0, 10); CHECK(a.k == RP_MIN, "no gate, no line");
        /* our transmission ends: the next over starts; until it has 1 s the last over's figures stand */
        a.fresh = 1; for (int b2 = 60; b2 <= 67; b2++) lp[b2] = wl2(1.f + 200.f / 8.f);   /* 10 dB weaker            */
        rp_line(&a, lp, 192, 63.5f, 1.5f, 2, 1, 50);
        CHECK(a.k == 1 && rp_get(&a, &snr, &q, &imd) && fabsf(snr - 10.97f) < 0.1f && q == 95, "a new over: the last one's figures (%.2f %.1f)", snr, q);
        for (int k = 1; k < RP_MIN; k++) rp_line(&a, lp, 192, 63.5f, 1.5f, 2, 1, 50);
        CHECK(rp_get(&a, &snr, &q, &imd) && fabsf(snr - 0.97f) < 0.1f && q == 50, "the new over after 1 s: %.2f %.1f", snr, q);
        rp_clear(&a); CHECK(!rp_get(&a, &snr, &q, &imd), "retune: nothing");
        for (int b2 = 70; b2 <= 81; b2++) lp[b2] = wl2(30.f);      /* a neighbour on the high side: the low side counts */
        for (int b2 = 60; b2 <= 67; b2++) lp[b2] = wl2(1.f + 2000.f / 8.f);
        struct rp c = { 0 }; c.fresh = 1;
        for (int k = 0; k < RP_MIN; k++) rp_line(&c, lp, 192, 63.5f, 1.5f, 2, 1, 95);
        CHECK(rp_get(&c, &snr, &q, &imd) && fabsf(snr - 10.97f) < 0.1f, "neighbour ignored: %.2f", snr);
        for (float v = 0.01f; v < 1e6f; v *= 1.37f) CHECK(fabsf(rp__db(v) - 10 * log10f(v)) < 0.06f, "db(%g) %.3f", v, rp__db(v));
        for (float l = -20; l < 20; l += 0.37f) CHECK(fabsf(wl2(rp__exp2(l)) - l) < 1e-4f, "exp2 round trip %.2f", l);
    }
    printf("t_rpt: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
