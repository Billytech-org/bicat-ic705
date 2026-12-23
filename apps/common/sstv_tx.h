/* SSTV transmit sequence for every mode in sstv_rx.h (28 modes since sstv24: Martin M1-M4, Scottie S1-S4 / DX,
 * Robot 12 / 24 / 36 / 72, Robot B/W 8 / 12 / 24, PD 50-290, Wraase SC2-180, Pasokon P3 / P5 / P7, AVT 90),
 * independent of the audio output: the caller supplies the tone generator, the picture lines and a progress hook, so
 * the app and the host test (apps/sstv/test/sstvtx.c, decoded by sstv_rx.h) run the same code.
 * Timings: JL Barber, "Proposal for SSTV mode specifications" (Dayton 2000); M. Bruchanov OK2MNM, "Image Communication
 * on Short Waves" (sstv-handbook.com) for M3/M4, S3/S4, Robot 12/24, Robot B/W, AVT 90. Robot / PD colour: BT.601
 * studio range (Barber appendix B).
 *   sstv_tx_send(mode, &cb)   cb.tone(hz, ms) (hz 0 = silence), cb.line(y) -> sw x RGB, cb.progress(k, n) != 0 aborts
 * The source picture is sw x sh (cb.sw / cb.sh; 0 = the classic 320 x 256): scan line k takes picture row k * sh / lines,
 * and each scan sends the row's sw pixels in the scan's time. With a 320 x 256 source the nine modes of SSTV 0.4 send
 * exactly what they sent before (apps/sstv/test/compat.sh); the app gives card pictures at the mode's own size.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef SSTV_TX_H
#define SSTV_TX_H
#include "sstv_rx.h"
#define STX_W 320
#define STX_H 256
struct sstv_tx_cb {
    void (*tone)(double hz, double ms);
    const uint8_t *(*line)(int y);                 /* source picture row 0..sh-1, sw RGB triplets                  */
    int (*progress)(int k, int n, const uint8_t *rgb, int y);   /* after each sync period; non-zero: stop          */
    int sw, sh;                                    /* source size; 0: 320 x 256                                     */
};
static int stx__w;
static void stx__scan(const struct sstv_tx_cb *c, const uint8_t *v, int stride, double ms)
{
    double px = ms / stx__w;
    for (int x = 0; x < stx__w; x++) c->tone(1500.0 + 800.0 * v[x * stride] / 255.0, px);
}
static void stx__yuv(const uint8_t *rgb, uint8_t *Y, uint8_t *R_, uint8_t *B_)
{
    for (int x = 0; x < stx__w; x++) {
        int r = rgb[x * 3], g = rgb[x * 3 + 1], b = rgb[x * 3 + 2];
        Y[x] = (uint8_t)(16 + (65738 * r + 129057 * g + 25064 * b) / 256000);
        int v = 128 + (112439 * r - 94154 * g - 18285 * b) / 256000; R_[x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        v = 128 + (-37945 * r - 74494 * g + 112439 * b) / 256000; B_[x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}
static double sstv_tx_seconds(int m)
{
    const struct sstv_mode *M = &SSTV_MODES[m];
    return (double)srx__period(M) * srx__nsync(M) / 1000.0 + 0.91 + (M->kind == SRX_AVT ? SRX_AVT_HDR / 1000.0 : 0);   /* + VIS */
}
static void stx__avt_header(const struct sstv_tx_cb *c)   /* OK2MNM 4.2.5: mode bits 101 (AVT 90), a 5-bit count  */
{
    for (int k = 0; k < 32; k++) {
        int word = 0x5 << 5 | k, w16 = word << 8 | (~word & 0xff);
        c->tone(1900, SRX_AVT_BIT);
        for (int b = 15; b >= 0; b--) c->tone(w16 >> b & 1 ? 2200 : 1600, SRX_AVT_BIT);
    }
}
static void sstv_tx_send(int mode, const struct sstv_tx_cb *c)
{
    const struct sstv_mode *M = &SSTV_MODES[mode];
    static uint8_t Y0[SRX_WMAX], Y1[SRX_WMAX], RY[SRX_WMAX], BY[SRX_WMAX], r2[SRX_WMAX], b2[SRX_WMAX];
    int SH = c->sh > 0 ? c->sh : STX_H; stx__w = c->sw > 0 && c->sw <= SRX_WMAX ? c->sw : STX_W;
    c->tone(1900, 300); c->tone(1200, 10); c->tone(1900, 300); c->tone(1200, 30);   /* VIS                        */
    int par = 0;
    for (int b = 0; b < 7; b++) { int bit = M->vis >> b & 1; par ^= bit; c->tone(bit ? 1100 : 1300, 30); }
    c->tone(par ? 1100 : 1300, 30); c->tone(1200, 30);
    if (M->kind == SRX_SCOTTIE) c->tone(1200, M->sync);                  /* Scottie: starting sync              */
    if (M->kind == SRX_AVT) stx__avt_header(c);
    int nl = srx__nsync(M);
    for (int k = 0; k < nl; k++) {
        int y = (M->kind == SRX_PD ? 2 * k : k) * SH / M->h;
        const uint8_t *L = c->line(y);
        switch (M->kind) {
        case SRX_MARTIN: case SRX_AVT: {                                 /* sync, porch, three scans with gaps   */
            int c0 = M->ord == SRX_GBR ? 1 : 0, c1 = M->ord == SRX_GBR ? 2 : 1, c2 = M->ord == SRX_GBR ? 0 : 2;
            if (M->sync > 0) { c->tone(1200, M->sync); c->tone(1500, M->porch); }
            stx__scan(c, L + c0, 3, M->scan); if (M->sep > 0) c->tone(1500, M->sep);
            stx__scan(c, L + c1, 3, M->scan); if (M->sep > 0) c->tone(1500, M->sep);
            stx__scan(c, L + c2, 3, M->scan); if (M->sep > 0) c->tone(1500, M->sep);
            break; }
        case SRX_SCOTTIE:
            c->tone(1500, M->sep); stx__scan(c, L + 1, 3, M->scan); c->tone(1500, M->sep); stx__scan(c, L + 2, 3, M->scan);
            c->tone(1200, M->sync); c->tone(1500, M->porch); stx__scan(c, L, 3, M->scan);
            break;
        case SRX_ROBOT36: {                                              /* Y, then R-Y (even) or B-Y (odd); the    */
            stx__yuv(L, Y0, RY, BY);                                     /* chroma averaged with the next row      */
            stx__yuv(c->line(y + 1 < SH ? (k + 1) * SH / M->h : y), Y1, r2, b2);
            for (int x = 0; x < stx__w; x++) { RY[x] = (uint8_t)((RY[x] + r2[x]) / 2); BY[x] = (uint8_t)((BY[x] + b2[x]) / 2); }
            c->tone(1200, M->sync); if (M->porch > 0) c->tone(1500, M->porch); stx__scan(c, Y0, 1, M->scan);
            if (!(k & 1)) { c->tone(1500, M->sep); if (M->p2 > 0) c->tone(1900, M->p2); stx__scan(c, RY, 1, M->scan / 2); }
            else          { c->tone(2300, M->sep); if (M->p2 > 0) c->tone(1900, M->p2); stx__scan(c, BY, 1, M->scan / 2); }
            L = c->line(y);
            break; }
        case SRX_ROBOT72:                                                /* Y, R-Y, B-Y of the same row (Barber:   */
            stx__yuv(L, Y0, RY, BY);                                     /* the second porch is 1500 Hz)           */
            c->tone(1200, M->sync); c->tone(1500, M->porch); stx__scan(c, Y0, 1, M->scan);
            c->tone(1500, M->sep); c->tone(1900, M->p2); stx__scan(c, RY, 1, M->scan / 2);
            c->tone(2300, M->sep); c->tone(1500, M->p2); stx__scan(c, BY, 1, M->scan / 2);
            break;
        case SRX_BW:                                                     /* luminance (BT.601 weights, full range) */
            for (int x = 0; x < stx__w; x++) Y0[x] = (uint8_t)((77 * L[x * 3] + 150 * L[x * 3 + 1] + 29 * L[x * 3 + 2]) >> 8);
            c->tone(1200, M->sync); if (M->porch > 0) c->tone(1500, M->porch); stx__scan(c, Y0, 1, M->scan);
            break;
        default: {                                                       /* PD: Y0, R-Y, B-Y, Y1 for two rows      */
            stx__yuv(L, Y0, RY, BY);
            stx__yuv(c->line((2 * k + 1) * SH / M->h), Y1, r2, b2);
            for (int x = 0; x < stx__w; x++) { RY[x] = (uint8_t)((RY[x] + r2[x]) / 2); BY[x] = (uint8_t)((BY[x] + b2[x]) / 2); }
            c->tone(1200, M->sync); c->tone(1500, M->porch);
            stx__scan(c, Y0, 1, M->scan); stx__scan(c, RY, 1, M->scan); stx__scan(c, BY, 1, M->scan); stx__scan(c, Y1, 1, M->scan);
            L = c->line(y);
            break; }
        }
        if (c->progress && c->progress(k, nl, L, y)) return;
    }
    c->tone(1500, 50);
}
#endif
