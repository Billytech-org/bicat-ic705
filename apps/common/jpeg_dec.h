/* Baseline JPEG decoder for B-ICAT apps, written from ITU-T T.81 | ISO/IEC 10918-1 (09/92) and, for the colour
 * space, ITU-T T.871 (JFIF). Own code: no libjpeg, no stb_image, no other implementation opened (docs/rewrite/sstv24.md).
 * Freestanding (no libc / libm / malloc), streaming: one MCU row at a time into imgscale.h, so a 12-megapixel photo
 * goes to an SSTV picture without a frame buffer. Heap: sizeof(struct jpgd) (~5.5 KB) + isc_need(tw, 8 * Vmax).
 *
 *   Supported: SOF0 baseline and SOF1 extended sequential, Huffman, 8-bit samples (T.81 Annex B, F); 1 or 3
 *   components, interleaved scan (B.2.3), sampling factors 1, 2, 4 (4:4:4, 4:2:2, 4:2:0, 4:1:1, 4:4:0 ...); restart
 *   intervals (B.2.4.4, E.2.4: RSTm, predictions reset); APP14 "Adobe" transform 0 (RGB) and the JFIF YCbCr of T.871;
 *   Huffman table ids 0 and 1 (all a baseline file may use).
 *   Not supported (refused with an error code): progressive (SOF2), lossless, hierarchical, arithmetic coding, 12-bit,
 *   CMYK, non-interleaved colour scans, DNL. Such a picture is skipped by the app.
 *   Speed: with a source 8x or more larger than the target, only the DC coefficients are used (each 8 x 8 block is
 *   one pixel: its mean, A.3.3 with u = v = 0), the AC coefficients are only Huffman-skipped.
 *
 *   struct jpgd D; jpgd_head(&D, rd, ctx)  -> 0, D.w, D.h        (rd(ctx, buf, n): bytes read, 0 at the end)
 *   jpgd_start(&D, &S, tw, th, fill, work, size)   then  isc_row(&S, rgb) for each of the th target rows
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef JPEG_DEC_H
#define JPEG_DEC_H
#include "jpeg_tab.h"
#include "imgscale.h"

enum { JPGD_OK = 0, JPGD_E_READ = -1, JPGD_E_FORMAT = -2, JPGD_E_UNSUP = -3, JPGD_E_PROGRESSIVE = -4, JPGD_E_DATA = -5, JPGD_E_MEM = -6 };

struct jpgd_huff {                           /* T.81 F.2.2.3 decoder tables, plus an 8-bit look-ahead (ours)     */
    int32_t maxcode[18]; int16_t valptr[17]; uint16_t mincode[17];
    uint8_t val[256]; uint16_t look[256];    /* look[next 8 bits] = length << 8 | value, 0 = code longer than 8  */
    uint8_t ok;
};
struct jpgd {
    int (*rd)(void *ctx, uint8_t *b, int n); void *rctx;
    uint8_t ib[512]; int ip, il, eof;
    uint32_t acc; int nb; int marker;        /* entropy bit buffer; a marker met inside the entropy data          */
    uint16_t qt[4][64];                      /* quantisation tables, zigzag order (B.2.4.1)                       */
    struct jpgd_huff ht[2][2];               /* [0] DC, [1] AC; table ids 0..1 (baseline, B.2.4.2)                */
    int w, h, nc, hmax, vmax, ri, adobe, ns;
    uint8_t cid[3], ch[3], cv[3], ctq[3], ctd[3], cta[3], csx[3], csy[3], cb0[3];
    int pred[3];
    int dc_only, bs, mw, mh, mcux, mcuy, mrow, todo;  /* block size 8 / 1, MCU size in pixels, MCU grid, next MCU row, MCUs to the restart */
    uint8_t blk[10][64];                     /* one MCU's blocks after the IDCT                                    */
};

static int jpgd__byte(struct jpgd *d)        /* next byte of the file, -1 at the end                              */
{
    if (d->ip >= d->il) {
        if (d->eof) return -1;
        d->il = d->rd(d->rctx, d->ib, (int)sizeof d->ib); d->ip = 0;
        if (d->il <= 0) { d->il = 0; d->eof = 1; return -1; }
    }
    return d->ib[d->ip++];
}
static int jpgd__u16(struct jpgd *d) { int a = jpgd__byte(d), b = jpgd__byte(d); return a < 0 || b < 0 ? -1 : a << 8 | b; }
static int jpgd__skip(struct jpgd *d, int n) { while (n-- > 0) if (jpgd__byte(d) < 0) return -1; return 0; }
/* the next marker code (B.1.1.2: X'FF' then a non-zero, non-X'FF' byte; fill bytes X'FF' skipped) */
static int jpgd__marker(struct jpgd *d)
{
    int c;
    do { c = jpgd__byte(d); } while (c >= 0 && c != 0xFF);
    do { c = jpgd__byte(d); } while (c == 0xFF);
    return c;
}
/* entropy-coded data bits (F.2.2.5 NEXTBIT, B.1.1.5 stuffing: X'FF00' is X'FF'); a marker stops the data: zeros follow */
static void jpgd__fill(struct jpgd *d)
{
    while (d->nb <= 24) {
        int b = 0;
        if (!d->marker) {
            b = jpgd__byte(d);
            if (b < 0) { d->marker = 0xD9; b = 0; }
            else if (b == 0xFF) {
                int c = jpgd__byte(d);
                while (c == 0xFF) c = jpgd__byte(d);
                if (c != 0) { d->marker = c < 0 ? 0xD9 : c; b = 0; }
            }
        }
        d->acc |= (uint32_t)b << (24 - d->nb); d->nb += 8;
    }
}
static inline int jpgd__bits(struct jpgd *d, int n)  /* RECEIVE (F.2.2.4): n bits, MSB first                       */
{
    if (n == 0) return 0;
    if (d->nb < n) jpgd__fill(d);
    int v = (int)(d->acc >> (32 - n)); d->acc <<= n; d->nb -= n; return v;
}
static inline int jpgd__extend(int v, int t) { return v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }   /* EXTEND, Figure F.12 */
static int jpgd__decode(struct jpgd *d, const struct jpgd_huff *h)   /* DECODE, Figure F.16 (+ look-ahead)        */
{
    if (d->nb < 16) jpgd__fill(d);
    uint16_t l = h->look[d->acc >> 24];
    if (l) { int n = l >> 8; d->acc <<= n; d->nb -= n; return l & 0xff; }
    int code = (int)(d->acc >> 31); d->acc <<= 1; d->nb--;
    int i = 1;
    while (i <= 16 && code > h->maxcode[i]) { code = code << 1 | (int)(d->acc >> 31); d->acc <<= 1; d->nb--; i++; }
    if (i > 16) return -1;
    return h->val[(h->valptr[i] + code - h->mincode[i]) & 0xff];
}
/* DHT segment -> decoder tables: Annex C (sizes, codes) then F.2.2.3 Figure F.15 (MINCODE, MAXCODE, VALPTR) */
static int jpgd__dht(struct jpgd *d, int len)
{
    while (len > 0) {
        int tc = jpgd__byte(d); if (tc < 0) return JPGD_E_READ;
        uint8_t bits[16]; int n = 0;
        for (int i = 0; i < 16; i++) { int b = jpgd__byte(d); if (b < 0) return JPGD_E_READ; bits[i] = (uint8_t)b; n += b; }
        if ((tc >> 4) > 1 || n > 256) return JPGD_E_FORMAT;
        if ((tc & 15) > 1) return JPGD_E_UNSUP;                            /* ids 2, 3: SOF1 only, not met     */
        struct jpgd_huff *h = &d->ht[tc >> 4][tc & 15];
        for (int i = 0; i < n; i++) { int b = jpgd__byte(d); if (b < 0) return JPGD_E_READ; h->val[i] = (uint8_t)b; }
        len -= 17 + n;
        uint8_t size[256]; uint16_t code[256];
        if (jpg_codes(bits, size, code) != n) return JPGD_E_FORMAT;
        int j = 0;
        for (int l = 1; l <= 16; l++) {
            if (bits[l - 1]) { h->valptr[l] = (int16_t)j; h->mincode[l] = code[j]; j += bits[l - 1]; h->maxcode[l] = code[j - 1]; }
            else h->maxcode[l] = -1;
        }
        h->maxcode[17] = 0x7fffffff;
        for (int i = 0; i < 256; i++) h->look[i] = 0;
        for (int k = 0; k < n; k++) if (size[k] <= 8) {
            int sh = 8 - size[k]; uint32_t c0 = (uint32_t)code[k] << sh;
            for (uint32_t c = 0; c < (1u << sh); c++) h->look[c0 | c] = (uint16_t)(size[k] << 8 | h->val[k]);
        }
        h->ok = 1;
    }
    return len == 0 ? 0 : JPGD_E_FORMAT;
}
/* parse up to the first SOS (B.2.1 high-level syntax); the picture's size in d->w x d->h */
static int jpgd_head(struct jpgd *d, int (*rd)(void *, uint8_t *, int), void *ctx)
{
    { uint8_t *p = (uint8_t *)d; for (uint32_t i = 0; i < sizeof *d; i++) p[i] = 0; }
    d->rd = rd; d->rctx = ctx;
    jpg_basis();
    if (jpgd__byte(d) != 0xFF || jpgd__byte(d) != 0xD8) return JPGD_E_FORMAT;   /* SOI                       */
    int sof = 0;
    for (;;) {
        int m = jpgd__marker(d);
        if (m < 0) return JPGD_E_READ;
        if (m == 0xD9) return JPGD_E_FORMAT;                                  /* EOI before a scan              */
        if (m >= 0xD0 && m <= 0xD7) continue;                                 /* stray RST: no length           */
        int len = jpgd__u16(d); if (len < 2) return JPGD_E_FORMAT; len -= 2;
        if (m == 0xDB) {                                                      /* DQT B.2.4.1                     */
            while (len > 0) {
                int pq = jpgd__byte(d); if (pq < 0) return JPGD_E_READ;
                if ((pq & 15) > 3) return JPGD_E_FORMAT;
                for (int k = 0; k < 64; k++) d->qt[pq & 15][k] = (uint16_t)((pq >> 4) ? jpgd__u16(d) : jpgd__byte(d));
                len -= 65 + ((pq >> 4) ? 64 : 0);
            }
            if (len) return JPGD_E_FORMAT;
        } else if (m == 0xC4) { int r = jpgd__dht(d, len); if (r) return r; }
        else if (m == 0xDD) { d->ri = jpgd__u16(d); if (len != 2) return JPGD_E_FORMAT; }   /* DRI B.2.4.4         */
        else if (m == 0xC0 || m == 0xC1) {                                    /* SOF0 / SOF1 B.2.2               */
            if (jpgd__byte(d) != 8) return JPGD_E_UNSUP;                      /* P: 8-bit samples only          */
            d->h = jpgd__u16(d); d->w = jpgd__u16(d); d->nc = jpgd__byte(d);
            if (d->h <= 0 || d->w <= 0) return JPGD_E_UNSUP;                  /* height 0 = DNL                 */
            if (d->nc != 1 && d->nc != 3) return JPGD_E_UNSUP;
            if (len != 6 + 3 * d->nc) return JPGD_E_FORMAT;
            d->hmax = d->vmax = 1;
            for (int i = 0; i < d->nc; i++) {
                d->cid[i] = (uint8_t)jpgd__byte(d); int hv = jpgd__byte(d); d->ctq[i] = (uint8_t)(jpgd__byte(d) & 3);
                d->ch[i] = (uint8_t)(hv >> 4); d->cv[i] = (uint8_t)(hv & 15);
                if (d->ch[i] != 1 && d->ch[i] != 2 && d->ch[i] != 4) return JPGD_E_UNSUP;
                if (d->cv[i] != 1 && d->cv[i] != 2 && d->cv[i] != 4) return JPGD_E_UNSUP;
                if (d->ch[i] > d->hmax) d->hmax = d->ch[i];
                if (d->cv[i] > d->vmax) d->vmax = d->cv[i];
            }
            if (d->nc == 1) d->ch[0] = d->cv[0] = (uint8_t)(d->hmax = d->vmax = 1);   /* A.2.2: one block per MCU */
            sof = 1;
        } else if (m == 0xC2 || m == 0xC6 || m == 0xCA || m == 0xCE) return JPGD_E_PROGRESSIVE;
        else if ((m >= 0xC3 && m <= 0xCF) && m != 0xC4 && m != 0xC8 && m != 0xCC) return JPGD_E_UNSUP;
        else if (m == 0xEE && len >= 12) {                                    /* APP14 "Adobe": the transform   */
            uint8_t a[12]; for (int i = 0; i < 12; i++) a[i] = (uint8_t)jpgd__byte(d);
            if (a[0] == 'A' && a[1] == 'd' && a[2] == 'o' && a[3] == 'b' && a[4] == 'e') d->adobe = 1 + a[11];
            if (jpgd__skip(d, len - 12)) return JPGD_E_READ;
        } else if (m == 0xDA) {                                               /* SOS B.2.3                       */
            if (!sof) return JPGD_E_FORMAT;
            d->ns = jpgd__byte(d);
            if (d->ns != d->nc) return JPGD_E_UNSUP;                          /* non-interleaved colour scans   */
            int blocks = 0;
            for (int i = 0; i < d->ns; i++) {
                int id = jpgd__byte(d), t = jpgd__byte(d), k;
                for (k = 0; k < d->nc && d->cid[k] != id; k++) { }
                if (k != i) return JPGD_E_UNSUP;                              /* components in frame order      */
                d->ctd[i] = (uint8_t)(t >> 4 & 3); d->cta[i] = (uint8_t)(t & 3);
                if (d->ctd[i] > 1 || d->cta[i] > 1) return JPGD_E_UNSUP;
                if (!d->ht[0][d->ctd[i]].ok || !d->ht[1][d->cta[i]].ok) return JPGD_E_FORMAT;
                d->cb0[i] = (uint8_t)blocks; blocks += d->ch[i] * d->cv[i];
                d->csx[i] = (uint8_t)(d->hmax / d->ch[i] == 4 ? 2 : d->hmax / d->ch[i] == 2); d->csy[i] = (uint8_t)(d->vmax / d->cv[i] == 4 ? 2 : d->vmax / d->cv[i] == 2);
            }
            if (blocks > 10) return JPGD_E_FORMAT;                            /* B.2.3: at most 10 per MCU      */
            int ss = jpgd__byte(d), se = jpgd__byte(d), a = jpgd__byte(d);
            if (ss != 0 || se != 63 || a != 0) return JPGD_E_PROGRESSIVE;
            return JPGD_OK;
        } else if (jpgd__skip(d, len)) return JPGD_E_READ;                    /* APPn, COM, ...                 */
    }
}
/* the IDCT of T.81 A.3.3 on one block (coef: natural order, dequantised), level shift +128 (A.3.1), clamped */
static void jpgd__idct(const int32_t *S, uint8_t *out, int nz_ac)
{
    if (!nz_ac) {                                                         /* DC only: a flat block          */
        int v = 128 + (int)((S[0] * (int64_t)jpg_M[0][0] * jpg_M[0][0] + (1 << 25)) >> 26);
        uint8_t p = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        for (int i = 0; i < 64; i++) out[i] = p;
        return;
    }
    int32_t t[64];
    for (int v = 0; v < 8; v++) {                                         /* rows: sum over u                */
        const int32_t *s = S + v * 8; int32_t *o = t + v * 8;
        if (!(s[0] | s[1] | s[2] | s[3] | s[4] | s[5] | s[6] | s[7])) { for (int x = 0; x < 8; x++) o[x] = 0; continue; }
        for (int x = 0; x < 8; x++) { int64_t a = 0; for (int u = 0; u < 8; u++) a += (int64_t)s[u] * jpg_M[x][u]; o[x] = (int32_t)((a + (1 << 10)) >> 11); }
    }
    for (int x = 0; x < 8; x++) for (int y = 0; y < 8; y++) {             /* columns: sum over v             */
        int64_t a = 0; for (int v = 0; v < 8; v++) a += (int64_t)t[v * 8 + x] * jpg_M[y][v];
        int p = 128 + (int)((a + (1 << 14)) >> 15);
        out[y * 8 + x] = (uint8_t)(p < 0 ? 0 : p > 255 ? 255 : p);
    }
}
/* one block of component c: Huffman decode (F.2.2.1 DC, F.2.2.2 AC, Figure F.13), dequantise, IDCT */
static int jpgd__block(struct jpgd *d, int c, uint8_t *out, int need)
{
    const struct jpgd_huff *hd = &d->ht[0][d->ctd[c]], *ha = &d->ht[1][d->cta[c]];
    const uint16_t *q = d->qt[d->ctq[c]];
    int t = jpgd__decode(d, hd); if (t < 0 || t > 11) return JPGD_E_DATA;
    d->pred[c] += t ? jpgd__extend(jpgd__bits(d, t), t) : 0;
    int32_t S[64]; int nz = 0;
    if (need && !d->dc_only) for (int i = 0; i < 64; i++) S[i] = 0;
    for (int k = 1; k < 64; ) {
        int rs = jpgd__decode(d, ha); if (rs < 0) return JPGD_E_DATA;
        int r = rs >> 4, s = rs & 15;
        if (!s) { if (r != 15) break; k += 16; continue; }                    /* EOB / ZRL                       */
        k += r; if (k > 63) return JPGD_E_DATA;
        int v = jpgd__extend(jpgd__bits(d, s), s);
        if (need && !d->dc_only) { S[jpg_zz[k]] = v * q[k]; nz = 1; }
        k++;
    }
    if (!need) return 0;
    if (d->dc_only) { int v = 128 + (d->pred[c] * q[0] + (d->pred[c] >= 0 ? 4 : -4)) / 8; out[0] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); return 0; }
    S[0] = d->pred[c] * q[0];
    jpgd__idct(S, out, nz);
    return 0;
}
static int jpgd__restart(struct jpgd *d)     /* E.2.4: at the end of an interval, RSTm; bits and predictions reset */
{
    d->acc = 0; d->nb = 0;
    if (!d->marker) { int m = jpgd__marker(d); if (m < 0) return JPGD_E_READ; d->marker = m; }
    if (d->marker < 0xD0 || d->marker > 0xD7) return JPGD_E_DATA;
    d->marker = 0; d->pred[0] = d->pred[1] = d->pred[2] = 0; d->todo = d->ri;
    return 0;
}
static inline uint8_t jpgd__clip(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
/* imgscale producer: decode MCU rows until the band holds row s->sy */
static int jpgd__fill_band(void *ctx, struct isc *s)
{
    struct jpgd *d = (struct jpgd *)ctx;
    for (;;) {
        if (d->mrow >= d->mcuy || d->marker == 0xD9) return 0;          /* the end, or the data ended (EOI / file end) */
        int y0 = d->mrow * d->mh, n = d->mh; if (y0 + n > s->sh) n = s->sh - y0;
        int need = 0; isc_band(s, y0, n);
        for (int r = 0; r < n; r++) need |= isc_row_used(s, r);
        int bs = d->bs, bsh = bs == 8 ? 3 : 0;
        for (int mx = 0; mx < d->mcux; mx++) {
            if (d->ri && d->todo == 0) { int e = jpgd__restart(d); if (e) return e; }
            for (int c = 0; c < d->nc; c++) for (int b = 0; b < d->ch[c] * d->cv[c]; b++) { int e = jpgd__block(d, c, d->blk[d->cb0[c] + b], need); if (e) return e; }
            if (d->ri) d->todo--;
            if (!need) continue;
            int x0 = mx * d->mw;
            for (int r = 0; r < n; r++) {
                if (!isc_row_used(s, r)) continue;
                for (int px = 0; px < d->mw && x0 + px < s->sw; px++) {
                    int v[3];
                    for (int c = 0; c < d->nc; c++) {                             /* the sample of component c       */
                        int sx = px >> d->csx[c], sy = r >> d->csy[c];           /* (box upsampling of chroma)      */
                        v[c] = d->blk[d->cb0[c] + (sy >> bsh) * d->ch[c] + (sx >> bsh)][(sy & (bs - 1)) * bs + (sx & (bs - 1))];
                    }
                    if (d->nc == 1) isc_px(s, r, x0 + px, v[0], v[0], v[0]);
                    else if (d->adobe == 1) isc_px(s, r, x0 + px, v[0], v[1], v[2]);   /* Adobe transform 0: RGB */
                    else {                                                         /* T.871 section 7, Q16          */
                        int Y = v[0] << 16, cb = v[1] - 128, cr = v[2] - 128;
                        isc_px(s, r, x0 + px, jpgd__clip((Y + 91881 * cr + 32768) >> 16), jpgd__clip((Y - 22554 * cb - 46802 * cr + 32768) >> 16),
                               jpgd__clip((Y + 116130 * cb + 32768) >> 16));
                    }
                }
            }
        }
        d->mrow++;
        if (s->sy >= y0 && s->sy < y0 + n) return 1;
    }
}
/* prepare the decode to a tw x th target (fill: crop to its aspect ratio), work memory for the scaler */
static int jpgd_start(struct jpgd *d, struct isc *s, int tw, int th, int fill, uint8_t *work, uint32_t size)
{
    d->dc_only = d->w >= 8 * tw && d->h >= 8 * th;                     /* 1/8 is still at least the target */
    if (fill && !d->dc_only) {                                          /* the crop is what counts           */
        int cw = d->w, chh = d->h;
        if ((int64_t)d->w * th > (int64_t)d->h * tw) cw = (int)((int64_t)d->h * tw / th); else chh = (int)((int64_t)d->w * th / tw);
        d->dc_only = cw >= 8 * tw && chh >= 8 * th;
    }
    d->bs = d->dc_only ? 1 : 8;
    d->mw = d->hmax * d->bs; d->mh = d->vmax * d->bs;
    int fw = 8 * d->hmax, fh = 8 * d->vmax;                            /* the MCU grid (A.2.4)              */
    d->mcux = (d->w + fw - 1) / fw; d->mcuy = (d->h + fh - 1) / fh;
    int sw = d->dc_only ? (d->w + 7) / 8 : d->w, sh = d->dc_only ? (d->h + 7) / 8 : d->h;
    if (isc_init(s, sw, sh, tw, th, fill, d->mh, work, size)) return JPGD_E_MEM;
    s->fill = jpgd__fill_band; s->ctx = d;
    d->mrow = 0; d->todo = d->ri; d->pred[0] = d->pred[1] = d->pred[2] = 0;
    return JPGD_OK;
}
#endif
