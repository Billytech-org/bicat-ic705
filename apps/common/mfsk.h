/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: "MFSK16 Technical Specification" rev 1.2, M. Greenman ZL1BPU, 2000 (qsl.net/zl1bpu/MFSK/tech.htm:
 * B.1 16 tones 15.625 Bd, C.1 / C.5 continuous-phase tones spaced at the baud rate, C.9 FEC + interleaver, C.10
 * IZ8BLY Varicode, C.12 start / end, C.13 Gray weighting, D.1 / D.2 FFT demodulation and soft decisions); "DominoEX
 * Technical Information", M. Greenman ZL1BPU (qsl.net/zl1bpu/MFSK/Technical.htm: IFK+ - 18 tones, each tone =
 * previous + 2 + nibble mod 18; speeds from 8000 / 11025 / 16000 / 22050 samples per second with 1024 samples per
 * symbol, 2048 and double tone spacing for 8 Bd and below; nibble varicode with initial / continuation nibbles;
 * THOR = the MFSK16 binary varicode, K = 7 FEC and interleaver over IFK+); the FEC coder and diagonal interleaver
 * notes of IZ8BLY / ZL1BPU (conv7.h); the varicode tables (vcode.h).
 * Stream framing (preamble length, the start and end characters, the idle character, the flush) and the
 * tone-number convention (tone = Gray code of the bits, the published table read the other way) are taken from the
 * B-BIT golden TX data (tests/golden/bbit/<mode>/tx), the documents leave them open.
 *
 * MFSK16 / MFSK32, DominoEX 4 5 8 11 16 22 and THOR 4 5 8 11 16 22, receive and transmit. Header-only, freestanding.
 *   RX: struct mf_rx R; mf_rx_init(&R, kind, speed, hz); mf_rx_feed(&R, s, n, put, ctx); R.hz (AFC), R.dcd, R.sig
 *   TX: struct mf_tx T; mf_tx_init(&T, kind, speed, hz); mf_tx_put / mf_tx_finish; mf_tx_audio(&T, buf, max) until 0;
 *       mf_tx_tone(&T) = the tone stream alone (host tests), -1 at the end.
 * Tones: n tones centred on hz, tone 0 lowest. Receiver: front end mt.h (rectangular one-symbol window = the matched
 * filter of a hard-keyed tone, 8 spectra per symbol), symbol timing from the hop where the energy is most
 * concentrated in one tone, tone grid from the long-term spectrum (the tone comb with the strongest inside and the
 * weakest outside edges, +-25 Hz), soft bits by max-log, Viterbi, squelch before and after each character.
 */
#ifndef APP_MFSK_H
#define APP_MFSK_H
#include "mt.h"
#include "conv7.h"
#include "vcode.h"

enum { MF_MFSK, MF_DEX, MF_THOR };
#define MF_H 8                                        /* spectra per symbol                                           */
#define MF_EXT 4                                      /* extra tone positions each side of the tone set (IFK)         */
#define MF_TXQ 256
#define MF_IDLE 256                                   /* DominoEX idle: the reserved code 6,15,9 (golden TX data)      */

struct mf_mode { int ntones, d, nfft, spacing; float ns, baud; };  /* ns = samples per symbol at 8 kHz              */
static void mf_mode(int kind, int speed, struct mf_mode *m)
{
    m->ntones = kind == MF_MFSK ? 16 : 18; m->spacing = 1; m->nfft = 512;
    if (kind == MF_MFSK) { m->baud = speed == 32 ? 31.25f : 15.625f; m->d = 4; m->nfft = speed == 32 ? 256 : 512; }
    else switch (speed) {                             /* 1024 or 2048 samples at 8000 / 11025 / 16000 / 22050 Hz   */
    case 4:  m->baud = 8000.f / 2048.f;  m->d = 16; m->spacing = 2; break;
    case 5:  m->baud = 11025.f / 2048.f; m->d = 16; m->spacing = 2; break;
    case 8:  m->baud = 16000.f / 2048.f; m->d = 8; m->spacing = 2; break;
    case 11: m->baud = 11025.f / 1024.f; m->d = 8; break;
    case 22: m->baud = 22050.f / 1024.f; m->d = 4; break;
    default: m->baud = 16000.f / 1024.f; m->d = 4; break;   /* 16                                                  */
    }
    m->ns = 8000.f / m->baud;
}
static int mf_igray(int x) { int y = 0; while (x) { y ^= x; x >>= 1; } return y; }

/* ------------------------------------------------------------------------------------------------ receive */
struct mf_rx {
    int kind, nt, il, j, lock, held, tp, shut, skip;
    float hz, hz0, dt, binhz, f0, f0n, rng, dcd_f, tc, cr, ci;
    int tap, tap2, ns, kp; uint8_t qh[128], th[128];        /* previous strongest tone / bin; squelch figures per symbol */
    int dcd, sig;
    float q[MF_H];                                    /* timing: concentration per hop after the symbol             */
    float avg[MT_BMAX];                               /* long-term spectrum                                          */
    float eg[32];                                     /* this symbol's tone energies (MF_EXT positions each side)    */
    struct c7_il I; struct c7_vit V;
    uint32_t acc; int z, dn, dv;                      /* varicode framing (MFSK, THOR); DominoEX nibbles             */
    uint8_t dq[16];                                   /* DominoEX: nibbles waiting for the squelch after them      */
    struct mt_fe fe;
};
MD_UNUSED static void mf_rx_set_hz(struct mf_rx *r, float hz)
{
    r->hz0 = hz; r->hz = hz; mt_fe_set_hz(&r->fe, hz); r->f0 = r->f0n; r->lock = 0;
    for (int k = 0; k < r->fe.nb; k++) r->avg[k] = 0;
}
static void mf_rx_init(struct mf_rx *r, int kind, int speed, float hz)
{
    char *c = (char *)r; for (unsigned i = 0; i < sizeof *r; i++) c[i] = 0;
    struct mf_mode m; mf_mode(kind, speed, &m);
    r->kind = kind; r->nt = m.ntones; r->il = 10;
    float fs2 = 8000.f / (float)m.d, ns2 = m.ns / (float)m.d, baud = 8000.f / m.ns;
    r->binhz = fs2 / (float)m.nfft; r->dt = baud * (float)m.spacing / r->binhz;
    r->rng = 25.f / r->binhz;                         /* grid search +-25 Hz                                         */
    float span = (float)(r->nt - 1 + 2 * MF_EXT) * r->dt + 2.f * r->rng + 4.f;
    int nb = (int)span; if (nb > MT_BMAX) { r->rng -= (float)(nb - MT_BMAX) * 0.5f; nb = MT_BMAX; }
    int b0 = -(nb / 2);
    r->f0n = -(float)(r->nt - 1) * 0.5f * r->dt - (float)b0;   /* tone 0 at hz - (nt - 1) / 2 tones, in band bins  */
    r->f0 = r->f0n;
    mt_fe_init(&r->fe, hz, m.d, (int)(ns2 + 0.5f), m.nfft, ns2 / (float)MF_H, 0, b0, nb);
    r->hz0 = r->hz = hz;
    c7_il_init(&r->I); c7_vit_init(&r->V);
}
static inline float mf__e(const struct mf_rx *r, const float *e, float pos)
{
    int k = (int)(pos + 0.5f);
    return k < 0 || k >= r->fe.nb ? 0 : e[k];
}
/* the tone grid. Fraction of a tone: circular mean of where the strongest bin sits between grid positions (fast).
 * Whole tones: the comb over the long-term spectrum with the strongest inside and the weakest two outside
 * positions, among the positions with that fraction within +-25 Hz (only matters for MFSK's absolute tones). */
static void mf__track(struct mf_rx *r)
{
    const float *e = r->fe.e; int nb = r->fe.nb;
    float a = r->lock ? 1.f / 32.f : 1.f / 8.f;
    for (int k = 0; k < nb; k++) r->avg[k] += (e[k] - r->avg[k]) * a;
    if (!r->lock) a = 0.3f;                           /* the fraction settles within a few symbols                 */
    int kp = 1; for (int k = 2; k < nb - 1; k++) if (e[k] > e[kp]) kp = k;
    float y0 = e[kp - 1], y1 = e[kp], y2 = e[kp + 1], dn = y0 - 2.f * y1 + y2;
    float pk = (float)kp + (dn < 0 ? 0.5f * (y0 - y2) / dn : 0);      /* parabolic peak                         */
    r->kp = kp;
    float ph = MD_2PI * (pk - r->f0n) / r->dt;
    r->cr += (md_cos(ph) - r->cr) * a; r->ci += (md_sin(ph) - r->ci) * a;
    float fr = md_atan2(r->ci, r->cr) / MD_2PI * r->dt;            /* offset of the grid, -dt/2 .. dt/2          */
    float best = -1e30f, bf = r->f0n + fr;
    if (r->kind != MF_MFSK) { r->f0 = bf; r->hz = r->hz0 + fr * r->binhz; return; }   /* IFK+: the fraction only */
    for (int k = -4; k <= 4; k++) {
        float f = r->f0n + fr + (float)k * r->dt;
        if (r->held && (f - r->f0 > 0.5f * r->dt || r->f0 - f > 0.5f * r->dt)) continue;   /* signal: whole tones held */
        if (f < r->f0n - r->rng - 0.5f * r->dt || f > r->f0n + r->rng + 0.5f * r->dt) continue;
        float sm = 0;
        for (int t = 0; t < r->nt; t++) sm += mf__e(r, r->avg, f + (float)t * r->dt);
        sm -= (float)r->nt * 0.5f * (mf__e(r, r->avg, f - r->dt) + mf__e(r, r->avg, f + (float)r->nt * r->dt));
        if (sm > best) { best = sm; bf = f; }
    }
    /* MFSK starts on the lowest tone: a steady tone that stands out is tone 0 */
    if (r->kind == MF_MFSK && !r->lock && r->tc == 0 && r->dcd_f > 6.f && pk - r->f0n > -r->rng - 0.5f * r->dt && pk - r->f0n < r->rng + 0.5f * r->dt)
        for (int k = -4; k <= 4; k++) { float f = r->f0n + fr + (float)k * r->dt; if (f - pk < 0.5f * r->dt && pk - f < 0.5f * r->dt) { bf = f; r->held = 1; } }
    if (r->lock) r->held = 1;
    if (r->dcd_f < 4.f) r->held = 0;                  /* the signal has gone: search again                         */
    r->f0 = bf;
    r->hz = r->hz0 + (r->f0 - r->f0n) * r->binhz;
}
/* character out, MFSK / THOR binary varicode: a 1 after two or more 0s starts the next character */
static void mf__bit(struct mf_rx *r, int b, void (*put)(void *, int), void *ctx)
{
    if (b) {
        if (r->z >= 2 && r->acc) {
            int ch = vc_mfsk_char(r->acc >> 2);
            if (ch == '\r' || ch == '\n' || (ch >= 32 && ch < 127)) put(ctx, ch);
            r->acc = 0;
        }
        if (r->z >= 2 || r->acc) r->acc = r->acc << 1 | 1u;
        r->z = 0;
    } else { r->z++; if (r->acc) r->acc <<= 1; }
    if (r->acc >= 1u << 14) r->acc = 0;               /* too long: not a character                                   */
}
static void mf__nib(struct mf_rx *r, int n, void (*put)(void *, int), void *ctx)
{
    if (n < 8 && r->dn) {
        int ch = vc_dex_char(r->dn << 12 | r->dv);
        if (ch == '\r' || ch == '\n' || (ch >= 32 && ch < 127)) put(ctx, ch);
        r->dn = 0; r->dv = 0;
    }
    if (n >= 8 && !r->dn) return;                     /* continuation without a start                                */
    if (r->dn < 3) { r->dv |= n << (4 * (2 - r->dn)); r->dn++; } else { r->dn = 0; r->dv = 0; }
}
/* squelch: per symbol how far the strongest tone stands out (0 for an invalid IFK+ step) and whether the peak moved;
 * a symbol passes when the mean over MF_W symbols each side is a signal (and, MFSK, the tones changed: no carrier) */
#define MF_W 6
#ifndef MF_Q
#define MF_Q 48                                       /* squelch: mean strongest-tone / mean ratio x 10 */
#endif
static int mf__open(const struct mf_rx *r, int i)
{
    int qb = 0, qa = 0, t = 0, nb = 0;                /* before and after the symbol, each half on its own          */
    for (int k = 0; k <= MF_W; k++) {
        int b = r->qh[(i - k) & 127]; qb += b; nb += b > 20; qa += r->qh[(i + k) & 127];
        t += r->th[(i - k) & 127] + r->th[(i + k) & 127];
    }
    return qb > MF_Q * (MF_W + 1) && nb >= MF_W && qa > MF_Q * (MF_W + 1) && (r->kind != MF_MFSK || t > MF_W + 1);
}
MD_HOT static void mf__symbol(struct mf_rx *r, void (*put)(void *, int), void *ctx)
{
    const float *e = r->fe.e;
    mf__track(r);
    int ne = r->nt + 2 * MF_EXT; float mean = 1e-12f, mx = 0;
    for (int t = 0; t < ne; t++) r->eg[t] = mf__e(r, e, r->f0 + (float)(t - MF_EXT) * r->dt);
    int ta = 0; for (int t = 1; t < ne; t++) if (r->eg[t] > r->eg[ta]) ta = t;
    for (int t = 0; t < r->nt; t++) { float v = r->eg[t + MF_EXT]; mean += v; if (v > mx) mx = v; }
    mean /= (float)r->nt;
    float s[4], g = 1.f / mean, qv = mx * g;          /* squelch: how much the strongest tone stands out           */
    int bn = 0;
    if (r->kind == MF_MFSK) {
        for (int b = 0; b < 4; b++) {
            float m1 = 0, m0 = 0;
            for (int t = 0; t < 16; t++) { float v = r->eg[t + MF_EXT]; if (mf_igray(t) & (8 >> b)) { if (v > m1) m1 = v; } else if (v > m0) m0 = v; }
            s[b] = (m1 - m0) * g;
        }
    } else {                                          /* IFK+: candidates relative to the previous tone              */
        float m[16]; int pos[16], tp = r->tp;
        for (int n = 0; n < 16; n++) {
            int c1 = tp + 2 + n, c2 = c1 - 18; float v1 = -1, v2 = -1;
            if (c1 >= -MF_EXT && c1 < r->nt + MF_EXT) v1 = r->eg[c1 + MF_EXT];
            if (c2 >= -MF_EXT && c2 < r->nt + MF_EXT) v2 = r->eg[c2 + MF_EXT];
            if (v1 >= v2) { m[n] = v1; pos[n] = c1; } else { m[n] = v2; pos[n] = c2; }
        }
        for (int n = 1; n < 16; n++) if (m[n] > m[bn]) bn = n;
        /* the strongest bin did not move a valid IFK+ step (a carrier stays put): not this mode */
        float st = (float)(r->kp - r->tap) / r->dt; int dd = ((int)(st + (st < 0 ? -0.5f : 0.5f)) - 2) % 18;
        if (dd < 0) dd += 18;
        if (dd >= 16) qv = 0;
        r->tap = r->kp;
        r->tp = pos[bn];
        for (int b = 0; b < 4; b++) {
            float m1 = 0, m0 = 0;
            for (int n = 0; n < 16; n++) { if (n & (8 >> b)) { if (m[n] > m1) m1 = m[n]; } else if (m[n] > m0) m0 = m[n]; }
            s[b] = (m1 - m0) * g;
        }
    }
    int kp = r->kp; r->tc = (float)(kp - r->tap2 > r->dt * 0.5f || r->tap2 - kp > r->dt * 0.5f); r->tap2 = kp;
    r->dcd_f += (qv - r->dcd_f) * 0.25f;
    r->qh[r->ns & 127] = (uint8_t)(qv * 10.f > 255.f ? 255.f : qv * 10.f); r->th[r->ns & 127] = (uint8_t)r->tc;
    r->ns++;
    r->sig = mf__open(r, r->ns - 1 - MF_W);
    r->lock = r->sig;
    r->dcd = (int)((r->dcd_f - 3.5f) * 15.f); if (r->dcd < 0) r->dcd = 0; if (r->dcd > 99) r->dcd = 99;
    if (r->kind == MF_DEX) {                          /* the nibble waits MF_W symbols for the squelch after it    */
        int x = r->dq[(r->ns - 1 - MF_W) & 15]; r->dq[(r->ns - 1) & 15] = (uint8_t)bn;
        if (r->ns > MF_W && r->sig) {
            if (r->shut > 2 * MF_W) r->skip = 1;      /* a new transmission: its first character came off the noise */
            r->shut = 0;
            if (r->skip && x < 8 && r->dn) { r->skip = 0; r->dn = 0; r->dv = 0; }
            mf__nib(r, x, put, ctx);
        } else { r->dn = 0; r->dv = 0; r->shut++; }
        return;
    }
    for (int b = 0; b < 4; b++) s[b] = md_clamp(s[b], -16.f, 16.f);
    if (!c7_il_rx(&r->I, r->il, s)) return;
    for (int k = 0; k < 2; k++) {
        int bit = c7_vit_step(&r->V, s[2 * k], s[2 * k + 1]);
        if (bit < 0) continue;
        /* the bit left the channel 3 L + C7_DEPTH / 2 symbols ago: the squelch then, and a little before and after */
        int i = r->ns - 1 - 3 * r->il - C7_DEPTH / 2;
        if (i > MF_W && mf__open(r, i)) mf__bit(r, bit, put, ctx);
        else { r->acc = 0; r->z = 0; }
    }
}
static void mf_rx_feed(struct mf_rx *r, const int16_t *a, int n, void (*put)(void *, int), void *ctx)
{
    for (int i = 0; i < n; i++) {
        if (!mt_fe_push(&r->fe, a[i])) continue;
        if (r->j < 0) { r->j = 0; continue; }         /* timing moved a hop later                                     */
        /* timing: how much of the energy on the tone positions sits in the strongest one */
        const float *e = r->fe.e; float sum = 1e-12f, mx = 0;
        for (int t = 0; t < r->nt; t++) { float v = mf__e(r, e, r->f0 + (float)t * r->dt); sum += v; if (v > mx) mx = v; }
        r->q[r->j] += (mx / sum - r->q[r->j]) * 0.08f;
        if (r->j == 0) mf__symbol(r, put, ctx);
        if (++r->j >= MF_H) {
            r->j = 0;
            float c = r->q[0], late = r->q[1], early = r->q[MF_H - 1];
            if (late > c * 1.02f && late >= early) {   /* the symbol centre is a hop later: wait one more hop      */
                r->j = -1; float t0 = r->q[0]; for (int k = 0; k < MF_H - 1; k++) r->q[k] = r->q[k + 1]; r->q[MF_H - 1] = t0;
            } else if (early > c * 1.02f) {           /* a hop earlier: this hop is the symbol                      */
                float t0 = r->q[MF_H - 1]; for (int k = MF_H - 1; k > 0; k--) r->q[k] = r->q[k - 1]; r->q[0] = t0;
                r->j = 1; mf__symbol(r, put, ctx);
            }
        }
    }
}

/* ------------------------------------------------------------------------------------------------ transmit */
struct mf_tx {
    int kind, nt, stage, cnt, done, sent, il, prev, half, endn;
    float hz, dhz, ns, pos, ph, amp;
    char q[MF_TXQ]; int qh, qt, fin, cr;
    uint32_t code; int left, gap;                     /* binary varicode: bits left, then the "00"                    */
    int nib[3], nn, ni;                               /* DominoEX: nibbles of the character being sent                */
    int bits[2], nbits;
    struct c7_enc E; struct c7_il I;
    int tone, tleft, scnt;
};
static void mf_tx_init(struct mf_tx *t, int kind, int speed, float hz)
{
    char *c = (char *)t; for (unsigned i = 0; i < sizeof *t; i++) c[i] = 0;
    struct mf_mode m; mf_mode(kind, speed, &m);
    t->kind = kind; t->nt = m.ntones; t->ns = m.ns; t->hz = hz; t->il = 10; t->amp = 0.8f;
    t->dhz = 8000.f / m.ns * (float)m.spacing;
    c7_il_init(&t->I); t->tone = -1;
}
static int mf_tx_put(struct mf_tx *t, int c)
{
    int n = (t->qt + 1) % MF_TXQ; if (n == t->qh) return 0;
    t->q[t->qt] = (char)c; t->qt = n; return 1;
}
static void mf_tx_finish(struct mf_tx *t) { t->fin = 1; }
/* the character stream: start characters, the text (newline = CR LF), idle while waiting, end characters, tail.
 * stage 0 start, 1 text, 2 end, 3 tail, 4 done. -1 = nothing more. */
static int mf__char(struct mf_tx *t)
{
    static const char ST_BIN[] = { 0, '\r', 2, '\r' }, ST_DEX[] = { (char)0, '\r', 2, '\r' }, END[] = { '\r', 4, '\r' };
    for (;;) {
        if (t->stage == 0) {
            int n = t->kind == MF_MFSK ? 3 : 4;      /* MFSK: CR STX CR; THOR: NUL CR STX CR; DominoEX: idle CR STX CR */
            if (t->cnt < n) {
                int k = t->cnt++, c = t->kind == MF_MFSK ? ST_BIN[k + 1] : t->kind == MF_THOR ? ST_BIN[k] : ST_DEX[k];
                return t->kind == MF_DEX && k == 0 ? MF_IDLE : c;
            }
            t->stage = 1; t->cnt = 0;
        }
        if (t->stage == 1) {
            if (t->cr) { t->cr = 0; return '\n'; }
            if (t->qh != t->qt) {
                int c = (unsigned char)t->q[t->qh]; t->qh = (t->qh + 1) % MF_TXQ; t->sent++;
                if (c == '\n') { t->cr = 1; c = '\r'; }
                return c;
            }
            if (!t->fin) return t->kind == MF_DEX ? MF_IDLE : 0;
            t->stage = 2; t->cnt = 0;
        }
        if (t->stage == 2) { if (t->cnt < 3) return END[t->cnt++]; t->stage = 3; t->cnt = 0; }
        if (t->stage == 3) {                          /* THOR: 8 NUL, DominoEX: 8 idle; MFSK: bit-level tail      */
            if (t->kind != MF_MFSK && t->cnt < 8) { t->cnt++; return t->kind == MF_DEX ? MF_IDLE : 0; }
            if (t->kind != MF_MFSK) t->stage = 4;
            return -1;
        }
        return -1;
    }
}
/* data bits (MFSK, THOR): 35 / 32 zeros, then the characters' varicode + "00"; MFSK ends with a 1 and 106 zeros */
static int mf__bitsrc(struct mf_tx *t)
{
    for (;;) {
        if (t->half < (t->kind == MF_MFSK ? 35 : 32)) { t->half++; return 0; }
        if (t->left) { t->left--; return (int)(t->code >> t->left) & 1; }
        if (t->gap) { t->gap--; return 0; }
        if (t->stage == 3 && t->kind == MF_MFSK) {
            if (t->endn == 0) { t->endn = 1; return 1; }
            if (t->endn <= 106) { t->endn++; return 0; }
            t->stage = 4; return -1;
        }
        int c = mf__char(t);
        if (c < 0) { if (t->kind == MF_MFSK && t->stage == 3) continue; return -1; }
        t->code = vc_mfsk_code(c); t->left = vc_mfsk_len(t->code); t->gap = 2;
    }
}
static int mf_tx_tone(struct mf_tx *t)
{
    if (t->done) return -1;
    int nib;
    if (t->kind == MF_DEX) {
        if (t->ni >= t->nn) {
            int c = mf__char(t);
            if (c < 0) { t->done = 1; return -1; }
            int v = c == MF_IDLE ? (3 << 12 | 6 << 8 | 15 << 4 | 9) : vc_dex(c);
            t->nn = v >> 12; t->ni = 0;
            for (int k = 0; k < 3; k++) t->nib[k] = (v >> (8 - 4 * k)) & 15;
        }
        nib = t->nib[t->ni++];
    } else {
        int b0 = mf__bitsrc(t), b1 = b0 < 0 ? -1 : mf__bitsrc(t);
        if (b0 < 0 || (b1 < 0 && t->kind == MF_THOR)) { t->done = 1; return -1; }
        if (b1 < 0) b1 = 0;                           /* MFSK: an odd bit at the end is padded                       */
        nib = c7_enc(&t->E, b0) << 2 | c7_enc(&t->E, b1);
        nib = c7_il_tx(&t->I, t->il, nib);
        if (t->kind == MF_MFSK) return nib ^ (nib >> 1);   /* tone = Gray code of the four bits                       */
    }
    t->prev = (t->prev + 2 + nib) % 18;               /* IFK+                                                         */
    return t->prev;
}
static int mf_tx_audio(struct mf_tx *t, int16_t *out, int max)
{
    int n = 0;
    while (n < max) {
        if (t->tleft <= 0) {
            int k = mf_tx_tone(t);
            if (k < 0) break;
            t->tone = k; t->pos += t->ns; int e = (int)(t->pos + 0.5f); t->tleft = e - t->scnt; t->scnt = e;
        }
        float f = t->hz + ((float)t->tone - (float)(t->nt - 1) * 0.5f) * t->dhz;
        t->ph += MD_2PI * f / 8000.f; if (t->ph > MD_PI) t->ph -= MD_2PI;
        out[n++] = (int16_t)(md_sin(t->ph) * t->amp * 32767.f);
        t->tleft--;
    }
    return n;
}
#endif
