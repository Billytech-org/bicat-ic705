/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of the module's Codec 2 3200 path (same source as the .MOD): packed frames (hex per line) through
 * voxown_exports.decode -> raw PCM; and speech (raw s16) through .encode -> hex frames.
 *   host_test_c2 dec FRAMES.hex OUT.raw  |  host_test_c2 enc IN.raw OUT.hex */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voxown_mod.c"
static uint8_t mem[1 << 17];
int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    const struct voxown_exports *x = &mod_exports;
    if (x->init(mem, sizeof mem) || !((x->codecs() >> DV_VC_C2_3200) & 1)) { fprintf(stderr, "init / codec mask\n"); return 1; }
    x->reset(mem, DV_VC_C2_3200);
    FILE *f = fopen(argv[2], "rb"), *o = fopen(argv[3], "wb"); int nf = 0;
    if (!strcmp(argv[1], "dec")) {
        char line[64];
        while (fgets(line, sizeof line, f)) {
            uint8_t b[8]; if (strlen(line) < 16) continue;
            for (int i = 0; i < 8; i++) { unsigned v; sscanf(line + 2 * i, "%2x", &v); b[i] = (uint8_t)v; }
            int16_t pcm[160]; int n = x->decode(mem, DV_VC_C2_3200, b, 64, pcm, 160);
            if (n != 160) return 3;
            fwrite(pcm, 2, 160, o); nf++;
        }
    } else {
        int16_t pcm[160];
        while (fread(pcm, 2, 160, f) == 160) {
            uint8_t b[8]; if (x->encode(mem, DV_VC_C2_3200, pcm, 160, b, 64) != 64) return 4;
            for (int i = 0; i < 8; i++) fprintf(o, "%02x", b[i]);
            fprintf(o, "\n"); nf++;
        }
    }
    fclose(o); printf("%d frames, state_size %u, codecs 0x%x, %s\n", nf, x->state_size, x->codecs(), x->version);
    return 0;
}
