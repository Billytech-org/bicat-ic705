/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: ITU-R M.476-5 Annex 1 (s.1.2-1.4 100 Bd FSK 170 Hz; s.2 Tables 1 and 2: the 7-unit 4B/3Y code;
 * s.3.2 mode B: DX / RX time diversity, phasing), ITU-R M.625-4 s.4 (mode B FEC: s.4.2 DX + 4 signals + RX,
 * s.4.3 / 4.6.5 use the unmutilated signal, s.4.4 phasing, s.4.6.7 end of emission: idle alpha in DX),
 * ITU-R M.540-2 Annex II (NAVTEX format ZCZC B1B2B3B4 ... NNNN). Non-coherent FSK matched filter and soft
 * maximum-likelihood combining of the two copies: textbook detection theory (e.g. Proakis, Digital Communications,
 * non-coherent orthogonal signals and diversity). Own design, written from those documents.
 *
 * NAVTEX / SITOR-B receiver for B-ICAT apps: 8 kHz s16 audio in, the received characters out. Header-only, no libc,
 * no libm, no malloc, float, fixed buffers (about 3 KB of state).
 *
 *   struct nvx_rx R; nvx_init(&R, rev, out_fn, ctx); nvx_feed(&R, samples, n);
 *   out_fn(ctx, ch)  ch = a printable character, '\n' for line feed (carriage return is dropped)
 *   R.state (NVX_STANDBY / NVX_SYNC), R.afc (Hz off the centre), R.chars, R.errs (low-confidence characters)
 *
 * Signal: mark (B, the higher tone) = centre + 85 Hz, space (Y) = centre - 85 Hz; rev = 1 swaps them. Centre
 * 1000 Hz (dial 1 kHz below the station in USB), followed by an AFC of +-60 Hz.
 *
 * 1. Front end: two complex mixers (mark, space), 1 ms partial sums, a 10 ms boxcar = the matched filter of one
 *    100 Bd element, evaluated every 1 ms. Soft element d = |M| - |S| (non-coherent FSK).
 * 2. Element timing: per 1 ms phase a running mean of |d| (largest at the element centre); the sampling instant
 *    moves at most 1 ms per element towards the best phase. AFC: phase advance of the tones over 10 ms.
 * 3. Framing: SITOR-B is a stream of 7-element signals, DX and RX alternating, the RX copy of a signal 5 slots
 *    after its DX copy. Every element ends a slot of one of 14 alignments (7 element phases x DX / RX). For each
 *    alignment a running score of how well the slot pair (DX 5 slots back, RX now) fits a valid pair: the same
 *    4B/3Y signal twice, or the phasing pair (phasing signal 2 in DX, phasing signal 1 in RX). The best alignment
 *    locks when it stands clearly above the others and phasing pairs were seen (M.625 s.4.4.3), or the repetition
 *    fit alone is very strong (tuned in during traffic).
 * 4. Decoding: soft ML over the 35 constant-ratio signals with the DX and RX copies summed (when one copy is clean
 *    this is M.625 s.4.6.5's "use the unmutilated one"; when both are hurt it still finds the likeliest signal).
 *    Letter / figure shift as ITA2. Characters already in the history when the lock comes are decoded too.
 * 5. Back to stand-by on two idle-alpha signals (end of emission) or when the alignment's score sinks to the
 *    level of the other alignments (signal gone). */
#ifndef APP_NAVTEX_RX_H
#define APP_NAVTEX_RX_H
#include <stdint.h>

#define NVX_FS     8000
#define NVX_CH     8                   /* samples per 1 ms chunk                                                    */
#define NVX_SPB    10                  /* chunks per element (10 ms = 100 Bd)                                       */
#define NVX_HB     512                 /* soft element history (5.1 s, power of two)                                */
#define NVX_SHIFT  85.f                /* half the 170 Hz shift                                                     */
#define NVX_CENTRE 1000.f
#define NVX_PEND   24                  /* characters held back at most                                              */

enum { NVX_STANDBY, NVX_SYNC };
/* 7-unit signals, first element in bit 6, B (mark, higher tone) = 1. Index = M.476 Table 1 combination - 1. */
enum { NVX_CR = 26, NVX_LF, NVX_LTRS, NVX_FIGS, NVX_SP, NVX_BLANK, NVX_ALPHA, NVX_BETA, NVX_RQ, NVX_NSIG };
static const char *const nvx__tab[NVX_NSIG] = {
    "BBBYYYB", "YBYYBBB", "BYBBBYY", "BBYYBYB", "YBBYBYB", "BBYBBYY", "BYBYBBY", "BYYBYBB", "BYBBYYB", "BBBYBYY",
    "YBBBBYY", "BYBYYBB", "BYYBBBY", "BYYBBYB", "BYYYBBB", "BYBBYBY", "YBBBYBY", "BYBYBYB", "BBYBYYB", "YYBYBBB",
    "YBBBYYB", "YYBBBBY", "BBBYYBY", "YBYBBBY", "BBYBYBY", "BBYYYBB",                         /* A .. Z           */
    "YYYBBBB", "YYBBYBB", "YBYBBYB", "YBBYBBY", "YYBBBYB", "YBYBYBB",                         /* CR LF LTRS FIGS SP blank */
    "BBBBYYY", "BBYYBBY", "YBBYYBB" };                    /* idle alpha = phasing 1, idle beta, RQ = phasing 2      */
/* figure case of A..Z (Table 1); 0 = nothing printed (D = who-are-you, F G H unassigned, J = bell) */
static const char nvx__fig[26] = { '-', '?', ':', 0, '3', 0, 0, 0, '8', 0, '(', ')', '.', ',', '9', '0', '1', '4', '\'',
                                   '5', '7', '=', '2', '/', '6', '+' };

typedef void (*nvx_out_fn)(void *ctx, char ch);
struct nvx_rx {
    int rev; nvx_out_fn out; void *ctx;
    /* mixers: phasors and per-sample rotations of the two tones */
    float pr[2], pi[2], wr[2], wi[2], afc;
    float ar[2], ai[2]; int na, nren;              /* the running 1 ms partial sums                                  */
    float cr[2][NVX_SPB], ci[2][NVX_SPB]; int cx;  /* the last 10 partial sums (boxcar)                              */
    float mr[2][NVX_SPB], mi[2][NVX_SPB];          /* boxcar outputs of the last 10 ms (AFC lag)                     */
    float qr, qi, qp;                              /* AFC: smoothed phase advance and its power                      */
    uint32_t tick, next_t;                         /* 1-ms counter; the next element instant                          */
    float ph[NVX_SPB];                             /* timing: mean |d| per 1 ms phase                                */
    float sb[NVX_HB]; uint32_t nb;                 /* soft elements                                                   */
    float sc[14], phs[14];                         /* per alignment: pair fit, phasing-pair rate                      */
    int tstep, state, al, figs, alpha_run, quiet, wait, undecided, printed, rep_al, rep_n, goodrun, np;
    char pend[NVX_PEND];                           /* characters held back (low confidence)                          */
    uint32_t chars, errs, locks;
    float q;                                       /* decode confidence (running mean of the pair fit)               */
    uint8_t code[NVX_NSIG];
};

static float nvx__sqrt(float x)
{
    if (x <= 0.f) return 0.f;
    union { float f; uint32_t u; } v; v.f = x; v.u = (v.u >> 1) + 0x1fbd1df5u;   /* first guess, then Newton          */
    float y = v.f; y = 0.5f * (y + x / y); y = 0.5f * (y + x / y); return 0.5f * (y + x / y);
}
static float nvx__sin(float x)
{
    const float PI = 3.14159265f, TP = 6.28318531f;
    while (x > PI) x -= TP;
    while (x < -PI) x += TP;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x; return x * (1.f - x2 / 6.f * (1.f - x2 / 20.f * (1.f - x2 / 42.f * (1.f - x2 / 72.f))));
}
static float nvx__atan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.f) return 0.f;
    float a = mn / mx, s = a * a, r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159265f - r;
    return y < 0 ? -r : r;
}
static void nvx__tune(struct nvx_rx *r)
{
    for (int k = 0; k < 2; k++) {                   /* k = 0 mark (B), 1 space (Y)                                     */
        float f = NVX_CENTRE + r->afc + ((k == 0) != (r->rev != 0) ? NVX_SHIFT : -NVX_SHIFT);
        float w = 6.28318531f * f / NVX_FS;
        r->wr[k] = nvx__sin(w + 1.57079633f); r->wi[k] = -nvx__sin(w);   /* multiply by e^-jwt                         */
    }
}
static void nvx_init(struct nvx_rx *r, int rev, nvx_out_fn out, void *ctx)
{
    uint8_t *p = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    r->rev = rev; r->out = out; r->ctx = ctx;
    r->pr[0] = r->pr[1] = 1.f; r->next_t = NVX_SPB;
    for (int c = 0; c < NVX_NSIG; c++) { int v = 0; for (int i = 0; i < 7; i++) v = v << 1 | (nvx__tab[c][i] == 'B'); r->code[c] = (uint8_t)v; }
    nvx__tune(r);
}

/* correlation of the 7 soft elements ending at element n with every signal; *mag = sum of |element| */
static void nvx__corr(const struct nvx_rx *r, uint32_t n, float *c, float *mag)
{
    float x[7], m = 0.f;
    for (int i = 0; i < 7; i++) { x[i] = r->sb[(n - 6 + (uint32_t)i) & (NVX_HB - 1)]; m += x[i] < 0 ? -x[i] : x[i]; }
    for (int s = 0; s < NVX_NSIG; s++) {
        float a = 0.f; int v = r->code[s];
        for (int i = 0; i < 7; i++) a += (v >> (6 - i) & 1) ? x[i] : -x[i];
        c[s] = a;
    }
    *mag = m;
}
/* the pair DX (ending at element n - 35) + RX (ending at n): the best signal and its fit 0..1. NVX_NSIG = a phasing
   pair: phasing signal 2 (RQ) in DX and phasing signal 1 (alpha) in RX (M.476 s.3.2.1.2, M.625 s.4.4.2), or the
   other way round (some senders, our golden generator among them); the traffic repetition then decides the twin. */
static int nvx__pair(const struct nvx_rx *r, uint32_t n, float *fit)
{
    float cd[NVX_NSIG], cr[NVX_NSIG], md, mr;
    nvx__corr(r, n - 35u, cd, &md); nvx__corr(r, n, cr, &mr);
    int best = NVX_NSIG; float b = cd[NVX_RQ] + cr[NVX_ALPHA], b2 = cd[NVX_ALPHA] + cr[NVX_RQ];
    if (b2 > b) b = b2;
    for (int s = 0; s < NVX_NSIG; s++) if (cd[s] + cr[s] > b) { b = cd[s] + cr[s]; best = s; }
    *fit = md + mr > 0.f ? b / (md + mr) : 0.f;
    return best;
}
static void nvx__flush(struct nvx_rx *r)
{
    for (int i = 0; i < r->np; i++) { r->chars++; if (r->out) r->out(r->ctx, r->pend[i]); }
    r->np = 0;
}
/* back to stand-by: characters still held back are dropped (decoded after the signal went), the scores start afresh */
static void nvx__standby(struct nvx_rx *r)
{
    r->state = NVX_STANDBY; r->np = 0;
    for (int k = 0; k < 14; k++) r->sc[k] = r->phs[k] = 0.f;
}
/* NORM / REV: swap mark and space (the receiver starts again) */
static void nvx_set_rev(struct nvx_rx *r, int rev)
{
    r->rev = rev; nvx__tune(r); nvx__standby(r);
}
static void nvx__emit(struct nvx_rx *r, int s, float fit)
{
    r->q += 0.1f * (fit - r->q);
    /* end of emission: two idle alpha (M.625 s.4.6.7.2), or two phasing pairs after traffic (a sender that ends with
       phasing; a break with phasing between messages just locks again on it) */
    if (s == NVX_ALPHA || s == NVX_NSIG) { if (++r->alpha_run >= 2 && r->printed >= 4) { nvx__flush(r); nvx__standby(r); } return; }
    r->alpha_run = 0; r->printed++;
    /* held back until three confident characters in a row (fit >= 0.8, the alignment clear of the rest): a false
       lock on noise or the tail after the signal went is dropped with the stand-by instead of printed */
    r->goodrun = fit >= 0.8f && r->quiet == 0 ? r->goodrun + 1 : 0;
    if (fit < 0.6f) r->errs++;
#ifdef NVX_TRACE_FIT
    NVX_TRACE_FIT(fit, s);
#endif
    char ch = 0;
    /* F G H (unassigned), D (who are you) and J (bell) never come in figure case in NAVTEX text: the letter shift was
       lost, so back to letters (M.540 s.7 asks senders for redundant shifts; this is the receiving end of that) */
    if (s < 26 && r->figs && !nvx__fig[s]) r->figs = 0;
    if (s < 26) ch = r->figs ? nvx__fig[s] : (char)('A' + s);
    else if (s == NVX_LF) ch = '\n';
    else if (s == NVX_SP) ch = ' ';
    else if (s == NVX_LTRS) r->figs = 0;
    else if (s == NVX_FIGS) r->figs = 1;          /* CR, blank, beta, RQ: nothing                                 */
    if (ch) {
        if (r->np == NVX_PEND) { for (int i = 1; i < NVX_PEND; i++) r->pend[i - 1] = r->pend[i]; r->np--; }
        r->pend[r->np++] = ch;
    }
    if (r->goodrun >= 3) nvx__flush(r);
}
/* decode the pairs of alignment al from the last phasing pair in the history (at most 30 pairs back; a run of three
   poor fits also ends the look-back: noise before the signal) up to element n */
static void nvx__catch_up(struct nvx_rx *r, uint32_t n)
{
    uint32_t start = n; int poor = 0;
    for (int j = 1; j <= 30 && n > 14u * (uint32_t)j + 42u; j++) {
        uint32_t t = n - 14u * (uint32_t)j; float f;
        if (nvx__pair(r, t, &f) == NVX_NSIG) break;
        if (f < 0.55f) { if (++poor >= 3) break; } else poor = 0;
        start = t;
    }
    for (uint32_t t = start; t != n + 14u && r->state == NVX_SYNC; t += 14u) { float f; int sg = nvx__pair(r, t, &f); nvx__emit(r, sg, f); }
}
static void nvx__others(const struct nvx_rx *r, int a, float *best, float *mean, int *bi)
{
    float o = -1.f, m = 0.f; int oi = 0;
    for (int j = 0; j < 14; j++) if (j != a && j != (a + 7) % 14) { m += r->sc[j]; if (r->sc[j] > o) { o = r->sc[j]; oi = j; } }
    *best = o; *mean = m / 12.f; if (bi) *bi = oi;
}
/* one soft element */
static void nvx__element(struct nvx_rx *r, float d)
{
    uint32_t n = ++r->nb; r->sb[n & (NVX_HB - 1)] = d;
    if (n < 42u) return;
    int k = (int)(n % 14u); float fit; int s = nvx__pair(r, n, &fit);
    r->sc[k] += 0.2f * (fit - r->sc[k]);
    r->phs[k] += 0.2f * ((s == NVX_NSIG && fit > 0.5f ? 1.f : 0.f) - r->phs[k]);
    float o, m; int oi;
    if (r->state == NVX_SYNC) {
        int tw = (r->al + 7) % 14;
        if (r->undecided) {                         /* phasing seen: DX / RX not known until the traffic repeats       */
            if (k != r->al && k != tw) return;
            if (r->sc[tw] > r->sc[r->al] + 0.12f) r->al = tw;
            else if (!(r->sc[r->al] > r->sc[tw] + 0.12f)) {
                nvx__others(r, r->al, &o, &m, 0);
                float t = r->sc[r->al] > r->sc[tw] ? r->sc[r->al] : r->sc[tw];
                if (++r->wait > 80 || t < m + 0.05f) nvx__standby(r);   /* no traffic: give up        */
                return;
            }
            r->undecided = 0; r->quiet = r->wait = 0; r->printed = 0; r->goodrun = 0;
            nvx__catch_up(r, n - (k == r->al ? 0u : 7u));   /* catch up to the al pair that just ended (or 7 back) */
            return;
        }
        if (k != r->al) return;
        nvx__others(r, r->al, &o, &m, &oi);
        if (r->sc[k] < m + 0.05f) r->goodrun = 0;
        nvx__emit(r, s, fit);
        if (r->sc[tw] > o) { o = r->sc[tw]; oi = tw; }
        if (r->sc[k] < m + 0.05f) { if (++r->quiet > 12) nvx__standby(r); } else r->quiet = 0;   /* signal gone */
        if (o > r->sc[k] + 0.10f && o > m + 0.15f) { if (++r->wait > 8) { r->al = oi; r->wait = 0; } } else r->wait = 0;   /* slipped  */
#ifdef NVX_TRACE
        if (r->state != NVX_SYNC) { NVX_TRACE("drop at %u: sc %.2f other %.2f mean %.2f alpha %d:", n, r->sc[k], o, m, r->alpha_run); for (int j = 0; j < 14; j++) NVX_TRACE(" %.2f", r->sc[j]); NVX_TRACE("\n"); }
#endif
        return;
    }
    /* stand-by: lock on the clearly best alignment with phasing pairs, or on a very good repetition fit */
    int b = 0; for (int j = 1; j < 14; j++) if (r->sc[j] > r->sc[b]) b = j;
    if (b != k) return;
    nvx__others(r, b, &o, &m, 0);
    int ph = r->phs[b] > 0.5f && r->sc[b] > o + 0.06f && r->sc[b] > m + 0.10f;
    /* repetition alone (tuned in during traffic): the alignments one element off still score high (the DX and RX
       windows share 6 elements), so a small margin over them, a large one over the twin and the rest, 3 times running */
    int rep = r->sc[b] > 0.85f && r->sc[b] > o + 0.05f && r->sc[b] > m + 0.20f && r->sc[b] > r->sc[(b + 7) % 14] + 0.15f;
    if (rep) { if (b != r->rep_al) { r->rep_al = b; r->rep_n = 0; } rep = ++r->rep_n >= 3; } else r->rep_n = 0;
    if (!(r->sc[b] > 0.45f && (ph || rep))) return;
#ifdef NVX_TRACE
    NVX_TRACE("lock at %u: al %d sc %.2f other %.2f mean %.2f phs %.2f %s\n", n, b, r->sc[b], o, m, r->phs[b], ph ? "phasing" : "repetition");
#endif
    r->state = NVX_SYNC; r->al = b; r->figs = 0; r->alpha_run = 0; r->quiet = r->wait = 0; r->printed = 0; r->goodrun = 0; r->np = 0; r->locks++; r->q = r->sc[b];
    r->undecided = !rep;
    if (rep) nvx__catch_up(r, n);
}
/* 1 ms tick: boxcar outputs, AFC, element timing */
static void nvx__tick(struct nvx_rx *r)
{
    int x = r->cx; float a[2];
    for (int k = 0; k < 2; k++) {
        r->cr[k][x] = r->ar[k]; r->ci[k][x] = r->ai[k]; r->ar[k] = r->ai[k] = 0.f;
        float sr = 0.f, si = 0.f; for (int i = 0; i < NVX_SPB; i++) { sr += r->cr[k][i]; si += r->ci[k][i]; }
        float pr = r->mr[k][x], pi = r->mi[k][x];      /* the boxcar output 10 ms back (same ring slot)            */
        r->qr += 0.002f * ((sr * pr + si * pi) - r->qr); r->qi += 0.002f * ((si * pr - sr * pi) - r->qi);
        r->mr[k][x] = sr; r->mi[k][x] = si;
        a[k] = nvx__sqrt(sr * sr + si * si);
        r->qp += 0.002f * (a[k] * nvx__sqrt(pr * pr + pi * pi) - r->qp);
    }
    r->cx = (x + 1) % NVX_SPB;
    /* soft element: |M|^2 - |S|^2, the low-SNR form of the non-coherent FSK log-likelihood ratio (measured on our
       stress set: 45 % CER at -10 dB against 54 % for |M| - |S|) */
    float d = a[0] * a[0] - a[1] * a[1], ad = d < 0 ? -d : d;
    int p = (int)(r->tick % NVX_SPB);
    r->ph[p] += 0.01f * (ad - r->ph[p]);           /* ~100 elements                                                */
    if (r->tick == r->next_t) {
        nvx__element(r, d);
        int b = 0; for (int i = 1; i < NVX_SPB; i++) if (r->ph[i] > r->ph[b]) b = i;
        int diff = (b - p + NVX_SPB + NVX_SPB / 2) % NVX_SPB - NVX_SPB / 2, step = 0;
        /* 1 ms steps: any element in stand-by, at most every 10th element when locked (senders keep 30 ppm) */
        if (diff && r->ph[b] > r->ph[p] * 1.02f && (r->state != NVX_SYNC || ++r->tstep >= 10)) { step = diff > 0 ? 1 : -1; r->tstep = 0; }
        r->next_t = r->tick + NVX_SPB + (uint32_t)step;
        /* AFC every 10 elements, only on a coherent tone (|q| near its power), +-60 Hz */
        if (r->nb % 10u == 0 && r->qp > 0.f) {
            float qm = nvx__sqrt(r->qr * r->qr + r->qi * r->qi);
            if (qm > 0.5f * r->qp) {
                float df = nvx__atan2(r->qi, r->qr) / (6.28318531f * 0.010f);
                r->afc += 0.25f * df;
                if (r->afc > 60.f) r->afc = 60.f;
                if (r->afc < -60.f) r->afc = -60.f;
                nvx__tune(r);
            }
        }
    }
    r->tick++;
}
static void nvx_feed(struct nvx_rx *r, const int16_t *s, int n)
{
    for (int i = 0; i < n; i++) {
        float v = (float)s[i] * (1.f / 32768.f);
        for (int k = 0; k < 2; k++) {
            r->ar[k] += v * r->pr[k]; r->ai[k] += v * r->pi[k];
            float t = r->pr[k] * r->wr[k] - r->pi[k] * r->wi[k];
            r->pi[k] = r->pr[k] * r->wi[k] + r->pi[k] * r->wr[k]; r->pr[k] = t;
        }
        if (++r->nren >= 512) {
            r->nren = 0;
            for (int k = 0; k < 2; k++) { float g = 1.5f - 0.5f * (r->pr[k] * r->pr[k] + r->pi[k] * r->pi[k]); r->pr[k] *= g; r->pi[k] *= g; }
        }
        if (++r->na == NVX_CH) { r->na = 0; nvx__tick(r); }
    }
}
#endif
