/* mkstim_port.c - public emulator test signals for the TH-D74 port (FRANKEN2 2.3), made with our own transmitter
 * (apps/common/dv_tx.h, dv_mod) and N0 identities only. 24 kHz mono 16-bit WAV, the level of emufarm/stim/public's
 * dv_*_n0.wav (outer symbol x3 of dv_mod's), 0.5 s of silence first.
 *   gcc -O1 -w -I../../common -o mkstim_port mkstim_port.c -lm && ./mkstim_port OUTDIR
 *   fp_dmr_midcall_n0.wav  DMR CC 1, 9990001 -> TG 9, joined 1.5 s after its header (no data burst before the end)
 *   fp_ysf_garbled_n0.wav  YSF from N0CALL to "*****FAbmm" (a destination field that is not a call sign)
 *   fp_m17_n0call.wav      M17 from N0CALL/P to ALL
 *   fp_nxdn_4242.wav       NXDN RAN 1, unit 4242 -> TG 3101 (NXDNID.BIN: apps/franken2/test/nxdn_fixture.csv)
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "dv_rx.h"
static int16_t G[24000 * 60]; static long n;
static void out(void *c, int16_t v) { (void)c; if (n < 24000 * 60) G[n++] = v; }
static void emit(void *c, const struct dv_txframe *f) { dv_mod_txframe((struct dv_mod *)c, f); }
static void call(int mode, uint32_t src, uint32_t dst, const char *cs, const char *to, int nv)
{
    struct dv_mod m; static struct dv_txframe f; struct dv_txparam p; memset(&p, 0, sizeof p);
    p.cc = 1; p.nac = 0x293; p.ran = 1; p.src = src; p.dst = dst; p.call = cs; p.to = to;
    dv_mod_init(&m, mode, out, 0); dv_tx_test_call(mode, &p, nv, &f, emit, &m); dv_mod_flush(&m);
}
static void wav(const char *dir, const char *name, long from)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); FILE *f = fopen(p, "wb");
    long k = 12000 + (n - from); uint32_t b = (uint32_t)k * 2, x;
    fwrite("RIFF", 1, 4, f); x = 36 + b; fwrite(&x, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    x = 16; fwrite(&x, 4, 1, f); uint16_t h[2] = { 1, 1 }; fwrite(h, 2, 2, f); x = 24000; fwrite(&x, 4, 1, f);
    x = 48000; fwrite(&x, 4, 1, f); h[0] = 2; h[1] = 16; fwrite(h, 2, 2, f); fwrite("data", 1, 4, f); fwrite(&b, 4, 1, f);
    uint32_t r = 20261224u;
    for (long i = 0; i < k; i++) {
        int s = i < 12000 ? 0 : G[from + i - 12000] * 3;
        r = r * 1664525u + 1013904223u; s += (int)(r >> 24) - 128;          /* a little noise (about -45 dB) */
        if (s > 32767) s = 32767; if (s < -32768) s = -32768;
        int16_t v = (int16_t)s; fwrite(&v, 2, 1, f);
    }
    fclose(f); printf("%s: %.1f s\n", p, k / 24000.0);
}
int main(int argc, char **argv)
{
    const char *d = argc > 1 ? argv[1] : ".";
    n = 0; call(DV_MODE_DMR, 9990001, 9, 0, 0, 360); for (int i = 0; i < 24000; i++) out(0, 0);
    wav(d, "fp_dmr_midcall_n0.wav", 3 * 1440 + 24000 * 3 / 2);            /* past the 3 headers, 1.5 s in   */
    n = 0; call(DV_MODE_YSF, 0, 0, "N0CALL", "*****FAbmm", 60); for (int i = 0; i < 24000; i++) out(0, 0); wav(d, "fp_ysf_garbled_n0.wav", 0);
    n = 0; call(DV_MODE_M17, 0, 0, "N0CALL/P", "ALL", 150); for (int i = 0; i < 24000; i++) out(0, 0); wav(d, "fp_m17_n0call.wav", 0);
    n = 0; call(DV_MODE_NXDN, 4242, 3101, 0, 0, 150); for (int i = 0; i < 24000; i++) out(0, 0); wav(d, "fp_nxdn_4242.wav", 0);
    return 0;
}
