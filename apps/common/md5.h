/* MD5 message digest, written from RFC 1321 (R. Rivest, 1992): the four rounds of 16 steps, the sine table
 * T[i] = floor(2^32 * |sin(i)|), the shift amounts, the padding (0x80, zeros, the 64-bit bit length, little-endian).
 * Used only where a protocol prescribes it (B2F secure login, apps/common/b2f.h); MD5 is not collision resistant.
 *   md5(data, n, out16)                one shot
 *   md5_init / md5_update / md5_final  streaming
 * Header-only, freestanding, no libc, no tables of code from elsewhere (T is the RFC's list, printed in its text).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef APP_MD5_H
#define APP_MD5_H
#include <stdint.h>

struct md5_ctx { uint32_t h[4]; uint32_t nlo, nhi; uint8_t buf[64]; uint32_t nbuf; };

static const uint32_t MD5_T[64] = {                       /* RFC 1321 3.4: T[1..64] */
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
static const uint8_t MD5_S[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };   /* per round, 4 each */

static void md5__block(uint32_t h[4], const uint8_t *p)
{
    uint32_t X[16];
    for (int i = 0; i < 16; i++) X[i] = (uint32_t)p[4 * i] | (uint32_t)p[4 * i + 1] << 8 | (uint32_t)p[4 * i + 2] << 16 | (uint32_t)p[4 * i + 3] << 24;
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++) {
        int r = i >> 4, k;
        uint32_t f;
        if (r == 0)      { f = (b & c) | (~b & d); k = i; }               /* F, X[i]          */
        else if (r == 1) { f = (b & d) | (c & ~d); k = (5 * i + 1) & 15; } /* G, X[1 + 5i]     */
        else if (r == 2) { f = b ^ c ^ d;          k = (3 * i + 5) & 15; } /* H, X[5 + 3i]     */
        else             { f = c ^ (b | ~d);       k = (7 * i) & 15; }     /* I, X[7i]         */
        uint32_t t = a + f + X[k] + MD5_T[i], s = MD5_S[r * 4 + (i & 3)];
        a = d; d = c; c = b; b = b + (t << s | t >> (32 - s));
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}
static void md5_init(struct md5_ctx *c)
{
    c->h[0] = 0x67452301; c->h[1] = 0xefcdab89; c->h[2] = 0x98badcfe; c->h[3] = 0x10325476;   /* RFC 1321 3.3 */
    c->nlo = c->nhi = 0; c->nbuf = 0;
}
static void md5_update(struct md5_ctx *c, const uint8_t *p, uint32_t n)
{
    uint32_t lo = c->nlo + (n << 3); if (lo < c->nlo) c->nhi++; c->nhi += n >> 29; c->nlo = lo;
    while (n) {
        uint32_t k = 64 - c->nbuf; if (k > n) k = n;
        for (uint32_t i = 0; i < k; i++) c->buf[c->nbuf + i] = p[i];
        c->nbuf += k; p += k; n -= k;
        if (c->nbuf == 64) { md5__block(c->h, c->buf); c->nbuf = 0; }
    }
}
static void md5_final(struct md5_ctx *c, uint8_t out[16])
{
    uint8_t len[8]; uint32_t lo = c->nlo, hi = c->nhi;
    for (int i = 0; i < 4; i++) { len[i] = (uint8_t)(lo >> 8 * i); len[4 + i] = (uint8_t)(hi >> 8 * i); }
    static const uint8_t pad0 = 0x80, z = 0;
    md5_update(c, &pad0, 1);
    while (c->nbuf != 56) md5_update(c, &z, 1);
    md5_update(c, len, 8);
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) out[4 * i + k] = (uint8_t)(c->h[i] >> 8 * k);
}
static void md5(const uint8_t *p, uint32_t n, uint8_t out[16]) { struct md5_ctx c; md5_init(&c); md5_update(&c, p, n); md5_final(&c, out); }
#endif
