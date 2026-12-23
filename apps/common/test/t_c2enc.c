/* c2enc against libcodec2's encoder: encode the same speech, compare the bit files frame by frame (and field by
 * field for 3200).  t_c2enc 3200|1300 speech.raw ref.bit */
#include <stdio.h>
#include <stdlib.h>
#include "../c2enc.h"
static struct c2enc E;
int main(int argc, char **argv)
{
    int r3200 = atoi(argv[1]) == 3200, ns = r3200 ? 160 : 320, nb = r3200 ? 8 : 7, nbits = r3200 ? 64 : 52;
    FILE *fs = fopen(argv[2], "rb"), *fr = fopen(argv[3], "rb"); int16_t pcm[320]; uint8_t a[8], b[8];
    int nf = 0, same = 0, bitdiff = 0; c2enc_init(&E);
    while (fread(pcm, 2, ns, fs) == (size_t)ns && fread(b, 1, nb, fr) == (size_t)nb) {
        (r3200 ? c2enc_3200 : c2enc_1300)(&E, pcm, a);
        int d = 0; for (int i = 0; i < nbits; i++) d += (a[i >> 3] >> (7 - (i & 7)) & 1) != (b[i >> 3] >> (7 - (i & 7)) & 1);
        nf++; if (!d) same++; bitdiff += d;
        if (d && getenv("V") && nf < 400) { printf("frame %d:", nf); for (int i = 0; i < nb; i++) printf(" %02x/%02x", a[i], b[i]); printf("\n"); }
    }
    printf("%d frames: %d identical (%.1f %%), %d bits differ of %d (%.3f %%)\n", nf, same, 100.0 * same / nf, bitdiff, nf * nbits, 100.0 * bitdiff / (nf * nbits));
    return 0;
}
