/* featgen: a WAV (8 kHz) of packets that exercise BillyBEAST's APRS extras (beastx.h) on the emulator, for MYCALL N0CALL:
 * a message to me (alert + ack), ?APRSP / ?APRSD / ?APRS? queries, a WIDE1-1 packet with a voice frequency (fill-in digi,
 * card, proximity alert), telemetry with PARM / UNIT / EQNS.   gcc -O2 -o featgen featgen.c -lm && ./featgen feat.wav */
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
static void on(void *u, const uint8_t *f, int n, int s, int fx) { (void)u; (void)s; (void)fx; struct aprs_pkt k; if (aprs_parse(f, n, &k)) got++; }
static const char *P[][3] = {
    { "TEST05", "", "!3331.10N/08648.70W_telemetry test" },
    { "TEST05", "", "T#005,199,000,255,073,123,01101001" },
    { "TEST05", "", ":TEST05   :PARM.Batt,Temp,Light,Spare,Hum" },
    { "TEST05", "", ":TEST05   :UNIT.V,C,lx,x,%" },
    { "TEST05", "", ":TEST05   :EQNS.0,0.075,0,0,0.5,-40,0,1,0,0,1,0,0,1,0" },
    { "TEST04", "WIDE1-1,WIDE2-1", "!3331.40N/08648.40Wr146.940MHz T100 -060 club repeater" },
    { "TEST01", "", ":N0CALL   :hello from TEST01{12" },
    { "TEST02", "", ":N0CALL   :?APRSP{13" },
    { "TEST03", "", ":N0CALL   :?APRSD{14" },
    { "TEST06", "", "?APRS?" },
};
int main(int argc, char **argv)
{
    struct tx_mod m; tx_mod_init(&m, 8000, 12000); uint8_t f[300];
    for (int i = 0; i < 4000; i++) out(0, 0);
    int np = (int)(sizeof P / sizeof P[0]);
    for (int i = 0; i < np; i++) {
        int n = tx_frame(f, sizeof f, P[i][0], "APZBST", P[i][1], (const uint8_t *)P[i][2], (int)strlen(P[i][2]));
        tx_packet(&m, f, n, 300, out, 0);
        for (int k = 0; k < 16000; k++) out(0, 0);                 /* 2 s apart: room for BEAST's answers */
    }
    for (int i = 0; i < 8000; i++) out(0, 0);
    static struct bm_modem dm; bm_init(&dm, 8000, on, 0); for (int i = 0; i < nb; i++) bm_sample(&dm, buf[i] / 32768.0f);
    printf("%d packets, %.1f s, decoded back %d\n", np, nb / 8000.0, got);
    FILE *w = fopen(argc > 1 ? argv[1] : "feat.wav", "wb"); unsigned d = (unsigned)nb * 2, rr = 36 + d, fs = 8000, br = 16000; unsigned short h1[] = { 1, 1 }, h2[] = { 2, 16 }; unsigned l = 16;
    fwrite("RIFF", 1, 4, w); fwrite(&rr, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); fwrite(&l, 4, 1, w); fwrite(h1, 2, 2, w); fwrite(&fs, 4, 1, w); fwrite(&br, 4, 1, w); fwrite(h2, 2, 2, w);
    fwrite("data", 1, 4, w); fwrite(&d, 4, 1, w); fwrite(buf, 2, (size_t)nb, w); fclose(w);
    return got == np ? 0 : 1;
}
