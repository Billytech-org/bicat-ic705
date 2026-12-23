/* pi4_msg.h - PI4 beacon messages: 8 characters -> 42 bits -> 146 channel symbols, and back. Header-only, no libc.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm source: B. Mosgaard OZ2M and K. von der Heide DJ5HG, "PI4 - a new digital mode for beacons" (the PI4
 * specification, rudius.net/oz2m/ngnb/pi4.htm): character set 0-9 A-Z space / (values 0..37), message left-justified
 * and padded with spaces to 8 characters, base-38 number (character 0 most significant) = 42 bits MSB first, K = 32
 * r = 1/2 code 0xF2D05351 / 0xE4613C47 with 31 zero tail bits (146 bits), 8-bit bit-reversal interleaver, the
 * 146-bit sync vector (DJ5HG), symbol = sync + 2 x data. The code and interleaver are wspr_fec.h's.
 * Written from the specification; no other implementation consulted. */
#ifndef PI4_MSG_H
#define PI4_MSG_H
#include <stdint.h>
#include "wspr_fec.h"

#define PI4_NSYM   146
#define PI4_NBITS  42
#define PI4_NCHAR  8
#define PI4_E_CHAR (-2)                  /* a character outside 0-9 A-Z space /                                       */
#define PI4_E_LEN  (-3)                  /* more than 8 characters                                                    */

static const uint32_t pi4_sync_w[5] = { 0xe62255e4u, 0x05b5ecf9u, 0x1497c15fu, 0x6ee61832u, 0x00030e15u };
static inline int pi4_sync(int i) { return (int)(pi4_sync_w[i >> 5] >> (i & 31) & 1u); }
static const char pi4_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ /";

static int pi4__val(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (int i = 0; i < 38; i++) if (pi4_chars[i] == c) return i;
    return -1;
}

/* text -> 42 bits (d[6], MSB first). strict = 1 (the beacon): refuse more than 8 characters (PI4_E_LEN) or another
 * character (PI4_E_CHAR); strict = 0 (the specification's encoder): use the first 8, any other character = space. */
static int pi4_pack(const char *msg, uint8_t d[6], int strict)
{
    int n = 0; while (msg[n]) n++;
    if (strict && n > PI4_NCHAR) return PI4_E_LEN;
    uint64_t v = 0;
    for (int i = 0; i < PI4_NCHAR; i++) {
        int c = i < n ? pi4__val(msg[i]) : 36;
        if (c < 0) { if (strict) return PI4_E_CHAR; c = 36; }
        v = v * 38u + (uint64_t)c;
    }
    v <<= 6;                                                    /* 42 bits left-aligned in 48                      */
    for (int i = 0; i < 6; i++) d[i] = (uint8_t)(v >> (40 - 8 * i));
    return 0;
}
/* 42 bits -> 8 characters (trailing spaces removed). 0, or -1 for a value beyond 38^8 */
static int pi4_unpack(const uint8_t d[6], char out[PI4_NCHAR + 1])
{
    uint64_t v = 0;
    for (int i = 0; i < 6; i++) v = v << 8 | d[i];
    v >>= 6;
    if (v >= 4347792138496ull) return -1;
    for (int i = PI4_NCHAR - 1; i >= 0; i--) { out[i] = pi4_chars[v % 38u]; v /= 38u; }
    int n = PI4_NCHAR; while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return 0;
}
static void pi4_tones(const uint8_t d[6], uint8_t tones[PI4_NSYM])
{
    uint8_t code[PI4_NSYM], map[PI4_NSYM];
    wspr_cc_encode(d, PI4_NBITS, code); wspr_ilv_map(PI4_NSYM, map);
    for (int p = 0; p < PI4_NSYM; p++) tones[map[p]] = (uint8_t)(pi4_sync(map[p]) + 2 * code[p]);
}
#endif
