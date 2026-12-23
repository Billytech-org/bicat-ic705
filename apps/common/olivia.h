/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: "The Draft Specification For The Olivia HF Transmission System", P. Jalocha SP9VRC (ARRL,
 * arrl.org/olivia: MFSK layer - tones spaced BW / tones, symbol = 1 / spacing, smoothly shaped over two symbol times,
 * random +-90 degree phase steps, Gray-coded tone numbers; FEC layer - 64-symbol blocks, one bit of each symbol per
 * character, 7-bit characters as 64-bit Walsh functions, bit interleaving "1st bit of the 1st symbol, 2nd bit of the
 * 2nd symbol...", scrambling with 0xE257E6D0291574EC rotated by 13 bits per character); Contestia as described by
 * F6CTE for MULTIPSK (f1ult.pages-perso.free.fr/DIGIMODES/MULTIPSK/contestia_rttym_en.htm: 32-symbol blocks,
 * scrambling 0xEDB88320 rotated by 5, 6-bit characters 0 idle, ' ' 59, CR 60, '!'..'Z' 1..58, small letters as
 * capitals) and Wikipedia "Olivia MFSK" (Contestia section, UT2UZ 2005); the fast Walsh-Hadamard transform (Ahmed &
 * Rao, "Orthogonal Transforms for Digital Signal Processing", 1975).
 * From the B-BIT golden TX data (not in the documents): the bit order (bit 0 = the first bit, the code's bit k for
 * symbol k), the Walsh polarity (the row is sent "1 = +" when the character has odd parity), Gray as tone = g(bits),
 * the block framing (two idle blocks, the text, a NUL, padding, one idle block).
 *
 * Olivia and Contestia, T tones (4 8 16 32) in BW Hz (250 500 1000), receive and transmit. Header-only.
 *   RX: struct ol_rx R (~37 KB: in the app heap); ol_rx_init(&R, contestia, tones, bw, hz); ol_rx_feed(&R, s, n,
 *       put, ctx); R.hz, R.lock, R.dcd.   TX: struct ol_tx; ol_tx_init / put / finish / audio; ol_tx_tone (tests).
 * Receiver: four spectra per symbol (Hann window over two symbols, bins a quarter tone apart), soft bits by max-log
 * for every timing phase and every frequency offset (+-2.5 tones), a block decoded at every symbol for every
 * candidate (fast Walsh-Hadamard transform of each character), the block start found as the candidate whose
 * characters correlate best with Walsh functions (local maximum over half a block each side), then held (lock).
 */
#ifndef APP_OLIVIA_H
#define APP_OLIVIA_H
#include "mt.h"

#define OL_M 10                                       /* frequency search +-M bins (a quarter tone each)           */
#define OL_NO (2 * OL_M + 1)
#define OL_BMAX 5
#define OL_HIST 256                                   /* hops kept for lock tracking (4 x 64)                      */
#define OL_AHIST 512                                  /* hops kept for the block search: two Olivia blocks         */
#define OL_TXQ 256

static inline int ol__par(uint32_t v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return (int)(v & 1u); }
static inline int ol__igray(int x) { int y = 0; while (x) { y ^= x; x >>= 1; } return y; }
static inline int ol__code(int cont, int k) { return cont ? (int)((0xEDB88320u >> k) & 1u) : (int)((k < 32 ? 0x291574ECu >> k : 0xE257E6D0u >> (k - 32)) & 1u); }
static inline int ol__bits(int tones) { int b = 0; while ((1 << b) < tones) b++; return b; }

/* character <-> code (Contestia: 6 bits) */
static int ol_enc_char(int cont, int c)
{
    if (!cont) return c & 127;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c == ' ') return 59;
    if (c == '\r' || c == '\n') return 60;
    if (c >= 33 && c <= 90) return c - 32;
    return -1;
}
static int ol_dec_char(int cont, int v)
{
    if (!cont) return v;
    if (v == 59) return ' ';
    if (v == 60) return '\n';
    if (v >= 1 && v <= 58) return v + 32;
    return 0;
}

/* ------------------------------------------------------------------------------------------------ transmit */
struct ol_tx {
    int cont, nt, nb, bs, ns, shift, rev, stage, cnt, done, fin, sent, lf;
    float hz, dhz, amp, pa, fa, pb, fb, ab;           /* previous symbol (a) fading out, current (b) fading in       */
    uint32_t rnd;
    uint8_t blk[64]; int bp;
    char q[OL_TXQ]; int qh, qt;
    int tone, pos;
};
static void ol_tx_init(struct ol_tx *t, int cont, int tones, int bw, float hz)
{
    char *c = (char *)t; for (unsigned i = 0; i < sizeof *t; i++) c[i] = 0;
    t->cont = cont; t->nt = tones; t->nb = ol__bits(tones); t->bs = cont ? 32 : 64; t->shift = cont ? 5 : 13;
    t->dhz = (float)bw / (float)tones; t->ns = (int)(8000.f / t->dhz + 0.5f); t->hz = hz; t->amp = 0.8f;
    t->bp = t->bs; t->rnd = 0x1234567u; t->tone = -1;
}
MD_UNUSED static int ol_first_bin(const struct ol_tx *t) { return (int)((t->hz - t->dhz * (float)t->nt * 0.5f + t->dhz * 0.5f) * 4.f * (float)t->ns / 8000.f + 0.5f); }
static int ol_tx_put(struct ol_tx *t, int c)
{
    int n = (t->qt + 1) % OL_TXQ; if (n == t->qh) return 0;
    t->q[t->qt] = (char)c; t->qt = n; return 1;
}
static void ol_tx_finish(struct ol_tx *t) { t->fin = 1; }
static void ol__block(struct ol_tx *t, const int *ch)
{
    for (int k = 0; k < t->bs; k++) t->blk[k] = 0;
    for (int i = 0; i < t->nb; i++) {
        int c = ch[i], m = c & (t->bs - 1), pos = ol__par((uint32_t)c);   /* odd parity: the row as it is         */
        for (int k = 0; k < t->bs; k++) {
            int bit = (ol__par((uint32_t)(m & k)) == 0) == pos;              /* + -> 1                                */
            bit ^= ol__code(t->cont, (k + t->shift * i) % t->bs);
            if (bit) t->blk[k] |= (uint8_t)(1 << ((i + k) % t->nb));
        }
    }
    for (int k = 0; k < t->bs; k++) { int g = t->blk[k] ^ (t->blk[k] >> 1); t->blk[k] = (uint8_t)g; }
    t->bp = 0;
}
/* block framing: 2 idle blocks, text blocks (newline = CR LF; Contestia CR), at the end the rest + NUL padded, 1 idle */
static int ol_tx_tone(struct ol_tx *t)
{
    if (t->bp >= t->bs) {
        int ch[OL_BMAX] = { 0 }, n = 0;
        if (t->stage == 0) { if (++t->cnt >= 2) t->stage = 1; }
        else if (t->stage == 1) {
            int avail = (t->qt - t->qh + OL_TXQ) % OL_TXQ + t->lf;
            if (avail < t->nb && t->fin) t->stage = 2;
            while (n < t->nb) {
                int c;
                if (t->lf) { t->lf = 0; c = '\n'; }
                else if (t->qh != t->qt) { c = (unsigned char)t->q[t->qh]; t->qh = (t->qh + 1) % OL_TXQ; t->sent++;
                                           if (c == '\n' && !t->cont) { t->lf = 1; c = '\r'; } }
                else break;
                int v = ol_enc_char(t->cont, c); if (v >= 0) ch[n++] = v;
            }
        } else if (t->stage == 2) t->stage = 3;          /* the idle block after the text                           */
        else { t->done = 1; return -1; }
        ol__block(t, ch);
    }
    return t->blk[t->bp++];
}
static int ol_tx_audio(struct ol_tx *t, int16_t *out, int max)
{
    int n = 0;
    while (n < max) {
        if (t->pos == 0) {                            /* next symbol: the current one starts to fade out           */
            t->pa = t->pb; t->fa = t->fb; t->ab = t->tone >= 0 ? 1.f : 0.f;
            int k = t->done ? -1 : ol_tx_tone(t);
            if (k < 0 && t->tone < 0) break;          /* nothing left fading out: finished                         */
            t->tone = k;
            if (k >= 0) {                             /* random +-90 degrees against the previous symbol            */
                t->rnd = t->rnd * 1103515245u + 12345u;
                t->pb = t->pa + ((t->rnd >> 16) & 1 ? MD_PI / 2 : -MD_PI / 2);
                t->fb = MD_2PI * (t->hz + ((float)(t->rev ? t->nt - 1 - k : k) - (float)(t->nt - 1) * 0.5f) * t->dhz) / 8000.f;
            }
        }
        float w = md_sin(MD_PI * 0.5f * ((float)t->pos + 0.5f) / (float)t->ns); w *= w;   /* Hann over two symbols */
        float v = (t->tone >= 0 ? w * md_sin(t->pb) : 0) + (1.f - w) * t->ab * md_sin(t->pa);
        t->pa += t->fa; t->pb += t->fb;
        if (t->pa > MD_PI) t->pa -= MD_2PI;
        if (t->pb > MD_PI) t->pb -= MD_2PI;
        out[n++] = (int16_t)(v * t->amp * 32767.f);
        if (++t->pos >= t->ns) t->pos = 0;
    }
    return n;
}

/* ------------------------------------------------------------------------------------------------ receive */
struct ol_cand { float s, m; int8_t o; uint8_t c[OL_BMAX]; };   /* integrated score, this block's fit */
struct ol_rx {
    int cont, nt, nb, bs, shift, rev, c0, h, ns2;
    int lock, lock_h, lock_o, miss, idle, gh_h, gh_o;   /* gh: where the last lock was lost             */
    float hz, hz0, binhz, dcd_f, n0, mu, nu;          /* noise level; mean and mean square of the fits         */
    int dcd;
    int8_t sb[4][OL_NO][64][OL_BMAX];                 /* soft bits per timing phase, offset, symbol slot           */
    struct ol_cand acq[OL_AHIST], trk[OL_HIST];       /* per hop: best candidate anywhere / near the lock          */
    uint8_t mh[OL_HIST][OL_NO];                       /* each candidate's Walsh fit, the last block's hops         */
    int16_t v[64];
    uint32_t scr[OL_BMAX][2];                         /* scrambling bits per character (k = 0..63)                 */
    struct mt_fe fe;
};
static void ol_rx_init(struct ol_rx *r, int cont, int tones, int bw, float hz)
{
    char *c = (char *)r; for (unsigned i = 0; i < sizeof *r; i++) c[i] = 0;
    r->cont = cont; r->nt = tones; r->nb = ol__bits(tones); r->bs = cont ? 32 : 64; r->shift = cont ? 5 : 13;
    float dhz = (float)bw / (float)tones; int ns = (int)(8000.f / dhz + 0.5f);
    int d = bw >= 1000 ? 2 : 4;
    r->ns2 = ns / d; r->binhz = dhz / 4.f;
    r->c0 = -2 * tones + 2;                           /* tone 0, in bins from hz                                   */
    mt_fe_init(&r->fe, hz, d, 2 * r->ns2, 4 * r->ns2, (float)r->ns2 / 4.f, 1, r->c0 - OL_M, 4 * (tones - 1) + 2 * OL_M + 1);
    r->hz = r->hz0 = hz; r->lock_o = OL_M; r->gh_h = -1000000;
    for (int i = 0; i < r->nb; i++)
        for (int k = 0; k < r->bs; k++) if (ol__code(cont, (k + r->shift * i) % r->bs)) r->scr[i][k >> 5] |= 1u << (k & 31);
    for (int i = 0; i < OL_AHIST; i++) r->acq[i].m = r->acq[i].s = 0;
    for (int i = 0; i < OL_HIST; i++) r->trk[i].m = r->trk[i].s = 0;
}
MD_UNUSED static void ol_rx_set_hz(struct ol_rx *r, float hz) { r->hz = r->hz0 = hz; mt_fe_set_hz(&r->fe, hz); r->lock = 0; }
/* soft bits of one symbol for offset o (max-log, scaled to the mean tone energy) */
MD_HOT static void ol__soft(struct ol_rx *r, int o, int8_t *out)
{
    const float *e = r->fe.e + o; float m1[OL_BMAX], m0[OL_BMAX];
    for (int b = 0; b < r->nb; b++) m1[b] = m0[b] = 0;
    for (int t = 0; t < r->nt; t++) {
        float x = e[4 * t];
        int s = ol__igray(r->rev ? r->nt - 1 - t : t);
        for (int b = 0; b < r->nb; b++) if (s >> b & 1) { if (x > m1[b]) m1[b] = x; } else if (x > m0[b]) m0[b] = x;
    }
    float g = 8.f / r->n0;                            /* max-log LLR against the band's noise level                */
    for (int b = 0; b < r->nb; b++) { float v = (m1[b] - m0[b]) * g; out[b] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v); }
}
/* decode the block that ends at slot s (phase p, offset o): characters into c, returns the Walsh fit 0..1 */
MD_HOT static float ol__rxblk(struct ol_rx *r, int p, int o, int s, uint8_t *c)
{
    int n = r->bs; float tot = 0;
    /* a steady carrier (or one between two tones) gives one or two tones all block long; Olivia's scrambled tones
     * spread over the whole set, so a block whose two commonest tones fill half of it is not Olivia */
    int8_t (*sym)[OL_BMAX] = r->sb[p][o]; uint8_t hist[32];
    for (int t = 0; t < r->nt; t++) hist[t] = 0;
    for (int k = 0; k < n; k++) { int v = 0; for (int b = 0; b < r->nb; b++) v |= (sym[k][b] > 0) << b; hist[v]++; }
    int h1 = 0, h2 = 0;
    for (int t = 0; t < r->nt; t++) { if (hist[t] > h1) { h2 = h1; h1 = hist[t]; } else if (hist[t] > h2) h2 = hist[t]; }
    if ((h1 + h2) * (r->nt < 8 ? 4 : 2) > n * (r->nt < 8 ? 3 : 1)) { for (int i = 0; i < r->nb; i++) c[i] = 0; return -1; }   /* 4 tones: 3/4 */
    for (int i = 0; i < r->nb; i++) {
        int16_t *v = r->v; int32_t sq = 1;
        uint32_t m0 = r->scr[i][0], m1 = r->scr[i][1];  /* this character's scrambling bits, rotated               */
        for (int k = 0, b = i, q = s + 1; k < n; k++, q++) {
            int x = sym[q & (n - 1)][b];
            if ((k < 32 ? m0 >> k : m1 >> (k - 32)) & 1u) x = -x;
            v[k] = (int16_t)x; sq += x * x;
            if (++b == r->nb) b = 0;
        }
        for (int h = 1; h < n; h <<= 1)                 /* fast Walsh-Hadamard transform (|sum| <= 64 x 127)         */
            for (int a = 0; a < n; a += 2 * h)
                for (int k = a; k < a + h; k++) { int x = v[k], y = v[k + h]; v[k] = (int16_t)(x + y); v[k + h] = (int16_t)(x - y); }
        int bm = 0, bv = 0;
        for (int k = 0; k < n; k++) { int x = v[k] < 0 ? -v[k] : v[k]; if (x > bv) { bv = x; bm = k; } }
        int ch = bm | ((ol__par((uint32_t)bm) == (v[bm] > 0)) ? 0 : n);   /* polarity: odd parity = + (see top)    */
        c[i] = (uint8_t)ch;
        tot += (float)bv / md_sqrt((float)n * (float)sq);   /* normalised correlation with the best Walsh row: 1 = exact */
    }
    return tot / (float)r->nb;
}
static void ol__out(struct ol_rx *r, const struct ol_cand *k, float tblk, float thi, void (*put)(void *, int), void *ctx)
{
    int nul = 1; for (int i = 0; i < r->nb; i++) nul &= k->c[i] == 0;
    /* a block that does not look like Walsh rows prints nothing; after an idle block (the transmitter's last one,
     * or a pause) only a clear block prints, so the noise after the end of a transmission stays quiet */
    if (!nul && k->m > (r->idle ? thi : tblk)) {
        for (int i = 0; i < r->nb; i++) {
            int ch = ol_dec_char(r->cont, k->c[i]);
            if (ch == '\r' || ch == '\n' || (ch >= 32 && ch < 127)) put(ctx, ch);
        }
        r->idle = 0;
    }
    if (nul && k->m > tblk) r->idle = 1;
    r->hz = r->hz0 + (float)(k->o - OL_M) * r->binhz;
}
#ifndef OL_ALPHA
#define OL_ALPHA 0.25f                                /* block-to-block integration of the sync figure             */
#endif
#ifndef OL_KA
#define OL_KA 5.5f
#endif                                                /* + 0.5: more blocks per second), hold the lock, print a block */
#ifndef OL_KL
#define OL_KL 2.5f
#endif
#ifndef OL_KB
#define OL_KB 1.5f
#endif
static void ol__hop(struct ol_rx *r, void (*put)(void *, int), void *ctx)
{
    int p = r->h & 3, s = (r->h >> 2) & (r->bs - 1), H = 4 * r->bs, slot = r->h % H;
    struct ol_cand *A = &r->acq[r->h % OL_AHIST], *T = &r->trk[r->h % OL_HIST];
    A->s = A->m = 0; T->s = T->m = 0;
    float bm = 0; for (int k = 0; k < r->fe.nb; k++) bm += r->fe.e[k];
    bm /= (float)r->fe.nb; r->n0 = r->n0 > 0 ? r->n0 + (bm - r->n0) * (1.f / 32.f) : bm + 1e-12f;
    for (int o = 0; o < OL_NO; o++) ol__soft(r, o, r->sb[p][o][s]);
    if (r->h >= H) {
        uint8_t c[OL_BMAX]; float in[OL_NO], sm = 0, sq = 0; int ns = 0;
        const uint8_t *q = r->mh[slot];
        for (int o = 0; o < OL_NO; o++) {             /* the sync figure of this timing a block ago (+-1 bin drift) */
            int pm = q[o]; if (o > 0 && q[o - 1] > pm) pm = q[o - 1]; if (o < OL_NO - 1 && q[o + 1] > pm) pm = q[o + 1];
            in[o] = (float)pm * (1.f / 255.f);
        }
        for (int o = 0; o < OL_NO; o++) {
            float m = ol__rxblk(r, p, o, s, c);
            if (m < 0) m = 0; else { sm += m; sq += m * m; ns++; }   /* a carrier: no part of the noise statistics */
            float i0 = in[o] > 0 ? in[o] : r->mu, sc = i0 + (m - i0) * OL_ALPHA;
            in[o] = sc;
            if ((sc > m ? sc : m) > (A->s > A->m ? A->s : A->m)) { A->s = sc; A->m = m; A->o = (int8_t)o; for (int i = 0; i < r->nb; i++) A->c[i] = c[i]; }
            int dl = o - r->lock_o;
            if (dl >= -1 && dl <= 1 && sc > T->s) { T->s = sc; T->m = m; T->o = (int8_t)o; for (int i = 0; i < r->nb; i++) T->c[i] = c[i]; }
        }
        for (int o = 0; o < OL_NO; o++) r->mh[slot][o] = (uint8_t)(in[o] * 255.f);
        float a = r->mu > 0 ? 1.f / (float)(2 * H) : 1.f;  /* the noise statistics of the fit, over the candidates   */
        if (ns >= 3) { r->mu += (sm / (float)ns - r->mu) * a; r->nu += (sq / (float)ns - r->nu) * a; }
    }
    float sd = md_sqrt(r->nu - r->mu * r->mu), si = sd * md_sqrt(OL_ALPHA / (2.f - OL_ALPHA));
    float tacq = r->mu + (OL_KA + (r->cont ? 0.5f : 0) + (r->nt < 8 ? 0.5f : 0)) * si, tlock = r->mu + OL_KL * si, tblk = r->mu + OL_KB * sd;
    float thi = r->mu + 3.5f * sd;                    /* (a strong signal lifts the statistics: absolute caps)     */
    if (r->mu <= 0) tacq = tlock = tblk = thi = 1.f;
    if (tacq > 0.7f) tacq = 0.7f;
    if (tlock > 0.55f) tlock = 0.55f;
    if (tblk > 0.55f) tblk = 0.55f;
    if (thi > 0.6f) thi = 0.6f;
    /* locked: the block due at lock_h + H (+-1 hop), from the candidates near the lock offset */
    if (r->lock && r->h == r->lock_h + H + 1) {
        int bh = -1; float bs = 0;
        for (int d = -1; d <= 1; d++) { struct ol_cand *k = &r->trk[(r->lock_h + H + d) % OL_HIST]; if (k->s > bs) { bs = k->s; bh = r->lock_h + H + d; } }
        if (bh >= 0 && bs > tlock) {
            struct ol_cand *k = &r->trk[bh % OL_HIST];
            ol__out(r, k, tblk, thi, put, ctx); r->lock_h = bh; r->lock_o = k->o; r->dcd_f = bs;
            r->miss = k->m > tblk ? 0 : r->miss + 1;    /* blocks that are not Walsh rows: the signal has gone    */
        } else { r->lock_h += H; r->miss += 2; }
        if (r->miss >= 3) { r->lock = 0; r->gh_h = r->lock_h; r->gh_o = r->lock_o; }
    }
    /* acquisition: the candidate half a block back, if it is the best within half a block each side */
    int hc = r->h - H / 2;
    if (hc >= 3 * H) {
        struct ol_cand *k = &r->acq[hc % OL_AHIST];
        int dl = ((hc - r->lock_h) % H + H) % H, dg = ((hc - r->gh_h) % H + H) % H, go = k->o - r->gh_o;
        int ghost = (dg <= 2 || dg >= H - 2) && go >= -2 && go <= 2 && hc - r->gh_h < 8 * H;   /* the old signal fading */
        float ks = k->s > k->m ? k->s : k->m;
        if ((k->s > tacq || k->m > 0.8f) && k->m > (ghost ? thi : tblk) &&
            (!r->lock || (dl > 2 && dl < H - 2 && k->s > r->dcd_f + si))) {
            int best = 1;
            for (int d = -H / 2; d <= H / 2 && best; d++) {
                const struct ol_cand *e = &r->acq[(hc + d + OL_AHIST) % OL_AHIST];
                if (d && (e->s > e->m ? e->s : e->m) > ks) best = 0;
            }
            if (best) {
                /* the block before at the same timing, if it was a clear one too (it helped to find this one) */
                if (!r->lock) {
                    const struct ol_cand *b = 0; float bb = 0;
                    for (int d = -1; d <= 1; d++) {
                        const struct ol_cand *e = &r->acq[(hc - H + d + OL_AHIST) % OL_AHIST];
                        if (e->o >= k->o - 1 && e->o <= k->o + 1 && e->m > bb) { bb = e->m; b = e; }
                    }
                    if (b && hc - H > r->gh_h + 2) ol__out(r, b, tblk, thi, put, ctx);
                }
                ol__out(r, k, tblk, thi, put, ctx);
                r->lock = 1; r->lock_h = hc; r->lock_o = k->o; r->miss = 0; r->dcd_f = k->s;
            }
        }
    }
    r->dcd = r->lock ? (int)((r->dcd_f - r->mu) / (si + 1e-6f) * 10.f) : 0; if (r->dcd > 99) r->dcd = 99; if (r->dcd < 0) r->dcd = 0;
    r->h++;
}
static void ol_rx_feed(struct ol_rx *r, const int16_t *a, int n, void (*put)(void *, int), void *ctx)
{
    for (int i = 0; i < n; i++) if (mt_fe_push(&r->fe, a[i])) ol__hop(r, put, ctx);
}
#endif
