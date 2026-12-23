/* CW lab engine 2 "FIT": window fit of speed and threshold (the idea of ggerganov's ggmorse, written for the CW lab).
 *   front end (cwl_front) -> amplitude at 5 ms ticks, the last 3 s kept
 *   every 0.5 s: thresholds at 20..70 % between the window's 20th and 95th amplitude percentiles x speeds 5..50 WPM:
 *   binarise, run-length encode, cost = mean |log(run / nearest of 1, 3 (marks) or 1, 3, 7 (gaps) units)|, small
 *   bonus for the previous speed; the best pair decodes the window; characters are emitted once they are 0.5 s old
 *   (the newest part of the window can still change). Squelch: 95th / 20th percentile < 2.
 * SPDX-License-Identifier: MIT */
#include "cwl_front.h"

#define TK   5                      /* ms per tick                         */
#define WIN  600                    /* 3 s window                          */
#define HOP  100                    /* decide every 0.5 s                  */
#define GUARD 100                   /* emit what is at least 0.5 s old     */
#define MAXRUN 300

typedef struct {
    cwl_front_t fe;
    cwl_morse_t mo;
    float acc; int accn;
    float a[WIN]; int wp, filled;   /* ring of amplitudes                  */
    uint32_t tick, frontier;        /* absolute tick count; last emitted   */
    int   hop, best_wpm;
    float best_thr, unit;
    char  last;
    /* scratch */
    uint8_t  rk[MAXRUN]; uint16_t rl[MAXRUN]; float lg[MAXRUN];
    float  srt[WIN];
} fit_t;

static void fit_init(void *st, const cwl_cfg_t *c)
{
    fit_t *f = st;
    char *p = st; for (unsigned i = 0; i < sizeof *f; i++) p[i] = 0;
    cwl_front_init(&f->fe, c, 0);
    cwl_morse_init(&f->mo);
    f->best_wpm = c->wpm > 0 ? (int)c->wpm : 20;
    cwl_front_set_speed(&f->fe, 1.25f * (float)f->best_wpm);
}

static float pct(fit_t *f, int n, float q)          /* q-quantile of the window (selection on a copy) */
{
    for (int i = 0; i < n; i++) f->srt[i] = f->a[i];
    int k = (int)(q * (float)(n - 1)), lo = 0, hi = n - 1;
    while (lo < hi) {                               /* quickselect */
        float piv = f->srt[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j) {
            while (f->srt[i] < piv) i++;
            while (f->srt[j] > piv) j--;
            if (i <= j) { float t = f->srt[i]; f->srt[i] = f->srt[j]; f->srt[j] = t; i++; j--; }
        }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return f->srt[k];
}

/* runs of the window (oldest first) at threshold thr; returns count; first / last runs are partial */
static int runs(fit_t *f, float thr)
{
    int n = 0, cur = -1, len = 0;
    for (int i = 0; i < WIN; i++) {
        float v = f->a[(f->wp + i) % WIN];
        int k = v > thr;
        if (k == cur) { len++; continue; }
        if (cur >= 0 && n < MAXRUN) { f->rk[n] = (uint8_t)cur; f->rl[n] = (uint16_t)len; n++; }
        cur = k; len = 1;
    }
    if (n < MAXRUN) { f->rk[n] = (uint8_t)cur; f->rl[n] = (uint16_t)len; n++; }
    /* remove one-tick glitches: merge into the neighbours */
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (f->rl[i] <= 1 && m > 0 && i + 1 < n) { f->rl[m - 1] += f->rl[i] + f->rl[i + 1]; i++; continue; }
        f->rk[m] = f->rk[i]; f->rl[m] = f->rl[i]; m++;
    }
    for (int i = 0; i < m; i++) f->lg[i] = cwl_logf((float)f->rl[i]);
    return m;
}

static float cost(fit_t *f, int n, float lu)
{
    static const float L3 = 1.0986123f, L7 = 1.9459101f;
    float c = 0; int k = 0, marks = 0;
    for (int i = 1; i < n - 1; i++) {
        float x = f->lg[i] - lu, e;
        if (f->rk[i]) { e = cwl_minf(cwl_fabsf(x), cwl_fabsf(x - L3)); marks++; }
        else {
            if (x > L7) continue;                        /* long pause: no information */
            e = cwl_minf(cwl_fabsf(x), cwl_minf(cwl_fabsf(x - L3), cwl_fabsf(x - L7)));
        }
        c += cwl_minf(e, 1.0f); k++;
    }
    if (marks < 4) return 9;
    return c / (float)k;
}

/* decode the window with (thr, unit) and emit characters / spaces whose end tick is in (frontier, upto] */
static void decode(fit_t *f, int n, float unit, uint32_t upto, cwl_out_t *o)
{
    uint32_t t = f->tick - WIN;                         /* absolute tick of the window start */
    int code = 1, started = 0;
    for (int i = 0; i < n; i++) {
        float L = (float)f->rl[i];
        uint32_t end = t + f->rl[i];
        if (f->rk[i]) {
            if (i > 0) { started = 1; if (code < 128) code = code << 1 | (L > 2.0f * unit); }
        } else if (started && L > 2.0f * unit) {
            uint32_t tc = t + (uint32_t)(2.0f * unit);  /* the character is known 2 units into the gap */
            if (code > 1 && tc > f->frontier && tc <= upto && code < 256 && f->mo.ch[code]) cwl_put(o, f->mo.ch[code]);
            code = 1;
            if (L > 5.0f * unit) {
                uint32_t tw = t + (uint32_t)(5.0f * unit);
                if (tw > f->frontier && tw <= upto) cwl_put(o, ' ');
            }
        }
        t = end;
    }
    if (upto > f->frontier) f->frontier = upto;
}

static void decide(fit_t *f, cwl_out_t *o, int final)
{
    int n = f->filled < WIN ? f->filled : WIN;
    if (n < WIN || !f->fe.locked) return;
    float p20 = pct(f, WIN, 0.20f), p95 = pct(f, WIN, 0.95f);
    if (p95 < 2.0f * p20) { f->frontier = f->tick - (final ? 0 : GUARD); return; }   /* squelched */
    float bc = 9; int bw = f->best_wpm; float bt = f->best_thr;
    for (int j = 2; j <= 7; j++) {
        float thr = p20 + 0.1f * (float)j * (p95 - p20);
        int nr = runs(f, thr);
        for (int w = 5; w <= 50; w++) {
            float unit = 240.0f / (float)w;             /* 1.2 / WPM s in 5 ms ticks */
            float c = cost(f, nr, cwl_logf(unit));
            if (w == f->best_wpm) c -= 0.02f;            /* prefer the speed we already have */
            if (c < bc) { bc = c; bw = w; bt = thr; }
        }
    }
    if (bc >= 9) return;
    f->best_wpm = bw; f->best_thr = bt; f->unit = 240.0f / (float)bw;
    cwl_front_set_speed(&f->fe, 1.25f * (float)bw);
    int nr = runs(f, bt);
    decode(f, nr, f->unit, final ? f->tick : f->tick - GUARD, o);
}

static void tick(fit_t *f, float amp, cwl_out_t *o)
{
    f->a[f->wp] = amp; f->wp = (f->wp + 1) % WIN; f->filled++;
    f->tick++;
    if (f->fe.retuned) { f->fe.retuned = 0; f->filled = 0; f->frontier = f->tick; }
    if (++f->hop >= HOP) { f->hop = 0; decide(f, o, 0); }
}

typedef struct { fit_t *f; cwl_out_t *o; } fit_ctx;
static void fit_samp(fit_t *f, const cwl_samp_t *s, cwl_out_t *o)
{
    f->acc += s->p;
    if (++f->accn >= TK) { tick(f, cwl_sqrtf(f->acc / TK), o); f->acc = 0; f->accn = 0; }
}
static void fit_cb(void *u, const cwl_samp_t *s) { fit_ctx *c = u; fit_samp(c->f, s, c->o); }

static int fit_run(void *st, const int16_t *x, int n, char *out, int max)
{
    fit_t *f = st;
    cwl_out_t o = { out, 0, max, f->last };
    cwl_samp_t s;
    fit_ctx c = { f, &o };
    for (int i = 0; i < n; i++) {
        if (cwl_front_push(&f->fe, x[i], &s)) fit_samp(f, &s, &o);
        if (f->fe.replay) { f->filled = 0; f->acc = 0; f->accn = 0; cwl_front_replay(&f->fe, fit_cb, &c); }
    }
    f->last = o.last;
    return o.n;
}

static int fit_flush(void *st, char *out, int max)
{
    fit_t *f = st;
    cwl_out_t o = { out, 0, max, f->last };
    for (int i = 0; i < 40; i++) tick(f, f->a[(f->wp + WIN - 1) % WIN] * 0.0f, &o);   /* 0.2 s of silence */
    decide(f, &o, 1);
    f->last = o.last;
    return o.n;
}

static void fit_stat(void *st, cwl_stat_t *s)
{
    fit_t *f = st;
    s->tone_hz = f->fe.tone; s->wpm = (float)f->best_wpm; s->locked = f->fe.locked;
    s->mark = f->a[(f->wp + WIN - 1) % WIN] > f->best_thr; s->snr_db = 0;
}

const cwl_engine_t cwl_eng_fit = { "FIT", "Window fit", sizeof(fit_t), fit_init, fit_run, fit_flush, fit_stat };
