/* TX loopback host test: a test call per mode -> dv_tx framing -> dv_mod 4FSK audio (24 kHz WAV) -> dv_rx; prints the
 * frames and ID lines the receiver got back. Usage: txloop OUTDIR   (writes OUTDIR/tx_<mode>.wav)
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/dv_rx.h"
static int16_t aud[24000 * 8]; static int na;
static void out(void *c, int16_t s) { (void)c; if (na < (int)(sizeof aud / 2)) aud[na++] = (int16_t)(s * 2.7f > 32000 ? 32000 : s * 2.7f < -32000 ? -32000 : s * 2.7f); }
static struct dv_mod M;
static void emit(void *c, const struct dv_txframe *f) { (void)c; dv_mod_txframe(&M, f); }
static int nf, nid; static char ids[256];
static void on_frame(void *c, const struct dv_frame *f) { (void)c; (void)f; nf++; }
static void on_id(void *c, const struct dv_idline *l) { (void)c; char t[64]; if (l->numeric) sprintf(t, " %u>%u", l->src, l->dst); else sprintf(t, " %s>%s", l->src_call, l->dst_call); if (strlen(ids) < 200) strcat(ids, t); nid++; }
int main(int argc, char **argv)
{
    static const char *mn[] = { "", "dmr", "p25", "nxdn", "ysf", "m17" };
    static const int nv[] = { 0, 12, 4, 8, 6, 12 }, expect_extra[] = { 0, 5, 4, 4, 4, 5 };   /* setup + release (dv_tx_setup / _release); our receiver drops the repeated NXDN TX_REL after the call ends and reports no M17 preamble */
    struct dv_txparam p = { 1, 0x293, 1, 0, 1234567, 9, "N0CALL", "ALL" };
    static struct dv_txframe f; static struct dv_rx rx;
    for (int mode = 1; mode <= 5; mode++) {
        na = 0; for (int i = 0; i < 7200; i++) aud[na++] = 0;
        dv_mod_init(&M, mode, out, 0);
        dv_tx_test_call(mode, &p, nv[mode], &f, emit, 0); dv_mod_flush(&M);
        for (int i = 0; i < 7200; i++) aud[na++] = 0;
        char fn[512]; snprintf(fn, sizeof fn, "%s/tx_%s.wav", argc > 1 ? argv[1] : ".", mn[mode]);
        FILE *w = fopen(fn, "wb"); uint32_t ds = (uint32_t)na * 2, h[11] = { 0x46464952, 36 + ds, 0x45564157, 0x20746d66, 16, 0x00010001, 24000, 48000, 0x00100002, 0x61746164, ds };
        fwrite(h, 4, 11, w); fwrite(aud, 2, (size_t)na, w); fclose(w);
        dv_rx_init(&rx, 24000); rx.sink.frame = on_frame; rx.sink.idline = on_id; nf = nid = 0; ids[0] = 0;
        dv_rx_process(&rx, aud, na); dv_rx_flush(&rx);
        printf("%-4s sent %2d frames, received %2d, IDs%s\n", mn[mode], nv[mode] + expect_extra[mode], nf, ids);
    }
    return 0;
}
