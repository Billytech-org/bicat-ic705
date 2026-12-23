/* jt4_msg.h - JT4 messages: the 72-bit source encoding (standard messages and 13-character free text), the channel
 * symbols (K = 32 r = 1/2 code, interleaver, sync vector), the beacon text. Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - J. Taylor K1JT, "The JT65 Communications Protocol", QEX Sept./Oct. 2005, section 4 and appendix A: 72-bit
 *     payload = two 28-bit call-sign fields + a 15-bit locator field + 1 free-text flag; call signs counted as
 *     37 x 36 x 10 x 27 x 27 x 27; 4-character locators 180 x 180 < 2^15; reports -NN / R-NN in place of the locator;
 *     CQ / QRZ in spare call-sign values; 13 characters of plain text; the 72 bits as twelve 6-bit symbols.
 *   - WSJT-X User Guide (2.7), section 18.1 (the same summary) and 18.2.4 JT4: K = 32 r = 1/2 code with polynomials
 *     0xf2d05351 / 0xe4613c47 and a zero tail, (72 + 31) x 2 = 206 symbols, symbol = 2 x data bit + sync bit, 4-FSK at
 *     4.375 baud, the 206-bit pseudo-random sync vector.
 *   - Details measured on the golden TX vectors (tests/golden/jt4/tx, data only): character values, the order of the
 *     factors, the locator numbering, the report / RRR / 73 values, the free-text bit layout, the interleaver (8-bit
 *     bit reversal as in WSPR) and the sync vector as the radio sends it (the guide's listing shifted by one symbol,
 *     docs/rewrite/jt4pi4.md). The code and interleaver are wspr_fec.h's.
 * Written from those descriptions and measurements; no other implementation consulted. */
#ifndef JT4_MSG_H
#define JT4_MSG_H
#include <stdint.h>
#include "wspr_fec.h"

#define JT4_NSYM   206
#define JT4_NBITS  72
#define JT4_TXTLEN 13
/* encoder refusals (the numbers today's app prints) */
#define JT4_E_ARG  (-1)
#define JT4_E_CHAR (-2)
#define JT4_E_LEN  (-3)
#define JT4_E_CALL (-4)
#define JT4_E_GRID (-5)
#define JT4_E_MSG  (-6)

#define JT4_NBASE  262177560u            /* 37 * 36 * 10 * 27 * 27 * 27 call signs; CQ = NBASE + 1, QRZ = + 2          */
#define JT4_NGRID  32400u                /* 180 * 180 locators; reports and acknowledgements above                    */

/* sync vector, symbol 0 first, LSB-first words */
static const uint32_t jt4_sync_w[7] = { 0x06029b18u, 0x48beb680u, 0xb1378a3eu, 0xa756afaau, 0x9ddc6c3du, 0x30cfc4d8u, 0x00002bdau };
static inline int jt4_sync(int i) { return (int)(jt4_sync_w[i >> 5] >> (i & 31) & 1u); }

static const char jt4_txt[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?";   /* free-text characters, values 0..41 */

static inline char jt4__up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static inline int jt4__dig(char c) { return c >= '0' && c <= '9'; }
static inline int jt4__let(char c) { return c >= 'A' && c <= 'Z'; }
static inline int jt4__val(char c) { return jt4__dig(c) ? c - '0' : jt4__let(c) ? c - 'A' + 10 : c == ' ' ? 36 : -1; }
static int jt4__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

/* split into upper-case words (at most 5 of 13 characters); returns the count, -1 on a too long word */
static int jt4__words(const char *m, char w[5][14])
{
    int n = 0;
    for (;;) {
        while (*m == ' ') m++;
        if (!*m) return n;
        if (n == 5) return 6;
        int i = 0;
        while (*m && *m != ' ') { if (i == 13) return -1; w[n][i++] = jt4__up(*m++); }
        w[n++][i] = 0;
    }
}

/* ---- call signs (28 bits) ---- */
/* a standard call: 1-2 character prefix (a letter in it), a digit, 1-3 letters. 0 and *n, or -1 */
static int jt4_pack_call(const char *c, uint32_t *n)
{
    char s[6]; int l = 0; while (c[l]) l++;
    if (l < 3 || l > 6) return -1;
    int o = jt4__dig(c[2]) ? 0 : jt4__dig(c[1]) ? 1 : -1;
    if (o < 0 || l + o > 6) return -1;
    for (int i = 0; i < 6; i++) s[i] = ' ';
    for (int i = 0; i < l; i++) s[i + o] = jt4__up(c[i]);
    if (!(jt4__dig(s[0]) || jt4__let(s[0]) || s[0] == ' ') || !(jt4__dig(s[1]) || jt4__let(s[1])) || !jt4__dig(s[2])) return -1;
    if (!jt4__let(s[0]) && !jt4__let(s[1])) return -1;
    if (!jt4__let(s[3])) return -1;
    for (int i = 4; i < 6; i++) if (!(jt4__let(s[i]) || (s[i] == ' ' && (i == 5 || s[i + 1] == ' ')))) return -1;
    uint32_t v = (uint32_t)jt4__val(s[0]);
    v = v * 36u + (uint32_t)jt4__val(s[1]);
    v = v * 10u + (uint32_t)(s[2] - '0');
    for (int i = 3; i < 6; i++) v = v * 27u + (uint32_t)(jt4__val(s[i]) - 10);
    *n = v; return 0;
}
static int jt4_unpack_call(uint32_t n, char *out)              /* 0 and the call, -1 for a value that is no call  */
{
    if (n >= JT4_NBASE) return -1;
    char s[6]; int v;
    for (int i = 5; i >= 3; i--) { v = (int)(n % 27u) + 10; n /= 27u; s[i] = v == 36 ? ' ' : (char)('A' + v - 10); }
    s[2] = (char)('0' + n % 10u); n /= 10u;
    v = (int)(n % 36u); s[1] = jt4_txt[v]; n /= 36u;
    s[0] = n == 36u ? ' ' : jt4_txt[n];
    int k = 0; for (int i = 0; i < 6; i++) if (s[i] != ' ') out[k++] = s[i];
    out[k] = 0; return 0;
}

/* ---- locator field (15 bits): 4-character locator, reports, acknowledgements ---- */
static int jt4_pack_grid(const char *g)                        /* 0..32399, or -1                                 */
{
    char a = jt4__up(g[0]), b = jt4__up(g[1]);
    if (a < 'A' || a > 'R' || b < 'A' || b > 'R' || !jt4__dig(g[2]) || !jt4__dig(g[3]) || g[4]) return -1;
    int lon = (a - 'A') * 20 + (g[2] - '0') * 2 - 180;           /* west edge, degrees east                        */
    int lat = (b - 'A') * 10 + (g[3] - '0') - 90;                /* south edge                                      */
    return ((178 - lon) / 2) * 180 + (lat + 90);
}
static int jt4__pack_x(const char *x)                          /* the third word: locator, -NN, R-NN, RO, RRR, 73 */
{
    int r = x[0] == 'R' && x[1] == '-', o = r ? 1 : 0;
    if (x[o] == '-' && jt4__dig(x[o + 1]) && (!x[o + 2] || (jt4__dig(x[o + 2]) && !x[o + 3]))) {
        int v = x[o + 1] - '0'; if (x[o + 2]) v = v * 10 + x[o + 2] - '0';
        if (v < 1 || v > 30) return -1;
        return (int)JT4_NGRID + 1 + v + (r ? 30 : 0);
    }
    if (jt4__eq(x, "RO")) return 32462;
    if (jt4__eq(x, "RRR")) return 32463;
    if (jt4__eq(x, "73")) return 32464;
    return jt4_pack_grid(x);
}

static void jt4__put(uint8_t d[9], uint32_t n1, uint32_t n2, uint32_t g)   /* 28 + 28 + 16 bits, MSB first        */
{
    d[0] = (uint8_t)(n1 >> 20); d[1] = (uint8_t)(n1 >> 12); d[2] = (uint8_t)(n1 >> 4);
    d[3] = (uint8_t)((n1 & 15u) << 4 | n2 >> 24); d[4] = (uint8_t)(n2 >> 16); d[5] = (uint8_t)(n2 >> 8); d[6] = (uint8_t)n2;
    d[7] = (uint8_t)(g >> 8); d[8] = (uint8_t)g;
}
static void jt4__get(const uint8_t d[9], uint32_t *n1, uint32_t *n2, uint32_t *g)
{
    *n1 = (uint32_t)d[0] << 20 | (uint32_t)d[1] << 12 | (uint32_t)d[2] << 4 | (uint32_t)d[3] >> 4;
    *n2 = (uint32_t)(d[3] & 15u) << 24 | (uint32_t)d[4] << 16 | (uint32_t)d[5] << 8 | d[6];
    *g = (uint32_t)d[7] << 8 | d[8];
}
static int jt4__chars(const char *m)                           /* every character in the free-text set?           */
{
    for (; *m; m++) { char c = jt4__up(*m); int ok = 0; for (int i = 0; i < 42; i++) if (jt4_txt[i] == c) ok = 1; if (!ok) return 0; }
    return 1;
}

/* standard message: "CALL1 CALL2 X" with CALL1 = a call, CQ or QRZ; X = locator (4), -NN, R-NN (NN 01..30), RO,
 * RRR or 73. 0 and d[9] (72 bits MSB first), or a JT4_E_* refusal. */
static int jt4_pack_std(const char *msg, uint8_t d[9])
{
    char w[5][14];
    if (!jt4__chars(msg)) return JT4_E_CHAR;
    int n = jt4__words(msg, w);
    if (n < 2 || n > 3) return n == 1 ? JT4_E_CALL : JT4_E_MSG;
    uint32_t n1, n2;
    if (jt4__eq(w[0], "CQ")) n1 = JT4_NBASE + 1u;
    else if (jt4__eq(w[0], "QRZ")) n1 = JT4_NBASE + 2u;
    else if (jt4_pack_call(w[0], &n1)) return JT4_E_CALL;
    if (jt4_pack_call(w[1], &n2)) return JT4_E_CALL;
    if (n < 3) return JT4_E_GRID;
    int g = jt4__pack_x(w[2]);
    if (g < 0) return JT4_E_GRID;
    jt4__put(d, n1, n2, (uint32_t)g);
    return 0;
}

/* free text: up to 13 characters of 0-9 A-Z space + - . / ? (lower case is taken as upper case). Refused (JT4_E_MSG)
 * when a receiver could take it for a standard message: it is one, it starts with CQ / QRZ / DE, or two calls. */
static int jt4_pack_free(const char *msg, uint8_t d[9])
{
    char t[JT4_TXTLEN + 1]; int b = 0, e = 0;
    while (msg[b] == ' ') b++;
    while (msg[b + e]) e++;
    while (e && msg[b + e - 1] == ' ') e--;
    if (e > JT4_TXTLEN) return JT4_E_LEN;
    for (int i = 0; i < JT4_TXTLEN; i++) t[i] = i < e ? jt4__up(msg[b + i]) : ' ';
    t[JT4_TXTLEN] = 0;
    if (!jt4__chars(t)) return JT4_E_CHAR;
    uint8_t s[9]; char w[5][14]; uint32_t c1, c2;
    if (jt4_pack_std(t, s) == 0) return JT4_E_MSG;
    int n = jt4__words(t, w);
    if (n >= 1 && (jt4__eq(w[0], "CQ") || jt4__eq(w[0], "QRZ") || jt4__eq(w[0], "DE"))) return JT4_E_MSG;
    if (n >= 2 && !jt4_pack_call(w[0], &c1) && !jt4_pack_call(w[1], &c2)) return JT4_E_MSG;
    uint32_t v[3] = { 0, 0, 0 };
    for (int i = 0; i < JT4_TXTLEN; i++) {
        int k = 0; while (jt4_txt[k] != t[i]) k++;
        v[i < 5 ? 0 : i < 10 ? 1 : 2] = v[i < 5 ? 0 : i < 10 ? 1 : 2] * 42u + (uint32_t)k;
    }
    /* 42^5 < 2^27: each 28-bit field = 27 bits of text << 1 | one bit of the last three characters (17 bits) */
    jt4__put(d, v[0] << 1 | (v[2] >> 15 & 1u), v[1] << 1 | (v[2] >> 16 & 1u), 0x8000u | (v[2] & 0x7fffu));
    return 0;
}

/* 72 bits -> text. 0 and out (at most 22 characters + NUL), or -1 when the bits are no message this decoder knows */
static int jt4_unpack(const uint8_t d[9], char *out)
{
    uint32_t n1, n2, g; jt4__get(d, &n1, &n2, &g);
    char *p = out;
    if (g & 0x8000u) {                                          /* free text                                       */
        uint32_t v[3] = { n1 >> 1, n2 >> 1, (g & 0x7fffu) | (n1 & 1u) << 15 | (n2 & 1u) << 16 };
        static const uint32_t lim[3] = { 130691232u, 130691232u, 74088u }, nc[3] = { 5, 5, 3 };
        for (int k = 0; k < 3; k++) {
            if (v[k] >= lim[k]) return -1;
            char t[5]; for (int i = (int)nc[k] - 1; i >= 0; i--) { t[i] = jt4_txt[v[k] % 42u]; v[k] /= 42u; }
            for (uint32_t i = 0; i < nc[k]; i++) *p++ = t[i];
        }
        while (p > out && p[-1] == ' ') p--;
        *p = 0;
        int b = 0; while (out[b] == ' ') b++;
        if (b) { int i = 0; while (out[b + i]) { out[i] = out[b + i]; i++; } out[i] = 0; }
        return out[0] ? 0 : -1;
    }
    char c[8];
    if (n1 == JT4_NBASE + 1u) { *p++ = 'C'; *p++ = 'Q'; }
    else if (n1 == JT4_NBASE + 2u) { *p++ = 'Q'; *p++ = 'R'; *p++ = 'Z'; }
    else if (jt4_unpack_call(n1, c)) return -1;
    else for (char *q = c; *q; ) *p++ = *q++;
    *p++ = ' ';
    if (jt4_unpack_call(n2, c)) return -1;
    for (char *q = c; *q; ) *p++ = *q++;
    *p++ = ' ';
    if (g < JT4_NGRID) {
        int a = (int)(g / 180u), b = (int)(g % 180u), lon = 178 - 2 * a, lat = b - 90;
        *p++ = (char)('A' + (lon + 180) / 20); *p++ = (char)('A' + (lat + 90) / 10);
        *p++ = (char)('0' + (lon + 180) % 20 / 2); *p++ = (char)('0' + (lat + 90) % 10);
    } else if (g >= 32402u && g <= 32461u) {
        int v = (int)g - 32401; if (v > 30) { *p++ = 'R'; v -= 30; }
        *p++ = '-'; *p++ = (char)('0' + v / 10); *p++ = (char)('0' + v % 10);
    } else if (g == 32462u) { *p++ = 'R'; *p++ = 'O'; }
    else if (g == 32463u) { *p++ = 'R'; *p++ = 'R'; *p++ = 'R'; }
    else if (g == 32464u) { *p++ = '7'; *p++ = '3'; }
    else return -1;
    *p = 0; return 0;
}

/* a standard message with a report (-NN / R-NN) goes with the sync vector inverted (measured on the golden TX data;
 * the receiver tries both polarities). 1 = inverted */
static int jt4_flip(const uint8_t d[9])
{
    uint32_t n1, n2, g; jt4__get(d, &n1, &n2, &g);
    return !(g & 0x8000u) && g >= 32402u && g <= 32461u;
}
/* 72 bits -> 206 channel symbols 0..3 */
static void jt4_tones(const uint8_t d[9], uint8_t tones[JT4_NSYM])
{
    uint8_t code[JT4_NSYM], map[JT4_NSYM]; int f = jt4_flip(d);
    wspr_cc_encode(d, JT4_NBITS, code); wspr_ilv_map(JT4_NSYM, map);
    for (int p = 0; p < JT4_NSYM; p++) tones[map[p]] = (uint8_t)((jt4_sync(map[p]) ^ f) + 2 * code[p]);
}

/* the beacon's text: "CALL LOC4" (a 6-character locator is cut to 4). 0 and out[14], or JT4_E_GRID / JT4_E_LEN */
static int jt4_beacon_text(const char *call, const char *loc, char out[JT4_TXTLEN + 1])
{
    char g[5]; int n = 0, k = 0;
    for (; loc[n] && n < 4; n++) g[n] = jt4__up(loc[n]);
    g[n] = 0;
    if (jt4_pack_grid(g) < 0 || (loc[4] && (jt4__up(loc[4]) < 'A' || jt4__up(loc[4]) > 'X'))) return JT4_E_GRID;
    while (call[k]) k++;
    if (k == 0) return JT4_E_CALL;
    if (k + 5 > JT4_TXTLEN) return JT4_E_LEN;
    char *p = out; for (int i = 0; i < k; i++) *p++ = jt4__up(call[i]);
    *p++ = ' '; for (int i = 0; i < 4; i++) *p++ = g[i];
    *p = 0; return 0;
}

/* a message to send: free text, or (when free text refuses it as standard-looking) the standard message.
 * 0 and d[9]; *std = 1 for a standard message; else the free-text refusal. */
static int jt4_pack_any(const char *msg, uint8_t d[9], int *std)
{
    int r = jt4_pack_free(msg, d); *std = 0;
    if (r != JT4_E_MSG && r != JT4_E_LEN) return r;   /* a standard message may be longer than 13 characters */
    int s = jt4_pack_std(msg, d); *std = s == 0;
    return s == 0 ? 0 : r == JT4_E_LEN ? JT4_E_LEN : s;
}
#endif
