/* il2p.h -- IL2P (Improved Layer 2 Protocol) packets for MAIL.APP: AX.25 frames in and out of IL2P, a bit-serial
 * receiver for the AFSK demodulator's line bits. Header-only, freestanding, no heap. Uses rs8.h.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Written from "IL2P Specification Draft v0.6" (N. Carrillo KK4HEJ, 16 March 2024, tarpn.net) and checked against its
 * three example packets (apps/mail/test/t_fec.c). ShackBox's notes (MIT) were read for orientation only; no other
 * implementation was read. Own code.
 *
 * On air (AFSK 1200: '1' = mark, no NRZI, every byte MSB first): preamble, sync word 0xF15E48, header (13 bytes,
 * scrambled, + 2 RS check bytes), payload blocks (each scrambled, + 16 RS check bytes, the larger blocks first), and
 * optionally a trailing CRC-16 (the AX.25 FCS of the frame, four Hamming (7,4) bytes, high nibble first). RS over
 * GF(2^8) 0x11D, first root 0. Scrambler x^9 + x^4 + 1 in Galois form, restarted for every block.
 * Type 1 header (a translated AX.25 header) when the frame allows it; else type 0 (the whole frame in the payload). */
#ifndef IL2P_H
#define IL2P_H
#include <stdint.h>
#include "rs8.h"

#define IL2P_FN static __attribute__((unused))
#define IL2P_SYNC 0xF15E48u
#define IL2P_MAXPAY 1023
#define IL2P_MAXFRAME 340             /* the largest AX.25 frame (no FCS) MAIL handles                            */
#define IL2P_MAXPKT (15 + 340 + 2 * 16 + 4)   /* header + 340 payload in 2 blocks + parity + CRC                     */

/* ---------------------------------------------------------------- scrambler (spec "LFSR schematic") */
IL2P_FN void il2p_scramble(uint8_t *b, int n)          /* transmit side, in place, n bytes (MSB first)        */
{
    unsigned t = 0x1E0;                                 /* cells 0..8: 0 0 0 0 0 1 1 1 1 (bit i = cell i)     */
    int outn = 0, total = n * 8;
    for (int k = 0; k < total + 5; k++) {
        int in = k < total ? b[k >> 3] >> (7 - (k & 7)) & 1 : 0;
        int fb = t >> 8 & 1, out = (t >> 4 & 1) ^ fb;
        t = (t << 1 & 0x1FE) | (unsigned)(in ^ fb);
        t = (t & ~0x20u) | (unsigned)out << 5;
        if (k >= 5) { int o = outn++; if (out) b[o >> 3] |= (uint8_t)(0x80 >> (o & 7)); else b[o >> 3] &= (uint8_t)~(0x80 >> (o & 7)); }
    }
}
IL2P_FN void il2p_descramble(uint8_t *b, int n)        /* receive side                                        */
{
    unsigned r = 0x01F;                                 /* cells 0..8: 1 1 1 1 1 0 0 0 0                      */
    for (int k = 0; k < n * 8; k++) {
        int in = b[k >> 3] >> (7 - (k & 7)) & 1;
        int out = (r >> 8 & 1) ^ in;
        unsigned c5 = (r >> 4 & 1) ^ (unsigned)in;
        r = (r << 1 & 0x1FE) | (unsigned)in;
        r = (r & ~0x20u) | c5 << 5;
        if (out) b[k >> 3] |= (uint8_t)(0x80 >> (k & 7)); else b[k >> 3] &= (uint8_t)~(0x80 >> (k & 7));
    }
}

/* ---------------------------------------------------------------- the AX.25 header <-> type 1 header */
static const uint8_t IL2P_PID[16] = { 0, 0, 0, 0x01, 0x06, 0x07, 0x08, 0, 0, 0, 0, 0xCC, 0xCD, 0xCE, 0xCF, 0xF0 };
static const uint8_t IL2P_UOP[8] = { 0x2F, 0x43, 0x0F, 0x63, 0x87, 0x03, 0xAF, 0xE3 };   /* SABM DISC DM UA FRMR UI XID TEST (P/F clear) */
static const int8_t IL2P_UC[8] = { 1, 1, 0, 0, 0, -1, -1, -1 };     /* the C bit those always carry (-1: either) */
/* a type 1 header for frame f[0..n) (no FCS): hdr[13] (count filled), the payload offset; -1 = send as type 0 */
IL2P_FN int il2p_hdr1(const uint8_t *f, int n, uint8_t hdr[13])
{
    if (n < 15 || !(f[13] & 1) || (f[6] & 1)) return -1;   /* exactly two addresses                               */
    if ((f[6] & 0x60) != 0x60 || (f[13] & 0x60) != 0x60) return -1;   /* reserved SSID bits as usual                */
    int cd = f[6] >> 7, cs = f[13] >> 7; if (cd == cs) return -1;     /* AX.25 v2 command / response only           */
    for (int i = 0; i < 13; i++) hdr[i] = 0;
    for (int i = 0; i < 12; i++) {
        int c = f[i < 6 ? i : i + 1] >> 1; if (f[i < 6 ? i : i + 1] & 1) return -1;
        if (c < 0x20 || c > 0x5F) return -1;
        hdr[i] = (uint8_t)(c - 0x20);
    }
    hdr[12] = (uint8_t)((f[6] >> 1 & 15) << 4 | (f[13] >> 1 & 15));
    uint8_t ctl = f[14]; int pid = -1, ui = 0, c7, off;
    if (!(ctl & 1)) {                                     /* I frame: always a command                          */
        if (!cd || n < 16) return -1;
        for (int k = 2; k < 16; k++) if (IL2P_PID[k] && IL2P_PID[k] == f[15]) pid = k;
        if (pid < 0) return -1;
        c7 = (ctl >> 4 & 1) << 6 | (ctl >> 5 & 7) << 3 | (ctl >> 1 & 7); off = 16;
    } else if ((ctl & 3) == 1) {                          /* S frame                                             */
        pid = 0; c7 = (ctl >> 4 & 1) << 6 | (ctl >> 5 & 7) << 3 | cd << 2 | (ctl >> 2 & 3); off = 15;
        if (n != 15) return -1;
    } else {                                              /* U frame                                             */
        int op = -1; for (int k = 0; k < 8; k++) if ((ctl & ~0x10) == IL2P_UOP[k]) op = k;
        if (op < 0 || (IL2P_UC[op] >= 0 && IL2P_UC[op] != cd)) return -1;
        c7 = (ctl >> 4 & 1) << 6 | op << 3 | cd << 2; off = 15;
        if (op == 5) {                                    /* UI: a PID byte                                      */
            if (n < 16) return -1;
            for (int k = 2; k < 16; k++) if (IL2P_PID[k] && IL2P_PID[k] == f[15]) pid = k;
            if (pid < 0) return -1;
            ui = 1; off = 16;
        } else pid = 1;
    }
    if (n - off > IL2P_MAXPAY) return -1;
    hdr[0] |= (uint8_t)(ui << 6);
    for (int k = 0; k < 4; k++) hdr[1 + k] |= (uint8_t)((pid >> (3 - k) & 1) << 6);
    for (int k = 0; k < 7; k++) hdr[5 + k] |= (uint8_t)((c7 >> (6 - k) & 1) << 6);
    hdr[1] |= 0x80;                                       /* header type 1                                       */
    int cnt = n - off; for (int k = 0; k < 10; k++) hdr[2 + k] |= (uint8_t)((cnt >> (9 - k) & 1) << 7);
    return off;
}
IL2P_FN int il2p_count(const uint8_t hdr[13]) { int c = 0; for (int k = 0; k < 10; k++) c = c << 1 | (hdr[2 + k] >> 7 & 1); return c; }
/* the AX.25 header of a type 1 header into f: its length (15 or 16), -1 = not a valid header */
IL2P_FN int il2p_ax25(const uint8_t hdr[13], uint8_t *f)
{
    int ui = hdr[0] >> 6 & 1, pid = 0, c7 = 0;
    for (int k = 0; k < 4; k++) pid = pid << 1 | (hdr[1 + k] >> 6 & 1);
    for (int k = 0; k < 7; k++) c7 = c7 << 1 | (hdr[5 + k] >> 6 & 1);
    for (int i = 0; i < 12; i++) f[i < 6 ? i : i + 1] = (uint8_t)(((hdr[i] & 63) + 0x20) << 1);
    int cmd, ctl, n = 15, pf = c7 >> 6 & 1;
    if (pid == 0) { cmd = c7 >> 2 & 1; ctl = (c7 >> 3 & 7) << 5 | pf << 4 | (c7 & 3) << 2 | 1; if (ui) return -1; }
    else if (pid == 1 || ui) {
        int op = c7 >> 3 & 7; cmd = c7 >> 2 & 1; ctl = IL2P_UOP[op] | pf << 4;
        if ((op == 5) != ui) return -1;
        if (ui) { if (!IL2P_PID[pid]) return -1; f[15] = IL2P_PID[pid]; n = 16; }
    } else {
        if (!IL2P_PID[pid]) return -1;
        cmd = 1; ctl = (c7 >> 3 & 7) << 5 | pf << 4 | (c7 & 7) << 1; f[15] = IL2P_PID[pid]; n = 16;
    }
    f[6] = (uint8_t)(cmd << 7 | 0x60 | (hdr[12] >> 4) << 1);
    f[13] = (uint8_t)(!cmd << 7 | 0x60 | (hdr[12] & 15) << 1 | 1);
    f[14] = (uint8_t)ctl;
    return n;
}

/* ---------------------------------------------------------------- blocks, CRC */
/* the payload's blocks: count, small size, how many are large (large blocks come first) */
IL2P_FN void il2p_blocks(int cnt, int *nb, int *small, int *nlarge)
{
    *nb = (cnt + 238) / 239; if (!*nb) { *small = *nlarge = 0; return; }
    *small = cnt / *nb; *nlarge = cnt - *nb * *small;
}
static const uint8_t IL2P_HAM[16] = { 0x00, 0x71, 0x62, 0x13, 0x54, 0x25, 0x36, 0x47, 0x38, 0x49, 0x5a, 0x2b, 0x6c, 0x1d, 0x0e, 0x7f };
IL2P_FN int il2p_ham_dec(uint8_t c)                   /* nearest codeword (the spec's decode table, computed)  */
{
    int best = 0, bd = 9;
    for (int v = 0; v < 16; v++) { int d = __builtin_popcount((unsigned)((c & 0x7f) ^ IL2P_HAM[v])); if (d < bd) { bd = d; best = v; } }
    return best;
}
IL2P_FN uint16_t il2p_fcs(const uint8_t *f, int n)    /* the AX.25 FCS (CRC-16/X.25)                          */
{
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) { c ^= f[i]; for (int k = 0; k < 8; k++) c = c & 1 ? (uint16_t)(c >> 1 ^ 0x8408) : (uint16_t)(c >> 1); }
    return (uint16_t)~c;
}

/* ---------------------------------------------------------------- transmit: frame -> packet bytes after the sync */
IL2P_FN int il2p_encode(const uint8_t *f, int n, uint8_t *out, int crc)
{
    uint8_t *o = out; int off = il2p_hdr1(f, n, o), cnt;
    if (off < 0) {                                         /* type 0: the whole frame                            */
        if (n > IL2P_MAXPAY) return -1;
        for (int i = 0; i < 13; i++) o[i] = 0;
        for (int k = 0; k < 10; k++) o[2 + k] |= (uint8_t)((n >> (9 - k) & 1) << 7);
        off = 0;
    }
    cnt = n - off;
    il2p_scramble(o, 13); rs8_encode(o, 13, o + 13, 2, 0); o += 15;
    int nb, sm, nl; il2p_blocks(cnt, &nb, &sm, &nl);
    const uint8_t *p = f + off;
    for (int b = 0; b < nb; b++) {
        int sz = sm + (b < nl);
        for (int i = 0; i < sz; i++) o[i] = p[i];
        il2p_scramble(o, sz); rs8_encode(o, sz, o + sz, 16, 0);
        o += sz + 16; p += sz;
    }
    if (crc) { uint16_t c = il2p_fcs(f, n); for (int k = 3; k >= 0; k--) *o++ = IL2P_HAM[c >> (4 * k) & 15]; }
    return (int)(o - out);
}

/* ---------------------------------------------------------------- receive: line bits -> frames */
struct il2p_rx {
    uint32_t sr; int inv;                     /* the last 24 line bits; the packet was upside down             */
    int state, nbit, need, got, cnt, type1, crc_on; uint8_t cur;
    uint8_t buf[IL2P_MAXPKT];
    uint8_t frame[IL2P_MAXFRAME]; int flen, fixed;   /* the result                                              */
    uint32_t pkts, hdr_bad, pay_bad, crc_bad;
};
IL2P_FN void il2p_rx_init(struct il2p_rx *r, int crc_on)
{ uint8_t *z = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) z[i] = 0; r->crc_on = crc_on; rs8_init(); }
IL2P_FN int il2p__sync(uint32_t sr, int *inv)          /* the sync word with at most one wrong bit, either way up */
{
    uint32_t x = (sr ^ IL2P_SYNC) & 0xFFFFFF;
    if (__builtin_popcount(x) <= 1) { *inv = 0; return 1; }
    if (__builtin_popcount(x ^ 0xFFFFFF) <= 1) { *inv = 1; return 1; }
    return 0;
}
/* the payload after the header: 1 = a frame in r->frame, -1 = refused */
IL2P_FN int il2p__finish(struct il2p_rx *r)
{
    uint8_t *h = r->buf; int fixed = r->fixed;
    int nb, sm, nl; il2p_blocks(r->cnt, &nb, &sm, &nl);
    int fl = 0;
    if (r->type1) {                                       /* a 2-check-byte header can be "corrected" into  */
        fl = il2p_ax25(h, r->frame);                      /* another one: calls must look like calls        */
        for (int c = 0; c < 2 && fl > 0; c++) {
            int end = 0;
            for (int i = 0; i < 6; i++) {
                int ch = (h[c * 6 + i] & 63) + 0x20, al = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
                if (ch == ' ') end = 1; else if (!al || end) fl = -1;
            }
            if (!(h[c * 6] & 63)) fl = -1;
        }
        if (fl < 0) { r->hdr_bad++; return -1; }
    }
    uint8_t *p = h + 15;
    for (int b = 0; b < nb; b++) {
        int sz = sm + (b < nl), e = rs8_decode(p, sz + 16, 16, 0, 0);
        if (e < 0) { r->pay_bad++; return -1; }
        fixed += e; il2p_descramble(p, sz);
        if (fl + sz > IL2P_MAXFRAME) { r->pay_bad++; return -1; }
        for (int i = 0; i < sz; i++) r->frame[fl++] = p[i];
        p += sz + 16;
    }
    if (r->crc_on) {
        uint16_t c = 0; for (int k = 0; k < 4; k++) c = (uint16_t)(c << 4 | il2p_ham_dec(p[k]));
        if (c != il2p_fcs(r->frame, fl)) { r->crc_bad++; return -1; }
    }
    if (fl < 15) { r->pay_bad++; return -1; }
    r->flen = fl; r->fixed = fixed; r->pkts++;
    return 1;
}
/* one line bit (1 = mark); 1 = a frame is ready in r->frame (length r->flen, r->fixed bytes corrected) */
IL2P_FN int il2p_rx_bit(struct il2p_rx *r, int bit)
{
    r->sr = (r->sr << 1 | (uint32_t)(bit & 1)) & 0xFFFFFF;
    if (!r->state) {
        int inv; if (!il2p__sync(r->sr, &inv)) return 0;
        r->inv = inv; r->state = 1; r->nbit = 0; r->got = 0; r->need = 15; r->fixed = 0; return 0;
    }
    r->cur = (uint8_t)(r->cur << 1 | ((bit ^ r->inv) & 1));
    if (++r->nbit < 8) return 0;
    r->nbit = 0; r->buf[r->got++] = r->cur;
    if (r->got < r->need) return 0;
    if (r->state == 1) {                                   /* the header                                          */
        int e = rs8_decode(r->buf, 15, 2, 0, 0);
        if (e < 0) { r->hdr_bad++; r->state = 0; return 0; }
        r->fixed = e; il2p_descramble(r->buf, 13);
        r->cnt = il2p_count(r->buf); r->type1 = r->buf[1] >> 7 & 1;
        int nb, sm, nl; il2p_blocks(r->cnt, &nb, &sm, &nl);
        r->need = 15 + r->cnt + 16 * nb + (r->crc_on ? 4 : 0);
        if (r->need > IL2P_MAXPKT || (!r->type1 && r->cnt < 15)) { r->hdr_bad++; r->state = 0; return 0; }
        r->state = 2;
        if (r->got < r->need) return 0;
    }
    r->state = 0;
    return il2p__finish(r) > 0;
}
#endif
