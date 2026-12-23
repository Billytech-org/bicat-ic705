/* fsk4_tx.h - transmit audio of JT4 and PI4: phase-continuous 4-FSK with exact (fractional) symbol timing and
 * raised-cosine edges; for PI4 the beacon minute's CW identification and carrier. 8 kHz s16, pulled in pieces.
 * Header-only, freestanding (no libc, no libm, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - WSJT-X User Guide (2.7) 18.2.4: JT4 is 4-FSK at 11025 / 2520 = 4.375 baud (8000 / 4.375 = 12800 / 7 samples per
 *     symbol), tone spacing 4.375 Hz x 1, 2, 4, 9, 18, 36, 72 for JT4A..G (guide section 7 / the submode table).
 *   - PI4 specification (OZ2M / DJ5HG): symbols of 2000 / 12000 s (4000 / 3 samples), tones at -0.5, 0.5, 1.5, 2.5 x
 *     234.375 Hz from the nominal carrier; the one-minute sequence: PI4 from 0 s (24.333 s), CW call and locator from
 *     25.000 s at 12 WPM (100 ms dot), 500 ms pause after the CW, carrier until 59.500 s.
 *   - ITU-R M.1677-1 (Morse signs, via morse.h's table; dash = 3 dots, element gap = 1 dot).
 *   - Level, edges and the gaps between CW letters / words measured on the golden TX audio (tests/golden/jt4/tx,
 *     pi4/tx, data only): 26029 peak, 40-sample raised-cosine edges, letter gap 3 dots, word gap 5 dots, the carrier
 *     oscillator starting at phase 0 where the PI4 frame ends.
 * Own code. */
#ifndef FSK4_TX_H
#define FSK4_TX_H
#include <stdint.h>
#include "morse.h"

#define FSK4_AMP   26029.0f
#define FSK4_RAMP  40
#define FSK4_FS    8000u

/* sin and cos of 2 pi c, c in [0, 1) */
static void fsk4__sc(float c, float *s, float *co)
{
    c -= (float)(int)(c + 0.5f);                                /* -0.5 .. 0.5                                     */
    int q = (int)(c * 4.0f + (c >= 0 ? 0.5f : -0.5f));          /* nearest quadrant -2 .. 2                        */
    float x = (c - 0.25f * (float)q) * 6.2831853f, x2 = x * x;
    float sn = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
    float cs = 1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f)));
    switch (q & 3) { case 0: *s = sn; *co = cs; break; case 1: *s = cs; *co = -sn; break;
                     case 2: *s = -sn; *co = -cs; break; default: *s = -cs; *co = sn; break; }
}
static float fsk4__edge(uint32_t m)                             /* rising edge, m = 0 .. FSK4_RAMP - 1             */
{
    float s, c; fsk4__sc(((float)m + 0.5f) / (2.0f * FSK4_RAMP), &s, &c);
    return 0.5f * (1.0f - c);
}

#define FSK4_MAXSEG 160                                         /* CW key segments (on / off runs)                 */
struct fsk4_tx {
    const uint8_t *tones; int nsym;
    uint32_t snum, sden;                                        /* symbol of sample n = n * snum / sden            */
    float f0, df;                                               /* tone 0 and spacing, Hz                          */
    uint32_t nfsk;                                              /* samples of the 4-FSK part                       */
    uint32_t total;                                             /* all samples (PI4: the minute to 59.5 s)        */
    float fc;                                                   /* PI4: the carrier / CW tone, Hz                  */
    uint32_t seg[FSK4_MAXSEG]; int nseg;                        /* PI4: CW key edges (sample numbers, on at 0, 2 ..) */
    uint32_t carrier_at;                                        /* PI4: the carrier from here to total             */
    uint64_t ph;                                                /* phase, 2^-40 cycles                             */
    uint32_t n;                                                 /* the next sample                                 */
    float lf; uint64_t linc;                                    /* the last frequency and its step                 */
};
/* phase step of f Hz in 2^-40 cycles per sample (f rounded to 1/128 Hz: the JT4 and PI4 grids are exact there) */
static uint64_t fsk4__inc(float f) { uint64_t q = (uint64_t)(f * 128.0f + 0.5f); return (q << 40) / (128u * FSK4_FS); }

/* JT4: 206 symbols, f0 = tone 0, df = 4.375 x {1,2,4,9,18,36,72}[sub] */
static void fsk4_init_jt4(struct fsk4_tx *t, const uint8_t *tones, float f0, int sub)
{
    static const uint8_t mul[7] = { 1, 2, 4, 9, 18, 36, 72 };
    t->tones = tones; t->nsym = 206; t->snum = 7; t->sden = 12800; t->f0 = f0; t->df = 4.375f * (float)mul[sub < 0 || sub > 6 ? 0 : sub];
    t->nfsk = (206u * 12800u + 6u) / 7u; t->total = t->nfsk; t->nseg = 0; t->carrier_at = 0; t->ph = 0; t->n = 0; t->fc = 0; t->linc = 0;
}
/* PI4 beacon minute: 146 symbols at tone 0 = carrier - 117.1875 Hz, then (cw = 1) "CALL LOC" in CW from 25 s and the
 * carrier to 59.5 s; cw = 0: the frame alone */
static void fsk4_init_pi4(struct fsk4_tx *t, const uint8_t *tones, float carrier, const char *call, const char *loc, int cw)
{
    t->tones = tones; t->nsym = 146; t->snum = 3; t->sden = 4000; t->df = 234.375f; t->f0 = carrier - 117.1875f; t->fc = carrier;
    t->nfsk = (146u * 4000u + 2u) / 3u; t->ph = 0; t->n = 0; t->nseg = 0; t->linc = 0;
    if (!cw) { t->total = t->nfsk; t->carrier_at = 0; return; }
    const uint32_t dot = 800u; uint32_t at = 200000u;           /* 25.000 s                                         */
    for (int pass = 0; pass < 2; pass++) {
        const char *s = pass ? loc : call;
        if (pass) at += 2u * dot;                               /* the word gap: 3 + 2 dots                         */
        for (; *s; s++) {
            int c = *s >= 'a' && *s <= 'z' ? *s - 32 : *s, code = cw_code(c);
            if (c == ' ') { at += 2u * dot; continue; }
            if (code <= 1) continue;
            int nb = 0; while ((code >> (nb + 1)) != 0) nb++;      /* elements after the leading 1 marker              */
            for (int b = nb - 1; b >= 0 && t->nseg < FSK4_MAXSEG - 2; b--) {
                uint32_t len = (code >> b & 1) ? 3u * dot : dot;
                t->seg[t->nseg++] = at; t->seg[t->nseg++] = at + len;
                at += len + dot;
            }
            at += 2u * dot;                                     /* letter gap: 3 dots in all                        */
        }
    }
    t->carrier_at = at - 3u * dot + 5u * dot;                   /* 500 ms after the last element                    */
    t->total = 476000u;                                         /* 59.500 s                                         */
}
/* the next up to max samples; returns the count (0 = done) */
static int fsk4_audio(struct fsk4_tx *t, int16_t *out, int max)
{
    int k = 0;
    while (k < max && t->n < t->total) {
        uint32_t n = t->n; float a = 0, f;
        if (n < t->nfsk) {
            uint32_t s = (uint32_t)((uint64_t)n * t->snum / t->sden); if ((int)s >= t->nsym) s = (uint32_t)t->nsym - 1u;
            f = t->f0 + t->df * (float)t->tones[s];
            a = n < FSK4_RAMP ? fsk4__edge(n) : t->nfsk - 1u - n < FSK4_RAMP ? fsk4__edge(t->nfsk - 1u - n) : 1.0f;
        } else {
            f = t->fc; uint32_t on = 0, off = 0;
            if (n >= t->carrier_at) { on = t->carrier_at; off = t->total; }
            else for (int i = 0; i < t->nseg; i += 2) if (n >= t->seg[i] && n < t->seg[i + 1]) { on = t->seg[i]; off = t->seg[i + 1]; break; }
            if (off) { uint32_t m0 = n - on, m1 = off - 1u - n; a = m0 < FSK4_RAMP ? fsk4__edge(m0) : m1 < FSK4_RAMP ? fsk4__edge(m1) : 1.0f; }
        }
        float s, c; fsk4__sc((float)(uint32_t)(t->ph >> 16) * (1.0f / 16777216.0f), &s, &c);
        float v = s * a * FSK4_AMP;
        out[k++] = (int16_t)(v >= 0 ? (int)(v + 0.5f) : -(int)(0.5f - v));
        if (f != t->lf || !t->linc) { t->lf = f; t->linc = fsk4__inc(f); }
        t->ph = n + 1u == t->nfsk ? 0 : (t->ph + t->linc) & 0xffffffffffull;   /* CW / carrier: phase 0 at the frame end */
        t->n++;
    }
    return k;
}
#endif
