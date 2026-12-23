/* CW lab shared front end (engines MF, FIT, BAYES, NN): tone acquisition, channel, AFC.
 *
 *  8 kHz int16 --+-- Goertzel bank, N = 512 (15.6 Hz bins, 64 ms blocks) over tone_min..tone_max:
 *                |   per bin a 1.5 s average of power and power^2. A bin is a candidate when its power is > 4 dB over
 *                |   the band's 30th percentile AND it is keyed (variance/mean^2 > 0.25: rejects carriers / birdies).
 *                |   It must also switch on and off: its power crosses the midpoint between the band floor and its
 *                |   average more than ~3 times per 1.5 s (a carrier that just stopped crosses once, Morse many times). Lock after 8 stable blocks (0.5 s); retune only if a candidate > 25 Hz away beats the current
 *                |   tone by 3 dB for 2 s (station change). Parabolic interpolation -> tone to ~1-2 Hz.
 *                +-- channel: NCO (complex rotator) -> 8-sample boxcar decimate to 1 kHz -> 2-pole Butterworth low-pass
 *                    on I and Q with fc = 0.6 x baud (baud = WPM / 1.2 Hz) when speed-matched, else 100 Hz ->
 *                    power p = I^2 + Q^2 at 1 kHz.
 *                    AFC: phase step of the filtered I/Q during key-down (p > 6 x noise) steers the NCO, time constant
 *                    ~0.5 s, held within +-100 Hz of the locked tone.
 *                    Optional side channels (NN): the same chain at tone -60 Hz and tone +60 Hz.
 *  noise: asymmetric average of p (falls fast, rises slowly) ~ a low percentile of the channel power.
 *  replay: the last 2 s of input audio are kept; when the tone locks (or retunes), cwl_front_replay() runs them again
 *  through the newly tuned channel, so the start of a transmission heard before the lock is decoded too. A first pass
 *  measures the channel power's 30th / 80th / 90th percentiles (lev30/80/90) so engines start with settled levels.
 * SPDX-License-Identifier: MIT */
#ifndef CWL_FRONT_H
#define CWL_FRONT_H
#include "cwlab.h"
#include "cwl_util.h"

#define CWL_GN   512                 /* Goertzel block                                     */
#define CWL_NB   80                  /* max bins (80 x 15.625 Hz = 1250 Hz of search span) */
#define CWL_HIST 16000               /* 2 s of 8 kHz audio kept for the replay at lock     */

typedef struct {
    float cr, ci, wr, wi;            /* NCO rotator and step                               */
    float ai, aq; int dn;            /* boxcar accumulator                                 */
    float zi[2], zq[2];              /* biquad DF2T states                                 */
} cwl_chan_t;

typedef struct {
    /* acquisition */
    int   acq, nb, k0, gn, renorm;
    float gc[CWL_NB], s1[CWL_NB], s2[CWL_NB], pm[CWL_NB], pm2[CWL_NB];
    float tr[CWL_NB]; uint8_t up[CWL_NB];   /* on/off crossing rate per bin (1.5 s average), current side */
    int   blocks, cand_k, cand_n, alt_n, locked, retuned;
    float lock_tone, best_score;
    /* channel(s) */
    float tone, fc, fc_wpm; int matched, side;
    float b0, b1, b2, a1, a2;
    cwl_chan_t ch[3];                /* 0 centre, 1 = tone - 60 Hz, 2 = tone + 60 Hz       */
    float pi_prev, pq_prev, noise;
    uint32_t t_ms;
    int16_t hist[CWL_HIST]; int hp, hn, replay;
    float rp[CWL_HIST / 8];         /* replay pass 1: channel power at 1 kHz                     */
    float lev30, lev80, lev90;       /* its 30th / 80th / 90th percentiles (seed engines' levels)  */
} cwl_front_t;

typedef struct { float p, pl, pr, i, q; } cwl_samp_t;   /* one 1 kHz output                */

void cwl_front_init(cwl_front_t *f, const cwl_cfg_t *c, int side);
void cwl_front_set_speed(cwl_front_t *f, float wpm);     /* re-design the low-pass if > 12 % off   */
void cwl_front_set_fc(cwl_front_t *f, float fc_hz);      /* fixed low-pass (NN front end)          */
int  cwl_front_push(cwl_front_t *f, int16_t x, cwl_samp_t *o);   /* 1 when o holds a new 1 kHz sample */
/* after cwl_front_push, if f->replay: re-run the kept audio through the (re)tuned channel, cb gets each sample */
void cwl_front_replay(cwl_front_t *f, void (*cb)(void *u, const cwl_samp_t *s), void *u);
#endif
