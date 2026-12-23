/* CW lab engine 1 "MF": the classic matched-filter decoder (fldigi-class), written for the CW lab.
 *   front end (cwl_front): tone, mixer, low-pass at 0.6 x baud that follows this engine's speed estimate
 *   amplitude a = sqrt(p) at 1 kHz; mark level follows a during key-down, noise level is a low-percentile tracker
 *   slicer: on above lo + 0.55 (sig - lo), off below lo + 0.40 (sig - lo); a change must last max(4 ms, 0.2 dit)
 *   timing: marks split dit / dah at 2 dits; the dit length comes from a 2-means split of the last 16 marks, or from
 *           the short gaps when the marks are all one kind; the low-pass is designed for 1.25 x that speed (margin
 *           against the filter smearing marks into a slower estimate); nothing is decoded until the tone is locked
 *   output: a character after 2 dits of silence, a word space after 5 dits; squelch when sig < 2 x lo
 * SPDX-License-Identifier: MIT */
#include "cwl_front.h"

#define NMK 16
typedef struct {
    cwl_front_t fe;
    cwl_morse_t mo;
    float sig, lo, dit;
    int   key, cand, dbn;
    uint32_t t, edge;
    float mk[NMK]; int nmk, mkp;
    float sp[NMK]; int nsp, spp;
    float wpm0;
    int   code, wsent, csent;
    char  last;
} mf_t;

static void mf_init(void *st, const cwl_cfg_t *c)
{
    mf_t *m = st;
    char *p = st; for (unsigned i = 0; i < sizeof *m; i++) p[i] = 0;
    cwl_front_init(&m->fe, c, 0);
    cwl_morse_init(&m->mo);
    m->wpm0 = c->wpm > 0 ? c->wpm : 20;
    m->dit = 1200.0f / m->wpm0;
    m->code = 1; m->wsent = 1; m->csent = 1;
    cwl_front_set_speed(&m->fe, 1.25f * m->wpm0);
}

static void reset_timing(mf_t *m)
{
    m->dit = 1200.0f / m->wpm0; m->nmk = m->mkp = 0; m->nsp = m->spp = 0;
    m->code = 1; m->csent = m->wsent = 1;
    cwl_front_set_speed(&m->fe, 1.25f * m->wpm0);
}

static void speed_update(mf_t *m, float d)
{
    m->mk[m->mkp] = d; m->mkp = (m->mkp + 1) % NMK; if (m->nmk < NMK) m->nmk++;
    if (m->nmk < 4) return;
    float lo = 1e9f, hi = 0;
    for (int i = 0; i < m->nmk; i++) { lo = cwl_minf(lo, m->mk[i]); hi = cwl_maxf(hi, m->mk[i]); }
    float c1 = lo, c2 = hi;
    int n1 = 0, n2 = 0;
    for (int it = 0; it < 4; it++) {
        float s1 = 0, s2 = 0; n1 = n2 = 0;
        for (int i = 0; i < m->nmk; i++) {
            if (cwl_fabsf(m->mk[i] - c1) <= cwl_fabsf(m->mk[i] - c2)) { s1 += m->mk[i]; n1++; } else { s2 += m->mk[i]; n2++; }
        }
        if (n1) c1 = s1 / n1;
        if (n2) c2 = s2 / n2;
    }
    float est;
    if (n1 && n2 && c2 > 2.0f * c1) est = (c1 * n1 + c2 / 3.0f * n2) / (float)(n1 + n2);
    else if (m->nsp >= 4) {                             /* one kind of mark: the shortest gaps are element gaps */
        float g = 1e9f; for (int i = 0; i < m->nsp; i++) g = cwl_minf(g, m->sp[i]);
        float c = (c1 * n1 + c2 * n2) / (float)(n1 + n2);
        est = c < 2.0f * g ? c : c / 3.0f;
        if (g > 0.5f * est && g < 1.6f * est) est = 0.5f * (est + g);
    } else {
        float c = (c1 * n1 + c2 * n2) / (float)(n1 + n2);
        est = c < 2.0f * m->dit ? c : c / 3.0f;
    }
    m->dit += 0.25f * (est - m->dit);
    m->dit = cwl_clampf(m->dit, 20.0f, 240.0f);         /* 60 .. 5 WPM */
    cwl_front_set_speed(&m->fe, 1.25f * 1200.0f / m->dit);
}

static void emit_char(mf_t *m, cwl_out_t *o)
{
    if (m->code > 1 && m->code < 256 && m->mo.ch[m->code]) cwl_put(o, m->mo.ch[m->code]);
    m->code = 1; m->csent = 1;
}

static void step(mf_t *m, const cwl_samp_t *s, cwl_out_t *o)
{
    if (m->fe.retuned) {
        m->fe.retuned = 0; m->key = 0; m->edge = m->t; reset_timing(m);
        m->lo = cwl_sqrtf(m->fe.lev30); m->sig = cwl_sqrtf(m->fe.lev90);   /* levels measured over the replay */
    }
    m->t++;
    float a = cwl_sqrtf(s->p);
    if (m->lo <= 0) m->lo = a;
    m->lo += (a < m->lo ? 0.01f : 0.0005f) * (a - m->lo);
    if (m->key) m->sig += 0.02f * (a - m->sig);
    else if (a > m->sig) m->sig += 0.05f * (a - m->sig);  /* first marks: rise toward the peak */
    m->sig -= 0.0002f * (m->sig - m->lo);
    int open = m->sig > 2.0f * m->lo && m->fe.locked;
    float thr = m->key ? m->lo + 0.40f * (m->sig - m->lo) : m->lo + 0.55f * (m->sig - m->lo);
    int want = open && a > thr;
    /* debounce */
    if (want != m->key) {
        if (want != m->cand) { m->cand = want; m->dbn = 0; }
        float need = cwl_maxf(4.0f, 0.2f * m->dit);
        if (++m->dbn >= (int)need) {
            uint32_t t_edge = m->t - (uint32_t)m->dbn;
            float d = (float)(t_edge - m->edge);
            if (m->key) {                                /* mark ended */
                int dah = d > 2.0f * m->dit;
                if (m->code < 128) m->code = m->code << 1 | dah;
                m->csent = 0; m->wsent = 0;
                speed_update(m, d);
            }
            else if (d < 1.6f * m->dit * 2.0f) {         /* space ended: keep short gaps for the speed estimate */
                m->sp[m->spp] = d; m->spp = (m->spp + 1) % NMK; if (m->nsp < NMK) m->nsp++;
            }
            m->key = want; m->edge = t_edge; m->dbn = 0;
        }
    } else m->cand = want, m->dbn = 0;
    if (!m->key) {                                      /* during a space: character and word decisions */
        float d = (float)(m->t - m->edge);
        if (!m->csent && d > 2.0f * m->dit) emit_char(m, o);
        if (!m->wsent && d > 5.0f * m->dit) { cwl_put(o, ' '); m->wsent = 1; }
    }
}

typedef struct { mf_t *m; cwl_out_t *o; } mf_ctx;
static void mf_cb(void *u, const cwl_samp_t *s) { mf_ctx *c = u; step(c->m, s, c->o); }

static int mf_run(void *st, const int16_t *x, int n, char *out, int max)
{
    mf_t *m = st;
    cwl_out_t o = { out, 0, max, m->last };
    cwl_samp_t s;
    mf_ctx c = { m, &o };
    for (int i = 0; i < n; i++) {
        if (cwl_front_push(&m->fe, x[i], &s)) step(m, &s, &o);
        if (m->fe.replay) cwl_front_replay(&m->fe, mf_cb, &c);
    }
    m->last = o.last;
    return o.n;
}

static int mf_flush(void *st, char *out, int max)
{
    mf_t *m = st;
    cwl_out_t o = { out, 0, max, m->last };
    if (!m->csent) emit_char(m, &o);
    m->last = o.last;
    return o.n;
}

static void mf_stat(void *st, cwl_stat_t *s)
{
    mf_t *m = st;
    s->tone_hz = m->fe.tone; s->wpm = 1200.0f / m->dit; s->locked = m->fe.locked; s->mark = m->key;
    float r = m->lo > 0 ? m->sig / m->lo : 1;
    s->snr_db = 20.0f * cwl_logf(r > 1e-6f ? r : 1e-6f) * 0.4342945f;
}

const cwl_engine_t cwl_eng_mf = { "MF", "Matched filter", sizeof(mf_t), mf_init, mf_run, mf_flush, mf_stat };
