/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: JS8Call User Guide (js8call-improved.github.io, 2025: speeds, periods, character set, groups,
 * directed commands, CQ forms, heartbeats); QEX July/August 2020 (Franke, Somerville, Taylor) sections 3-4 for the shared
 * FT8-family structure (79 symbols, three 7x7 Costas arrays at 0 / 36 / 72, 8-FSK, CRC + LDPC (174, n)); the JT65 /
 * WSPR 28-bit call and 15-bit locator packing as published by G4JNT ("The Coding Process for ... WSJT-X", 2021, and the
 * WSPR description it cites). Everything JS8-specific that no document gives (tone order, CRC-12 polynomial and constant,
 * the LDPC (174,87) code, frame headers, the 50-bit call packing, the Huffman table, command numbers) was measured from
 * the golden vectors (tests/golden/js8) and from received on-air JS8 traffic: docs/rewrite/js8.md lists each finding
 * and how it was measured.
 *
 * JS8 protocol: speeds, CRC-12, LDPC (174,87) encoder, frame packing / unpacking, message -> frames, tones.
 * Header-only, no libc, no malloc.
 *   js8_tones(speed, p9, type, tones)          9-byte payload (72 bits) + 3 type bits -> 79 tones
 *   n = js8_typed(from, text, F, max, &err)    "TO text" -> frames (directed + data), as JS8Call's typed messages
 *   js8_frame_text(p9, type, out, &kind)       a received frame -> its text */
#ifndef JS8_PROTO_H
#define JS8_PROTO_H
#include <stdint.h>
#include "js8_ldpc_tab.h"

enum { JS8_NORMAL = 0, JS8_FAST = 1, JS8_TURBO = 2, JS8_NSPEED = 3 };
struct js8_speed {
    const char *name; char letter;
    float baud;                          /* tone spacing = symbol rate (Hz)                                          */
    uint16_t nsps;                       /* samples per symbol at 8 kHz                                              */
    uint16_t period_ms, delay_ms;        /* slot length; first tone this long after the slot start                  */
    uint8_t costas[3][7];                /* Costas arrays at symbols 0, 36, 72                                       */
};
static const struct js8_speed JS8_SPEED[JS8_NSPEED] = {
    { "NORMAL", 'A', 6.25f, 1280, 15000, 500, { { 4, 2, 5, 6, 1, 3, 0 }, { 4, 2, 5, 6, 1, 3, 0 }, { 4, 2, 5, 6, 1, 3, 0 } } },
    { "FAST",   'B', 10.f,   800, 10000, 200, { { 0, 6, 2, 3, 5, 4, 1 }, { 1, 5, 0, 2, 3, 6, 4 }, { 2, 5, 0, 6, 4, 1, 3 } } },
    { "TURBO",  'C', 20.f,   400,  6000, 100, { { 0, 6, 2, 3, 5, 4, 1 }, { 1, 5, 0, 2, 3, 6, 4 }, { 2, 5, 0, 6, 4, 1, 3 } } },
};
#define JS8_NN 79
#define JS8_ZERO1 159                    /* codeword bits that are 0 in every frame: type MSB, CRC LSB              */
#define JS8_ZERO2 173
static inline int js8_data_pos(int k) { return k < 29 ? 7 + k : 14 + k; }   /* data symbol k (0..57) -> channel symbol */

/* ---------------------------------------------------------------- bits (MSB first in byte arrays) */
static inline int js8_gb(const uint8_t *a, int i) { return (a[i >> 3] >> (7 - (i & 7))) & 1; }
static inline void js8_pb(uint8_t *a, int i, int v) { if (v) a[i >> 3] |= (uint8_t)(0x80u >> (i & 7)); else a[i >> 3] &= (uint8_t)~(0x80u >> (i & 7)); }
static inline uint32_t js8_getn(const uint8_t *a, int i, int n) { uint32_t v = 0; while (n--) v = v << 1 | (uint32_t)js8_gb(a, i++); return v; }
static inline void js8_putn(uint8_t *a, int i, int n, uint32_t v) { for (int k = n - 1; k >= 0; k--) js8_pb(a, i++, (int)(v >> k) & 1); }

/* ---------------------------------------------------------------- CRC-12 (measured: register 12 bits, polynomial word
 * 0xc06, message bits MSB first then one 0 bit, result XOR 0x02a; the low bit is therefore always 0) */
static uint16_t js8_crc12(const uint8_t *p9, int type)
{
    uint16_t r = 0;
    for (int i = 0; i < 76; i++) {
        int x = i < 72 ? js8_gb(p9, i) : i < 75 ? (type >> (74 - i)) & 1 : 0;
        int fb = ((r >> 11) & 1) ^ x;
        r = (uint16_t)((r << 1) & 0xfffu);
        if (fb) r ^= 0xc06u;
    }
    return (uint16_t)(r ^ 0x02au);
}
/* 87 message bits: payload (72), type (3), CRC (12) -> m[11] (MSB first) */
static void js8_msg87(const uint8_t *p9, int type, uint8_t *m)
{
    for (int i = 0; i < 11; i++) m[i] = 0;
    for (int i = 0; i < 9; i++) m[i] = p9[i];
    js8_putn(m, 72, 3, (uint32_t)type);
    js8_putn(m, 75, 12, js8_crc12(p9, type));
}
/* LDPC (174,87): codeword = 87 parity bits, then the 87 message bits */
static void js8_ldpc_encode(const uint8_t *m, uint8_t *cw)
{
    for (int r = 0; r < 87; r++) {
        uint8_t x = 0;
        for (int k = 0; k < 11; k++) x ^= (uint8_t)(JS8_GEN[r][k] & m[k]);
        x ^= (uint8_t)(x >> 4); x ^= (uint8_t)(x >> 2); x ^= (uint8_t)(x >> 1);
        cw[r] = x & 1u;
    }
    for (int i = 0; i < 87; i++) cw[87 + i] = (uint8_t)js8_gb(m, i);
}
/* payload + type -> 79 tones (3 bits per data symbol, MSB first, value = tone: no Gray code in JS8) */
static void js8_tones(int speed, const uint8_t *p9, int type, uint8_t *tones)
{
    uint8_t m[11], cw[174];
    js8_msg87(p9, type, m);
    js8_ldpc_encode(m, cw);
    for (int b = 0; b < 3; b++) for (int j = 0; j < 7; j++) tones[b * 36 + j] = JS8_SPEED[speed].costas[b][j];
    for (int k = 0; k < 58; k++) tones[js8_data_pos(k)] = (uint8_t)(cw[3 * k] << 2 | cw[3 * k + 1] << 1 | cw[3 * k + 2]);
}

/* ---------------------------------------------------------------- strings */
static int js8__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int js8__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static char *js8__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char js8__up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

/* ---------------------------------------------------------------- 28-bit standard call (JT65 / WSPR packing) */
#define JS8_NBASE 262177560u                 /* 37 * 36 * 10 * 27^3                                                  */
static int js8__c37(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : c == ' ' ? 36 : -1; }
struct js8_group { const char *name; uint32_t code; };
/* group calls seen in the golden data: NBASE + 2 and NBASE + 33 (the other built-in groups: codes unknown) */
static const struct js8_group JS8_GROUPS[] = { { "@ALLCALL", JS8_NBASE + 2u }, { "@APRSIS", JS8_NBASE + 33u } };
#define JS8_NGROUP (int)(sizeof JS8_GROUPS / sizeof JS8_GROUPS[0])
static int js8_pack28(const char *call, uint32_t *out)
{
    for (int i = 0; i < JS8_NGROUP; i++) if (js8__eq(call, JS8_GROUPS[i].name)) { *out = JS8_GROUPS[i].code; return 0; }
    int n = js8__len(call); char c[6];
    if (n < 3 || n > 6) return -1;
    int off = (n >= 3 && call[1] >= '0' && call[1] <= '9' && !(call[2] >= '0' && call[2] <= '9')) ? 1 : 0;
    if (n + off > 6) return -1;
    for (int i = 0; i < 6; i++) c[i] = ' ';
    for (int i = 0; i < n; i++) c[i + off] = js8__up(call[i]);
    int v0 = js8__c37(c[0]), v1 = js8__c37(c[1]);
    if (v0 < 0 || v1 < 0 || v1 == 36 || !(c[2] >= '0' && c[2] <= '9')) return -1;
    uint32_t v = (uint32_t)v0 * 36u + (uint32_t)v1;
    v = v * 10u + (uint32_t)(c[2] - '0');
    for (int i = 3; i < 6; i++) {
        int x = c[i] == ' ' ? 26 : c[i] >= 'A' && c[i] <= 'Z' ? c[i] - 'A' : -1;
        if (x < 0) return -1;
        if (c[i] != ' ') for (int j = 3; j < i; j++) if (c[j] == ' ') return -1;   /* no letter after a space      */
        v = v * 27u + (uint32_t)x;
    }
    *out = v; return 0;
}
static const char JS8_A37[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
static void js8_unpack28(uint32_t v, char *out)
{
    for (int i = 0; i < JS8_NGROUP; i++) if (v == JS8_GROUPS[i].code) { js8__ps(out, JS8_GROUPS[i].name); return; }
    if (v >= JS8_NBASE) { char *p = js8__ps(out, "<"); uint32_t t = v - JS8_NBASE; char d[12]; int k = 0; do { d[k++] = (char)('0' + t % 10u); t /= 10u; } while (t); while (k) *p++ = d[--k]; *p++ = '>'; *p = 0; return; }
    char c[7]; c[6] = 0;
    for (int i = 5; i >= 3; i--) { c[i] = (char)(v % 27u == 26 ? ' ' : 'A' + v % 27u); v /= 27u; }
    c[2] = (char)('0' + v % 10u); v /= 10u;
    c[1] = JS8_A37[v % 36u]; v /= 36u;
    c[0] = JS8_A37[v < 37u ? v : 36u];
    int s = 0; while (c[s] == ' ') s++;
    int n = 0; for (int i = s; i < 6 && c[i] != ' '; i++) out[n++] = c[i];
    out[n] = 0;
}

/* ---------------------------------------------------------------- 50-bit call (measured): three groups of three
 * characters, base 38 ("0-9 A-Z space /"), each of the first two groups followed by one flag bit that stands for a '/'
 * after it:  V = (((T0 * 2 + f1) * 38^3 + T1) * 2 + f2) * 38^3 + T2   (T = c0 * 38^2 + c1 * 38 + c2, space = 36). */
static int js8__c38(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : c == ' ' ? 36 : c == '/' ? 37 : -1; }
static const char JS8_A38[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ /";
static int js8_pack50(const char *call, uint64_t *out)
{
    char s[16]; int n = 0, f1 = 0, f2 = 0;
    for (int i = 0; call[i]; i++) { if (n >= 15) return -1; s[n++] = js8__up(call[i]); }
    s[n] = 0;
    if (n > 3 && s[3] == '/') { f1 = 1; for (int i = 3; i < n; i++) s[i] = s[i + 1]; n--; }
    if (n > 6 && s[6] == '/') { f2 = 1; for (int i = 6; i < n; i++) s[i] = s[i + 1]; n--; }
    if (n < 1 || n > 9) return -1;
    uint32_t T[3] = { 0, 0, 0 };
    for (int g = 0; g < 3; g++)
        for (int k = 0; k < 3; k++) {
            int i = g * 3 + k, v = i < n ? js8__c38(s[i]) : 36;
            if (v < 0 || v == 37) return -1;
            T[g] = T[g] * 38u + (uint32_t)v;
        }
    *out = ((((uint64_t)T[0] * 2u + (uint64_t)f1) * 54872u + T[1]) * 2u + (uint64_t)f2) * 54872u + T[2];
    return 0;
}
static void js8_unpack50(uint64_t v, char *out)
{
    uint32_t T2 = (uint32_t)(v % 54872u); v /= 54872u; int f2 = (int)(v & 1u); v >>= 1;
    uint32_t T1 = (uint32_t)(v % 54872u); v /= 54872u; int f1 = (int)(v & 1u); v >>= 1;
    uint32_t T0 = (uint32_t)(v % 54872u);
    uint32_t T[3] = { T0, T1, T2 }; int n = 0;
    for (int g = 0; g < 3; g++) {
        char c[3]; uint32_t t = T[g];
        for (int k = 2; k >= 0; k--) { c[k] = JS8_A38[t % 38u]; t /= 38u; }
        for (int k = 0; k < 3; k++) if (c[k] != ' ') out[n++] = c[k];
        if ((g == 0 && f1) || (g == 1 && f2)) out[n++] = '/';
    }
    out[n] = 0;
}

/* ---------------------------------------------------------------- 15-bit locator (JT65 / WSPR form) */
static int js8_pack_grid(const char *g, uint32_t *out)
{
    if (js8__len(g) < 4) return -1;
    int a = js8__up(g[0]) - 'A', b = js8__up(g[1]) - 'A', c = g[2] - '0', d = g[3] - '0';
    if (a < 0 || a > 17 || b < 0 || b > 17 || c < 0 || c > 9 || d < 0 || d > 9) return -1;
    *out = (uint32_t)(179 - 10 * a - c) * 180u + (uint32_t)(10 * b + d);
    return 0;
}
static int js8_unpack_grid(uint32_t v, char *out)
{
    if (v >= 32400u) { out[0] = 0; return -1; }
    int lon = 179 - (int)(v / 180u), lat = (int)(v % 180u);
    out[0] = (char)('A' + lon / 10); out[1] = (char)('A' + lat / 10); out[2] = (char)('0' + lon % 10); out[3] = (char)('0' + lat % 10); out[4] = 0;
    return 0;
}

/* ---------------------------------------------------------------- frame kinds and headers (measured)
 * payload bit 0 = 1: data ("10" Huffman text, "11" JSC-compressed text);
 * "000" heartbeat / CQ: call (50 bits), CQ flag (1), locator (15), CQ form (3);
 * "011" directed: from (28), to (28), command (5), number (8). */
enum { JS8_K_DATA = 0, JS8_K_HB = 1, JS8_K_COMPOUND = 2, JS8_K_DIRECTED = 3 };
enum { JS8_T_FIRST = 1, JS8_T_LAST = 2 };
/* CQ forms by number: measured 1 = "CQ DX" (golden stimulus), 6 = "CQ CQ" (golden); 0 = the default form, by the guide
 * "CQ CQ CQ" (on-air: the commonest). Forms 2-5 and 7 have no name in this (own-code) build: their names come from
 * JS8 0.1's table (JS8Call-derived, GPL) and are compiled in only with -DJS8_CQ_GPLTABLE (the original line's build,
 * js8_cqgpl.h; owner's decision 2026-12-10). Without it they are 0: a received one prints as "CQ(n)", and they cannot
 * be sent or chosen, until they are measured from JS8Call's own transmissions. */
#ifdef JS8_CQ_GPLTABLE
#include "js8_cqgpl.h"
#else
#define JS8_CQ_F2 0
#define JS8_CQ_F3 0
#define JS8_CQ_F4 0
#define JS8_CQ_F5 0
#define JS8_CQ_F7 0
#endif
static const char *const JS8_CQ[8] = { "CQ CQ CQ", "CQ DX", JS8_CQ_F2, JS8_CQ_F3, JS8_CQ_F4, JS8_CQ_F5, "CQ CQ", JS8_CQ_F7 };
#define JS8_CQ_DEFAULT 6                     /* what our CQ key sends (as the previous JS8.APP: "CQ CQ")              */
/* directed commands by number (measured: golden 7, 15, 25, 31; on-air 29 = the heartbeat acknowledgement) */
struct js8_cmd { uint8_t n, snr; const char *text; };
static const struct js8_cmd JS8_CMDS[] = {
    { 31, 0, "" }, { 15, 0, "GRID" }, { 7, 0, "STATUS" }, { 25, 1, "SNR" }, { 29, 1, "HEARTBEAT SNR" },
};
#define JS8_NCMD (int)(sizeof JS8_CMDS / sizeof JS8_CMDS[0])
#define JS8_SNR_OFS 31                       /* number = SNR + 31 (golden: "SNR -12" = 19)                            */

static int js8_pack_hb(uint8_t *p9, const char *call, const char *grid, int cq, int form)
{
    uint64_t c; uint32_t g = 32400u;
    if (js8_pack50(call, &c)) return -1;
    if (grid && grid[0] && js8_pack_grid(grid, &g)) return -2;
    for (int i = 0; i < 9; i++) p9[i] = 0;
    js8_putn(p9, 3, 18, (uint32_t)(c >> 32)); js8_putn(p9, 21, 32, (uint32_t)c);
    js8_putn(p9, 53, 1, (uint32_t)(cq != 0)); js8_putn(p9, 54, 15, g); js8_putn(p9, 69, 3, (uint32_t)form);
    return 0;
}
static int js8_pack_dir(uint8_t *p9, const char *from, const char *to, int cmd, int num)
{
    uint32_t a, b;
    if (js8_pack28(from, &a) || js8_pack28(to, &b)) return -1;
    for (int i = 0; i < 9; i++) p9[i] = 0;
    js8_putn(p9, 0, 3, 3u); js8_putn(p9, 3, 28, a); js8_putn(p9, 31, 28, b);
    js8_putn(p9, 59, 5, (uint32_t)cmd & 31u); js8_putn(p9, 64, 8, (uint32_t)num & 255u);
    return 0;
}

/* ---------------------------------------------------------------- Huffman text (measured: 38 codes solved from the golden
 * data frames; U and K from received frames whose text is clear in context: "UR SNR +00. NAME MICHEL", "GL SK",
 * "TNX KRUNO FER"). Characters not listed have unknown codes (shown as <?>, left out when sending). */
struct js8_huff { char c; uint8_t len; uint16_t code; };
static const struct js8_huff JS8_HUFF[] = {
    { ' ', 2, 0x1 },  { 'E', 3, 0x4 },  { 'A', 4, 0x3 },  { 'T', 4, 0xd },  { 'R', 5, 0x00 }, { 'H', 5, 0x03 },
    { 'S', 5, 0x14 }, { 'N', 5, 0x17 }, { 'I', 5, 0x1c }, { 'O', 5, 0x1f }, { 'G', 6, 0x05 }, { 'F', 6, 0x09 },
    { 'W', 6, 0x0b }, { 'M', 6, 0x2b }, { 'U', 6, 0x2d }, { 'C', 6, 0x31 }, { 'L', 6, 0x33 }, { 'D', 6, 0x3b }, { '5', 7, 0x04 },
    { '3', 7, 0x05 }, { '2', 7, 0x09 }, { 'Q', 7, 0x10 }, { '1', 7, 0x11 }, { 'J', 7, 0x14 }, { '0', 7, 0x15 },
    { 'X', 7, 0x54 }, { '!', 7, 0x58 }, { '?', 7, 0x59 }, { '+', 7, 0x60 }, { '-', 7, 0x61 }, { 'K', 7, 0x64 }, { 'V', 7, 0x65 },
    { '.', 7, 0x74 }, { 'B', 7, 0x79 }, { '/', 8, 0xea }, { '7', 8, 0xeb }, { '6', 8, 0xf0 }, { '8', 8, 0xf1 },
    { '9', 8, 0xf4 }, { '4', 8, 0xf5 },
};
#define JS8_NHUFF (int)(sizeof JS8_HUFF / sizeof JS8_HUFF[0])
static const struct js8_huff *js8_huff_of(char c)
{
    c = js8__up(c);
    for (int i = 0; i < JS8_NHUFF; i++) if (JS8_HUFF[i].c == c) return &JS8_HUFF[i];
    return 0;
}
/* pack as much of text as fits (code bits <= 69: room for the end mark); returns the characters used (skipped
 * characters without a code count as used). Frame: "10", codes, "0", then 1s. */
static int js8_pack_data(uint8_t *p9, const char *text)
{
    for (int i = 0; i < 9; i++) p9[i] = 0xff;
    js8_putn(p9, 0, 2, 2u);
    int bits = 0, used = 0;
    for (; text[used]; used++) {
        const struct js8_huff *h = js8_huff_of(text[used]);
        if (!h) continue;
        if (bits + h->len > 69) break;
        js8_putn(p9, 2 + bits, h->len, h->code); bits += h->len;
    }
    js8_pb(p9, 2 + bits, 0);
    return used;
}
static void js8_unpack_data(const uint8_t *p9, char *out, int max)
{
    int end = 71; while (end >= 2 && js8_gb(p9, end)) end--;       /* strip the 1s, then the 0 end mark           */
    int n = 0, i = 2; uint32_t cur = 0; int cl = 0;
    while (i < end && n < max - 4) {
        cur = cur << 1 | (uint32_t)js8_gb(p9, i++); cl++;
        int hit = -1;
        for (int k = 0; k < JS8_NHUFF; k++) if (JS8_HUFF[k].len == cl && JS8_HUFF[k].code == cur) { hit = k; break; }
        if (hit >= 0) { out[n++] = JS8_HUFF[hit].c; cur = 0; cl = 0; }
        else if (cl >= 12) { out[n++] = '<'; out[n++] = '?'; out[n++] = '>'; cur = 0; cl = 0; }
    }
    if (cl) { out[n++] = '<'; out[n++] = '?'; out[n++] = '>'; }
    out[n] = 0;
}

/* ---------------------------------------------------------------- received frame -> text */
static char *js8__pnum(char *p, int v, int sign2)
{
    if (sign2) { *p++ = v < 0 ? '-' : '+'; if (v < 0) v = -v; *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
    char d[8]; int k = 0; do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) *p++ = d[--k]; *p = 0; return p;
}
/* out >= 64 bytes; *kind = JS8_K_*; returns 0, or -1 for a frame kind we cannot read */
static int js8_frame_text(const uint8_t *p9, int type, char *out, int *kind)
{
    (void)type;
    char a[16], b[16], *p = out; out[0] = 0;
    if (js8_gb(p9, 0)) {
        *kind = JS8_K_DATA;
        if (js8_gb(p9, 1)) { js8__ps(out, "<?>"); return 0; }    /* JSC-compressed: needs JS8Call's dictionary     */
        js8_unpack_data(p9, out, 64); return 0;
    }
    uint32_t h = js8_getn(p9, 0, 3);
    if (h == 0u) {
        *kind = JS8_K_HB;
        uint64_t c = (uint64_t)js8_getn(p9, 3, 18) << 32 | js8_getn(p9, 21, 32);
        js8_unpack50(c, a);
        int cq = js8_gb(p9, 53), form = (int)js8_getn(p9, 69, 3); char g[6];
        js8_unpack_grid(js8_getn(p9, 54, 15), g);
        p = js8__ps(p, a); p = js8__ps(p, cq ? ": @ALLCALL " : ": @HB ");
        if (cq) { if (JS8_CQ[form]) p = js8__ps(p, JS8_CQ[form]); else { p = js8__ps(p, "CQ("); p = js8__pnum(p, form, 0); *p++ = ')'; *p = 0; } }
        else { p = js8__ps(p, "HEARTBEAT"); if (form) { p = js8__ps(p, " #"); p = js8__pnum(p, form, 0); } }
        if (g[0]) { *p++ = ' '; p = js8__ps(p, g); }
        return 0;
    }
    if (h == 3u) {
        *kind = JS8_K_DIRECTED;
        js8_unpack28(js8_getn(p9, 3, 28), a); js8_unpack28(js8_getn(p9, 31, 28), b);
        int cmd = (int)js8_getn(p9, 59, 5), num = (int)js8_getn(p9, 64, 8);
        p = js8__ps(p, a); p = js8__ps(p, ": "); p = js8__ps(p, b); *p++ = ' '; *p = 0;
        for (int i = 0; i < JS8_NCMD; i++)
            if (JS8_CMDS[i].n == cmd) {
                p = js8__ps(p, JS8_CMDS[i].text);
                if (JS8_CMDS[i].snr) { *p++ = ' '; p = js8__pnum(p, num - JS8_SNR_OFS, 1); }
                return 0;
            }
        p = js8__ps(p, "CMD"); p = js8__pnum(p, cmd, 0);
        if (num) { *p++ = ' '; p = js8__pnum(p, num, 0); }
        return 0;
    }
    *kind = JS8_K_COMPOUND;
    js8__ps(out, "<compound>");
    return -1;
}

/* ---------------------------------------------------------------- typed message -> frames (as JS8.APP 0.1 sent them:
 * "TO text" = a directed frame (command GRID when the text starts with GRID, else the plain directed form) and the
 * text in Huffman data frames; "TO" alone = one directed frame) */
struct js8_frame { uint8_t p9[9]; uint8_t type; };
enum { JS8_E_FROM = -1, JS8_E_TO = -2, JS8_E_LONG = -3 };
static int js8_typed(const char *from, const char *text, struct js8_frame *F, int max, int *err)
{
    char to[16]; int i = 0, n = 0, k = 0;
    *err = 0;
    while (text[i] == ' ') i++;
    while (text[i] && text[i] != ' ' && k < 15) to[k++] = js8__up(text[i++]);
    to[k] = 0;
    uint32_t dummy;
    if (js8_pack28(from, &dummy)) { *err = JS8_E_FROM; return 0; }
    if (!to[0] || js8_pack28(to, &dummy)) { *err = JS8_E_TO; return 0; }
    const char *rest = text + i; while (*rest == ' ') rest++;
    int cmd = 31;
    if (rest[0] == 'G' && rest[1] == 'R' && rest[2] == 'I' && rest[3] == 'D' && (rest[4] == ' ' || !rest[4])) { cmd = 15; rest += 4; if (!*rest) rest = " "; }
    js8_pack_dir(F[n].p9, from, to, cmd, 0); F[n].type = *rest ? JS8_T_FIRST : JS8_T_FIRST | JS8_T_LAST; n++;
    char up[256]; int m = 0;
    for (const char *s = rest; *s && m < 255; s++) up[m++] = js8__up(*s);
    up[m] = 0;
    int pos = 0;
    while (up[pos]) {
        if (n >= max) { *err = JS8_E_LONG; return n; }
        int used = js8_pack_data(F[n].p9, up + pos);
        if (!used) break;
        pos += used; F[n].type = 0; n++;
    }
    if (n > 1) F[n - 1].type |= JS8_T_LAST;
    return n;
}
#endif
