/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: ITU-T Recommendation S.2 / International Telegraph Alphabet No. 2 (ITA2: 5-unit code, letters
 * and figures cases, start element + 5 information elements + stop element of 1.5 units; figures positions F, G, H
 * left to national use, filled here with the usual amateur ! & #, D-figure WRU shown as $); amateur RTTY practice:
 * 45.45 Bd, 170 Hz shift, mark = higher audio tone on USB, unshift on space. Receiver from textbook non-coherent
 * FSK detection (Proakis, Digital Communications, 4th ed., 5.4: matched filter per tone + envelope comparison) and an
 * asynchronous start-element framer.
 *
 * RTTY receive and transmit, 8 kHz audio, centre frequency hz (mark = hz + shift/2, space = hz - shift/2; rev swaps).
 * Header-only, no libc / libm / malloc.
 *   struct rtty_rx R; rtty_rx_init(&R, 45 | 50 | 75, shift, hz); R.rev, R.afc, R.sql;  rtty_rx_feed(&R, x, n, put, ctx)
 *     chain: mix the centre to 0 Hz -> decimate to 2 kHz -> for mark and space: mix to 0 Hz and integrate over one
 *     unit (matched filter of the rectangular element) -> envelope difference -> start-element framer (the start
 *     edge where the difference turns to space, then each element read where its filter holds it alone) -> ITA2 with
 *     unshift on space.  AFC: two short filters (a third of a unit) at mark and space measure each tone's offset
 *     from its phase rotation.  Squelch: per-element |M - S| / (M + S), averaged.
 *   struct rtty_tx T; rtty_tx_init(&T, baud, shift, hz, rev); rtty_tx_put(&T, ch); rtty_tx_finish(&T);
 *     rtty_tx_audio(&T, buf, max) until 0;  rtty_tx_code(&T) = the code stream alone (host tests).
 *     codes: LTRS LTRS, then the text (upper case) with LTRS / FIGS shifts where needed; a space sets the case back to
 *     letters (the receivers unshift on space); '\n' goes as CR LF.  Audio: 8 units of mark, each code as start (space),
 *     5 units LSB first, 1.5 units stop (mark), then 4 units of mark; phase-continuous FSK.
 */
#ifndef APP_RTTY_H
#define APP_RTTY_H
#include "mdsp.h"

#define RTTY_FS 8000
#define RTTY_LTRS 31
#define RTTY_FIGS 27
static const char RTTY_LET[32] = { 0, 'E', '\n', 'A', ' ', 'S', 'I', 'U', '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
                                   'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q', 'O', 'B', 'G', 0, 'M', 'X', 'V', 0 };
static const char RTTY_FIG[32] = { 0, '3', '\n', '-', ' ', '\'', '8', '7', '\r', '$', '4', 7, ',', '!', ':', '(',
                                   '5', '+', ')', '2', '#', '6', '0', '1', '9', '?', '&', 0, '.', '/', '=', 0 };
static inline float rtty__baud(int b) { return b == 50 ? 50.f : b == 75 ? 75.f : 45.4545f; }

#ifndef RTTY_AFC_Q
#define RTTY_AFC_Q    0.35f                         /* AFC follows only above this character quality (r->q)          */
#define RTTY_AFC_BACK 0.004f                        /* else back to the tuned frequency (per AFC step, ~45 / s)      */
#endif
#ifndef RTTY_COLD
#define RTTY_COLD static                    /* the AFC step (~45 / s): an app may build it Thumb-2               */
#endif
#define RTTY_D   4                                  /* 8 kHz -> 2 kHz                                            */
#define RTTY_RB  64                                 /* filter ring (one unit: <= 44 samples at 2 kHz)            */
struct rtty_rx {
    int rev, afc, sql, open, dcd, figs;
    float baud, fsd, nb, shift, hz, set_hz, range;
    struct md_nco nco, om, os; struct md_dec dec;
    float mr[RTTY_RB], mi[RTTY_RB], sr[RTTY_RB], si[RTTY_RB]; int bp, nlong, nshort, nfix;
    float lmr, lmi, lsr, lsi, smr, smi, ssr, ssi;   /* running sums: one unit (decision), a third (AFC)          */
    float pamr, pami, pasr, pasi, pmr, pmi, psr, psi;   /* AFC: previous short outputs, averaged rotations        */
    float pv;                                       /* previous decision value                                   */
    int st; float t; int bits, nb_got; float qsum, q;   /* framer: 0 idle, 1 in a character; time since the edge */
    uint32_t ns, t0;                                /* decimated sample count, start edge of the character       */
    int hc; float hq[2]; uint32_t ht[2];            /* the previous (judged) and the waiting character           */
    float thr; int afc_n;
    float e1, e2;                                   /* AFC: the estimate's mean and mean square (is it steady?)     */
};
static void rtty_rx_init(struct rtty_rx *r, int baud, int shift, float hz)
{
    char *p = (char *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    r->baud = rtty__baud(baud); r->fsd = (float)RTTY_FS / RTTY_D; r->nb = r->fsd / r->baud;
    r->shift = (float)(shift > 0 ? shift : 170); r->afc = 1; r->sql = 1;
    r->range = md_clamp(r->shift * 0.4f, 30.f, 80.f);
    r->nlong = (int)(r->nb + 0.5f); if (r->nlong > RTTY_RB - 1) r->nlong = RTTY_RB - 1;
    r->nshort = (int)(r->nb / 3 + 0.5f);
    md_dec_init(&r->dec, RTTY_D);
    r->nco.c = r->om.c = r->os.c = 1;
    r->hz = r->set_hz = hz; md_nco_set(&r->nco, hz, RTTY_FS);
    r->hq[0] = r->hq[1] = -1;
    md_nco_set(&r->om, r->shift / 2, r->fsd); md_nco_set(&r->os, -r->shift / 2, r->fsd);
}
MD_UNUSED static void rtty_rx_set_hz(struct rtty_rx *r, float hz) { r->hz = r->set_hz = hz; md_nco_set(&r->nco, hz, RTTY_FS); }

static inline float rtty__thr(const struct rtty_rx *r) { return r->sql == 0 ? -1.f : r->sql == 2 ? 0.5f : 0.43f; }
/* a decoded character goes out (or not) once its successor has come or a pause has shown there is none: it is
 * judged with its neighbours - a run of characters back to back (start edges 7.5 units apart) is a signal, a lone
 * framing in noise is not */
static void rtty__emit(struct rtty_rx *r, int code, void (*put)(void *, int), void *ctx)
{
    if (code == RTTY_LTRS) { r->figs = 0; return; }
    if (code == RTTY_FIGS) { r->figs = 1; return; }
    char c = (r->figs ? RTTY_FIG : RTTY_LET)[code];
    if (code == 4) r->figs = 0;                                /* unshift on space                                */
    if (c && c != '\r') put(ctx, c);
}
static void rtty__judge(struct rtty_rx *r, float qn, int have_next, void (*put)(void *, int), void *ctx)
{
    float cl = 7.5f * r->nb;                                   /* one character, in decimated samples             */
    float qp = r->hq[0] >= 0 && (float)(r->ht[1] - r->ht[0]) < cl + r->nb ? r->hq[0] : 0.3f;
    if (!have_next) qn = 0.3f;
    float m = (qp + r->hq[1] + qn) * (1.f / 3), thr = rtty__thr(r);
    r->q += 0.3f * (m - r->q);
    r->dcd = (int)(md_clamp(r->q, 0, 1) * 100.f + 0.5f);
    r->open = m > thr && r->hq[1] > thr - 0.06f;
#ifdef RTTY_TRACE
    RTTY_TRACE(r, r->hc, r->hq[1]);
#endif
    if (r->open) rtty__emit(r, r->hc, put, ctx);
    r->hq[0] = r->hq[1]; r->ht[0] = r->ht[1]; r->hq[1] = -1;
}
static void rtty__char(struct rtty_rx *r, int code, float q, uint32_t t, void (*put)(void *, int), void *ctx)
{
    if (r->hq[1] >= 0) {                                       /* judge the one waiting, with this one after it   */
        float cl = 7.5f * r->nb;
        rtty__judge(r, (float)(t - r->ht[1]) < cl + r->nb ? q : 0.3f, 1, put, ctx);
    } else if (r->hq[0] >= 0 && (float)(t - r->ht[0]) > 16.f * r->nb) r->hq[0] = -1;
    r->hc = code; r->hq[1] = q; r->ht[1] = t;
}

RTTY_COLD void rtty__afc(struct rtty_rx *r)
{
    float am = md_sqrt(r->pmr * r->pmr + r->pmi * r->pmi), as = md_sqrt(r->psr * r->psr + r->psi * r->psi);
    if (am + as < 1e-20f) return;
    float dm = md_atan2(r->pmi, r->pmr), ds = md_atan2(r->psi, r->psr);
    float dhz = (am * dm + as * ds) / (am + as) * r->fsd / MD_2PI;
    /* only on a signal (the characters' quality near the squelch level); on noise the estimate is random and the
     * receiver walked the whole range (+-68 Hz at 170 Hz shift) between overs, and B-BIT 2 transmits on it
     * (emulator 2026-12-10): then drift back to where the operator tuned */
    r->e1 += 0.1f * (dhz - r->e1); r->e2 += 0.1f * (dhz * dhz - r->e2);
#ifdef RTTY_AFC_TRACE
    RTTY_AFC_TRACE(r, dhz);
#endif
    float v = r->e2 - r->e1 * r->e1;                         /* spread of the estimate: wide on noise          */
    /* decoding, or a steady offset; either way pointing inside the AFC's range (a steady signal further out is a
     * neighbour: a PSK31 carrier 240 Hz away dragged the AFC to its limit, emulator 2026-12-10) */
    if (md_fabs(r->e1) < r->range && (r->q > RTTY_AFC_Q || r->e1 * r->e1 > 4.f * v)) r->hz += 0.08f * dhz;
    else r->hz += RTTY_AFC_BACK * (r->set_hz - r->hz);
    r->hz = md_clamp(r->hz, r->set_hz - r->range, r->set_hz + r->range);
    md_nco_set(&r->nco, r->hz, RTTY_FS);
}

static void rtty_rx_feed(struct rtty_rx *r, const int16_t *x, int n, void (*put)(void *, int), void *ctx)
{
    for (int i = 0; i < n; i++) {
        md_nco_step(&r->nco);
        float v = x[i] * (1.f / 32768.f), zr, zi;
        if (!md_dec_feed(&r->dec, v * r->nco.c, -v * r->nco.s, &zr, &zi)) continue;
        md_nco_step(&r->om); md_nco_step(&r->os);
        float mr = zr * r->om.c + zi * r->om.s, mi = zi * r->om.c - zr * r->om.s;   /* z e^{-j w_m n}          */
        float sr = zr * r->os.c + zi * r->os.s, si = zi * r->os.c - zr * r->os.s;
        int b = r->bp, ol = (b - r->nlong + RTTY_RB) % RTTY_RB, os_ = (b - r->nshort + RTTY_RB) % RTTY_RB;
        r->lmr += mr - r->mr[ol]; r->lmi += mi - r->mi[ol]; r->lsr += sr - r->sr[ol]; r->lsi += si - r->si[ol];
        r->smr += mr - r->mr[os_]; r->smi += mi - r->mi[os_]; r->ssr += sr - r->sr[os_]; r->ssi += si - r->si[os_];
        r->mr[b] = mr; r->mi[b] = mi; r->sr[b] = sr; r->si[b] = si; r->bp = (b + 1) % RTTY_RB;
        if (++r->nfix >= 4096) {                               /* re-sum now and then (float drift)               */
            r->nfix = 0; r->lmr = r->lmi = r->lsr = r->lsi = r->smr = r->smi = r->ssr = r->ssi = 0;
            for (int k = 1; k <= r->nlong; k++) { int j = (r->bp - k + RTTY_RB) % RTTY_RB;
                r->lmr += r->mr[j]; r->lmi += r->mi[j]; r->lsr += r->sr[j]; r->lsi += r->si[j];
                if (k <= r->nshort) { r->smr += r->mr[j]; r->smi += r->mi[j]; r->ssr += r->sr[j]; r->ssi += r->si[j]; } }
        }
        /* AFC: rotation of the short mark / space filters from one sample to the next */
        float a = 1.f / (2 * r->nb);
        float pr = r->smr * r->pamr + r->smi * r->pami, pi = r->smi * r->pamr - r->smr * r->pami;
        r->pmr += a * (pr - r->pmr); r->pmi += a * (pi - r->pmi);
        pr = r->ssr * r->pasr + r->ssi * r->pasi; pi = r->ssi * r->pasr - r->ssr * r->pasi;
        r->psr += a * (pr - r->psr); r->psi += a * (pi - r->psi);
        r->pamr = r->smr; r->pami = r->smi; r->pasr = r->ssr; r->pasi = r->ssi;
        if (r->afc && ++r->afc_n >= r->nlong) { r->afc_n = 0; rtty__afc(r); }
        r->ns++;
        if (r->hq[1] >= 0 && (float)(r->ns - r->ht[1]) > 2.f * 7.5f * r->nb) rtty__judge(r, 0, 0, put, ctx);   /* pause */
        /* decision value: mark envelope - space envelope */
        float em = md_sqrt(r->lmr * r->lmr + r->lmi * r->lmi), es = md_sqrt(r->lsr * r->lsr + r->lsi * r->lsi);
        if (r->rev) { float t = em; em = es; es = t; }
        float dv = em - es, qv = em + es > 1e-20f ? md_fabs(dv) / (em + es) : 0;
        /* framer */
        if (r->st == 0) {
            if (r->pv > 0 && dv <= 0) { r->st = 1; r->t = 0; r->nb_got = 0; r->bits = 0; r->qsum = 0; r->t0 = r->ns; }
        } else {
            r->t += 1.f;
            float due = r->nb * (0.5f + (float)r->nb_got);
            if (r->t >= due) {
                int bit = dv > 0;
                r->qsum += qv;
                if (r->nb_got == 0) { if (bit) r->st = 0; }   /* start element must be space                     */
                else if (r->nb_got <= 5) r->bits |= bit << (r->nb_got - 1);
                else {                                         /* stop element must be mark                       */
                    r->st = 0;
                    if (bit) rtty__char(r, r->bits, r->qsum / 7.f, r->t0, put, ctx);
                    else { r->q += 0.25f * (0 - r->q); r->open = 0; }
                }
                r->nb_got++;
            }
        }
        r->pv = dv;
    }
}

/* ------------------------------------------------------------------------------------------------ transmit */
#define RTTY_TXQ 256
struct rtty_tx {
    int rev, figs, state, pre, fin, done, sent;
    float baud, shift, hz, amp, spb, acc;
    char q[RTTY_TXQ]; int qh, qt, lf;
    int cur, elem;                                 /* code being sent, element index (0 start, 1..5, 6 stop)    */
    int pend[3], np;                               /* codes waiting (shift + character, CR LF)                  */
    struct md_nco nco;
};
static void rtty_tx_init(struct rtty_tx *t, int baud, int shift, float hz, int rev)
{
    char *p = (char *)t; for (unsigned i = 0; i < sizeof *t; i++) p[i] = 0;
    t->baud = rtty__baud(baud); t->shift = (float)(shift > 0 ? shift : 170); t->hz = hz; t->rev = rev;
    t->amp = 0.8f; t->spb = RTTY_FS / t->baud; t->nco.c = 1; t->cur = -1;
}
static int rtty_tx_put(struct rtty_tx *t, int c)
{
    int n = (t->qt + 1) % RTTY_TXQ; if (n == t->qh) return 0;
    t->q[t->qt] = (char)c; t->qt = n; return 1;
}
static void rtty_tx_finish(struct rtty_tx *t) { t->fin = 1; }
MD_UNUSED static int rtty_tx_pending(const struct rtty_tx *t) { return (t->qt - t->qh + RTTY_TXQ) % RTTY_TXQ + t->np; }
static int rtty__lookup(int c, int *figs)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    for (int i = 0; i < 32; i++) {
        if (i == 0 || i == 2 || i == 4 || i == 8 || i == RTTY_FIGS || i == RTTY_LTRS) continue;
        if (RTTY_LET[i] == c) { *figs = 0; return i; }
        if (RTTY_FIG[i] == c) { *figs = 1; return i; }
    }
    return -1;
}
/* next 5-bit code, -1 at the end; while the queue is empty and not finishing: LTRS (idle) */
static int rtty_tx_code(struct rtty_tx *t)
{
    if (t->pre < 2) { t->pre++; return RTTY_LTRS; }
    for (;;) {
        if (t->np) { int c = t->pend[0]; t->pend[0] = t->pend[1]; t->pend[1] = t->pend[2]; t->np--; return c; }
        if (t->qh == t->qt) { if (t->fin) return -1; return RTTY_LTRS; }
        int c = (unsigned char)t->q[t->qh]; t->qh = (t->qh + 1) % RTTY_TXQ; t->sent++;
        if (c == '\n') { t->pend[0] = 8; t->pend[1] = 2; t->np = 2; continue; }
        if (c == '\r') continue;
        if (c == ' ') { t->figs = 0; return 4; }
        int f, k = rtty__lookup(c, &f);
        if (k < 0) continue;
        if (f != t->figs) { t->figs = f; t->pend[t->np++] = f ? RTTY_FIGS : RTTY_LTRS; }
        t->pend[t->np++] = k;
    }
}
static int rtty_tx_audio(struct rtty_tx *t, int16_t *out, int max)
{
    int n = 0;
    while (n < max && !t->done) {
        if (t->acc <= 0) {                                         /* next element                                   */
            float units = 1.f; int mark;
            if (t->state == 0) { mark = 1; units = 8.f; t->state = 1; }
            else if (t->state == 2) { t->done = 1; break; }
            else {
                if (t->cur < 0 || t->elem > 6) { t->cur = rtty_tx_code(t); t->elem = 0;
                    if (t->cur < 0) { t->state = 2; mark = 1; units = 4.f; goto tone; } }
                mark = t->elem == 0 ? 0 : t->elem <= 5 ? (t->cur >> (t->elem - 1)) & 1 : 1;
                if (t->elem == 6) units = 1.5f;
                t->elem++;
            }
        tone:
            t->acc += units * t->spb;
            md_nco_set(&t->nco, t->hz + ((mark ^ t->rev) ? t->shift : -t->shift) / 2, RTTY_FS);
        }
        md_nco_step(&t->nco);
        out[n++] = (int16_t)(t->nco.c * t->amp * 32767.f);
        t->acc -= 1.f;
    }
    return n;
}
#endif
