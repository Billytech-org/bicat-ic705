/* wsprhost - host test of the WSPR receiver on the golden WAVs (8 kHz s16 mono, sample 0 = the even minute).
 *   wsprhost GOLDEN_DIR expected.json-file-list... : see run_golden.sh. Writes the checker's JSON to stdout.
 * Each file is a fresh app start (empty call table), fed in 800-sample pieces as the app gets them.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../common/wspr_rx.h"

static uint8_t BB[WSPR_BB_BYTES]; static int16_t ZB[WSPR_Z_BYTES / 2];
static struct wspr_rx R; static struct wspr_calls CT; static struct wspr_dec O[64];

static int16_t *wav(const char *path, int *n)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) { fclose(f); free(b); return 0; } fclose(f);
    long p = 12; int16_t *d = 0;
    while (p + 8 <= sz) {
        uint32_t l = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (uint32_t)b[p + 7] << 24;
        if (!memcmp(b + p, "data", 4)) { *n = (int)(l / 2); d = malloc(l); memcpy(d, b + p + 8, l); break; }
        p += 8 + l + (l & 1);
    }
    free(b); return d;
}
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: wsprhost GOLDEN_DIR file.wav...\n"); return 2; }
    const char *gd = argv[1]; int first = 1;
    wspr_rx_init(&R, BB, ZB);
    if (getenv("WSPR_DELTA")) R.fano_delta = atoi(getenv("WSPR_DELTA"));
    if (getenv("WSPR_CYC")) R.fano_cyc = atol(getenv("WSPR_CYC"));
    if (getenv("WSPR_THR")) R.thr = (float)atof(getenv("WSPR_THR"));
    if (getenv("WSPR_LLR")) R.llr_scale = (float)atof(getenv("WSPR_LLR"));
    if (getenv("WSPR_CAR")) R.car_iter = atoi(getenv("WSPR_CAR"));
    if (getenv("WSPR_PASSES")) R.passes = atoi(getenv("WSPR_PASSES"));
    if (getenv("WSPR_SUB")) R.subtract = atoi(getenv("WSPR_SUB"));
    if (getenv("WSPR_W")) R.snr_w = (float)atof(getenv("WSPR_W"));
    if (getenv("WSPR_CAL")) R.snr_cal = (float)atof(getenv("WSPR_CAL"));
    if (getenv("WSPR_IT")) R.coh_iter = atoi(getenv("WSPR_IT"));
    if (getenv("WSPR_TRIES")) { int t[4] = { -1, -1, -1, -1 }; sscanf(getenv("WSPR_TRIES"), "%d,%d,%d,%d", &t[0], &t[1], &t[2], &t[3]); for (int i = 0; i < 4; i++) R.tries[i] = (int8_t)t[i]; }
    printf("{\"app\": \"wspr\", \"files\": [\n");
    for (int a = 2; a < argc; a++) {
        char path[1024]; snprintf(path, sizeof path, "%s/%s", gd, argv[a]);
        int n = 0; int16_t *x = wav(path, &n);
        if (!x) { fprintf(stderr, "cannot read %s\n", path); return 1; }
        memset(&CT, 0, sizeof CT);
        wspr_rx_start(&R);
        for (int i = 0; i < n; i += 800) wspr_rx_feed(&R, x + i, n - i < 800 ? n - i : 800);
        clock_t t0 = clock();
        int nd = wspr_rx_decode(&R, &CT, O, 64);
        double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        printf("%s  {\"file\": \"%s\", \"runtime_ms\": %.1f, \"decodes\": [", first ? "" : ",\n", argv[a], ms); first = 0;
        for (int k = 0; k < nd; k++)
            printf("%s\n    {\"msg\": \"%s\", \"snr\": %.2f, \"dt\": %.3f, \"freq\": %.3f, \"drift\": %.2f, \"metric\": %d, \"cycles\": %d, \"snr_coh\": %.2f, \"snr_sp\": %.2f}",
                   k ? "," : "", O[k].m.msg, O[k].snr, O[k].dt, O[k].freq, O[k].drift, O[k].metric, O[k].cycles, O[k].snr_coh, O[k].snr_sp);
        printf("]}");
        free(x);
    }
    printf("\n]}\n");
    return 0;
}
