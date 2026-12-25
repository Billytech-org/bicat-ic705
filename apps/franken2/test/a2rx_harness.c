/* a2rx_harness.c - PC test harness for an AMBE2RX module (FRANKEN-Verter's bring-your-own AMBE+2 receive slot,
 * apps/common/a2rx_abi.h, docs/AMBE2_BYO_MODULE.md). Build the module's own source for the PC together with this file:
 *
 *   gcc -O2 -fno-tree-loop-distribute-patterns -I apps/common apps/franken2/test/a2rx_harness.c YOUR_MODULE.c \
 *       [-DA2RX_EXPORTS=your_table] -lm -o a2rx_harness
 *   ./a2rx_harness                       contract checks with generated frames (no signal needed)
 *   ./a2rx_harness IN.wav OUT.wav        + FRANKEN's receiver (apps/common/dv_rx.h) over a 24 kHz (or 8 kHz) FM-D
 *                                        recording: every DMR / NXDN / YSF DN voice frame through the module exactly
 *                                        as FRANKEN hands it over (reset at each call, fec72 for 72-bit frames,
 *                                        decode49), the speech to OUT.wav (8 kHz mono)
 * Exit 0 when every check passes. The module's table is mod_exports unless -DA2RX_EXPORTS names another; a module that
 * defines memcpy / memset for the card needs -fno-tree-loop-distribute-patterns on the PC.
 * The stub (no AMBE+2 code): gcc ... a2rx_harness.c -DA2RX_STUB_HOST -DA2RX_EXPORTS=a2rx_stub_exports a2rx_stub.c
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/dv_rx.h"
#include "../../common/a2rx_abi.h"
#ifndef A2RX_EXPORTS
#define A2RX_EXPORTS mod_exports
#endif
extern const struct a2rx_exports A2RX_EXPORTS;
static const struct a2rx_exports *X = &A2RX_EXPORTS;

#define MEMSZ (200u * 1024u)                 /* about what the card's module region leaves a 40 KB module        */
#define GUARD 4096u
static uint8_t *MEM; static int checks, fails;
#define CHECK(c, ...) do { checks++; printf("  %s ", (c) ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)

static uint32_t rng = 20261225u;
static int rbit(void) { rng = rng * 1103515245u + 12345u; return (int)(rng >> 16) & 1; }
static int guard_ok(void) { for (uint32_t i = 0; i < GUARD; i++) if (MEM[X->state_size + i] != 0xA5) return 0; return 1; }

/* one frame as FRANKEN plays it (franken2.c a2_play) */
static int play(const uint8_t *b, int nb, int16_t *pcm, struct a2rx_err *e)
{
    uint8_t b49[49]; e->c0 = e->c1 = e->total = 0; e->flags = 0;
    if (nb == 72) { if (X->fec72(MEM, b, b49, e) < 0) return -1; b = b49; }
    return X->decode49(MEM, b, e, pcm);
}

static void contract(void)
{
    printf("== contract (generated frames)\n");
    int k = a2rx_check(X, MEMSZ);
    CHECK(k == 0, "a2rx_check: %d (0 = usable; 1 magic 2 ABI 3 size 4 flags 5 state 6 entry 7 id 8 reserved)", k);
    if (k) return;
    printf("  id \"%s\", version %u.%u, state %u bytes\n", X->id, X->version >> 16, X->version & 0xffff, X->state_size);
    CHECK(X->init(MEM, MEMSZ) == 0, "init(mem, %u) returns 0", MEMSZ);
    X->reset(MEM);
    static uint8_t fr[500][72]; static int16_t out[2][500 * 160];
    for (int i = 0; i < 500; i++) for (int j = 0; j < 72; j++) fr[i][j] = (uint8_t)rbit();
    int bad = 0, flags = 0, b01 = 1, tot = 1, pcmg = 1;
    for (int pass = 0; pass < 2; pass++) {
        X->reset(MEM);
        for (int i = 0; i < 500; i++) {
            uint8_t b49[49]; struct a2rx_err e; memset(b49, 7, sizeof b49);
            int r = X->fec72(MEM, fr[i], b49, &e);
            if (r < 0) { bad++; continue; }
            for (int j = 0; j < 49; j++) if (b49[j] > 1) b01 = 0;
            if (r != e.total) tot = 0;
            if (!(e.flags & A2RX_EF_FEC)) flags = 1;
            int16_t pcm[161]; pcm[160] = 0x5a5a;
            if (X->decode49(MEM, b49, &e, pcm) != 160) bad++;
            if (pcm[160] != 0x5a5a) pcmg = 0;
            memcpy(out[pass] + 160 * i, pcm, 320);
        }
    }
    CHECK(bad == 0, "1000 random 72-bit frames: fec72 >= 0 and decode49 = 160 every time (%d failures)", bad);
    CHECK(b01 && tot && !flags, "fec72: 49 bits of 0 / 1, returns e.total, sets A2RX_EF_FEC");
    CHECK(pcmg, "decode49 writes 160 samples, not one more");
    int same = !memcmp(out[0], out[1], sizeof out[0]);
    printf("  %s after reset() the same frames give the same samples%s\n", same ? "PASS" : "NOTE",
           same ? "" : " (not required; a decoder with a random generator for unvoiced sound differs)");
    {   uint8_t b49[49]; struct a2rx_err e = { 0, 0, 0, 0 }; int16_t pcm[160]; int ok = 1;
        X->reset(MEM);
        for (int i = 0; i < 200; i++) { for (int j = 0; j < 49; j++) b49[j] = (uint8_t)rbit(); if (X->decode49(MEM, b49, &e, pcm) != 160) ok = 0; }
        CHECK(ok, "decode49 without FEC counts (YSF V/D mode 2): 200 frames, 160 samples each"); }
    {   uint8_t b49[49]; struct a2rx_err e; int16_t pcm[160];
        CHECK(X->fec72(MEM, 0, b49, &e) < 0 && X->fec72(MEM, fr[0], 0, &e) < 0 && X->fec72(MEM, fr[0], b49, 0) < 0,
              "fec72 with a null pointer returns < 0");
        CHECK(X->decode49(MEM, 0, &e, pcm) < 0 && X->decode49(MEM, b49, &e, 0) < 0, "decode49 with a null pointer returns < 0"); }
    CHECK(guard_ok(), "nothing written past state_size (%u bytes; %u guard bytes checked)", X->state_size, GUARD);
}

/* FRANKEN's receive chain over a recording */
static int16_t *OUT; static long nout, cap; static int nf[8], fails_dec, pend_reset = 1;
static struct dv_rx RX;
static void on_frame(void *c, const struct dv_frame *f) { (void)c; if (!RX.m[f->mode - 1].call_active) pend_reset = 1; }
static void on_voice(void *c, int mode, const uint8_t *bits, int nbits)
{
    (void)c; int codec = dv_voice_codec(mode, nbits);
    if (codec != DV_VC_AMBE2_72 && codec != DV_VC_AMBE2_49) return;
    if (pend_reset) { X->reset(MEM); pend_reset = 0; }
    int fb = codec == DV_VC_AMBE2_49 ? 49 : 72;
    for (int o = 0; o + fb <= nbits; o += fb) {
        int16_t pcm[160]; struct a2rx_err e;
        if (play(bits + o, fb, pcm, &e) != 160) { fails_dec++; continue; }
        nf[mode & 16 ? 7 : mode & 7]++;
        if (nout + 160 > cap) { cap = cap ? 2 * cap : 8000 * 60; OUT = realloc(OUT, (size_t)cap * 2); }
        memcpy(OUT + nout, pcm, 320); nout += 160;
    }
}
static int recording(const char *in, const char *outp)
{
    printf("== %s through FRANKEN's receiver and the module\n", in);
    FILE *fp = fopen(in, "rb"); uint8_t h[44];
    if (!fp || fread(h, 1, 44, fp) != 44) { printf("  cannot read %s\n", in); return 1; }
    int rate = h[24] | h[25] << 8 | h[26] << 16;
    if (rate != 24000 && rate != 8000) { printf("  %s: %d Hz (want 24000 or 8000, mono 16 bit)\n", in, rate); return 1; }
    X->init(MEM, MEMSZ);
    static struct dv_voice_sink vs = { 0, on_voice };
    dv_rx_init(&RX, rate); RX.voice = &vs; RX.sink.frame = on_frame;
    int16_t s[4096]; size_t k; while ((k = fread(s, 2, 4096, fp)) > 0) dv_rx_process(&RX, s, (int)k);
    fclose(fp);
    FILE *w = fopen(outp, "wb"); uint32_t ds = (uint32_t)nout * 2;
    uint32_t hh[11] = { 0x46464952, 36 + ds, 0x45564157, 0x20746d66, 16, 0x00010001, 8000, 16000, 0x00100002, 0x61746164, ds };
    if (!w) { printf("  cannot write %s\n", outp); return 1; }
    fwrite(hh, 4, 11, w); fwrite(OUT, 2, (size_t)nout, w); fclose(w);
    printf("  AMBE+2 frames: DMR %d, NXDN %d, YSF %d (V/D 1 %d) -> %.2f s in %s\n", nf[DV_MODE_DMR], nf[DV_MODE_NXDN],
           nf[DV_MODE_YSF], nf[7], nout / 8000.0, outp);
    CHECK(fails_dec == 0, "no frame refused by the module (%d)", fails_dec);
    CHECK(guard_ok(), "nothing written past state_size");
    return 0;
}

int main(int argc, char **argv)
{
    MEM = aligned_alloc(64, MEMSZ + GUARD);
    if (!MEM || X->state_size > MEMSZ) { printf("state_size %u does not fit %u\n", X->state_size, MEMSZ); return 1; }
    memset(MEM, 0, MEMSZ); memset(MEM + X->state_size, 0xA5, GUARD);
    contract();
    if (argc > 2 && a2rx_check(X, MEMSZ) == 0) recording(argv[1], argv[2]);
    printf("\n%d checks, %d failed: %s\n", checks, fails, fails ? "FAIL" : "PASS");
    return fails != 0;
}
