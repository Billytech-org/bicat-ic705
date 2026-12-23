/* Shared parts of our baseline JPEG decoder (jpeg_dec.h) and encoder (jpeg_enc.h), written from ITU-T T.81 |
 * ISO/IEC 10918-1 (09/92). Freestanding: no libc, no libm, no malloc. Own code; no libjpeg / stb_image / other
 * implementation was opened (docs/rewrite/sstv24.md, clean-room notes).
 *   jpg_zz[]        zigzag order (T.81 Figure A.6): jpg_zz[k] = natural index (row * 8 + column) of the k-th coefficient
 *   jpg_basis()     the 8 x 8 DCT basis C(u)/2 cos((2x+1)u pi / 16) of T.81 A.3.3, Q13 fixed point
 *   jpg_codes()     Annex C: code sizes (Figure C.1) and codes (Figure C.2) from BITS / HUFFVAL
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef JPEG_TAB_H
#define JPEG_TAB_H
#include <stdint.h>

static const uint8_t jpg_zz[64] = {                 /* T.81 Figure A.6: the zigzag sequence, as natural indices */
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

/* M[x][u] = C(u)/2 * cos((2x + 1) u pi / 16), C(0) = 1/sqrt 2, else 1 (T.81 A.3.3), times 8192. Then
 *   FDCT  S(v,u) = sum_y sum_x M[y][v] M[x][u] s(y,x)      IDCT  s(y,x) = sum_v sum_u M[y][v] M[x][u] S(v,u) */
static int32_t jpg_M[8][8];
static void jpg_basis(void)
{
    /* cos(k pi / 16), k = 0..8, x 2^20 (rounded; no libm) */
    static const int32_t C[9] = { 1048576, 1028428, 968758, 871859, 741455, 582558, 401273, 204567, 0 };
    for (int x = 0; x < 8; x++) for (int u = 0; u < 8; u++) {
        int a = ((2 * x + 1) * u) % 32, s = 1, k;                   /* cos(a pi / 16), a in 0..31          */
        if (a <= 8) k = a; else if (a <= 16) { k = 16 - a; s = -1; } else if (a <= 24) { k = a - 16; s = -1; } else k = 32 - a;
        int64_t v = (int64_t)C[k] * s * 4096;                       /* x 1/2 x 8192 / 2^20 -> >> 20        */
        if (u == 0) v = v * 46341 / 65536;                          /* 1 / sqrt 2 = 46341 / 65536          */
        jpg_M[x][u] = (int32_t)((v + (v >= 0 ? 1 << 19 : -(1 << 19))) >> 20);
    }
}
/* Annex C: HUFFSIZE / HUFFCODE in the order of HUFFVAL from BITS (counts of codes of length 1..16).
 * size[] and code[] have room for 256 entries; returns the number of codes, -1 if BITS is not a valid code */
static int jpg_codes(const uint8_t *bits, uint8_t *size, uint16_t *code)
{
    int k = 0;
    for (int l = 1; l <= 16; l++) for (int i = 0; i < bits[l - 1]; i++) { if (k >= 256) return -1; size[k++] = (uint8_t)l; }   /* Figure C.1 */
    uint32_t c = 0; int si = k ? size[0] : 0;
    for (int j = 0; j < k; ) {                                      /* Figure C.2                           */
        while (j < k && size[j] == si) { code[j++] = (uint16_t)c; c++; }
        if (c > (1u << si)) return -1;                              /* more codes than the length allows    */
        c <<= 1; si++;
    }
    return k;
}
#endif
