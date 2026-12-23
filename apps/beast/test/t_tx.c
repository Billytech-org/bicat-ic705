/* TX loopback: frames -> AFSK (8 kHz) -> our decoder + parser; also writes tx_test.wav for Dire Wolf's atest. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#define BM_NSLICE 9
#include "../afsk1200.h"
#include "../aprs_parse.h"
#include "../aprs_tx.h"
static short buf[8000 * 60]; static int nb;
static void out(void *u, int16_t s) { (void)u; if (nb < (int)(sizeof buf / 2)) buf[nb++] = s; }
static int got;
static void on(void *u, const uint8_t *f, int n, int s, int fx)
{
    (void)u; (void)s; struct aprs_pkt k; aprs_parse(f, n, &k); got++;
    printf("  rx %s>%s [%s]%s", k.src.c, k.dst.c, aprs_type_name[k.type], fx ? " repaired" : "");
    if (k.has_pos) printf(" %.6f %.6f", k.lat / 1e6, k.lon / 1e6);
    if (k.has_course) printf(" crs %d", k.course); if (k.has_speed) printf(" %.1f km/h", k.speed_kmh); if (k.has_alt) printf(" alt %d m", k.alt_m);
    if (k.type == AT_MSG) printf(" to %s {%s}: %.*s", k.name, k.msgno, k.textlen, k.text);
    printf("\n");
}
int main(void)
{
    struct tx_mod m; tx_mod_init(&m, 8000, 12000);
    uint8_t f[300]; char info[200]; int n, sent = 0;
    for (int i = 0; i < 4000; i++) out(0, 0);
    n = tx_pos_plain(info, 34730000, -86586000, '/', '>', 88, 36, 190, " BillyBEAST test", 0);
    n = tx_frame(f, sizeof f, "N0CALL-9", "APZBST", "WIDE1-1,WIDE2-1", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0); sent++;
    printf("tx %s\n", info);
    for (int i = 0; i < 4000; i++) out(0, 0);
    n = tx_pos_comp(info, 34730000, -86586000, '/', '>', 88, 36.0f, 190, " compressed", 0);
    n = tx_frame(f, sizeof f, "N0CALL-9", "APZBST", "WIDE1-1", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0); sent++;
    printf("tx %s\n", info);
    for (int i = 0; i < 4000; i++) out(0, 0);
    strcpy(info, ":KB1XYZ-9 :Hello from BillyBEAST{17"); n = (int)strlen(info);
    n = tx_frame(f, sizeof f, "N0CALL-9", "APZBST", "WIDE2-1", (uint8_t *)info, n); tx_packet(&m, f, n, 300, out, 0); sent++;
    printf("tx %s\n", info);
    for (int i = 0; i < 4000; i++) out(0, 0);
    static struct bm_modem M; bm_init(&M, 8000, on, 0);
    for (int i = 0; i < nb; i++) bm_sample(&M, buf[i] / 32768.0f);
    FILE *w = fopen("tx_test.wav", "wb"); unsigned d = (unsigned)nb * 2, r = 36 + d, fs = 8000, br = 16000; unsigned short h1[] = { 1, 1 }, h2[] = { 2, 16 }; unsigned l = 16;
    fwrite("RIFF", 1, 4, w); fwrite(&r, 4, 1, w); fwrite("WAVEfmt ", 1, 8, w); fwrite(&l, 4, 1, w); fwrite(h1, 2, 2, w); fwrite(&fs, 4, 1, w); fwrite(&br, 4, 1, w); fwrite(h2, 2, 2, w);
    fwrite("data", 1, 4, w); fwrite(&d, 4, 1, w); fwrite(buf, 2, nb, w); fclose(w);
    printf("loopback: %d of %d decoded; tx_test.wav %.1f s\n", got, sent, nb / 8000.0);
    /* SmartBeaconing: a drive: parked 5 min, town 40 km/h with a right turn, highway 110 km/h */
    struct sb_cfg c = sb_default(); struct sb_state s = { 0, -1, 0 }; int beacons = 0; float kmh; int crs;
    for (int t = 0; t < 1800; t++) {
        if (t < 300) { kmh = 0; crs = -1; } else if (t < 900) { kmh = 40; crs = t < 600 ? 90 : 180; } else { kmh = 110; crs = 180; }
        if (sb_check(&c, &s, (uint32_t)t * 1000, kmh, crs)) { sb_sent(&s, (uint32_t)t * 1000, crs); beacons++; printf("  beacon t=%4d s  %3.0f km/h  course %d\n", t, kmh, crs); }
    }
    printf("smartbeaconing: %d beacons in 30 min\n", beacons);
    return got == sent ? 0 : 1;
}
