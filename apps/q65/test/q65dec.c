/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: as apps/common/q65_rx.h and q65_codec.h.
 * Host: the app's receive path on a WAV (8 kHz s16 mono, sample 0 = a period start), period by period, receiver set
 * up as the app does it (marker, DEEP / WIDE, the app's 76 KB heap). One JSON line per decode.
 *   q65dec file.wav period(15|30|60) sub(0..2) marker_hz deep(1|0) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef DBG
#define Q65_DBG(...) fprintf(stderr, __VA_ARGS__)
#endif
#include "../../common/q65_rx.h"

static struct q65_bp W; static struct q65_rx R; static struct ftx_hashtab HT;
static uint8_t heap[77824];
int main(int argc, char **argv)
{
    if (argc < 6) { fprintf(stderr, "usage: q65dec wav period sub marker deep\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) return 1; fclose(f);
    long off = 12; int16_t *pcm = 0; long ns = 0;
    while (off + 8 <= sz) { long l = b[off + 4] | b[off + 5] << 8 | b[off + 6] << 16 | (long)b[off + 7] << 24;
        if (!memcmp(b + off, "data", 4)) { pcm = (int16_t *)(b + off + 8); ns = l / 2; break; } off += 8 + l + (l & 1); }
    if (!pcm) return 1;
    int period = atoi(argv[2]), sub = atoi(argv[3]), deep = atoi(argv[5]); float marker = (float)atof(argv[4]);
    int pidx = period == 15 ? 0 : period == 30 ? 1 : 2;
    q65_init(); ftx_hash_clear(&HT);
    if (q65_rx_setup(&R, pidx, sub, !deep, marker, heap, sizeof heap)) { fprintf(stderr, "heap\n"); return 1; }
    fprintf(stderr, "D %d bits %d R %.1f N %d K %d cap %d hw %.0f\n", R.c.D, R.c.bits, R.c.R, R.c.N, R.c.K, R.cap, R.c.hw);
    long per = (long)period * 8000;
    for (int slot = 0; (long)slot * per < ns; slot++) {
        q65_rx_reset(&R);
        long a = (long)slot * per, e = a + per; if (e > ns) e = ns;
        for (long i = a; i < e; i += 256) q65_rx_feed(&R, pcm + i, (int)(e - i < 256 ? e - i : 256));
        struct q65_dec D[8];
        clock_t t0 = clock();
        int n = q65_decode(&R, &W, D, 8, &HT, 0);
        double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        for (int i = 0; i < n; i++) {
            printf("{\"slot\": %d, \"msg\": \"%s\", \"snr\": %.2f, \"dt\": %.3f, \"freq\": %.2f, \"payload\": \"", slot, D[i].msg, D[i].snr, D[i].dt, D[i].freq);
            for (int k = 0; k < 10; k++) printf("%02x", D[i].a77[k]);
            printf("\"}\n");
        }
        fprintf(stderr, "slot %d: %d decodes, %.1f ms\n", slot, n, ms);
    }
    return 0;
}
