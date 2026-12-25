/* fx25.h -- FX.25 (Reed-Solomon wrapped AX.25) for MAIL.APP: AX.25 frames into FX.25 codeblocks and a bit-serial
 * receiver for the AFSK demodulator's NRZI-decoded bits. Header-only, freestanding, no heap. Uses rs8.h.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Written from "FX.25 Forward Error Correction Extension to AX.25 Link Protocol for Amateur Packet Radio", draft
 * 0.01.06, Stensat Group LLC, 1 September 2006 (tag values from its table 1). Own code; no other implementation read.
 * The specification names the codes but not the field or the roots: GF(2^8) 0x11D, first root 1 decode a codeblock
 * received from the specification author's own beacon (apps/mail/test/t_fec.c). A shortened code carries its k data
 * bytes and the check bytes; the missing data bytes are zeros either after the data (written so) or before it, and
 * the receiver tries both, so either convention of the other end is read.
 *
 * On air: preamble flags, the 64-bit correlation tag (which code follows), the codeblock: an ordinary HDLC frame
 * (flags, AX.25, FCS, bit stuffing), 0x7E pad, check bytes; every byte LSB first, NRZI as AX.25. A receiver without
 * FX.25 reads the AX.25 frame inside as usual. */
#ifndef FX25_H
#define FX25_H
#include <stdint.h>
#include "rs8.h"

#define FX25_FN static __attribute__((unused))
#define FX25_MAXFRAME 340
#define FX25_TAGERR 8                 /* bit errors allowed in a tag (the tags are far more than 16 apart)         */

static const uint64_t FX25_TAG[12] = { 0, 0xB74DB7DF8A532F3EULL, 0x26FF60A600CC8FDEULL, 0xC7DC0508F3D9B09EULL,
    0x8F056EB4369660EEULL, 0x6E260B1AC5835FAEULL, 0xFF94DC634F1CFF4EULL, 0x1EB7B9CDBC09C00EULL, 0xDBF869BD2DBB1776ULL,
    0x3ADB0C13DEAE2836ULL, 0xAB69DB6A543188D6ULL, 0x4A4ABEC4A724B796ULL };
static const uint8_t FX25_N[12] = { 0, 255, 144, 80, 48, 255, 160, 96, 64, 255, 192, 128 };   /* codeblock bytes     */
static const uint8_t FX25_R[12] = { 0, 16, 16, 16, 16, 32, 32, 32, 32, 64, 64, 64 };          /* check bytes         */

/* ---------------------------------------------------------------- transmit */
struct fx25__bits { uint8_t *b; int n, max; };
FX25_FN int fx25__put(struct fx25__bits *w, int bit)
{
    if (w->n >= w->max * 8) return -1;
    if (bit) w->b[w->n >> 3] |= (uint8_t)(1 << (w->n & 7)); else w->b[w->n >> 3] &= (uint8_t)~(1 << (w->n & 7));
    w->n++; return 0;
}
FX25_FN uint16_t fx25_fcs(const uint8_t *f, int n)
{
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) { c ^= f[i]; for (int k = 0; k < 8; k++) c = c & 1 ? (uint16_t)(c >> 1 ^ 0x8408) : (uint16_t)(c >> 1); }
    return (uint16_t)~c;
}
/* frame f[0..n) (no FCS) -> out: 8 tag bytes + the codeblock, with nroots 16, 32 or 64 check bytes (the smallest
 * code that holds the stuffed frame). Returns the bytes, -1 = the frame does not fit any code of that strength. */
FX25_FN int fx25_encode(const uint8_t *f, int n, int nroots, uint8_t *out)
{
    uint8_t cb[256]; struct fx25__bits w = { cb, 0, 239 };
    uint16_t fcs = fx25_fcs(f, n); int ones = 0, ok = 0;
    for (int k = 0; k < 8; k++) ok |= fx25__put(&w, 0x7E >> k & 1);
    for (int i = 0; i < n + 2 && !ok; i++) {
        uint8_t c = i < n ? f[i] : (uint8_t)(i == n ? fcs & 0xFF : fcs >> 8);
        for (int k = 0; k < 8 && !ok; k++) {
            int b = c >> k & 1; ok |= fx25__put(&w, b);
            if (b) { if (++ones == 5) { ok |= fx25__put(&w, 0); ones = 0; } } else ones = 0;
        }
    }
    for (int k = 0; k < 8; k++) ok |= fx25__put(&w, 0x7E >> k & 1);
    if (ok) return -1;
    int used = (w.n + 7) / 8, tag = 0;
    for (int t = 1; t < 12; t++) if (FX25_R[t] == nroots && FX25_N[t] - nroots >= used) tag = t;   /* the smallest: last */
    if (!tag) return -1;
    int k = FX25_N[tag] - nroots, kfull = 255 - nroots;
    if (w.n & 7) cb[w.n >> 3] = (uint8_t)((cb[w.n >> 3] & ((1 << (w.n & 7)) - 1)) | (0x7E & (0xFF << (w.n & 7))));
    for (int i = used; i < k; i++) cb[i] = 0x7E;
    uint8_t full[255];
    for (int i = 0; i < kfull; i++) full[i] = i < k ? cb[i] : 0;   /* a shortened code: zeros after the data      */
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(FX25_TAG[tag] >> (8 * i));
    for (int i = 0; i < k; i++) out[8 + i] = cb[i];
    rs8_encode(full, kfull, out + 8 + k, nroots, 1);
    return 8 + k + nroots;
}

/* ---------------------------------------------------------------- receive */
struct fx25_rx {
    int tag, got, n; uint8_t cur, nbit; uint8_t blk[255];
    uint8_t frame[FX25_MAXFRAME]; int flen, fixed;     /* the result (no FCS)                                 */
    uint32_t blocks, rs_bad, fcs_bad;
};
FX25_FN void fx25_rx_init(struct fx25_rx *r) { uint8_t *z = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) z[i] = 0; rs8_init(); }
/* a tag in the last 64 bits (sr: the newest bit at the top): its number, 0 = none */
FX25_FN int fx25_tag(uint64_t sr)
{
    for (int t = 1; t < 12; t++) if (__builtin_popcountll(sr ^ FX25_TAG[t]) <= FX25_TAGERR) return t;
    return 0;
}
FX25_FN void fx25_rx_start(struct fx25_rx *r, int tag) { r->tag = tag; r->got = 0; r->nbit = 0; r->n = FX25_N[tag]; }
/* the HDLC frame inside a corrected codeblock (LSB first, unstuffed, between flags, FCS good) -> r->frame */
FX25_FN int fx25__hdlc(struct fx25_rx *r, const uint8_t *cb, int k)
{
    uint8_t sr = 0; int ones = 0, in = 0, len = -1, nb = 0;
    for (int i = 0; i < k * 8; i++) {
        int b = cb[i >> 3] >> (i & 7) & 1;
        sr = (uint8_t)(sr >> 1 | b << 7);
        if (sr == 0x7E) {
            if (len >= 17 && nb == 7) {
                if (fx25_fcs(r->frame, len - 2) == (uint16_t)(r->frame[len - 2] | r->frame[len - 1] << 8)) { r->flen = len - 2; return 1; }
                r->fcs_bad++;
            }
            len = 0; nb = 0; in = 0; ones = 0; continue;
        }
        if (b) { if (++ones >= 7) { len = -1; ones = 0; continue; } }
        else { int st = ones == 5; ones = 0; if (st) continue; }
        if (len < 0) continue;
        in = in >> 1 | b << 7;
        if (++nb == 8) { if (len >= FX25_MAXFRAME) { len = -1; continue; } r->frame[len++] = (uint8_t)in; nb = 0; }
    }
    return 0;
}
/* one bit (after NRZI) of the codeblock being collected; 1 = a frame is in r->frame. r->tag 0 = idle. */
FX25_FN int fx25_rx_bit(struct fx25_rx *r, int bit)
{
    if (!r->tag) return 0;
    r->cur = (uint8_t)(r->cur >> 1 | (bit & 1) << 7);
    if (++r->nbit < 8) return 0;
    r->nbit = 0; r->blk[r->got++] = r->cur;
    if (r->got < r->n) return 0;
    int t = r->tag; r->tag = 0; r->blocks++;
    int nr = FX25_R[t], k = r->n - nr, kfull = 255 - nr;
    uint8_t a[255]; int e;
    for (int i = 0; i < 255; i++) a[i] = i < k ? r->blk[i] : i < kfull ? 0 : r->blk[k + i - kfull];   /* zeros after */
    e = rs8_decode(a, 255, nr, 1, 0);
    if (e >= 0) for (int i = k; i < kfull; i++) if (a[i]) e = -1;
    if (e < 0 && k < kfull) {                               /* zeros before: the plain shortened code          */
        for (int i = 0; i < r->n; i++) a[i] = r->blk[i];
        e = rs8_decode(a, r->n, nr, 1, 0);
    }
    if (e < 0) { r->rs_bad++; return 0; }
    r->fixed = e;
    return fx25__hdlc(r, a, k);
}
#endif
