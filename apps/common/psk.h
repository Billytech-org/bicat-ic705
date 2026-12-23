/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: P. Martinez G3PLX, "PSK31: A New Radio-Teletype Mode", RadCom Dec 1998 / Jan 1999 and QEX
 * Jul/Aug 1999 (31.25 Bd, phase reversal = 0, steady carrier = 1, cosine-shaped reversals, zeros preamble, carrier
 * postamble, Varicode with "00" gaps, QPSK: each phase shift taken from the run of the last five data bits, Viterbi
 * decoding with about 25 bits of delay); the ARRL "PSK31 Specification" (N5SK) section 4 table of the 32 five-bit
 * runs and their phase shifts (used here as is, PSK_RUN[] below). Receiver structure from textbook digital
 * communications (Proakis, Digital Communications, 4th ed.: 5.2 matched filter, 5.2.8 differential PSK detection,
 * 6.3 / 6.4 symbol timing and carrier frequency estimation by non-data-aided M-th power methods, 8.2 Viterbi).
 *
 * PSK31 / PSK63 / PSK125, BPSK and QPSK, receive and transmit, 8 kHz audio. Header-only, no libc / libm / malloc.
 *
 * Receive:  struct psk_rx R; psk_rx_init(&R, baud, qpsk, hz);  R.afc = 1; R.sql = 1;
 *           psk_rx_feed(&R, samples, n, put, ctx);   put(ctx, ch) for every decoded character ('\r', '\n' as sent)
 *           R.hz = the tracked frequency (AFC), R.dcd = 0..100 signal quality, R.open = squelch open
 *   chain: mix to 0 Hz -> decimate to 16 samples / symbol (triangle) -> matched filter (the cosine pulse, 2 symbols
 *   long) -> symbol timing from the energy centroid over the symbol period -> differential detection
 *   d = y[k] conj(y[k-1]) -> BPSK: bit = Re d > 0;  QPSK: 16-state Viterbi on the 4 phase-shift correlations.
 *   AFC: a 64-point spectrum of y^M (every 2 symbols, averaged) shows a line at M x the carrier error whatever the
 *   data; a line well above the floor within the AFC range moves the receiver there; once the squelch is open, the M-th power of the
 *   symbol differences d^M (M = 2 BPSK, 4 QPSK, non-data-aided) tracks it finely. DCD / squelch: phase-consistency cos(M arg d) averaged over the 24 symbols before AND the
 *   24 after each bit (the output waits 24 symbols for the look-ahead), so text starts and stops cleanly.
 * Transmit: struct psk_tx T; psk_tx_init(&T, baud, qpsk, hz); psk_tx_put(&T, ch) ...; psk_tx_finish(&T);
 *           n = psk_tx_audio(&T, buf, max) until 0.   psk_tx_bit(&T) = the bit stream alone (host tests).
 *   bits: 32 x 0 (preamble), per character its Varicode + "00" ('\n' goes as CR LF), idle 0s while waiting for
 *   typing, then 32 x 1 (BPSK postamble: carrier) or 32 x 0 (QPSK: flushes the coder), then one ramp-down symbol.
 */
#ifndef APP_PSK_H
#define APP_PSK_H
#include "mdsp.h"
#include "varicode.h"

#define PSK_FS 8000
/* ARRL PSK31 spec section 4: phase shift for the run of five bits (oldest bit = MSB), in quarter turns:
 * 0 = 0 deg, 1 = +90, 2 = 180, 3 = -90 */
static const uint8_t PSK_RUN[32] = {
    2, 1, 3, 0, 3, 0, 2, 1,   /* 00000 00001 00010 00011 00100 00101 00110 00111 */
    0, 3, 1, 2, 1, 2, 0, 3,   /* 01000 01001 01010 01011 01100 01101 01110 01111 */
    1, 2, 0, 3, 0, 3, 1, 2,   /* 10000 10001 10010 10011 10100 10101 10110 10111 */
    3, 0, 2, 1, 2, 1, 3, 0,   /* 11000 11001 11010 11011 11100 11101 11110 11111 */
};
static const float PSK_QC[4] = { 1, 0, -1, 0 }, PSK_QS[4] = { 0, 1, 0, -1 };

#define PSK_SPS_D  16                         /* samples per symbol after decimation                             */
#define PSK_MF     32                         /* matched filter taps (2 symbols)                                 */
#define PSK_H      24                         /* DCD half window (symbols) = output delay for BPSK               */
#define PSK_VD     24                         /* Viterbi decision depth (QPSK output delay)                      */
#define PSK_RING   64
#ifndef PSK_COLD
#define PSK_COLD static                       /* the AFC search (every 2 symbols): an app may build it Thumb-2   */
#endif
#ifndef PSK_LK_SNR
#define PSK_LK_SNR 6.f                        /* locked: a steady search line this strong ...                    */
#define PSK_LK_AG  6                          /* ... agreeing this many searches more moves the receiver        */
#endif
#ifndef PSK_BETA
#define PSK_BETA   0.5f                       /* BPSK reference memory                                           */
#endif

struct psk_rx {
    int qpsk, sps, d, open, dcd, afc, sql;
    float baud, fsd, hz, set_hz, range;
    struct md_nco nco; struct md_dec dec;
    float h[PSK_MF], h2[PSK_MF / 2], zr[2 * PSK_MF], zi[2 * PSK_MF]; int zp;
    float sbr[MD_FFTN], sbi[MD_FFTN], sp[MD_FFTN], tw[MD_FFTN], win[MD_FFTN]; int sn, sk;   /* AFC search spectrum */
    float soff, ssnr, spre; int sagree;                 /* the search's last answer: offset (Hz), in-band / floor; previous  */
    float en[PSK_SPS_D], eb[PSK_SPS_D], tc[PSK_SPS_D], ts[PSK_SPS_D]; int ph, since, sph;   /* timing (see feed)   */
    float pr, pi, rr, ri;                     /* previous symbol; BPSK decision reference                        */
    float fr, fi, fa;                         /* fine AFC                                                        */
    float amp;                                /* average |d| (Viterbi scaling)                                   */
    float q[PSK_RING]; uint8_t bit[PSK_RING]; uint32_t k;   /* per symbol: quality, hard bit (BPSK)               */
    float qv[PSK_RING], dvr[PSK_RING], dvi[PSK_RING];       /* QPSK: decision-aided quality, symbol differences  */
    float pm[16]; uint32_t path[16]; int vn;  /* Viterbi                                                         */
    uint32_t vreg; int vn0, vbad;             /* Varicode assembler                                              */
    float thr;
};

MD_UNUSED static void psk_rx_set_hz(struct psk_rx *r, float hz) { r->hz = r->set_hz = hz; md_nco_set(&r->nco, hz, PSK_FS); }
static void psk_rx_init(struct psk_rx *r, int baud, int qpsk, float hz)
{
    char *p = (char *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    r->qpsk = qpsk; r->baud = baud == 63 ? 62.5f : baud == 125 ? 125.f : 31.25f;
    r->sps = (int)(PSK_FS / r->baud + 0.5f); r->d = r->sps / PSK_SPS_D; r->fsd = r->baud * PSK_SPS_D;
    r->range = r->baud * 0.8f; r->afc = 1; r->sql = 1;
    md_dec_init(&r->dec, r->d);
    for (int i = 0; i < PSK_MF; i++) { float s = md_sin(MD_PI * (i + 0.5f) / PSK_MF); r->h[i] = s * s; }
    for (int i = 0; i < PSK_MF / 2; i++) { float s = md_sin(MD_PI * (i + 0.5f) / (PSK_MF / 2)); r->h2[i] = s * s; }
    for (int i = 0; i < PSK_SPS_D; i++) { r->tc[i] = md_cos(MD_2PI * i / PSK_SPS_D); r->ts[i] = md_sin(MD_2PI * i / PSK_SPS_D); }
    r->nco.c = 1; psk_rx_set_hz(r, hz);
    r->amp = 1e-6f; r->fa = 1e-12f;
    md_fft64_tw(r->tw);
    for (int i = 0; i < MD_FFTN; i++) { float s = md_sin(MD_PI * (i + 0.5f) / MD_FFTN); r->win[i] = s * s; }
    for (int i = 0; i < 16; i++) r->pm[i] = i ? -1e4f : 0;
}
static inline float psk__sql_thr(const struct psk_rx *r)
{   /* phase consistency needed to print: off / normal / tight */
    if (r->sql == 0) return -2.f;
    if (r->qpsk) return r->sql == 2 ? 0.82f : 0.75f;            /* decision-aided cos(phase error)                 */
    float f = r->baud > 100 ? 0.5f : r->baud > 50 ? 0.7f : 1.f; /* faster modes: more symbols per second to judge by */
    return (r->sql == 2 ? 0.4f : 0.25f) * f;                    /* cos(2 arg d)                                    */
}

static void psk__varicode(struct psk_rx *r, int b, void (*put)(void *, int), void *ctx)
{
    r->vreg = (r->vreg << 1) | (uint32_t)b;
    if (b) { r->vn0 = 0; if (r->vreg > 0x7ff) r->vbad = 1; return; }
    if (++r->vn0 == 2) {                                       /* "00": the character before it is complete      */
        uint32_t code = r->vreg >> 2;
        if (code && !r->vbad) { int c = vc_char(code); if (c > 0) put(ctx, c); }
        r->vreg = 0; r->vbad = 0;
    }
    else if (r->vn0 > 2) r->vreg = 0;
}
static void psk__vreset(struct psk_rx *r) { r->vreg = 0; r->vn0 = 0; r->vbad = 1; }

/* the bit for symbol j (delayed) goes out only while the signal is clean before and after it */
static void psk__out(struct psk_rx *r, uint32_t j, int b, const float *q, void (*put)(void *, int), void *ctx)
{
    float a = 0, c = 0;
    for (int i = 0; i < PSK_H; i++) { a += q[(j - (uint32_t)i) % PSK_RING]; c += q[(j + 1u + (uint32_t)i) % PSK_RING]; }
    a *= 1.f / PSK_H; c *= 1.f / PSK_H;
    float m = a < c ? a : c;
    r->dcd = (int)(md_clamp(a, 0, 1) * 100.f + 0.5f);
    int open = m > psk__sql_thr(r);
    if (open && !r->open) psk__vreset(r);                      /* never complete a character begun in noise      */
    r->open = open;
#ifdef PSK_BITTRACE
    PSK_BITTRACE(b, open);
#endif
    if (open) psk__varicode(r, b, put, ctx); else psk__vreset(r);
}

static void psk__viterbi(struct psk_rx *r, float dr, float di, void (*put)(void *, int), void *ctx)
{
    float g = 1.f / r->amp, nm[16]; uint32_t np[16]; float best = -1e30f; int bs = 0;
    dr *= g; di *= g;
    float cm[4] = { dr, di, -dr, -di };                        /* correlation with a shift of 0, 90, 180, 270     */
    for (int s = 0; s < 16; s++) {                             /* new state s = last four bits; its newest = s&1  */
        int r0 = s, r1 = s | 16;                               /* runs from the two predecessors (oldest bit 0/1) */
        float m0 = r->pm[r0 >> 1] + cm[PSK_RUN[r0]], m1 = r->pm[r1 >> 1] + cm[PSK_RUN[r1]];
        if (m0 >= m1) { nm[s] = m0; np[s] = (r->path[r0 >> 1] << 1) | (uint32_t)(s & 1); }
        else          { nm[s] = m1; np[s] = (r->path[r1 >> 1] << 1) | (uint32_t)(s & 1); }
        if (nm[s] > best) { best = nm[s]; bs = s; }
    }
    for (int s = 0; s < 16; s++) { r->pm[s] = nm[s] - best; r->path[s] = np[s]; }
    r->dvr[r->k % PSK_RING] = dr; r->dvi[r->k % PSK_RING] = di;
    if (++r->vn <= PSK_VD) return;
    /* decided bit j; its quality = how well the received shift matches the shift the decided bits make (a
     * decision-aided cos of the phase error: far steadier on weak signals than cos(4 arg d), low on noise) */
    uint32_t j = r->k - PSK_VD;
    r->bit[j % PSK_RING] = (uint8_t)((r->path[bs] >> PSK_VD) & 1u);
    int run = 0; for (int i = 4; i >= 0; i--) run = (run << 1) | r->bit[(j - (uint32_t)i) % PSK_RING];
    int ph = PSK_RUN[run]; float xr = r->dvr[j % PSK_RING], xi = r->dvi[j % PSK_RING];
    float m = md_sqrt(xr * xr + xi * xi);
    r->qv[j % PSK_RING] = m > 1e-30f ? (xr * PSK_QC[ph] + xi * PSK_QS[ph]) / m : 0;
#ifdef PSK_QVTRACE
    PSK_QVTRACE(j, r->qv[j % PSK_RING]);
#endif
    if (r->vn > PSK_VD + PSK_H + 4) psk__out(r, j - PSK_H, r->bit[(j - PSK_H) % PSK_RING], r->qv, put, ctx);
}


static float psk__past(const struct psk_rx *r)                /* mean quality of the last PSK_H symbols          */
{
    float a = 0; for (int i = 0; i < PSK_H; i++) a += r->q[(r->k - (uint32_t)i) % PSK_RING]; return a * (1.f / PSK_H);
}
/* AFC search: the M-th power of the matched-filter output (M = 2 BPSK, 4 QPSK) wipes the modulation off and leaves
 * a line at M x the frequency error, whatever the data; its spectrum over the last 64 samples (4 symbols), every 32 */
PSK_COLD void psk__search(struct psk_rx *r)
{
    float re[MD_FFTN], im[MD_FFTN], m = r->qpsk ? 4.f : 2.f;
    for (int i = 0; i < MD_FFTN; i++) { int j = (r->sn + i) % MD_FFTN; re[i] = r->sbr[j] * r->win[i]; im[i] = r->sbi[j] * r->win[i]; }
    md_fft64(re, im, r->tw);
    for (int i = 0; i < MD_FFTN; i++) {
        float p = re[i] * re[i] + im[i] * im[i];
        r->sp[i] = r->sk < 4 ? (r->sp[i] * (float)r->sk + p) / (float)(r->sk + 1) : r->sp[i] + 0.25f * (p - r->sp[i]);
    }
    if (r->sk < 1000) r->sk++;
    float bhz = r->fsd / MD_FFTN / m;                          /* Hz of carrier error per bin                       */
    int lo = (int)((r->set_hz - r->range - r->hz) / bhz - 0.5f), hi = (int)((r->set_hz + r->range - r->hz) / bhz + 0.5f);
    if (lo < -MD_FFTN / 2 + 1) lo = -MD_FFTN / 2 + 1;
    if (hi > MD_FFTN / 2 - 1) hi = MD_FFTN / 2 - 1;
    float best = 0; int bc = 0;
    for (int c = lo; c <= hi; c++) { float a = r->sp[(c + MD_FFTN) % MD_FFTN]; if (a > best) { best = a; bc = c; } }
    /* Phase reversals (the preamble, BPSK / QPSK idle) are two tones baud / 2 either side of the carrier, and their
     * M-th power has side lines one baud / M (4 bins) either side of the carrier's line. The receive filter is
     * centred on our frequency, so the side line nearer to us comes out as strong as the carrier's own line or
     * stronger (measured: QPSK31 8 Hz off, +0.8 dB; 10 Hz off, +2.7 dB), while on tune both side lines are ~9 dB
     * down, and the same either side. So a line 4 bins further out from us than the best one, within 4 dB of it,
     * is the carrier when the best line's other side line (4 bins the other way) is 10 dB under it: the pattern
     * of a carrier off tune, never of one on tune (whose side lines are alike). */
    {   int ab = bc;
        for (int s = -1; s <= 1; s += 2) {
            int a = bc + 4 * s, o = bc - 4 * s;
            if ((bc == 0 || (a - bc) * bc > 0) && a >= lo && a <= hi) {
                float v = r->sp[(a + MD_FFTN) % MD_FFTN], w = r->sp[(o + MD_FFTN) % MD_FFTN];
                if (v > 0.4f * best && w < 0.1f * v && (ab == bc || v > r->sp[(ab + MD_FFTN) % MD_FFTN])) ab = a;
            }
        }
        if (ab != bc) { bc = ab; best = r->sp[(bc + MD_FFTN) % MD_FFTN]; }
    }
    float off = (float)bc, a = r->sp[(bc - 1 + MD_FFTN) % MD_FFTN], c = r->sp[(bc + 1 + MD_FFTN) % MD_FFTN], den = a - 2 * best + c;
    if (den < 0) off += 0.5f * (a - c) / den;
    float flo = 0;                                             /* floor beside the line (a line is +-1 bin wide;  */
    for (int k = 2; k <= 7; k++) if (k < 3 || k > 5)           /* the reversal side lines 4 bins out left out)    */
        flo += r->sp[(bc + k + MD_FFTN) % MD_FFTN] + r->sp[(bc - k + MD_FFTN) % MD_FFTN];
    flo = flo * (1.f / 6.f) + 1e-30f;
    r->soff = off * bhz; r->ssnr = best / flo;
}
static void psk__move(struct psk_rx *r, float hz)
{
    r->hz = md_clamp(hz, r->set_hz - r->range, r->set_hz + r->range);
    md_nco_set(&r->nco, r->hz, PSK_FS);
}
/* The fine AFC (d^M, M = 2 BPSK / 4 QPSK) and the "locked" test (cos(M arg d)) cannot tell a carrier error from one a
 * whole baud / M away: a symbol turned by 360 / M degrees more looks like another data symbol. So the fine loop only
 * pulls in correctly within +-baud / 2M (QPSK31: 3.9 Hz) and beyond that settles on the false point baud / M off
 * (QPSK31: 7.81 Hz; found 2026-12-09, docs/rewrite/LESSONS.md). The search's line (the M-th power spectrum, wide and
 * unambiguous over the AFC range) decides which of those points is right. */
static inline float psk__amb(const struct psk_rx *r) { return r->baud / (r->qpsk ? 4.f : 2.f); }
static inline int psk__far(const struct psk_rx *r)            /* the search keeps seeing the carrier beyond the fine pull-in */
{
    float o = r->soff < 0 ? -r->soff : r->soff;
    return r->sk >= 4 && r->sagree >= 2 && r->ssnr > 6.f && o > 0.5f * psk__amb(r);
}
static void psk__afc(struct psk_rx *r)
{
    if (!r->afc) return;
    float m = r->qpsk ? 4.f : 2.f;
    int locked = psk__past(r) > 0.25f;
    if (psk__far(r)) return;                                   /* hold: the search moves the receiver (feed)      */
    if (locked || (r->sk >= 4 && r->ssnr > 30.f)) {            /* fine: M-th power of the symbol differences       */
        float dhz = md_atan2(r->fi, r->fr) / m * r->baud / MD_2PI;
        psk__move(r, r->hz + (locked ? 0.03f : 0.06f) * dhz);
    } else psk__move(r, r->hz + 0.01f * (r->set_hz - r->hz)); /* nothing there: back to where the operator tuned  */
}

static void psk__symbol(struct psk_rx *r, float yr, float yi, void (*put)(void *, int), void *ctx)
{
    float dr = yr * r->pr + yi * r->pi, di = yi * r->pr - yr * r->pi;     /* d = y conj(prev)                       */
    r->pr = yr; r->pi = yi;
    float m2 = dr * dr + di * di, mag = md_sqrt(m2);
    float er = dr * dr - di * di, ei = 2 * dr * di;                       /* d^2                                    */
    if (r->qpsk) { float t = er * er - ei * ei; ei = 2 * er * ei; er = t; }   /* d^4                                */
    float en = r->qpsk ? m2 * m2 : m2;
    float q = en > 1e-30f ? er / en : 0;                                  /* cos(M arg d)                           */
    r->k++;
    r->q[r->k % PSK_RING] = q;
    r->amp += 0.05f * (mag - r->amp);
    float w = en > 1e-30f ? mag / en : 0;                                 /* fine AFC: (d^M / |d|^M) |d|             */
    r->fr += 0.06f * (er * w - r->fr); r->fi += 0.06f * (ei * w - r->fi);
    psk__afc(r);
#ifdef PSK_TRACE
    PSK_TRACE(r, yr, yi, dr, di, q);
#endif
    if (r->qpsk) psk__viterbi(r, dr, di, put, ctx);
    else {
        /* decision against a smoothed reference (the last symbols, sign-corrected by their decisions): close to
         * coherent detection, about 1 dB better than the plain difference at these error rates */
        float cr = yr * r->rr + yi * r->ri;
        int same = cr > 0;
        r->bit[r->k % PSK_RING] = (uint8_t)same;
        float sg = same ? PSK_BETA : -PSK_BETA;
        r->rr = yr + sg * r->rr; r->ri = yi + sg * r->ri;
        if (r->k > PSK_H) psk__out(r, r->k - PSK_H, r->bit[(r->k - PSK_H) % PSK_RING], r->q, put, ctx);
    }
}

static void psk_rx_feed(struct psk_rx *r, const int16_t *x, int n, void (*put)(void *, int), void *ctx)
{
    for (int i = 0; i < n; i++) {
        md_nco_step(&r->nco);
        float v = x[i] * (1.f / 32768.f), zr, zi;
        if (!md_dec_feed(&r->dec, v * r->nco.c, -v * r->nco.s, &zr, &zi)) continue;
        r->zp = (r->zp + 1) % PSK_MF;
        r->zr[r->zp] = r->zr[r->zp + PSK_MF] = zr; r->zi[r->zp] = r->zi[r->zp + PSK_MF] = zi;
        float yr = 0, yi = 0; const float *a = r->zr + r->zp + 1, *b = r->zi + r->zp + 1;
        for (int t = 0; t < PSK_MF; t++) { yr += r->h[t] * a[t]; yi += r->h[t] * b[t]; }
        /* a filter half as long (Hann of one symbol) on the same centre: twice as wide, so the AFC search still sees
         * a signal well off tune, and nearly free of inter-symbol interference (4 % from each neighbour against
         * 17 % for the matched filter), which QPSK needs (a neighbour 90 degrees off turns the phase), for 1.2 dB */
        float ur = 0, ui = 0;
        {   const float *a2r = r->zr + r->zp + 1 + PSK_MF / 4, *a2i = r->zi + r->zp + 1 + PSK_MF / 4;
            for (int t = 0; t < PSK_MF / 2; t++) { ur += r->h2[t] * a2r[t]; ui += r->h2[t] * a2i[t]; } }
        /* AFC search: keep u^M (normalised to |u|), a spectrum every 2 symbols */
        {
            float pr = ur * ur - ui * ui, pi = 2 * ur * ui, a2 = ur * ur + ui * ui, g;
            if (r->qpsk) { float t = pr * pr - pi * pi; pi = 2 * pr * pi; pr = t; g = a2 > 1e-30f ? md_sqrt(a2) / (a2 * a2) : 0; }
            else g = a2 > 1e-30f ? md_sqrt(a2) / a2 : 0;
            r->sbr[r->sn] = pr * g; r->sbi[r->sn] = pi * g; r->sn = (r->sn + 1) % MD_FFTN;
        }
        if (r->afc && (r->sn & (MD_FFTN / 2 - 1)) == 0) {
            psk__search(r);
#ifdef PSK_STRACE
            PSK_STRACE(r);
#endif
            int locked = psk__past(r) > 0.25f;
            /* locked: a line beyond half the fine loop's blind spacing means a false lock (see psk__amb), so it may
             * move the receiver too: at once when strong, after 7 agreeing searches (14 symbols) when weaker */
            float amb2 = 0.5f * psk__amb(r), lim = locked ? (amb2 < r->baud * 0.35f ? amb2 : r->baud * 0.35f) : r->baud * 0.1f, d = r->soff - r->spre;
            if (d < r->baud * 0.04f && d > -r->baud * 0.04f) r->sagree++; else r->sagree = 0;   /* searches agreeing */
            r->spre = r->soff;
            int found = locked ? (r->ssnr > 40.f && r->sagree >= 3) || (r->ssnr > PSK_LK_SNR && r->sagree >= PSK_LK_AG)
                               : (r->ssnr > 30.f && r->sagree >= 1) || (r->ssnr > 4.f && r->sagree >= 4);   /* or weak, steady */
            if (r->sk >= 4 && found && (r->soff > lim || r->soff < -lim)) {
                psk__move(r, r->hz + r->soff);
                r->sk = 0; r->fr = r->fi = 0; r->spre = 1e9f; r->sagree = 0;
            }
        }
        /* symbol timing: the energy of each of the 16 sample phases over symbols that changed phase (a change dips
         * the matched-filter output between two symbol centres; a steady carrier says nothing), its centroid = the
         * symbol centre; the strobe moves at most one sample per symbol */
        r->ph = (r->ph + 1) % PSK_SPS_D; r->since++;
        r->eb[r->ph] = yr * yr + yi * yi;
        if ((r->ph == r->sph && r->since >= PSK_SPS_D / 2) || r->since >= PSK_SPS_D + PSK_SPS_D / 2) {
            r->since = 0;
            if (r->qpsk) { yr = ur * 1.6f; yi = ui * 1.6f; }      /* QPSK decides on the short filter                */
            float dr = yr * r->pr + yi * r->pi, di = yi * r->pr - yr * r->pi;
            int change = r->qpsk ? !(dr > 0 && md_fabs(di) < dr) : dr < 0;
            if (change) {
                float al = r->open ? 0.08f : 0.3f;
                for (int t = 0; t < PSK_SPS_D; t++) r->en[t] += al * (r->eb[t] - r->en[t]);
                float vc = 0, vs = 0;
                for (int t = 0; t < PSK_SPS_D; t++) { vc += r->en[t] * r->tc[t]; vs += r->en[t] * r->ts[t]; }
                float c = md_atan2(vs, vc) * (PSK_SPS_D / MD_2PI) - (float)r->sph;
                while (c > PSK_SPS_D / 2) c -= PSK_SPS_D;
                while (c <= -PSK_SPS_D / 2) c += PSK_SPS_D;
                if (c > 0.6f) r->sph = (r->sph + 1) % PSK_SPS_D; else if (c < -0.6f) r->sph = (r->sph + PSK_SPS_D - 1) % PSK_SPS_D;
            }
            psk__symbol(r, yr, yi, put, ctx);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ transmit */
#define PSK_TXQ 256
struct psk_tx {
    int qpsk, sps, state, cnt, fin, run, pos, done;
    float hz, amp;
    char q[PSK_TXQ]; int qh, qt;              /* characters waiting                                              */
    uint16_t code; int left, gap, cr;         /* the character being sent: bits left, then the "00" gap           */
    int sent;                                 /* characters taken from the queue so far                          */
    float ar, ai, br, bi;                     /* phasor of the previous and the current symbol                   */
    struct md_nco nco;
};
static void psk_tx_init(struct psk_tx *t, int baud, int qpsk, float hz)
{
    char *p = (char *)t; for (unsigned i = 0; i < sizeof *t; i++) p[i] = 0;
    float b = baud == 63 ? 62.5f : baud == 125 ? 125.f : 31.25f;
    t->qpsk = qpsk; t->sps = (int)(PSK_FS / b + 0.5f); t->hz = hz; t->amp = 0.8f;
    t->br = 1; t->bi = 0; t->nco.c = 1; md_nco_set(&t->nco, hz, PSK_FS);
}
static int psk_tx_put(struct psk_tx *t, int c)
{
    int n = (t->qt + 1) % PSK_TXQ; if (n == t->qh) return 0;
    t->q[t->qt] = (char)c; t->qt = n; return 1;
}
static void psk_tx_finish(struct psk_tx *t) { t->fin = 1; }
MD_UNUSED static int psk_tx_pending(const struct psk_tx *t) { return (t->qt - t->qh + PSK_TXQ) % PSK_TXQ; }
/* next bit of the stream, -1 at the end */
static int psk_tx_bit(struct psk_tx *t)
{
    for (;;) {
        if (t->state == 0) { if (t->cnt < 32) { t->cnt++; return 0; } t->state = 1; }
        if (t->state == 1) {
            if (t->left) { t->left--; return (t->code >> t->left) & 1; }
            if (t->gap) { t->gap--; return 0; }
            int c;
            if (t->cr) { t->cr = 0; c = '\n'; }
            else if (t->qh != t->qt) { c = (unsigned char)t->q[t->qh]; t->qh = (t->qh + 1) % PSK_TXQ; t->sent++;
                                       if (c == '\n') { t->cr = 1; c = '\r'; } }
            else if (t->fin) { t->state = 2; t->cnt = 0; continue; }
            else return 0;                                             /* idle: reversals while waiting      */
            t->code = vc_bits(c); t->left = vc_len(t->code); t->gap = 2;
            continue;
        }
        if (t->state == 2) { if (t->cnt < 32) { t->cnt++; return t->qpsk ? 0 : 1; } t->state = 3; }
        return -1;
    }
}
/* the QPSK symbol for a bit (host tests): phase shift in quarter turns */
static int psk_tx_qsym(struct psk_tx *t, int bit) { t->run = ((t->run << 1) | bit) & 31; return PSK_RUN[t->run]; }
/* audio: up to max samples; returns the number written, 0 when the transmission is over */
static int psk_tx_audio(struct psk_tx *t, int16_t *out, int max)
{
    int n = 0;
    while (n < max && !t->done) {
        if (t->pos == 0) {                                     /* next symbol: new phasor                       */
            int b = psk_tx_bit(t);
            t->ar = t->br; t->ai = t->bi;
            if (b < 0) { if (t->state == 3) { t->state = 4; t->br = t->bi = 0; } else { t->done = 1; break; } }
            else if (t->qpsk) { int s = psk_tx_qsym(t, b); t->br = t->ar * PSK_QC[s] - t->ai * PSK_QS[s]; t->bi = t->ar * PSK_QS[s] + t->ai * PSK_QC[s]; }
            else { t->br = b ? t->ar : -t->ar; t->bi = b ? t->ai : -t->ai; }
        }
        float w = 0.5f - 0.5f * md_cos(MD_PI * (float)t->pos / (float)t->sps);   /* cosine-shaped change        */
        float er = t->ar + w * (t->br - t->ar), ei = t->ai + w * (t->bi - t->ai);
        md_nco_step(&t->nco);
        float v = (er * t->nco.c - ei * t->nco.s) * t->amp * 32767.f;
        out[n++] = (int16_t)v;
        if (++t->pos >= t->sps) { t->pos = 0; if (t->state == 4) t->done = 1; }
    }
    return n;
}
#endif
