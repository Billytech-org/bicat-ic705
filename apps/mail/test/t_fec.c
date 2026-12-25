/* Host test of FX.25 and IL2P in MAIL.APP (apps/common/rs8.h, fx25.h, il2p.h, apps/mail/mailfec.h):
 *   rs8      the published FX.25 codeblock received from KD4HBO-1's beacon (J. Langner, "AX.25 + FEC = FX.25", the
 *            Dire Wolf documentation, 2020: atest -dxx on ande2_demo_02aug2009.wav): our decoder must fix the same 7
 *            byte positions and give the same frame; random errors up to and beyond the limit for 2 to 64 check bytes
 *   il2p     the specification's three example packets (draft v0.6), byte for byte, and decoded back from line bits
 *            with byte errors, upside down, with the trailing CRC; every size 0-340 round trip, type 0 and type 1
 *   fx25     all 11 codes round trip, check/2 errors fixed, more refused, the plain AX.25 frame readable inside, a
 *            shortened block in either zero convention read; random bits give nothing
 *   e2e      frames as 1200 Bd AFSK (BEAST's modulator) through BEAST's receiver with MAIL's hook: plain, FX.25, IL2P,
 *            each once, no duplicates; FX.25 and IL2P with noise against plain AX.25
 * N0 calls only.  gcc -O2 -I../../common t_fec.c -lm -o t_fec && ./t_fec
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BM_MINFRAME 17
#include "../mailfec.h"
#include "../../beast/afsk1200.h"
#include "../../beast/aprs_tx.h"
#include "../mailfec.h"
#include "ax25.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static uint32_t rs_ = 99;
static uint32_t rnd(void) { rs_ ^= rs_ << 13; rs_ ^= rs_ >> 17; rs_ ^= rs_ << 5; return rs_; }
static int hex(const char *s, uint8_t *b) { int n = 0; unsigned v; while (*s) { if (*s == ' ') { s++; continue; } sscanf(s, "%2x", &v); b[n++] = (uint8_t)v; s += 2; } return n; }
static const uint8_t KD4HBO[255] = {0x7e, 0x86, 0xa2, 0x40, 0x40, 0x40, 0x40, 0x60, 0x96, 0x88, 0x68, 0x90, 0x84, 
0x9e, 0x62, 0xa8, 0x8a, 0x98, 0x8a, 0x9a, 0x40, 0x61, 0x03, 0xf0, 0xa5, 0xb2, 0xa6, 0x40, 0x64, 0x68, 0x62, 0x70, 
0x66, 0x60, 0x40, 0x6c, 0x6a, 0x6a, 0x66, 0x6a, 0x40, 0x60, 0x40, 0x66, 0x60, 0x40, 0x60, 0x40, 0xcc, 0xcc, 0xc4, 
0x70, 0x40, 0x60, 0xcc, 0x62, 0x70, 0x40, 0xcc, 0xcc, 0xc8, 0x60, 0x40, 0x60, 0xc4, 0xc8, 0x60, 0x40, 0xcc, 0xcc, 
0xcc, 0x62, 0x40, 0x62, 0x64, 0x72, 0x70, 0x40, 0xcc, 0xca, 0x6e, 0x6a, 0x40, 0x60, 0xcc, 0xc6, 0x60, 0x40, 0xcc, 
0xcc, 0xca, 0xc2, 0x40, 0x62, 0x60, 0xc8, 0x70, 0x40, 0xcc, 0xcc, 0xcc, 0x60, 0x40, 0x62, 0x62, 0x72, 0x60, 0x40, 
0x62, 0x66, 0x5c, 0x70, 0x40, 0x6a, 0x5c, 0x60, 0x40, 0x72, 0x5c, 0x72, 0x40, 0x40, 0x5c, 0x62, 0x66, 0x40, 0x60, 
0xdc, 0x63, 0x66, 0x40, 0x62, 0x5c, 0x6e, 0x72, 0x40, 0x62, 0x62, 0x5c, 0x60, 0x6c, 0x40, 0x70, 0x5c, 0x62, 0x72, 
0x40, 0x70, 0x5c, 0x62, 0x72, 0x40, 0x68, 0x62, 0x40, 0x68, 0x6a, 0x40, 0x68, 0x64, 0x40, 0x40, 0x6c, 0x64, 0xfd, 
0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 
0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 
0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 
0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xff, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0xfc, 0x80, 0x1d, 
0x7e, 0xb6, 0x54, 0x80, 0x16, 0xda, 0x14, 0xf5, 0xf4, 0x4a, 0x17, 0xbd, 0xa9, 0x6c};

static void t_rs(void)
{
    uint8_t c[255]; int pos[32]; memcpy(c, KD4HBO, 255);
    int r = rs8_decode(c, 255, 16, 1, pos);
    static const int want[7] = { 127, 128, 228, 251, 252, 253, 254 }; int ok = r == 7;
    for (int i = 0; i < 7 && ok; i++) { int f = 0; for (int j = 0; j < 7; j++) f |= pos[j] == want[i]; ok &= f; }
    CHECK(ok, "KD4HBO codeblock: %d bytes fixed (want 127 128 228 251 252 253 254)", r);
    memcpy(c, KD4HBO, 255); CHECK(rs8_decode(c, 255, 16, 0, 0) < 0, "first root 0 does not decode it (FX.25 is first root 1)");
    struct fx25_rx R; fx25_rx_init(&R); fx25_rx_start(&R, 1); int got = 0;
    for (int i = 0; i < 255 * 8; i++) got |= fx25_rx_bit(&R, KD4HBO[i >> 3] >> (i & 7) & 1);
    struct ax25_frame fr; char d[64] = "";
    int pk = got && ax25_parse(R.frame, R.flen, &fr); if (pk) ax25_describe(d, &fr);
    CHECK(pk && R.fixed == 7 && strstr(d, "KD4HBO-1>CQ") && fr.ilen > 10 && !memcmp(fr.info, "SYS 241830 65535", 16),
          "the frame inside: \"%s\" %.16s (%d fixed)", d, pk ? (const char *)fr.info : "", R.fixed);
    static const int NR[5] = { 2, 4, 16, 32, 64 }; int bad = 0, wrong = 0, refused = 0, tries = 0;
    for (int q = 0; q < 5; q++) for (int fc = 0; fc < 2; fc++) for (int t = 0; t < 60; t++) {
        int nr = NR[q], n = nr + 1 + (int)(rnd() % (unsigned)(255 - nr)), k = n - nr; uint8_t b[255], o[255];
        for (int i = 0; i < k; i++) b[i] = (uint8_t)rnd();
        rs8_encode(b, k, b + k, nr, fc); memcpy(o, b, (size_t)n);
        int ne = (int)(rnd() % (unsigned)(nr + 3)); for (int e = 0; e < ne; e++) b[rnd() % (unsigned)n] ^= (uint8_t)(1 + rnd() % 255);
        int nd = 0; for (int i = 0; i < n; i++) nd += b[i] != o[i];
        int r2 = rs8_decode(b, n, nr, fc, 0); tries++;
        if (nd <= nr / 2) { if (r2 != nd || memcmp(b, o, (size_t)n)) bad++; }
        else if (r2 >= 0 && memcmp(b, o, (size_t)n)) wrong++; else if (r2 < 0) refused++;
    }
    CHECK(!bad, "random blocks: %d of %d within the limit not fixed exactly", bad, tries);
    printf("rs8: %d random blocks; beyond the limit %d refused, %d decoded to another codeword (possible by nature)\n", tries, refused, wrong);
}

static struct il2p_rx IR;
static int il2p_feed(const uint8_t *pkt, int n, int inv, int pre)   /* line bits: preamble, sync, packet */
{
    int got = 0;
    for (int i = 0; i < pre; i++) got |= il2p_rx_bit(&IR, (i & 1) ^ inv);
    for (int i = 23; i >= 0; i--) got |= il2p_rx_bit(&IR, (int)(IL2P_SYNC >> i & 1) ^ inv);
    for (int i = 0; i < n * 8; i++) got |= il2p_rx_bit(&IR, (pkt[i >> 3] >> (7 - (i & 7)) & 1) ^ inv);
    return got;
}
static void t_il2p(void)
{
    static const char *AX[3] = { "96 82 64 88 8A AE E4 96 96 68 90 8A 94 6F 81", "86 A2 40 40 40 40 60 96 96 68 90 8A 94 FF 03 F0",
                                 "96 82 64 88 8A AE E4 96 96 68 90 8A 94 65 B8 CF 30 31 32 33 34 35 36 37 38" };
    static const char *IL[3] = { "26 57 4D 57 F1 D2 A8 F0 6A F2 7B AD 23 BD C0 7F 00 1D 2B", "6A EA 9C C2 01 11 FC 14 1F DA 6E F2 53 91 BD 47 6C 54 54",
        "26 13 6D 02 8C FE FB E8 AA 94 2D 6A 34 43 35 3C 69 9F 0C 75 5A 38 A1 7F A5 DA D8 F6 EA 57 37 3D B1 2A B0 DE 44 A8 20 D0 1D 5A 2B 38" };
    for (int k = 0; k < 3; k++) {
        uint8_t f[64], w[64], o[128]; int n = hex(AX[k], f), m = hex(IL[k], w), r = il2p_encode(f, n, o, 1);
        CHECK(r == m && !memcmp(o, w, (size_t)m), "spec example %d: encoded byte for byte (%d of %d bytes)", k + 1, r, m);
        for (int v = 0; v < 3; v++) {                    /* clean; 1 header + 8 payload byte errors; upside down */
            uint8_t p[128]; memcpy(p, w, (size_t)m); int inv = v == 2;
            if (v == 1) { p[3] ^= 0x5A; if (m > 19) for (int e = 0; e < 8; e++) p[15 + e] ^= (uint8_t)(0x11 * (e + 1)); }
            il2p_rx_init(&IR, 1);
            int got = il2p_feed(p, m, inv, 40);
            CHECK(got && IR.flen == n && !memcmp(IR.frame, f, (size_t)n), "spec example %d decoded back (%s): %d bytes, %d fixed", k + 1,
                  v == 0 ? "clean" : v == 1 ? "byte errors" : "upside down", got ? IR.flen : -1, IR.fixed);
        }
    }
    int bad = 0, t0 = 0, t1 = 0;
    for (int n = 15; n <= IL2P_MAXFRAME; n++) {         /* every size; a third with digipeaters (type 0)      */
        uint8_t f[IL2P_MAXFRAME], pk[IL2P_MAXPKT]; struct ax25_addr a, b, dg[1];
        ax25_call(&a, "N0ABC-3"); ax25_call(&b, "N0BBS"); ax25_call(&dg[0], "N0DIG");
        int ilen = n - (n % 3 == 0 ? 23 : 16); if (ilen < 0) continue;
        uint8_t info[340]; for (int i = 0; i < ilen; i++) info[i] = (uint8_t)rnd();
        int fl = ax25_build(f, sizeof f, &b, &a, n % 3 == 0 ? dg : 0, n % 3 == 0, 1, (uint8_t)(n & 1 ? AX_UI : 0x10), AX_PID_NONE, info, ilen);
        if (fl <= 0) continue;
        int pl = il2p_encode(f, fl, pk, n & 2); if (pl < 0) { bad++; continue; }
        uint8_t h[13]; if (il2p_hdr1(f, fl, h) < 0) t0++; else t1++;
        il2p_rx_init(&IR, n & 2);
        if (!il2p_feed(pk, pl, 0, 16) || IR.flen != fl || memcmp(IR.frame, f, (size_t)fl)) bad++;
    }
    CHECK(!bad && t0 > 50 && t1 > 100, "IL2P every size: %d bad (%d type 0, %d type 1)", bad, t0, t1);
    il2p_rx_init(&IR, 0); int nf = 0;                    /* random line bits                                    */
    for (int i = 0; i < 3000000; i++) nf += il2p_rx_bit(&IR, (int)(rnd() & 1));
    printf("IL2P: 3,000,000 random bits: %d frames, %u headers refused\n", nf, IR.hdr_bad);
    CHECK(nf == 0, "IL2P: no frame from noise");
}

static struct fx25_rx FR;
static int fx_feed(const uint8_t *tagblk, int n)        /* tag + codeblock bytes, LSB first, as the hook does */
{
    uint64_t sr = 0; int got = 0;
    for (int i = 0; i < n * 8; i++) {
        int b = tagblk[i >> 3] >> (i & 7) & 1;
        if (!FR.tag) { sr = sr >> 1 | (uint64_t)b << 63; int t = fx25_tag(sr); if (t && i < 64 + 8) fx25_rx_start(&FR, t); }
        else got |= fx25_rx_bit(&FR, b);
    }
    return got;
}
static void t_fx25(void)
{
    uint8_t f[300]; struct ax25_addr a, b; ax25_call(&a, "N0ABC-9"); ax25_call(&b, "APRS");
    int bad = 0, plain = 0, codes = 0;
    for (int len = 1; len <= 220; len += 3) for (int s = 0; s < 3; s++) {
        uint8_t info[256]; for (int i = 0; i < len; i++) info[i] = (uint8_t)(len & 1 ? 0xFF : ' ' + rnd() % 90);   /* 0xFF: worst stuffing */
        int fl = ax25_build(f, sizeof f, &b, &a, 0, 0, 1, AX_UI, AX_PID_NONE, info, len);
        uint8_t o[8 + 255]; int k = fx25_encode(f, fl, 16 << s, o);
        if (k < 0) continue;
        codes |= 1 << fx25_tag(*(uint64_t *)o);
        int nr = 16 << s, cb = k - 8;
        uint8_t e[8 + 255]; memcpy(e, o, (size_t)k);
        for (int j = 0; j < nr / 2; j++) e[8 + (j * 37 + len) % cb] ^= (uint8_t)(1 + j);   /* nr/2 distinct bytes? */
        fx25_rx_init(&FR);
        if (!fx_feed(e, k) || FR.flen != fl || memcmp(FR.frame, f, (size_t)fl)) bad++;
        fx25_rx_init(&FR); FR.tag = 0;                                  /* the plain frame inside, unchanged      */
        if (fx25__hdlc(&FR, o + 8, cb - nr) && FR.flen == fl) plain++;
    }
    CHECK(!bad, "FX.25 round trips with check/2 byte errors: %d bad", bad);
    CHECK(codes == 0xFFE, "every one of the 11 codes used (mask %03x)", codes);
    CHECK(plain > 100, "a plain receiver reads the frame inside (%d)", plain);
    {   int fl = ax25_build(f, sizeof f, &b, &a, 0, 0, 1, AX_UI, AX_PID_NONE, (const uint8_t *)"N0ABC test", 10);
        uint8_t o[8 + 255]; int k = fx25_encode(f, fl, 16, o), refused = 0;
        for (int t = 0; t < 50; t++) { uint8_t e[8 + 255]; memcpy(e, o, (size_t)k); for (int j = 0; j < 9 + t % 7; j++) e[8 + j * 3] ^= 0xA5; fx25_rx_init(&FR); refused += !fx_feed(e, k); }
        CHECK(refused == 50, "more than check/2 errors: refused %d of 50, never a wrong frame", refused);
        /* a shortened block with the zeros before the data (the plain shortened code): read too */
        int cb = k - 8, nr = 16, kk = cb - nr; uint8_t alt[8 + 255]; memcpy(alt, o, (size_t)k);
        rs8_encode(alt + 8, kk, alt + 8 + kk, nr, 1); alt[8 + 5] ^= 0x33;
        fx25_rx_init(&FR); CHECK(fx_feed(alt, k) && FR.flen == fl, "a shortened block with leading zeros read (%d bytes)", FR.flen);
    }
    fx25_rx_init(&FR); uint64_t sr = 0; int tags = 0;
    for (int i = 0; i < 3000000; i++) { sr = sr >> 1 | (uint64_t)(rnd() & 1) << 63; tags += fx25_tag(sr) != 0; }
    CHECK(tags == 0, "FX.25: no tag in 3,000,000 random bits (%d)", tags);
}

/* ---------------------------------------------------------------- end to end */
static int16_t *pcm; static int npcm, cap; static double noise;
static double gauss(void) { double u = (rnd() + 1.0) / 4294967297.0, v = rnd() / 4294967296.0; return __builtin_sqrt(-2 * __builtin_log(u)) * __builtin_cos(6.283185307 * v); }
static void put(void *u, int16_t v) { (void)u; if (npcm < cap) { double x = v + noise * gauss(); pcm[npcm++] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); } }
static int nfr[3], seen_kind[64], nseen, wrong; static uint8_t EXP[30][300]; static int EXPN[30], nexp;
static void on_fr(void *u, const uint8_t *f, int n, int sl, int fx)
{
    (void)u; (void)sl; int k = fx >= 200 ? 2 : fx >= 100 ? 1 : 0, ok = 0; nfr[k]++; if (nseen < 64) seen_kind[nseen++] = k;
    for (int i = 0; i < nexp; i++) ok |= EXPN[i] == n && !memcmp(EXP[i], f, (size_t)n);
    wrong += !ok;
}
static struct bm_modem BM;
static void run(int fec, int nframes, double nz, int *res)
{
    npcm = 0; noise = nz; struct tx_mod m; tx_mod_init(&m, 8000, 12000);
    uint8_t f[300]; struct ax25_addr a, b; ax25_call(&a, "N0ABC-9"); ax25_call(&b, "N0BBS");
    for (int i = 0; i < 2000; i++) put(0, 0);
    for (int k = 0; k < nframes; k++) {
        char info[120]; int il = snprintf(info, sizeof info, "N0ABC test frame %d: the quick brown fox jumps over the lazy dog 0123456789", k);
        int fl = ax25_build(f, sizeof f, &b, &a, 0, 0, 1, 0x10 | (uint8_t)(k << 1 & 14), AX_PID_NONE, (const uint8_t *)info, il);
        mfec_tx(&m, f, fl, fec, 0, 200, put, 0); memcpy(EXP[k], f, (size_t)fl); EXPN[k] = fl; nexp = k + 1;
        for (int i = 0; i < 1600; i++) put(0, 0);
    }
    struct bm_cfg c = bm_cfg_default(); bm_init_cfg(&BM, 8000, on_fr, 0, &c); mfec_init(0);
    nfr[0] = nfr[1] = nfr[2] = 0; nseen = 0;
    for (int i = 0; i < npcm; i++) bm_sample(&BM, pcm[i] * (1.0f / 32768.0f));
    for (int k = 0; k < 3; k++) res[k] = nfr[k];
}
static void t_e2e(void)
{
    cap = 8000 * 200; pcm = malloc(sizeof *pcm * (size_t)cap); int r[3];
    run(0, 10, 0, r); CHECK(r[0] == 10 && !r[1] && !r[2], "plain AX.25: 10 frames once each (plain %d FX.25 %d IL2P %d)", r[0], r[1], r[2]);
    run(1, 10, 0, r); CHECK(r[0] + r[1] == 10 && !r[2], "FX.25: 10 frames once each (plain %d FX.25 %d)", r[0], r[1]);
    run(4, 10, 0, r); CHECK(r[2] == 10 && !r[0] && !r[1], "IL2P: 10 frames once each (IL2P %d, plain %d)", r[2], r[0]);
    printf("noise   plain  FX.25(16)  FX.25(64)  IL2P   (30 frames of 113 bytes each)\n");
    int gain_fx = 0, gain_il = 0;
    for (int nz = 2500; nz <= 5000; nz += 500) {
        int p[3], a[3], b2[3], c[3];
        rs_ = 7 + (uint32_t)nz; run(0, 30, nz, p); rs_ = 7 + (uint32_t)nz; run(1, 30, nz, a);
        rs_ = 7 + (uint32_t)nz; run(3, 30, nz, b2); rs_ = 7 + (uint32_t)nz; run(4, 30, nz, c);
        printf("%5d   %5d  %9d  %9d  %4d\n", nz, p[0], a[0] + a[1], b2[0] + b2[1], c[2]);
        CHECK(a[0] + a[1] <= 30 && b2[0] + b2[1] <= 30 && c[2] <= 30 && p[0] <= 30, "no duplicate frames at noise %d", nz);
        gain_fx += b2[0] + b2[1] - p[0]; gain_il += c[2] - p[0];
    }
    CHECK(wrong == 0, "no frame delivered that was not sent (%d wrong)", wrong);
    CHECK(gain_fx > 0 && gain_il > 0, "FX.25 (64) and IL2P get more frames through noise than plain AX.25 (+%d, +%d)", gain_fx, gain_il);
}

int main(void)
{
    t_rs(); t_il2p(); t_fx25(); t_e2e();
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
