/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: S. Franke, B. Somerville, J. Taylor, "The FT4 and FT8 Communication Protocols", QEX July/August
 * 2020: section 2 + Tables 1, 2, 7 (message types and bit fields), section 3 (CRC-14, polynomial 0x6757, message
 * zero-extended to 82 bits), Appendix A (c28 / g15 / g25 / f71 / c58 / hash definitions, FT4 scrambling sequence)
 * and the public-domain reference programs of its ref. [14] (ft4_ft8_protocols.tgz: std_call_to_c28, grid4_to_g15,
 * grid6_to_g25, free_text_to_f71, nonstd_to_c58, hashcodes, gen_crc14; copies in docs/rewrite/ftx_ref14/).
 *
 * FT8 / FT4 77-bit messages: pack, unpack, CRC-14, call-sign hashes. Header-only, no libc, no malloc.
 *
 *   uint8_t a[10];                          77 bits, MSB first (bit i = a[i >> 3] >> (7 - (i & 7)))
 *   int rc = ftx_pack(text, a, FTX_RULES_STRICT);   FT8.APP rules: standard messages (types 1 and 2) only
 *   int rc = ftx_pack(text, a, FTX_RULES_ANY);      FT4.APP rules: + CQ modifiers, type 4, free text
 *   ftx_unpack(a, out, &hashtab);           -> WSJT-X style text (out >= 40 bytes); 0 = ok
 *   uint16_t c = ftx_crc14(a);              CRC of the 77 bits
 *
 * The two rule sets reproduce the transmit behaviour of the two apps they replace, as measured from their output
 * (tests/golden/ft8|ft4/tx): STRICT refuses what it cannot send as a standard message (codes FTX_E_*), accepts
 * lower case and runs of spaces, sends reports -50..+49 (-50..-31 as 101 + report, the extended range) and RR73 as
 * the locator "RR73" (it reads the same);
 * ANY takes upper case only, splits at single spaces, sends reports without a range check, takes the first four
 * characters of a longer locator, maps the 3DA0 prefix to 3D0 and falls back to type 4 / free text. */
#ifndef FTX_PACK_H
#define FTX_PACK_H
#include <stdint.h>

enum { FTX_E_ARG = -1, FTX_E_CHAR = -2, FTX_E_LEN = -3, FTX_E_CALL = -4, FTX_E_GRID = -5, FTX_E_MSG = -6 };
enum { FTX_RULES_STRICT = 0, FTX_RULES_ANY = 1 };

#define FTX_NTOKENS 2063592u
#define FTX_MAX22   4194304u
#define FTX_MAXGRID4 32400u

/* ---------------------------------------------------------------- bit helpers */
static inline void ftx__put(uint8_t *a, int pos, int nbits, uint32_t v)     /* nbits <= 32, MSB first */
{
    for (int i = nbits - 1; i >= 0; i--, pos++) {
        uint8_t m = (uint8_t)(0x80u >> (pos & 7));
        if ((v >> i) & 1u) a[pos >> 3] |= m; else a[pos >> 3] &= (uint8_t)~m;
    }
}
static inline uint32_t ftx__get(const uint8_t *a, int pos, int nbits)
{
    uint32_t v = 0;
    for (int i = 0; i < nbits; i++, pos++) v = v << 1 | ((a[pos >> 3] >> (7 - (pos & 7))) & 1u);
    return v;
}
static inline void ftx__put64(uint8_t *a, int pos, int nbits, uint64_t v)
{
    if (nbits > 32) { ftx__put(a, pos, nbits - 32, (uint32_t)(v >> 32)); pos += nbits - 32; nbits = 32; }
    ftx__put(a, pos, nbits, (uint32_t)v);
}
static inline uint64_t ftx__get64(const uint8_t *a, int pos, int nbits)
{
    uint64_t v = 0;
    if (nbits > 32) { v = ftx__get(a, pos, nbits - 32); pos += nbits - 32; nbits = 32; }
    return v << nbits | ftx__get(a, pos, nbits);
}

/* ---------------------------------------------------------------- CRC-14 (QEX section 3) */
static uint16_t ftx_crc14(const uint8_t *a77)
{
    uint32_t r = 0;
    for (int i = 0; i < 82; i++) {                     /* 77 message bits, zero-extended to 82                     */
        uint32_t b = i < 77 ? (a77[i >> 3] >> (7 - (i & 7))) & 1u : 0u;
        uint32_t t = ((r >> 13) & 1u) ^ b;
        r = (r << 1) & 0x3fffu;
        if (t) r ^= 0x2757u;                           /* 0x6757 without its x^14 term                             */
    }
    return (uint16_t)r;
}
/* 91-bit message + CRC word (12 bytes, bits 77..90 = CRC) */
static void ftx_add_crc(const uint8_t *a77, uint8_t *a91)
{
    for (int i = 0; i < 12; i++) a91[i] = i < 10 ? a77[i] : 0;
    a91[9] &= 0xf8u;                                   /* keep 77 bits                                             */
    ftx__put(a91, 77, 14, ftx_crc14(a91));
}

/* FT4 only: the 77 bits are XORed with this sequence before CRC and FEC (QEX Appendix A) */
static const uint8_t FTX_FT4_RVEC[10] = { 0x4a, 0x5e, 0x89, 0xb4, 0xb0, 0x8a, 0x79, 0x55, 0xbe, 0x28 };

/* ---------------------------------------------------------------- character sets (Appendix A) */
static const char FTX_A1[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char FTX_A4[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char FTX_C38[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/";
static const char FTX_C42[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-./?";
static int ftx__idx(const char *set, char c) { for (int i = 0; set[i]; i++) if (set[i] == c) return i; return -1; }
static int ftx__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int ftx__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int ftx__isd(char c) { return c >= '0' && c <= '9'; }
static int ftx__isl(char c) { return c >= 'A' && c <= 'Z'; }
static char *ftx__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }

/* ---------------------------------------------------------------- call-sign hashes (ref. [14] hashcodes) */
static uint32_t ftx_hash(const char *call, int nbits)
{
    uint64_t n = 0; int i = 0;
    while (call[i] == ' ') i++;                        /* adjustl                                                  */
    for (int k = 0; k < 11; k++) {
        char c = call[i] ? call[i++] : ' ';
        int j = ftx__idx(FTX_C38, c); if (j < 0) j = 0;
        n = 38u * n + (uint64_t)j;
    }
    return (uint32_t)((47055833459ull * n) >> (64 - nbits));
}

/* Hash table of the non-standard calls heard (shown as <CALL> when a later message carries only the hash). */
#define FTX_HASH_N 32
struct ftx_hashtab { uint32_t h22[FTX_HASH_N]; char call[FTX_HASH_N][12]; uint8_t n, next; };
static void ftx_hash_clear(struct ftx_hashtab *t) { if (t) { t->n = 0; t->next = 0; } }
static void ftx_hash_add(struct ftx_hashtab *t, const char *call)
{
    if (!t || !call[0] || call[0] == '<') return;
    uint32_t h = ftx_hash(call, 22);
    for (int i = 0; i < t->n; i++) if (t->h22[i] == h) { int k = 0; while (call[k] && k < 11) { t->call[i][k] = call[k]; k++; } t->call[i][k] = 0; return; }
    int i = t->n < FTX_HASH_N ? t->n++ : t->next++ % FTX_HASH_N;
    t->h22[i] = h; int k = 0; while (call[k] && k < 11) { t->call[i][k] = call[k]; k++; } t->call[i][k] = 0;
}
static int ftx_hash_find(const struct ftx_hashtab *t, uint32_t h, int nbits, char *out)
{
    if (t) for (int i = 0; i < t->n; i++) if ((t->h22[i] >> (22 - nbits)) == h) { ftx__ps(out, t->call[i]); return 1; }
    ftx__ps(out, "<...>"); return 0;
}
static void ftx__bracket(char *out)                    /* CALL -> <CALL> (in place; "<...>" stays)                 */
{
    if (out[0] == '<') return;
    int n = ftx__len(out); out[n + 2] = 0; out[n + 1] = '>';
    for (int i = n; i > 0; i--) out[i] = out[i - 1];
    out[0] = '<';
}

/* ---------------------------------------------------------------- standard call <-> c28 (ref. [14] std_call_to_c28) */
/* 6-character form with the area digit in the third position; 0 = not a standard call */
static int ftx__std6(const char *c, int n, char *o)
{
    if (n < 3 || n > 6) return 0;
    int d = ftx__isd(c[2]) ? 2 : ftx__isd(c[1]) ? 1 : -1;
    if (d < 0) return 0;
    int pre = d, k = 0;
    if (pre == 1) o[k++] = ' ';
    for (int i = 0; i < n; i++) o[k++] = c[i];
    if (k > 6) return 0;
    while (k < 6) o[k++] = ' ';
    o[6] = 0;
    /* positions: 1 space/digit/letter, 2 digit/letter, 3 digit, 4..6 letters then spaces (suffix 1..3 letters) */
    if (ftx__idx(FTX_A1, o[0]) < 0 || !(ftx__isd(o[1]) || ftx__isl(o[1])) || !ftx__isd(o[2])) return 0;
    if (!ftx__isl(o[3])) return 0;
    for (int i = 4; i < 6; i++) if (!(ftx__isl(o[i]) || (o[i] == ' ' && (i == 5 || o[i + 1] == ' ')))) return 0;
    if (o[4] == ' ' && o[5] != ' ') return 0;
    if (!ftx__isl(o[0]) && !ftx__isl(o[1])) return 0;  /* prefix: at least one letter (QEX Appendix A)           */
    return 1;
}
static uint32_t ftx__c28_std(const char *o6)
{
    uint32_t i1 = (uint32_t)ftx__idx(FTX_A1, o6[0]), i2 = (uint32_t)(ftx__isd(o6[1]) ? o6[1] - '0' : o6[1] - 'A' + 10),
             i3 = (uint32_t)(o6[2] - '0'), i4 = (uint32_t)ftx__idx(FTX_A4, o6[3]), i5 = (uint32_t)ftx__idx(FTX_A4, o6[4]),
             i6 = (uint32_t)ftx__idx(FTX_A4, o6[5]);
    return FTX_NTOKENS + FTX_MAX22 + 36u * 10u * 27u * 27u * 27u * i1 + 10u * 27u * 27u * 27u * i2 + 27u * 27u * 27u * i3 +
           27u * 27u * i4 + 27u * i5 + i6;
}
/* c28 -> text; returns 0 = call, 1 = token (CQ...), 2 = hash; out >= 14 bytes */
static int ftx__c28_text(uint32_t n, char *out, const struct ftx_hashtab *t)
{
    if (n < 3) { ftx__ps(out, n == 0 ? "DE" : n == 1 ? "QRZ" : "CQ"); return 1; }
    if (n <= 1002) { uint32_t v = n - 3; char *p = ftx__ps(out, "CQ "); p[0] = (char)('0' + v / 100); p[1] = (char)('0' + v / 10 % 10); p[2] = (char)('0' + v % 10); p[3] = 0; return 1; }
    if (n <= 532443u) {
        uint32_t v = n - 1003u; char s[5]; for (int i = 3; i >= 0; i--) { s[i] = FTX_A4[v % 27u]; v /= 27u; } s[4] = 0;
        char *p = ftx__ps(out, "CQ "); for (int i = 0; i < 4; i++) if (s[i] != ' ') *p++ = s[i];
        *p = 0; if (p == out + 3) out[2] = 0;
        return 1;
    }
    if (n < FTX_NTOKENS) { ftx__ps(out, "CQ"); return 1; }  /* unused token values                                  */
    if (n < FTX_NTOKENS + FTX_MAX22) { ftx_hash_find(t, n - FTX_NTOKENS, 22, out); ftx__bracket(out); return 2; }
    n -= FTX_NTOKENS + FTX_MAX22;
    char s[7]; s[6] = 0;
    s[5] = FTX_A4[n % 27u]; n /= 27u; s[4] = FTX_A4[n % 27u]; n /= 27u; s[3] = FTX_A4[n % 27u]; n /= 27u;
    s[2] = (char)('0' + n % 10u); n /= 10u; s[1] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[n % 36u]; n /= 36u;
    s[0] = n < 37u ? FTX_A1[n] : '?';
    char *p = out; for (int i = 0; i < 6; i++) if (s[i] != ' ') *p++ = s[i];
    *p = 0;
    return 0;
}

/* ---------------------------------------------------------------- grids and reports (ref. [14] grid4_to_g15) */
static int ftx__grid4(const char *g) { return g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && ftx__isd(g[2]) && ftx__isd(g[3]); }
static uint32_t ftx__g15_grid(const char *g) { return (uint32_t)(g[0] - 'A') * 1800u + (uint32_t)(g[1] - 'A') * 100u + (uint32_t)(g[2] - '0') * 10u + (uint32_t)(g[3] - '0'); }
static char *ftx__rpt(char *p, int r) { *p++ = r < 0 ? '-' : '+'; if (r < 0) r = -r; *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); *p = 0; return p; }

/* ---------------------------------------------------------------- multi-precision free text (f71, base 42) */
static void ftx__f71_pack(const char *t13, uint8_t *a)      /* 13 characters, right-adjusted -> bits 0..70         */
{
    uint8_t q[9] = { 0 };                                      /* 72-bit big-endian accumulator                       */
    for (int i = 0; i < 13; i++) {
        int j = ftx__idx(FTX_C42, t13[i]); if (j < 0) j = 0;
        uint32_t c = (uint32_t)j;
        for (int k = 8; k >= 0; k--) { uint32_t v = (uint32_t)q[k] * 42u + c; q[k] = (uint8_t)v; c = v >> 8; }
    }
    for (int i = 0; i < 71; i++) { int b = i + 1; ftx__put(a, i, 1, (q[b >> 3] >> (7 - (b & 7))) & 1u); }
}
static void ftx__f71_text(const uint8_t *a, char *out)
{
    uint8_t q[9] = { 0 };
    for (int i = 0; i < 71; i++) { int b = i + 1; if (ftx__get(a, i, 1)) q[b >> 3] |= (uint8_t)(0x80u >> (b & 7)); }
    char s[14]; s[13] = 0;
    for (int i = 12; i >= 0; i--) {                            /* divide by 42                                         */
        uint32_t r = 0;
        for (int k = 0; k < 9; k++) { uint32_t v = r << 8 | q[k]; q[k] = (uint8_t)(v / 42u); r = v % 42u; }
        s[i] = FTX_C42[r];
    }
    int b = 0, e = 13; while (b < e && s[b] == ' ') b++; while (e > b && s[e - 1] == ' ') e--;
    int k = 0; for (int i = b; i < e; i++) out[k++] = s[i];
    out[k] = 0;
}

/* ---------------------------------------------------------------- tables for contest types (ref. [14]) */
static const char FTX_SEC[84][4] = { "AB","AK","AL","AR","AZ","BC","CO","CT","DE","EB","EMA","ENY","EPA","EWA","GA","GTA",
    "IA","ID","IL","IN","KS","KY","LA","LAX","MAR","MB","MDC","ME","MI","MN","MO","MS","MT","NC","ND","NE","NFL","NH",
    "NL","NLI","NM","NNJ","NNY","NT","NTX","NV","OH","OK","ONE","ONN","ONS","OR","ORG","PAC","PR","QC","RI","SB","SC",
    "SCV","SD","SDG","SF","SFL","SJV","SK","SNJ","STX","SV","TN","UT","VA","VI","VT","WCF","WI","WMA","WNY","WPA",
    "WTX","WV","WWA","WY","DX" };
static const char FTX_STATE[65][3] = { "AL","AK","AZ","AR","CA","CO","CT","DE","FL","GA","HI","ID","IL","IN","IA","KS",
    "KY","LA","ME","MD","MA","MI","MN","MS","MO","MT","NE","NV","NH","NJ","NM","NY","NC","ND","OH","OK","OR","PA","RI",
    "SC","SD","TN","TX","UT","VT","VA","WA","WV","WI","WY","NB","NS","QC","ON","MB","SK","AB","BC","NWT","NF","LB","NU",
    "YT","PEI","DC" };

/* ---------------------------------------------------------------- unpack */
static char *ftx__suffix(char *p, int flag, int i3) { if (flag && p[-1] != '>') p = ftx__ps(p, i3 == 2 ? "/P" : "/R"); return p; }

static int ftx_unpack(const uint8_t *a, char *out, struct ftx_hashtab *t)
{
    uint32_t i3 = ftx__get(a, 74, 3), n3 = ftx__get(a, 71, 3);
    char c1[16], c2[16], *p = out; *p = 0;
    if (i3 == 1 || i3 == 2) {                                  /* c28 r1 c28 r1 R1 g15 (type 2: p1)                    */
        uint32_t n1 = ftx__get(a, 0, 28), n2 = ftx__get(a, 29, 28), r1 = ftx__get(a, 28, 1), r2 = ftx__get(a, 57, 1);
        uint32_t R = ftx__get(a, 58, 1), g = ftx__get(a, 59, 15);
        int k1 = ftx__c28_text(n1, c1, t), k2 = ftx__c28_text(n2, c2, t);
        if (k2 == 1) return -1;                                /* CQ / DE / QRZ only as the first word               */
        p = ftx__ps(p, c1); if (k1 != 1) p = ftx__suffix(p, (int)r1, (int)i3);
        *p++ = ' '; p = ftx__ps(p, c2); p = ftx__suffix(p, (int)r2, (int)i3);
        if (g < FTX_MAXGRID4) {
            if (R) p = ftx__ps(p, " R");
            *p++ = ' '; *p++ = (char)('A' + g / 1800u); *p++ = (char)('A' + g / 100u % 18u); *p++ = (char)('0' + g / 10u % 10u); *p++ = (char)('0' + g % 10u); *p = 0;
        } else {
            int ir = (int)(g - FTX_MAXGRID4);
            if (ir == 1) { if (R) p = ftx__ps(p, " R"); }
            else if (ir == 2) p = ftx__ps(p, " RRR");
            else if (ir == 3) p = ftx__ps(p, " RR73");
            else if (ir == 4) p = ftx__ps(p, " 73");
            else if (ir >= 5) {
                int r = ir - 35; if (r > 50) r -= 101;          /* -50..-31 sent as 101 + report                      */
                *p++ = ' '; if (R) *p++ = 'R';
                p = ftx__rpt(p, r);
            } else return -1;
        }
        if (k1 == 0) ftx_hash_add(t, c1);
        if (k2 == 0) ftx_hash_add(t, c2);
        return 0;
    }
    if (i3 == 4) {                                             /* h12 c58 h1 r2 c1                                    */
        uint32_t h12 = ftx__get(a, 0, 12), h1 = ftx__get(a, 70, 1), r2 = ftx__get(a, 71, 2), cq = ftx__get(a, 73, 1);
        uint64_t n = ftx__get64(a, 12, 58);
        char s[12]; s[11] = 0;
        for (int i = 10; i >= 0; i--) { s[i] = FTX_C38[n % 38u]; n /= 38u; }
        int b = 0, e = 11; while (b < e && s[b] == ' ') b++; while (e > b && s[e - 1] == ' ') e--;
        int k = 0; for (int i = b; i < e; i++) c2[k++] = s[i];
        c2[k] = 0;
        if (!k) return -1;
        ftx_hash_add(t, c2);
        if (cq) { p = ftx__ps(p, "CQ "); ftx__ps(p, c2); return 0; }
        ftx_hash_find(t, h12, 12, c1); ftx__bracket(c1);
        if (h1) { p = ftx__ps(p, c2); *p++ = ' '; p = ftx__ps(p, c1); }
        else { p = ftx__ps(p, c1); *p++ = ' '; p = ftx__ps(p, c2); }
        if (r2 == 1) p = ftx__ps(p, " RRR"); else if (r2 == 2) p = ftx__ps(p, " RR73"); else if (r2 == 3) p = ftx__ps(p, " 73");
        return 0;
    }
    if (i3 == 0 && n3 == 0) { ftx__f71_text(a, out); return out[0] ? 0 : -1; }
    if (i3 == 0 && n3 == 5) {                                  /* telemetry: 18 hex digits (71 bits)                  */
        uint64_t hi = ftx__get64(a, 0, 7), lo = ftx__get64(a, 7, 64);
        char s[19]; s[18] = 0;
        for (int i = 17; i >= 2; i--) { s[i] = "0123456789ABCDEF"[lo & 15u]; lo >>= 4; }
        s[1] = "0123456789ABCDEF"[hi & 15u]; s[0] = "0123456789ABCDEF"[(hi >> 4) & 7u];
        int b = 0; while (b < 17 && s[b] == '0') b++;
        ftx__ps(out, s + b); return 0;
    }
    if (i3 == 0 && n3 == 1) {                                  /* DXpedition: c28 c28 h10 r5                          */
        int k1 = ftx__c28_text(ftx__get(a, 0, 28), c1, t), k2 = ftx__c28_text(ftx__get(a, 28, 28), c2, t);
        if (k1 == 1 || k2 == 1) return -1;
        char h[16]; ftx_hash_find(t, ftx__get(a, 56, 10), 10, h); ftx__bracket(h);
        p = ftx__ps(p, c1); p = ftx__ps(p, " RR73; "); p = ftx__ps(p, c2); *p++ = ' '; p = ftx__ps(p, h); *p++ = ' ';
        ftx__rpt(p, (int)ftx__get(a, 66, 5) * 2 - 30); return 0;
    }
    if (i3 == 0 && (n3 == 3 || n3 == 4)) {                     /* ARRL Field Day: c28 c28 R1 n4 k3 S7                 */
        int k1 = ftx__c28_text(ftx__get(a, 0, 28), c1, t), k2 = ftx__c28_text(ftx__get(a, 28, 28), c2, t);
        uint32_t R = ftx__get(a, 56, 1), n4 = ftx__get(a, 57, 4), k3 = ftx__get(a, 61, 3), s7 = ftx__get(a, 64, 7);
        if (k1 == 1 || k2 == 1 || s7 > 83 || k3 > 5) return -1;
        p = ftx__ps(p, c1); *p++ = ' '; p = ftx__ps(p, c2); *p++ = ' '; if (R) p = ftx__ps(p, "R ");
        uint32_t ntx = n4 + 1u + (n3 == 4 ? 16u : 0u);
        if (ntx >= 10) *p++ = (char)('0' + ntx / 10u);
        *p++ = (char)('0' + ntx % 10u); *p++ = (char)('A' + k3); *p++ = ' '; ftx__ps(p, FTX_SEC[s7]); return 0;
    }
    if (i3 == 3) {                                             /* RTTY Roundup: t1 c28 c28 R1 r3 s13                  */
        uint32_t tu = ftx__get(a, 0, 1), R = ftx__get(a, 57, 1), r3 = ftx__get(a, 58, 3), s13 = ftx__get(a, 61, 13);
        int k1 = ftx__c28_text(ftx__get(a, 1, 28), c1, t), k2 = ftx__c28_text(ftx__get(a, 29, 28), c2, t);
        if (k1 == 1 || k2 == 1) return -1;
        if (tu) p = ftx__ps(p, "TU; ");
        p = ftx__ps(p, c1); *p++ = ' '; p = ftx__ps(p, c2); *p++ = ' '; if (R) p = ftx__ps(p, "R ");
        *p++ = '5'; *p++ = (char)('2' + r3); *p++ = '9'; *p++ = ' ';
        if (s13 > 8000u && s13 <= 8065u) ftx__ps(p, FTX_STATE[s13 - 8001u]);
        else if (s13 <= 7999u) { p[0] = (char)('0' + s13 / 1000u); p[1] = (char)('0' + s13 / 100u % 10u); p[2] = (char)('0' + s13 / 10u % 10u); p[3] = (char)('0' + s13 % 10u); p[4] = 0; }
        else return -1;
        return 0;
    }
    if (i3 == 5) {                                             /* EU VHF: h12 h22 R1 r3 s11 g25                       */
        char h1[16], h2[16];
        ftx_hash_find(t, ftx__get(a, 0, 12), 12, h1); ftx__bracket(h1);
        ftx_hash_find(t, ftx__get(a, 12, 22), 22, h2); ftx__bracket(h2);
        uint32_t R = ftx__get(a, 34, 1), r3 = ftx__get(a, 35, 3), s11 = ftx__get(a, 38, 11), g = ftx__get(a, 49, 25);
        if (g >= 18u * 18u * 100u * 576u) return -1;
        p = ftx__ps(p, h1); *p++ = ' '; p = ftx__ps(p, h2); *p++ = ' '; if (R) p = ftx__ps(p, "R ");
        *p++ = '5'; *p++ = (char)('2' + r3); *p++ = '0' + (char)(s11 / 1000u % 10u); *p++ = (char)('0' + s11 / 100u % 10u);
        *p++ = (char)('0' + s11 / 10u % 10u); *p++ = (char)('0' + s11 % 10u); *p++ = ' ';
        *p++ = (char)('A' + g / 1036800u); *p++ = (char)('A' + g / 57600u % 18u); *p++ = (char)('0' + g / 5760u % 10u);
        *p++ = (char)('0' + g / 576u % 10u); *p++ = (char)('A' + g / 24u % 24u); *p++ = (char)('A' + g % 24u); *p = 0;
        return 0;
    }
    return -1;                                                 /* types not defined in QEX Table 1                    */
}

/* ---------------------------------------------------------------- pack */
/* call (with optional /R or /P) -> c28 + suffix flag; returns 0 ok, else FTX_E_CALL. sfx: 0 none, 1 /R, 2 /P */
static int ftx__call28(const char *w, int n, uint32_t *c28, int *sfx, int rules)
{
    char tmp[16]; int k = 0;
    *sfx = 0;
    if (n > 2 && w[n - 2] == '/' && (w[n - 1] == 'R' || w[n - 1] == 'P')) { *sfx = w[n - 1] == 'R' ? 1 : 2; n -= 2; }
    if (n > 13) return FTX_E_CALL;
    for (int i = 0; i < n; i++) tmp[k++] = w[i];
    tmp[k] = 0;
    if (rules == FTX_RULES_ANY && k > 4 && tmp[0] == '3' && tmp[1] == 'D' && tmp[2] == 'A' && tmp[3] == '0') {   /* 3DA0 -> 3D0 */
        for (int i = 2; i <= k; i++) tmp[i] = tmp[i + 1];
        k--;
    }
    char o[7];
    if (!ftx__std6(tmp, k, o)) return FTX_E_CALL;
    *c28 = ftx__c28_std(o);
    return 0;
}
static int ftx__nonstd_ok(const char *w, int n)               /* c58: up to 11 of " 0-9A-Z/", one digit at least     */
{
    if (n < 3 || n > 11) return 0;
    int d = 0, l = 0;
    for (int i = 0; i < n; i++) { if (ftx__isd(w[i])) d = 1; else if (ftx__isl(w[i])) l = 1; else if (w[i] != '/') return 0; }
    return d && l;
}
static uint64_t ftx__c58(const char *w, int n)                 /* right-adjusted in 11 characters                     */
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = v * 38u + (uint64_t)ftx__idx(FTX_C38, w[i]);
    return v;
}
static int ftx__cqmod(const char *w, int n, uint32_t *c28)     /* CQ nnn / CQ A..ZZZZ (Table 7)                       */
{
    int dig = 1, let = 1;
    for (int i = 0; i < n; i++) { if (!ftx__isd(w[i])) dig = 0; if (!ftx__isl(w[i])) let = 0; }
    if (dig && n == 3) { *c28 = 3u + (uint32_t)((w[0] - '0') * 100 + (w[1] - '0') * 10 + (w[2] - '0')); return 1; }
    if (let && n <= 4) { uint32_t v = 0; for (int i = 0; i < n; i++) v = v * 27u + (uint32_t)(w[i] - 'A' + 1); *c28 = 1003u + v; return 1; }
    return 0;
}

static int ftx_pack(const char *msg, uint8_t *a, int rules)
{
    if (!msg || !a) return FTX_E_ARG;
    for (int i = 0; i < 10; i++) a[i] = 0;
    char s[40]; int n = 0;
    for (const char *q = msg; *q; q++) {
        char c = *q;
        if (rules == FTX_RULES_STRICT) {
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (!(ftx__isl(c) || ftx__isd(c) || c == ' ' || c == '/' || c == '+' || c == '-')) return FTX_E_CHAR;
            if (c == ' ' && (n == 0 || s[n - 1] == ' ')) continue;         /* runs of spaces                          */
        } else if (ftx__idx(FTX_C42, c) < 0) return FTX_E_CHAR;
        if (n >= 37) return FTX_E_LEN;
        s[n++] = c;
    }
    while (n && s[n - 1] == ' ') n--;
    s[n] = 0;
    if (!n) return FTX_E_MSG;

    /* words; STRICT: separated by one space (runs already collapsed); ANY: split at single spaces (empty words) */
    const char *w[8]; int wl[8], nw = 0;
    {
        int i = 0;
        if (rules == FTX_RULES_ANY) while (s[i] == ' ') i++;
        while (i <= n && nw < 8) {
            int b = i; while (i < n && s[i] != ' ') i++;
            w[nw] = s + b; wl[nw] = i - b; nw++;
            if (i >= n) break;
            i++;
        }
    }
    if (rules == FTX_RULES_STRICT) {
        if (nw < 2 || nw > 3) return FTX_E_MSG;
        uint32_t c1, c2; int s1 = 0, s2 = 0;
        if (wl[0] == 2 && w[0][0] == 'C' && w[0][1] == 'Q') c1 = 2;
        else if (wl[0] == 2 && w[0][0] == 'D' && w[0][1] == 'E') c1 = 0;
        else if (wl[0] == 3 && w[0][0] == 'Q' && w[0][1] == 'R' && w[0][2] == 'Z') c1 = 1;
        else if (ftx__call28(w[0], wl[0], &c1, &s1, rules)) return FTX_E_CALL;
        if (ftx__call28(w[1], wl[1], &c2, &s2, rules)) return FTX_E_CALL;
        if ((s1 == 1 && s2 == 2) || (s1 == 2 && s2 == 1)) return FTX_E_CALL;
        uint32_t g = FTX_MAXGRID4 + 1u, R = 0;
        if (nw == 3) {
            const char *x = w[2]; int xl = wl[2];
            if (xl == 3 && x[0] == 'R' && x[1] == 'R' && x[2] == 'R') g = FTX_MAXGRID4 + 2u;
            else if (xl == 2 && x[0] == '7' && x[1] == '3') g = FTX_MAXGRID4 + 4u;
            else if (xl == 4 && ftx__grid4(x)) g = ftx__g15_grid(x);      /* RR73 too: sent as the locator RR73   */
            else {
                if (x[0] == 'R' && xl > 1) { R = 1; x++; xl--; }
                if ((x[0] != '+' && x[0] != '-') || xl < 2 || xl > 3) return FTX_E_GRID;
                int v = 0; for (int i = 1; i < xl; i++) { if (!ftx__isd(x[i])) return FTX_E_GRID; v = v * 10 + (x[i] - '0'); }
                if (x[0] == '-') v = -v;
                if (v < -50 || v > 49) return FTX_E_GRID;
                g = FTX_MAXGRID4 + (uint32_t)(v >= -30 ? v + 35 : v + 136);
            }
        }
        int i3 = (s1 == 2 || s2 == 2) ? 2 : 1;
        ftx__put(a, 0, 28, c1); ftx__put(a, 28, 1, s1 ? 1u : 0u); ftx__put(a, 29, 28, c2); ftx__put(a, 57, 1, s2 ? 1u : 0u);
        ftx__put(a, 58, 1, R); ftx__put(a, 59, 15, g); ftx__put(a, 74, 3, (uint32_t)i3);
        return 0;
    }

    /* ---- ANY: standard message if it parses as one, then type 4, then free text */
    {
        uint32_t c1 = 0, c2 = 0; int s1 = 0, s2 = 0, k = 1, ok = 1, tok1 = 0;
        if (wl[0] == 2 && w[0][0] == 'C' && w[0][1] == 'Q') {
            tok1 = 1; c1 = 2;
            if (nw > 2 && ftx__cqmod(w[1], wl[1], &c1)) k = 2;     /* "CQ DX", "CQ 123", "CQ <empty>"                  */
        } else if (wl[0] == 2 && w[0][0] == 'D' && w[0][1] == 'E') { tok1 = 1; c1 = 0; }
        else if (wl[0] == 3 && w[0][0] == 'Q' && w[0][1] == 'R' && w[0][2] == 'Z') { tok1 = 1; c1 = 1; }
        else if (ftx__call28(w[0], wl[0], &c1, &s1, rules)) ok = 0;
        if (k >= nw) ok = 0;
        const char *x = ""; int xl = 0;
        if (ok) {
            if (ftx__call28(w[k], wl[k], &c2, &s2, rules)) ok = 0;
            const char *rest = w[k] + wl[k];                       /* the rest after the second call, left-trimmed     */
            while (*rest == ' ') rest++;
            x = rest; xl = ftx__len(rest);
            for (int i = 0; i < xl; i++) if (x[i] == ' ') ok = 0;  /* more than one word left: not standard            */
            if ((s1 == 1 && s2 == 2) || (s1 == 2 && s2 == 1)) ok = 0;
        }
        if (ok) {
            uint32_t g, R = 0;
            if (xl == 0) g = FTX_MAXGRID4 + 1u;
            else if (ftx__eq(x, "RRR")) g = FTX_MAXGRID4 + 2u;
            else if (ftx__eq(x, "RR73")) g = FTX_MAXGRID4 + 3u;
            else if (ftx__eq(x, "73")) g = FTX_MAXGRID4 + 4u;
            else if (xl >= 4 && ftx__grid4(x)) g = ftx__g15_grid(x);
            else {
                if (x[0] == 'R' && (x[1] == '+' || x[1] == '-')) { R = 1; x++; }
                int v = 0, neg = 0, i = 0;                          /* leading sign + digits, as an integer parse       */
                if (x[i] == '+' || x[i] == '-') { neg = x[i] == '-'; i++; }
                while (ftx__isd(x[i])) v = v * 10 + (x[i++] - '0');
                if (neg) v = -v;
                g = (FTX_MAXGRID4 + (uint32_t)(35 + v)) & 0x7fffu;
            }
            int i3 = (s1 == 2 || s2 == 2) ? 2 : 1;
            ftx__put(a, 0, 28, c1); ftx__put(a, 28, 1, s1 ? 1u : 0u); ftx__put(a, 29, 28, c2); ftx__put(a, 57, 1, s2 ? 1u : 0u);
            ftx__put(a, 58, 1, R); ftx__put(a, 59, 15, g); ftx__put(a, 74, 3, (uint32_t)i3);
            return 0;
        }
        /* type 4: CQ + non-standard call, or one standard and one non-standard call (+ RRR / RR73 / 73) */
        if (nw >= 2 && k < nw) {
            const char *a1 = w[0], *a2 = w[k]; int l1 = wl[0], l2 = wl[k], r2 = 0, extra = nw - k - 1;
            if (extra == 1) {
                const char *e = w[k + 1]; int el = wl[k + 1];
                r2 = (el == 3 && e[0] == 'R' && e[1] == 'R' && e[2] == 'R') ? 1 : (el == 4 && e[0] == 'R' && e[1] == 'R' && e[2] == '7' && e[3] == '3') ? 2 : (el == 2 && e[0] == '7' && e[1] == '3') ? 3 : -1;
            }
            if (tok1 && c1 == 2 && k == 1 && ftx__nonstd_ok(a2, l2)) {          /* CQ PJ4/K1ABC (anything after: ignored) */
                ftx__put(a, 0, 12, 0); ftx__put64(a, 12, 58, ftx__c58(a2, l2)); ftx__put(a, 70, 1, 0); ftx__put(a, 71, 2, 0);
                ftx__put(a, 73, 1, 1); ftx__put(a, 74, 3, 4);
                return 0;
            }
            uint32_t tc; int ts;
            if (!tok1 && extra <= 1 && r2 >= 0) {
                int std1 = !ftx__call28(a1, l1, &tc, &ts, rules), std2 = !ftx__call28(a2, l2, &tc, &ts, rules);
                const char *hc = 0, *nc = 0; int hl = 0, nl = 0, h1 = 0;
                if (std1 && !std2 && ftx__nonstd_ok(a2, l2)) { hc = a1; hl = l1; nc = a2; nl = l2; h1 = 0; }
                else if (!std1 && std2 && ftx__nonstd_ok(a1, l1)) { hc = a2; hl = l2; nc = a1; nl = l1; h1 = 1; }
                if (hc) {
                    char hb[16]; for (int i = 0; i < hl; i++) hb[i] = hc[i];
                    hb[hl] = 0;
                    ftx__put(a, 0, 12, ftx_hash(hb, 12)); ftx__put64(a, 12, 58, ftx__c58(nc, nl)); ftx__put(a, 70, 1, (uint32_t)h1);
                    ftx__put(a, 71, 2, (uint32_t)r2); ftx__put(a, 73, 1, 0); ftx__put(a, 74, 3, 4);
                    return 0;
                }
            }
        }
        /* free text: up to 13 characters */
        if (n <= 13) {
            char t13[13]; int pad = 13 - n;
            for (int i = 0; i < 13; i++) t13[i] = i < pad ? ' ' : s[i - pad];
            ftx__f71_pack(t13, a); ftx__put(a, 71, 3, 0); ftx__put(a, 74, 3, 0);
            return 0;
        }
        return FTX_E_MSG;
    }
}

/* the user slots of an app that sends with FTX_RULES_STRICT (FT8.APP; apps/common/autoslot.h, autoseq.h): a CQ with a
 * modifier, "CQ <word> CALL GRID" (Table 7: CQ nnn / CQ A..ZZZZ in c28), and free text (type 0.0, up to 13 characters
 * of FTX_C42). Same bits as FTX_RULES_ANY for these messages (host test t_autoslot.c); other messages: FTX_E_MSG. */
static int ftx_pack_slot(const char *m, uint8_t *a)
{
    uint32_t c28; int n = ftx__len(m), wl = 0;
    if (m[0] == 'C' && m[1] == 'Q' && m[2] == ' ') {
        const char *w = m + 3; while (w[wl] && w[wl] != ' ') wl++;
        if (w[wl] == ' ' && ftx__cqmod(w, wl, &c28) && n < 40) {
            char t[40]; t[0] = 'C'; t[1] = 'Q'; int k = 2; for (const char *q = w + wl; *q; q++) t[k++] = *q;
            t[k] = 0;
            if (ftx_pack(t, a, FTX_RULES_STRICT) == 0) { ftx__put(a, 0, 28, c28); return 0; }
        }
    }
    if (n < 1 || n > 13) return FTX_E_MSG;
    char t13[13];
    for (int i = 0; i < 13; i++) { char c = i < 13 - n ? ' ' : m[i - (13 - n)]; if (ftx__idx(FTX_C42, c) < 0) return FTX_E_CHAR; t13[i] = c; }
    for (int i = 0; i < 10; i++) a[i] = 0;
    ftx__f71_pack(t13, a); ftx__put(a, 71, 3, 0); ftx__put(a, 74, 3, 0);
    return 0;
}
#endif
