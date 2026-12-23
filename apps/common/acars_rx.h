/* acars_rx.h - VHF ACARS receiver for B-ICAT apps: AM-demodulated receive audio in, checked ACARS blocks out.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources (docs/rewrite/acars.md has the full list and what each one settled):
 *   - the signal: ARINC Specification 618 (Air/Ground Character-Oriented Protocol) as publicly summarised: 2400 bps
 *     "NRZI coded coherent audio frequency MSK" on AM, centre 1800 Hz, shift 1200 Hz (Wavecom decoder documentation,
 *     "ACARS"); 2400 Hz = this bit equals the previous one, 1200 Hz = it flips; 7-bit ASCII + odd parity, LSB first
 *     (Wavecom; J. M. Pauly, Stanford EE179 Lab 8 "Decoding ACARS");
 *   - the block: pre-key (all ones), '+' '*', SYN SYN, SOH, mode, 7-character address, technical acknowledgement,
 *     2-character label, block identifier, STX, text (<= 220), ETX / ETB, 16-bit BCS, DEL (Wavecom; All things SDR,
 *     "ACARS (Aircraft Communications Addressing and Reporting System)", 2016);
 *   - the BCS: CRC-16, polynomial x^16 + x^12 + x^5 + 1 bit-reflected (0x8408), initial value 0, no final xor, over
 *     mode .. ETX/ETB with the parity bits, sent low byte first. MEASURED here on a public-domain recording (Wikimedia
 *     Commons "Acars_sample.ogg", J. Cooper 2006, 130.025 MHz): no public summary states the parameters;
 *   - the demodulator: MSK as offset QPSK with half-sine pulses over 2T, coherent detection with matched filters
 *     (S. Pasupathy, "Minimum shift keying: a spectrally efficient modulation", IEEE Communications Magazine, July
 *     1979; J. G. Proakis, "Digital Communications", MSK chapter). Mixing at the upper tone (2400 Hz) turns the
 *     NRZI-coded data into a sign on one axis (+ = a 1 bit relative to the pre-key), so a coherent receiver gets the
 *     data bits directly: no differential decoding, no error propagation. Acquisition by one-symbol differential
 *     detection of the matched-filter output against the known 56-bit pre-key tail + sync (no carrier needed);
 *     then a data-aided phase estimate from those 56 bits and decision-directed phase and timing tracking.
 *   - error repair: characters failing odd parity get their least reliable bit flipped (Chase-style list of up to
 *     2^4 candidates), each candidate checked by the BCS; a single bad BCS bit is accepted when every character
 *     passes parity.
 * Header-only, freestanding: no libc, no libm, no malloc, float only. Audio rate 12000 or 24000 Hz (sps 5 / 10).
 *
 *   struct acars_rx R;  acars_init(&R, 24000, on_msg, ctx);  acars_feed(&R, samples, n);   on_msg(ctx, &msg)
 *   acars_label_name("H1"), acars_info(&msg, &inf), acars_detail(&msg, &inf, lines, max) : label decoding
 */
#ifndef APP_ACARS_RX_H
#define APP_ACARS_RX_H
#include <stdint.h>

#ifndef AC_HOT
#define AC_HOT __attribute__((optimize("O2")))
#endif
#define AC_UNUSED __attribute__((unused))
#define ACARS_TXT     220                   /* longest text of one block                                        */
#define ACARS_MAXCH   240                   /* characters kept after SOH (13 header + 220 + ETX + BCS + DEL)    */
#define ACARS_NP      56                    /* sync bits: 2 pre-key characters + '+' '*' SYN SYN SOH             */
#define ACARS_RING    1024                  /* matched-filter history, samples (>= (ACARS_NP + 2) * sps)         */
#define ACARS_FIXMAX  6                     /* parity-failing characters the repair will work on                 */
#define ACARS_FIXSNR  1                     /* repaired blocks need an Eb/N0 estimate >= this, dB                */
#define ACARS_THR     0.40f                 /* sync: segmented known-pattern correlation (see acars_feed)        */
#define ACARS_KP      0.08f                 /* phase loop: proportional gain per bit                             */
#define ACARS_KF      0.004f                /*             frequency gain per bit                                */
#define ACARS_MU      0.002f                /* equaliser NLMS step per bit                                       */
#define ACARS_EQN     3                     /* equaliser taps (odd), eo = sps / 2 apart                          */
#define ACARS_MU0     0.05f                 /* equaliser NLMS step while training on the sync                    */

struct acars_msg {
    char mode, ack, blk;                    /* raw characters (7 bit)                                            */
    char label[3];                          /* "H1"; a DEL in the label shows as 'd' ("_d")                      */
    char addr[8];                           /* registration, leading '.' padding removed                         */
    char text[ACARS_TXT + 1];               /* text, NUL-terminated; control characters other than CR LF -> '.'  */
    int16_t len;                            /* text length                                                       */
    uint8_t more;                           /* 1: block ended in ETB (more blocks follow)                        */
    uint8_t down;                           /* 1: downlink (block identifier '0'..'9')                            */
    uint8_t fixed;                          /* bits repaired (0 = clean)                                         */
    int8_t  snr_db;                         /* Eb/N0 estimate, dB (= SNR in 2.4 kHz)                             */
};
typedef void (*acars_fn)(void *ctx, const struct acars_msg *m);

struct acars_rx {
    int fs, sps, ntap, lop;                 /* rate, samples per symbol, taps (2 sps + 1), mixer phase           */
    float lc[10], ls[10];                   /* one cycle of 2400 Hz (exactly one symbol)                         */
    float hr[21], hi[21];                   /* matched filter: cos(pi t / 2T) e^(j pi t / 2T), |t| <= T          */
    float wr[32], wi[32]; int wp;           /* mixed audio, last 32 samples                                      */
    float yr[ACARS_RING], yi[ACARS_RING];   /* matched-filter output per sample                                  */
    uint32_t n; int wrapped;                /* samples so far (wraps after 49.7 h at 24 kHz; comparisons are wrap-safe) */
    /* acquisition */
    float best, sq; uint32_t best_n, hunt0; int hunt;   /* peak search over one symbol; sq = quality of the sync in use */
    /* frame */
    int state;                              /* 0 search, 1 frame                                                 */
    uint32_t next; float pr, pi_, plev, fr; /* next bit sample; phase reference; its level at the sync; rad/bit */
    float tacc, lv; int low;                /* timing error accumulator; level; bits in a row with the level low */
    float gr[ACARS_EQN], gi[ACARS_EQN]; int eo, equ;        /* equaliser on the matched-filter output: taps at -2..2 x eo samples; on? */
    int nb, nch; uint8_t cur;
    uint8_t ch[ACARS_MAXCH];
    uint8_t cf[ACARS_MAXCH * 8];            /* bit confidence 0..255                                             */
    float s1, s2; int sn;                   /* |y| and y^2 sums for the SNR estimate                             */
    acars_fn cb; void *ctx;
    struct acars_msg m;                     /* the block handed to cb (filled in place)                          */
    uint32_t syncs, frames, bad, fixedn;    /* statistics: syncs, good blocks, BCS failures, repaired blocks     */
};

/* ---------------------------------------------------------------- small maths */
static inline float ac__sin(float x)        /* |x| <= pi / 2 after folding; Taylor to x^9                         */
{
    const float P = 3.14159265f;
    while (x > P) x -= 2 * P;
    while (x < -P) x += 2 * P;
    if (x > P / 2) x = P - x; else if (x < -P / 2) x = -P - x;
    float x2 = x * x;
    return x * (1.f - x2 * (1.f / 6 - x2 * (1.f / 120 - x2 * (1.f / 5040 - x2 * (1.f / 362880)))));
}
static inline float ac__cos(float x) { return ac__sin(x + 1.57079633f); }
static inline float ac__abs(float x) { return x < 0 ? -x : x; }
static float ac__sqrt(float x)
{
    if (x <= 0) return 0;
    union { float f; uint32_t u; } v = { x };
    v.u = (v.u >> 1) + 0x1fbd1df5u;        /* first guess, then Newton                                         */
    float r = v.f;
    for (int i = 0; i < 3; i++) r = 0.5f * (r + x / r);
    return r;
}
static float ac__log10(float x)            /* x > 0; |error| < 0.01                                             */
{
    union { float f; uint32_t u; } v = { x };
    int e = (int)((v.u >> 23) & 0xff) - 127;
    v.u = (v.u & 0x7fffffu) | 0x3f800000u;  /* mantissa in [1, 2)                                               */
    float m = v.f, l2 = -1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m;
    return ((float)e + l2) * 0.30103f;
}
static float ac__atan2(float y, float x)
{
    float ax = ac__abs(x), ay = ac__abs(y);
    if (ax == 0 && ay == 0) return 0;
    float a = ax > ay ? ay / ax : ax / ay, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return y < 0 ? -r : r;
}
static int ac__par(uint8_t c) { c ^= c >> 4; c ^= c >> 2; c ^= c >> 1; return c & 1; }   /* 1 = odd: good  */
static uint16_t ac__crc(const uint8_t *p, int n)    /* CRC-16, poly 0x1021 reflected, init 0, no xorout          */
{
    uint16_t c = 0;
    for (int i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1); }
    return c;
}
static int ac__pop16(uint16_t v) { int n = 0; while (v) { n += v & 1; v >>= 1; } return n; }

/* the 56 known bits: two pre-key characters (all ones), '+' '*' SYN SYN SOH with odd parity, LSB first */
static int ac__sync_bit(int i)
{
    static const uint8_t S[7] = { 0xff, 0xff, 0xab, 0x2a, 0x16, 0x16, 0x01 };
    return (S[i >> 3] >> (i & 7)) & 1;
}

static AC_UNUSED void acars_init(struct acars_rx *r, int fs, acars_fn cb, void *ctx)
{
    uint8_t *z = (uint8_t *)r;
    for (unsigned i = 0; i < sizeof *r; i++) z[i] = 0;
    r->fs = fs == 12000 ? 12000 : 24000; r->sps = r->fs / 2400; r->ntap = 2 * r->sps + 1; r->eo = r->sps / 2;
    for (int i = 0; i < r->sps; i++) { float a = 6.28318531f * (float)i / (float)r->sps; r->lc[i] = ac__cos(a); r->ls[i] = -ac__sin(a); }
    float g = 0;
    for (int i = 0; i < r->ntap; i++) {
        float t = (float)(i - r->sps) / (float)r->sps, a = 1.57079633f * t, w = ac__cos(a);
        r->hr[i] = w * ac__cos(a); r->hi[i] = w * ac__sin(a); g += w * w;
    }
    for (int i = 0; i < r->ntap; i++) { r->hr[i] /= g; r->hi[i] /= g; }
    r->cb = cb; r->ctx = ctx;
}

/* ---------------------------------------------------------------- block check, repair, hand-over */
static int ac__try(struct acars_rx *r, int end)          /* end = index of ETX / ETB; 1 = accepted              */
{
    uint8_t *c = r->ch;
    if (end + 2 >= r->nch || end < 12) return 0;
    uint16_t bcs = (uint16_t)(c[end + 1] | c[end + 2] << 8);
    int F[ACARS_FIXMAX], b1[ACARS_FIXMAX], b2[ACARS_FIXMAX], nf = 0;
    for (int i = 0; i <= end; i++) {
        if (ac__par(c[i])) continue;
        if (nf == ACARS_FIXMAX) return 0;
        int lo = 0, lo2 = 1; const uint8_t *q = r->cf + i * 8;
        if (q[lo2] < q[lo]) { lo = 1; lo2 = 0; }
        for (int k = 2; k < 8; k++) { if (q[k] < q[lo]) { lo2 = lo; lo = k; } else if (q[k] < q[lo2]) lo2 = k; }
        F[nf] = i; b1[nf] = lo; b2[nf] = lo2; nf++;
    }
    int fixed = -1;
    if (nf == 0) {
        uint16_t d = (uint16_t)(ac__crc(c, end + 1) ^ bcs);
        if (d == 0) fixed = 0; else if (ac__pop16(d) == 1) fixed = 1;   /* one BCS bit (no parity there)        */
    } else {
        for (int t = 0; t < (1 << nf) && fixed < 0; t++) {
            for (int k = 0; k < nf; k++) c[F[k]] ^= (uint8_t)(1u << ((t >> k) & 1 ? b2[k] : b1[k]));
            if (ac__crc(c, end + 1) == bcs) { fixed = nf; break; }
            for (int k = 0; k < nf; k++) c[F[k]] ^= (uint8_t)(1u << ((t >> k) & 1 ? b2[k] : b1[k]));
        }
    }
    if (fixed < 0) return 0;
    /* SNR estimate of this block (Eb/N0); a repair below ACARS_FIXSNR dB is not trusted: there the bit error rate is
     * far past what the repair can fix, so a matching BCS is more likely chance (golden sweep: the only repaired
     * blocks under 1 dB were the two wrong ones, every right one was >= 1 dB) */
    float mean = r->sn ? r->s1 / (float)r->sn : 0, var = r->sn ? r->s2 / (float)r->sn - mean * mean : 0;
    float snr = var > 1e-12f ? mean * mean / (2.f * var) : 1e4f;     /* (a / sigma)^2 = 2 Eb / N0            */
    int db = (int)(10.f * ac__log10(snr > 1e-3f ? snr : 1e-3f) + (snr >= 1 ? 0.5f : -0.5f));
    if (fixed && db < ACARS_FIXSNR) return 0;
    /* accepted: fill the message in place */
    struct acars_msg *m = &r->m;
    m->mode = (char)(c[0] & 0x7f); m->ack = (char)(c[8] & 0x7f); m->blk = (char)(c[11] & 0x7f);
    m->label[0] = (char)(c[9] & 0x7f); m->label[1] = (char)(c[10] & 0x7f); m->label[2] = 0;
    if (m->label[1] == 0x7f) m->label[1] = 'd';
    int a = 1; while (a < 8 && (c[a] & 0x7f) == '.') a++;
    int k = 0; for (; a < 8; a++) { char ch = (char)(c[a] & 0x7f); m->addr[k++] = ch < 0x20 || ch > 0x7e ? '?' : ch; }
    m->addr[k] = 0;
    int n = 0;
    if ((c[12] & 0x7f) == 0x02)
        for (int i = 13; i < end && n < ACARS_TXT; i++) {
            char ch = (char)(c[i] & 0x7f);
            m->text[n++] = (ch >= 0x20 && ch <= 0x7e) || ch == '\r' || ch == '\n' ? ch : '.';
        }
    m->text[n] = 0; m->len = (int16_t)n;
    m->more = (c[end] & 0x7f) == 0x17; m->down = m->blk >= '0' && m->blk <= '9'; m->fixed = (uint8_t)fixed;
    m->snr_db = (int8_t)(db > 60 ? 60 : db < -20 ? -20 : db);
    r->frames++; if (fixed) r->fixedn++;
    if (r->cb) r->cb(r->ctx, m);
    return 1;
}
static void ac__finish(struct acars_rx *r)
{
    r->state = 0; r->hunt = 0; r->best = 0;
    if (r->nch < 15) return;                                          /* shorter than a block without text   */
    for (int i = 12; i + 2 < r->nch; i++)                             /* exact ETX / ETB first, in order     */
        if ((r->ch[i] == 0x83 || r->ch[i] == 0x97) && ac__try(r, i)) return;
    int tries = 0;                                                    /* then a damaged one (one bit off)    */
    for (int i = 12; i + 2 < r->nch && tries < 3; i++) {
        uint8_t v = r->ch[i];
        if (ac__par(v)) continue;
        if (ac__pop16((uint16_t)(v ^ 0x83)) == 1 || ac__pop16((uint16_t)(v ^ 0x97)) == 1) {
            tries++;
            uint8_t keep = v; r->ch[i] = ac__pop16((uint16_t)(v ^ 0x83)) == 1 ? 0x83 : 0x97;
            if (ac__try(r, i)) return;
            r->ch[i] = keep;
        }
    }
    r->bad++;
}

/* equalised matched-filter output at t: sum g_m Y(t + m eo) (filters commute, so this equals equalising the audio) */
static inline void ac__eq(const struct acars_rx *r, uint32_t t, float *yr, float *yi)
{
    const uint32_t M = ACARS_RING - 1; float a = 0, b = 0;
    if (!r->equ) { *yr = r->yr[t & M]; *yi = r->yi[t & M]; return; }
    for (int m = 0; m < ACARS_EQN; m++) {
        uint32_t u = (t + (uint32_t)((m - ACARS_EQN / 2) * r->eo)) & M;
        a += r->gr[m] * r->yr[u] - r->gi[m] * r->yi[u]; b += r->gr[m] * r->yi[u] + r->gi[m] * r->yr[u];
    }
    *yr = a; *yi = b;
}
/* NLMS step towards target (tr, ti) */
static inline void ac__eq_learn(struct acars_rx *r, uint32_t t, float yr, float yi, float tr, float ti, float mu)
{
    const uint32_t M = ACARS_RING - 1; float er = tr - yr, ei = ti - yi, nrm = 0;
    for (int m = 0; m < ACARS_EQN; m++) { uint32_t u = (t + (uint32_t)((m - ACARS_EQN / 2) * r->eo)) & M; nrm += r->yr[u] * r->yr[u] + r->yi[u] * r->yi[u]; }
    if (nrm < 1e-30f) return;
    mu /= nrm;
    for (int m = 0; m < ACARS_EQN; m++) {                                     /* g += mu e conj(Y)                   */
        uint32_t u = (t + (uint32_t)((m - ACARS_EQN / 2) * r->eo)) & M;
        r->gr[m] += mu * (er * r->yr[u] + ei * r->yi[u]); r->gi[m] += mu * (ei * r->yr[u] - er * r->yi[u]);
    }
}
/* one bit decided at sample index t (Y ring index) */
static AC_HOT void ac__bit(struct acars_rx *r, uint32_t t)
{
    float yr, yi, pr = r->pr, pi = r->pi_;
    ac__eq(r, t, &yr, &yi);
    float p2 = pr * pr + pi * pi, pm = ac__sqrt(p2);
    float y = (yr * pr + yi * pi) / (pm > 1e-20f ? pm : 1e-20f);       /* Re(Y P*) / |P|                     */
    int bit = y > 0;
    float s = bit ? 1.f : -1.f;
    /* second-order decision-directed loop: phase error e ~ Im(s Y P*) / |P|^2, frequency per bit in fr */
    float e = s * (yi * pr - yr * pi) / (p2 > 1e-30f ? p2 : 1e-30f);
    e = e > 0.5f ? 0.5f : e < -0.5f ? -0.5f : e;
    r->fr += ACARS_KF * e;
    float ph = r->fr + ACARS_KP * e, c = 1.f - 0.5f * ph * ph, sn = ph;                  /* small-angle rotation */
    float g = 1.f + (1.f / 32) * (s * y / (pm > 1e-20f ? pm : 1e-20f) - 1.f);            /* amplitude follows    */
    r->pr = g * (pr * c - pi * sn); r->pi_ = g * (pr * sn + pi * c);
    if (r->equ) ac__eq_learn(r, t, yr, yi, s * pr, s * pi, ACARS_MU);
    /* timing: is the matched filter larger one sample late or one sample early? */
    float lr, li, er, ei; ac__eq(r, t + 1, &lr, &li); ac__eq(r, t - 1, &er, &ei);
    float el = ac__abs(lr * pr + li * pi) - ac__abs(er * pr + ei * pi);
    r->tacc += el / (p2 > 1e-30f ? p2 : 1e-30f);
    if (r->tacc > 1.5f) { r->next++; r->tacc = 0; } else if (r->tacc < -1.5f) { r->next--; r->tacc = 0; }
    float ay = ac__abs(y);
    r->s1 += ay; r->s2 += y * y; r->sn++;
    float q = ay / (r->plev > 1e-20f ? r->plev : 1e-20f) * 128.f;
    r->cf[r->nch * 8 + r->nb] = (uint8_t)(q > 255.f ? 255 : q);
    if (bit) r->cur |= (uint8_t)(1u << r->nb);
    r->lv += (ay - r->lv) * 0.125f;                                   /* level over the last ~8 bits         */
    if (r->lv < 0.4f * r->plev) r->low++; else r->low = 0;
    if (++r->nb == 8) {
        int i = r->nch; r->ch[r->nch++] = r->cur; r->nb = 0; r->cur = 0;
        if (i == 12) {                                                /* header complete: worth going on?    */
            int bad = 0; for (int k = 0; k <= 12; k++) bad += !ac__par(r->ch[k]);
            uint8_t e = r->ch[12] & 0x7f;
            int ok = bad <= 2 && (e == 0x02 || e == 0x03 || !ac__par(r->ch[12]));
            for (int k = 0; k <= 11 && ok; k++) { uint8_t v = r->ch[k] & 0x7f; if (ac__par(r->ch[k]) && (v < 0x20 || v > 0x7f) && !(k == 8 && (v == 0x15 || v == 0x06))) ok = 0; }
            if (!ok) { r->state = 0; r->hunt = 0; r->best = 0; return; }
        }
        if (i >= 14 && (r->ch[i - 2] == 0x83 || r->ch[i - 2] == 0x97)) { ac__finish(r); return; }   /* + BCS */
        if (r->nch >= ACARS_MAXCH) { ac__finish(r); return; }
    }
    if (r->low > 8) ac__finish(r);                                    /* the carrier went away               */
}

static void ac__start(struct acars_rx *r, uint32_t t)                 /* sync found: last sync bit at t       */
{
    /* four segment sums of 14 known bits: frequency from their rotation, phase from the last one */
    const uint32_t M = ACARS_RING - 1; float sr[4], si[4];
    for (int k = 0; k < 4; k++) sr[k] = si[k] = 0;
    for (int i = 0; i < ACARS_NP; i++) {
        uint32_t u = t - (uint32_t)((ACARS_NP - 1 - i) * r->sps);
        float s = ac__sync_bit(i) ? 1.f : -1.f;
        sr[i / 14] += s * r->yr[u & M]; si[i / 14] += s * r->yi[u & M];
    }
    float dr = 0, di = 0;
    for (int k = 0; k < 3; k++) { dr += sr[k + 1] * sr[k] + si[k + 1] * si[k]; di += si[k + 1] * sr[k] - sr[k + 1] * si[k]; }
    r->fr = ac__atan2(di, dr) / 14.f;                                 /* radians per bit                     */
    float a = 6.5f * r->fr, c = ac__cos(a), sn = ac__sin(a);          /* last segment's centre -> its end     */
    r->pr = (sr[3] * c - si[3] * sn) / 14.f; r->pi_ = (sr[3] * sn + si[3] * c) / 14.f;
    r->plev = ac__sqrt(r->pr * r->pr + r->pi_ * r->pi_);
    /* equaliser: train on the 56 known bits (target c_i P turned back by the frequency), three gentle passes; keep
     * it for this block only if it cuts the residual on those bits to < 0.6 of the flat one (10 parameters fitted to
     * 52 values lower it ~20 % by themselves): a flat channel keeps the plain matched filter, a tilted one is fixed */
    for (int m = 0; m < ACARS_EQN; m++) { r->gr[m] = m == ACARS_EQN / 2; r->gi[m] = 0; }
    r->equ = 1;
    float e0 = 0, e1 = 0;
    for (int pass = 0; pass < 4; pass++)
        for (int i = 2; i < ACARS_NP - 2; i++) {
            uint32_t u = t - (uint32_t)((ACARS_NP - 1 - i) * r->sps);
            float b = -(float)(ACARS_NP - 1 - i) * r->fr, cb = ac__cos(b), sb = ac__sin(b), s = ac__sync_bit(i) ? 1.f : -1.f;
            float tr = s * (r->pr * cb - r->pi_ * sb), ti = s * (r->pr * sb + r->pi_ * cb), yr, yi;
            ac__eq(r, u, &yr, &yi);
            if (pass == 0) { float a = r->yr[u & (ACARS_RING - 1)] - tr, c = r->yi[u & (ACARS_RING - 1)] - ti; e0 += a * a + c * c; }
            if (pass == 3) { float a = yr - tr, c = yi - ti; e1 += a * a + c * c; }
            else ac__eq_learn(r, u, yr, yi, tr, ti, ACARS_MU0);
        }
    r->equ = e1 < 0.6f * e0;
    r->state = 1; r->next = t + (uint32_t)r->sps; r->tacc = 0; r->low = 0; r->lv = r->plev;
    r->nb = 0; r->nch = 0; r->cur = 0; r->s1 = r->s2 = 0; r->sn = 0;
    r->syncs++;
}

static AC_UNUSED AC_HOT void acars_feed(struct acars_rx *r, const int16_t *x, int n)
{
    const uint32_t M = ACARS_RING - 1; const int sps = r->sps, nt = r->ntap;
    for (int j = 0; j < n; j++) {
        float v = (float)x[j] * (1.f / 32768.f);
        r->wp = (r->wp + 1) & 31;
        r->wr[r->wp] = v * r->lc[r->lop]; r->wi[r->wp] = v * r->ls[r->lop];
        if (++r->lop == sps) r->lop = 0;
        float ar = 0, ai = 0;                                         /* matched filter over the last 2T     */
        for (int k = 0; k < nt; k++) {
            int q = (r->wp - k) & 31; float a = r->wr[q], b = r->wi[q], c = r->hr[nt - 1 - k], d = r->hi[nt - 1 - k];
            ar += a * c - b * d; ai += a * d + b * c;
        }
        uint32_t t = r->n++;
        if (!r->n) r->wrapped = 1;
        r->yr[t & M] = ar; r->yi[t & M] = ai;
        while (r->state == 1 && (int32_t)(t - (r->next + (uint32_t)(2 * r->eo) + 1u)) >= 0) {   /* decide when the equaliser's and (wrap-safe: the counter wraps every 49.7 h) */
            uint32_t b = r->next; r->next += (uint32_t)sps; ac__bit(r, b);   /* timing's samples are in; catches up */
        }
        if (r->state == 1 && r->nch >= 13) continue;                  /* header passed: no new sync search   */
        if (r->n < (uint32_t)(ACARS_NP + 2) * (uint32_t)sps && !r->wrapped) continue;   /* ring not filled yet */
        /* known-pattern correlation in four segments of 14 bits S_k, joined differentially (so a tone offset of
         * some 50 Hz still syncs, and the all-ones pre-key alone does not): q = |sum S_k+1 S_k*| / (10.5 sum |Y|^2),
         * 1 on a clean sync, ~0.04 on noise */
        float en = 0, sr[4], si[4];
        for (int k = 0; k < 4; k++) {
            float cr = 0, ci = 0;
            for (int i = k * 14; i < k * 14 + 14; i++) {
                uint32_t u = (t - (uint32_t)((ACARS_NP - 1 - i) * sps)) & M;
                float a = r->yr[u], b = r->yi[u];
                if (ac__sync_bit(i)) { cr += a; ci += b; } else { cr -= a; ci -= b; }
                en += a * a + b * b;
            }
            sr[k] = cr; si[k] = ci;
        }
        float dr = 0, di = 0;
        for (int k = 0; k < 3; k++) { dr += sr[k + 1] * sr[k] + si[k + 1] * si[k]; di += si[k + 1] * sr[k] - sr[k + 1] * si[k]; }
        float q = en > 1e-30f ? ac__sqrt(dr * dr + di * di) / (en * 10.5f) : 0;
        if (r->hunt) {                                                /* keep the best of the next 4 symbols  */
            if (q > r->best) { r->best = q; r->best_n = t; }
            if (t - r->hunt0 >= 4u * (uint32_t)sps) { r->hunt = 0; r->sq = r->best; ac__start(r, r->best_n); r->best = 0; }
        } else if (q > ACARS_THR && (r->state == 0 || q > r->sq + 0.1f)) { r->hunt = 1; r->best = q; r->best_n = t; r->hunt0 = t; }
    }
}

/* ================================================================ label decoding (text level)
 * Label meanings: the public label list in All things SDR (2016), which follows ARINC 620's label table. Text formats
 * are airline- and box-specific (ARINC 620 / 702A, not public): what is decoded here is what public examples show:
 *   - downlink texts start with a 4-character message sequence number and a 6-character flight identifier
 *     (Wavecom: "MSN 0635", "FID SR6767"; the public-domain recording: "L05A" "CI5118");
 *   - OOOI labels: keywords OUT / OFF / ON / IN / ETA followed by an HHMM time (OAG, "ACARS ... Data Elements and
 *     Message Examples"), airport pairs as AAAA/BBBB;
 *   - H1: "#XXB" names the avionics source (sub-label XX, e.g. #M1B, #CFB, #DFB); fault / report texts use "//" as
 *     field separator; FMC position texts start "POSN43312W123174" = N 43 deg 31.2 min, W 123 deg 17.4 min
 *     (airframes.io acars-message-documentation, research/H1/POS.md, Sublabel_M1.md, CFB.md);
 *   - ADS-C (label B6 downlink, "A6/B6 ADS reports"): text "/<ground address>.ADS.<registration><hex>", the hex
 *     bytes carry ARINC 745 groups; group tags after the OpenSky Report 2025 (Sun, Olive, Strohmeier, Lenders,
 *     table I: 7 basic report, 9 emergency basic report, ...). The BIT LAYOUT of the basic report used below
 *     (latitude 21 bits and longitude 21 bits two's complement, 180 / 2^20 deg; altitude 16 bits x 4 ft; time stamp
 *     15 bits x 0.125 s) is NOT from a public source we could cite and has not been checked against a real report:
 *     positions from it are flagged (inf.pos == 2) and the app marks them "ADS-C?".
 */
#define ACARS_LW 58                         /* detail line buffer: 57 characters + NUL                           */
struct acars_info {
    char msn[5], flight[7];                 /* downlink message sequence number, flight identifier ("" if none) */
    char sub[3];                            /* H1 sub-label ("CF", "M1"), "" if none                             */
    const char *lname;                      /* label meaning                                                     */
    const char *body;                       /* text after MSN + flight (downlink) or the whole text              */
    char sum[48];                           /* one-line summary                                                  */
    int pos;                                /* 0 none, 1 position from the text, 2 ADS-C basic report (unverified layout) */
    int32_t lat_e5, lon_e5;                 /* degrees x 1e5, north / east positive                              */
    int32_t alt_ft; int has_alt;
};

static const char *const ac__labels[] = {
    "Q0link test", "QAOUT / fuel report", "QBOFF report", "QCON report", "QDIN / fuel report",
    "Q1departure report", "Q2ETA report", "Q3clock update", "Q4voice circuit busy", "Q5unable to deliver uplink",
    "Q6voice to data changeover", "Q7delay report", "QXintercept / unable to process",
    "H1message to / from terminal", "H2meteorological report", "H3icing report", "HFHFDL", "HXundelivered uplink",
    "5Zairline designated", "5Uweather request", "5Ycrew revision", "5Ptemporary suspension", "5Rposition report",
    "5DATIS", "51GMT uplink", "52UTC uplink", "54voice go-ahead", "57alternate position report",
    "B5position report", "A9ATIS", "A0ATS facility notification", "B0ATS facility notification",
    "A1oceanic clearance", "B1oceanic clearance request", "B2oceanic clearance readback",
    "A3departure clearance", "B3departure clearance request", "B4departure clearance readback",
    "A7free text from ATC", "B7free text to ATC", "A8departure slot", "B8departure slot request",
    "AAATC communications", "BAATC communications", "ABterminal weather", "BBterminal weather request",
    "ACpushback clearance", "BCpushback clearance request", "ADexpected taxi clearance", "BDexpected taxi request",
    "A6ADS request", "B6ADS report", "A4flight systems", "AFCPC command response", "BECPC log-on / log-off",
    "BFCPC WILCO", "7Aengine data / takeoff", "7Bcrew miscellaneous", "M2user defined", "SAmedia advisory",
    "SQsquitter", "S1VHF satellite", "S2VHF performance", "S3LRU configuration", "F3transceiver advisory",
    "EIinternet e-mail", "CBprinter busy", "CClocal / test mode", "CDprinter out of paper", "CEbuffer overrun",
    "CFinitialisation incomplete", "UPmessage acknowledgement", "RAcommand", "RBresponse", ":;transceiver auto-tune",
    "_dgeneral response (demand mode)", "00emergency report", 0 };

static AC_UNUSED const char *acars_label_name(const char *l)
{
    for (int i = 0; ac__labels[i]; i++) if (ac__labels[i][0] == l[0] && ac__labels[i][1] == l[1]) return ac__labels[i] + 2;
    if (l[0] == 'Q') return "OOOI / fuel / arrival report";
    if (l[0] == 'C' && ((l[1] >= '0' && l[1] <= '9') || l[1] == 'A')) return "cockpit printer";
    if (l[0] == '8' && l[1] >= '0' && l[1] <= '9') return "airline defined";
    return "";
}

static int ac__dig(char c) { return c >= '0' && c <= '9'; }
static int ac__up(char c) { return c >= 'A' && c <= 'Z'; }
static int ac__aln(char c) { return ac__dig(c) || ac__up(c); }
static int ac__hex(char c) { return ac__dig(c) ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; }
static char *ac__ps(char *p, const char *e, const char *s) { while (*s && p < e) *p++ = *s++; return p; }
static char *ac__pi(char *p, const char *e, int32_t v)
{
    char t[12]; int n = 0; uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0 && p < e) *p++ = '-';
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n && p < e) *p++ = t[--n];
    return p;
}
static char *ac__deg(char *p, const char *e, int32_t v, char pos, char neg)   /* 1e5 deg -> "41.978N"           */
{
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v; u = (u + 50u) / 100u;      /* 3 decimals                     */
    p = ac__pi(p, e, (int32_t)(u / 1000u));
    if (p < e) *p++ = '.';
    for (uint32_t d = 100u; d && p < e; d /= 10u) *p++ = (char)('0' + u / d % 10u);
    if (p < e) *p++ = v < 0 ? neg : pos;
    return p;
}
static int ac__num(const char *s, int n) { int v = 0; for (int i = 0; i < n; i++) { if (!ac__dig(s[i])) return -1; v = v * 10 + s[i] - '0'; } return v; }

/* "POS" + N|S ddmmm + E|W dddmmm (minutes with tenths), optional space after POS */
static int ac__pos(const char *t, int32_t *lat, int32_t *lon)
{
    for (const char *p = t; p[0] && p[1] && p[2]; p++) {
        if (p[0] != 'P' || p[1] != 'O' || p[2] != 'S') continue;
        const char *q = p + 3; if (*q == ' ') q++;
        if ((q[0] != 'N' && q[0] != 'S') || (q[6] != 'E' && q[6] != 'W')) continue;
        int a = ac__num(q + 1, 2), am = ac__num(q + 3, 3), b = ac__num(q + 7, 3), bm = ac__num(q + 10, 3);
        if (a < 0 || am < 0 || b < 0 || bm < 0 || a > 90 || am >= 600 || b > 180 || bm >= 600) continue;
        int32_t la = a * 100000 + am * 1000 / 6, lo = b * 100000 + bm * 1000 / 6;   /* tenths of minutes -> 1e5 deg */
        *lat = q[0] == 'S' ? -la : la; *lon = q[6] == 'W' ? -lo : lo;
        return 1;
    }
    return 0;
}
static uint32_t ac__bits(const uint8_t *b, int at, int n)   /* n bits MSB first from bit offset at              */
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = v << 1 | ((b[(at + i) >> 3] >> (7 - ((at + i) & 7))) & 1u);
    return v;
}
static int32_t ac__sx(uint32_t v, int n) { return (v & (1u << (n - 1))) ? (int32_t)(v | ~((1u << n) - 1u)) : (int32_t)v; }
/* ADS-C basic report from "...ADS.<reg 7><hex>"; 1 = position found (layout unverified, see above) */
static int ac__adsc(const char *t, struct acars_info *f)
{
    const char *p = t;
    for (; *p; p++) if (p[0] == '.' && p[1] == 'A' && p[2] == 'D' && p[3] == 'S' && p[4] == '.') break;
    if (!*p) return 0;
    p += 5; for (int i = 0; i < 7 && *p; i++) p++;
    uint8_t b[16]; int n = 0;
    while (n < 16 && ac__hex(p[0]) >= 0 && ac__hex(p[1]) >= 0) { b[n++] = (uint8_t)(ac__hex(p[0]) << 4 | ac__hex(p[1])); p += 2; }
    if (n < 11 || (b[0] != 7 && b[0] != 9)) return 0;
    int32_t la = ac__sx(ac__bits(b + 1, 0, 21), 21), lo = ac__sx(ac__bits(b + 1, 21, 21), 21), al = ac__sx(ac__bits(b + 1, 42, 16), 16);
    /* 180 / 2^20 deg = 0.000171661 deg; x 1e5 = 17.1661 */
    int32_t lae5 = (int32_t)((float)la * 17.16613769f), loe5 = (int32_t)((float)lo * 17.16613769f);
    if (lae5 > 9000000 || lae5 < -9000000) return 0;
    f->lat_e5 = lae5; f->lon_e5 = loe5; f->alt_ft = al * 4; f->has_alt = 1; f->pos = 2;
    return 1;
}
/* OOOI keywords: " OUT 1234" "/OFF 1234" ... -> "OUT 1234 OFF 1240" */
static char *ac__oooi(char *p, const char *e, const char *t)
{
    static const char *const K[] = { "OUT", "OFF", "ON", "IN", "ETA", 0 };
    for (int k = 0; K[k]; k++) {
        int kl = K[k][2] ? 3 : 2;
        for (const char *s = t; *s; s++) {
            if ((s != t && ac__up(s[-1])) || s[0] != K[k][0] || s[1] != K[k][1] || (kl == 3 && s[2] != K[k][2])) continue;
            const char *q = s + kl; if (*q == ' ' || *q == '/' || *q == ':') q++;
            if (ac__num(q, 4) < 0 || ac__dig(q[4]) || ac__num(q, 2) > 23 || ac__num(q + 2, 2) > 59) continue;
            if (p < e) *p++ = ' ';
            p = ac__ps(p, e, K[k]); if (p < e) *p++ = ' ';
            for (int i = 0; i < 4 && p < e; i++) *p++ = q[i];
            break;
        }
    }
    return p;
}
static AC_UNUSED void acars_info(const struct acars_msg *m, struct acars_info *f)
{
    uint8_t *z = (uint8_t *)f; for (unsigned i = 0; i < sizeof *f; i++) z[i] = 0;
    const char *t = m->text;
    f->lname = acars_label_name(m->label); f->body = t;
    if (m->down && m->len >= 10 && ac__aln(t[0]) && ac__dig(t[1]) && ac__dig(t[2]) && ac__aln(t[3])) {
        int ok = 1; for (int i = 4; i < 10; i++) if (!ac__aln(t[i]) && t[i] != ' ') ok = 0;
        if (ok) { for (int i = 0; i < 4; i++) f->msn[i] = t[i];
                  int k = 0; for (int i = 4; i < 10; i++) if (t[i] != ' ') f->flight[k++] = t[i];
                  f->body = t + 10; }
    }
    const char *b = f->body;
    if (m->label[0] == 'H' && m->label[1] == '1') {                   /* "#CFB", "- #M1B"                   */
        const char *s = b; if (s[0] == '-' && s[1] == ' ') s += 2;
        if (s[0] == '#' && ac__aln(s[1]) && ac__aln(s[2])) { f->sub[0] = s[1]; f->sub[1] = s[2]; }
    }
    if (ac__pos(b, &f->lat_e5, &f->lon_e5)) f->pos = 1;
    if (!f->pos) ac__adsc(b, f);
    /* summary */
    char *p = f->sum, *e = f->sum + sizeof f->sum - 1;
    if (f->pos) { p = ac__deg(p, e, f->lat_e5, 'N', 'S'); if (p < e) *p++ = ' '; p = ac__deg(p, e, f->lon_e5, 'E', 'W');
                  if (f->has_alt) { p = ac__ps(p, e, " "); p = ac__pi(p, e, f->alt_ft); p = ac__ps(p, e, "ft"); }
                  if (f->pos == 2) p = ac__ps(p, e, " ADS-C?"); }
    else if (m->label[0] == 'Q' && m->label[1] != '0') {             /* "KORD/KLAX" + OOOI times            */
        for (const char *q = b; q[0]; q++)
            if (q[4] == '/' && ac__up(q[0]) && ac__up(q[1]) && ac__up(q[2]) && ac__up(q[3]) && ac__up(q[5]) && ac__up(q[6]) &&
                ac__up(q[7]) && ac__up(q[8]) && (q == b || !ac__up(q[-1])) && !ac__up(q[9])) {
                for (int i = 0; i < 4; i++) *p++ = q[i];
                *p++ = '-'; for (int i = 5; i < 9; i++) *p++ = q[i];
                break;
            }
        char *q = ac__oooi(p, e, b); if (q == p && p == f->sum) p = ac__ps(p, e, f->lname); else p = q;
    }
    else if (f->sub[0]) {
        static const char *const S[] = { "M1FMC 1", "M2FMC 2", "M3FMC 3", "CFfault / maintenance", "DFflight data (DFDAU)", 0 };
        p = ac__ps(p, e, "#"); p = ac__ps(p, e, f->sub); p = ac__ps(p, e, " ");
        const char *nm = 0; for (int i = 0; S[i]; i++) if (S[i][0] == f->sub[0] && S[i][1] == f->sub[1]) nm = S[i] + 2;
        if (nm) p = ac__ps(p, e, nm);
        else { const char *s = b; while (*s && *s != '#') s++; if (*s) s += 4; for (int i = 0; s[i] && i < 24 && p < e; i++) *p++ = s[i] < ' ' ? ' ' : s[i]; }
    } else if (!m->len) p = ac__ps(p, e, f->lname[0] ? f->lname : "(no text)");
    else { const char *s = b; while (*s == ' ' || *s == '\r' || *s == '\n') s++;
           for (int i = 0; s[i] && p < e && i < 40; i++) *p++ = s[i] < ' ' ? ' ' : s[i]; }
    *p = 0;
}
/* distance (km) and bearing (deg) from (la1, lo1) to (la2, lo2), 1e5 degrees; local flat-earth, fine to ~1000 km */
static AC_UNUSED void acars_dist(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, int *km, int *deg)
{
    const float D = 1.74532925e-7f;                                 /* 1e5 deg -> rad                     */
    float dlo = (float)(lo2 - lo1); if (dlo > 18000000.f) dlo -= 36000000.f; if (dlo < -18000000.f) dlo += 36000000.f;
    float x = dlo * D * ac__cos((float)(la1 + la2) * 0.5f * D), y = (float)(la2 - la1) * D;
    *km = (int)(6371.f * ac__sqrt(x * x + y * y) + 0.5f);
    int b = (int)(ac__atan2(x, y) * 57.2957795f + 0.5f); if (b < 0) b += 360; if (b >= 360) b -= 360;
    *deg = b;
}
/* detail lines (each < ACARS_LW): header fields, decoded fields, then the text wrapped ("//" breaks a line in H1) */
static AC_UNUSED int acars_detail(const struct acars_msg *m, const struct acars_info *f, char L[][ACARS_LW], int max)
{
    int n = 0; char *p, *e;
#define AC_LINE() (p = L[n], e = L[n] + ACARS_LW - 1)
#define AC_END() do { *p = 0; n++; } while (0)
    if (n < max) { AC_LINE(); p = ac__ps(p, e, "REG "); p = ac__ps(p, e, m->addr[0] ? m->addr : "-");
                   if (f->flight[0]) { p = ac__ps(p, e, "  FLT "); p = ac__ps(p, e, f->flight); }
                   if (f->msn[0]) { p = ac__ps(p, e, "  MSN "); p = ac__ps(p, e, f->msn); }
                   p = ac__ps(p, e, m->down ? "  down" : "  up"); AC_END(); }
    if (n < max) { AC_LINE(); p = ac__ps(p, e, "LABEL "); p = ac__ps(p, e, m->label); if (f->sub[0]) { p = ac__ps(p, e, " #"); p = ac__ps(p, e, f->sub); }
                   if (f->lname[0]) { p = ac__ps(p, e, " "); p = ac__ps(p, e, f->lname); } AC_END(); }
    if (n < max) { AC_LINE(); p = ac__ps(p, e, "MODE "); if (p < e) *p++ = m->mode; p = ac__ps(p, e, "  BLK "); if (p < e) *p++ = m->blk;
                   p = ac__ps(p, e, "  ACK "); if (m->ack == 0x15) p = ac__ps(p, e, "NAK"); else if (p < e) *p++ = m->ack;
                   p = ac__ps(p, e, "  SNR "); p = ac__pi(p, e, m->snr_db); p = ac__ps(p, e, " dB");
                   if (m->fixed) { p = ac__ps(p, e, "  fixed "); p = ac__pi(p, e, m->fixed); }
                   if (m->more) p = ac__ps(p, e, "  (more)");
                   AC_END(); }
    if (n < max && f->sum[0]) { AC_LINE(); p = ac__ps(p, e, "> "); p = ac__ps(p, e, f->sum); AC_END(); }
    /* text (downlinks: after MSN + flight), wrapped; CR LF break lines; "//" record separators show as " / " */
    const char *s = f->body;
    while (*s && n < max) {
        AC_LINE();
        while (*s && p < e) {
            if (*s == '\r' || *s == '\n') { s++; if (*s == '\n') s++; break; }
            if (s[0] == '/' && s[1] == '/') { if (p + 3 > e) break; s += 2; *p++ = ' '; *p++ = '/'; *p++ = ' '; continue; }
            *p++ = *s++;
        }
        AC_END();
    }
#undef AC_LINE
#undef AC_END
    return n;
}

#endif /* APP_ACARS_RX_H */
