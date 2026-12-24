/* LZHUF compression for B2F (Winlink) and FBB B1 messages. Own implementation of the published algorithm, written
 * without any program's source at hand (none was read for this file):
 *   - LZSS (J. Storer, T. Szymanski, JACM 29, 1982): the text is a sequence of literal bytes and (distance, length)
 *     references to text already sent; references of 3 to 60 bytes, distances 1 to 4096;
 *   - adaptive Huffman coding with the sibling property (Gallager 1978, Knuth 1985, Vitter JACM 34, 1987): one adaptive
 *     code for the 314 symbols "literal 0-255 or length 3-60"; distances in a fixed code: the upper 6 of 12 bits in a
 *     prefix code of 3 to 8 bits, the lower 6 bits plain. This combination is the LZHUF method of H. Okumura and
 *     H. Yoshizaki (1988), also LHarc's -lh1- method; Open B2F names it as Winlink's compression.
 * The bit stream is the one the LZHUF / LHarc -lh1- family uses (checked black-box with an -lh1- decoder in
 * apps/common/test/t_lzhuf.c). Its parts, as this file implements them:
 *   Tree. 314 leaves and 313 inner nodes kept in one array of 627 positions in order of weight (non-decreasing; the
 *     sibling property). Every inner node's two children sit at an even position and the next one. The root is the last
 *     position. At the start every leaf weighs 1, leaf i at position i, and inner node 314 + k joins positions 2k and
 *     2k + 1. A symbol's code is the path from the root: at each step the bit is the parity of the child's position.
 *   Update after each symbol: walk from its leaf to the root; at each node add 1 to its weight; if it now weighs more
 *     than the node after it, it trades places (the whole subtree) with the last node that weighs less than its new
 *     weight, and the walk goes on from that place's parent.
 *   Rescaling: before an update, when the root weighs 0x8000, every leaf's weight becomes (w + 1) / 2, the leaves keep
 *     their order and move to positions 0..313, and the tree is rebuilt: for k = 0, 1, ... the pair at positions 2k,
 *     2k + 1 gets a parent whose weight is their sum, inserted (as position 314 + k or earlier) after the last node of
 *     no greater weight, the nodes above it moving up by one.
 *   Distance code: d - 1 (0 to 4095); its upper 6 bits u have code lengths 3 (u = 0), 4 (1-3), 5 (4-11), 6 (12-23),
 *     7 (24-47) and 8 (48-63), canonical codes in order of u; then the lower 6 bits, most significant first.
 *   Bits are packed most significant first; the last byte is padded with zeros. A reference to text before the start
 *     reads spaces (the ring buffer of the original programs starts filled with spaces).
 * The encoder here references at most 2,047 bytes back, so streams decode with a 2 KB or a 4 KB ring buffer; the
 * decoder takes any distance up to 4,096.
 * B2F container (FBB "B1" binary format, F6FBB protocol page): CRC-16 of the rest (2 bytes, little-endian), the
 * uncompressed length (4 bytes, little-endian), then the bit stream. LZH_CRC_* below says which CRC-16; the published
 * pages name it only "CRC16": to be confirmed on the first exchange with a real server (docs/RADIO_TODO.md).
 * Header-only, freestanding, no libc. SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef APP_LZHUF_H
#define APP_LZHUF_H
#include <stdint.h>

#define LZH_NSYM  314                     /* 256 literals + lengths 3..60                                         */
#define LZH_NNODE (2 * LZH_NSYM - 1)      /* 627                                                                  */
#define LZH_ROOT  (LZH_NNODE - 1)
#define LZH_MAXW  0x8000u                 /* root weight that triggers rescaling                                  */
#define LZH_MINLEN 3
#define LZH_MAXLEN 60
#define LZH_MAXDIST_ENC 2047u             /* what this encoder references (2 KB ring decoders too)               */
#define LZH_MAXDIST_DEC 4096u
#define LZH_LEAF  0x8000u                 /* kid[] of a leaf: LZH_LEAF | symbol                                   */

struct lzh {                               /* the adaptive model: 4,394 bytes                                     */
    uint16_t w[LZH_NNODE + 1];             /* weights by position; w[LZH_NNODE] = 0xffff stops the scan           */
    uint16_t kid[LZH_NNODE];               /* first child's position, or LZH_LEAF | symbol                        */
    uint16_t up[LZH_NNODE];                /* parent's position                                                   */
    uint16_t at[LZH_NSYM];                 /* position of each symbol's leaf                                      */
};

static void lzh__link(struct lzh *t, int pos)    /* parent pointers of what now sits at pos */
{
    uint16_t k = t->kid[pos];
    if (k & LZH_LEAF) t->at[k & 0x1ff] = (uint16_t)pos; else { t->up[k] = t->up[k + 1] = (uint16_t)pos; }
}
static void lzh_reset(struct lzh *t)
{
    for (int i = 0; i < LZH_NSYM; i++) { t->w[i] = 1; t->kid[i] = (uint16_t)(LZH_LEAF | i); t->at[i] = (uint16_t)i; }
    for (int k = 0; LZH_NSYM + k < LZH_NNODE; k++) {
        int j = LZH_NSYM + k;
        t->w[j] = (uint16_t)(t->w[2 * k] + t->w[2 * k + 1]); t->kid[j] = (uint16_t)(2 * k);
        t->up[2 * k] = t->up[2 * k + 1] = (uint16_t)j;
    }
    t->w[LZH_NNODE] = 0xffff; t->up[LZH_ROOT] = 0;
}
static void lzh__rescale(struct lzh *t)
{
    int n = 0;
    for (int i = 0; i < LZH_NNODE; i++)                   /* the leaves, in their order, halved (rounded up)     */
        if (t->kid[i] & LZH_LEAF) { t->w[n] = (uint16_t)((t->w[i] + 1u) / 2u); t->kid[n] = t->kid[i]; n++; }
    for (int k = 0, j = LZH_NSYM; j < LZH_NNODE; k += 2, j++) {
        uint16_t s = (uint16_t)(t->w[k] + t->w[k + 1]);
        int at = j; while (at > 0 && s < t->w[at - 1]) at--;    /* after the last node of no greater weight     */
        for (int m = j; m > at; m--) { t->w[m] = t->w[m - 1]; t->kid[m] = t->kid[m - 1]; }
        t->w[at] = s; t->kid[at] = (uint16_t)k;
    }
    for (int i = 0; i < LZH_NNODE; i++) lzh__link(t, i);
    t->up[LZH_ROOT] = 0;
}
static void lzh__update(struct lzh *t, int sym)
{
    if (t->w[LZH_ROOT] == LZH_MAXW) lzh__rescale(t);
    int c = t->at[sym];
    for (;;) {
        uint16_t nw = (uint16_t)(t->w[c] + 1u);
        t->w[c] = nw;
        if (nw > t->w[c + 1]) {                           /* out of order: trade with the last lighter node     */
            int l = c + 1; while (nw > t->w[l + 1]) l++;
            t->w[c] = t->w[l]; t->w[l] = nw;
            uint16_t a = t->kid[c]; t->kid[c] = t->kid[l]; t->kid[l] = a;
            lzh__link(t, c); lzh__link(t, l);
            c = l;
        }
        if (c == LZH_ROOT) break;
        c = t->up[c];
    }
}

/* ---- the fixed distance code (upper 6 bits) */
static const uint8_t LZH_DFU[9] = { 0, 0, 0, 0, 1, 4, 12, 24, 48 };     /* first u of each code length 3..8 */
static const uint8_t LZH_DFC[9] = { 0, 0, 0, 0, 2, 10, 36, 96, 240 };   /* its canonical code ((prev + count) << 1) */
static int lzh__dlen(int u) { return u < 1 ? 3 : u < 4 ? 4 : u < 12 ? 5 : u < 24 ? 6 : u < 48 ? 7 : 8; }
static unsigned lzh__dcode(int u) { int l = lzh__dlen(u); return (unsigned)(LZH_DFC[l] + u - LZH_DFU[l]); }

/* ---- bit output / input */
struct lzh_bits { uint8_t *p; uint32_t n, max; uint32_t acc; int nacc; int over; const uint8_t *ip; uint32_t in, inn, past; };
static void lzh__put(struct lzh_bits *b, unsigned v, int nbits)
{
    while (nbits--) {
        b->acc = b->acc << 1 | ((v >> nbits) & 1u);
        if (++b->nacc == 8) { if (b->n < b->max) b->p[b->n++] = (uint8_t)b->acc; else b->over = 1; b->acc = 0; b->nacc = 0; }
    }
}
static int lzh__get(struct lzh_bits *b)
{
    if (!b->nacc) {
        if (b->in < b->inn) b->acc = b->ip[b->in++]; else { b->acc = 0; b->past++; }
        b->nacc = 8;
    }
    b->nacc--; return (int)((b->acc >> b->nacc) & 1u);
}

static void lzh__put_sym(struct lzh *t, struct lzh_bits *b, int sym)
{
    uint8_t path[40]; int n = 0;
    for (int c = t->at[sym]; c != LZH_ROOT && n < 40; c = t->up[c]) path[n++] = (uint8_t)(c & 1);
    while (n) lzh__put(b, path[--n], 1);
    lzh__update(t, sym);
}
static int lzh__get_sym(struct lzh *t, struct lzh_bits *b)
{
    uint16_t c = t->kid[LZH_ROOT];
    while (!(c & LZH_LEAF)) { c = t->kid[c + lzh__get(b)]; if (b->past > 4) return -1; }
    int sym = c & 0x1ff; lzh__update(t, sym); return sym;
}

/* raw bit stream of in[0..n) into out (at most max bytes): its length, or -1 when it does not fit */
static int32_t lzh_encode(struct lzh *t, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max)
{
    struct lzh_bits b = { out, 0, max, 0, 0, 0, 0, 0, 0, 0 };
    lzh_reset(t);
    for (uint32_t i = 0; i < n; ) {
        uint32_t best = 0, bd = 0, lim = n - i < LZH_MAXLEN ? n - i : LZH_MAXLEN;
        if (lim >= LZH_MINLEN)
            for (uint32_t d = 1; d <= LZH_MAXDIST_ENC && d <= i; d++) {    /* nearest first: ties keep the nearest */
                const uint8_t *s = in + i - d;
                if (s[0] != in[i] || s[best < lim ? best : 0] != in[i + (best < lim ? best : 0)]) continue;
                uint32_t k = 0; while (k < lim && s[k] == in[i + k]) k++;
                if (k > best) { best = k; bd = d; if (k == lim) break; }
            }
        if (best >= LZH_MINLEN) {
            lzh__put_sym(t, &b, (int)(best + 253));
            unsigned v = bd - 1u; int u = (int)(v >> 6);
            lzh__put(&b, lzh__dcode(u), lzh__dlen(u)); lzh__put(&b, v & 63u, 6);
            i += best;
        } else { lzh__put_sym(t, &b, in[i]); i++; }
        if (b.over) return -1;
    }
    if (b.nacc) lzh__put(&b, 0, 8 - b.nacc);
    return b.over ? -1 : (int32_t)b.n;
}
/* exactly outn bytes from the bit stream in[0..n): 0, or -1 when the stream ends too early or is corrupt */
static int lzh_decode(struct lzh *t, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t outn)
{
    struct lzh_bits b = { 0, 0, 0, 0, 0, 0, in, 0, n, 0 };
    lzh_reset(t);
    for (uint32_t o = 0; o < outn; ) {
        int s = lzh__get_sym(t, &b); if (s < 0) return -1;
        if (s < 256) { out[o++] = (uint8_t)s; continue; }
        int len = s - 253, u = 0;
        unsigned code = 0; int l = 0;                     /* canonical decode of the upper 6 bits */
        for (;;) {
            code = code << 1 | (unsigned)lzh__get(&b); l++;
            if (l >= 3) { int cnt = (l == 8 ? 64 : LZH_DFU[l + 1]) - LZH_DFU[l]; if (code >= LZH_DFC[l] && code < (unsigned)(LZH_DFC[l] + cnt)) { u = LZH_DFU[l] + (int)(code - LZH_DFC[l]); break; } }
            if (l >= 8) return -1;
        }
        unsigned v = (unsigned)u << 6; for (int k = 5; k >= 0; k--) v |= (unsigned)lzh__get(&b) << k;
        uint32_t d = v + 1u;
        for (int k = 0; k < len && o < outn; k++, o++) out[o] = o >= d ? out[o - d] : (uint8_t)' ';
        if (b.past > 4) return -1;
    }
    return b.past > 1 ? -1 : 0;
}

/* ---- B2F / FBB B1 container */
#define LZH_CRC_POLY 0x1021u              /* CRC-16, polynomial x^16 + x^12 + x^5 + 1, MSB first, init 0 ("XMODEM") */
#define LZH_CRC_INIT 0x0000u
static uint16_t lzh_crc16(const uint8_t *p, uint32_t n)
{
    uint16_t c = LZH_CRC_INIT;
    for (uint32_t i = 0; i < n; i++) { c ^= (uint16_t)(p[i] << 8); for (int k = 0; k < 8; k++) c = (uint16_t)(c & 0x8000 ? c << 1 ^ LZH_CRC_POLY : c << 1); }
    return c;
}
/* CRC (2) + length (4) + bit stream; returns the bytes written or -1 */
static int32_t lzh_pack_b2(struct lzh *t, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max)
{
    if (max < 6) return -1;
    for (int i = 0; i < 4; i++) out[2 + i] = (uint8_t)(n >> 8 * i);
    int32_t r = lzh_encode(t, in, n, out + 6, max - 6); if (r < 0) return -1;
    uint16_t c = lzh_crc16(out + 2, (uint32_t)r + 4); out[0] = (uint8_t)c; out[1] = (uint8_t)(c >> 8);
    return r + 6;
}
/* the uncompressed length of a container (0xffffffff when too short) */
static uint32_t lzh_b2_len(const uint8_t *in, uint32_t n)
{ return n < 6 ? 0xffffffffu : (uint32_t)in[2] | (uint32_t)in[3] << 8 | (uint32_t)in[4] << 16 | (uint32_t)in[5] << 24; }
/* 0 ok; -1 corrupt; -2 too big for out; *crc_ok = whether the CRC matched (see LZH_CRC_* above) */
static int lzh_unpack_b2(struct lzh *t, const uint8_t *in, uint32_t n, uint8_t *out, uint32_t max, uint32_t *len, int *crc_ok)
{
    uint32_t L = lzh_b2_len(in, n); if (L == 0xffffffffu) return -1;
    if (L > max) return -2;
    if (crc_ok) *crc_ok = lzh_crc16(in + 2, n - 2) == (uint16_t)(in[0] | in[1] << 8);
    if (lzh_decode(t, in + 6, n - 6, out, L) != 0) return -1;
    *len = L; return 0;
}
#endif
