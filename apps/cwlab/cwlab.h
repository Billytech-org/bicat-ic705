/* CW lab -- five CW (Morse) decoder engines behind one streaming API.
 *
 * The same C source runs in three places:
 *   - host/cwbench      native build: the benchmark (thousands of SNR / impairment cases per engine)
 *   - CW*.APP           IC-705 apps (B-ICAT / ICAP), one per engine (app/cwapp.c)
 *   - libcwfront.so     the shared front end, called from Python to make the neural engine's training features
 * Freestanding: no malloc, no libc, no libm (cwl_math.h); each engine's whole state is one struct the caller places
 * (static on the radio, heap on the host). Input: mono int16 audio at CWL_FS = 8000 Hz (what ICAP apps receive).
 *
 * Engines (docs/CW_LAB.md, research report "Weak signal CW decoding methods"):
 *   1 MF     classic matched filter: baseband mix, low-pass that follows the speed, hysteresis slicer, adaptive timing
 *   2 FIT    window fit: every 0.5 s, brute-force speed x threshold over the last 3 s to fit 1:3:7 timing (ggmorse idea)
 *   3 SKIM   EA5JLJ's skim-ic705 decoder core (MIT, vendored unchanged): Goertzel search, adaptive filter, threshold /
 *            Viterbi AUTO detector
 *   4 BAYES  soft-decision explicit-duration HMM (Rician likelihoods, tracked amplitude, log-normal timing per element
 *            class, re-estimated per sender) + beam search over the Morse tree with a light letter model and call checks
 *   5 NN     small causal network (conv + GRU, CTC) on the shared front end's 3-band features, int8 weights
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project; engine 3 (c) 2026 Pablo Torres EA5JLJ, MIT */
#ifndef CWLAB_H
#define CWLAB_H
#include <stdint.h>

#define CWL_FS 8000

typedef struct {
    float tone_hz;      /* > 0: decode this tone (operator tuned the station in); 0: search tone_min..tone_max */
    float tone_min, tone_max;
    float wpm;          /* starting speed estimate (default 20) */
    int   matched;      /* 1 (default): pre-detection filter follows the speed; 0: fixed 100 Hz (for with/without tests) */
    float lm;           /* engine 4: language / call-sign model weight, 0 = off (random groups), 1 = default */
} cwl_cfg_t;

typedef struct {
    float tone_hz, wpm, snr_db;   /* snr_db: engine's own estimate, key-down / noise in its detection bandwidth */
    int   locked, mark;
} cwl_stat_t;

typedef struct {
    const char *id;               /* short name: MF, FIT, SKIM, BAYES, NN */
    const char *name;
    uint32_t state_bytes;         /* sizeof the engine state (the caller provides it, 8-byte aligned) */
    void (*init)(void *st, const cwl_cfg_t *cfg);
    /* feed n samples; append decoded text (ASCII, ' ' between words) to out, at most max bytes; returns bytes written */
    int  (*run)(void *st, const int16_t *x, int n, char *out, int max);
    int  (*flush)(void *st, char *out, int max);                 /* end of stream: emit what is held back */
    void (*stat)(void *st, cwl_stat_t *s);
} cwl_engine_t;

extern const cwl_engine_t cwl_eng_mf, cwl_eng_fit, cwl_eng_skim, cwl_eng_bayes, cwl_eng_nn, cwl_eng_cwdx;

static inline void cwl_cfg_default(cwl_cfg_t *c)
{
    c->tone_hz = 0; c->tone_min = 300; c->tone_max = 1200; c->wpm = 20; c->matched = 1; c->lm = 1.0f;
}
#endif
