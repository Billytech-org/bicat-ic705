/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * The emulator check of MAIL's answering mailbox (N0 calls only):
 *   pmswav gen OUT.wav     the caller's side of a whole session as 1200 Bd AFSK (BillyBEAST's modulator, ax25.h frames),
 *                          48 kHz mono: N0ABC-3 connects to N0TEST-1, lists, leaves a message, lists again, says bye,
 *                          acknowledges the 73 and the mailbox's DISC. Each frame carries the N(R) the mailbox's answers
 *                          will need (one I-frame per answer: MAIL.CFG paclen=256), 13 s apart (MAIL.CFG t1=30: no retry)
 *   pmswav sabm OUT.wav    only the connect request (the check with a transmit gate closed: nothing may answer)
 *   pmswav dec IN.wav [CH] decodes a recording (tools/emu_local.py rec: L speaker, R transmitter audio; CH default 1 =
 *                          R) with BillyBEAST's receiver and prints every frame with its text: what MAIL sent on the air
 *   gcc -O2 -Wall -Wno-unused-function -Wno-misleading-indentation -I../../common -o pmswav pmswav.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BM_MINFRAME 17
#include "../../beast/afsk1200.h"
#include "../../beast/aprs_tx.h"
#include "../../common/ax25.h"

#define FS 48000
static int16_t *pcm; static int npcm, cap;
static void put(void *u, int16_t v) { (void)u; if (npcm < cap) pcm[npcm++] = v; }
static void silence_to(double s) { while (npcm < (int)(s * FS) && npcm < cap) put(0, 0); }
static int frame(uint8_t *o, int cmd, uint8_t ctl, const char *info)
{
    struct ax25_addr s, d; ax25_call(&s, "N0ABC-3"); ax25_call(&d, "N0TEST-1");
    int pid = (ctl & 1) == 0 ? AX_PID_NONE : -1;
    return ax25_build(o, AX25_MAXFRAME, &d, &s, 0, 0, cmd, ctl, pid, (const uint8_t *)info, info ? (int)strlen(info) : 0);
}
static int n_dec;
static void on_frame(void *u, const uint8_t *f, int n, int sl, int fx)
{
    (void)u; (void)sl; (void)fx; struct ax25_frame fr; char t[200];
    if (!ax25_parse(f, n, &fr)) { printf("  (not AX.25, %d bytes)\n", n); return; }
    ax25_describe(t, &fr); printf("  %-40s", t);
    if (fr.ilen) { printf(" \""); for (int i = 0; i < fr.ilen; i++) { int c = fr.info[i]; if (c == '\r') printf("\\r"); else putchar(c >= ' ' && c <= '~' ? c : '.'); } printf("\""); }
    printf("\n"); n_dec++;
}
static int only_sabm;
static int gen(const char *out)
{
    cap = FS * 130; pcm = calloc((size_t)cap, sizeof *pcm);
    static const struct { double t; int cmd; uint8_t ctl; const char *info; } F[] = {
        { 1, 1, AX_SABM | AX_PF, 0 },
        { 14, 1, 0 << 1 | 1 << 5, "L\r" },                                  /* I ns0 nr1: the banner was I0      */
        { 27, 1, 1 << 1 | 2 << 5, "S\r" },
        { 40, 1, 2 << 1 | 3 << 5, "Hello from N0ABC\r" },
        { 53, 1, 3 << 1 | 4 << 5, "Test message over the air, N0 calls only.\r/EX\r" },
        { 66, 1, 4 << 1 | 5 << 5, "L\r" },
        { 79, 1, 5 << 1 | 6 << 5, "B\r" },
        { 92, 0, AX_RR | 7 << 5, 0 },                                       /* acknowledges the 73               */
        { 105, 0, AX_UA | AX_PF, 0 },                                        /* answers the mailbox's DISC        */
    };
    struct tx_mod m; tx_mod_init(&m, FS, 12000);
    for (unsigned i = 0; i < (only_sabm ? 1u : sizeof F / sizeof F[0]); i++) {
        silence_to(F[i].t); uint8_t f[AX25_MAXFRAME]; int n = frame(f, F[i].cmd, F[i].ctl, F[i].info);
        tx_packet(&m, f, n, 300, put, 0);
    }
    silence_to(only_sabm ? 15 : 120);
    FILE *o = fopen(out, "wb"); if (!o) return 2;
    uint32_t db = (uint32_t)npcm * 2; uint8_t h[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0\1\0....\0\0\0\0\2\0\x10\0data....";
    uint32_t v[4] = { 36 + db, FS, FS * 2, db };
    memcpy(h + 4, &v[0], 4); memcpy(h + 24, &v[1], 4); memcpy(h + 28, &v[2], 4); memcpy(h + 40, &v[3], 4);
    fwrite(h, 1, 44, o); fwrite(pcm, 2, (size_t)npcm, o); fclose(o);
    /* decode it back */
    static struct bm_modem bm; bm_init(&bm, 8000, on_frame, 0);
    for (int i = 0; i + 6 <= npcm; i += 6) { float s = 0; for (int k = 0; k < 6; k++) s += pcm[i + k]; bm_sample(&bm, s / 6 / 32768.0f); }
    printf("pmswav: %s, %.0f s, %d of %u frames decoded back\n", out, npcm / (double)FS, n_dec, only_sabm ? 1u : (unsigned)(sizeof F / sizeof F[0]));
    return n_dec != (only_sabm ? 1 : (int)(sizeof F / sizeof F[0]));
}
static int dec(const char *in, int ch)
{
    FILE *f = fopen(in, "rb"); if (!f) return 2;
    uint8_t h[44]; if (fread(h, 1, 44, f) != 44) return 2;
    int nch = h[22], rate = (int)(h[24] | h[25] << 8 | h[26] << 16 | (uint32_t)h[27] << 24);
    if (ch >= nch) ch = 0;
    static struct bm_modem bm; bm_init(&bm, (float)rate, on_frame, 0);
    int16_t s[8];
    while (fread(s, 2, (size_t)nch, f) == (size_t)nch) bm_sample(&bm, s[ch] / 32768.0f);
    fclose(f);
    printf("pmswav dec: %s (%d ch, %d Hz, channel %d): %d frames\n", in, nch, rate, ch, n_dec);
    return 0;
}
int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "gen")) return gen(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "sabm")) { only_sabm = 1; return gen(argv[2]); }
    if (argc >= 3 && !strcmp(argv[1], "dec")) return dec(argv[2], argc > 3 ? atoi(argv[3]) : 1);
    fprintf(stderr, "usage: pmswav gen OUT.wav | dec IN.wav [CH]\n"); return 2;
}
