/* HF packet (300 Bd, 1600 / 1800 Hz) loopback: our modulator -> noise -> our demodulator; writes hf300.wav (8 kHz) */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#define BM_NSLICE 9
#include "../afsk1200.h"
#include "../aprs_parse.h"
#include "../aprs_tx.h"
static short buf[8000 * 200]; static int nb;
static void out(void *u, int16_t s) { (void)u; if (nb < (int)(sizeof buf / 2)) buf[nb++] = s; }
static int got;
static void on(void *u, const uint8_t *f, int n, int s, int fx) { (void)u; (void)s; (void)fx; struct aprs_pkt k; if (aprs_parse(f, n, &k)) got++; }
int main(int argc, char **argv)
{
    float snr_db = argc > 1 ? (float)atof(argv[1]) : 20;
    tx_set_hf(1); struct tx_mod m; tx_mod_init(&m, 8000, 9000); uint8_t f[300]; char info[120], call[10];
    for (int i = 0; i < 4000; i++) out(0, 0);
    for (int i = 0; i < 20; i++) {
        int n = tx_pos_plain(info, 33500000 + i * 1000, -86800000, '/', '>', -1, -1, -9999, " HF 300 baud test", 0);
        snprintf(call, sizeof call, "TEST%02d", i + 1);
        n = tx_frame(f, sizeof f, call, "APZBST", "", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0);
        for (int k = 0; k < 4000; k++) out(0, 0);
    }
    float sig = 0; for (int i = 0; i < nb; i++) sig += (float)buf[i] * buf[i]; sig /= nb;
    float nz = sqrtf(sig / powf(10, snr_db / 10)); srand(1);
    for (int i = 0; i < nb; i++) { float g = 0; for (int k = 0; k < 12; k++) g += rand() / (float)RAND_MAX; buf[i] = (short)fmaxf(-32767, fminf(32767, buf[i] + nz * (g - 6))); }
    struct bm_cfg c = bm_cfg_hf300(); static struct bm_modem dm; bm_init_cfg(&dm, 8000, on, 0, &c);
    for (int i = 0; i < nb; i++) bm_sample(&dm, buf[i] / 32768.0f);
    printf("HF 300 Bd, SNR %.0f dB (in 4 kHz): %d of 20 decoded\n", snr_db, got);
    FILE *w = fopen("hf300.wav", "wb"); unsigned d = (unsigned)nb * 2, rr = 36 + d, fs = 8000, br = 16000; unsigned short h1[] = { 1, 1 }, h2[] = { 2, 16 }; unsigned l = 16;
    fwrite("RIFF", 1, 4, w); fwrite(&rr, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); fwrite(&l, 4, 1, w); fwrite(h1, 2, 2, w); fwrite(&fs, 4, 1, w); fwrite(&br, 4, 1, w); fwrite(h2, 2, 2, w);
    fwrite("data", 1, 4, w); fwrite(&d, 4, 1, w); fwrite(buf, 2, (size_t)nb, w); fclose(w);
    return got >= 18 ? 0 : 1;
}
