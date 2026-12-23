/* symgen: a WAV (8 kHz) of 40 APRS position reports around 33.5186 N 86.8104 W, each with another symbol
 * (primary, alternate, overlays, one compressed overlay) - stimulus for the map's symbol test on the emulator.
 *   gcc -O2 -o symgen symgen.c -lm && ./symgen sym_test.wav   (also decodes it back with BEAST's decoder) */
#include <stdio.h>
#include <string.h>
#include <math.h>
#define BM_NSLICE 9
#include "../afsk1200.h"
#include "../aprs_parse.h"
#include "../aprs_tx.h"
static short buf[8000 * 120]; static int nb;
static void out(void *u, int16_t s) { (void)u; if (nb < (int)(sizeof buf / 2)) buf[nb++] = s; }
static int got;
static void on(void *u, const uint8_t *f, int n, int s, int fx) { (void)u; (void)s; (void)fx; struct aprs_pkt k; aprs_parse(f, n, &k); if (k.has_pos) got++; }
static const char *SYM[40] = { "/>", "/k", "/-", "/_", "/#", "/r", "/[", "/O", "/^", "/s", "/a", "/f", "/u", "/b", "/h", "/y",
    "/'", "/U", "/<", "/v", "\\>", "E>", "\\#", "I#", "L&", "\\0", "E0", "\\j", "Hh", "\\9", "\\n", "\\a", "Ay", "\\k", "Tu", "\\s",
    "\\^", "R^", "\\[", "S[" };
int main(int argc, char **argv)
{
    struct tx_mod m; tx_mod_init(&m, 8000, 12000);
    uint8_t f[300]; char info[200], call[10];
    for (int i = 0; i < 4000; i++) out(0, 0);
    for (int i = 0; i < 40; i++) {
        int r = i / 8, c = i % 8;
        int32_t la = 33518600 + (2 - r) * 8000, lo = -86810400 + (c - 4) * 12000 + 6000;
        int n = i == 39 ? tx_pos_comp(info, la, lo, SYM[i][0], SYM[i][1], -1, 0, -9999, 0, 0)
                        : tx_pos_plain(info, la, lo, SYM[i][0], SYM[i][1], -1, -1, -9999, 0, 0);
        snprintf(call, sizeof call, "TEST%02d", i + 1);
        n = tx_frame(f, sizeof f, call, "APZBST", "", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0);
        for (int k = 0; k < 2400; k++) out(0, 0);
    }
    for (int i = 0; i < 4000; i++) out(0, 0);
    static struct bm_modem dm; bm_init(&dm, 8000, on, 0); for (int i = 0; i < nb; i++) bm_sample(&dm, buf[i] / 32768.0f);
    printf("%d packets, %.1f s, decoded back %d\n", 40, nb / 8000.0, got);
    FILE *w = fopen(argc > 1 ? argv[1] : "sym_test.wav", "wb"); unsigned d = (unsigned)nb * 2, rr = 36 + d, fs = 8000, br = 16000; unsigned short h1[] = { 1, 1 }, h2[] = { 2, 16 }; unsigned l = 16;
    fwrite("RIFF", 1, 4, w); fwrite(&rr, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); fwrite(&l, 4, 1, w); fwrite(h1, 2, 2, w); fwrite(&fs, 4, 1, w); fwrite(&br, 4, 1, w); fwrite(h2, 2, 2, w);
    fwrite("data", 1, 4, w); fwrite(&d, 4, 1, w); fwrite(buf, 2, (size_t)nb, w); fclose(w);
    return got == 40 ? 0 : 1;
}
