/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: Recommendation ITU-R M.1677-1 (International Morse code), Part I section 1 (letters, figures,
 * punctuation, the signs used here) and Part II (dash = 3 dots, element space = 1 dot); the dot length of the
 * PARIS standard word (1200 ms / WPM). Receiver from textbook envelope detection of an on-off keyed carrier with
 * adaptive threshold and element-length classification.
 *
 * CW receive and transmit, 8 kHz audio. Header-only, no libc / libm / malloc.
 *   struct cw_rx R; cw_rx_init(&R, hz, wpm);  cw_rx_feed(&R, x, n, put, ctx);  cw_rx_flush(&R, put, ctx)
 *     chain: impulse blanker -> mix to 0 Hz -> decimate to 500 Hz -> a bank of 11 filters 15 Hz apart (+-75 Hz) finds
 *     the tone (AFC: it follows a tone up to 3 filters / 45 Hz off, never a stronger one further out, which is another
 *     station) -> envelope through a boxcar of half a dot at the tone -> key down / up with an adaptive threshold
 *     between noise floor and peak (never below CW_KEYN x the noise; a strong mark level is held CW_HANG through a
 *     pause), debounced -> dots and dashes split halfway between the two groups of the last 12 marks, dot length
 *     learned from them (5-60 WPM, any starting speed; the boxcar, debounce and glitch filter never slower than
 *     12 WPM, so a speed far too slow cannot hide the elements that would correct it; a mark over 15 of those dots is a
 *     carrier, not an element) -> elements, letters at a gap of 2 dots, a word space at a gap
 *     of max(5 dots, 1.6 x the letter gap; the letter gap follows the shorter gaps after printed letters, so 3 / 7
 *     and 5 / 11 dot spacing both work). cw_rx_set_hz to another signal (> 20 Hz) starts afresh (levels, marks, speed).
 *     Host test: apps/bbit2/test/t_cwrx.c.
 *     R.hz = the tone, R.wpm = measured speed, R.snr_ok = the squelch (peak over noise).
 *   CW_TAB (written characters), CW_PRO (procedure signals <SN> <HH> <AS> <SK> <KA>), cw_rare(c): the shared ITU table
 *   (CWDX's multi-signal decoder uses it too).
 *   struct cw_tx T; cw_tx_init(&T, hz, wpm); cw_tx_put(&T, ch) ...; cw_tx_finish(&T);  cw_tx_audio(&T, buf, max) until 0
 *     cw_tx_run(&T, &on, &len) = the key runs alone (host tests). Dot = 9600 / WPM samples; dash 3, element gap 1;
 *     B-BIT spacing (as B-BIT has always sent): letter gap 5 dots, word gap 11 dots; at the end 3 dots after the
 *     last letter and 4 more per trailing space / newline, + 1 sample. Characters without a Morse sign are skipped.
 *     Raised-cosine edges of 4 ms inside each element.
 */
#ifndef APP_MORSE_H
#define APP_MORSE_H
#include "mdsp.h"

#define CW_FS 8000
/* ITU-R M.1677-1: sign as bits, first element = most significant after a leading 1 marker; 1 = dash, 0 = dot */
struct cw_sign { char c; uint8_t code; };
static const struct cw_sign CW_TAB[] = {
    { 'A', 0x05 }, { 'B', 0x18 }, { 'C', 0x1a }, { 'D', 0x0c }, { 'E', 0x02 }, { 'F', 0x12 }, { 'G', 0x0e }, { 'H', 0x10 },
    { 'I', 0x04 }, { 'J', 0x17 }, { 'K', 0x0d }, { 'L', 0x14 }, { 'M', 0x07 }, { 'N', 0x06 }, { 'O', 0x0f }, { 'P', 0x16 },
    { 'Q', 0x1d }, { 'R', 0x0a }, { 'S', 0x08 }, { 'T', 0x03 }, { 'U', 0x09 }, { 'V', 0x11 }, { 'W', 0x0b }, { 'X', 0x19 },
    { 'Y', 0x1b }, { 'Z', 0x1c },
    { '0', 0x3f }, { '1', 0x2f }, { '2', 0x27 }, { '3', 0x23 }, { '4', 0x21 }, { '5', 0x20 }, { '6', 0x30 }, { '7', 0x38 },
    { '8', 0x3c }, { '9', 0x3e },
    { '.', 0x55 }, { ',', 0x73 }, { ':', 0x78 }, { '?', 0x4c }, { '\'', 0x5e }, { '-', 0x61 }, { '/', 0x32 }, { '(', 0x36 },
    { ')', 0x6d }, { '"', 0x52 }, { '=', 0x31 }, { '+', 0x2a }, { '@', 0x5a },
};
#define CW_NTAB ((int)(sizeof CW_TAB / sizeof CW_TAB[0]))
static int cw_code(int c)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    for (int i = 0; i < CW_NTAB; i++) if (CW_TAB[i].c == c) return CW_TAB[i].code;
    return 0;
}
static int cw_char(int code) { for (int i = 0; i < CW_NTAB; i++) if (CW_TAB[i].code == code) return CW_TAB[i].c; return 0; }
/* Procedure signals of M.1677 1.1.3 that have no written character, for receivers that print them (CWDX) in the
 * usual amateur notation; same bit layout as CW_TAB, but 16 bits: the error sign is eight dots. */
struct cw_prosign { const char *txt; uint16_t code; };
static const struct cw_prosign CW_PRO[] = {
    { "<SN>", 0x22 },   /* understood         ...-.     */
    { "<HH>", 0x100 },  /* error              ........  */
    { "<AS>", 0x28 },   /* wait               .-...     */
    { "<SK>", 0x45 },   /* end of work        ...-.-    */
    { "<KA>", 0x35 },   /* starting signal    -.-.-     */
};
#define CW_NPRO ((int)(sizeof CW_PRO / sizeof CW_PRO[0]))
/* how seldom a character is sent (a receiver's prior): 0 letters, 1 figures, 2 . , ? / = +, 3 other signs */
MD_UNUSED static int cw_rare(int c)
{
    if (c >= 'A' && c <= 'Z') return 0;
    if (c >= '0' && c <= '9') return 1;
    return c == '.' || c == ',' || c == '?' || c == '/' || c == '=' || c == '+' ? 2 : 3;
}

#define CW_D     16                                 /* 8 kHz -> 500 Hz                                            */
#define CW_FSD   500.f
#define CW_NB    11                                 /* AFC filter bank                                            */
#define CW_BANKL 16                                 /* bank boxcar: 32 ms                                         */
#define CW_RB    64
#ifndef CW_GPR
#define CW_GPR   0.1f                               /* how fast the letter gap creeps up                         */
#endif
#define CW_NMK   12                                 /* marks kept for the dot / dash split                       */
#define CW_FDMAX 50.f                               /* front end (boxcar, debounce, glitch) at most a 12 WPM dot */
#define CW_FLOOR 0.0005f                            /* envelope floor (about -66 dBFS)                            */
#ifndef CW_SNR
#define CW_SNR   4.f                                /* key-down over key-up envelope needed to print              */
#endif
#ifndef CW_COLD
#define CW_COLD static                              /* per mark / AFC step (a few a second): an app may build Thumb-2 */
#endif
#ifndef CW_KEYN
#define CW_KEYN  3.f                                /* key-down threshold at least this x the key-up envelope      */
#endif
#ifndef CW_HANG
#define CW_HANG  2500                               /* a strong mark level is held this long after a mark (5 s)  */
#endif
#ifndef CW_HANGR
#define CW_HANGR 6.f                                /* ... strong: over this x the key-up envelope               */
#endif
struct cw_rx {                                      /* the scalars first: short offsets (Thumb-2 / VFP code size) */
    float hz, set_hz, range, nf;                    /* tone, tone set, AFC range, noise level (key-up envelope)   */
    float rms; uint32_t big;                        /* impulse blanker                                            */
    int zp, afc_n, nfix, w0;                        /* w0: the starting speed (cw_rx_init), again after a retune  */
    /* from here to the end of zi: cleared by a retune to another signal (cw_rx_set_hz) */
    float er, ei; int ld;                           /* decision boxcar (half a dot) sums                          */
    float pk; int key, cnt, deb_n;                  /* mark level, key state, samples in the state, debounce count */
    float dot, sdot, ldash, gap; int deb;           /* dot (samples at 500 Hz), mean dot / dash marks, letter gap, */
                                                    /* the front end's debounce (cw__ld)                           */
    uint16_t mk[CW_NMK]; int nmk, pmk;              /* the last marks: the dot / dash split (speed changes)        */
    int ngp;                                        /* a gap after a letter was seen                               */
    int el, nel, sp_done, ch_done, snr_ok, wpm, need_sp, idle, lgap, since;  /* lgap: a letter printed, since:        */
                                                    /* samples since the last mark taken ended                     */
    float zr[CW_RB], zi[CW_RB];                     /* decimated samples at the tone                              */
    struct md_nco nco, bo[CW_NB]; struct md_dec dec;
    float br[CW_NB][CW_BANKL], bi[CW_NB][CW_BANKL], bsr[CW_NB], bsi[CW_NB], bp_[CW_NB];
};
/* the decision boxcar: half a dot, but never longer than at 12 WPM (CW_FDMAX), nor the debounce and the glitch
 * filter that follow it: a speed estimate far too slow would otherwise merge a fast station's elements into long
 * marks that confirm it, and the receiver stayed at its 5 WPM floor (2026-12-23); slower stations lose a little SNR */
CW_COLD void cw__ld(struct cw_rx *r)
{
    float fd = r->dot < CW_FDMAX ? r->dot : CW_FDMAX;
    r->deb = (int)(fd * 0.2f); if (r->deb < 2) r->deb = 2;
    int ld = (int)(fd * 0.5f + 0.5f); if (ld < 4) ld = 4; if (ld > CW_RB - 1) ld = CW_RB - 1;
    if (ld != r->ld) {                                  /* re-sum the decision boxcar at its new length            */
        r->ld = ld; r->er = r->ei = 0;
        for (int k = 1; k <= ld; k++) { int j = (r->zp - k + CW_RB) % CW_RB; r->er += r->zr[j]; r->ei += r->zi[j]; }
    }
}
/* a retune (hz > 20 Hz). More than 20 Hz away is another signal (a touch on the waterfall): the receiver starts
 * afresh, as on mode entry: mark level, key, marks, gaps, speed (back to the starting speed) and the boxcar's samples
 * of the old tone, so nothing heard before the tap (an RTTY station, a carrier, the emulator's 1000 Hz test tone)
 * stays in the mark history (2026-12-23). The noise level stays. Less (the wheel's 5 Hz steps) only moves the tone. */
MD_UNUSED CW_COLD void cw_rx_set_hz(struct cw_rx *r, float hz)
{
    if (md_fabs(hz - r->hz) > 20.f) {
        for (char *p = (char *)&r->er; p < (char *)(r->zi + CW_RB); p++) *p = 0;
        r->dot = r->sdot = CW_FSD * 1.2f / (float)r->w0; r->ldash = 3 * r->dot; r->wpm = r->w0;   /* gap: 1st mark */
        r->el = 1; cw__ld(r);
    }
    r->hz = r->set_hz = hz; md_nco_set(&r->nco, hz, CW_FS);
    for (int k = 0; k < CW_NB; k++) r->bp_[k] = 0;
}
static void cw_rx_init(struct cw_rx *r, float hz, int wpm)
{
    char *p = (char *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    if (wpm < 5) wpm = 20;
    r->range = 75.f; r->nco.c = 1; r->w0 = wpm; r->rms = 0.01f;
    md_dec_init(&r->dec, CW_D);
    for (int k = 0; k < CW_NB; k++) { r->bo[k].c = 1; md_nco_set(&r->bo[k], (float)(k - CW_NB / 2) * 15.f, CW_FSD); }
    cw_rx_set_hz(r, hz);                                /* hz > 20 Hz: the speed and the boxcar as after a retune */
}

static void cw__emit(struct cw_rx *r, void (*put)(void *, int), void *ctx)
{
    if (r->nel && r->nel <= 7) { int c = cw_char(r->el); if (c && r->snr_ok) { put(ctx, c); r->need_sp = r->lgap = 1; } }
    r->el = 1; r->nel = 0;
}
CW_COLD void cw__mark(struct cw_rx *r, int len)
{
#ifdef CW_TRACE
    CW_TRACE(r, len);
#endif
    float m = (float)len;
    /* a glitch (under 0.3 of the front end's dot), or a carrier (over 15 of them: no element, nothing learnt) */
    if (5 * len < 3 * r->ld || len > 30 * r->ld) return;
    if (!r->snr_ok) { r->el = 1; r->nel = 0; return; } /* noise: no element, nothing learnt, start afresh         */
    r->idle = 0;
    if (r->lgap) {   /* the gap from the letter printed last to this mark (noise marks inside it do not end it) */
        /* the letter gap follows the shorter gaps after letters (down half way, up slowly: most are letter gaps);
         * word gaps count too, so a sender who spaces letters 5 dots is learnt even when such gaps were first taken
         * for word gaps */
        float g = md_clamp((float)(r->since - len), 2 * r->dot, 9 * r->dot);
        r->gap += (g < r->gap ? 0.5f : CW_GPR) * (g - r->gap); r->ngp = 1;
        r->lgap = 0;
    }
    r->since = 0;
    /* dot or dash: halfway between the two groups of the last marks (split at the middle of the shortest and the
     * longest), so a station much faster or slower than the speed in use is followed; marks of one length only (the
     * dots of an S, H, 5 ...): against 2 dots. Integer sums (Thumb-2 room in B-BIT 2's window). */
    r->mk[r->pmk] = (uint16_t)len; r->pmk = r->pmk == CW_NMK - 1 ? 0 : r->pmk + 1; if (r->nmk < CW_NMK) r->nmk++;
    float thr = 2.f * r->dot;
    if (r->nmk >= 6) {
        int lo = 65535, hi = 0, s1 = 0, s2 = 0, n1 = 0;
        for (int i = 0; i < r->nmk; i++) { int v = r->mk[i]; if (v < lo) lo = v; if (v > hi) hi = v; }
        for (int i = 0; i < r->nmk; i++) { int v = r->mk[i]; if (2 * v < lo + hi) { s1 += v; n1++; } else s2 += v; }
        int n2 = r->nmk - n1;
        if (n1 && n2 && 10 * s2 * n1 > 16 * s1 * n2) {   /* the dashes' mean > 1.6 x the dots'                  */
            float c1 = (float)s1 / (float)n1, c2 = (float)s2 / (float)n2;
            thr = 0.5f * (c1 + c2);
            if (md_fabs(c1 - r->sdot) > 0.25f * r->sdot) { r->sdot = c1; r->ldash = c2; }   /* far off: take them */
        }
    }
    int dash = m > thr;
    if (dash) r->ldash += 0.25f * (md_clamp(m, 2.f * r->dot, 6.f * r->dot) - r->ldash);
    else if (m > 0.5f * r->dot) r->sdot += 0.25f * (m - r->sdot);
    float d = 0.5f * (r->sdot + r->ldash / 3.f);
    r->dot = md_clamp(d, CW_FSD * 1.2f / 60.f, CW_FSD * 1.2f / 5.f);
    r->wpm = (int)(CW_FSD * 1.2f / r->dot + 0.5f);
    if (!r->ngp) r->gap = 4.f * r->dot;               /* no gap after a letter yet: 4 dots at the speed learnt  */
    cw__ld(r);
    if (r->nel < 8) { r->el = (r->el << 1) | dash; r->nel++; }
    else r->nel = 9;                                   /* too long: not a sign                                    */
}
static void cw__sample(struct cw_rx *r, float e, void (*put)(void *, int), void *ctx)
{
    /* levels: the mean envelope while the key is down (rises fast on a stronger signal) and while it is up */
    if (e > r->pk) r->pk += 0.1f * (e - r->pk);
    else if (r->key) r->pk += 0.01f * (e - r->pk);
    else if (++r->idle > CW_HANG || r->pk < CW_HANGR * r->nf) r->pk -= r->pk * (1.f / 2000.f);
    if (!r->key || e < r->nf) r->nf += (e < r->nf ? 0.05f : 0.01f) * (e - r->nf);
    if (r->nf < CW_FLOOR) r->nf = CW_FLOOR;
    if (r->pk < r->nf) r->pk = r->nf;
    float span = r->pk - r->nf;
    r->snr_ok = r->pk > CW_SNR * r->nf;
    /* key down above halfway (+ hysteresis), and never below CW_KEYN x the noise: noise alone seldom gets there,
     * also when the mark level has decayed in a pause between overs */
    float on = r->nf + 0.58f * span; if (on < CW_KEYN * r->nf) on = CW_KEYN * r->nf;
    int want = r->key ? e > r->nf + 0.42f * span : e > on;
    r->cnt++; r->since++;
    if (want != r->key) {
        if (++r->deb_n < r->deb) return;
        int len = r->cnt - r->deb_n;                    /* the run that just ended                                */
        if (r->key) cw__mark(r, len);
        r->key = want; r->cnt = r->deb_n; r->deb_n = 0; r->ch_done = r->sp_done = 0;
        return;
    }
    r->deb_n = 0;
    if (r->key) return;
    if (!r->ch_done && r->cnt > 2 * r->dot) { r->ch_done = 1; if (r->nel) cw__emit(r, put, ctx); else r->el = 1; }
    float wt = r->gap * 1.6f; if (wt < 5 * r->dot) wt = 5 * r->dot;
    if (!r->sp_done && r->cnt > wt) { r->sp_done = 1; if (r->need_sp) { r->need_sp = 0; put(ctx, ' '); } }
}
CW_COLD void cw__afc(struct cw_rx *r)
{
    if (!r->snr_ok) return;
#ifdef CW_ATRACE
    CW_ATRACE(r);
#endif
    int b = 0; for (int k = 1; k < CW_NB; k++) if (r->bp_[k] > r->bp_[b]) b = k;
    float srt[CW_NB]; for (int k = 0; k < CW_NB; k++) { float v = r->bp_[k]; int j = k; while (j > 0 && srt[j - 1] > v) { srt[j] = srt[j - 1]; j--; } srt[j] = v; }
    if (r->bp_[b] < 4.f * srt[CW_NB / 2]) return;      /* no clear tone                                           */
    /* only a tone within 3 filters (45 Hz) of where we listen is ours: a stronger tone further out is another
     * station (one 80 Hz away pulled the receiver over while ours paused, and it printed that station's text) */
    if (b < CW_NB / 2 - 3 || b > CW_NB / 2 + 3) return;
    float a = r->bp_[b - 1], c = r->bp_[b], d = r->bp_[b + 1];
    float den = a - 2 * c + d, off = den < 0 ? 0.5f * (a - d) / den : 0;
    float hz = (float)(b - CW_NB / 2 + off) * 15.f;
    if (hz > 2.f || hz < -2.f) {
        r->hz += 0.5f * hz; r->hz = md_clamp(r->hz, r->set_hz - r->range, r->set_hz + r->range);
        md_nco_set(&r->nco, r->hz, CW_FS);
        for (int k = 0; k < CW_NB; k++) r->bp_[k] *= 0.5f;
    }
}
static void cw_rx_feed(struct cw_rx *r, const int16_t *x, int n, void (*put)(void *, int), void *ctx)
{
    for (int i = 0; i < n; i++) {
        float v = x[i] * (1.f / 32768.f), a = md_fabs(v);
        {   /* impulse blanker: a lone sample far above the mean level is dropped; a run of them is a signal */
            int big = a > 8.f * r->rms && a > 0.02f;
            r->big = ((r->big << 1) | (uint32_t)big) & 0xffu;
            uint32_t b = r->big; int nb = 0; while (b) { nb += (int)(b & 1u); b >>= 1; }
            if (big && nb < 4) v = 0;
            r->rms += 0.002f * ((big && nb < 4 ? 4.f * r->rms : a) - r->rms);
        }
        md_nco_step(&r->nco);
        float zr, zi;
        if (!md_dec_feed(&r->dec, v * r->nco.c, -v * r->nco.s, &zr, &zi)) continue;
        int o = (r->zp - r->ld + CW_RB) % CW_RB;
        r->er += zr - r->zr[o]; r->ei += zi - r->zi[o];
        r->zr[r->zp] = zr; r->zi[r->zp] = zi;
        /* AFC bank: power of each 32 ms boxcar, averaged ~1 s, peak tracked */
        for (int k = 0; k < CW_NB; k++) {
            md_nco_step(&r->bo[k]);
            float ur = zr * r->bo[k].c + zi * r->bo[k].s, ui = zi * r->bo[k].c - zr * r->bo[k].s;
            int j = r->zp % CW_BANKL;
            r->bsr[k] += ur - r->br[k][j]; r->bsi[k] += ui - r->bi[k][j]; r->br[k][j] = ur; r->bi[k][j] = ui;
            float pw = r->bsr[k] * r->bsr[k] + r->bsi[k] * r->bsi[k];
            r->bp_[k] += (1.f / 500.f) * (pw - r->bp_[k]);
        }
        r->zp = (r->zp + 1) % CW_RB;
        if (++r->nfix >= 4096) { r->nfix = 0; r->ld = 0; cw__ld(r);
            for (int k = 0; k < CW_NB; k++) { r->bsr[k] = r->bsi[k] = 0; for (int j = 0; j < CW_BANKL; j++) { r->bsr[k] += r->br[k][j]; r->bsi[k] += r->bi[k][j]; } } }
        if (++r->afc_n >= 125) { r->afc_n = 0; cw__afc(r); }
        cw__sample(r, md_sqrt(r->er * r->er + r->ei * r->ei) / (float)r->ld, put, ctx);
    }
}
MD_UNUSED static void cw_rx_flush(struct cw_rx *r, void (*put)(void *, int), void *ctx) { if (!r->key && r->nel) cw__emit(r, put, ctx); }

/* ------------------------------------------------------------------------------------------------ transmit */
#define CW_TXQ 256
struct cw_tx {
    int dot, fin, done, sent, first, nsp;
    float hz, amp;
    char q[CW_TXQ]; int qh, qt;
    int code, nel;                                  /* sign being sent: elements left                            */
    int pend_off;                                   /* key-up samples owed                                       */
    int on, len, pos, ramp;                         /* audio: current run                                        */
    struct md_nco nco;
};
static void cw_tx_init(struct cw_tx *t, float hz, int wpm)
{
    char *p = (char *)t; for (unsigned i = 0; i < sizeof *t; i++) p[i] = 0;
    if (wpm < 5) wpm = 5;
    if (wpm > 60) wpm = 60;
    t->dot = 9600 / wpm; t->hz = hz; t->amp = 0.8f; t->first = 1; t->nco.c = 1; md_nco_set(&t->nco, hz, CW_FS);
    t->ramp = 32;
}
static int cw_tx_put(struct cw_tx *t, int c)
{
    int n = (t->qt + 1) % CW_TXQ; if (n == t->qh) return 0;
    t->q[t->qt] = (char)c; t->qt = n; return 1;
}
static void cw_tx_finish(struct cw_tx *t) { t->fin = 1; }
MD_UNUSED static int cw_tx_pending(const struct cw_tx *t) { return (t->qt - t->qh + CW_TXQ) % CW_TXQ; }
/* next key run: on = key down?, len = samples. 0 at the end (or while waiting for typing: on = 0, len = 0 -> 1) */
static int cw_tx_run(struct cw_tx *t, int *on, int *len)
{
    for (;;) {
        if (t->nel) {                                   /* an element of the current sign, then its element gap */
            if (t->pend_off) { *on = 0; *len = t->pend_off; t->pend_off = 0; return 1; }
            t->nel--;
            *on = 1; *len = ((t->code >> t->nel) & 1) ? 3 * t->dot : t->dot;
            t->pend_off = t->dot + (t->nel ? 0 : 2 * t->dot);    /* element gap; after the last element 3 dots  */
            return 1;
        }
        if (t->qh == t->qt) {
            if (t->done) return 0;
            if (!t->fin) { *on = 0; *len = 0; return 0; }
            t->done = 1;
            *on = 0; *len = t->pend_off + 1; t->pend_off = 0; return 1;
        }
        int c = (unsigned char)t->q[t->qh]; t->qh = (t->qh + 1) % CW_TXQ; t->sent++;
        if (c == ' ' || c == '\n' || c == '\r') { if (c != '\r') { t->pend_off += 4 * t->dot; t->nsp++; } continue; }
        int code = cw_code(c);
        if (!code) continue;
        if (!t->first) t->pend_off += 2 * t->dot * (1 + t->nsp);   /* letter gap 5, word gap 11 dots              */
        t->first = 0; t->nsp = 0;
        t->nel = 0; while ((code >> t->nel) > 1) t->nel++;
        t->code = code & ((1 << t->nel) - 1);
    }
}
static int cw_tx_audio(struct cw_tx *t, int16_t *out, int max)
{
    int n = 0;
    while (n < max) {
        if (t->pos >= t->len) {
            int on, len;
            if (!cw_tx_run(t, &on, &len)) {
                if (t->done) break;
                /* waiting for typing: send silence in small steps so the caller keeps control */
                on = 0; len = 80;
            }
            t->on = on; t->len = len; t->pos = 0;
        }
        md_nco_step(&t->nco);
        float g = 0;
        if (t->on) {
            int a = t->pos, b = t->len - 1 - t->pos, m = a < b ? a : b;
            g = m >= t->ramp ? 1.f : 0.5f - 0.5f * md_cos(MD_PI * (float)m / (float)t->ramp);
        }
        out[n++] = (int16_t)(t->nco.s * g * t->amp * 32767.f);
        t->pos++;
    }
    return n;
}
#endif
