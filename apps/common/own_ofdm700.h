/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: codec2 README_ofdm.md "Specifications" (700D: 17 carriers, 18 ms symbol + 2 ms cyclic prefix,
 * one pilot row in 8 symbols, 160 ms frame, 10-bit unique word, (224,112) LDPC, +-60 Hz acquisition) and
 * README_freedv.md (700E: 21 carriers, (112,56) LDPC); D. Rowe's blog posts on 700D / 700E (pilot-assisted
 * coherent QPSK, 700E's 6 ms prefix and 80 ms frame); OFDM synchronisation: Schmidl & Cox, IEEE Trans. Commun.
 * 45(12), 1997 (known-symbol timing / frequency metric), van de Beek, Sandell & Borjesson, IEEE Trans. SP 45(7),
 * 1997; pilot-symbol-assisted modulation: Cavers, IEEE Trans. Veh. Tech. 40(4), 1991 (channel interpolation between
 * pilots); PSK31 varicode text (varicode.h).
 * Measured, not read (tests/golden/freedv700/structure, docs/rewrite/fdv700/SPEC_JOURNAL.md S2-S5, S12): DFT sizes,
 * carrier bins, pilot signs, edge pilots, amplitude, the packet layout (unique word, payload, text symbols), the
 * QPSK map, the symbol interleaver i -> (71 i) mod 112 / (53 i) mod 56, the text bit order, the test-frame payload.
 * Receiver: our own design (docs/rewrite/fdv700/JOURNAL.md): acquisition on a 2 kHz complex baseband by correlation
 * with two pilot rows one frame apart over a +-60 Hz grid, the frequency fixed by the pilot phase step and checked by
 * decoding; per-symbol DFT of the carrier bins at 8 kHz; per-carrier channel from the pilot rows (smoothed across
 * neighbouring carriers after removing the common phase slope), linear interpolation in time; soft QPSK bits;
 * frequency tracking from the pilot phase step, timing from the pilot phase slope across carriers; sync confirmed by
 * a satisfied LDPC code word and the unique word, held through fades.
 *
 * FreeDV 700D / 700E OFDM modem, transmit and receive. Header-only, freestanding: no libc, no malloc, float.
 *   TX: o7_tx_init(&t, &O7_700D, "N0CALL ");  n = o7_tx_frame(&t, payload, pcm)    payload: k bits MSB first
 *       (700D 14 bytes, 700E 7); pcm: 1280 / 640 samples; o7_tx_end(&t, pcm) -> the closing pilot row + filter tail
 *   RX: o7_rx_init(&r, &O7_700D);  o7_rx_feed(&r, pcm, n, cb, ctx)  -> cb(ctx, payload, flags) per received frame
 *       flags bit 0: LDPC checks not all satisfied; r.sync == 2, r.snr_db (3 kHz), r.foff, r.text[]
 */
#ifndef OWN_OFDM700_H
#define OWN_OFDM700_H
#include <stdint.h>
#include "own_c2dsp.h"
#include "own_ldpc_ra.h"
#include "varicode.h"

#define O7_FS     8000
#define O7_NSYM   160                    /* samples per symbol, cyclic prefix included (both modes)              */
#define O7_MMAX   144
#define O7_NPMAX  21                     /* pilot carriers                                                       */
#define O7_NSMAX  8                      /* symbols per frame                                                    */
#define O7_PKTMAX 119
#define O7_BPFN   101                    /* TX band-pass taps                                                    */

struct o7_mode {
    uint8_t id, M, Ncp, Ns, Nc, bin0, np, pbin0;   /* id 0 = 700D, 1 = 700E; data bins bin0.., pilot bins pbin0..  */
    uint8_t k, nuw, uwstep, ntxt, ilv, npkt;       /* payload bits, unique-word symbols every uwstep, text symbols */
    const int8_t *pil;                             /* pilot signs per pilot bin                                   */
    const struct ldpc_ra *code;
    float amp;                                     /* time-domain amplitude of a unit symbol per carrier           */
    float bpf_hw;                                  /* TX band-pass half width (Hz) around 1500 Hz                  */
    uint8_t smooth, nlose;                         /* channel estimate: carriers averaged (1 / 3); frames to lose  */
    const char *name;
};
static const int8_t o7_pil_700d[19] = { -1, -1, 1, 1, -1, -1, -1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 1, 1, 1 };
static const int8_t o7_pil_700e[21] = { -1, 1, 1, -1, -1, -1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, 1 };
static const struct o7_mode O7_700D = { 0, 144, 16, 8, 17, 19, 19, 18, 112, 5, 9, 2, 71, 119, o7_pil_700d, &LDPC_700D,
                                        245000.8919f / 144.0f, 700.0f, 3, 8, "700D" };
static const struct o7_mode O7_700E = { 1, 112, 48, 4, 21, 11, 21, 11, 56, 6, 10, 1, 53, 63, o7_pil_700e, &LDPC_700E,
                                        155000.7226f / 112.0f, 850.0f, 3, 16, "700E" };
/* the built-in test frame payload (measured; 700E sends the first 56 bits) */
static const uint8_t o7_testframe[14] = { 0xac, 0x57, 0x98, 0xe8, 0x9c, 0x81, 0x62, 0xae, 0xb6, 0x6b, 0xde, 0xa2, 0xea, 0x29 };

static inline int o7_bit(const uint8_t *b, int i) { return (b[i >> 3] >> (7 - (i & 7))) & 1; }
/* packet symbol s -> what it is: 0 payload, 1 unique word, 2 text; *ix = payload / text index */
static inline int o7_pkt(const struct o7_mode *m, int s, int *ix)
{
    if (s >= m->npkt - m->ntxt) { *ix = s - (m->npkt - m->ntxt); return 2; }
    if (s > 0 && s % m->uwstep == 0 && s / m->uwstep <= m->nuw) { *ix = s / m->uwstep - 1; return 1; }
    int u = s > 0 ? (s - 1) / m->uwstep : 0;                   /* unique-word symbols before s                    */
    if (u > m->nuw) u = m->nuw;
    *ix = s - u; return 0;
}
static inline int o7_frame_samples(const struct o7_mode *m) { return m->Ns * O7_NSYM; }

/* ================================================================== transmitter */
struct o7_tx {
    const struct o7_mode *m;
    float cs[O7_MMAX], sn[O7_MMAX];      /* e^{j 2 pi i / M}                                                    */
    const char *text; int tpos; uint16_t tcode; int tbits;
    const uint8_t *rtext; int rtlen, rtpos;   /* raw text-channel bits instead of varicode (reliable text)        */
    float h[O7_BPFN / 2 + 1], z[O7_BPFN]; int zp, bpf;
    float clip;                          /* 0 = off, else the clip level                                        */
    uint8_t cw[2 * LDPC_RA_KMAX], syms[O7_PKTMAX], txt[4];   /* the last frame (tests)                           */
};

static void o7_tx_init(struct o7_tx *t, const struct o7_mode *m, const char *text)
{
    uint8_t *p = (uint8_t *)t; for (unsigned i = 0; i < sizeof *t; i++) p[i] = 0;
    t->m = m; t->text = text; t->bpf = 1;
    for (int i = 0; i < m->M; i++) { t->cs[i] = oc_cos(OC_2PI * (float)i / (float)m->M); t->sn[i] = oc_sin(OC_2PI * (float)i / (float)m->M); }
    /* band-pass: Hamming-windowed low-pass of half width bpf_hw, shifted to 1500 Hz (symmetric, centre tap h[0]) */
    for (int n = 0; n <= O7_BPFN / 2; n++) {
        float x = OC_2PI * m->bpf_hw / O7_FS * (float)n;
        float lp = n ? oc_sin(x) / (OC_PI * (float)n) : 2.0f * m->bpf_hw / O7_FS;
        float w = 0.54f + 0.46f * oc_cos(OC_2PI * (float)n / (float)(O7_BPFN - 1));
        t->h[n] = 2.0f * lp * w * oc_cos(OC_2PI * 1500.0f / O7_FS * (float)n);
    }
}

static int o7__textbit(struct o7_tx *t)
{
    if (t->rtext && t->rtlen) { int b = t->rtext[t->rtpos] & 1; if (++t->rtpos >= t->rtlen) t->rtpos = 0; return b; }
    if (!t->text || !t->text[0]) return 0;
    if (t->tbits == 0) {
        int c = (unsigned char)t->text[t->tpos]; if (!c) { t->tpos = 0; c = (unsigned char)t->text[0]; }
        t->tpos++;
        t->tcode = vc_bits(c); t->tbits = vc_len(t->tcode) + 2;
    }
    t->tbits--;
    return t->tbits >= 2 ? (t->tcode >> (t->tbits - 2)) & 1 : 0;
}

/* symmetric FIR, delay O7_BPFN / 2: newest sample in, filtered sample out */
static float o7__bpf(struct o7_tx *t, float v)
{
    t->z[t->zp] = v;
    int c = t->zp - O7_BPFN / 2; if (c < 0) c += O7_BPFN;
    float a = t->h[0] * t->z[c]; int i1 = c, i2 = c;
    for (int k = 1; k <= O7_BPFN / 2; k++) {
        if (--i1 < 0) i1 = O7_BPFN - 1;
        if (++i2 >= O7_BPFN) i2 = 0;
        a += t->h[k] * (t->z[i1] + t->z[i2]);
    }
    if (++t->zp >= O7_BPFN) t->zp = 0;
    return a;
}
static inline int16_t o7__s16(float v) { return (int16_t)(v > 32767.f ? 32767 : v < -32767.f ? -32767 : (int)(v + (v >= 0 ? 0.5f : -0.5f))); }

static inline int o7_quad(int b0, int b1) { static const uint8_t q[4] = { 0, 1, 3, 2 }; return q[(b0 << 1) | b1]; }

/* one symbol row (pilot row: row = 0) -> 160 samples through the band-pass and clipper */
static void o7__txrow(struct o7_tx *t, const uint8_t *quads, int pilot, int16_t *out)
{
    const struct o7_mode *m = t->m;
    float x[O7_MMAX];
    for (int n = 0; n < m->M; n++) x[n] = 0;
    int nb = pilot ? m->np : m->Nc, b0 = pilot ? m->pbin0 : m->bin0;
    for (int c = 0; c < nb; c++) {
        int bin = b0 + c, ix = 0;
        float ar, ai;
        if (pilot) { ar = (float)m->pil[c]; ai = 0; }
        else { int q = quads[c]; ar = q == 0 ? 1.0f : q == 2 ? -1.0f : 0.0f; ai = q == 1 ? 1.0f : q == 3 ? -1.0f : 0.0f; }
        for (int n = 0; n < m->M; n++) { x[n] += ar * t->cs[ix] - ai * t->sn[ix]; ix += bin; if (ix >= m->M) ix -= m->M; }
    }
    for (int s = 0; s < O7_NSYM; s++) {
        int n = s < m->Ncp ? m->M - m->Ncp + s : s - m->Ncp;
        float v = x[n] * m->amp;
        if (t->clip > 0) { if (v > t->clip) v = t->clip; else if (v < -t->clip) v = -t->clip; v *= 16383.0f / t->clip; }
        if (t->bpf) v = o7__bpf(t, v);
        out[s] = o7__s16(v);
    }
}

/* LDPC, QPSK, interleaver, packet assembly: payload (k bits MSB first) + text bits -> packet quadrants */
static void o7_packet(const struct o7_mode *m, const uint8_t *payload, const uint8_t *txt, uint8_t *cw, uint8_t *syms)
{
    uint8_t d[LDPC_RA_KMAX];
    int k = m->k, n = k;                                       /* n = code word symbols = k                     */
    for (int i = 0; i < k; i++) d[i] = (uint8_t)o7_bit(payload, i);
    ldpc_ra_encode(m->code, d, cw);
    for (int s = 0; s < m->npkt; s++) {
        int ix, ty = o7_pkt(m, s, &ix);
        if (ty == 1) syms[s] = 0;
        else if (ty == 2) syms[s] = (uint8_t)o7_quad(txt[2 * ix], txt[2 * ix + 1]);
        else { int j = (m->ilv * ix) % n; syms[s] = (uint8_t)o7_quad(cw[2 * j], cw[2 * j + 1]); }
    }
}

/* one modem frame -> Ns * 160 samples */
static int o7_tx_frame(struct o7_tx *t, const uint8_t *payload, int16_t *out)
{
    const struct o7_mode *m = t->m;
    for (int i = 0; i < 2 * m->ntxt; i++) t->txt[i] = (uint8_t)o7__textbit(t);
    o7_packet(m, payload, t->txt, t->cw, t->syms);
    o7__txrow(t, 0, 1, out);
    for (int r = 1; r < m->Ns; r++) o7__txrow(t, t->syms + (r - 1) * m->Nc, 0, out + r * O7_NSYM);
    return m->Ns * O7_NSYM;
}
/* end of a transmission: the next frame's pilot row (the receiver needs it for the last frame) + filter tail */
static int o7_tx_end(struct o7_tx *t, int16_t *out)
{
    o7__txrow(t, 0, 1, out);
    int n = O7_NSYM;
    if (t->bpf) for (int s = 0; s < O7_BPFN / 2; s++) out[n++] = o7__s16(o7__bpf(t, 0));
    return n;
}

/* ================================================================== receiver */
#define O7_RB     4096                   /* raw input ring (int16)                                               */
#define O7_DB     768                    /* 2 kHz complex ring (acquisition)                                     */
#define O7_LPN    48                     /* decimation low-pass taps (o7_lp below)                               */
#define O7_NF     9                      /* acquisition frequency grid: -60 .. +60 Hz                            */
#define O7_FSTEP  15.0f
#define O7_TPL    40                     /* pilot template at 2 kHz (one symbol)                                 */
#ifndef O7_ACQ_THR
#define O7_ACQ_THR 6.0f                  /* acquisition: best two-pilot metric / mean metric                     */
#endif
#ifndef O7_LDPC_IT
#define O7_LDPC_IT 50                    /* LDPC iterations (cap; early stop)                                    */
#endif
#ifndef O7_LOSE_RULE
#define O7_LOSE_RULE 1                   /* sync-loss count (see o7__frame); 0 = the first rule                    */
#endif
#ifndef O7_SNR_CAL
#define O7_SNR_CAL (-1.8f)               /* SNR display: measured offset to the reference's estimate (journal B4) */
#endif
#ifndef O7_TEXT_LEN
#define O7_TEXT_LEN 48                   /* varicode text kept (last characters)                                 */
#endif
#ifndef O7_KNB
#define O7_KNB    0.9f                   /* acquisition: try a +-1 / Tf neighbour within this many 1 / Tf of the coarse estimate */
#endif
#ifndef O7_FG
#define O7_FG     0.3f                   /* frequency loop gain per frame                                        */
#endif
#ifndef O7_TG
#define O7_TG     0.3f                   /* timing average weight per frame                                      */
#endif

typedef void (*o7_packet_cb)(void *ctx, const uint8_t *payload, int flags);

/* acquisition decimation low-pass at 8 kHz (complex baseband, then every 4th sample): Kaiser-windowed sinc, 48 taps,
 * cut-off 985 Hz, beta 4, sum 1; designed by tools/c2own/design_o7_lp.py (--check compares this table). Measured
 * (tests/filters t_fdv): 700E outermost carrier 714.3 Hz +0.05 dB, 785.7 Hz -0.15 dB; alias band >= 1214 Hz -46.4 dB.
 * Replaced the 32-tap Hann sinc (cut-off 950 Hz: -1.95 dB at 785.7 Hz, alias -22.1 dB), 2026-12-24. */
static const float o7_lp[O7_LPN] = {
    -0.000745144906f, -0.00169400766f, -0.00185069302f, -0.000458199152f, 0.00227079447f, 0.00481665926f,
    0.00499575352f, 0.00145534682f, -0.00485969661f, -0.0104506053f, -0.0108748879f, -0.00368149672f,
    0.00903357845f, 0.0204210598f, 0.021932615f, 0.00857608765f, -0.0164365489f, -0.0407685563f,
    -0.0472688749f, -0.0221508704f, 0.0368594527f, 0.116915233f, 0.193567172f, 0.240395829f,
    0.240395829f, 0.193567172f, 0.116915233f, 0.0368594527f, -0.0221508704f, -0.0472688749f,
    -0.0407685563f, -0.0164365489f, 0.00857608765f, 0.021932615f, 0.0204210598f, 0.00903357845f,
    -0.00368149672f, -0.0108748879f, -0.0104506053f, -0.00485969661f, 0.00145534682f, 0.00499575352f,
    0.00481665926f, 0.00227079447f, -0.000458199152f, -0.00185069302f, -0.00169400766f, -0.000745144906f
};

struct o7_rx {
    const struct o7_mode *m;
    int16_t raw[O7_RB]; uint32_t nraw;   /* input ring; nraw = samples received                                  */
    /* acquisition front end: mix 1500 Hz down, low-pass, decimate by 4 */
    float xr[O7_LPN], xi[O7_LPN]; int xp;
    float dr[O7_DB], di[O7_DB]; uint32_t nd, next_search;
    float tr[O7_NF][O7_TPL], ti[O7_NF][O7_TPL];   /* conj(pilot template) x e^{-j 2 pi f t} per grid frequency   */
    float met[2 * 320];
    float ec[O7_MMAX], es[O7_MMAX];      /* cos / sin (2 pi i / M)                                              */
    /* tracking */
    int sync, bad, back;                 /* sync 0 searching / 2 locked; bad frames in a row; DFT window back-off */
    uint32_t t0;                         /* raw index of the frame's first sample (pilot row, prefix included)   */
    float foff, ph0;                     /* Hz; mixing phase at t0                                               */
    float tsr, tsi;                      /* timing: average pilot phase step across carriers                    */
    float Yr[O7_NSMAX + 1][O7_NPMAX], Yi[O7_NSMAX + 1][O7_NPMAX];   /* DFT of the rows: pilot, data.., next pilot */
    float Hr[2][O7_NPMAX], Hi[2][O7_NPMAX];
    float llr[2 * LDPC_RA_KMAX]; uint8_t cw[2 * LDPC_RA_KMAX]; struct ldpc_ra_dec ld;
    float tsoft[4];                      /* the text bits of the last frame, soft                               */
    /* status */
    float snr_db, sig, noi; int uw_err, ldpc_bad, iters, frames, packets, sync_lost;
    uint16_t tcode; int tz; char text[O7_TEXT_LEN]; int tn;
    void (*text_cb)(void *ctx, const float *soft, int n);   /* raw text-channel bits (reliable text)            */
};

static void o7__mkdft(struct o7_rx *r)
{
    const struct o7_mode *m = r->m;
    for (int i = 0; i < m->M; i++) { r->ec[i] = oc_cos(OC_2PI * (float)i / (float)m->M); r->es[i] = oc_sin(OC_2PI * (float)i / (float)m->M); }
}

static void o7_rx_init(struct o7_rx *r, const struct o7_mode *m)
{
    uint8_t *p = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    r->m = m; o7__mkdft(r);
    r->back = m->Ncp / 4;
    /* pilot row template at 2 kHz, mixed down by 1500 Hz: T(n) = sum_k p_k e^{j 2 pi (k / M)(4 n - Ncp)} e^{-j 2 pi 1500 4n / 8000} */
    for (int n = 0; n < O7_TPL; n++) {
        float ar = 0, ai = 0;
        for (int c = 0; c < m->np; c++) {
            int bin = m->pbin0 + c, ix = ((bin * (4 * n - m->Ncp)) % m->M + m->M) % m->M;
            ar += (float)m->pil[c] * r->ec[ix]; ai += (float)m->pil[c] * r->es[ix];
        }
        float a = -OC_2PI * 1500.0f * 4.0f * (float)n / O7_FS, c = oc_cos(a), sn = oc_sin(a);
        float tr_ = ar * c - ai * sn, ti_ = ar * sn + ai * c;
        for (int f = 0; f < O7_NF; f++) {
            float fh = -60.0f + O7_FSTEP * (float)f, b = OC_2PI * fh * 4.0f * (float)n / O7_FS, cb = oc_cos(b), sb = oc_sin(b);
            float ur = tr_ * cb - ti_ * sb, ui = tr_ * sb + ti_ * cb;    /* template with the offset applied        */
            r->tr[f][n] = ur; r->ti[f][n] = -ui;                          /* conjugate                               */
        }
    }
    r->snr_db = -10;
    r->next_search = 2 * (o7_frame_samples(m) / 4) + O7_TPL;
}

/* DFT of the pilot bins of one symbol window starting at raw index ws, mixed by e^{j (ph - 2 pi f n / Fs)} */
static void o7__dft(struct o7_rx *r, uint32_t ws, float ph, float *Yr, float *Yi)
{
    const struct o7_mode *m = r->m;
    float yr[O7_MMAX], yi[O7_MMAX];
    float cr = oc_cos(ph), ci = oc_sin(ph), w = -OC_2PI * r->foff / O7_FS, dr = oc_cos(w), di = oc_sin(w);
    for (int n = 0; n < m->M; n++) {
        float x = (float)r->raw[(ws + (uint32_t)n) & (O7_RB - 1)];
        yr[n] = x * cr; yi[n] = x * ci;
        float t = cr * dr - ci * di; ci = cr * di + ci * dr; cr = t;
        if ((n & 31) == 31) { float g = 1.5f - 0.5f * (cr * cr + ci * ci); cr *= g; ci *= g; }
    }
    for (int c = 0; c < m->np; c++) {
        int bin = m->pbin0 + c, ix = 0; float ar = 0, ai = 0;
        for (int n = 0; n < m->M; n++) {                       /* e^{-j 2 pi bin n / M}                          */
            ar += yr[n] * r->ec[ix] + yi[n] * r->es[ix];
            ai += yi[n] * r->ec[ix] - yr[n] * r->es[ix];
            ix += bin; if (ix >= m->M) ix -= m->M;
        }
        Yr[c] = ar; Yi[c] = ai;
    }
}

static void o7__text(struct o7_rx *r, int bit)
{
    if (bit) { r->tcode = (uint16_t)(r->tcode << 1 | 1); r->tz = 0; if (r->tcode > 0x3FF) r->tcode = 0x3FF; return; }
    if (++r->tz == 2 && r->tcode) {
        int ch = vc_char((uint32_t)(r->tcode >> 1));
        r->tcode = 0;
        if (ch >= 32 && ch < 127) {
            if (r->tn >= (int)sizeof r->text - 1) { for (int i = 0; i < r->tn - 1; i++) r->text[i] = r->text[i + 1]; r->tn--; }
            r->text[r->tn++] = (char)ch; r->text[r->tn] = 0;
        }
        return;
    }
    r->tcode = (uint16_t)(r->tcode << 1);
}

/* demodulate the frame at t0 with frequency foff and phase ph0: fills llr[], cw[] (LDPC), uw_err; returns the
 * number of unsatisfied checks. fine = 1 also estimates the residual frequency and timing for tracking. */
static int o7__demod(struct o7_rx *r, float *fres, float *tdel)
{
    const struct o7_mode *m = r->m;
    int Ns = m->Ns, np = m->np;
    for (int s = 0; s <= Ns; s++) {
        uint32_t ws = r->t0 + (uint32_t)(s * O7_NSYM + m->Ncp - r->back);
        float ph = r->ph0 - OC_2PI * r->foff * (float)(s * O7_NSYM + m->Ncp - r->back) / O7_FS;
        o7__dft(r, ws, ph, r->Yr[s], r->Yi[s]);
    }
    /* pilots -> raw channel samples h = Y p */
    float hr[2][O7_NPMAX], hi[2][O7_NPMAX];
    for (int q = 0; q < 2; q++) for (int c = 0; c < np; c++) { float p = (float)m->pil[c]; hr[q][c] = r->Yr[q ? Ns : 0][c] * p; hi[q][c] = r->Yi[q ? Ns : 0][c] * p; }
    /* phase step across carriers (timing) and between the rows (frequency) */
    float sr = 0, si = 0, fr = 0, fi = 0;
    for (int q = 0; q < 2; q++) for (int c = 0; c + 1 < np; c++) { sr += hr[q][c + 1] * hr[q][c] + hi[q][c + 1] * hi[q][c]; si += hi[q][c + 1] * hr[q][c] - hr[q][c + 1] * hi[q][c]; }
    for (int c = 0; c < np; c++) { fr += hr[1][c] * hr[0][c] + hi[1][c] * hi[0][c]; fi += hi[1][c] * hr[0][c] - hr[1][c] * hi[0][c]; }
    float th = oc_atan2(si, sr), ur = oc_cos(th), ui = oc_sin(th);
    if (fres) *fres = oc_atan2(fi, fr) / OC_2PI * (float)O7_FS / (float)(Ns * O7_NSYM);
    if (tdel) *tdel = -th * (float)m->M / OC_2PI;
    /* smoothed channel per pilot carrier: neighbours turned by the common slope */
    for (int q = 0; q < 2; q++) for (int c = 0; c < np; c++) {
        float ar = hr[q][c], ai = hi[q][c]; int n = 1;
        if (m->smooth >= 3) {
            if (c > 0) { ar += hr[q][c - 1] * ur - hi[q][c - 1] * ui; ai += hi[q][c - 1] * ur + hr[q][c - 1] * ui; n++; }
            if (c + 1 < np) { ar += hr[q][c + 1] * ur + hi[q][c + 1] * ui; ai += hi[q][c + 1] * ur - hr[q][c + 1] * ui; n++; }
        }
        r->Hr[q][c] = ar / (float)n; r->Hi[q][c] = ai / (float)n;
    }
    /* data cells: z = Y conj(H), H interpolated in time; soft bits; unique word; text */
    int off = m->bin0 - m->pbin0, n = m->k;
    float es = 0, en = 0;
    r->uw_err = 0;
    for (int s = 0; s < m->npkt; s++) {
        int row = 1 + s / m->Nc, c = s % m->Nc + off;
        float a = (float)row / (float)Ns;
        float h_r = (1 - a) * r->Hr[0][c] + a * r->Hr[1][c], h_i = (1 - a) * r->Hi[0][c] + a * r->Hi[1][c];
        float zr = r->Yr[row][c] * h_r + r->Yi[row][c] * h_i, zi = r->Yi[row][c] * h_r - r->Yr[row][c] * h_i;
        float yr = (zr + zi) * 0.70710678f, yi = (zi - zr) * 0.70710678f;   /* z e^{-j pi/4}                        */
        float b0 = yr, b1 = -yi;                                  /* LLR (> 0: bit 0) up to a common scale       */
        float ar = zr < 0 ? -zr : zr, ai = zi < 0 ? -zi : zi;     /* SNR: distance to the nearest axis point     */
        float hh = h_r * h_r + h_i * h_i;
        if (hh > 0) { float big = ar > ai ? ar : ai, sml = ar > ai ? ai : ar; es += big * big / hh; en += sml * sml / hh; }
        int ix, ty = o7_pkt(m, s, &ix);
        if (ty == 1) { if (!(zr > ai)) r->uw_err++; }       /* quadrant 0: zr > |zi|                    */
        else if (ty == 2) { r->tsoft[2 * ix] = b0; r->tsoft[2 * ix + 1] = b1; }
        else { int j = (m->ilv * ix) % n; r->llr[2 * j] = b0; r->llr[2 * j + 1] = b1; }
    }
    if (en > 0) { r->sig = es; r->noi = en; }
#if LDPC_RA_SP
    {   /* LLR scale: soft values as a Gaussian pair +-mu, variance v: LLR = 2 mu x / v */
        float a = 0, b2 = 0; int nn = 2 * m->k;
        for (int i = 0; i < nn; i++) { float x = r->llr[i]; a += x < 0 ? -x : x; b2 += x * x; }
        float mu = a / (float)nn, v = b2 / (float)nn - mu * mu; if (v < 1e-3f * mu * mu) v = 1e-3f * mu * mu;
        float g = v > 0 ? 2.0f * mu / v : 1.0f;
        for (int i = 0; i < nn; i++) r->llr[i] *= g;
    }
#endif
    r->ldpc_bad = ldpc_ra_decode(m->code, &r->ld, r->llr, O7_LDPC_IT, r->cw);
    r->iters = r->ld.iters;
    return r->ldpc_bad;
}

static void o7__lose(struct o7_rx *r)
{
    r->sync = 0; r->sync_lost++; r->bad = 0;
    uint32_t nf4 = (uint32_t)o7_frame_samples(r->m) / 4;
    r->next_search = r->nd + nf4;
}

/* a frame decoded while locked (or at lock): put out the payload and the text, track frequency and timing */
static void o7__deliver(struct o7_rx *r, float fres, float tdel, o7_packet_cb cb, void *ctx)
{
    const struct o7_mode *m = r->m;
    uint8_t pl[LDPC_RA_KMAX / 8];
    for (int i = 0; i < m->k / 8; i++) pl[i] = 0;
    for (int i = 0; i < m->k; i++) pl[i >> 3] |= (uint8_t)(r->cw[i] << (7 - (i & 7)));
    for (int i = 0; i < 2 * m->ntxt; i++) o7__text(r, r->tsoft[i] < 0);
    if (r->text_cb) r->text_cb(ctx, r->tsoft, 2 * m->ntxt);
    r->packets++;
    if (cb) cb(ctx, pl, r->ldpc_bad ? 1 : 0);
    /* SNR: QPSK cells' spread across the decision axis (Es/N0 on the DFT) -> 3 kHz */
    if (r->noi > 0) {
        float esn0 = (r->sig - r->noi) / r->noi; if (esn0 < 0.01f) esn0 = 0.01f;
        float k3 = (float)O7_NSYM / (float)m->M * (float)m->Nc * ((float)O7_FS / O7_NSYM) / 3000.0f;
        float snr = 10.0f * oc_log10(esn0 * k3) + O7_SNR_CAL;
        r->snr_db = r->frames < 2 ? snr : 0.8f * r->snr_db + 0.2f * snr;
    }
    r->frames++;
    /* tracking */
    r->foff += O7_FG * fres;
    float a = O7_TG;
    r->tsr = (1 - a) * r->tsr + a * tdel;
    int adj = 0;
    float err = r->tsr - (float)r->back;                       /* > 0: the symbols arrive later than we look       */
    if (err > 1.0f) adj = 1; else if (err < -1.0f) adj = -1;
    uint32_t step = (uint32_t)(o7_frame_samples(m) + adj);
    r->ph0 -= OC_2PI * r->foff * (float)step / O7_FS;
    while (r->ph0 > OC_PI) r->ph0 -= OC_2PI;
    while (r->ph0 < -OC_PI) r->ph0 += OC_2PI;
    r->t0 += step;
    r->tsr -= (float)adj;
}

/* acquisition search over the newest two frames of the 2 kHz signal */
static void o7__search(struct o7_rx *r, o7_packet_cb cb, void *ctx)
{
    const struct o7_mode *m = r->m;
    int nf4 = o7_frame_samples(m) / 4;
    uint32_t base = r->nd - (uint32_t)(2 * nf4 + O7_TPL);          /* tau = base .. base + nf4 - 1                */
    float best = 0, sum = 0; int bt = 0, bf = 0;
    for (int f = 0; f < O7_NF; f++) {
        for (int t = 0; t < 2 * nf4; t++) {
            float ar = 0, ai = 0;
            for (int n = 0; n < O7_TPL; n++) {
                uint32_t i = (base + (uint32_t)(t + n)) % O7_DB;
                ar += r->dr[i] * r->tr[f][n] - r->di[i] * r->ti[f][n];
                ai += r->dr[i] * r->ti[f][n] + r->di[i] * r->tr[f][n];
            }
            r->met[t] = ar * ar + ai * ai;
        }
        for (int t = 0; t < nf4; t++) {
            float v = r->met[t] + r->met[t + nf4]; sum += v;
            if (v > best) { best = v; bt = t; bf = f; }
        }
    }
    float mean = sum / (float)(nf4 * O7_NF);
    if (mean <= 0 || best < O7_ACQ_THR * mean) return;
    /* candidate: the two pilots' correlations at the best grid point and its neighbours (parabolic frequency) */
    float c1r = 0, c1i = 0, c2r = 0, c2i = 0, mv[3];
    for (int d = -1; d <= 1; d++) {
        int f = bf + d; if (f < 0 || f >= O7_NF) { mv[d + 1] = 0; continue; }
        float a1r = 0, a1i = 0, a2r = 0, a2i = 0;
        for (int n = 0; n < O7_TPL; n++) {
            uint32_t i = (base + (uint32_t)(bt + n)) % O7_DB, j = (base + (uint32_t)(bt + nf4 + n)) % O7_DB;
            a1r += r->dr[i] * r->tr[f][n] - r->di[i] * r->ti[f][n]; a1i += r->dr[i] * r->ti[f][n] + r->di[i] * r->tr[f][n];
            a2r += r->dr[j] * r->tr[f][n] - r->di[j] * r->ti[f][n]; a2i += r->dr[j] * r->ti[f][n] + r->di[j] * r->tr[f][n];
        }
        mv[d + 1] = a1r * a1r + a1i * a1i + a2r * a2r + a2i * a2i;
        if (d == 0) { c1r = a1r; c1i = a1i; c2r = a2r; c2i = a2i; }
    }
    float fc = -60.0f + O7_FSTEP * (float)bf, den = mv[0] - 2 * mv[1] + mv[2];
    if (mv[0] > 0 && mv[2] > 0 && den < 0) fc += O7_FSTEP * 0.5f * (mv[0] - mv[2]) / den;
    float Tf = (float)o7_frame_samples(m) / O7_FS;
    float fr_ = oc_atan2(c2i * c1r - c2r * c1i, c2r * c1r + c2i * c1i) / (OC_2PI * Tf);   /* modulo 1 / Tf          */
    float fbase = fr_;                                         /* the pilots repeat: the step is f Tf itself     */
    float kf = (fc - fbase) * Tf; int k0 = (int)(kf + (kf >= 0 ? 0.5f : -0.5f));
    /* raw time of the frame start: decimated sample d = filter output after raw sample 4 d + 3, centred (O7_LPN - 1) / 2 earlier */
    uint32_t t0 = 4u * (base + (uint32_t)bt) + 3u - (uint32_t)((O7_LPN - 1) / 2);
    /* try the frequency hypotheses around the estimate: a satisfied code word and the unique word decide. A neighbour
     * (+-1 / Tf) only when the coarse estimate lies within O7_KNB / Tf of it: near threshold the short 700E code can
     * converge to a wrong codeword on a far alias and pass the UW (700E snr_m02, run_fdv700.py acq) */
    static const int8_t ks[3] = { 0, -1, 1 };
    for (int h = 0; h < 3; h++) {
        float dk = kf - (float)(k0 + ks[h]);
        if (ks[h] && (dk < 0 ? -dk : dk) > O7_KNB) continue;
        r->t0 = t0; r->ph0 = 0; r->foff = fbase + (float)(k0 + ks[h]) / Tf;
        float fres, tdel;
        if (o7__demod(r, &fres, &tdel) == 0 && r->uw_err <= m->nuw / 3) {
            /* timing: move the window to the measured delay before the first delivery */
            int adj = (int)(tdel - (float)r->back + (tdel >= (float)r->back ? 0.5f : -0.5f));
            if (adj > 8) adj = 8;
            if (adj < -8) adj = -8;
            if (adj) { r->t0 += (uint32_t)adj; if (o7__demod(r, &fres, &tdel)) { r->t0 -= (uint32_t)adj; o7__demod(r, &fres, &tdel); } }
            r->sync = 2; r->bad = 0; r->tsr = tdel; r->frames = 0;
            o7__deliver(r, fres, tdel, cb, ctx);
            return;
        }
    }
}

static void o7__frame(struct o7_rx *r, o7_packet_cb cb, void *ctx)
{
    float fres, tdel;
    int bad = o7__demod(r, &fres, &tdel), uwbad = r->uw_err > r->m->nuw / 3;
#if O7_LOSE_RULE
    /* a frame counts against sync when its UW is wrong and either the LDPC failed or the UW is wrong in more than
     * half its symbols (the short 700E code converges to a wrong codeword now and then: that alone must not keep a
     * slipped frame timing alive, e.g. after a TX audio gap); only a fully good frame clears the count */
    if (uwbad && (bad || r->uw_err > r->m->nuw / 2)) {
        if (++r->bad >= r->m->nlose) { o7__lose(r); return; }
        fres = 0;                                              /* do not track on a bad frame                    */
        tdel = r->tsr;
    } else if (!bad && !uwbad) r->bad = 0;
#else
    if (bad && uwbad) {
        if (++r->bad >= r->m->nlose) { o7__lose(r); return; }
        fres = 0;                                              /* do not track on a bad frame                    */
        tdel = r->tsr;
    } else r->bad = 0;
#endif
    o7__deliver(r, fres, tdel, cb, ctx);
}

static void o7_rx_feed(struct o7_rx *r, const int16_t *pcm, int n, o7_packet_cb cb, void *ctx)
{
    const struct o7_mode *m = r->m;
    int nf = o7_frame_samples(m), nf4 = nf / 4;
    for (int i = 0; i < n; i++) {
        uint32_t t = r->nraw;
        r->raw[t & (O7_RB - 1)] = pcm[i];
        r->nraw++;
        /* 2 kHz complex baseband for acquisition: e^{-j 2 pi 1500 t / 8000} = e^{-j 3 pi t / 8} */
        static const float c16[16] = { 1, 0.92387953f, 0.70710678f, 0.38268343f, 0, -0.38268343f, -0.70710678f, -0.92387953f,
                                       -1, -0.92387953f, -0.70710678f, -0.38268343f, 0, 0.38268343f, 0.70710678f, 0.92387953f };
        int ph = (int)((t * 3u) & 15u);
        float x = (float)pcm[i];
        r->xr[r->xp] = x * c16[ph]; r->xi[r->xp] = -x * c16[(ph + 12) & 15];   /* sin = cos(x - pi/2)              */
        if (++r->xp >= O7_LPN) r->xp = 0;
        if ((t & 3u) == 3u) {
            float ar = 0, ai = 0; int p = r->xp;
            for (int k = 0; k < O7_LPN; k++) { ar += o7_lp[k] * r->xr[p]; ai += o7_lp[k] * r->xi[p]; if (++p >= O7_LPN) p = 0; }
            r->dr[r->nd % O7_DB] = ar; r->di[r->nd % O7_DB] = ai; r->nd++;
            if (!r->sync && r->nd >= r->next_search) { o7__search(r, cb, ctx); r->next_search = r->nd + (uint32_t)nf4; }
        }
        if (r->sync == 2 && r->nraw >= r->t0 + (uint32_t)(nf + O7_NSYM + 16)) o7__frame(r, cb, ctx);
    }
}
#endif
