/* jt65_msg.h - JT65 (A/B/C) and JT9 (A) channel symbols from the 72-bit JT message (jt4_msg.h packing), and a
 * continuous-phase tone generator for both. Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - J. Taylor K1JT, "The JT65 Communications Protocol", QEX Sept./Oct. 2005, sections 4-8: the 72-bit message as
 *     twelve 6-bit symbols (MSB first), RS(63,12) (rs63.h), the 7 x 9 interleaver (written by rows, read by columns),
 *     binary-to-Gray coding, 126 intervals of 4096 / 11025 s, the 126-bit sync vector (Figure 3), sync tone at the
 *     signal's base frequency, data symbol N at base + (N + 2) x 2.6917 x m Hz (m = 1, 2, 4 for A, B, C), start at
 *     t = 1 s of the UTC minute; the report "OOO" by reversing sync and data positions.
 *   - WSJT-X User Guide (2.7) 18.2.5 JT9: the JT4 K = 32 r = 1/2 code (wspr_fec.h), 206 code bits, 9-FSK at
 *     12000 / 6912 baud, tone spacing = keying rate, tone 0 = sync, sync symbols 1, 2, 5, 10, 16, 23, 33, 35, 51, 52,
 *     55, 60, 66, 73, 83, 85 (numbered from 1), 85 symbols; 18.2.6 JT65 (the same sync vector).
 *   - Measured (data only) on the channel symbols the jt65code / jt9code / jt4code programs of the Debian wsjtx
 *     2.6.1 package print, used as black boxes (apps/jt65/test/derive.py): JT65 codeword order (parity first, message
 *     symbol i at codeword index 51 + i) and interleaver direction (channel slot i x 9 + j <- codeword j x 7 + i);
 *     JT9 data symbols = the 206 interleaved code bits of JT4 (wspr_ilv_map, one 0 bit appended) in groups of three,
 *     MSB first, Gray coded, tone = Gray value + 1.
 * Written from those descriptions and measurements; no other implementation consulted. */
#ifndef JT65_MSG_H
#define JT65_MSG_H
#include <stdint.h>
#include "jt4_msg.h"
#include "rs63.h"

#define JT65_NSYM 126
#define JT9_NSYM  85
#define JT9_NDATA 69

/* JT65 sync vector (QEX 2005 Figure 3), symbol 0 first, LSB-first words */
static const uint32_t jt65_sync_w[4] = { 0x89a2bf19u, 0xcd58f6f3u, 0x4b01812au, 0x3fc24cabu };
static inline int jt65_sync(int i) { return (int)(jt65_sync_w[i >> 5] >> (i & 31) & 1u); }
/* JT9 sync symbols (0-based: the guide's numbers - 1) as a bit mask */
static const uint32_t jt9_sync_w[3] = { 0x00408213u, 0x084c0005u, 0x00140102u };
static inline int jt9_sync(int i) { return (int)(jt9_sync_w[i >> 5] >> (i & 31) & 1u); }

static inline uint8_t jt65_gray(uint8_t n) { return (uint8_t)(n ^ (n >> 1)); }
static inline uint8_t jt65_igray(uint8_t g) { uint8_t n = 0; while (g) { n ^= g; g >>= 1; } return n; }

/* 72 bits (9 bytes, MSB first) <-> twelve 6-bit symbols */
static void jt65_d2s(const uint8_t d[9], uint8_t s[12])
{
    for (int i = 0; i < 12; i++) { int v = 0; for (int b = 0; b < 6; b++) { int p = i * 6 + b; v = v << 1 | (d[p >> 3] >> (7 - (p & 7)) & 1); } s[i] = (uint8_t)v; }
}
static void jt65_s2d(const uint8_t s[12], uint8_t d[9])
{
    for (int i = 0; i < 9; i++) d[i] = 0;
    for (int i = 0; i < 12; i++) for (int b = 0; b < 6; b++) { int p = i * 6 + b; if (s[i] >> (5 - b) & 1) d[p >> 3] |= (uint8_t)(0x80 >> (p & 7)); }
}
/* interleaver: channel slot of codeword index k */
static inline int jt65_ilv(int k) { return (k % 7) * 9 + k / 7; }

/* JT65: 72 bits -> 63 data symbols in transmit order (values 0..63, already Gray coded) */
static void jt65_data(const uint8_t d[9], uint8_t out[63])
{
    uint8_t s[12], c[63]; jt65_d2s(d, s); rs63_encode(s, c);
    for (int k = 0; k < 63; k++) out[jt65_ilv(k)] = jt65_gray(c[k]);
}
/* JT65: 126 tone numbers: 0 = sync tone, N + 2 for data value N (pol 1 = "OOO": positions reversed) */
static void jt65_tones(const uint8_t d[9], int pol, uint8_t t[JT65_NSYM])
{
    uint8_t v[63]; jt65_data(d, v);
    for (int i = 0, k = 0; i < JT65_NSYM; i++) t[i] = (uint8_t)(jt65_sync(i) ^ pol ? 0 : v[k++] + 2);
}
/* JT9: 72 bits -> 85 tone numbers 0..8 */
static void jt9_tones(const uint8_t d[9], uint8_t t[JT9_NSYM])
{
    uint8_t code[206], map[206], ib[207];
    wspr_cc_encode(d, 72, code); wspr_ilv_map(206, map);
    for (int p = 0; p < 206; p++) ib[map[p]] = code[p];
    ib[206] = 0;
    for (int i = 0, k = 0; i < JT9_NSYM; i++) {
        if (jt9_sync(i)) { t[i] = 0; continue; }
        uint8_t v = (uint8_t)(ib[3 * k] << 2 | ib[3 * k + 1] << 1 | ib[3 * k + 2]); k++;
        t[i] = (uint8_t)(jt65_gray(v) + 1);
    }
}

/* ---------------------------------------------------------------- modes */
struct jt65_mode {
    int jt9;                             /* 0 JT65, 1 JT9                                                           */
    int sub;                             /* JT65 0..2 = A..C; JT9 0..7 = A..H (slow submodes: spacing x 2^sub)       */
    uint32_t sps_num, sps_den;           /* samples per symbol at 8 kHz                                             */
    float baud, df;                      /* keying rate, tone spacing                                               */
    int nsym, ntone;                     /* channel symbols; tone positions above the sync tone (incl. it)          */
};
static void jt65_mode_set(struct jt65_mode *m, int jt9, int sub)
{
    m->jt9 = jt9;
    if (jt9) {
        if (sub < 0 || sub > 7) sub = 0;
        m->sub = sub; m->sps_num = 4608u; m->sps_den = 1u; m->baud = 12000.0f / 6912.0f;
        m->df = m->baud * (float)(1 << sub); m->nsym = JT9_NSYM; m->ntone = 9;
    } else {
        if (sub < 0 || sub > 2) sub = 0;
        m->sub = sub; m->sps_num = 1310720u; m->sps_den = 441u;  /* 4096 x 8000 / 11025                          */
        m->baud = 11025.0f / 4096.0f; m->df = m->baud * (float)(1 << sub); m->nsym = JT65_NSYM; m->ntone = 66;
    }
}

/* ---------------------------------------------------------------- tone generator (8 kHz, continuous phase) */
struct jt65_gen {
    const struct jt65_mode *M; const uint8_t *tones; float f0, amp;
    uint32_t n, total;                   /* sample counter, samples in the transmission                             */
    float c, s, wc, ws; int cur;         /* oscillator phasor and its step                                          */
};
static float jt65__sin(float x);         /* own: below (no libm)                                                     */
static void jt65_gen_init(struct jt65_gen *G, const struct jt65_mode *M, const uint8_t *tones, float f0, float amp)
{
    G->M = M; G->tones = tones; G->f0 = f0; G->amp = amp; G->n = 0; G->c = 1; G->s = 0; G->cur = -1;
    G->total = (uint32_t)((uint64_t)M->nsym * M->sps_num / M->sps_den);
}
static float jt65__sin(float x)                                 /* sin, |x| <= pi                                 */
{
    float x2 = x * x;
    return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f * (1.0f - x2 / 110.0f)))));
}
/* up to n samples; returns the number written (0 at the end) */
static int jt65_gen_audio(struct jt65_gen *G, int16_t *out, int n)
{
    int k = 0;
    while (k < n && G->n < G->total) {
        int sym = (int)((uint64_t)G->n * G->M->sps_den / G->M->sps_num);
        if (sym != G->cur) {
            G->cur = sym;
            float w = 6.28318531f * (G->f0 + G->M->df * (float)G->tones[sym]) / 8000.0f;
            while (w > 3.14159265f) w -= 6.28318531f;
            G->ws = jt65__sin(w); G->wc = jt65__sin(1.57079633f - (w < 0 ? -w : w));   /* cos w = sin(pi/2 - |w|)  */
            float g = 1.5f - 0.5f * (G->c * G->c + G->s * G->s); G->c *= g; G->s *= g;
        }
        float e = 1.0f; uint32_t r = G->n < G->total - 1u - G->n ? G->n : G->total - 1u - G->n;   /* edges: 40-sample  */
        if (r < 40u) { float x = ((float)r + 0.5f) / 40.0f; e = x * x * (3.0f - 2.0f * x); }            /* smoothstep ramp */
        out[k++] = (int16_t)(G->amp * e * G->s);
        float u = G->c * G->wc - G->s * G->ws; G->s = G->c * G->ws + G->s * G->wc; G->c = u;
        G->n++;
    }
    return k;
}
#endif
