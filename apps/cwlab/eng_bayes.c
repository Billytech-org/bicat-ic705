/* CW lab engine 4 "BAYES": soft-decision explicit-duration HMM + beam search with a letter model.
 *
 * Stage A, signal -> elements (4 ms ticks):
 *   r = amplitude from the shared front end (low-pass at 0.6 x baud of 1.25 x the speed estimate)
 *   noise: 30th-percentile tracker of the tick power -> Rayleigh scale s; signal: 80th-percentile tracker of r -> A
 *   (follows fading within ~1 s). Per-tick log-likelihood ratio mark / space = Rician(A, s) vs Rayleigh(s);
 *   a tick far above A (static crash) is an erasure (LLR 0); squelch when A < 2 s.
 *   Explicit-duration Viterbi over DIT, DAH, element gap, letter gap, word gap; durations log-normal around 1, 3, 1, 3,
 *   7 dit lengths, with the dah, letter-gap and word-gap ratios, the spreads and the dit length re-estimated from the
 *   committed elements (one sender's fist, Farnsworth spacing, bug dits). Fixed-lag decision: elements are committed
 *   max(1 s, 8 dits) after they end.
 * Stage B, elements -> text: beam of 16 hypotheses over the Morse tree. Each committed mark is dit or dah and each
 *   gap element / letter / word gap with probabilities from the same duration model; a finished letter adds
 *   lm x 0.5 x ln P(letter | previous letter) (cwl_lm.h, English CW words + abbreviations, no call-sign patterns).
 *   Text common to all hypotheses is output.
 * SPDX-License-Identifier: MIT */
#include "cwl_front.h"
#include "cwl_lm.h"

#define TK     4
#define NS     5
enum { DIT, DAH, EG, CG, WG };
#define DMAX   512
#define RING   1024
#define RM     (RING - 1)
#define NEG    (-1e30f)
#define BEAM   16
#define HTXT   56

typedef struct { float sc; uint8_t code; char prev; uint8_t n; char txt[HTXT]; } hyp_t;

/* tunables (host builds with -DCWL_TUNE read them from the environment: BY_SPD BY_QA BY_LAG BY_SQ BY_ER BY_TV) */
static float P_SPD = 1.25f, P_QA = 0.8f, P_LAG = 250.0f, P_SQ = 2.0f, P_ER = 3.5f, P_TV = 0.0f, P_LS = 1.0f;
#ifdef CWL_TUNE
#include <stdlib.h>
#include <stdio.h>
static void tune_env(void)
{
    const char *v;
    if ((v = getenv("BY_SPD"))) P_SPD = (float)atof(v);
    if ((v = getenv("BY_QA"))) P_QA = (float)atof(v);
    if ((v = getenv("BY_LAG"))) P_LAG = (float)atof(v);
    if ((v = getenv("BY_SQ"))) P_SQ = (float)atof(v);
    if ((v = getenv("BY_ER"))) P_ER = (float)atof(v);
    if ((v = getenv("BY_TV"))) P_TV = (float)atof(v);
    if ((v = getenv("BY_LS"))) P_LS = (float)atof(v);
}
#else
static void tune_env(void) {}
#endif

typedef struct {
    cwl_front_t fe;
    cwl_morse_t mo;
    float lm; char last;
    float acc; int accn;
    float q30, q80; int lv_n;
    float T, mu[NS], sg[NS], durT, dur[NS][DMAX + 1]; int dmax[NS], upd;
    uint32_t t, t0, tc;
    int   run;
    float C[RING], en[RING][NS], dl[NS];
    uint8_t ens[RING][NS], bps[RING][NS];
    uint16_t bpd[RING][NS];
    int   tb_cnt;
    hyp_t h[BEAM], tmp[3 * BEAM]; int nh;
    int8_t lmi[128];
    float snr;
    float mk[16]; int nmk, mkp;     /* recent committed mark lengths (ticks): label-free speed estimate */
} by_t;

static const float TR_MARK[2] = { -0.598f, -0.799f };          /* ln 0.55 (dit), ln 0.45 (dah) after a gap      */
static const float TR_GAP[3] = { -0.511f, -1.204f, -2.303f };  /* ln 0.6 EG, ln 0.3 CG, ln 0.1 WG after a mark  */

static void tables(by_t *b)
{
    for (int s = 0; s < NS; s++) {
        float m = b->mu[s] * b->T, g = b->sg[s];
        int dm = (int)(m * cwl_expf(3.0f * g)) + 2;
        if (s == WG) dm = DMAX;
        if (s == DAH || s == CG) { int lo = (int)(5.0f * b->T); if (dm < lo) dm = lo; }
        b->dmax[s] = dm < 3 ? 3 : dm > DMAX ? DMAX : dm;
        float lm = cwl_logf(m), k = -cwl_logf(g * 2.5066283f);
        for (int d = 1; d <= DMAX; d++) {
            float x = (float)d, z = (cwl_logf(x) - lm) / g;
            float v = k - cwl_logf(x) - 0.5f * z * z;
            if (s == WG && x > m) v = k - lm;                  /* word gap: any longer pause is as likely      */
            b->dur[s][d] = v;
        }
    }
    b->durT = b->T;
}

static void reset_trellis(by_t *b)
{
    b->t0 = b->tc = b->t;
    for (int i = 0; i < RING; i++) { b->C[i] = 0; for (int s = 0; s < NS; s++) b->en[i][s] = NEG; }
    b->en[b->t & RM][WG] = 0;                                  /* start in a pause */
    b->run = 1;
}

static void beam_reset(by_t *b)
{
    b->nh = 1; b->h[0].sc = 0; b->h[0].code = 1; b->h[0].prev = ' '; b->h[0].n = 0;
}

static void by_init(void *st, const cwl_cfg_t *c)
{
    by_t *b = st;
    char *p = st; for (unsigned i = 0; i < sizeof *b; i++) p[i] = 0;
    tune_env();
    cwl_front_init(&b->fe, c, 0);
    cwl_morse_init(&b->mo);
    b->lm = c->lm;
    float wpm = c->wpm > 0 ? c->wpm : 20;
    b->T = 1200.0f / wpm / TK;
    static const float mu0[NS] = { 1, 3, 1, 3, 7 }, sg0[NS] = { 0.25f, 0.2f, 0.3f, 0.3f, 0.35f };
    for (int s = 0; s < NS; s++) { b->mu[s] = mu0[s]; b->sg[s] = sg0[s]; }
    tables(b);
    cwl_front_set_speed(&b->fe, P_SPD * wpm);
    for (int i = 0; i < 128; i++) b->lmi[i] = -1;
    for (int i = 0; i < CWL_LM_N; i++) b->lmi[(int)CWL_LM_ABC[i]] = (int8_t)i;
    beam_reset(b);
}

static float ln_i0(float x)
{
    if (x < 3.75f) {
        float t = x * x * (1.0f / 14.0625f);
        return cwl_logf(1 + t * (3.5156229f + t * (3.0899424f + t * (1.2067492f + t * (0.2659732f + t * (0.0360768f +
                        t * 0.0045813f))))));
    }
    float ix = 1.0f / x;
    return x - 0.5f * cwl_logf(6.2831853f * x) + cwl_logf(1 + ix * (0.125f + ix * 0.0703125f));
}

static float emission(by_t *b, float pw)
{
    float r = cwl_sqrtf(pw);
    if (b->lv_n++ == 0) { b->q30 = pw > 0 ? pw : 1e-12f; b->q80 = r > 0 ? r : 1e-6f; }
    b->q30 *= 1.0f + 0.02f * (0.3f - (pw < b->q30 ? 1.0f : 0.0f));
    b->q80 *= 1.0f + 0.02f * (P_QA - (r < b->q80 ? 1.0f : 0.0f));
    float s2 = 0.5f * b->q30 / 0.357f, s = cwl_sqrtf(s2), A = b->q80;
    b->snr = s > 0 ? A / s : 0;
    if (A < P_SQ * s) return -4.0f * P_LS;                            /* squelch */
    if (r > P_ER * A) return 0.0f;                              /* impulse: erasure */
    float l = -A * A / (2 * s2) + ln_i0(A * r / s2);
    return P_LS * cwl_clampf(l, -15.0f, 15.0f);              /* ticks are correlated: scale the evidence */
}

/* ---- stage B */
static int lm_idx(by_t *b, char c) { return (c >= 0 && c < 128 && b->lmi[(int)c] >= 0) ? b->lmi[(int)c] : 0; }

static void hpush(by_t *b, int *n, const hyp_t *h, float add, int code, char ch1, char ch2)
{
    if (*n >= 3 * BEAM) return;
    hyp_t *o = &b->tmp[(*n)++];
    *o = *h; o->sc += add; o->code = (uint8_t)code;
    if (ch1 && o->n < HTXT) { o->txt[o->n++] = ch1; o->prev = ch1; }
    if (ch2 && o->n < HTXT) { o->txt[o->n++] = ch2; o->prev = ch2; }
}

static float lmw(by_t *b, char a, char c) { return b->lm * 0.5f * (float)CWL_LM[lm_idx(b, a)][lm_idx(b, c)] * 0.125f; }

static void prune(by_t *b, int n)
{
    int k = 0;
    for (int it = 0; it < n && k < BEAM; it++) {                /* repeated max selection with duplicate removal */
        int bi = -1;
        for (int i = 0; i < n; i++) if (b->tmp[i].sc > NEG && (bi < 0 || b->tmp[i].sc > b->tmp[bi].sc)) bi = i;
        if (bi < 0) break;
        hyp_t *x = &b->tmp[bi];
        int dup = 0;
        for (int j = 0; j < k && !dup; j++) {
            hyp_t *y = &b->h[j];
            if (y->code == x->code && y->n == x->n) { int same = 1; for (int q = 0; q < x->n; q++) if (y->txt[q] != x->txt[q]) { same = 0; break; } dup = same; }
        }
        if (!dup) b->h[k++] = *x;
        x->sc = NEG;
    }
    b->nh = k;
    float top = b->h[0].sc;
    for (int i = 0; i < k; i++) b->h[i].sc -= top;
}

static void commit_common(by_t *b, cwl_out_t *o, int force)
{
    int k = 1;                                                  /* drop readings far behind the best (beam width) */
    for (int i = 1; i < b->nh; i++) if (b->h[i].sc > b->h[0].sc - 12.0f) b->h[k++] = b->h[i];
    b->nh = k;
    int L = b->h[0].n;
    for (int i = 1; i < b->nh; i++) {
        int j = 0;
        while (j < L && j < b->h[i].n && b->h[i].txt[j] == b->h[0].txt[j]) j++;
        L = j;
    }
    if (force) L = b->h[0].n;
    else if (L < b->h[0].n - 6) {                               /* bounded delay: the best reading's text is final  */
        L = b->h[0].n - 6;                                      /* once it is more than 6 characters old           */
        k = 1;
        for (int i = 1; i < b->nh; i++) {
            int ok = b->h[i].n >= L; for (int j = 0; ok && j < L; j++) if (b->h[i].txt[j] != b->h[0].txt[j]) ok = 0;
            if (ok) b->h[k++] = b->h[i];
        }
        b->nh = k;
    }
    for (int j = 0; j < L; j++) cwl_put(o, b->h[0].txt[j]);
    if (!L) return;
    for (int i = 0; i < b->nh; i++) {
        hyp_t *h = &b->h[i];
        int m = h->n - L; if (m < 0) m = 0;
        for (int j = 0; j < m; j++) h->txt[j] = h->txt[j + L];
        h->n = (uint8_t)m;
    }
}

static float softmax3(float a, float b2, float c, int which)
{
    float m = cwl_maxf(a, cwl_maxf(b2, c));
    float z = cwl_logf(cwl_expf(a - m) + cwl_expf(b2 - m) + cwl_expf(c - m)) + m;
    return (which == 0 ? a : which == 1 ? b2 : c) - z;
}

static void element(by_t *b, int s, int d, cwl_out_t *o)
{
    if (d > DMAX) d = DMAX;
    int n = 0;
    if (s == DIT || s == DAH) {
        float a = b->dur[DIT][d], c = b->dur[DAH][d], m = cwl_maxf(a, c);
        float z = cwl_logf(cwl_expf(a - m) + cwl_expf(c - m)) + m;
        for (int i = 0; i < b->nh; i++) {
            hyp_t *h = &b->h[i];
            char ch = h->code > 1 ? b->mo.ch[h->code] : 0;
            for (int e = 0; e < 2; e++) {
                float le = (e ? c : a) - z;
                int nc = h->code << 1 | e;
                if (h->code < 64 && cwl_morse_prefix(&b->mo, nc)) hpush(b, &n, h, le, nc, 0, 0);
                /* a letter gap lost in the noise: finish the letter, this element starts the next one */
                if (ch) hpush(b, &n, h, le - 4.0f + lmw(b, h->prev, ch), 2 | e, ch, 0);
            }
        }
    } else {
        float le = softmax3(b->dur[EG][d], b->dur[CG][d], b->dur[WG][d], 0);
        float lc = softmax3(b->dur[EG][d], b->dur[CG][d], b->dur[WG][d], 1);
        float lw = softmax3(b->dur[EG][d], b->dur[CG][d], b->dur[WG][d], 2);
        for (int i = 0; i < b->nh; i++) {
            hyp_t *h = &b->h[i];
            char ch = h->code > 1 ? b->mo.ch[h->code] : 0;
            if (h->code > 1) hpush(b, &n, h, le, h->code, 0, 0);
            if (ch) {
                hpush(b, &n, h, lc + lmw(b, h->prev, ch), 1, ch, 0);
                hpush(b, &n, h, lw + lmw(b, h->prev, ch) + lmw(b, ch, ' '), 1, ch, ' ');
            } else if (h->code == 1) hpush(b, &n, h, 0, 1, 0, 0);    /* gap after nothing: no text */
        }
    }
    if (n == 0) { commit_common(b, o, 1); beam_reset(b); return; } /* nothing valid: keep the best text, restart */
    prune(b, n);
    /* a long pause (the other station's turn, end of a transmission): nothing more will change the held text */
    commit_common(b, o, s == WG && (float)d > 10.0f * b->T);
}

/* ---- timing adaptation from committed elements */
/* dit length from the recent marks without trusting their labels: 2-means split into dits and dahs (as engine MF) */
static void speed_from_marks(by_t *b, int d)
{
    b->mk[b->mkp] = (float)d; b->mkp = (b->mkp + 1) & 15; if (b->nmk < 16) b->nmk++;
    if (b->nmk < 5) return;
    float c1 = 1e9f, c2 = 0;
    for (int i = 0; i < b->nmk; i++) { c1 = cwl_minf(c1, b->mk[i]); c2 = cwl_maxf(c2, b->mk[i]); }
    int n1 = 0, n2 = 0;
    for (int it = 0; it < 4; it++) {
        float s1 = 0, s2 = 0; n1 = n2 = 0;
        for (int i = 0; i < b->nmk; i++)
            if (cwl_fabsf(b->mk[i] - c1) <= cwl_fabsf(b->mk[i] - c2)) { s1 += b->mk[i]; n1++; } else { s2 += b->mk[i]; n2++; }
        if (n1) c1 = s1 / n1;
        if (n2) c2 = s2 / n2;
    }
    float est;
    if (n1 && n2 && c2 > 1.8f * c1) est = (c1 * n1 + c2 / b->mu[DAH] * n2) / (float)(n1 + n2);
    else { float c = (c1 * n1 + c2 * n2) / (float)(n1 + n2); est = c < 2.0f * b->T ? c : c / b->mu[DAH]; }
    b->T += 0.2f * (est - b->T);
    b->T = cwl_clampf(b->T, 1200.0f / 60 / TK, 1200.0f / 5 / TK);
}

static void adapt(by_t *b, int s, int d)
{
    if (s == DIT || s == DAH) speed_from_marks(b, d);
    float x = (float)d / (b->mu[s] * b->T);
    if (x < 0.4f || x > 2.5f || (s == WG && x > 1.5f)) return;
    float r = (float)d / b->T;
    if (s == DAH) b->mu[DAH] = cwl_clampf(b->mu[DAH] + 0.05f * (r - b->mu[DAH]), 2.2f, 4.2f);
    if (s == CG)  b->mu[CG]  = cwl_clampf(b->mu[CG] + 0.05f * (r - b->mu[CG]), 2.0f, 8.0f);
    if (s == WG)  b->mu[WG]  = cwl_clampf(b->mu[WG] + 0.05f * (r - b->mu[WG]), 4.5f, 16.0f);
    float lz = cwl_logf(x);
    b->sg[s] = cwl_clampf(cwl_sqrtf(0.95f * b->sg[s] * b->sg[s] + 0.05f * lz * lz), 0.15f, 0.6f);
    if (++b->upd >= 40 || cwl_fabsf(b->T - b->durT) > 0.04f * b->durT) {
        b->upd = 0; tables(b);
        cwl_front_set_speed(&b->fe, P_SPD * 1200.0f / (b->T * TK));
    }
}

/* ---- trellis */
static void traceback(by_t *b, uint32_t horizon, cwl_out_t *o)
{
    int s = 0; float bv = NEG;
    for (int k = 0; k < NS; k++) if (b->dl[k] > bv) { bv = b->dl[k]; s = k; }
    if (bv <= NEG) return;
    static const int MAXSEG = 256;
    uint32_t te[256]; uint16_t dd[256]; uint8_t ss[256]; int n = 0;
    uint32_t t = b->t;
    while (t > b->tc && n < MAXSEG && b->t - t < RING - 2) {
        int d = b->bpd[t & RM][s], ps = b->bps[t & RM][s];
        if (d <= 0) break;
        te[n] = t; dd[n] = (uint16_t)d; ss[n] = (uint8_t)s; n++;
        t -= (uint32_t)d; s = ps;
    }
    for (int i = n - 1; i >= 0; i--) {                         /* oldest first */
        if (te[i] > horizon) break;
        if (te[i] - dd[i] < b->tc) continue;                    /* straddles the last commit */
#ifdef CWL_TUNE
        if (getenv("BY_DUMP")) { static const char nm[] = ".-_|/"; fprintf(stderr, "%c%d ", nm[ss[i]], dd[i]); }
#endif
        adapt(b, ss[i], dd[i]);
        element(b, ss[i], dd[i], o);
        b->tc = te[i];
    }
}

static void tick(by_t *b, float pw, cwl_out_t *o)
{
    b->t++;
    if (!b->fe.locked) return;
    if (b->fe.retuned || !b->run) {
        b->fe.retuned = 0; reset_trellis(b); beam_reset(b);
        if (b->fe.lev30 > 0) { b->q30 = b->fe.lev30; b->q80 = cwl_sqrtf(b->fe.lev80); b->lv_n = 1; }   /* replay levels */
        return;
    }
    float l = emission(b, pw);
    uint32_t t = b->t, i = t & RM;
    b->C[i] = b->C[(t - 1) & RM] + l;
    float best_all = NEG;
    for (int s = 0; s < NS; s++) {
        int mark = s <= DAH, dm = b->dmax[s];
        float bv = NEG; int bd = 0;
        for (int d = 1; d <= dm; d++) {
            uint32_t tp = t - (uint32_t)d;
            if (tp < b->t0) break;
            float e = b->en[tp & RM][s];
            if (e <= NEG) continue;
            float v = e + b->dur[s][d] + (mark ? b->C[i] - b->C[tp & RM] : 0.0f);
            if (v > bv) { bv = v; bd = d; }
        }
        b->dl[s] = bv;
        b->bpd[i][s] = (uint16_t)bd;
        b->bps[i][s] = bd ? b->ens[(t - (uint32_t)bd) & RM][s] : 0;
        if (bv > best_all) best_all = bv;
    }
    if (best_all <= NEG) { reset_trellis(b); return; }
    /* entries at boundary t */
    for (int m = DIT; m <= DAH; m++) {
        float bv = NEG; int arg = EG;
        for (int g = EG; g <= WG; g++) if (b->dl[g] > NEG && b->dl[g] + TR_MARK[m] > bv) { bv = b->dl[g] + TR_MARK[m]; arg = g; }
        b->en[i][m] = bv; b->ens[i][m] = (uint8_t)arg;
    }
    for (int g = EG; g <= WG; g++) {
        float bv = NEG; int arg = DIT;
        for (int m = DIT; m <= DAH; m++) if (b->dl[m] > NEG && b->dl[m] + TR_GAP[g - EG] > bv) { bv = b->dl[m] + TR_GAP[g - EG]; arg = m; }
        if (g == WG && b->dl[WG] > bv) { bv = b->dl[WG]; arg = WG; }   /* long pauses chain */
        b->en[i][g] = bv; b->ens[i][g] = (uint8_t)arg;
    }
    if ((t & 255) == 0) {                                      /* rebase scores: keep floats small */
        float off = best_all, c0 = b->C[i];
        for (int k = 0; k < RING; k++) {
            b->C[k] -= c0;
            for (int s = 0; s < NS; s++) if (b->en[k][s] > NEG) b->en[k][s] -= off;
        }
        for (int s = 0; s < NS; s++) if (b->dl[s] > NEG) b->dl[s] -= off;
    }
    if (++b->tb_cnt >= 25) {                                   /* every 100 ms */
        b->tb_cnt = 0;
        float lag = cwl_maxf(P_LAG, 8.0f * b->T);
        if ((float)(t - b->t0) > lag) traceback(b, t - (uint32_t)lag, o);
    }
}

typedef struct { by_t *b; cwl_out_t *o; } by_ctx;
static void by_samp(by_t *b, const cwl_samp_t *s, cwl_out_t *o)
{
    b->acc += s->p;
    if (++b->accn >= TK) { tick(b, b->acc / TK, o); b->acc = 0; b->accn = 0; }
}
static void by_cb(void *u, const cwl_samp_t *s) { by_ctx *c = u; by_samp(c->b, s, c->o); }

static int by_run(void *st, const int16_t *x, int n, char *out, int max)
{
    by_t *b = st;
    cwl_out_t o = { out, 0, max, b->last };
    cwl_samp_t s;
    by_ctx c = { b, &o };
    for (int k = 0; k < n; k++) {
        if (cwl_front_push(&b->fe, x[k], &s)) by_samp(b, &s, &o);
        if (b->fe.replay) { b->acc = 0; b->accn = 0; cwl_front_replay(&b->fe, by_cb, &c); }
    }
    b->last = o.last;
    return o.n;
}

static int by_flush(void *st, char *out, int max)
{
    by_t *b = st;
    cwl_out_t o = { out, 0, max, b->last };
    for (int k = 0; k < 2 * DMAX / 4 && b->run; k++) tick(b, 0.0f, &o);    /* silence lets the last letters finish */
    if (b->run) traceback(b, b->t, &o);
    if (b->nh) {
        hyp_t *h = &b->h[0];
        char ch = h->code > 1 ? b->mo.ch[h->code] : 0;
        if (ch && h->n < HTXT) h->txt[h->n++] = ch;
        commit_common(b, &o, 1);
    }
    b->last = o.last;
    return o.n;
}

static void by_stat(void *st, cwl_stat_t *s)
{
    by_t *b = st;
    s->tone_hz = b->fe.tone; s->wpm = 1200.0f / (b->T * TK); s->locked = b->fe.locked;
    s->mark = b->dl[DIT] > b->dl[EG] || b->dl[DAH] > b->dl[EG];
    float r = b->snr > 1e-3f ? b->snr : 1e-3f;
    s->snr_db = 20.0f * cwl_logf(r) * 0.4342945f;
}

const cwl_engine_t cwl_eng_bayes = { "BAYES", "Duration HMM + beam", sizeof(by_t), by_init, by_run, by_flush, by_stat };
