/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of the own FreeDV 700D / 700E modem (apps/common/own_ofdm700.h, own_ldpc_ra.h) and the 700C coder.
 * Driven by run_fdv700.py.
 *   t_fdv700 txm D|E PAYLOADS.hex TEXT OUT.wav         golden payloads -> modem; one line per frame on stdout:
 *                                                      "payload txt codeword syms"
 *   t_fdv700 tx  D|E VQ.BIN SPEECH.wav TEXT OUT.wav    speech -> 700C -> modem (same lines)
 *   t_fdv700 rx  D|E IN.wav [VQ.BIN OUT.wav]           receiver: one JSON object on stdout (+ decoded speech)
 *   t_fdv700 rtb - STRING                              reliable-text block bits (128 characters 0/1)
 * TEXT starting with '@' sends the rest as reliable text instead of varicode.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define O7_TEXT_LEN 512
#include "../own_ofdm700.h"
#include "../own_c2_700c.h"
#include "../own_rtext700.h"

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
static int16_t VQ[C7_VQN];
static void ldvq(const char *p)
{
    FILE *f = fopen(p, "rb"); unsigned char h[16];
    if (!f || fread(h, 1, 16, f) != 16 || memcmp(h, "FDV700C1", 8) || fread(VQ, 2, C7_VQN, f) != C7_VQN) { fprintf(stderr, "bad %s\n", p); exit(1); }
    fclose(f);
}
static void hexbits(const uint8_t *b, int nbits, char *o) { for (int i = 0; i < (nbits + 7) / 8 && i * 8 < nbits; i++) o += sprintf(o, "%02x", b[i]); }
static void printframe(struct o7_tx *T, const uint8_t *pl)
{
    const struct o7_mode *m = T->m; char h[64];
    hexbits(pl, m->k, h); printf("%s ", h);
    for (int i = 0; i < 2 * m->ntxt; i++) putchar('0' + T->txt[i]);
    uint8_t cwb[28] = { 0 };
    for (int i = 0; i < 2 * m->k; i++) cwb[i >> 3] |= (uint8_t)(T->cw[i] << (7 - (i & 7)));
    hexbits(cwb, 2 * m->k, h); printf(" %s ", h);
    for (int s = 0; s < m->npkt; s++) putchar('0' + T->syms[s]);
    putchar('\n');
}

static struct o7_tx T; static struct o7_rx R; static struct rt7_rx RT; static uint8_t RTB[RT7_BITS];
static int nrt; static char rts[64][9];
static void on_text(void *ctx, const float *soft, int n)
{
    (void)ctx;
    for (int i = 0; i < n; i++) if (rt7_rx_bit(&RT, soft[i]) && nrt < 64) { memcpy(rts[nrt], RT.str, 9); nrt++; }
}
static void txinit(const struct o7_mode *m, const char *text)
{
    if (text[0] == '@') { o7_tx_init(&T, m, ""); rt7_build(text + 1, RTB); T.rtext = RTB; T.rtlen = RT7_BITS; T.rtpos = 0; }
    else o7_tx_init(&T, m, text);
} static struct c700enc E; static struct c700dec D;
static int npk; static char pk[4096][32]; static int pkt_at[4096]; static int16_t *spk; static int nspk, usedec;
static void on_pkt(void *ctx, const uint8_t *pl, int fl)
{
    (void)ctx; (void)fl;
    if (npk < 4096) { hexbits(pl, R.m->k, pk[npk]); pkt_at[npk] = (int)R.nraw; npk++; }
    if (usedec) for (int i = 0; i < R.m->k / 28; i++) {
        uint8_t b[4] = { 0 };
        for (int j = 0; j < 28; j++) b[j >> 3] |= (uint8_t)(o7_bit(pl, 28 * i + j) << (7 - (j & 7)));
        nspk += c700_dec_frame(&D, b, spk + nspk);
    }
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    const struct o7_mode *m = argv[2][0] == 'E' ? &O7_700E : &O7_700D;
    int nf = o7_frame_samples(m);
    if (!strcmp(argv[1], "txm") && argc == 6) {
        FILE *f = fopen(argv[3], "r"); char line[128]; static int16_t out[1 << 21]; int n = 0;
        txinit(m, argv[4]);
        while (fgets(line, sizeof line, f)) {
            uint8_t pl[14] = { 0 }; int nb = (int)strlen(line) / 2;
            for (int i = 0; i < nb && i < 14; i++) { unsigned v; sscanf(line + 2 * i, "%2x", &v); pl[i] = (uint8_t)v; }
            n += o7_tx_frame(&T, pl, out + n); printframe(&T, pl);
        }
        n += o7_tx_end(&T, out + n);
        wrwav(argv[5], out, n);
        return 0;
    }
    if (!strcmp(argv[1], "tx") && argc == 7) {
        ldvq(argv[3]); c700_enc_init(&E, VQ);
        int ns; int16_t *x = rdwav(argv[4], &ns); static int16_t out[1 << 21]; int n = 0;
        txinit(m, argv[5]);
        int per = m->k / 28;
        for (int i = 0; i + 320 * per <= ns; i += 320 * per) {
            uint8_t pl[14] = { 0 };
            for (int j = 0; j < per; j++) {
                uint8_t b[4]; c700_enc_frame(&E, x + i + 320 * j, b);
                for (int q = 0; q < 28; q++) if (o7_bit(b, q)) pl[(28 * j + q) >> 3] |= (uint8_t)(0x80 >> ((28 * j + q) & 7));
            }
            n += o7_tx_frame(&T, pl, out + n); printframe(&T, pl);
        }
        n += o7_tx_end(&T, out + n);
        wrwav(argv[6], out, n);
        return 0;
    }
    if (!strcmp(argv[1], "rtb") && argc == 4) {
        rt7_build(argv[3], RTB);
        for (int i = 0; i < RT7_BITS; i++) putchar('0' + RTB[i]);
        putchar('\n');
        return 0;
    }
    if (!strcmp(argv[1], "rx") && argc >= 4) {
        int n; int16_t *x = rdwav(argv[3], &n);
        if (argc >= 6) { ldvq(argv[4]); c700_dec_init(&D, VQ); usedec = 1; spk = calloc(n + 8 * nf, 2); }
        o7_rx_init(&R, m); rt7_rx_init(&RT, &R.ld); R.text_cb = on_text;
        clock_t c0 = clock(); double snr = 0, foff = 0; int ns = 0, it = 0, nfr = 0, bad = 0;
        int prev_sync = 0; char ev[4096]; int evn = 0; ev[0] = 0; char aq[4096]; int aqn = 0; aq[0] = 0;
        for (int i = 0; i < n; i += 160) {
            int k = n - i < 160 ? n - i : 160, f0 = R.frames;
            o7_rx_feed(&R, x + i, k, on_pkt, 0);
            if (R.frames != f0) { it += R.iters; nfr++; bad += R.ldpc_bad != 0; }
            if (R.sync == 2) { snr += R.snr_db; foff += R.foff; ns++; }
            if (R.sync == 2 && !prev_sync && aqn < 4000) aqn += sprintf(aq + aqn, "%s[%u, %.3f]", aqn ? ", " : "", R.t0, R.foff);   /* frame start, Hz at lock */
            if ((R.sync == 2) != prev_sync && evn < 4000) { evn += sprintf(ev + evn, "%s[%d, %d]", evn ? ", " : "", (int)R.nraw, R.sync == 2); prev_sync = R.sync == 2; }
        }
        double ms = (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC;
        printf("{\"mode\": \"%s\", \"npackets\": %d, \"first_packet_s\": %s%.3f, \"snr_est\": %.2f, \"foff\": %.2f, \"sync_lost\": %d, "
               "\"ldpc_iters_mean\": %.2f, \"ldpc_bad\": %d, \"cpu_ms\": %.1f, \"sync_events\": [%s], \"acq\": [%s], \"text\": \"",
               m->name, npk, "", npk ? pkt_at[0] / 8000.0 : -1.0, ns ? snr / ns : 0, ns ? foff / ns : 0, R.sync_lost, nfr ? (double)it / nfr : 0, bad, ms, ev, aq);
        for (char *t = R.text; *t; t++) { if (*t == '"' || *t == '\\') putchar('\\'); if ((unsigned char)*t < 32) { printf("\\u%04x", *t); continue; } putchar(*t); }
        printf("\", \"packets\": [");
        for (int i = 0; i < npk; i++) printf("%s\"%s\"", i ? ", " : "", pk[i]);
        printf("], \"reliable_text_rx\": [");
        for (int i = 0; i < nrt; i++) printf("%s\"%s\"", i ? ", " : "", rts[i]);
        printf("]}\n");
        if (usedec) wrwav(argv[5], spk, nspk);
        return 0;
    }
    return 2;
}
