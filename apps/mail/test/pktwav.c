/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * A generated packet channel for MAIL's tests (N0 calls only): five AX.25 frames as 1200 Bd AFSK, made with
 * BillyBEAST's modulator (apps/beast/aprs_tx.h) and ax25.h, 1.5 s apart, with a little noise, 48 kHz mono WAV:
 *   1 UI     N0MAIL > N0TEST    "you have mail"                      -> inbox: UI frame
 *   2 I      N0MAIL > N0OTHR    "SP N0TEST @ N0MAIL ..."              -> inbox: heard for you at N0MAIL
 *   3 SABM   N0FRND > N0TEST                                        -> inbox: connect attempt (MAIL does not answer)
 *   4 I      N0FRND > N0TEST   "Hi, are you on? de N0FRND"          -> inbox: text from N0FRND
 *   5 UI     N0MAIL > BEACON    "N0MAIL mailbox ..."                  -> monitor only
 * Then it decodes its own audio (48 kHz -> 8 kHz, BEAST's receiver, MAIL's classifier) and checks the five results.
 *   gcc -O2 -Wall -I../../common -o pktwav pktwav.c && ./pktwav OUT.wav          (exit 1 if a frame is not right) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BM_MINFRAME 17                       /* SABM / UA / RR without digipeaters are 17 bytes with the FCS */
#include "../../beast/afsk1200.h"
#include "../../beast/aprs_tx.h"
#include "../mailrx.h"

#define FS 48000
static int16_t *pcm; static int npcm, cap;
static uint32_t rs = 7;
static void put(void *u, int16_t v) { (void)u; if (npcm < cap) { rs = rs * 1103515245u + 12345u; int n = (int)((rs >> 16) % 801) - 400; int x = v + n; pcm[npcm++] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); } }
static void silence(int ms) { for (int i = 0; i < FS / 1000 * ms; i++) put(0, 0); }
static int frame(uint8_t *o, const char *src, const char *dst, uint8_t ctl, const char *info)
{
    struct ax25_addr s, d; ax25_call(&s, src); ax25_call(&d, dst);
    int pid = (ctl & 1) == 0 || ctl == AX_UI ? AX_PID_NONE : -1;
    return ax25_build(o, AX25_MAXFRAME, &d, &s, 0, 0, 1, ctl, pid, (const uint8_t *)info, info ? (int)strlen(info) : 0);
}
static struct mrx M; static int got[8], ngot; static char seen[8][120];
static void on_frame(void *u, const uint8_t *f, int n, int sl, int fx)
{
    (void)u; (void)sl; (void)fx; struct ax25_frame fr; if (!ax25_parse(f, n, &fr) || ngot >= 8) return;
    ax25_describe(seen[ngot], &fr); got[ngot] = mrx_classify(&M, &fr, 1000u + (uint32_t)ngot); ngot++;
}
int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: pktwav OUT.wav\n"); return 2; }
    cap = FS * 30; pcm = malloc(sizeof *pcm * (size_t)cap);
    static const struct { const char *src, *dst; uint8_t ctl; const char *info; int want; } F[5] = {
        { "N0MAIL", "N0TEST", AX_UI, "N0TEST: you have 2 new messages on N0MAIL. 73", MRX_UI },
        { "N0MAIL", "N0OTHR", 0 << 1 | 0 << 5, "SP N0TEST @ N0MAIL\rSubject: Field day plans\rMeet at the park at 0900. 73 de N0OTHR\r", MRX_HEARD },
        { "N0FRND", "N0TEST", AX_SABM | AX_PF, 0, MRX_TRIED },
        { "N0FRND", "N0TEST", 0 << 1 | 0 << 5, "Hi, are you on? de N0FRND", MRX_IFRAME },
        { "N0MAIL", "BEACON", AX_UI, "N0MAIL mailbox on 145.050 - test signal, N0 calls only", MRX_NONE },
    };
    struct tx_mod m; tx_mod_init(&m, FS, 12000); silence(800);
    for (int i = 0; i < 5; i++) { uint8_t f[AX25_MAXFRAME]; int n = frame(f, F[i].src, F[i].dst, F[i].ctl, F[i].info); tx_packet(&m, f, n, 300, put, 0); silence(1500); }
    FILE *o = fopen(argv[1], "wb"); if (!o) return 2;
    uint32_t db = (uint32_t)npcm * 2; uint8_t h[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0\1\0....\0\0\0\0\2\0\x10\0data....";
    uint32_t v[4] = { 36 + db, FS, FS * 2, db };
    memcpy(h + 4, &v[0], 4); memcpy(h + 24, &v[1], 4); memcpy(h + 28, &v[2], 4); memcpy(h + 40, &v[3], 4);
    fwrite(h, 1, 44, o); fwrite(pcm, 2, (size_t)npcm, o); fclose(o);
    /* decode it back as the radio would hand it to MAIL: 8 kHz */
    static struct bm_modem bm; bm_init(&bm, 8000, on_frame, 0);
    struct ax25_addr me; ax25_call(&me, "N0TEST"); mrx_init(&M, &me, 0);
    for (int i = 0; i + 6 <= npcm; i += 6) { float s = 0; for (int k = 0; k < 6; k++) s += pcm[i + k]; bm_sample(&bm, s / 6 / 32768.0f); }
    int bad = ngot != 5;
    for (int i = 0; i < ngot; i++) { printf("  %-45s kind %d (want %d)\n", seen[i], got[i], i < 5 ? F[i].want : -1); if (i < 5 && got[i] != F[i].want) bad = 1; }
    printf("pktwav: %s, %.1f s, %d of 5 frames decoded back: %s\n", argv[1], npcm / (double)FS, ngot, bad ? "FAILED" : "PASS");
    return bad;
}
