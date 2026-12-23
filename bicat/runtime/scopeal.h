/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (our own design, docs/rewrite/regionscope/DESIGN.md B3). Clean room: SPEC.md, our own
 * disassembly of Icom's stock 1.40 sweep converter (E 0x201203b4 / J 0x201202d0).
 *
 * Scope auto-level estimator, shared by the runtime (scopeal.c) and the host test (tests/scopeal). One sweep = 475
 * 9-bit levels (Icom's raw sweep: 238 words, two levels per word in bits 8..16 and 17..25; 0.5 dB per unit, as REF
 * moves the trace 2 units per dB).
 *
 * Floor = the MODE of a time-averaged level histogram (128 bins of 4 units = 2 dB; each sweep decays every bin by 1/8
 * and adds its own levels): noise is the most common level of a sweep however many points carriers or FT8 bursts
 * cover, as long as noise is still the largest group, so neither moves it (a quantile estimator moves by
 * -10 log10(1 - busy fraction): +1.8 dB at a third of the span busy). The peak bin is refined by a parabola through
 * the [1 2 1]-smoothed neighbours. The floor line then follows: down by 1/4 of the gap per sweep (at once if 6 dB or more below), up at most
 * 1/2 unit (0.25 dB) per sweep (a span-wide burst cannot lift it), snapped to the estimate after a restart (band, span
 * or mode change: the caller says so) and frozen while transmitting and SAL_HOLD_TX sweeps after. */
#ifndef SCOPEAL_H
#define SCOPEAL_H
#include <stdint.h>

#define SAL_N       475          /* levels per sweep (Icom's scope: 475 points)                                */
#define SAL_NB      128          /* histogram bins of 4 raw units                                              */
#define SAL_ADD     4            /* per level and sweep; steady state <= 8 x 4 x 475 = 15,200 (fits uint16)    */
#define SAL_BASE    20           /* floor height at REF 0 dB, in display units of 0..160 (12.5 % of the height) */
#define SAL_HOLD_TX 8            /* sweeps held after a transmission (receiver recovering)                     */
#define SAL_RISE_MAX 8           /* Q4: at most 1/2 unit (0.25 dB) up per sweep                                */
#define SAL_SNAP_LOW (12 * 16)   /* Q4: an estimate 6 dB below the line snaps it down                          */

struct sal {                     /* all zero = "no floor yet": the first sweep snaps                          */
    uint16_t h[SAL_NB];          /* time-averaged histogram                                                    */
    int32_t f;                   /* floor line, raw units Q4                                                   */
    int32_t cen, half;           /* scope window at the last restart (Hz; scopeal.c)                           */
    uint8_t valid, hold;
    uint8_t seen;                /* a floor line exists (kept across a restart until the new band's snaps)    */
    uint8_t rsv;
};

static inline uint32_t sal_lvl(const volatile uint32_t *w, int i) { return w[i >> 1] >> ((i & 1) ? 17 : 8) & 0x1ffu; }

/* mode of the histogram, raw units Q4 */
static inline int32_t sal_mode(const struct sal *s)
{
    int b, best = 1; int32_t bv = -1;
    for (b = 1; b < SAL_NB - 1; b++) {
        int32_t v = s->h[b - 1] + 2 * s->h[b] + s->h[b + 1];
        if (v > bv) { bv = v; best = b; }
    }
    int32_t ym = best > 1 ? s->h[best - 2] + 2 * s->h[best - 1] + s->h[best] : bv;
    int32_t yp = best < SAL_NB - 2 ? s->h[best] + 2 * s->h[best + 1] + s->h[best + 2] : bv;
    int32_t den = ym - 2 * bv + yp, t = best * 64 + 24;                 /* bin centre: 4 b + 1.5 units, Q4     */
    if (den < 0) { int32_t d = (ym - yp) * 32 / den; t += d < -32 ? -32 : d > 32 ? 32 : d; }   /* +-1/2 bin  */
    return t;
}

/* one sweep: w = Icom's raw words, ev 0 normal, 1 transmitting (freeze), 2 band / span / mode changed (restart) */
static inline void sal_step(struct sal *s, const volatile uint32_t *w, int ev)
{
    int i;
    if (ev == 1) { s->hold = SAL_HOLD_TX; return; }
    if (ev == 2) { for (i = 0; i < SAL_NB; i++) s->h[i] = 0; s->valid = 0; s->hold = 1; return; }   /* next sweep may be stale */
    if (s->hold) { s->hold--; return; }
    for (i = 0; i < SAL_NB; i++) s->h[i] -= s->h[i] >> 3;
    for (i = 0; i < SAL_N; i++) s->h[sal_lvl(w, i) >> 2] += SAL_ADD;
    int32_t t = sal_mode(s), d = t - s->f;
    if (!s->valid) { s->f = t; s->valid = 1; s->seen = 1; return; }
    if (d < -SAL_SNAP_LOW) s->f = t;                      /* far below (a quieter band, no restart seen): snap */
    else if (d < 0) s->f += (d - 3) / 4;                  /* fall: a quarter of the gap per sweep              */
    else s->f += d > SAL_RISE_MAX ? SAL_RISE_MAX : d;     /* rise: at most 0.25 dB per sweep                   */
}

/* display offset: Icom's own is REF/5 - 80 (REF 0..400 = -20..+20 dB); in auto mode REF/5 - 40 is the floor's lift
 * above SAL_BASE (2 units per dB), so REF 0 dB puts the floor at SAL_BASE */
static inline int sal_off(const struct sal *s, uint32_t ref) { return (int)(ref / 5u) - 40 + SAL_BASE - (int)((s->f + 8) >> 4); }

#endif
