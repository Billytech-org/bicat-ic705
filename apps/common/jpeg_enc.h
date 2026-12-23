/* Baseline JPEG encoder for B-ICAT apps, written from ITU-T T.81 | ISO/IEC 10918-1 (09/92): sequential DCT,
 * Huffman, 8-bit (Annex A, B, F.1), with the example tables of Annex K (K.1 quantisation, K.3 Huffman) and the JFIF
 * file format and colour space of ITU-T T.871. Own code: no libjpeg / stb / other implementation opened.
 * Streaming: rows go in one at a time (an SSTV picture as it is received); every 16 rows one MCU row (4:2:0: four Y
 * blocks, one Cb, one Cr) is coded and written. Heap: sizeof(struct jpge) (~4.4 KB) + jpge_need(w) = 32 x w (rounded
 * up to 16) bytes: 25.6 KB for PD 290 (800 wide), 10.2 KB for 320.
 *   jpge_begin(&E, w, h, quality, comment, wr, ctx, work, size); jpge_row(&E, rgb) x h; jpge_end(&E)
 *   (wr(ctx, buf, n): bytes written; fewer = error (card full): the encoder stops writing, E.err set)
 * jpge_end() also completes a picture that got fewer than h rows (the rest is black, as a cut BMP shows it).
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef JPEG_ENC_H
#define JPEG_ENC_H
#include "jpeg_tab.h"

/* T.81 Annex K.1, Tables K.1 (luminance) and K.2 (chrominance), in natural order */
static const uint8_t jpge_k1[64] = {
    16, 11, 10, 16, 24, 40, 51, 61,   12, 12, 14, 19, 26, 58, 60, 55,   14, 13, 16, 24, 40, 57, 69, 56,
    14, 17, 22, 29, 51, 87, 80, 62,   18, 22, 37, 56, 68, 109, 103, 77,  24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99 };
static const uint8_t jpge_k2[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,   18, 21, 26, 66, 99, 99, 99, 99,   24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,   99, 99, 99, 99, 99, 99, 99, 99,   99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,   99, 99, 99, 99, 99, 99, 99, 99 };
/* Annex K.3: BITS (16 counts) then HUFFVAL, Tables K.3 (DC lum), K.4 (DC chrom), K.5 (AC lum), K.6 (AC chrom) */
static const uint8_t jpge_dc_l[16 + 12] = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0,  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t jpge_dc_c[16 + 12] = { 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0,  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t jpge_ac_l[16 + 162] = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d,
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa };
static const uint8_t jpge_ac_c[16 + 162] = { 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77,
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa };

struct jpge {
    int (*wr)(void *ctx, const uint8_t *b, int n); void *ctx; int err;
    int w, h, w16, y, rows;                  /* size, w rounded up to 16, rows given, rows in the current band  */
    uint8_t q[2][64];                        /* quantisation tables, zigzag order (as written in DQT)            */
    uint32_t rq[2][64];                      /* 2^20 / Q, natural order                                          */
    uint16_t co[4][256]; uint8_t si[4][256]; /* EHUFCO / EHUFSI (C.3): 0 DC lum, 1 AC lum, 2 DC chr, 3 AC chr  */
    int pred[3]; uint32_t bb; int nbits;     /* DC predictions, bit buffer                                       */
    uint8_t ob[256]; int on;
    uint8_t *Y; uint16_t *Cb, *Cr;           /* band: 16 Y rows, 8 rows of 2 x 2 chroma sums (heap)              */
};
static uint32_t jpge_need(int w) { uint32_t w16 = ((uint32_t)w + 15u) & ~15u; return 16u * w16 + 2u * 8u * (w16 / 2u) * 2u; }
static void jpge__flushout(struct jpge *e)
{
    if (e->on && !e->err && e->wr(e->ctx, e->ob, e->on) != e->on) e->err = 1;
    e->on = 0;
}
static void jpge__byte(struct jpge *e, int b) { e->ob[e->on++] = (uint8_t)b; if (e->on == (int)sizeof e->ob) jpge__flushout(e); }
static void jpge__u16(struct jpge *e, int v) { jpge__byte(e, v >> 8); jpge__byte(e, v & 255); }
static void jpge__bits(struct jpge *e, uint32_t code, int n)   /* F.1.2.3: MSB first, X'FF' followed by X'00'    */
{
    e->bb = e->bb << n | (code & ((1u << n) - 1u)); e->nbits += n;
    while (e->nbits >= 8) { int b = (int)(e->bb >> (e->nbits - 8)) & 255; e->nbits -= 8; jpge__byte(e, b); if (b == 0xFF) jpge__byte(e, 0); }
}
static void jpge__table(struct jpge *e, int t, const uint8_t *spec)   /* Annex C.3: EHUFCO / EHUFSI by value     */
{
    uint8_t size[256]; uint16_t code[256];
    int n = jpg_codes(spec, size, code);
    for (int k = 0; k < n; k++) { e->co[t][spec[16 + k]] = code[k]; e->si[t][spec[16 + k]] = size[k]; }
}
static void jpge__dht(struct jpge *e, int tc_th, const uint8_t *spec, int nv)
{
    jpge__byte(e, 0xFF); jpge__byte(e, 0xC4); jpge__u16(e, 2 + 1 + 16 + nv); jpge__byte(e, tc_th);
    for (int i = 0; i < 16 + nv; i++) jpge__byte(e, spec[i]);
}
/* quality 1..100: the Annex K tables scaled by the usual convention (50 = Annex K as printed, 100 = all 1) */
static int jpge_begin(struct jpge *e, int w, int h, int quality, const char *comment,
                      int (*wr)(void *, const uint8_t *, int), void *ctx, uint8_t *work, uint32_t size)
{
    { uint8_t *p = (uint8_t *)e; for (uint32_t i = 0; i < sizeof *e; i++) p[i] = 0; }
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535 || size < jpge_need(w)) return -1;
    e->wr = wr; e->ctx = ctx; e->w = w; e->h = h; e->w16 = (w + 15) & ~15;
    e->Y = work; e->Cb = (uint16_t *)(work + 16 * e->w16); e->Cr = e->Cb + 8 * (e->w16 / 2);
    jpg_basis();
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    int sc = quality < 50 ? 5000 / quality : 200 - 2 * quality;      /* percent of the Annex K values            */
    for (int k = 0; k < 64; k++) for (int t = 0; t < 2; t++) {
        int v = ((t ? jpge_k2 : jpge_k1)[jpg_zz[k]] * sc + 50) / 100; if (v < 1) v = 1; if (v > 255) v = 255;
        e->q[t][k] = (uint8_t)v; e->rq[t][jpg_zz[k]] = (1u << 20) / (uint32_t)v;
    }
    jpge__table(e, 0, jpge_dc_l); jpge__table(e, 1, jpge_ac_l); jpge__table(e, 2, jpge_dc_c); jpge__table(e, 3, jpge_ac_c);
    static const uint8_t jfif[18] = { 0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 2, 0, 0, 1, 0, 1 };   /* SOI, APP0 (T.871 10.1) */
    for (int i = 0; i < 18; i++) jpge__byte(e, jfif[i]);
    jpge__byte(e, 0); jpge__byte(e, 0);                                /* no thumbnail                               */
    if (comment && comment[0]) { int n = 0; while (comment[n] && n < 200) n++;  /* COM (B.2.4.5)                    */
        jpge__byte(e, 0xFF); jpge__byte(e, 0xFE); jpge__u16(e, n + 2); for (int i = 0; i < n; i++) jpge__byte(e, comment[i]); }
    for (int t = 0; t < 2; t++) { jpge__byte(e, 0xFF); jpge__byte(e, 0xDB); jpge__u16(e, 67); jpge__byte(e, t); for (int k = 0; k < 64; k++) jpge__byte(e, e->q[t][k]); }   /* DQT */
    static const uint8_t sof[10] = { 0xFF, 0xC0, 0, 17, 8 };          /* SOF0 (B.2.2), then Y, X, Nf = 3            */
    for (int i = 0; i < 5; i++) jpge__byte(e, sof[i]);
    jpge__u16(e, h); jpge__u16(e, w); jpge__byte(e, 3);
    jpge__byte(e, 1); jpge__byte(e, 0x22); jpge__byte(e, 0);          /* Y 2 x 2, Tq 0                              */
    jpge__byte(e, 2); jpge__byte(e, 0x11); jpge__byte(e, 1);          /* Cb, Cr 1 x 1, Tq 1                         */
    jpge__byte(e, 3); jpge__byte(e, 0x11); jpge__byte(e, 1);
    jpge__dht(e, 0x00, jpge_dc_l, 12); jpge__dht(e, 0x10, jpge_ac_l, 162); jpge__dht(e, 0x01, jpge_dc_c, 12); jpge__dht(e, 0x11, jpge_ac_c, 162);
    static const uint8_t sos[14] = { 0xFF, 0xDA, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 };   /* SOS (B.2.3) */
    for (int i = 0; i < 14; i++) jpge__byte(e, sos[i]);
    return e->err ? -1 : 0;
}
/* one 8 x 8 block (level-shifted samples, natural order): FDCT (A.3.3), quantise (A.3.4), code (F.1.2.1, F.1.2.2) */
static void jpge__block(struct jpge *e, const int16_t *s, int c)
{
    int t = c ? 1 : 0, hd = c ? 2 : 0, ha = c ? 3 : 1;
    int32_t m[64]; int16_t zz[64];
    for (int y = 0; y < 8; y++) for (int u = 0; u < 8; u++) {           /* rows: sum over x                           */
        int32_t a = 0; for (int x = 0; x < 8; x++) a += s[y * 8 + x] * jpg_M[x][u];
        m[y * 8 + u] = (a + (1 << 9)) >> 10;
    }
    for (int v = 0; v < 8; v++) for (int u = 0; u < 8; u++) {           /* columns: sum over y, then quantise         */
        int64_t a = 0; for (int y = 0; y < 8; y++) a += (int64_t)jpg_M[y][v] * m[y * 8 + u];
        int32_t S = (int32_t)((a + (1 << 15)) >> 16);                   /* the coefficient, rounded                    */
        int32_t q = (int32_t)(((int64_t)(S < 0 ? -S : S) * e->rq[t][v * 8 + u] + (1 << 19)) >> 20);
        zz[v * 8 + u] = (int16_t)(S < 0 ? -q : q);
    }
    int diff = zz[0] - e->pred[c]; e->pred[c] = zz[0];
    int ad = diff < 0 ? -diff : diff, ssss = 0; while (ad >> ssss) ssss++;   /* SSSS: Table F.1                    */
    jpge__bits(e, e->co[hd][ssss], e->si[hd][ssss]);
    if (ssss) jpge__bits(e, (uint32_t)(diff < 0 ? diff - 1 : diff), ssss);      /* F.1.2.1: negative: diff - 1      */
    int run = 0;
    for (int k = 1; k < 64; k++) {
        int v = zz[jpg_zz[k]];
        if (!v) { run++; continue; }
        while (run > 15) { jpge__bits(e, e->co[ha][0xF0], e->si[ha][0xF0]); run -= 16; }   /* ZRL               */
        int av = v < 0 ? -v : v, s = 0; while (av >> s) s++;
        jpge__bits(e, e->co[ha][run << 4 | s], e->si[ha][run << 4 | s]);
        jpge__bits(e, (uint32_t)(v < 0 ? v - 1 : v), s);
        run = 0;
    }
    if (run) jpge__bits(e, e->co[ha][0], e->si[ha][0]);                 /* EOB                                         */
}
static void jpge__band(struct jpge *e)        /* code the 16-row band (rows past e->rows repeat the last one)     */
{
    int16_t b[64];
    if (e->rows & 1) {                                                 /* an odd last row: its chroma pair is single  */
        int r = (e->rows - 1) / 2;
        for (int x = 0; x < e->w16 / 2; x++) { e->Cb[r * (e->w16 / 2) + x] *= 2; e->Cr[r * (e->w16 / 2) + x] *= 2; }
    }
    for (int r = e->rows; r < 16; r++) {                               /* pad: repeat the last row                    */
        for (int x = 0; x < e->w16; x++) e->Y[r * e->w16 + x] = e->Y[(e->rows - 1) * e->w16 + x];
        if (r & 1) continue;
        for (int x = 0; x < e->w16 / 2; x++) { e->Cb[(r / 2) * (e->w16 / 2) + x] = e->Cb[((e->rows - 1) / 2) * (e->w16 / 2) + x];
                                               e->Cr[(r / 2) * (e->w16 / 2) + x] = e->Cr[((e->rows - 1) / 2) * (e->w16 / 2) + x]; }
    }
    for (int mx = 0; mx < e->w16 / 16; mx++) {
        for (int by = 0; by < 2; by++) for (int bx = 0; bx < 2; bx++) {   /* four Y blocks, left to right, top to bottom */
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) b[y * 8 + x] = (int16_t)(e->Y[(by * 8 + y) * e->w16 + mx * 16 + bx * 8 + x] - 128);
            jpge__block(e, b, 0);
        }
        for (int c = 1; c <= 2; c++) {
            const uint16_t *C = c == 1 ? e->Cb : e->Cr;
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) b[y * 8 + x] = (int16_t)(((C[y * (e->w16 / 2) + mx * 8 + x] + 2) >> 2) - 128);
            jpge__block(e, b, c);
        }
    }
    e->rows = 0;
}
/* one picture row, w RGB triplets */
static void jpge_row(struct jpge *e, const uint8_t *rgb)
{
    if (e->y >= e->h) return;
    int r = e->rows, cw = e->w16 / 2;
    uint8_t *Y = e->Y + r * e->w16; uint16_t *cb = e->Cb + (r / 2) * cw, *cr = e->Cr + (r / 2) * cw;
    if (!(r & 1)) for (int x = 0; x < cw; x++) cb[x] = cr[x] = 0;
    for (int x = 0; x < e->w16; x++) {
        const uint8_t *p = rgb + (x < e->w ? x : e->w - 1) * 3;         /* pad: repeat the last pixel                  */
        int R = p[0], G = p[1], B = p[2];                               /* T.871 section 7, Q16                        */
        int yy = (19595 * R + 38470 * G + 7471 * B + 32768) >> 16;
        int u = ((-11059 * R - 21709 * G + 32768 * B + 32768) >> 16) + 128;
        int v = ((32768 * R - 27439 * G - 5329 * B + 32768) >> 16) + 128;
        Y[x] = (uint8_t)yy; cb[x / 2] = (uint16_t)(cb[x / 2] + (u < 0 ? 0 : u > 255 ? 255 : u)); cr[x / 2] = (uint16_t)(cr[x / 2] + (v < 0 ? 0 : v > 255 ? 255 : v));
    }
    e->y++;
    if (++e->rows == 16) jpge__band(e);
}
/* a black row (Y 0, Cb Cr 128) for the rows a picture did not get */
static void jpge__black(struct jpge *e)
{
    int r = e->rows, cw = e->w16 / 2;
    for (int x = 0; x < e->w16; x++) e->Y[r * e->w16 + x] = 0;
    for (int x = 0; x < cw; x++) { uint16_t *cb = e->Cb + (r / 2) * cw + x, *cr = e->Cr + (r / 2) * cw + x;
        if (!(r & 1)) *cb = *cr = 0;
        *cb = (uint16_t)(*cb + 256); *cr = (uint16_t)(*cr + 256); }
    e->y++;
    if (++e->rows == 16) jpge__band(e);
}
/* finish: rows the picture did not get are black, then the last bits (F.1.2.3: padded with 1s) and EOI. 0 = all written */
static int jpge_end(struct jpge *e)
{
    while (e->y < e->h) jpge__black(e);
    if (e->rows) jpge__band(e);                                        /* the last band: rows repeated to 16           */
    if (e->nbits) jpge__bits(e, 0x7F, 8 - e->nbits);
    jpge__byte(e, 0xFF); jpge__byte(e, 0xD9);
    jpge__flushout(e);
    return e->err ? -1 : 0;
}
#endif
