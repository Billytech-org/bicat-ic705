/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * B-BIT 2.4 measured signal report: {RST} and {SNR}. Pure logic shared by the app (bbit2.c, Thumb-2) and its host
 * test (test/t_rpt.c): no B-ICAT calls, no libc. Own code. It is an estimate, and the manual says so.
 *
 * What is measured (rp_line, once per waterfall line = 512 samples, 64 ms, only while the decoder hears a signal):
 *   signal  the power of the waterfall bins (wf.h: 512-point Hann FFT, 15.625 Hz bins) across the tracked signal (its
 *           width around the RX marker, + e bins each side for the window's spread and, PSK, the sidebars), minus the
 *           noise in them;
 *   noise   the mean power per bin in 12 bins on each side, 3 bins clear of the signal; the quieter side counts (a
 *           neighbour on one side does not lift the floor);
 *   SNR     10 log10(signal / (noise per bin x 160)): 160 bins = 2500 Hz, the usual "SNR in 2.5 kHz" (by Parseval a
 *           tone's bins and the noise per bin carry the same window gain, so the ratio needs no correction);
 *   IMD     (PSK / QPSK) the power outside the signal's own width (where the IMD sidebar pairs fall) against the power
 *           inside it, both less the noise; judged only when the signal stands 7 dB over the noise in those bins
 *           (below that no sidebar pair is visible on a waterfall, and the figure would be the noise's);
 *   q       the decoder's own quality figure, averaged: PSK / QPSK the phase quality (psk.h dcd, 0-100), RTTY the
 *           decision margin (rtty.h dcd), CW the key-down over key-up envelope ratio, 4 x its dB (morse.h pk / nf),
 *           Olivia / Contestia the lock's sync figure (olivia.h dcd), DominoEX / THOR / MFSK the SIG figure (mfsk.h dcd).
 * The over: the sums restart at the first line with a signal after our own transmission, so a report sent after their
 * over describes that over; until the new over has 1 s of signal the last over's figures stay. A retune (more than half
 * the signal's width) or a mode change clears everything: until a signal is heard {RST} sends the fixed report.
 *
 * Tables (also docs/manual/BBIT2_MANUAL.md chapter 17), read off the bench (test/t_rpt.c --bench: our own transmitter
 * + white noise at a known SNR -> our receiver -> the app's measurement):
 *   S, RST (all modes)  SNR in 2.5 kHz: S1 below -15 dB, then one S-unit per 5 dB: S2 -15, S3 -10, S4 -5, S5 0, S6 +5,
 *                       S7 +10, S8 +15, S9 from +20 dB.
 *   S, RSQ              the RSQ scale's odd steps: S1 below -15, S3 from -15, S5 from -5, S7 from +5, S9 from +15 dB.
 *   R (RST and RSQ)     RSQ's readability by the share of text copied (R5 95 %+, R4 80 %, R3 40 %, R2 20 %, R1 0 %):
 *                       RP_R holds per mode family the q at which the bench measured 5 / 20 / 60 / 80 % character
 *                       errors; q at or above the first: R5, the second R4, the third R3, the fourth R2, else R1.
 *   T                   9: B-BIT cannot hear a tone's purity.
 *   Q, RSQ (PSK, QPSK)  RSQ's quality (9 clean, 7 one barely visible sidebar pair, 5 one easily visible pair, 3 several
 *                       pairs, 1 splatter) from the IMD figure: Q9 up to -23 dB, Q7 -20, Q5 -17.5, Q3 -15, else Q1. On
 *                       the bench a clean transmitter reads -25 to -33 dB; clipped at 70 / 50 / 35 / 20 % of its peak
 *                       about -24 / -20 / -17 / -15 dB.
 * RSQ (Readability, Strength, Quality) for PSK / digital modes: the scales as published in Wikipedia's "R-S-T system"
 * and on hamradio.me's RST / RSQ page. */
#ifndef BBRPT_H
#define BBRPT_H
#include <stdint.h>

enum { RP_PSK, RP_QPSK, RP_RTTY, RP_CW, RP_OL, RP_MF, RP_NF };
static const uint8_t RP_R[RP_NF][4] = {                 /* q for R5, R4, R3, R2 (5 / 20 / 60 / 80 % errors)          */
    /* PSK31/63/125         */ { 65, 52, 40, 33 },
    /* QPSK31/63/125        */ { 94, 88, 85, 82 },
    /* RTTY                 */ { 61, 51, 45, 41 },
    /* CW                   */ { 65, 61, 56, 54 },
    /* Olivia, Contestia    */ { 98, 85, 60, 50 },
    /* DominoEX, THOR, MFSK */ { 65, 50, 38, 31 } };
static const uint8_t RP_Q[4] = { 46, 40, 35, 30 };       /* -2 x IMD dB for Q9, Q7, Q5, Q3                           */

/* the sums of the over being heard, and the figures of the last over (taken when a new over starts) */
struct rp { float s, c, nl, nh, q, ls, lq, li; uint32_t ns, nc; uint16_t k; uint8_t fresh, lv; };
#define RP_MIN 16                                        /* lines (1 s) before an over counts                        */
static int rp__calc(const struct rp *r, float *snr, float *q, float *imd);

static float rp__exp2(float l)                           /* the inverse of wf.h's wf__log2 (exact round trip)        */
{
    if (l < -126.f) l = -126.f;
    union { float f; uint32_t u; } q; q.u = (uint32_t)((l + 127.f) * 8388608.f); return q.f;
}
static float rp__db(float v)                             /* 10 log10(v): wf.h's log2, corrected (+-0.05 dB)          */
{
    union { float f; uint32_t u; } q = { v }; float m = (float)(q.u & 0x7fffff) * (1.0f / 8388608.0f);
    return 3.0103f * ((float)((int)(q.u >> 23) - 127) + m + 0.3466f * m * (1.f - m));
}
/* one waterfall line: lp = log2 power per bin (nbin bins); the signal centred on bin c, hw bins each side (its width
 * / 2) + e bins; gate = the decoder hears it, q = its quality figure. Bins within hw + 0.5 of c are the core */
static void rp_line(struct rp *r, const float *lp, int nbin, float c, float hw, int e, int gate, float q)
{
    int b0 = (int)(c - hw) - e, b1 = (int)(c + hw) + e;
    if (!gate) return;
    if (r->fresh) {                                      /* a new over: the last one's figures kept (1 s or more)    */
        if (r->k >= RP_MIN) r->lv = (uint8_t)rp__calc(r, &r->ls, &r->lq, &r->li);
        r->s = r->c = r->nl = r->nh = r->q = 0; r->ns = r->nc = 0; r->k = 0; r->fresh = 0;
    }
    float s = 0, cs = 0, lo = 0, hi = 0; int nl = 0, nh = 0, ns = 0, nc = 0;
    for (int b = b0 - 14; b <= b1 + 14; b++) {
        if (b < 0 || b >= nbin) continue;
        float p = rp__exp2(lp[b]), d = (float)b - c;
        if (b >= b0 && b <= b1) { s += p; ns++; if (d <= hw + 0.5f && d >= -hw - 0.5f) { cs += p; nc++; } }
        else if (b < b0 - 2) { lo += p; nl++; } else if (b > b1 + 2) { hi += p; nh++; }
    }
    if (!nl && !nh) return;
    lo = nl ? lo / (float)nl : hi / (float)nh; hi = nh ? hi / (float)nh : lo;
    r->s += s; r->c += cs; r->ns += (uint32_t)ns; r->nc += (uint32_t)nc; r->nl += lo; r->nh += hi; r->q += q;
    if (r->k < 60000) r->k++;
}
/* the over's figures: SNR in 2.5 kHz (dB, -30 at the least), the mean quality figure, the IMD figure (dB; -40 = clean
 * or not judged) */
static int rp__calc(const struct rp *r, float *snr, float *q, float *imd)
{
    float n = (r->nl < r->nh ? r->nl : r->nh) / (float)r->k;   /* noise per bin and line                         */
    float s = r->s - n * (float)r->ns, c = r->c - n * (float)r->nc, sh = s - c, nk = n * 160.f * (float)r->k;
    *snr = s > nk * 0.001f ? rp__db(s / nk) : -30.f;
    *imd = s > 5.f * n * (float)r->ns && sh > c * 1e-4f ? rp__db(sh / c) : -40.f;
    *q = r->q / (float)r->k;
    return 1;
}
/* the report's figures: this over once it has 1 s, else the last over's; 0 = nothing measured yet */
static int rp_get(const struct rp *r, float *snr, float *q, float *imd)
{
    if (r->k >= RP_MIN) return rp__calc(r, snr, q, imd);
    if (!r->lv) return 0;
    *snr = r->ls; *q = r->lq; *imd = r->li; return 1;
}
/* a retune or a mode change: another signal, nothing measured yet */
static void rp_clear(struct rp *r) { r->k = 0; r->lv = 0; r->fresh = 1; }
static int rp__lvl(float q, const uint8_t *t) { int i = 0; while (i < 4 && q < (float)t[i]) i++; return i; }
/* the report: RST, or RSQ (rsq and PSK / QPSK); out gets 3 digits + NUL; returns the end */
static char *rp_fmt(char *out, int fam, int rsq, float snr, float q, float imd)
{
    int s = (int)((snr + 25.f) * 0.2f);
    if (snr < -25.f || s < 1) s = 1;
    if (s > 9) s = 9;
    rsq = rsq && fam <= RP_QPSK;
    if (rsq && !(s & 1)) s++;                            /* RSQ's odd strength steps                                 */
    out[0] = (char)('5' - rp__lvl(q, RP_R[fam])); out[1] = (char)('0' + s);
    out[2] = (char)(rsq ? '9' - 2 * rp__lvl(-2.f * imd, RP_Q) : '9'); out[3] = 0;
    return out + 3;
}
/* {SNR}: "-12", "+3", "0" */
static char *rp_snr(char *p, float snr)
{
    int v = (int)(snr < 0 ? snr - 0.5f : snr + 0.5f);
    if (v < 0) { *p++ = '-'; v = -v; } else if (v) *p++ = '+';
    if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10); *p = 0; return p;
}
#endif
