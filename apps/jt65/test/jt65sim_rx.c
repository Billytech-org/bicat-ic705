/* jt65sim_rx - host test of the JT65 / JT9 receiver (apps/common/jt65_rx.h) with the own modulator (jt65_msg.h):
 *   jt65sim_rx sweep MODE SUB SNR0 SNR1 STEP N [BITS]   decode rate per SNR (dB in 2500 Hz), random DT / frequency
 *   jt65sim_rx noise MODE SUB N [BITS]                  noise-only minutes: false decodes
 *   jt65sim_rx multi MODE SUB SNR NSIG N SEED [WEAK [C]]  N minutes with NSIG signals (the first at SNR, the others at
 *                                                       WEAK, default SNR), C = a steady carrier (dB)
 *                                                       inside the first one's tones: decoded, false
 *   jt65sim_rx wav   MODE SUB FILE.wav [BITS]           decode an 8 kHz s16 mono WAV (the app's capture, from 59 s)
 *   jt65sim_rx gen   MODE SUB "MESSAGE" HZ SNR OUT.wav  write one minute (8 kHz, capture layout) for other decoders
 * MODE = jt65 | jt9; SUB = 0.. (A..). The capture is the app's: 52 s (JT9 54 s) from second 59, heap 248 KiB.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#define JT65_DEBUG
#include "../../common/jt65_rx.h"

static uint8_t HEAP[253952]; static uint8_t WORK[JT_WORK];
static uint64_t rs = 88172645463325252ull;
static double urand(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (double)(rs >> 11) / 9007199254740992.0; }
static double gauss(void) { double u = urand() + 1e-12, v = urand(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }
static int g_bits = 0;                                  /* 0: as the app (4 if it fits beside the work area, else 3) */ static double g_ms; static long g_trials;

static uint32_t cap_s(const struct jt65_mode *M) { return M->jt9 ? 54u : 52u; }
/* one minute: message msg at hz with dt, snr; into buf (n samples) */
static void make(const struct jt65_mode *M, const char *msg, double hz, double dt, double snr, int16_t *buf, int n, double sigma)
{
    double *x = calloc(n, sizeof *x), nz = sigma > 0 ? sigma : 0; if (sigma < 0) sigma = -sigma;   /* sigma < 0: no noise, the level against |sigma| */
    if (msg) {
        uint8_t d[9], t[126]; int std; jt4_pack_any(msg, d, &std);
        if (M->jt9) jt9_tones(d, t); else jt65_tones(d, 0, t);
        double A = sqrt(2.0 * pow(10, snr / 10) * sigma * sigma * 2500.0 / 4000.0);
        int start = (int)((2.0 + dt) * 8000);
        double ph = urand() * 2 * M_PI;
        uint32_t tot = (uint32_t)((uint64_t)M->nsym * M->sps_num / M->sps_den);
        for (uint32_t i = 0; i < tot; i++) {
            int sym = (int)((uint64_t)i * M->sps_den / M->sps_num);
            double f = hz + M->df * t[sym];
            ph += 2 * M_PI * f / 8000.0;
            if (start + (int)i >= 0 && start + (int)i < n) x[start + i] += A * sin(ph);
        }
    }
    for (int i = 0; i < n; i++) { double v = x[i] + (nz > 0 ? nz * gauss() : 0); if (v > 32767) v = 32767; if (v < -32768) v = -32768; buf[i] = (int16_t)lrint(v); }
    free(x);
}
static int decode(const struct jt65_mode *M, const int16_t *buf, int n, struct jt65_dec *D, int maxd, struct jt65_rx *R)
{
    static struct fsk4_store S;
    uint32_t want = cap_s(M) * 8000u, hs = sizeof HEAP - ((JT_WORK + 7u) & ~7u) - 1024u; int bits = g_bits;
    if (!bits) { bits = 4; while (bits > 2 && fsk4_store_bytes(want, bits) > hs) bits--; }
    fsk4_store_init(&S, HEAP, hs, bits);
    if ((uint32_t)n < want) want = (uint32_t)n;
    for (uint32_t i = 0; i < want; i += 800) fsk4_store_feed(&S, buf + i, want - i < 800 ? (int)(want - i) : 800);
    jt65_rx_init(R, M, &S, WORK, sizeof WORK);
    if (getenv("NTRIAL")) R->ntrial = atoi(getenv("NTRIAL"));
    if (getenv("QACC")) R->qacc = (float)atof(getenv("QACC"));
    if (getenv("MTHR")) R->mthr = (float)atof(getenv("MTHR"));
    if (getenv("ZTHR")) R->zthr = (float)atof(getenv("ZTHR"));
    if (getenv("DRIFT")) R->drift = (float)atof(getenv("DRIFT"));
    if (getenv("FANO")) R->fano_cyc = atol(getenv("FANO"));
    clock_t t0 = clock();
    int nd = jt65_decode(R, D, maxd);
    g_ms += (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    for (int i = 0; i < nd; i++) g_trials += D[i].trials;
    if (getenv("CAND")) { fprintf(stderr, "cand:"); for (int i = 0; i < R->nc; i++) fprintf(stderr, " %.1f(%.1f)", R->cf[i], R->cz[i]); fprintf(stderr, "\n"); }
    return nd;
}
static const char *MSG[] = { "CQ K1ABC FN42", "K1ABC W9XYZ EN37", "W9XYZ K1ABC -11", "K1ABC W9XYZ R-09", "W9XYZ K1ABC RRR",
                             "K1ABC W9XYZ 73", "CQ N0ABC EM12", "N0ABC N0XYZ -21", "TNX BOB 73 GL" };
int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: see the source\n"); return 2; }
    struct jt65_mode M; jt65_mode_set(&M, !strcmp(argv[2], "jt9"), atoi(argv[3]));
    int n = 60 * 8000; int16_t *buf = malloc(n * 2); double sigma = 800.0;
    static struct jt65_rx R; struct jt65_dec D[8];
    if (!strcmp(argv[1], "sweep") && argc >= 8) {
        double a = atof(argv[4]), b = atof(argv[5]), st = atof(argv[6]); int N = atoi(argv[7]); if (argc > 8) g_bits = atoi(argv[8]);
        printf("{\"mode\": \"%s%c\", \"bits\": %d, \"points\": [", argv[2], 'A' + M.sub, g_bits ? g_bits : 3);
        for (double snr = a; snr <= b + 1e-9; snr += st) {
            int ok = 0, bad = 0; double dts = 0, sne = 0; g_ms = 0; g_trials = 0;
            for (int i = 0; i < N; i++) {
                const char *m = MSG[i % 9]; double hz = 400 + urand() * 1800, dt = -1.0 + urand() * 2.5;
                if (getenv("CAND")) fprintf(stderr, "true %.1f ", hz);
                make(&M, m, hz, dt, snr, buf, n, sigma);
                static uint8_t truth[63]; { uint8_t d[9], s12[12]; int sd; jt4_pack_any(m, d, &sd); jt65_d2s(d, s12); rs63_encode(s12, truth); jt65_dbg_truth = truth; jt65_dbg_nerr = -1; }
                int nd = decode(&M, buf, n, D, 8, &R), hit = 0;
                for (int k = 0; k < nd; k++) {
                    if (!strcmp(D[k].msg, m) && fabs(D[k].freq - hz) < 3) { hit = 1; dts += fabs(D[k].dt - dt); sne += D[k].snr - snr; }
                    else { bad++; if (getenv("WHY")) fprintf(stderr, "false snr %.1f: %s q %d nhard %d\n", snr, D[k].msg, D[k].quality, D[k].nhard); }
                }
                if (!hit && getenv("WHY")) fprintf(stderr, "miss snr %.1f: ncand %d sync %.3f r %d found %d q %.3f nerr %d top23 %d\n", snr, R.nc, R.sync_v, R.last_r, R.last_found, R.last_q, jt65_dbg_nerr, jt65_dbg_top);
                if (hit && getenv("WHY")) fprintf(stderr, "hit  snr %.1f: nerr %d top23 %d q %.3f\n", snr, jt65_dbg_nerr, jt65_dbg_top, R.last_q);
                ok += hit;
            }
            printf("%s{\"snr\": %.1f, \"ok\": %d, \"n\": %d, \"false\": %d, \"dt_err\": %.3f, \"snr_err\": %.2f, \"ms\": %.0f, \"trials\": %.0f}",
                   snr == a ? "" : ", ", snr, ok, N, bad, ok ? dts / ok : 0, ok ? sne / ok : 0, g_ms / N, ok ? (double)g_trials / ok : 0);
            fflush(stdout);
        }
        printf("]}\n");
    } else if (!strcmp(argv[1], "noise") && argc >= 5) {
        int N = atoi(argv[4]), bad = 0; if (argc > 5) g_bits = atoi(argv[5]);
        for (int i = 0; i < N; i++) {
            make(&M, 0, 0, 0, 0, buf, n, sigma);
            int nd = decode(&M, buf, n, D, 8, &R);
            if (getenv("WHY")) fprintf(stderr, "noise sync %.3f ncand %d\n", R.sync_v, R.nc);
            for (int k = 0; k < nd; k++) { bad++; printf("false: %s snr %.1f q %d nhard %d\n", D[k].msg, D[k].snr, D[k].quality, D[k].nhard); }
        }
        printf("{\"noise_minutes\": %d, \"false\": %d, \"ms\": %.0f, \"ncand_last\": %d, \"sync_last\": %.3f}\n", N, bad, g_ms / N, R.nc, R.sync_v);
    } else if (!strcmp(argv[1], "multi") && argc >= 8) {          /* strong / several signals: missed and false decodes */
        double snr = atof(argv[4]), weak = argc > 8 ? atof(argv[8]) : snr, carr = argc > 9 ? atof(argv[9]) : -100; int ns = atoi(argv[5]), N = atoi(argv[6]), ok = 0, okw = 0, bad = 0;
        rs = 88172645463325252ull ^ (uint64_t)atoi(argv[7]) * 0x9e3779b97f4a7c15ull; g_bits = 0;
        int16_t *one = malloc(n * 2); double *sum = malloc(n * sizeof *sum);
        for (int i = 0; i < N; i++) {
            const char *m[4]; double hz[4];
            for (int k = 0; k < n; k++) sum[k] = 0;
            for (int k = 0; k < ns && k < 4; k++) {              /* signal 0 at snr, the others at weak, 300 .. 700 Hz apart; ideal, then noise */
                m[k] = MSG[(i + 2 * k) % 9]; hz[k] = 350 + 500 * k + urand() * 250;
                make(&M, m[k], hz[k], -1.0 + urand() * 2.5, k ? weak : snr, one, n, -sigma);
                for (int j = 0; j < n; j++) sum[j] += one[j];
            }
            if (carr > -99) { double A = sqrt(2.0 * pow(10, carr / 10) * sigma * sigma * 2500.0 / 4000.0), f = hz[0] + 40 + urand() * 100; for (int j = 0; j < n; j++) sum[j] += A * sin(2 * M_PI * f / 8000.0 * j); }
            for (int j = 0; j < n; j++) { double v = sum[j] + sigma * gauss(); buf[j] = (int16_t)lrint(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
            int nd = decode(&M, buf, n, D, 6, &R), hit[4] = { 0 };   /* 6: as the app */
            for (int d = 0; d < nd; d++) {
                int t = -1; for (int k = 0; k < ns; k++) if (!strcmp(D[d].msg, m[k]) && fabs(D[d].freq - hz[k]) < 3) t = k;
                if (t >= 0) hit[t] = 1;
                else { bad++; if (getenv("WHY")) fprintf(stderr, "false: %s snr %.1f f %.1f q %d nhard %d\n", D[d].msg, D[d].snr, D[d].freq, D[d].quality, D[d].nhard); }
            }
            ok += hit[0]; for (int k = 1; k < ns; k++) okw += hit[k];
        }
        printf("{\"mode\": \"%s%c\", \"snr\": %.1f, \"weak\": %.1f, \"signals\": %d, \"minutes\": %d, \"seed\": %s, \"ok\": %d, \"ok_weak\": %d, \"of_weak\": %d, \"false\": %d%s}\n",
               argv[2], 'A' + M.sub, snr, weak, ns, N, argv[7], ok, okw, N * (ns - 1), bad, carr > -99 ? ", \"carrier\": 1" : "");
    } else if (!strcmp(argv[1], "wav")) {
        if (argc > 5) g_bits = atoi(argv[5]);
        FILE *f = fopen(argv[4], "rb"); if (!f) return 1;
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) return 1; fclose(f);
        long p = 12; int m = 0; int16_t *d = 0;
        while (p + 8 <= sz) { uint32_t l = b[p+4] | b[p+5] << 8 | b[p+6] << 16 | (uint32_t)b[p+7] << 24; if (!memcmp(b + p, "data", 4)) { m = l / 2; d = (int16_t *)(b + p + 8); break; } p += 8 + l + (l & 1); }
        if (!d) return 1;
        int nd = decode(&M, d, m, D, 8, &R);
        for (int k = 0; k < nd; k++) printf("%5.1f %5.2f %7.1f  %s  (q %d, nhard %d, trials %d)\n", D[k].snr, D[k].dt, D[k].freq, D[k].msg, D[k].quality, D[k].nhard, D[k].trials);
        printf("{\"decodes\": %d, \"ncand\": %d, \"ms\": %.0f}\n", nd, R.nc, g_ms);
    } else if (!strcmp(argv[1], "gen") && argc >= 8) {
        make(&M, argv[4], atof(argv[5]), 0.0, atof(argv[6]), buf, n, sigma);
        FILE *f = fopen(argv[7], "wb"); uint32_t db = n * 2, rb = db + 36; uint16_t one = 1, bps = 16, ba = 2; uint32_t sr = 8000, byr = 16000, fmt = 16;
        fwrite("RIFF", 1, 4, f); fwrite(&rb, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f);
        fwrite(&sr, 4, 1, f); fwrite(&byr, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&db, 4, 1, f); fwrite(buf, 2, n, f); fclose(f);
    } else return 2;
    return 0;
}
