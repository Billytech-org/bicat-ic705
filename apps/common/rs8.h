/* rs8.h -- Reed-Solomon over GF(2^8) for FX.25 and IL2P (fx25.h, il2p.h). Header-only, freestanding, no heap.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Field x^8 + x^4 + x^3 + x^2 + 1 (0x11D), alpha = 2. A code has nroots check bytes (up to RS8_MAXR) and the generator
 * roots alpha^fcr .. alpha^(fcr + nroots - 1): IL2P's specification gives the field and fcr = 0; FX.25's gives only the
 * code sizes, and fcr = 1 is the one its author's own transmissions decode with (the test vector in
 * apps/mail/test/t_fec.c: a codeblock received from KD4HBO's FX.25 beacon, published with the byte positions a
 * decoder corrected). Systematic: a block is k data bytes then nroots check bytes, the first byte the highest-degree
 * coefficient; a block shorter than 255 is the full code with leading data bytes taken as zero.
 * Decoder: syndromes, Berlekamp-Massey, Chien search, Forney; a block it cannot correct is left as it was. Textbook
 * methods (S. Lin, D. Costello, "Error Control Coding", ch. 7); own code. */
#ifndef RS8_H
#define RS8_H
#include <stdint.h>

#define RS8_FN static __attribute__((unused))
#define RS8_MAXR 64

static uint8_t rs8_exp[512], rs8_log[256]; static int rs8_ok;
RS8_FN void rs8_init(void)
{
    if (rs8_ok) return;
    unsigned x = 1;
    for (int i = 0; i < 255; i++) { rs8_exp[i] = rs8_exp[i + 255] = (uint8_t)x; rs8_log[x] = (uint8_t)i; x <<= 1; if (x & 0x100) x ^= 0x11D; }
    rs8_exp[510] = rs8_exp[0]; rs8_log[0] = 0; rs8_ok = 1;
}
static inline uint8_t rs8_mul(uint8_t a, uint8_t b) { return a && b ? rs8_exp[rs8_log[a] + rs8_log[b]] : 0; }

/* check bytes of data[0..k) into chk[0..nroots) */
RS8_FN void rs8_encode(const uint8_t *data, int k, uint8_t *chk, int nroots, int fcr)
{
    rs8_init();
    uint8_t g[RS8_MAXR + 1]; g[0] = 1;
    for (int i = 0; i < nroots; i++) {                     /* g(x) = prod (x - alpha^(fcr + i)), g[0] highest  */
        g[i + 1] = 0; uint8_t r = rs8_exp[(fcr + i) % 255];
        for (int j = i + 1; j > 0; j--) g[j] ^= rs8_mul(g[j - 1], r);
    }
    for (int i = 0; i < nroots; i++) chk[i] = 0;
    for (int i = 0; i < k; i++) {                          /* remainder of data(x) x^nroots / g(x)            */
        uint8_t f = data[i] ^ chk[0];
        for (int j = 0; j < nroots - 1; j++) chk[j] = chk[j + 1] ^ rs8_mul(f, g[j + 1]);
        chk[nroots - 1] = rs8_mul(f, g[nroots]);
    }
}
/* correct blk[0..n) in place (n = k + nroots <= 255): the number of bytes fixed (0 = clean), -1 = not correctable
 * (blk unchanged). pos (may be 0) gets the positions fixed. */
RS8_FN int rs8_decode(uint8_t *blk, int n, int nroots, int fcr, int *pos)
{
    rs8_init();
    uint8_t S[RS8_MAXR]; int nz = 0;
    for (int i = 0; i < nroots; i++) {                     /* S_i = r(alpha^(fcr + i)), Horner from the top   */
        uint8_t s = 0, a = rs8_exp[(fcr + i) % 255];
        for (int j = 0; j < n; j++) s = rs8_mul(s, a) ^ blk[j];
        S[i] = s; nz |= s;
    }
    if (!nz) return 0;
    uint8_t L[RS8_MAXR + 1] = { 1 }, B[RS8_MAXR + 1] = { 1 }, T[RS8_MAXR + 1];
    int l = 0, m = 1; uint8_t b = 1;
    for (int r = 0; r < nroots; r++) {                     /* Berlekamp-Massey                                 */
        uint8_t d = S[r];
        for (int i = 1; i <= l; i++) d ^= rs8_mul(L[i], S[r - i]);
        if (!d) { m++; continue; }
        uint8_t c = rs8_exp[rs8_log[d] + 255 - rs8_log[b]];
        for (int i = 0; i <= nroots; i++) T[i] = L[i];
        for (int i = 0; i + m <= nroots; i++) L[i + m] ^= rs8_mul(c, B[i]);
        if (2 * l <= r) { l = r + 1 - l; for (int i = 0; i <= nroots; i++) B[i] = T[i]; b = d; m = 1; } else m++;
    }
    if (l == 0 || 2 * l > nroots) return -1;
    uint8_t W[RS8_MAXR];                                   /* Omega(x) = S(x) Lambda(x) mod x^nroots          */
    for (int i = 0; i < nroots; i++) { uint8_t w = 0; for (int j = 0; j <= i && j <= l; j++) w ^= rs8_mul(L[j], S[i - j]); W[i] = w; }
    int loc[RS8_MAXR / 2], nl = 0; uint8_t val[RS8_MAXR / 2];
    for (int p = 0; p < n; p++) {                          /* Chien: position p is power e = n - 1 - p        */
        int e = n - 1 - p, xi = (255 - e) % 255;           /* X^-1 = alpha^-e                                  */
        uint8_t q = 0; for (int i = 0; i <= l; i++) q ^= L[i] ? rs8_exp[(rs8_log[L[i]] + xi * i) % 255] : 0;
        if (q) continue;
        if (nl >= l) return -1;
        uint8_t om = 0; for (int i = 0; i < nroots; i++) om ^= W[i] ? rs8_exp[(rs8_log[W[i]] + xi * i) % 255] : 0;
        uint8_t dl = 0; for (int i = 1; i <= l; i += 2) dl ^= L[i] ? rs8_exp[(rs8_log[L[i]] + xi * (i - 1)) % 255] : 0;
        if (!dl) return -1;
        /* Forney: e_val = X^(1 - fcr) Omega(X^-1) / Lambda'(X^-1) */
        int xe = (e * (1 - fcr) % 255 + 255) % 255;
        uint8_t v = om ? rs8_exp[(rs8_log[om] + xe + 255 - rs8_log[dl]) % 255] : 0;
        loc[nl] = p; val[nl] = v; nl++;
    }
    if (nl != l) return -1;
    for (int i = 0; i < nl; i++) { blk[loc[i]] ^= val[i]; if (pos) pos[i] = loc[i]; }
    for (int i = 0; i < nroots; i++) {                     /* re-check: a wrong "correction" is undone        */
        uint8_t s = 0, a = rs8_exp[(fcr + i) % 255];
        for (int j = 0; j < n; j++) s = rs8_mul(s, a) ^ blk[j];
        if (s) { for (int k = 0; k < nl; k++) blk[loc[k]] ^= val[k]; return -1; }
    }
    return nl;
}
#endif
