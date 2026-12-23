/* Host: the PTT voice chain of franken2 (8 kHz speech -> own vocoder encode -> dv_tx frames -> dv_mod 24 kHz audio).
 * Usage: voxtx MODE(dmr|p25|nxdn|ysf|m17) MIC8k.wav OUT24k.wav   (then voxdec OUT24k.wav speech.wav)
 * build: gcc -O2 -fno-tree-loop-distribute-patterns -DVOXOWN_AMBE2=1 -I../../common voxtx.c
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/dv_tx.h"
#include "../../../tools/vox_own/mod/voxown_mod.c"
static uint8_t mem[1 << 17]; static int16_t aud[24000 * 60]; static int na;
static void out(void *c, int16_t s) { (void)c; if (na < (int)(sizeof aud / 2)) aud[na++] = s; }
int main(int argc, char **argv)
{
    const struct voxown_exports *x = &mod_exports; x->init(mem, sizeof mem);
    int mode = !strcmp(argv[1], "p25") ? DV_MODE_P25 : !strcmp(argv[1], "nxdn") ? DV_MODE_NXDN : !strcmp(argv[1], "ysf") ? DV_MODE_YSF : !strcmp(argv[1], "m17") ? DV_MODE_M17 : DV_MODE_DMR;
    int codec = mode == DV_MODE_P25 ? DV_VC_IMBE_144 : mode == DV_MODE_YSF ? DV_VC_AMBE2_49 : mode == DV_MODE_M17 ? DV_VC_C2_3200 : DV_VC_AMBE2_72;
    int fb = codec == DV_VC_IMBE_144 ? 144 : codec == DV_VC_AMBE2_49 ? 49 : codec == DV_VC_C2_3200 ? 8 : 72;   /* C2: 8 packed bytes */
    int per = mode == DV_MODE_P25 ? 9 : mode == DV_MODE_DMR ? 3 : mode == DV_MODE_NXDN ? 4 : mode == DV_MODE_M17 ? 2 : 5;
    FILE *f = fopen(argv[2], "rb"); uint8_t h[44]; fread(h, 1, 44, f); static int16_t pcm[8000 * 60]; int np = (int)fread(pcm, 2, sizeof pcm / 2, f); fclose(f);
    static struct dv_txframe F; struct dv_tx T; struct dv_mod M; dv_mod_init(&M, mode, out, 0);
    for (int i = 0; i < 4800; i++) out(0, 0);
    if (mode == DV_MODE_DMR) { dv_tx_dmr_begin(&T, 1, 1234567, 9); dv_tx_dmr_lc(&T, 0, &F); dv_mod_txframe(&M, &F); }
    if (mode == DV_MODE_P25) dv_tx_p25_begin(&T, 0x293, 1234567, 9);
    if (mode == DV_MODE_NXDN) dv_tx_nxdn_begin(&T, 1, 1, 9);
    if (mode == DV_MODE_YSF) { dv_tx_ysf_begin(&T, "N0CALL", "ALL"); dv_tx_ysf_hdr(&T, 0, &F); dv_mod_txframe(&M, &F); }
    if (mode == DV_MODE_M17) { dv_tx_m17_begin(&T, "N0CALL", "ALL", 0); dv_tx_m17_lsf(&T, &F); dv_mod_txframe(&M, &F); }
    x->reset(mem, codec);
    static uint8_t vb[1296]; const uint8_t *vp[9]; for (int i = 0; i < 9; i++) vp[i] = vb + fb * i;
    int nv = 0, nf = 0;
    for (int s = 0; s + 160 <= np; s += 160) {
        if (x->encode(mem, codec, pcm + s, 160, vb + fb * nv, 144) <= 0) continue;
        if (++nv < per) continue;
        nv = 0; nf++;
        if (mode == DV_MODE_DMR) dv_tx_dmr_voice(&T, vb, &F); else if (mode == DV_MODE_P25) dv_tx_p25_ldu(&T, vp, &F);
        else if (mode == DV_MODE_NXDN) dv_tx_nxdn_voice(&T, vb, &F); else if (mode == DV_MODE_M17) dv_tx_m17_stream(&T, vb, 0, &F);
        else dv_tx_ysf_voice(&T, vp, &F);
        dv_mod_txframe(&M, &F);
    }
    if (mode == DV_MODE_DMR) { dv_tx_dmr_lc(&T, 1, &F); dv_mod_txframe(&M, &F); }
    if (mode == DV_MODE_YSF) { dv_tx_ysf_hdr(&T, 1, &F); dv_mod_txframe(&M, &F); }
    if (mode == DV_MODE_M17) { dv_tx_m17_stream(&T, 0, 1, &F); dv_mod_txframe(&M, &F); }
    dv_mod_flush(&M); for (int i = 0; i < 4800; i++) out(0, 0);
    for (int i = 0; i < na; i++) { int v = aud[i] * 3; aud[i] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v); }
    FILE *w = fopen(argv[3], "wb"); uint32_t ds = (uint32_t)na * 2, hh[11] = { 0x46464952, 36 + ds, 0x45564157, 0x20746d66, 16, 0x00010001, 24000, 48000, 0x00100002, 0x61746164, ds };
    fwrite(hh, 4, 11, w); fwrite(aud, 2, (size_t)na, w); fclose(w);
    printf("%d air frames\n", nf); return 0;
}
