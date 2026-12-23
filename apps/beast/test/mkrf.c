/* mkrf: a 12 kHz mono WAV with three RF stations for the IS -> RF emulator test (plan 2026-12-21 Task 9):
 *   N0LOC-7  direct                 (gated to)
 *   N0HOP-5  via N0DIG*,WIDE2-1     one hop (gated to)
 *   N0FAR-3  via N0DG1*,N0DG2*      two hops (not gated to)
 * each twice, 3 s apart.   gcc -O2 -o mkrf mkrf.c -lm && ./mkrf rf.wav */
#include <stdio.h>
#include <string.h>
#include "../afsk1200.h"
#include "../aprs_tx.h"
#define FS 12000
static short buf[FS * 40]; static int nb;
static void out(void *u, int16_t s) { (void)u; if (nb < (int)(sizeof buf / 2)) buf[nb++] = s; }
static void gap(double s) { for (int i = 0; i < (int)(s * FS); i++) out(0, 0); }
static void pkt(struct tx_mod *m, const char *src, const char *path, int used, const char *info)
{
    uint8_t f[200]; int n = tx_frame(f, sizeof f, src, "APRS", path, (const uint8_t *)info, (int)strlen(info));
    for (int i = 0; i < used; i++) f[14 + 7 * i + 6] |= 0x80;      /* h bit: repeated by that via */
    tx_packet(m, f, n, 300, out, 0);
}
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: mkrf OUT.wav\n"); return 2; }
    struct tx_mod m; tx_mod_init(&m, FS, 12000);
    gap(1);
    for (int r = 0; r < 2; r++) {
        pkt(&m, "N0LOC-7", "", 0, "!3443.00N/08634.00W-local station"); gap(3);
        pkt(&m, "N0HOP-5", "N0DIG,WIDE2-1", 1, "!3444.00N/08636.00W>one hop"); gap(3);
        pkt(&m, "N0FAR-3", "N0DG1,N0DG2", 2, "!3445.00N/08637.00W>two hops"); gap(3);
    }
    FILE *w = fopen(argv[1], "wb"); if (!w) return 1;
    unsigned d = (unsigned)nb * 2, r = 36 + d, fs = FS, br = FS * 2, l = 16; unsigned short h1[] = { 1, 1 }, h2[] = { 2, 16 };
    fwrite("RIFF", 1, 4, w); fwrite(&r, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); fwrite(&l, 4, 1, w); fwrite(h1, 2, 2, w);
    fwrite(&fs, 4, 1, w); fwrite(&br, 4, 1, w); fwrite(h2, 2, 2, w); fwrite("data", 1, 4, w); fwrite(&d, 4, 1, w);
    fwrite(buf, 2, nb, w); fclose(w);
    printf("mkrf: %s %.1f s\n", argv[1], nb / (double)FS);
    return 0;
}
