/* c2dec against libcodec2's 3200 decoder: decode the same bit file, compare.  t_c2dec enc.bit ref.raw [out.raw] */
#include <stdio.h>
#include <math.h>
#include "../c2dec.h"
static struct c2dec D;
int main(int argc, char **argv)
{
    FILE *fb = fopen(argv[1], "rb"), *fr = fopen(argv[2], "rb"), *fo = argc > 3 ? fopen(argv[3], "wb") : 0;
    uint8_t b[8]; int16_t o[160], r[160]; double es = 0, en = 0, worst = 1e9; int nf = 0;
    c2dec_init(&D);
    while (fread(b, 1, 8, fb) == 8 && fread(r, 2, 160, fr) == 160) {
        c2dec_3200(&D, b, o); if (fo) fwrite(o, 2, 160, fo);
        double s = 0, n = 0; for (int i = 0; i < 160; i++) { s += (double)r[i] * r[i]; n += (double)(o[i] - r[i]) * (o[i] - r[i]); }
        es += s; en += n; nf++; if (s > 1e6 * 160) { double q = 10 * log10(s / (n + 1e-9)); if (q < worst) worst = q; }
    }
    printf("%d packets: SNR ours vs libcodec2 %.1f dB (worst loud packet %.1f dB)\n", nf, 10 * log10(es / (en + 1e-9)), worst);
    return 0;
}
