/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: FreeDV Specification (freedv.org/freedv-specification, K0PFX / VK5DGR): DQPSK carriers 75 Hz
 * apart at 50 baud, a DBPSK pilot of about twice the carrier power, root-raised-cosine filtering with 50 % excess
 * bandwidth split between TX and RX, varicode text MSB first with two zeros between characters (s. 2, 5, 6);
 * codec2 README_freedv.md mode table (FreeDV 1600 = Codec 2 1300 + Golay (23,12), 25 bit/s text); README_fdmdv.md.
 * Measured from the golden TX data (tests/golden/freedv/tx, docs/rewrite/codec2/JOURNAL.md step M1): 16 carriers at
 * 1500 + 75 m Hz (m = -8..-1, 1..8) and the pilot at 1500 Hz; the Gray dibit map; the bit order on the carriers;
 * the text bit in codec bit 2; the Golay word over bits 0-7 and 11-14 with its parity in bits 52-62; the pilot's
 * 0 / 180 degree pattern. Receiver: our own design (matched filter bank, envelope timing, pilot-line acquisition,
 * pilot-difference frequency tracking), textbook differential detection (Proakis, Digital Communications, 5.2.8).
 *
 * FreeDV 1600 modem, transmit and receive. Header-only, freestanding: no libc, no malloc, float.
 *
 *   TX: fdv_tx_init(&t, "N0CALL ");  fdv_tx_frame(&t, codec7, pcm320);     one 40 ms frame -> 320 samples at 8 kHz
 *       codec7 = 52 Codec 2 1300 bits, MSB first in 7 bytes (bit 2 is replaced on air by the text bit)
 *   RX: fdv_rx_init(&r);  fdv_rx_feed(&r, pcm, n, cb, ctx)  -> cb(ctx, codec7, flags) per received frame
 *       r.sync, r.snr_db (3 kHz), r.foff, r.text[] (last characters), r.golay_fixed, r.sync_lost
 */
#ifndef OWN_FDV1600_H
#define OWN_FDV1600_H
#include <stdint.h>
#include "own_c2dsp.h"
#include "vox_fec.h"
#include "varicode.h"

#define FDV_FS     8000
#define FDV_NC     16                    /* data carriers                                                        */
#define FDV_NP     17                    /* + pilot (index 16)                                                   */
#define FDV_M      160                   /* samples per symbol at 8 kHz                                          */
#define FDV_TXSPAN 6                     /* TX pulse: 6 symbols                                                  */
#define FDV_TXT    (FDV_M * FDV_TXSPAN)
#define FDV_D      4                     /* RX decimation 8 -> 2 kHz                                             */
#define FDV_MD     40                    /* samples per symbol at 2 kHz                                          */
#define FDV_RXT    160                   /* RX matched filter taps at 2 kHz (4 symbols)                          */
#ifndef FDV_MSDD
#define FDV_MSDD   1                     /* four-symbol differential detection (0: two-symbol)                   */
#endif
#ifndef FDV_TA
#define FDV_TA     0.08f                 /* timing average weight per symbol                                     */
#endif
#ifndef FDV_FG
#define FDV_FG     0.05f                 /* frequency loop gain per symbol                                       */
#endif
#ifndef FDV_PA
#define FDV_PA     0.05f                 /* pilot coherence average weight per symbol                            */
#endif
#ifndef FDV_MSDD_SNR
#define FDV_MSDD_SNR 3.0f                /* below this SNR estimate (3 kHz) plain differential detection is better */
#endif
#ifndef FDV_ROTW
#define FDV_ROTW   1.0f
#endif
#ifndef FDV_SNRK
#define FDV_SNRK   0.333f                /* matched-filter Es/N0 -> SNR in 3 kHz: 20 x 50 / 3000                  */
#endif
#ifndef FDV_PGONE
#define FDV_PGONE  0.06f                 /* pilot power below this share of its average: no signal              */
#endif
#define FDV_LPT    64                    /* decimation low-pass taps at 8 kHz                                    */

static inline int fdv_carrier_m(int c) { return c >= FDV_NC ? 0 : c < 8 ? c - 8 : c - 7; }

/* root raised cosine, alpha = 0.5, t in symbols (never exactly 0 or +-0.5 here: even tap counts) */
static float fdv__rrc(float t)
{
    const float a = 0.5f;
    if (oc_fabs(t) < 1e-6f) return 1.0f - a + 4.0f * a / OC_PI;
    float x = 4.0f * a * t, d = OC_PI * t * (1.0f - x * x);
    if (oc_fabs(d) < 1e-6f) return 0.0f;
    return (oc_sin(OC_PI * t * (1.0f - a)) + x * oc_cos(OC_PI * t * (1.0f + a))) / d;
}

/* ================================================================== transmitter */
struct fdv_tx {
    float g[FDV_TXT / 2];                /* pulse, one half (symmetric)                                         */
    float cs[320], sn[320];              /* carrier table: e^{j 2 pi k / 320}; carrier c steps (60 + 3 m) per sample */
    float sr[FDV_NP][FDV_TXSPAN], si[FDV_NP][FDV_TXSPAN];   /* last symbols per carrier (newest at [0])         */
    uint8_t q[FDV_NP];                   /* absolute phase quadrant per carrier                                 */
    uint32_t n;                          /* sample counter mod 320                                              */
    const char *text; int tpos; uint16_t tcode; int tbits;   /* varicode text: code being sent, bits left       */
    float scale;
    uint8_t phases[34];                  /* quadrants after the last frame's two symbols (test interface)       */
};

static void fdv_tx_init(struct fdv_tx *t, const char *text)
{
    for (int k = 0; k < FDV_TXT / 2; k++) t->g[k] = fdv__rrc(((float)k + 0.5f) / (float)FDV_M);
    for (int k = 0; k < 320; k++) { t->cs[k] = oc_cos(OC_2PI * (float)k / 320.0f); t->sn[k] = oc_sin(OC_2PI * (float)k / 320.0f); }
    for (int c = 0; c < FDV_NP; c++) {
        t->q[c] = 0;
        for (int j = 0; j < FDV_TXSPAN; j++) { t->sr[c][j] = 0; t->si[c][j] = 0; }
    }
    t->n = 0; t->text = text; t->tpos = 0; t->tcode = 0; t->tbits = 0;
    t->scale = 1020.0f;                  /* about the reference transmitter's level: rms ~ 4.4k, peak < 26k     */
}

/* next text bit: varicode code MSB first, then two zeros; the text repeats */
static int fdv__textbit(struct fdv_tx *t)
{
    if (!t->text || !t->text[0]) return 0;
    if (t->tbits == 0) {
        int c = (unsigned char)t->text[t->tpos]; if (!c) { t->tpos = 0; c = (unsigned char)t->text[0]; }
        t->tpos++;
        t->tcode = vc_bits(c); t->tbits = vc_len(t->tcode) + 2;
    }
    t->tbits--;
    return t->tbits >= 2 ? (t->tcode >> (t->tbits - 2)) & 1 : 0;
}

/* the 64 bits of one frame: codec bits with the text bit in bit 2, Golay parity in 52..62, bit 63 = 0 */
static void fdv_frame_bits(const uint8_t *codec7, int textbit, uint8_t *b64)
{
    for (int i = 0; i < 52; i++) b64[i] = (uint8_t)((codec7[i >> 3] >> (7 - (i & 7))) & 1);
    b64[2] = (uint8_t)(textbit & 1);
    uint32_t d = 0;
    for (int i = 0; i < 8; i++) d = d << 1 | b64[i];
    for (int i = 11; i < 15; i++) d = d << 1 | b64[i];
    uint32_t p = vfec_g23_par(d);
    for (int i = 0; i < 11; i++) b64[52 + i] = (uint8_t)((p >> (10 - i)) & 1);
    b64[63] = 0;
}

static const uint8_t fdv__gray[4] = { 0, 1, 3, 2 };     /* dibit (b1 b0) -> quarter turns: 00 0, 01 1, 11 2, 10 3 */

static void fdv__txsym(struct fdv_tx *t, const uint8_t *b32, int pilot_flip, int16_t *out)
{
    for (int c = 0; c < FDV_NP; c++) {
        int dq = c < FDV_NC ? fdv__gray[b32[2 * c] << 1 | b32[2 * c + 1]] : (pilot_flip ? 2 : 0);
        t->q[c] = (uint8_t)((t->q[c] + dq) & 3);
        for (int j = FDV_TXSPAN - 1; j > 0; j--) { t->sr[c][j] = t->sr[c][j - 1]; t->si[c][j] = t->si[c][j - 1]; }
        float a = c < FDV_NC ? 1.0f : 2.0f;
        static const float qr[4] = { 1, 0, -1, 0 }, qi[4] = { 0, 1, 0, -1 };
        t->sr[c][0] = a * qr[t->q[c]]; t->si[c][0] = a * qi[t->q[c]];
    }
    /* output: the symbol entered last is centred FDV_TXSPAN/2 symbols later (delay 3 symbols) */
    for (int k = 0; k < FDV_M; k++) {
        float acc = 0;
        for (int c = 0; c < FDV_NP; c++) {
            float yr = 0, yi = 0;
            for (int j = 0; j < FDV_TXSPAN; j++) {
                int tap = j * FDV_M + k;                       /* position in the full pulse (0 .. TXT-1)      */
                float g = tap < FDV_TXT / 2 ? t->g[FDV_TXT / 2 - 1 - tap] : t->g[tap - FDV_TXT / 2];
                yr += g * t->sr[c][j]; yi += g * t->si[c][j];
            }
            int ix = (int)((t->n * (uint32_t)(60 + 3 * fdv_carrier_m(c) + 320)) % 320u);
            acc += yr * t->cs[ix] - yi * t->sn[ix];
        }
        float v = acc * t->scale;
        out[k] = (int16_t)(v > 32767.f ? 32767 : v < -32767.f ? -32767 : (int)(v + (v >= 0 ? 0.5f : -0.5f)));
        t->n = (t->n + 1u) % 320u;
    }
}

/* one 40 ms frame: two modem symbols (the pilot turns 180 degrees on the second) -> 320 samples */
static void fdv_tx_frame(struct fdv_tx *t, const uint8_t *codec7, int16_t *out)
{
    uint8_t b[64];
    fdv_frame_bits(codec7, fdv__textbit(t), b);
    fdv__txsym(t, b, 0, out);
    for (int c = 0; c < FDV_NP; c++) t->phases[c] = t->q[c];
    fdv__txsym(t, b + 32, 1, out + FDV_M);
    for (int c = 0; c < FDV_NP; c++) t->phases[FDV_NP + c] = t->q[c];
}

/* ================================================================== receiver */
#define FDV_ACQN   512                   /* acquisition FFT at 2 kHz: 256 ms, 3.9 Hz bins                        */
typedef void (*fdv_frame_cb)(void *ctx, const uint8_t *codec7, int flags);   /* flags bit 0: Golay corrected   */

struct fdv_rx {
    /* front end: mixer at 1500 + foff, low-pass, decimate by 4 */
    struct md_nco nco; float foff;
    float lp[FDV_LPT / 2];
    float xr[FDV_LPT], xi[FDV_LPT]; int xp, dc;
    /* 2 kHz history, doubled so a window never wraps */
    float hr[2 * FDV_RXT], hi[2 * FDV_RXT]; int hp; uint32_t n2;
    float h[FDV_RXT / 2];                /* matched filter, one half                                            */
    float ecs[80], esn[80];              /* e^{-j 2 pi k / 80}: carrier m at 75 m Hz = 3 m / 80 cycles per sample */
    /* acquisition */
    float ar[FDV_ACQN], ai[FDV_ACQN], pw[FDV_ACQN]; int an, ablk;
    /* symbol timing: the strobe sample within the symbol period, energy at 4 points */
    int sync, cnt, strobe_at;            /* cnt: 2 kHz samples since the last strobe                            */
    float er[4], tr, ti;                 /* envelope Rs component                                               */
    float yr[FDV_NP], yi[FDV_NP], pr[FDV_NP], pi_[FDV_NP];   /* this symbol and the previous one                 */
    float cr, ci;                        /* pilot coherence: leaky sum of (p_k p_{k-1}*)^2                      */
    float cabs, q;                       /* leaky sum of |.|, quality q = |c| / cabs                            */
    float par[2]; int nsym;              /* frame parity evidence                                               */
    uint8_t b[64]; int half;             /* bits of the frame being received                                    */
    int bad;                             /* symbols with poor pilot quality (sync loss counter)                 */
    float sig, noi, snr_db, ppow, pfirst;
    float yh[4][FDV_NC][2];              /* y_k .. y_{k-3} per carrier                                          */
    float pp2;                           /* pilot power of the previous symbol                                  */
    /* text */
    uint16_t tcode; int tz; char text[48]; int tn;
    int golay_fixed, sync_lost, frames;
};

static void fdv_rx_init(struct fdv_rx *r)
{
    uint8_t *p = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    /* decimation low-pass: 64-tap windowed sinc, cut-off 950 Hz, Blackman; measured (tests/filters t_fdv): signal edge 637.5 Hz -0.01 dB, -1 dB at 807 Hz, 840 Hz -1.66 dB, 1160 Hz -30.3 dB */
    float s = 0;
    for (int k = 0; k < FDV_LPT / 2; k++) {
        float t = (float)k + 0.5f, x = OC_2PI * 950.0f / FDV_FS * t;
        float w = 0.42f + 0.5f * oc_cos(OC_PI * t / (FDV_LPT / 2)) + 0.08f * oc_cos(OC_2PI * t / (FDV_LPT / 2));
        r->lp[k] = oc_sin(x) / (OC_PI * t) * w; s += 2 * r->lp[k];
    }
    for (int k = 0; k < FDV_LPT / 2; k++) r->lp[k] /= s;
    for (int k = 0; k < FDV_RXT / 2; k++) r->h[k] = fdv__rrc(((float)k + 0.5f) / (float)FDV_MD) / (float)FDV_MD;
    for (int k = 0; k < 80; k++) { r->ecs[k] = oc_cos(OC_2PI * (float)k / 80.0f); r->esn[k] = -oc_sin(OC_2PI * (float)k / 80.0f); }
    r->nco.c = 1; md_nco_set(&r->nco, 1500.0f, FDV_FS);
    r->snr_db = -10;
}

/* matched filter output of carrier c at the newest 2 kHz sample */
static void fdv__mf(struct fdv_rx *r, int c, float *orr, float *oi)
{
    int m = fdv_carrier_m(c), base = r->hp;                   /* window: hr[base .. base + RXT - 1], oldest first */
    uint32_t n0 = r->n2 - (FDV_RXT - 1);                      /* time index of the oldest sample                 */
    int step = (3 * m + 240) % 80, ix = (int)((n0 % 80u) * (uint32_t)step % 80u);
    float ar = 0, ai = 0;
    for (int k = 0; k < FDV_RXT; k++) {
        float g = k < FDV_RXT / 2 ? r->h[FDV_RXT / 2 - 1 - k] : r->h[k - FDV_RXT / 2];
        float zr = r->hr[base + k], zi = r->hi[base + k], er = r->ecs[ix], ei = r->esn[ix];
        ar += g * (zr * er - zi * ei); ai += g * (zr * ei + zi * er);
        ix += step; if (ix >= 80) ix -= 80;
    }
    *orr = ar; *oi = ai;
}

static void fdv__text(struct fdv_rx *r, int bit)
{
    if (bit) { r->tcode = (uint16_t)(r->tcode << 1 | 1); r->tz = 0; if (r->tcode > 0x3FF) r->tcode = 0x3FF; return; }
    if (++r->tz == 2 && r->tcode) {                            /* "00" ends a character                           */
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

/* acquisition: the pilot is a pair of lines at +-12.5 Hz (its 0, 0, 180, 180 degree pattern); find the pair */
static int fdv__acquire(struct fdv_rx *r)
{
    float best = 0, bf = 0, tot = 0;
    for (int k = 0; k < FDV_ACQN; k++) tot += r->pw[k];
    if (tot <= 0) return 0;
    const float bin = 2000.0f / FDV_ACQN;
    for (float f = -100.0f; f <= 100.0f; f += 0.5f) {
        float v = 0;
        for (int s = -1; s <= 1; s += 2) {
            float x = (f + 12.5f * (float)s) / bin; if (x < 0) x += FDV_ACQN;
            int i = (int)x; float fr = x - (float)i;
            v += r->pw[i % FDV_ACQN] * (1 - fr) + r->pw[(i + 1) % FDV_ACQN] * fr;
        }
        if (v > best) { best = v; bf = f; }
    }
    /* the pair must stand out: > 6 % of all power in 512 bins (noise: ~0.4 %) */
    if (best < 0.06f * tot) return 0;
    r->foff = bf;
    return 1;
}

static void fdv__symbol(struct fdv_rx *r, fdv_frame_cb cb, void *ctx);

/* one 2 kHz sample (already mixed and decimated) */
static void fdv__sample(struct fdv_rx *r, float zr, float zi, fdv_frame_cb cb, void *ctx)
{
    r->hr[r->hp] = zr; r->hi[r->hp] = zi; r->hr[r->hp + FDV_RXT] = zr; r->hi[r->hp + FDV_RXT] = zi;
    r->hp = (r->hp + 1) % FDV_RXT; r->n2++;
    if (!r->sync) {                                            /* hunting: collect a block for the FFT            */
        r->ar[r->an] = zr; r->ai[r->an] = zi;
        if (++r->an < FDV_ACQN) return;
        float re[FDV_ACQN], im[FDV_ACQN];
        for (int k = 0; k < FDV_ACQN; k++) {
            float w = 0.5f - 0.5f * oc_cos(OC_2PI * (float)k / FDV_ACQN);
            re[k] = r->ar[k] * w; im[k] = r->ai[k] * w;
        }
        oc_fft(re, im, FDV_ACQN, 0);
        for (int k = 0; k < FDV_ACQN; k++) r->pw[k] = 0.5f * r->pw[k] + re[k] * re[k] + im[k] * im[k];
        for (int k = 0; k < FDV_ACQN / 2; k++) { r->ar[k] = r->ar[k + FDV_ACQN / 2]; r->ai[k] = r->ai[k + FDV_ACQN / 2]; }
        r->an = FDV_ACQN / 2;
        if (++r->ablk >= 3 && fdv__acquire(r)) {               /* try a lock: timing and pilot check follow       */
            md_nco_set(&r->nco, 1500.0f + r->foff, FDV_FS);
            r->sync = 1; r->cnt = 0; r->strobe_at = FDV_MD; r->nsym = 0; r->bad = 0;
            r->cr = r->ci = r->cabs = r->q = 0; r->tr = r->ti = 0; r->par[0] = r->par[1] = 0; r->half = 0;
            for (int k = 0; k < FDV_ACQN; k++) r->pw[k] = 0;
            r->ablk = 0; r->an = 0;
        }
        return;
    }
    /* synced (or trying): envelope at 4 points per symbol, symbols at the strobe */
    r->cnt++;
    int ph = r->cnt;                                           /* 10, 20, 30 samples after the last strobe        */
    if (ph == 10 || ph == 20 || ph == 30) {
        float e = 0, yr, yi;
        for (int c = 0; c < FDV_NP; c++) { fdv__mf(r, c, &yr, &yi); e += (c == FDV_NC ? 0.25f : 1.0f) * (yr * yr + yi * yi); }
        r->er[ph / 10] = e;
    }
    if (r->cnt == r->strobe_at) {
        float e = 0;
        for (int c = 0; c < FDV_NP; c++) {
            r->pr[c] = r->yr[c]; r->pi_[c] = r->yi[c];
            fdv__mf(r, c, &r->yr[c], &r->yi[c]);
            e += (c == FDV_NC ? 0.25f : 1.0f) * (r->yr[c] * r->yr[c] + r->yi[c] * r->yi[c]);
        }
        r->er[0] = e;
        fdv__symbol(r, cb, ctx);
        /* timing: Rs component of the envelope over the last period; peak offset d (samples, + = later) */
        float sr = r->er[0] - r->er[2], si = r->er[3] - r->er[1];   /* sum e_g e^{-j 2 pi g / 4} with g = 0..3 */
        float a = r->nsym < 8 ? 0.3f : FDV_TA;
        r->tr = (1 - a) * r->tr + a * sr; r->ti = (1 - a) * r->ti + a * si;
        float d = -oc_atan2(r->ti, r->tr) / OC_2PI * (float)FDV_MD;
        /* the energy points belong to the previous period: they were taken 10..30 after its strobe */
        r->cnt = 0;
        int adj = 0;
        if (r->nsym < 6) adj = (int)(d + (d >= 0 ? 0.5f : -0.5f));      /* pull in quickly at the start           */
        else if (d > 0.6f) adj = 1; else if (d < -0.6f) adj = -1;
        r->strobe_at = FDV_MD + adj;
        if (adj) {                                             /* the average now refers to the moved strobe      */
            float w = OC_2PI * (float)adj / (float)FDV_MD, c = oc_cos(w), sn = oc_sin(w), t = r->tr;
            r->tr = t * c - r->ti * sn; r->ti = t * sn + r->ti * c;
        }
    }
}

static void fdv__symbol(struct fdv_rx *r, fdv_frame_cb cb, void *ctx)
{
    r->nsym++;
    /* pilot: p_k p_{k-1}* carries 0 or 180 degrees plus the residual offset; squared it carries 2x the offset */
    float pr = r->yr[FDV_NC], pi = r->yi[FDV_NC], qr = r->pr[FDV_NC], qi = r->pi_[FDV_NC];
    float dr = pr * qr + pi * qi, di = pi * qr - pr * qi;      /* p_k conj(p_{k-1})                               */
    float c2r = dr * dr - di * di, c2i = 2 * dr * di, mag = dr * dr + di * di;
    const float a = r->nsym < 40 ? 0.1f : FDV_PA;
    r->cr = (1 - a) * r->cr + a * c2r; r->ci = (1 - a) * r->ci + a * c2i; r->cabs = (1 - a) * r->cabs + a * mag;
    r->q = r->cabs > 0 ? oc_sqrt(r->cr * r->cr + r->ci * r->ci) / r->cabs : 0;
    float rot = 0.5f * oc_atan2(r->ci, r->cr);                 /* residual phase per symbol                       */
    if (r->nsym > 4) { r->foff += (r->nsym < 40 ? 0.25f : FDV_FG) * rot / OC_2PI * 50.0f * (r->q > 0.3f ? 1.0f : 0.0f); md_nco_set(&r->nco, 1500.0f + r->foff, FDV_FS); }
    float ur = oc_cos(rot), ui = -oc_sin(rot);
    float pre = dr * ur - di * ui;                             /* pilot difference with the offset removed        */
    r->par[r->nsym & 1] = 0.85f * r->par[r->nsym & 1] + 0.15f * (pre < 0 ? 1.0f : -1.0f) * (mag > 0 ? 1.0f : 0.0f);
    for (int c = 0; c < FDV_NC; c++) {                         /* symbol history for the detector                 */
        for (int i = 3; i > 0; i--) { r->yh[i][c][0] = r->yh[i - 1][c][0]; r->yh[i][c][1] = r->yh[i - 1][c][1]; }
        r->yh[0][c][0] = r->yr[c]; r->yh[0][c][1] = r->yi[c];
    }
    if (r->nsym < 12) return;                                  /* settle                                          */
    /* sync check */
    if (r->sync == 1) {
        if (r->q > 0.55f && r->par[r->nsym & 1] - r->par[(r->nsym + 1) & 1] > 0.8f) { r->sync = 2; r->half = 0; }
        else if (r->nsym > 40) { r->sync = 0; r->an = 0; r->ablk = 0; r->foff = 0; md_nco_set(&r->nco, 1500.0f, FDV_FS); }
        if (r->sync != 2) return;
    }
    if (r->q < 0.2f) { if (++r->bad > 50) { r->sync = 0; r->sync_lost++; r->an = 0; r->ablk = 0; r->foff = 0; md_nco_set(&r->nco, 1500.0f, FDV_FS); return; } }
    else if (r->bad > 0) r->bad--;
    /* decisions on every symbol. FDV_MSDD = 1: multiple-symbol differential detection over four symbols (Divsalar &
     * Simon, IEEE Trans. Commun. 38(3), 1990): the three quarter turns e1 (k-3 -> k-2), e2 (k-2 -> k-1), e3 (k-1 -> k)
     * that maximise |sum of the four symbols turned back onto y_k|^2 (offset turns removed); e2, the middle one, is
     * the decision, so symbol k-1 is decided one symbol late. FDV_MSDD = 0: plain differential detection of y_k. */
    float s = 0, nz = 0; uint8_t dib[FDV_NC];
    for (int c = 0; c < FDV_NC; c++) {
        /* T[i][j] = y_i conj(y_j) e^{-j (j - i) rot}, i < j: newer index first (0 = y_k) */
        float T[4][4][2];
        for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) {
            float xr = r->yh[i][c][0] * r->yh[j][c][0] + r->yh[i][c][1] * r->yh[j][c][1];
            float xi = r->yh[i][c][1] * r->yh[j][c][0] - r->yh[i][c][0] * r->yh[j][c][1];
            float a = (float)(j - i) * rot * FDV_ROTW, cr = oc_cos(a), sn = oc_sin(a);
            T[i][j][0] = xr * cr + xi * sn; T[i][j][1] = xi * cr - xr * sn;
        }
#define FDV__RE(t, q) (((q) & 3) == 0 ? (t)[0] : ((q) & 3) == 1 ? (t)[1] : ((q) & 3) == 2 ? -(t)[0] : -(t)[1])
        static const uint8_t inv[4] = { 0, 1, 3, 2 };          /* quarter turns -> dibit                          */
        float best = -1e30f; int qd = 0;
        if (FDV_MSDD && r->snr_db > FDV_MSDD_SNR) {
            for (int e1 = 0; e1 < 4; e1++) for (int e2 = 0; e2 < 4; e2++) for (int e3 = 0; e3 < 4; e3++) {
                float m = FDV__RE(T[0][1], e3) + FDV__RE(T[0][2], e3 + e2) + FDV__RE(T[0][3], e3 + e2 + e1)
                        + FDV__RE(T[1][2], e2) + FDV__RE(T[1][3], e2 + e1) + FDV__RE(T[2][3], e1);
                if (m > best) { best = m; qd = e2; }
            }
        } else
            for (int e = 0; e < 4; e++) { float m = FDV__RE(T[FDV_MSDD ? 1 : 0][FDV_MSDD ? 2 : 1], e); if (m > best) { best = m; qd = e; } }
        /* SNR: the spread of the decided pair */
        int i0 = FDV_MSDD ? 1 : 0;
        float m2 = r->yh[i0][c][0] * r->yh[i0][c][0] + r->yh[i0][c][1] * r->yh[i0][c][1];
        float p2_ = r->yh[i0 + 1][c][0] * r->yh[i0 + 1][c][0] + r->yh[i0 + 1][c][1] * r->yh[i0 + 1][c][1];
        nz += 0.5f * (m2 + p2_) - FDV__RE(T[i0][i0 + 1], qd);
        s += m2;
        dib[c] = inv[qd];
    }
    r->sig = 0.95f * r->sig + 0.05f * s; r->noi = 0.95f * r->noi + 0.05f * nz;
    if (r->noi > 0) r->snr_db = 10.0f * oc_log10(r->sig / r->noi * FDV_SNRK + 1e-9f);
    float p2 = pr * pr + pi * pi;
    r->ppow = 0.97f * r->ppow + 0.03f * p2;
    /* which symbol is this: the 180 degree pilot turn marks the second symbol of a frame */
    int second = r->par[r->nsym & 1] > r->par[(r->nsym + 1) & 1];
    if (FDV_MSDD) { float t = p2; p2 = r->pp2; r->pp2 = t; second = !second; }   /* decided: symbol k-1          */
    if (!second && r->half == 1) r->half = 0;                  /* frame slip: restart                             */
    if (second && r->half == 0) return;                        /* a second symbol without its first: wait         */
    for (int c = 0; c < FDV_NC; c++) { r->b[r->half * 32 + 2 * c] = (uint8_t)(dib[c] >> 1); r->b[r->half * 32 + 2 * c + 1] = (uint8_t)(dib[c] & 1); }
    if (!second) { r->pfirst = p2; }
    if (!second) { r->half = 1; return; }
    r->half = 0;
    /* the pilot must still be there in both symbols (a signal that ends leaves no half frames behind) */
    if (r->pfirst + p2 < 2.0f * FDV_PGONE * r->ppow) {
        r->sync = 0; r->sync_lost++; r->an = 0; r->ablk = 0; r->foff = 0; md_nco_set(&r->nco, 1500.0f, FDV_FS); return;
    }
    /* frame complete: Golay over bits 0-7, 11-14 with parity 52-62 */
    uint32_t cw = 0;
    for (int i = 0; i < 8; i++) cw = cw << 1 | r->b[i];
    for (int i = 11; i < 15; i++) cw = cw << 1 | r->b[i];
    for (int i = 52; i < 63; i++) cw = cw << 1 | r->b[i];
    int nd, nt; uint32_t d = vfec_g23_dec(cw, &nd, &nt);
    for (int i = 0; i < 8; i++) r->b[i] = (uint8_t)((d >> (11 - i)) & 1);
    for (int i = 0; i < 4; i++) r->b[11 + i] = (uint8_t)((d >> (3 - i)) & 1);
    if (nd) r->golay_fixed++;
    fdv__text(r, r->b[2]);
    uint8_t c7[7] = { 0 };
    for (int i = 0; i < 52; i++) c7[i >> 3] |= (uint8_t)(r->b[i] << (7 - (i & 7)));
    r->frames++;
    if (cb) cb(ctx, c7, nd ? 1 : 0);
}

static void fdv_rx_feed(struct fdv_rx *r, const int16_t *pcm, int n, fdv_frame_cb cb, void *ctx)
{
    for (int i = 0; i < n; i++) {
        md_nco_step(&r->nco);
        float x = (float)pcm[i] * (1.0f / 32768.0f);
        r->xr[r->xp] = x * r->nco.c; r->xi[r->xp] = -x * r->nco.s;
        r->xp = (r->xp + 1) % FDV_LPT;
        if (++r->dc < FDV_D) continue;
        r->dc = 0;
        float zr = 0, zi = 0;
        int p = r->xp;                                         /* oldest sample                                   */
        for (int k = 0; k < FDV_LPT; k++) {
            float g = k < FDV_LPT / 2 ? r->lp[FDV_LPT / 2 - 1 - k] : r->lp[k - FDV_LPT / 2];
            zr += g * r->xr[p]; zi += g * r->xi[p]; if (++p == FDV_LPT) p = 0;
        }
        fdv__sample(r, zr, zi, cb, ctx);
    }
}
#endif
