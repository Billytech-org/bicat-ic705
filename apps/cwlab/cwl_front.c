/* CW lab shared front end -- see cwl_front.h.  SPDX-License-Identifier: MIT */
#include "cwl_front.h"

static void nco_set(cwl_chan_t *c, float hz)
{
    float w = 2 * CWL_PI * hz / CWL_FS;
    c->wr = cwl_cosf(w); c->wi = -cwl_sinf(w);          /* mixes hz down to 0 */
}

static void design(cwl_front_t *f, float fc)
{
    if (fc < 2.0f) fc = 2.0f;
    if (fc > 200.0f) fc = 200.0f;
    f->fc = fc;
    float w = CWL_PI * fc / 1000.0f, k = cwl_sinf(w) / cwl_cosf(w), k2 = k * k, s2 = 1.41421356f;
    float n = 1.0f / (1.0f + s2 * k + k2);
    f->b0 = k2 * n; f->b1 = 2 * f->b0; f->b2 = f->b0;
    f->a1 = 2 * (k2 - 1) * n; f->a2 = (1 - s2 * k + k2) * n;
}

static void tune(cwl_front_t *f, float hz)
{
    f->tone = hz;
    nco_set(&f->ch[0], hz);
    nco_set(&f->ch[1], hz - 60.0f);
    nco_set(&f->ch[2], hz + 60.0f);
}

void cwl_front_init(cwl_front_t *f, const cwl_cfg_t *c, int side)
{
    char *p = (char *)f;
    for (unsigned i = 0; i < sizeof *f; i++) p[i] = 0;
    f->side = side; f->matched = c->matched;
    for (int i = 0; i < 3; i++) { f->ch[i].cr = 1; f->ch[i].ci = 0; }
    f->acq = c->tone_hz <= 0;                           /* search; with a fixed tone the bank still runs: it says
                                                           when a keyed signal is present there (locked)         */
    float lo = c->tone_min > 100 ? c->tone_min : 100, hi = c->tone_max > lo + 100 ? c->tone_max : lo + 100;
    f->k0 = (int)(lo / (CWL_FS / (float)CWL_GN));
    f->nb = (int)((hi - lo) / (CWL_FS / (float)CWL_GN)) + 1;
    if (f->nb > CWL_NB) f->nb = CWL_NB;
    for (int b = 0; b < f->nb; b++) f->gc[b] = 2 * cwl_cosf(2 * CWL_PI * (float)(f->k0 + b) / CWL_GN);
    f->cand_k = -1;
    tune(f, f->acq ? 0.5f * (lo + hi) : c->tone_hz);
    f->locked = 0; f->lock_tone = f->tone;
    f->fc_wpm = c->wpm > 0 ? c->wpm : 20;
    design(f, f->matched ? 0.6f * f->fc_wpm / 1.2f : 100.0f);
    f->noise = 1e-6f;
}

void cwl_front_set_speed(cwl_front_t *f, float wpm)
{
    if (!f->matched || wpm < 4) return;
    float r = wpm / f->fc_wpm;
    if (r > 0.88f && r < 1.12f) return;
    f->fc_wpm = wpm;
    design(f, 0.6f * wpm / 1.2f);
}

void cwl_front_set_fc(cwl_front_t *f, float fc_hz) { f->matched = 0; design(f, fc_hz); }

static void acq_block(cwl_front_t *f)
{
    const float a = 1.0f / 24;                          /* ~1.5 s of 64 ms blocks */
    float tmp[CWL_NB], pwv[CWL_NB];
    for (int b = 0; b < f->nb; b++) {
        float s1 = f->s1[b], s2 = f->s2[b];
        float pw = s1 * s1 + s2 * s2 - f->gc[b] * s1 * s2;
        f->s1[b] = f->s2[b] = 0;
        pwv[b] = pw;
        f->pm[b] += a * (pw - f->pm[b]);
        f->pm2[b] += a * (pw * pw - f->pm2[b]);
        tmp[b] = f->pm[b];
    }
    f->blocks++;
    if (f->blocks < 12) return;
    /* the averages start from zero: correct the start-up bias (as Adam does), else pm2 / pm^2 is huge for the first
     * seconds and a steady carrier looks keyed */
    float bc = 1.0f, kb = 1.0f - a;
    for (int i = 0; i < f->blocks && i < 200; i++) bc *= kb;
    bc = 1.0f - bc;                                     /* 1 - (1-a)^blocks */
    /* 30th percentile of the band (partial selection sort, nb <= 80) */
    int q = f->nb * 3 / 10;
    for (int i = 0; i <= q; i++) {
        int m = i;
        for (int j = i + 1; j < f->nb; j++) if (tmp[j] < tmp[m]) m = j;
        float t = tmp[i]; tmp[i] = tmp[m]; tmp[m] = t;
    }
    float floor = tmp[q] > 1e-12f ? tmp[q] : 1e-12f;
    for (int b = 0; b < f->nb; b++) {                   /* on/off crossings of the geometric midpoint */
        float pw = pwv[b];
        int u = pw * pw > f->pm[b] * floor * 2.0f;       /* above sqrt(2 x pm x floor) */
        f->tr[b] += a * ((float)(u != f->up[b]) - f->tr[b]);
        f->up[b] = (uint8_t)u;
    }
    if (!f->acq) {                                      /* fixed tone: lock once its bin shows a keyed signal */
        if (f->locked) return;
        int k = (int)(f->tone / (CWL_FS / (float)CWL_GN) + 0.5f) - f->k0, ok = 0;
        for (int b = k - 1; b <= k + 1; b++) {
            if (b < 0 || b >= f->nb) continue;
            float m = f->pm[b], keyed = m > 0 ? f->pm2[b] * bc / (m * m) - 1.0f : 0;
            if (m / floor > 1.6f && keyed > 0.2f && f->tr[b] > 0.08f) ok = 1;
        }
        f->cand_n = ok ? f->cand_n + 1 : 0;
        if (f->cand_n >= 8) { f->locked = 1; f->retuned = 1; f->replay = 1; }
        return;
    }
    int best = -1; float bs = 0;
    for (int b = 1; b < f->nb - 1; b++) {
        float m = f->pm[b], keyed = m > 0 ? f->pm2[b] * bc / (m * m) - 1.0f : 0;
        float sc = m / floor;
        if (sc > 2.5f && keyed > 0.25f && f->tr[b] > 0.08f && m >= f->pm[b - 1] && m >= f->pm[b + 1] && sc > bs) { bs = sc; best = b; }
    }
    if (best < 0) { f->cand_n = 0; return; }
    float l = cwl_logf(f->pm[best - 1] + 1e-20f), c = cwl_logf(f->pm[best] + 1e-20f), r = cwl_logf(f->pm[best + 1] + 1e-20f);
    float den = l - 2 * c + r, d = den < 0 ? 0.5f * (l - r) / den : 0;
    d = cwl_clampf(d, -0.5f, 0.5f);
    float hz = ((float)(f->k0 + best) + d) * (CWL_FS / (float)CWL_GN);
    if (f->cand_k >= 0 && (best - f->cand_k) * (best - f->cand_k) <= 1) f->cand_n++; else f->cand_n = 1;
    f->cand_k = best;
    if (!f->locked) {
        if (f->cand_n >= 8) { tune(f, hz); f->lock_tone = hz; f->locked = 1; f->retuned = 1; f->replay = 1; f->best_score = bs; }
        return;
    }
    if (!f->acq) return;
    float dist = cwl_fabsf(hz - f->lock_tone);
    int cur = (int)(f->lock_tone / (CWL_FS / (float)CWL_GN) + 0.5f) - f->k0;
    float cur_sc = (cur >= 0 && cur < f->nb) ? f->pm[cur] / floor : 0;
    if (dist > 25.0f && bs > 2.0f * cur_sc) {
        if (++f->alt_n >= 32) { tune(f, hz); f->lock_tone = hz; f->retuned = 1; f->replay = 1; f->alt_n = 0; }
    } else f->alt_n = 0;
}

static float chan_step(cwl_front_t *f, cwl_chan_t *c, float x, float *oi, float *oq, int *ready)
{
    /* NCO */
    float r = c->cr * c->wr - c->ci * c->wi, i = c->cr * c->wi + c->ci * c->wr;
    c->cr = r; c->ci = i;
    c->ai += x * r; c->aq += x * i;
    if (++c->dn < 8) { *ready = 0; return 0; }
    c->dn = 0;
    float xi = c->ai * 0.125f, xq = c->aq * 0.125f;
    c->ai = c->aq = 0;
    /* biquad DF2T, I and Q */
    float yi = f->b0 * xi + c->zi[0];
    c->zi[0] = f->b1 * xi - f->a1 * yi + c->zi[1]; c->zi[1] = f->b2 * xi - f->a2 * yi;
    float yq = f->b0 * xq + c->zq[0];
    c->zq[0] = f->b1 * xq - f->a1 * yq + c->zq[1]; c->zq[1] = f->b2 * xq - f->a2 * yq;
    *oi = yi; *oq = yq; *ready = 1;
    return yi * yi + yq * yq;
}

static int chan_push(cwl_front_t *f, float x, cwl_samp_t *o);

int cwl_front_push(cwl_front_t *f, int16_t s, cwl_samp_t *o)
{
    float x = (float)s * (1.0f / 32768.0f);
    f->hist[f->hp] = s; f->hp = (f->hp + 1) % CWL_HIST; if (f->hn < CWL_HIST) f->hn++;
    for (int b = 0; b < f->nb; b++) {                   /* Goertzel */
        float s0 = x + f->gc[b] * f->s1[b] - f->s2[b];
        f->s2[b] = f->s1[b]; f->s1[b] = s0;
    }
    if (++f->gn >= CWL_GN) { f->gn = 0; acq_block(f); }
    if (f->replay) return 0;                            /* this sample is in the replay */
    return chan_push(f, x, o);
}

static void chan_reset(cwl_front_t *f)
{
    for (int k = 0; k < 3; k++) {                       /* fresh channel filters, same NCO frequency */
        cwl_chan_t *c = &f->ch[k];
        c->ai = c->aq = 0; c->dn = 0; c->zi[0] = c->zi[1] = c->zq[0] = c->zq[1] = 0;
    }
    f->pi_prev = f->pq_prev = 0;
}

static float select_k(float *a, int n, int k)        /* k-th smallest, in place (quickselect) */
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float piv = a[(lo + hi) / 2]; int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < piv) i++;
            while (a[j] > piv) j--;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (k <= j) hi = j; else if (k >= i) lo = i; else break;
    }
    return a[k];
}

void cwl_front_replay(cwl_front_t *f, void (*cb)(void *u, const cwl_samp_t *s), void *u)
{
    f->replay = 0;
    cwl_samp_t o;
    int start = (f->hp - f->hn + CWL_HIST) % CWL_HIST, np = 0;
    float tone = f->tone, noise = f->noise; uint32_t tms = f->t_ms;
    chan_reset(f);                                      /* pass 1: levels only */
    for (int k = 0; k < f->hn; k++) {
        float x = (float)f->hist[(start + k) % CWL_HIST] * (1.0f / 32768.0f);
        if (chan_push(f, x, &o) && np < CWL_HIST / 8) f->rp[np++] = o.p;
    }
    if (np > 20) {
        f->lev30 = select_k(f->rp, np, np * 3 / 10);
        f->lev80 = select_k(f->rp, np, np * 8 / 10);
        f->lev90 = select_k(f->rp, np, np * 9 / 10);
    }
    tune(f, tone); f->noise = noise; f->t_ms = tms;     /* pass 2: same start state, now with callbacks */
    chan_reset(f);
    for (int k = 0; k < f->hn; k++) {
        float x = (float)f->hist[(start + k) % CWL_HIST] * (1.0f / 32768.0f);
        if (chan_push(f, x, &o)) cb(u, &o);
    }
}

static int chan_push(cwl_front_t *f, float x, cwl_samp_t *o)
{
    float i, q; int rdy;
    float p = chan_step(f, &f->ch[0], x, &i, &q, &rdy);
    float pl = 0, pr = 0, d1, d2;
    if (f->side) {
        int r1, r2;
        pl = chan_step(f, &f->ch[1], x, &d1, &d2, &r1);
        pr = chan_step(f, &f->ch[2], x, &d1, &d2, &r2);
    }
    if (!rdy) return 0;
    if (++f->renorm >= 256) {                           /* keep the rotators on the unit circle */
        f->renorm = 0;
        for (int k = 0; k < 3; k++) {
            float m = f->ch[k].cr * f->ch[k].cr + f->ch[k].ci * f->ch[k].ci;
            float g = 1.5f - 0.5f * m;
            f->ch[k].cr *= g; f->ch[k].ci *= g;
        }
    }
    f->t_ms++;
    /* noise: falls fast, rises slowly */
    f->noise += (p < f->noise ? 0.02f : 0.0004f) * (p - f->noise);
    if (f->noise < 1e-12f) f->noise = 1e-12f;
    /* AFC on key-down */
    if (p > 6.0f * f->noise && f->t_ms > 200) {
        float re = i * f->pi_prev + q * f->pq_prev, im = q * f->pi_prev - i * f->pq_prev;
        float dhz = cwl_atan2f(im, re) * (1000.0f / (2 * CWL_PI));
        float nt = f->tone + 0.002f * dhz;              /* signal above the NCO rotates positive: move up */
        if (cwl_fabsf(nt - f->lock_tone) < 100.0f && cwl_fabsf(dhz) < 40.0f) {
            f->tone = nt;
            nco_set(&f->ch[0], nt);
            if (f->side) { nco_set(&f->ch[1], nt - 60.0f); nco_set(&f->ch[2], nt + 60.0f); }
        }
    }
    f->pi_prev = i; f->pq_prev = q;
    o->p = p; o->pl = pl; o->pr = pr; o->i = i; o->q = q;
    return 1;
}
