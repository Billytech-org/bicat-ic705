/* Host test of apps/common/marschat.h (MarsChat receive in WSPR.APP): the CRC against the catalogue's check value
 * (CRC-8/AUTOSAR "123456789" = 0xDF) and a bitwise long division, the field layout, every 1- and 2-bit error refused,
 * random WSPR messages against the check (about 1 in 350 pass, the format's own rate), text, escapes, a later version,
 * joining across slots (fragments, repeats, lost frames, two stations, a beacon in both slot halves, session loss,
 * ACK and control frames), and end to end: a three-frame message as WSPR audio (own encoder, 4-FSK, white noise)
 * through the own WSPR receiver with the app's hook. Calls in tests: N0 only.
 *   cc -O2 t_marschat.c -lm -o t_marschat && ./t_marschat
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/marschat.h"
#define WSPR_MC_TYPE 100
struct wspr_msg;
static int mc_unpack(const uint8_t d[7], struct wspr_msg *o);
#define WSPR_ALT_UNPACK mc_unpack
#include "../../common/wspr_rx.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static int mc_unpack(const uint8_t d[7], struct wspr_msg *o)        /* as WSPR.APP's */
{
    struct mc_frame f; if (!mc_parse(d, &f)) return 0;
    o->type = WSPR_MC_TYPE; strcpy(o->call, "MC"); memcpy(o->grid, d, 7);
    sprintf(o->msg, "MC %02X%02X%02X%02X%02X%02X%02X", d[0], d[1], d[2], d[3], d[4], d[5], d[6]);
    return 1;
}
/* a frame from its fields, CRC filled in (the test's own packer) */
static void put(uint8_t d[7], int pos, int n, uint32_t v) { for (int i = n - 1; i >= 0; i--, pos++) { if (v >> i & 1) d[pos >> 3] |= (uint8_t)(0x80 >> (pos & 7)); } }
static void make(uint8_t d[7], int kind, int seq, int ack, int enc, int more, int cyr, uint32_t pay)
{
    memset(d, 0, 7); put(d, 0, 1, 1); put(d, 1, 2, (uint32_t)kind); put(d, 3, 3, (uint32_t)seq); put(d, 6, 3, (uint32_t)ack);
    put(d, 9, 1, (uint32_t)enc); put(d, 10, 1, (uint32_t)more); put(d, 11, 1, (uint32_t)cyr); put(d, 12, 30, pay);
    uint8_t b[6]; memcpy(b, d, 6); b[5] &= 0xC0; put(d, 42, 8, mc_crc8(b, 6));
}
static uint32_t codes(const char *t)                                 /* up to five characters -> 30 bits */
{
    uint32_t v = 0;
    for (int i = 0; i < 5; i++) {
        int c = 0, ch = *t ? *t++ : 0;
        if (ch >= 'A' && ch <= 'Z') c = ch - 'A' + 1; else if (ch >= '0' && ch <= '9') c = ch - '0' + 27; else if (ch == ' ') c = 37;
        v = v << 6 | (uint32_t)c;
    }
    return v;
}
static uint8_t crc_slow(const uint8_t *p, int n)                     /* polynomial long division, bit by bit */
{
    unsigned r = 0xFF;
    for (int i = 0; i < n * 8; i++) { int in = p[i / 8] >> (7 - i % 8) & 1, top = (r >> 7 & 1) ^ in; r = (r << 1) & 0xFF; if (top) r ^= 0x2F; }
    return (uint8_t)(r ^ 0xFF);
}
static char got[16][96]; static int ngot;
static void out(void *ctx, float hz, const char *l) { (void)ctx; (void)hz; if (ngot < 16) snprintf(got[ngot++], 96, "%s", l); }

static uint8_t BB[WSPR_BB_BYTES]; static int16_t ZB[WSPR_Z_BYTES / 2];
static struct wspr_rx R; static struct wspr_calls CT; static struct wspr_dec O[32];
static uint32_t rng = 12345;
static double urand(void) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 16777216.0; }
static double gauss(void) { double u = urand() + 1e-12, v = urand(); return sqrt(-2 * log(u)) * cos(6.283185307 * v); }
/* one 2-minute period of 8 kHz audio: the frame's tones at hz, SNR snr dB in 2500 Hz */
static int period(const uint8_t d[7], double hz, double snr, struct wspr_dec *o0)
{
    static int16_t a[8000 * 116]; uint8_t tn[WSPR_NSYM]; wspr_encode_tones(d, tn);
    double ns = 3000.0, amp = ns * sqrt(2.0 * pow(10, snr / 10) * 2500.0 / 4000.0), ph = 0;
    for (int n = 0; n < 8000 * 116; n++) {
        double t = n / 8000.0 - 1.0, s = 0; int k = (int)(t / (8192.0 / 12000.0));
        if (t >= 0 && k < WSPR_NSYM) { ph += 6.283185307 * (hz + (tn[k] - 1.5) * 12000.0 / 8192.0) / 8000.0; s = amp * sin(ph); }
        double v = s + ns * gauss(); a[n] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    wspr_rx_start(&R);
    for (int n = 0; n < 8000 * 116 && !wspr_rx_full(&R); n += 800) wspr_rx_feed(&R, a + n, 800);
    int no = wspr_rx_decode(&R, &CT, O, 32);
    for (int i = 0; i < no; i++) if (O[i].m.type == WSPR_MC_TYPE) { *o0 = O[i]; return 1; }
    return 0;
}

int main(void)
{
    uint8_t d[7], e[7]; struct mc_frame f;
    CHECK(mc_crc8((const uint8_t *)"123456789", 9) == 0xDF, "CRC-8/AUTOSAR check value %02X", mc_crc8((const uint8_t *)"123456789", 9));
    for (int k = 0; k < 2000; k++) { uint8_t b[6]; for (int i = 0; i < 6; i++) b[i] = (uint8_t)(urand() * 256); if (mc_crc8(b, 6) != crc_slow(b, 6)) { CHECK(0, "CRC vs long division"); break; } }
    make(d, 1, 5, 3, 0, 1, 0, codes("HELLO"));
    CHECK(mc_parse(d, &f) && f.kind == 1 && f.seq == 5 && f.ack == 3 && !f.enc && f.more && !f.cyr && f.payload == codes("HELLO"), "fields");
    char t[80]; int later; char *p = mc_text(&f, t, t + 79, &later); *p = 0;
    CHECK(!strcmp(t, "HELLO") && !later, "text '%s'", t);
    int bad1 = 0, bad2 = 0;
    for (int i = 0; i < 50; i++) {
        memcpy(e, d, 7); e[i / 8] ^= (uint8_t)(0x80 >> (i % 8)); if (mc_parse(e, &f)) bad1++;
        for (int j = i + 1; j < 50; j++) { memcpy(e, d, 7); e[i / 8] ^= (uint8_t)(0x80 >> (i % 8)); e[j / 8] ^= (uint8_t)(0x80 >> (j % 8)); if (mc_parse(e, &f)) bad2++; }
    }
    CHECK(!bad1 && !bad2, "bit errors accepted: %d single, %d double of 1225", bad1, bad2);
    {   /* random WSPR type-1 messages against the check */
        static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"; int pass = 0, n = 0;
        for (int k = 0; k < 100000; k++) {
            char m[32]; sprintf(m, "N%d%c%c%c %c%c%d%d %d", (int)(urand() * 10), A[(int)(urand() * 26)], A[(int)(urand() * 26)], A[(int)(urand() * 26)],
                                A[(int)(urand() * 18)], A[(int)(urand() * 18)], (int)(urand() * 10), (int)(urand() * 10), 37);
            uint8_t w[7]; if (wspr_pack_text(m, w) < 0) continue;
            n++; if (mc_parse(w, &f)) pass++;
        }
        printf("random WSPR spots read as MarsChat: %d of %d (1 in %.0f)\n", pass, n, pass ? (double)n / pass : 0.0);
        CHECK(n > 90000 && pass > n / 1000 && pass < n / 150, "false-MarsChat rate %d / %d", pass, n);
    }
    make(d, 0, 0, 0, 0, 0, 0, (uint32_t)62 << 24 | 3u << 18 | (uint32_t)40 << 12 | codes("AB") >> 18);   /* {P3}{40}AB */
    mc_parse(d, &f); p = mc_text(&f, t, t + 79, &later); *p = 0;
    CHECK(!strcmp(t, "{P3}{40}AB"), "escape and punctuation '%s'", t);
    make(d, 1, 0, 0, 0, 0, 0, (uint32_t)63 << 24); mc_parse(d, &f); mc_text(&f, t, t + 79, &later); CHECK(later, "later version");
    make(d, 1, 0, 0, 1, 0, 0, 1234); mc_parse(d, &f); p = mc_text(&f, t, t + 79, &later); *p = 0; CHECK(!strcmp(t, "{encrypted}"), "encrypted");

    /* joining */
    struct mc_mon M; memset(&M, 0, sizeof M); ngot = 0;
    const char *frag[3] = { "HELLO", " WORL", "D" };
    for (int i = 0; i < 3; i++) { make(d, 1, i, 0, 0, i < 2, 0, codes(frag[i])); mc_parse(d, &f); mc_feed(&M, &f, 1500.2f, 100 + 2 * i, 0, out);
                                  if (i == 1) mc_feed(&M, &f, 1500.4f, 100 + 2 * i, 0, out); }          /* a repeat */
    CHECK(ngot == 1 && !strcmp(got[0], "MC: HELLO WORLD"), "joined: %d '%s'", ngot, ngot ? got[0] : "");
    ngot = 0;                                                               /* a lost frame, a second station */
    make(d, 1, 3, 0, 0, 1, 0, codes("CQ CQ")); mc_parse(d, &f); mc_feed(&M, &f, 1500.0f, 110, 0, out);
    make(d, 1, 0, 0, 0, 0, 1, codes("DA")); mc_parse(d, &f); mc_feed(&M, &f, 1470.0f, 111, 0, out);
    make(d, 1, 5, 0, 0, 0, 0, codes(" DE")); mc_parse(d, &f); mc_feed(&M, &f, 1501.0f, 114, 0, out);
    CHECK(ngot == 2 && !strcmp(got[0], "MC: [CYR] DA") && !strcmp(got[1], "MC: CQ CQ_____ DE"), "gap and two stations: %d '%s' '%s'", ngot, got[0], got[1]);
    ngot = 0;                                                               /* a beacon in both halves */
    make(d, 0, 6, 0, 0, 1, 0, codes("N0ABC")); mc_parse(d, &f); mc_feed(&M, &f, 1520.0f, 200, 0, out);
    make(d, 0, 7, 0, 0, 0, 0, codes(" EM73")); mc_parse(d, &f); mc_feed(&M, &f, 1519.0f, 201, 0, out);
    CHECK(ngot == 1 && !strcmp(got[0], "MC beacon: N0ABC EM73"), "beacon: %d '%s'", ngot, got[0]);
    ngot = 0;                                                               /* ACK, control, session loss */
    make(d, 2, 0, 0, 0, 0, 0, (uint32_t)(32 - 21) << 24 | 6u << 18 | 33u << 12); mc_parse(d, &f); mc_feed(&M, &f, 1480.0f, 300, 0, out);
    make(d, 3, 1, 0, 0, 0, 0, 1u << 24 | 77u); mc_parse(d, &f); mc_feed(&M, &f, 1480.0f, 302, 0, out);
    make(d, 1, 2, 0, 0, 1, 0, codes("WAIT ")); mc_parse(d, &f); mc_feed(&M, &f, 1480.0f, 304, 0, out);
    make(d, 1, 0, 0, 0, 0, 0, codes("X")); mc_parse(d, &f); mc_feed(&M, &f, 1600.0f, 330, 0, out);
    CHECK(ngot == 4 && !strcmp(got[0], "MC ack: snr -21 dB dt 1.50 s") && !strcmp(got[1], "MC control: time sync") &&
          !strcmp(got[2], "MC: WAIT  (unfinished)") && !strcmp(got[3], "MC: X"), "ack/control/loss: %d '%s' '%s' '%s' '%s'", ngot, got[0], got[1], got[2], got[3]);

    /* end to end through the WSPR receiver */
    wspr_rx_init(&R, BB, ZB); memset(&M, 0, sizeof M); ngot = 0;
    const char *e2e[3] = { "N0ABC", " TEST", " 73" }; int ok = 0;
    for (int i = 0; i < 3; i++) {
        make(d, 1, i, 0, 0, i < 2, 0, codes(e2e[i])); struct wspr_dec o;
        double snr = -18 - 3 * i;
        if (period(d, 1490.0 + 7 * i * 0.1, snr, &o)) { ok++; mc_parse((const uint8_t *)o.m.grid, &f); mc_feed(&M, &f, o.freq, 500 + 2 * i, 0, out); }
        printf("period %d (%.0f dB): %s\n", i, snr, ok == i + 1 ? "MarsChat decoded" : "no MarsChat");
    }
    CHECK(ok == 3 && ngot == 1 && !strcmp(got[0], "MC: N0ABC TEST 73"), "end to end: %d frames, %d lines '%s'", ok, ngot, ngot ? got[0] : "");
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
