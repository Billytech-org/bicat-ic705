/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * G48 (late-decode replies): how late may an FT4 / FT8 transmission start and still be decoded? Our own modulator
 * (ftx_synth) sends one standard message starting 0.5 s + L into the slot, into a capture of the receiving app's own
 * length (FT4 7.5 s, FT8 14.6 s) with light noise, and our own decoder reads it. The limits autoseq.h states
 * (AS_FT4_LATE_MS, AS_FT8_LATE_MS) must decode; 400 ms beyond them must not, so the constants are measured, not
 * guessed. cc -O2 -Wall -o t_late t_late.c -lm && ./t_late */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../ftx_proto.h"
#include "../ftx_modem.h"
#define AS_OPEN(n, m) (-1)
#define AS_READ(f, b, n) (-1)
#define AS_WRITE(f, b, n) (-1)
#define AS_CLOSE(f) ((void)0)
#define AS_CLOCK(t) (-1)
#define AS_FREQ() 14074000u
#define AS_OUT(s) ((void)0)
struct icap_time { uint16_t year; uint8_t mon, day, hour, min, sec, wday; };
struct icap_radio { uint32_t freq_hz, sub_freq_hz; uint8_t mode, is_tx, reserved[2]; };
static int icap_radio_state(struct icap_radio *r) { (void)r; return -1; }
#include "../autoseq.h"

static struct ftx_rx R; static struct ftx_work W; static struct ftx_hashtab HT;
static int8_t IQ[2 * 48000]; static float SC[48000 / FTX_BLK + 1]; static int16_t Z[2 * FTX_NZ];
static int16_t A[8000 * 16];
static uint32_t rng = 12345;
static float noise(void) { float s = 0; for (int i = 0; i < 4; i++) { rng = rng * 1664525u + 1013904223u; s += (float)(rng >> 8) / 16777216.f - 0.5f; } return s; }

/* 1 when the message started 500 + late ms into the slot decodes */
static int decodes(int mode, int late)
{
    const char *msg = "K1ABC N0BIC EM73";
    uint8_t a[10], tones[FTX_MAXNN];
    if (ftx_pack(msg, a, FTX_RULES_ANY)) return -1;
    ftx_tones(mode, a, tones);
    int cap = mode == FTX_FT8 ? 46720 : 30000, ns = mode == FTX_FT8 ? 8000 * 146 / 10 : 8000 * 75 / 10;
    ftx_rx_init(&R, mode, IQ, SC, cap);
    for (int i = 0; i < ns; i++) A[i] = (int16_t)(noise() * 600.f);
    struct ftx_synth S; ftx_synth_init(&S, 0, R.pulse, mode, tones, 1500.f, 8000.f);
    int s0 = (500 + late) * 8;
    for (int i = 0; i < S.total && s0 + i < ns; i++) {
        float e, ph = ftx_synth_next(&S, &e), sn, cs; ftx_sincos_turn(ph, &sn, &cs);
        int v = A[s0 + i] + (int)(sn * e * 6000.f); A[s0 + i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    for (int i = 0; i < ns; i += 160) ftx_rx_feed(&R, A + i, ns - i < 160 ? ns - i : 160);
    ftx_hash_clear(&HT); W.z = Z; W.poll = 0;
    struct ftx_dec D[30];
    int n = ftx_decode(&R, &W, D, 30, &HT, 0);
    for (int i = 0; i < n; i++) if (!strcmp(D[i].msg, msg)) return 1;
    return 0;
}

int main(void)
{
    int fails = 0;
    for (int mode = FTX_FT4; mode >= FTX_FT8; mode--) {       /* FTX_FT8 = 0, FTX_FT4 = 1 */
        const char *nm = mode == FTX_FT8 ? "FT8" : "FT4";
        int lim = mode == FTX_FT8 ? AS_FT8_LATE_MS : AS_FT4_LATE_MS, last = -1;
        printf("%s late start (ms after the nominal 0.5 s):", nm);
        for (int late = 0; late <= lim + 1200; late += 100) { int d = decodes(mode, late); printf(" %d:%d", late, d); if (d == 1) last = late; }
        printf("\n%s: decodes up to %d ms late; autoseq.h limit %d ms\n", nm, last, lim);
        if (decodes(mode, lim) != 1) { printf("FAIL %s: the limit itself does not decode\n", nm); fails++; }
        if (decodes(mode, lim + 400) == 1) { printf("FAIL %s: still decodes 400 ms past the limit (limit too low)\n", nm); fails++; }
    }
    if (AS_ICAP_LATE_MS != 300) { printf("FAIL AS_ICAP_LATE_MS\n"); fails++; }
    printf("t_late: %s\n", fails ? "FAILED" : "all pass");
    return fails != 0;
}
