/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: CRC-8 with generator x^8+x^4+x^3+x^2+1 (0x1D; e.g. Koopman & Chakravarty, "Cyclic Redundancy
 * Code (CRC) Polynomial Selection for Embedded Networks", DSN 2004), the (112,56) repeat-accumulate code of
 * own_ldpc_ra.h.
 * Measured, not read (tests/golden/freedv700/structure/reliable_text.json: 96 string probes of the block builder and a
 * unit probe of its pair interleaver; build journal B7):
 *   block = 16 one bits, then 112 bits: an LDPC_700E codeword whose pairs are interleaved, pair i -> pair 37 i mod 56
 *   codeword data (56 bits): 8-bit check (LSB first) then 8 six-bit character codes (LSB first, 0 = unused)
 *   codes: & ' ( ) * + , - .  = 1..9,  0..9 = 10..19 ('/' is sent as '0'),  A..Z = 20..45; lower case -> upper case,
 *   other characters dropped, at most 8
 *   check = CRC-8 (poly 0x1D, init 0, MSB-first) over the non-zero codes as bytes
 * The block repeats back to back in the modem frames' text bits.
 *
 * "Reliable text" (a FEC-protected callsign) for FreeDV 700D / 700E. Header-only, freestanding: no libc, float.
 *   n = rt7_build(str, bits128)         string -> the 128 text-channel bits to repeat; n = characters sent
 *   rt7_rx_init(&r, &ld);  k = rt7_rx_bit(&r, soft)   one soft text bit (> 0: bit 0) at a time; k > 0 when a
 *                                       block decoded: r.str holds the string (k characters). ld: LDPC scratch,
 *                                       may be the modem receiver's (used only inside rt7_rx_bit)
 */
#ifndef OWN_RTEXT700_H
#define OWN_RTEXT700_H
#include <stdint.h>
#include "own_ldpc_ra.h"

#define RT7_BITS 128
#define RT7_SYNC 16
#ifndef RT7_SYNC_ERR
#define RT7_SYNC_ERR 2                   /* sync-word bit errors accepted before trying the codeword              */
#endif

static int rt7__code(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c >= 'A' && c <= 'Z') return 20 + c - 'A';
    if (c >= '0' && c <= '9') return 10 + c - '0';
    if (c == '/') return 10;
    if (c >= '&' && c <= '.') return 1 + c - '&';
    return 0;
}
static char rt7__char(int v)
{
    if (v >= 20 && v <= 45) return (char)('A' + v - 20);
    if (v >= 10 && v <= 19) return (char)('0' + v - 10);
    if (v >= 1 && v <= 9) return (char)('&' + v - 1);
    return 0;
}
static uint8_t rt7__crc(const uint8_t *code, int n)
{
    uint8_t c = 0;
    for (int i = 0; i < n; i++) { c ^= code[i]; for (int b = 0; b < 8; b++) c = (uint8_t)(c & 0x80 ? (c << 1) ^ 0x1D : c << 1); }
    return c;
}
/* codeword pair i sits at block pair 37 i mod 56 (after the sync word) */
static inline int rt7__pos(int i) { return RT7_SYNC + 2 * ((37 * i) % 56); }

static int rt7_build(const char *s, uint8_t *bits)
{
    uint8_t code[8], data[56], cw[112]; int n = 0;
    for (; s && *s && n < 8; s++) { int v = rt7__code(*s); if (v) code[n++] = (uint8_t)v; }
    uint8_t crc = rt7__crc(code, n);
    for (int i = 0; i < 56; i++) data[i] = 0;
    for (int i = 0; i < 8; i++) data[i] = (uint8_t)((crc >> i) & 1);
    for (int k = 0; k < n; k++) for (int j = 0; j < 6; j++) data[8 + 6 * k + j] = (uint8_t)((code[k] >> j) & 1);
    ldpc_ra_encode(&LDPC_700E, data, cw);
    for (int i = 0; i < RT7_SYNC; i++) bits[i] = 1;
    for (int i = 0; i < 56; i++) { int p = rt7__pos(i); bits[p] = cw[2 * i]; bits[p + 1] = cw[2 * i + 1]; }
    return n;
}

struct rt7_rx {
    float soft[RT7_BITS];                /* ring of the last 128 text bits                                        */
    int w, n, hold;                      /* write index, bits seen, bits until the next try after a decode        */
    int decodes;
    char str[9];
    struct ldpc_ra_dec *ld;
};
static void rt7_rx_init(struct rt7_rx *r, struct ldpc_ra_dec *ld) { r->w = 0; r->n = 0; r->hold = 0; r->decodes = 0; r->str[0] = 0; r->ld = ld; }

static int rt7_rx_bit(struct rt7_rx *r, float soft)
{
    r->soft[r->w] = soft; r->w = (r->w + 1) & (RT7_BITS - 1);
    if (r->n < RT7_BITS) r->n++;
    if (r->hold > 0) r->hold--;
    if (r->n < RT7_BITS || r->hold) return 0;
    /* the oldest bit in the ring is r->w: the block would start there */
    int err = 0;
    for (int i = 0; i < RT7_SYNC; i++) if (r->soft[(r->w + i) & (RT7_BITS - 1)] >= 0) err++;
    if (err > RT7_SYNC_ERR) return 0;
    float llr[112]; uint8_t cw[112];
    for (int i = 0; i < 56; i++) {
        int p = rt7__pos(i);
        llr[2 * i] = r->soft[(r->w + p) & (RT7_BITS - 1)];
        llr[2 * i + 1] = r->soft[(r->w + p + 1) & (RT7_BITS - 1)];
    }
    if (ldpc_ra_decode(&LDPC_700E, r->ld, llr, 50, cw)) return 0;
    uint8_t code[8]; int n = 0, crc = 0;
    for (int i = 0; i < 8; i++) crc |= cw[i] << i;
    for (int k = 0; k < 8; k++) {
        int v = 0;
        for (int j = 0; j < 6; j++) v |= cw[8 + 6 * k + j] << j;
        if (v > 45) return 0;
        if (v) code[n++] = (uint8_t)v;
    }
    if (!n || rt7__crc(code, n) != crc) return 0;
    for (int i = 0; i < n; i++) r->str[i] = rt7__char(code[i]);
    r->str[n] = 0;
    r->decodes++; r->hold = RT7_BITS;
    return n;
}
#endif
