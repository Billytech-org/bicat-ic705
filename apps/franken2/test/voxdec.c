/* Host: WAV (24 kHz FM-D audio) -> dv_rx -> voice frames -> the own vocoder module (host build of the same source,
 * tools/vox_own/mod/voxown_mod.c) -> 8 kHz PCM WAV. For checking the emulator's speaker and TX recordings.
 * build: gcc -O2 -fno-tree-loop-distribute-patterns (the module defines its own memset; without the flag gcc turns
 *        it into a call to itself on the host) -DVOXOWN_AMBE2=1 -I../../common voxdec.c
 * Usage: voxdec IN.wav OUT.wav     SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/dv_rx.h"
#include "../../../tools/vox_own/mod/voxown_mod.c"
static uint8_t mem[1 << 17]; static int16_t out[8000 * 120]; static int no; static int last_mode, nvf[8];
static void on_voice(void *c, int mode, const uint8_t *bits, int nbits)
{
    (void)c; const struct voxown_exports *x = &mod_exports; int codec = dv_voice_codec(mode, nbits);
    if (!((x->codecs() >> codec) & 1)) return;
    if ((mode & 15) != last_mode) { x->reset(mem, codec); last_mode = mode & 15; }
    int16_t pcm[480]; int n = x->decode(mem, codec, bits, nbits, pcm, 480);
    nvf[mode & 7]++;
    for (int i = 0; i < n && no < (int)(sizeof out / 2); i++) out[no++] = pcm[i];
}
int main(int argc, char **argv)
{
    static struct dv_rx rx; static struct dv_voice_sink vs = { 0, on_voice };
    mod_exports.init(mem, sizeof mem);
    FILE *fp = fopen(argv[1], "rb"); uint8_t h[44]; if (!fp || fread(h, 1, 44, fp) != 44) return 1;
    int rate = h[24] | h[25] << 8 | h[26] << 16;
    dv_rx_init(&rx, rate); rx.voice = &vs;
    int16_t s[4096]; size_t k; while ((k = fread(s, 2, 4096, fp)) > 0) dv_rx_process(&rx, s, (int)k);
    FILE *w = fopen(argv[2], "wb"); uint32_t ds = (uint32_t)no * 2, hh[11] = { 0x46464952, 36 + ds, 0x45564157, 0x20746d66, 16, 0x00010001, 8000, 16000, 0x00100002, 0x61746164, ds };
    fwrite(hh, 4, 11, w); fwrite(out, 2, (size_t)no, w); fclose(w);
    printf("voice frames: dmr %d p25 %d nxdn %d ysf %d m17 %d -> %.1f s of speech\n", nvf[1], nvf[2], nvf[3], nvf[4], nvf[5], no / 8000.0);
    return 0;
}
