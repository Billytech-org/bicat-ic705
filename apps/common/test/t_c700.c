/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of the own Codec 2 700C coder (apps/common/own_c2_700c.h). Driven by run_c700.py.
 *   t_c700 dec VQ.BIN FRAMES.hex OUT.wav [MODEL.bin]   frames (8 hex digits per line) -> speech (+ model per subframe)
 *   t_c700 enc VQ.BIN IN.wav                           speech -> frames, hex per line on stdout
 *   t_c700 quant VQ.BIN ANALYSIS.txt                   lines "mean wo voiced K0..K19" -> frames (quantiser only)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE *g_model;
#define C7_MODEL_HOOK(m) c7_hook(m)
struct c7_model;
static void c7_hook(const struct c7_model *m);
#include "../own_c2_700c.h"
static void c7_hook(const struct c7_model *m)
{
    if (!g_model) return;
    float h[3] = { m->wo, (float)m->L, (float)m->v };
    fwrite(h, 4, 3, g_model); fwrite(m->K, 4, C7_K, g_model); fwrite(m->A, 4, m->L, g_model); fwrite(m->ph, 4, m->L, g_model);
}
static int16_t VQ[C7_VQN];
static void ldvq(const char *p)
{
    FILE *f = fopen(p, "rb"); unsigned char h[16];
    if (!f || fread(h, 1, 16, f) != 16 || memcmp(h, "FDV700C1", 8) || fread(VQ, 2, C7_VQN, f) != C7_VQN) { fprintf(stderr, "bad %s\n", p); exit(1); }
    fclose(f);
}
static int16_t *rdwav(const char *p, int *n)
{
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) exit(1); fclose(f);
    long i = 12;
    while (i + 8 < sz) { int l = b[i + 4] | b[i + 5] << 8 | b[i + 6] << 16 | b[i + 7] << 24; if (!memcmp(b + i, "data", 4)) { *n = l / 2; int16_t *o = malloc(l); memcpy(o, b + i + 8, l); free(b); return o; } i += 8 + l; }
    exit(2);
}
static void wrwav(const char *p, const int16_t *x, int n)
{
    FILE *f = fopen(p, "wb"); unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x80\x3e\0\0\2\0\x10\0data";
    int l = n * 2, r = l + 36; memcpy(h + 4, &r, 4); memcpy(h + 40, &l, 4); fwrite(h, 1, 44, f); fwrite(x, 2, n, f); fclose(f);
}
static struct c700dec D; static struct c700enc E;
int main(int argc, char **argv)
{
    if (argc >= 5 && !strcmp(argv[1], "dec")) {
        ldvq(argv[2]); c700_dec_init(&D, VQ);
        FILE *f = fopen(argv[3], "r"); char line[64]; int n = 0; static int16_t out[1 << 20];
        if (argc > 5) g_model = fopen(argv[5], "wb");
        while (fgets(line, sizeof line, f)) {
            unsigned long w = strtoul(line, 0, 16); uint8_t b[4] = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w };
            n += c700_dec_frame(&D, b, out + n);
        }
        wrwav(argv[4], out, n); if (g_model) fclose(g_model);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "enc")) {
        ldvq(argv[2]); c700_enc_init(&E, VQ);
        int n; int16_t *x = rdwav(argv[3], &n);
        for (int i = 0; i + 320 <= n; i += 320) {
            uint8_t b[4]; c700_enc_frame(&E, x + i, b);
            printf("%02x%02x%02x%02x %.4f %.6f %d", b[0], b[1], b[2], b[3], E.mean, E.wo, E.v);
            for (int j = 0; j < 4; j++) printf(" %.6f %d", E.wos[j], E.vs[j]);
            for (int k = 0; k < C7_K; k++) printf(" %.3f", E.K[k]);
            printf("\n");
        }
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "quant")) {
        ldvq(argv[2]); c700_enc_init(&E, VQ);
        FILE *f = fopen(argv[3], "r"); float mean, wo, K[C7_K]; int v;
        while (fscanf(f, "%f %f %d", &mean, &wo, &v) == 3) {
            for (int k = 0; k < C7_K; k++) if (fscanf(f, "%f", &K[k]) != 1) return 1;
            int idx[4]; uint8_t b[4]; c700_quant(&E, K, mean, wo, v, idx); c700_pack(idx, b);
            printf("%02x%02x%02x%02x\n", b[0], b[1], b[2], b[3]);
        }
        return 0;
    }
    fprintf(stderr, "usage: see the header\n");
    return 2;
}
