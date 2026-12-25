/* BillyBEAST APRS decoder: Bell 202 AFSK 1200 Bd demodulator + HDLC / AX.25 frame recovery.
 * Header-only, float, no libm, any sample rate (the radio feeds 12 kHz: 48 kHz / 4).
 *
 *  audio -> band-pass (1200/2200 Hz) -> mark & space correlators (one bit long, Hann) -> |I,Q| per tone
 *        -> AGC per tone (peak / valley trackers: a tilted spectrum - pre- or de-emphasis - is normalised away)
 *        -> NS slicers: mark*g_k - space, gains g_k from -6 to +6 dB (whatever tilt is left, one slicer fits)
 *        -> per slicer: PLL bit clock (inertia while searching / locked) -> NRZI -> HDLC (flags, unstuffing)
 *        -> CRC-16/X.25 -> frame (dedup across slicers)
 *  Frames that fail the CRC: soft-decision (Chase) repair. Every data bit keeps the slicer's confidence (distance of
 *  the tone difference from the threshold at the sampling instant). The CRC is linear, so the residue change of a flip
 *  at bit k depends on k only (one table, O(n)); flips are tried only among the W weakest bits, 1..4 at a time, fewest
 *  first. One error on the air is two adjacent errors after NRZI, both weak, so it is found as a pair. A repaired frame
 *  must pass an AX.25 sanity check (address characters, UI frame) or it is dropped. Blind repair (any bit) fixed wrong
 *  bits in 2 of 22 checksummed frames on the WA8LMF CD; restricted to weak bits that is what this avoids.
 * The ideas (separate AGC per tone, multiple slicers, PLL inertia) are the ones Dire Wolf's author describes in
 * "A Better APRS Packet Demodulator"; this code is written from scratch.
 * SPDX-License-Identifier: MIT */
#ifndef BEAST_AFSK1200_H
#define BEAST_AFSK1200_H
#include <stdint.h>

#ifndef BM_NSLICE
#define BM_NSLICE 9
#endif
#define BM_MAXTAP 128         /* filter taps (12 kHz: prefilter up to ~10 bit times)                              */
#define BM_MAXFRAME 340       /* AX.25: 7 x 10 addresses + 2 + 256 info + 2 FCS                                     */
#ifndef BM_MINFRAME
#define BM_MINFRAME 18        /* shortest frame passed on, FCS included: APRS (UI + PID) needs 18; MAIL.APP sets 17 for
                                 the connected-mode S and U frames without digipeaters (SABM, UA, RR: 15 + FCS) */
#endif

static inline float bm_sin(float x)                         /* any x, ~2e-4 */
{
    const float P = 3.14159265f, TP = 6.28318531f;
    x -= TP * (float)(int)(x / TP); if (x > P) x -= TP; if (x < -P) x += TP;
    if (x > P / 2) x = P - x; else if (x < -P / 2) x = -P - x;
    float x2 = x * x; return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42)));
}
static inline float bm_cos(float x) { return bm_sin(x + 1.57079633f); }
static inline float bm_sqrt(float x)
{
#if defined(__ARM_FP)
    float r; __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x)); return r;
#else
    return __builtin_sqrtf(x);
#endif
}

/* tunables (bm_cfg_default; tools: test/sweep.sh) */
struct bm_cfg {
    float pre_sym;       /* band-pass length, bit times                      */
    float f_lo, f_hi;    /* band-pass edges, Hz                              */
    float cor_sym;       /* tone correlator length, bit times                */
    float att, dec_s;    /* AGC: attack factor per sample at 12 kHz, decay time constant (s) */
    float g_lo, g_hi;    /* slicer gains, dB (mark relative to space)        */
    float in_lock, in_search;  /* PLL inertia                                */
    float baud, f_mark, f_space;  /* 1200 / 1200 / 2200 (VHF Bell 202); HF packet: 300 / 1600 / 1800 */
};
static inline struct bm_cfg bm_cfg_default(void)
{
    struct bm_cfg c = { 3.68f, 1075.0f, 2800.0f, 2.25f, 0.70f, 2.8f, -3.0f, 3.0f, 0.86f, 0.40f, 1200.0f, 1200.0f, 2200.0f };   /* test/sweep.py 2026-11-29 */
    return c;
}
static inline struct bm_cfg bm_cfg_hf300(void)                     /* HF APRS (10.1476 MHz USB): 300 Bd, 200 Hz shift */
{
    struct bm_cfg c = bm_cfg_default(); c.baud = 300; c.f_mark = 1600; c.f_space = 1800; c.f_lo = 1400; c.f_hi = 2000; c.pre_sym = 3.0f; return c;
}
typedef void (*bm_frame_cb)(void *u, const uint8_t *f, int len, int slicer, int fixed);

struct bm_hdlc {
    uint8_t  last;             /* previous raw (NRZI) bit                       */
    uint8_t  sr;               /* last 8 decoded bits (flag detection)          */
    uint8_t  ones, nbit, in;   /* consecutive ones, bits in the current byte    */
    uint8_t  locked;           /* a flag seen recently: PLL uses locked inertia */
    int16_t  len;              /* bytes in buf, -1 = not in a frame             */
    uint8_t  lastc;            /* confidence of the previous raw bit            */
    uint8_t  buf[BM_MAXFRAME];
    uint8_t  conf[BM_MAXFRAME * 8];   /* per data bit: how sure the slicer was (0 = on the threshold) */
};
struct bm_slicer { int32_t pll; float gain; int8_t prev; uint32_t dcd_sr; uint16_t dcd_hold; struct bm_hdlc h; };
/* DCD (data carrier detect): transitions of a real signal fall on the bit clock; noise transitions fall anywhere.
 * dcd_sr keeps the last 32 transitions (1 = within a quarter bit of the clock edge); >= 26 good = data on the channel. */

struct bm_modem {
    float fs; int npre, ncor;
    float pre[BM_MAXTAP], cmi[BM_MAXTAP], cmq[BM_MAXTAP], csi[BM_MAXTAP], csq[BM_MAXTAP];
    float xin[2 * BM_MAXTAP], xpf[2 * BM_MAXTAP]; int pin, pcor;
    float mpk, mvl, spk, svl, att, dec, in_lock, in_search;
    int32_t step; int nslice;
    struct bm_slicer sl[BM_NSLICE];
    uint32_t t;                                       /* samples processed                    */
    struct { uint16_t crc, len; uint32_t t; } seen[16]; int nseen;
    struct { uint16_t len; uint32_t t; uint8_t b[BM_MAXFRAME]; } recent[4]; int nrecent;   /* last good frames */
    bm_frame_cb cb; void *u;
    uint32_t frames, fixed, crcfail, dups;            /* statistics                           */
    int fix;                                          /* 1 = single-bit repair on             */
};

/* ---- CRC-16/X.25 (reflected 0x8408, init 0xffff, xorout 0xffff); over data + FCS the register ends at 0xf0b8 */
static inline uint16_t bm_crc_reg(const uint8_t *p, int n)
{
    uint16_t c = 0xffff;
    for (int i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0x8408 : c >> 1; }
    return c;
}
static inline int bm_ax25_sane(const uint8_t *f, int n)  /* address field: A-Z 0-9 space (shifted), 2..10 calls, UI */
{
    if (n < 18) return 0;
    int a = 0;
    for (;;) {
        if (a + 7 > n - 4) return 0;
        for (int i = 0; i < 6; i++) {
            uint8_t c = f[a + i]; if (c & 1) return 0; c >>= 1;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ')) return 0;
        }
        int end = f[a + 6] & 1; a += 7;
        if (end) break;
        if (a >= 70) return 0;
    }
    if (a < 14) return 0;
    return f[a] == 0x03 && (f[a + 1] == 0xf0);    /* APRS: UI frame, no layer 3 */
}

#ifndef BM_CHASE_W
#define BM_CHASE_W 16
#endif
#ifndef BM_CHASE_K
#define BM_CHASE_K 4
#endif
/* stricter test for repaired frames: content with its own redundancy must agree (NMEA checksum, uncompressed
 * position digits). Frames that pass the CRC are never judged by this. */
static int bm_aprs_plausible(const uint8_t *f, int n)
{
    int a = 0; while (a + 7 <= n && !(f[a + 6] & 1)) a += 7;
    a += 9; if (a >= n) return 1;
    const uint8_t *p = f + a; int m = n - a;
    for (int i = 0; i < m; i++) if (p[i] == 0 || p[i] > 0x7e) { if (p[0] != '`' && p[0] != '\'') return 0; }   /* Mic-E uses 0x1c.. */
    if (m > 7 && p[0] == '$' && p[1] == 'G') {                                         /* NMEA: *hh must match */
        int x = 0, i = 1; for (; i < m && p[i] != '*'; i++) x ^= p[i];
        if (i + 2 >= m) return 1;
        int h = 0; for (int k = 1; k <= 2; k++) { int c = p[i + k]; h = h * 16 + (c >= 'A' ? c - 'A' + 10 : c - '0'); }
        return h == x;
    }
    int o = (p[0] == '!' || p[0] == '=') ? 1 : (p[0] == '/' || p[0] == '@') ? 8 : -1;
    if (o > 0 && m > o) {                              /* a position must start with a digit / space (plain) or a  */
        uint8_t c = p[o];                              /* symbol table / overlay character (compressed)            */
        if (!((c >= '0' && c <= '9') || c == ' ' || c == '/' || c == '\\' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'j'))) return 0;
    }
    if (o > 0 && m >= o + 19 && p[o] >= '0' && p[o] <= '9') {                       /* ddmm.hhN/dddmm.hhW */
        const char *L = "DDDD.DDA.DDDDD.DDA"; int q[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 16, 17 };
        (void)L; (void)q;
        for (int i = 0; i < 7; i++) if (i != 4 && !(p[o + i] == ' ' || (p[o + i] >= '0' && p[o + i] <= '9'))) return 0;
        if (p[o + 4] != '.' || (p[o + 7] != 'N' && p[o + 7] != 'S')) return 0;
        for (int i = 9; i < 17; i++) if (i != 14 && !(p[o + i] == ' ' || (p[o + i] >= '0' && p[o + i] <= '9'))) return 0;
        if (p[o + 14] != '.' || (p[o + 17] != 'E' && p[o + 17] != 'W')) return 0;
        #define BM_D(i) (p[o + (i)] == ' ' ? 0 : p[o + (i)] - '0')
        if (BM_D(0) * 10 + BM_D(1) > 90 || BM_D(2) > 5) return 0;                    /* lat dd, minutes < 60    */
        if (BM_D(9) * 100 + BM_D(10) * 10 + BM_D(11) > 180 || BM_D(12) > 5) return 0;   /* lon ddd, minutes < 60   */
        #undef BM_D
    }
    return 1;
}
/* soft repair: flip up to BM_CHASE_K of the BM_CHASE_W least confident bits; returns flips (0 = no repair) */
static int bm_fix_soft(uint8_t *f, int n, const uint8_t *conf)
{
    uint16_t r = bm_crc_reg(f, n) ^ 0xf0b8;
    if (!r) return 0;
    int nb = n * 8, w[BM_CHASE_W], nw = 0;
    for (int k = 0; k < nb; k++) {                    /* W weakest bits (insertion into a small sorted list) */
        int j = nw < BM_CHASE_W ? nw++ : BM_CHASE_W;
        if (j == BM_CHASE_W) { if (conf[k] >= conf[w[BM_CHASE_W - 1]]) continue; j = BM_CHASE_W - 1; }
        while (j > 0 && conf[w[j - 1]] > conf[k]) { w[j] = w[j - 1]; j--; }
        w[j] = k;
    }
    uint16_t d[BM_CHASE_W];                           /* residue change of each weak bit                     */
    for (int i = 0; i < nw; i++) {
        uint16_t t = 0x8408; for (int k = nb - 1; k > w[i]; k--) t = (t & 1) ? (t >> 1) ^ 0x8408 : t >> 1;
        d[i] = t;
    }
    int a, b, c, e;
#define BM_FLIP(k) (f[(k) >> 3] ^= (uint8_t)(1 << ((k) & 7)))
    for (a = 0; a < nw; a++) if (d[a] == r) { BM_FLIP(w[a]); return 1; }
    for (a = 0; a < nw; a++) for (b = a + 1; b < nw; b++) if ((d[a] ^ d[b]) == r) { BM_FLIP(w[a]); BM_FLIP(w[b]); return 2; }
    if (BM_CHASE_K >= 3) for (a = 0; a < nw; a++) for (b = a + 1; b < nw; b++) for (c = b + 1; c < nw; c++)
        if ((d[a] ^ d[b] ^ d[c]) == r) { BM_FLIP(w[a]); BM_FLIP(w[b]); BM_FLIP(w[c]); return 3; }
    if (BM_CHASE_K >= 4) for (a = 0; a < nw; a++) for (b = a + 1; b < nw; b++) for (c = b + 1; c < nw; c++) for (e = c + 1; e < nw; e++)
        if ((d[a] ^ d[b] ^ d[c] ^ d[e]) == r) { BM_FLIP(w[a]); BM_FLIP(w[b]); BM_FLIP(w[c]); BM_FLIP(w[e]); return 4; }
#undef BM_FLIP
    return 0;
}
/* blind repair (kept for tests): one flipped bit (returns 1) or two adjacent ones (2); O(n) */
static inline int bm_fix1(uint8_t *f, int n)
{
    uint16_t r = bm_crc_reg(f, n) ^ 0xf0b8;            /* 0 = good */
    if (!r) return 1;
    /* one wrong bit on the air = two adjacent wrong bits after NRZI decoding: try pairs (k, k+1) as well */
    uint16_t s = 0x8408, sn = 0;                       /* effect of a 1 in bit k; sn = effect for bit k+1        */
    for (int k = n * 8 - 1; k >= 0; k--) {
        if (s == r) { f[k >> 3] ^= (uint8_t)(1 << (k & 7)); return 1; }
        if (sn && (s ^ sn) == r) { f[k >> 3] ^= (uint8_t)(1 << (k & 7)); f[(k + 1) >> 3] ^= (uint8_t)(1 << ((k + 1) & 7)); return 2; }
        sn = s; s = (s & 1) ? (s >> 1) ^ 0x8408 : s >> 1;
    }
    return 0;
}

static void bm_emit(struct bm_modem *m, struct bm_slicer *s, int idx)
{
    struct bm_hdlc *h = &s->h;
    int n = h->len; int fixed = 0;
    if (n < BM_MINFRAME) return;
    if ((bm_crc_reg(h->buf, n) ^ 0xf0b8) != 0) {
        uint8_t keep[BM_MAXFRAME]; for (int i = 0; i < n; i++) keep[i] = h->buf[i];
        int fl = m->fix == 2 ? bm_fix1(h->buf, n) : m->fix ? bm_fix_soft(h->buf, n, h->conf) : 0;
        if (!fl || !bm_ax25_sane(h->buf, n - 2) || !bm_aprs_plausible(h->buf, n - 2)) { for (int i = 0; i < n; i++) h->buf[i] = keep[i]; m->crcfail++; return; }
        fixed = fl;
        for (int i = 0; i < 4; i++)                    /* a repaired copy of a frame another slicer got right    */
            if (m->recent[i].len == n && m->t - m->recent[i].t < (uint32_t)m->fs) {
                int dist = 0; for (int j = 0; j < n && dist <= 8; j++) { uint8_t x = m->recent[i].b[j] ^ h->buf[j]; while (x) { dist += x & 1; x >>= 1; } }
                if (dist <= 8) { m->dups++; return; }
            }
    }
    uint16_t crc = (uint16_t)(h->buf[n - 2] | h->buf[n - 1] << 8);
    for (int i = 0; i < 16; i++)                       /* the same frame from another slicer               */
        if (m->seen[i].len == n && m->seen[i].crc == crc && m->t - m->seen[i].t < (uint32_t)m->fs) { m->dups++; return; }
    int w = m->nseen++ & 15; m->seen[w].crc = crc; m->seen[w].len = (uint16_t)n; m->seen[w].t = m->t;
    if (!fixed) { int r = m->nrecent++ & 3; m->recent[r].len = (uint16_t)n; m->recent[r].t = m->t; for (int j = 0; j < n; j++) m->recent[r].b[j] = h->buf[j]; }
    m->frames++; m->fixed += fixed > 0;
    if (m->cb) m->cb(m->u, h->buf, n - 2, idx, fixed);
}

static inline void bm_bit(struct bm_modem *m, struct bm_slicer *s, int idx, int raw, int cf)
{
    struct bm_hdlc *h = &s->h;
#ifdef BM_RAW_HOOK
    BM_RAW_HOOK(m, idx, raw, raw == h->last);          /* MAIL: the line bit and the NRZI bit to FX.25 / IL2P */
#endif
    int b = raw == h->last; h->last = (uint8_t)raw;    /* NRZI: no change = 1 */
    uint8_t bc = (uint8_t)(cf < h->lastc ? cf : h->lastc); h->lastc = (uint8_t)cf;   /* a decoded bit is as sure as its weaker raw bit */
    h->sr = (uint8_t)(h->sr >> 1 | b << 7);
    if (h->sr == 0x7e) {                               /* flag: end of a frame and / or start of the next      */
        if (h->len > 0 && h->nbit == 7) bm_emit(m, s, idx);   /* the flag's own 7 bits are still in the byte     */
        h->len = 0; h->nbit = 0; h->in = 0; h->ones = 0; h->locked = 40;
        return;
    }
    if (b) { if (++h->ones >= 7) { h->len = -1; h->ones = 0; return; } }   /* abort / idle */
    else {
        int st = h->ones == 5; h->ones = 0;
        if (st) return;                                /* stuffed zero */
    }
    if (h->len < 0) return;
    h->in = (uint8_t)(h->in >> 1 | b << 7);
    if (h->len * 8 + h->nbit < BM_MAXFRAME * 8) h->conf[h->len * 8 + h->nbit] = bc;
    if (++h->nbit == 8) {
        if (h->len >= BM_MAXFRAME) { h->len = -1; return; }
        h->buf[h->len++] = h->in; h->nbit = 0;
    }
}

static void bm_init_cfg(struct bm_modem *m, float fs, bm_frame_cb cb, void *u, const struct bm_cfg *cf)
{
    uint8_t *z = (uint8_t *)m; for (unsigned i = 0; i < sizeof *m; i++) z[i] = 0;
    m->fs = fs; m->cb = cb; m->u = u; m->fix = 1; m->in_lock = cf->in_lock; m->in_search = cf->in_search;
    const float TP = 6.28318531f, sb = fs / cf->baud;
    m->npre = (int)(sb * cf->pre_sym) | 1; if (m->npre >= BM_MAXTAP) m->npre = BM_MAXTAP - 1;
    m->ncor = (int)(sb * cf->cor_sym + 0.5f); if (m->ncor < 4) m->ncor = 4; if (m->ncor > BM_MAXTAP) m->ncor = BM_MAXTAP;
    int n = m->npre; float c = (n - 1) / 2.0f, f1 = cf->f_lo / fs, f2 = cf->f_hi / fs;
    for (int i = 0; i < n; i++) {                      /* band-pass: windowed sinc difference, Hann */
        float k = i - c, w = 0.5f - 0.5f * bm_cos(TP * (i + 0.5f) / n);
        float h = k == 0 ? 2 * (f2 - f1) : (bm_sin(TP * f2 * k) - bm_sin(TP * f1 * k)) / (3.14159265f * k);
        m->pre[i] = h * w;
    }
    for (int i = 0; i < m->ncor; i++) {
        float w = 0.5f - 0.5f * bm_cos(TP * (i + 0.5f) / m->ncor);
        m->cmi[i] = w * bm_cos(TP * cf->f_mark * i / fs); m->cmq[i] = w * bm_sin(TP * cf->f_mark * i / fs);
        m->csi[i] = w * bm_cos(TP * cf->f_space * i / fs); m->csq[i] = w * bm_sin(TP * cf->f_space * i / fs);
    }
    m->att = cf->att * 12000.0f / fs; if (m->att > 0.9f) m->att = 0.9f;  /* fast attack */
    m->dec = 1.0f / (cf->dec_s * fs);                                  /* slow decay  */
    m->step = (int32_t)(4294967296.0 * cf->baud / fs);
    m->nslice = BM_NSLICE;
    for (int k = 0; k < m->nslice; k++) {              /* gains -6 .. +6 dB, evenly in dB */
        float db = m->nslice > 1 ? cf->g_lo + (cf->g_hi - cf->g_lo) * k / (m->nslice - 1) : 0.0f, g = 1, x = db / 20.0f * 2.30258509f;
        float t = 1; for (int i = 1; i < 12; i++) { t *= x / i; g += t; }  /* exp */
        m->sl[k].gain = g; m->sl[k].h.len = -1;
    }
}
static void bm_init(struct bm_modem *m, float fs, bm_frame_cb cb, void *u) { struct bm_cfg c = bm_cfg_default(); bm_init_cfg(m, fs, cb, u, &c); }

static inline int bm_dcd(const struct bm_modem *m) { for (int i = 0; i < m->nslice; i++) if (m->sl[i].dcd_hold) return 1; return 0; }

static inline void bm_track(float a, float *pk, float *vl, float att, float dec)
{
    if (a >= *pk) *pk += att * (a - *pk); else *pk += dec * (a - *pk);
    if (a <= *vl) *vl += att * (a - *vl); else *vl += dec * (a - *vl);
}

static inline void bm_sample(struct bm_modem *m, float x)
{
    int n = m->npre, k = m->pin;
    m->xin[k] = m->xin[k + n] = x; m->pin = k + 1 == n ? 0 : k + 1;
    const float *xi = &m->xin[m->pin]; float y = 0;
    for (int i = 0; i < n; i++) y += m->pre[i] * xi[i];
    int nc = m->ncor; k = m->pcor;
    m->xpf[k] = m->xpf[k + nc] = y; m->pcor = k + 1 == nc ? 0 : k + 1;
    const float *xp = &m->xpf[m->pcor]; float mi = 0, mq = 0, si = 0, sq = 0;
    for (int i = 0; i < nc; i++) { float v = xp[i]; mi += m->cmi[i] * v; mq += m->cmq[i] * v; si += m->csi[i] * v; sq += m->csq[i] * v; }
    float ma = bm_sqrt(mi * mi + mq * mq), sa = bm_sqrt(si * si + sq * sq);
    bm_track(ma, &m->mpk, &m->mvl, m->att, m->dec); bm_track(sa, &m->spk, &m->svl, m->att, m->dec);
    float mr = m->mpk - m->mvl, sr = m->spk - m->svl;
    float mn = mr > 1e-9f ? (ma - m->mvl) / mr : 0, sn = sr > 1e-9f ? (sa - m->svl) / sr : 0;   /* 0..1 */
    m->t++;
    for (int s = 0; s < m->nslice; s++) {
        struct bm_slicer *sl = &m->sl[s];
        float d = mn * sl->gain - sn;
        int8_t v = d > 0 ? 1 : 0;
        int32_t prev = sl->pll;
        sl->pll += m->step;
        if (prev > 0 && sl->pll < 0) {                               /* the clock wrapped: sample here */
            float a = d < 0 ? -d : d; int cf = (int)(a * 255.0f); bm_bit(m, sl, s, v, cf > 255 ? 255 : cf);
        }
        if (v != sl->prev) {                                         /* transition: pull the clock to 0 */
            int32_t e = sl->pll < 0 ? -sl->pll : sl->pll;
            sl->dcd_sr = sl->dcd_sr << 1 | (e < 0x20000000);               /* |phase error| < 1/4 bit           */
            if (__builtin_popcount(sl->dcd_sr) >= 26) sl->dcd_hold = (uint16_t)(m->fs / 4);   /* hold 250 ms */
            float in = (sl->h.locked || sl->h.len >= 0) ? m->in_lock : m->in_search;
            sl->pll = (int32_t)((float)sl->pll * in);
        }
        sl->prev = v;
        if (sl->dcd_hold) sl->dcd_hold--;
        if (sl->h.locked && (m->t & 31) == 0) sl->h.locked--;
    }
}
#endif
