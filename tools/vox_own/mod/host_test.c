/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of the module's export table (same source as the .MOD): decode golden air frames through
 * voxown_exports and write raw PCM; also pack a frame file for VOXPLAY ("VXF1", codec, nbits, nframes, packed bits). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voxown_mod.c"
static uint8_t mem[1 << 17];
int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "host_test codec(144|72|49) frames.txt col out.pcm [out.vxf]\n"); return 2; }
    int nb = atoi(argv[1]), col = atoi(argv[3]);
    int codec = nb == 144 ? DV_VC_IMBE_144 : nb == 72 ? DV_VC_AMBE2_72 : DV_VC_AMBE2_49;
    const struct voxown_exports *x = &mod_exports;
    if (x->init(mem, sizeof mem)) { fprintf(stderr, "state %u too big\n", x->state_size); return 1; }
    FILE *f = fopen(argv[2], "r"), *o = fopen(argv[4], "wb"), *v = argc > 5 ? fopen(argv[5], "wb") : NULL;
    char line[512]; int nf = 0; static uint8_t packed[1 << 20]; int pk = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char *t = strtok(line, " \t\n"); for (int c = 0; c < col && t; c++) t = strtok(NULL, " \t\n");
        if (!t) continue;
        uint8_t bits[144]; int k = 0;
        for (char *p = t; *p && k < nb; p++) { int d = *p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10; for (int i = 3; i >= 0 && k < nb; i--) bits[k++] = (uint8_t)(d >> i & 1); }
        int16_t pcm[480]; int n = x->decode(mem, codec, bits, nb, pcm, 480);
        fwrite(pcm, 2, (size_t)n, o); nf++;
        for (int i = 0; i < (nb + 7) / 8; i++) { int b = 0; for (int j = 0; j < 8; j++) b = b << 1 | (8 * i + j < nb ? bits[8 * i + j] : 0); packed[pk++] = (uint8_t)b; }
    }
    if (v) { uint32_t h[4] = { 0x31465856u, (uint32_t)codec, (uint32_t)nb, (uint32_t)nf }; fwrite(h, 4, 4, v); fwrite(packed, 1, (size_t)pk, v); fclose(v); }
    fclose(o); printf("%d frames, state_size %u, codecs 0x%x, %s\n", nf, x->state_size, x->codecs(), x->version);
    return 0;
}
