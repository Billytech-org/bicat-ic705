/* digi4rx - host test of the JT4 / PI4 receiver on the golden WAVs (8 kHz s16 mono, the app's capture).
 *   digi4rx jt4|pi4 GOLDEN_DIR [BITS] < "file sub" lines  -> the checker's JSON on stdout
 * Each file is fed in 800-sample pieces into a capture store of the app's size (248 KiB heap), then decoded.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../digi4_modes.h"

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
static uint8_t HEAP[253952]; static uint8_t WORK[40000];
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    int jt4 = !strcmp(argv[1], "jt4"), bits = argc > 3 ? atoi(argv[3]) : 4;
    uint32_t heap = argc > 4 ? (uint32_t)atoi(argv[4]) : sizeof HEAP;
    char line[512], fn[400]; int sub, first = 1;
    printf("{\"files\": [\n");
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "%399s %d", fn, &sub) < 1) continue;
        char path[900]; snprintf(path, sizeof path, "%s/%s", argv[2], fn);
        int n = 0; int16_t *x = wav(path, &n); if (!x) { fprintf(stderr, "no %s\n", path); continue; }
        struct fsk4_mode M; if (jt4) digi4_mode_jt4(&M, sub); else digi4_mode_pi4(&M);
        static struct fsk4_store S; static struct fsk4_rx R; struct fsk4_dec D[4];
        fsk4_store_init(&S, HEAP, heap, bits);
        for (int i = 0; i < n; i += 800) fsk4_store_feed(&S, x + i, n - i < 800 ? n - i : 800);
        clock_t t0 = clock();
        fsk4_rx_init(&R, &M, &S, WORK, fsk4_work_bytes(&M, S.cap));
        if (getenv("ZTHR")) R.zthr = atof(getenv("ZTHR"));
        if (getenv("MTHR")) R.mthr = atof(getenv("MTHR"));
        int nd = fsk4_decode(&R, D, 4);
        double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        printf("%s{\"file\": \"%s\", \"runtime_ms\": %.1f, \"ncand\": %d, \"stored\": %u, \"decodes\": [", first ? "" : ",\n", fn, ms, R.nc, S.n);
        for (int i = 0; i < nd; i++)
            printf("%s{\"msg\": \"%s\", \"snr\": %.2f, \"dt\": %.3f, \"freq\": %.2f, \"quality\": %d, \"drift\": %.1f, \"flip\": %d, \"cycles\": %ld}",
                   i ? ", " : "", D[i].msg, D[i].snr, D[i].dt, D[i].freq, D[i].quality, D[i].drift, D[i].flip, D[i].cycles);
        printf("]}");
        if (getenv("CAND")) { fprintf(stderr, "%s:", fn); for (int i = 0; i < R.nc; i++) fprintf(stderr, " %.1f(%.1f)", R.cf[i], R.cz[i]); fprintf(stderr, "\n"); }
        first = 0; free(x);
    }
    printf("\n]}\n");
    return 0;
}
