/* sha256.h - SHA-256 (FIPS 180-4), freestanding, header-only. Own code, written from the standard.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Source: NIST FIPS PUB 180-4 (August 2015), sections 4.1.2 (functions), 4.2.2 (constants K), 5.1.1 (padding),
 * 5.3.3 (initial hash value), 6.2.2 (computation). No library code was used. Host test: apps/backup/test/test_sha256.py
 * (compares with Python's hashlib on many lengths, including every padding boundary).
 *
 * Use: struct sha256 s; sha256_init(&s); sha256_update(&s, p, n) ...; sha256_final(&s, out32);
 *      sha256_hex(out32, hex65) gives the lower-case hex string. No allocation, no libc.
 */
#ifndef BICAT_SHA256_H
#define BICAT_SHA256_H
#include <stdint.h>

struct sha256 { uint32_t h[8]; uint64_t len; uint8_t buf[64]; uint32_t fill; };

static const uint32_t SHA256_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

#define SHA256_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64];
    for (int t = 0; t < 16; t++)
        w[t] = (uint32_t)p[4 * t] << 24 | (uint32_t)p[4 * t + 1] << 16 | (uint32_t)p[4 * t + 2] << 8 | p[4 * t + 3];
    for (int t = 16; t < 64; t++) {
        uint32_t s0 = SHA256_ROR(w[t - 15], 7) ^ SHA256_ROR(w[t - 15], 18) ^ (w[t - 15] >> 3);
        uint32_t s1 = SHA256_ROR(w[t - 2], 17) ^ SHA256_ROR(w[t - 2], 19) ^ (w[t - 2] >> 10);
        w[t] = w[t - 16] + s0 + w[t - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int t = 0; t < 64; t++) {
        uint32_t t1 = k + (SHA256_ROR(e, 6) ^ SHA256_ROR(e, 11) ^ SHA256_ROR(e, 25)) + ((e & f) ^ (~e & g)) + SHA256_K[t] + w[t];
        uint32_t t2 = (SHA256_ROR(a, 2) ^ SHA256_ROR(a, 13) ^ SHA256_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

static void sha256_init(struct sha256 *s)
{
    static const uint32_t H0[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    for (int i = 0; i < 8; i++) s->h[i] = H0[i];
    s->len = 0; s->fill = 0;
}

static void sha256_update(struct sha256 *s, const void *data, uint32_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    s->len += n;
    if (s->fill) {
        while (n && s->fill < 64) { s->buf[s->fill++] = *p++; n--; }
        if (s->fill < 64) return;
        sha256_block(s->h, s->buf); s->fill = 0;
    }
    while (n >= 64) { sha256_block(s->h, p); p += 64; n -= 64; }
    while (n--) s->buf[s->fill++] = *p++;
}

static void sha256_final(struct sha256 *s, uint8_t out[32])
{
    uint64_t bits = s->len * 8u;
    uint8_t pad = 0x80;
    sha256_update(s, &pad, 1);
    pad = 0;
    while (s->fill != 56) sha256_update(s, &pad, 1);
    uint8_t l[8];
    for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_update(s, l, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(s->h[i] >> 24); out[4 * i + 1] = (uint8_t)(s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->h[i] >> 8); out[4 * i + 3] = (uint8_t)s->h[i];
    }
}

__attribute__((unused)) static void sha256_hex(const uint8_t d[32], char hex[65])
{
    static const char X[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) { hex[2 * i] = X[d[i] >> 4]; hex[2 * i + 1] = X[d[i] & 15]; }
    hex[64] = 0;
}
#endif
