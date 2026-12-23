/* wspr_msg.h - WSPR message source coding: the 50-bit block (28-bit call N + 22-bit grid / power M), message types
 * 1 (CALL GRID4 DBM), 2 (PFX/CALL or CALL/SFX DBM) and 3 (<CALL> GRID6 DBM, 15-bit call hash), text in / text out,
 * and a small table of heard calls for the hashes. Header-only, freestanding (no libc, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources:
 *   - G4JNT, "Non-normative specification of WSPR protocol" (2009): call packing (37 / 36 / 10 / 27 / 27 / 27 mixed
 *     radix, third character a digit), locator packing ((179 - 10 L1 - L3) * 180 + 10 L2 + L4), M = M1 * 128 + dBm + 64,
 *     power values ending in 0, 3, 7; the compound-call (type 2) and hashed-call (type 3) extensions.
 *   - K1JT, WSPR 2.0 / WSJT-X user guide: message types, "<...>" for an unknown hash, 6-character locators.
 *   - B. Jenkins, "lookup3.c" (2006, public domain), hashlittle(): the 15-bit call hash (seed 146).
 *   - The field layout of types 2 / 3 checked against the golden TX vectors (tests/golden/wspr/tx, data only).
 * Written from those descriptions; no other implementation consulted. */
#ifndef WSPR_MSG_H
#define WSPR_MSG_H
#include <stdint.h>

/* error codes (the golden TX vectors' numbering) */
#define WSPR_E_ARG  -1
#define WSPR_E_CHAR -2
#define WSPR_E_LEN  -3
#define WSPR_E_CALL -4
#define WSPR_E_GRID -5
#define WSPR_E_MSG  -6

/* ---------------------------------------------------------------- small text helpers */
static inline int wspr__dig(char c) { return c >= '0' && c <= '9'; }
static inline int wspr__let(char c) { return c >= 'A' && c <= 'Z'; }
static inline int wspr__slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static inline char *wspr__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static inline char *wspr__pi(char *p, int v, int w)          /* integer, right-aligned in w characters            */
{
    char t[12]; int n = 0, neg = v < 0; unsigned u = (unsigned)(neg ? -v : v);
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    if (neg) t[n++] = '-';
    while (w-- > n) *p++ = ' ';
    while (n) *p++ = t[--n];
    *p = 0; return p;
}

/* ---------------------------------------------------------------- the 15-bit call hash (Jenkins lookup3) */
static inline uint32_t wspr__rot(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
static uint32_t wspr_hash(const char *s, int len)
{
    uint32_t a, b, c; const uint8_t *k = (const uint8_t *)s;
    a = b = c = 0xdeadbeefu + (uint32_t)len + 146u;
    while (len > 12) {
        a += k[0] | (uint32_t)k[1] << 8 | (uint32_t)k[2] << 16 | (uint32_t)k[3] << 24;
        b += k[4] | (uint32_t)k[5] << 8 | (uint32_t)k[6] << 16 | (uint32_t)k[7] << 24;
        c += k[8] | (uint32_t)k[9] << 8 | (uint32_t)k[10] << 16 | (uint32_t)k[11] << 24;
        a -= c; a ^= wspr__rot(c, 4);  c += b;   b -= a; b ^= wspr__rot(a, 6);  a += c;
        c -= b; c ^= wspr__rot(b, 8);  b += a;   a -= c; a ^= wspr__rot(c, 16); c += b;
        b -= a; b ^= wspr__rot(a, 19); a += c;   c -= b; c ^= wspr__rot(b, 4);  b += a;
        len -= 12; k += 12;
    }
    if (len == 0) return c & 0x7fffu;
    uint32_t w[3] = { 0, 0, 0 };
    for (int i = 0; i < len; i++) w[i >> 2] |= (uint32_t)k[i] << (8 * (i & 3));
    a += w[0]; b += w[1]; c += w[2];
    c ^= b; c -= wspr__rot(b, 14);  a ^= c; a -= wspr__rot(c, 11);  b ^= a; b -= wspr__rot(a, 25);
    c ^= b; c -= wspr__rot(b, 16);  a ^= c; a -= wspr__rot(c, 4);   b ^= a; b -= wspr__rot(a, 14);
    c ^= b; c -= wspr__rot(b, 24);
    return c & 0x7fffu;
}

/* ---------------------------------------------------------------- N: the 28-bit call field */
static inline int wspr__v37(char c) { return wspr__dig(c) ? c - '0' : wspr__let(c) ? c - 'A' + 10 : c == ' ' ? 36 : -1; }
/* a standard call (1-6 characters, a digit in the third place after aligning) -> N; -1 if it does not fit */
static int32_t wspr_pack_call(const char *call)
{
    char c[6]; int n = wspr__slen(call);
    if (n < 2 || n > 6) return -1;
    int pad = (n >= 3 && wspr__dig(call[2])) ? 0 : wspr__dig(call[1]) ? 1 : -1;
    if (pad < 0 || n + pad > 6) return -1;
    for (int i = 0; i < 6; i++) { int j = i - pad; c[i] = (j >= 0 && j < n) ? call[j] : ' '; }
    if (!(wspr__dig(c[0]) || wspr__let(c[0]) || c[0] == ' ')) return -1;
    if (!(wspr__dig(c[1]) || wspr__let(c[1])) || !wspr__dig(c[2])) return -1;
    for (int i = 3; i < 6; i++) if (!(wspr__let(c[i]) || c[i] == ' ')) return -1;
    for (int i = 3; i < 6; i++) if (c[i] == ' ') for (int k = i + 1; k < 6; k++) if (c[k] != ' ') return -1;   /* no inner gaps */
    int32_t N = wspr__v37(c[0]);
    N = N * 36 + wspr__v37(c[1]);
    N = N * 10 + (c[2] - '0');
    for (int i = 3; i < 6; i++) N = N * 27 + (c[i] == ' ' ? 26 : c[i] - 'A');
    return N;
}
static const char WSPR_C37[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
/* N -> 6 characters (with spaces), 0 if N is out of range */
static int wspr_unpack_call6(uint32_t N, char c[7])
{
    if (N >= 262177560u) return 0;                                  /* 37 * 36 * 10 * 27^3                     */
    for (int i = 5; i >= 3; i--) { uint32_t v = N % 27u; N /= 27u; c[i] = v == 26 ? ' ' : (char)('A' + v); }
    c[2] = (char)('0' + N % 10u); N /= 10u;
    c[1] = WSPR_C37[N % 36u]; N /= 36u;
    c[0] = WSPR_C37[N];
    c[6] = 0;
    return 1;
}
static void wspr__trim(char *d, const char *s)                      /* copy without spaces                        */
{
    while (*s) { if (*s != ' ') *d++ = *s; s++; }
    *d = 0;
}

/* ---------------------------------------------------------------- M: grid / power */
static int wspr_grid4_ok(const char *g) { return g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && wspr__dig(g[2]) && wspr__dig(g[3]); }
static int wspr_grid6_ok(const char *g) { return wspr_grid4_ok(g) && g[4] >= 'A' && g[4] <= 'X' && g[5] >= 'A' && g[5] <= 'X' && !g[6]; }
static int32_t wspr_pack_grid4(const char *g)
{
    return (179 - 10 * (g[0] - 'A') - (g[2] - '0')) * 180 + 10 * (g[1] - 'A') + (g[3] - '0');
}
/* a power in dBm -> the nearest valid value (0..60, ending in 0, 3 or 7) */
static int wspr_norm_dbm(int p)
{
    if (p < 0) p = 0;
    if (p > 60) p = 60;
    static const uint8_t near[10] = { 0, 0, 3, 3, 3, 7, 7, 7, 10, 10 };   /* last digit -> 0 / 3 / 7 / next 10    */
    return p - p % 10 + near[p % 10];
}

/* ---------------------------------------------------------------- the 50-bit block */
static void wspr_put50(uint32_t N, uint32_t M, uint8_t d[7])
{
    d[0] = (uint8_t)(N >> 20); d[1] = (uint8_t)(N >> 12); d[2] = (uint8_t)(N >> 4);
    d[3] = (uint8_t)((N & 15u) << 4 | (M >> 18 & 15u)); d[4] = (uint8_t)(M >> 10); d[5] = (uint8_t)(M >> 2);
    d[6] = (uint8_t)((M & 3u) << 6);
}
static void wspr_get50(const uint8_t d[7], uint32_t *N, uint32_t *M)
{
    *N = (uint32_t)d[0] << 20 | (uint32_t)d[1] << 12 | (uint32_t)d[2] << 4 | d[3] >> 4;
    *M = (uint32_t)(d[3] & 15u) << 18 | (uint32_t)d[4] << 10 | (uint32_t)d[5] << 2 | d[6] >> 6;
}

/* ---------------------------------------------------------------- text -> 50 bits
 * "CALL GRID4 DBM" (type 1), "PFX/CALL DBM" or "CALL/SFX DBM" (type 2), "<CALL> GRID6 DBM" (type 3). Lower case is
 * taken as upper case; the power goes in as given (0..63). Returns the type (1..3) and data[7], or WSPR_E_*. */
static int wspr__tok(const char *s, char t[3][16])
{
    int n = 0;
    for (;;) {
        while (*s == ' ') s++;
        if (!*s) return n;
        if (n == 3) return 4;
        int i = 0;
        while (*s && *s != ' ') { if (i < 15) t[n][i++] = *s; else return -1; s++; }
        t[n++][i] = 0;
    }
}
static int wspr__num(const char *s, int *v)
{
    int x = 0, n = 0;
    while (wspr__dig(s[n])) { x = x * 10 + (s[n] - '0'); n++; if (n > 3) return 0; }
    if (!n || s[n]) return 0;
    *v = x; return 1;
}
static int wspr_pack_text(const char *in, uint8_t data[7])
{
    char u[40]; int n = 0;
    if (!in || !in[0]) return WSPR_E_ARG;
    for (; in[n]; n++) {
        if (n >= 39) return WSPR_E_LEN;
        char c = in[n];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!(wspr__dig(c) || wspr__let(c) || c == ' ' || c == '/' || c == '<' || c == '>')) return WSPR_E_CHAR;
        u[n] = c;
    }
    u[n] = 0;
    char t[3][16]; int nt = wspr__tok(u, t), p;
    if (nt < 0) return WSPR_E_LEN;
    if (nt == 3 && t[0][0] == '<') {                                         /* type 3: <CALL> GRID6 DBM        */
        int l = wspr__slen(t[0]);
        if (l < 4 || t[0][l - 1] != '>') return WSPR_E_CALL;
        if (!wspr_grid6_ok(t[1])) return WSPR_E_GRID;
        if (!wspr__num(t[2], &p) || p > 63) return WSPR_E_MSG;
        char g[7]; for (int i = 0; i < 5; i++) g[i] = t[1][i + 1];
        g[5] = t[1][0]; g[6] = 0;                                            /* first character to the end      */
        int32_t N = wspr_pack_call(g);
        if (N < 0) return WSPR_E_GRID;
        uint32_t h = wspr_hash(t[0] + 1, l - 2);
        wspr_put50((uint32_t)N, h * 128u + (uint32_t)(64 - (p + 1)), data);
        return 3;
    }
    if (nt == 3) {                                                           /* type 1: CALL GRID4 DBM          */
        if (wspr__slen(t[1]) != 4 || !wspr_grid4_ok(t[1])) return WSPR_E_GRID;
        if (!wspr__num(t[2], &p) || p > 63) return WSPR_E_MSG;
        if (wspr__slen(t[0]) > 6) return WSPR_E_MSG;
        int32_t N = wspr_pack_call(t[0]);
        if (N < 0) return WSPR_E_CALL;
        wspr_put50((uint32_t)N, (uint32_t)wspr_pack_grid4(t[1]) * 128u + (uint32_t)(p + 64), data);
        return 1;
    }
    if (nt == 2) {                                                           /* type 2: PFX/CALL or CALL/SFX DBM */
        const char *c = t[0]; int sl = -1, l = wspr__slen(c);
        for (int i = 0; i < l; i++) if (c[i] == '/') { if (sl >= 0) return WSPR_E_CALL; sl = i; }
        if (sl < 0) return WSPR_E_MSG;
        if (!wspr__num(t[1], &p) || p > 63) return WSPR_E_MSG;
        char base[16]; uint32_t m;
        int pl = sl, sfl = l - sl - 1;
        if (pl >= 1 && pl <= 3 && sfl >= 3) {                                /* prefix: 3 characters, base 37   */
            char f[3] = { ' ', ' ', ' ' };
            for (int i = 0; i < pl; i++) f[3 - pl + i] = c[i];
            for (int i = 0; i < 3; i++) if (wspr__v37(f[i]) < 0) return WSPR_E_CALL;
            m = (uint32_t)(wspr__v37(f[0]) * 1369 + wspr__v37(f[1]) * 37 + wspr__v37(f[2]));
            for (int i = 0; i <= sfl; i++) base[i] = c[sl + 1 + i];
        } else if (sfl >= 1 && sfl <= 2 && pl >= 3) {                        /* suffix: one character / 2 digits */
            if (sfl == 1) { int v = wspr__v37(c[sl + 1]); if (v < 0 || v > 35) return WSPR_E_CALL; m = 60000u + (uint32_t)v; }
            else { if (!wspr__dig(c[sl + 1]) || !wspr__dig(c[sl + 2])) return WSPR_E_CALL;
                   m = 60036u + (uint32_t)((c[sl + 1] - '0') * 10 + (c[sl + 2] - '0')); }   /* unverified layout */
            for (int i = 0; i < pl; i++) base[i] = c[i];
            base[pl] = 0;
        } else return WSPR_E_CALL;
        int32_t N = wspr_pack_call(base);
        if (N < 0) return WSPR_E_CALL;
        uint32_t nadd = 0;
        if (m >= 32768u) { m -= 32768u; nadd = 1; }
        wspr_put50((uint32_t)N, m * 128u + (uint32_t)(p + 1) + nadd + 64u, data);
        return 2;
    }
    return WSPR_E_MSG;
}

/* ---------------------------------------------------------------- heard calls (for type 3) */
#define WSPR_NHASH 64
struct wspr_calls { uint16_t h[WSPR_NHASH]; char c[WSPR_NHASH][12]; uint8_t n, w; };
static void wspr_calls_add(struct wspr_calls *T, const char *call)
{
    int l = wspr__slen(call); if (l < 3 || l > 11) return;
    uint16_t h = (uint16_t)wspr_hash(call, l);
    for (int i = 0; i < T->n; i++) if (T->h[i] == h) { wspr__ps(T->c[i], call); return; }
    int i = T->n < WSPR_NHASH ? T->n++ : T->w++ % WSPR_NHASH;
    T->h[i] = h; wspr__ps(T->c[i], call);
}
static const char *wspr_calls_find(const struct wspr_calls *T, unsigned h)
{
    for (int i = 0; i < T->n; i++) if (T->h[i] == h) return T->c[i];
    return 0;
}

/* ---------------------------------------------------------------- 50 bits -> text
 * Fills msg ("CALL GRID DBM" with the power in 2 places, "PFX/CALL DBM", "<CALL> GRID6 DBM" or "<...> GRID6 DBM"),
 * call, grid, dbm, hash (type 3) and returns the type, or 0 when the block is not a plausible message. A decoded
 * type 1 / 2 call goes into the table T (may be 0). */
struct wspr_msg { char msg[32]; char call[16]; char grid[8]; int dbm; int type; unsigned hash; };
static int wspr__pwr_ok(int p) { int d = p % 10; return p >= 0 && p <= 60 && (d == 0 || d == 3 || d == 7); }
static int wspr_unpack(const uint8_t data[7], struct wspr_calls *T, struct wspr_msg *o)
{
    uint32_t N, M; char c6[7], *q;
    wspr_get50(data, &N, &M);
    int ntype = (int)(M & 127u) - 64; uint32_t ng = M >> 7;
    o->msg[0] = o->call[0] = o->grid[0] = 0; o->hash = 0; o->type = 0;
    if (!wspr_unpack_call6(N, c6)) return 0;
    if (ntype >= 0 && ntype <= 62 && wspr__pwr_ok(ntype)) {                  /* type 1                           */
        if (ng >= 32400u) return 0;
        uint32_t a = 179u - ng / 180u, b = ng % 180u;
        if (a / 10u > 17u || b / 10u > 17u) return 0;
        o->grid[0] = (char)('A' + a / 10u); o->grid[1] = (char)('A' + b / 10u); o->grid[2] = (char)('0' + a % 10u); o->grid[3] = (char)('0' + b % 10u); o->grid[4] = 0;
        wspr__trim(o->call, c6);
        if (wspr_pack_call(o->call) < 0) return 0;
        o->dbm = ntype; o->type = 1;
        q = wspr__ps(o->msg, o->call); *q++ = ' '; q = wspr__ps(q, o->grid); *q++ = ' '; wspr__pi(q, ntype, 2);
    } else if (ntype > 0 && ntype <= 62) {                                   /* type 2                           */
        int nu = ntype % 10, k = nu > 7 ? nu - 7 : nu > 3 ? nu - 3 : nu;
        if (k < 1 || k > 2) return 0;
        int p = ntype - k; if (!wspr__pwr_ok(p)) return 0;
        uint32_t m = ng + 32768u * (uint32_t)(k - 1);
        char base[8]; wspr__trim(base, c6);
        if (wspr_pack_call(base) < 0) return 0;
        if (m < 60000u) {
            if (m >= 37u * 37u * 37u) return 0;
            char f[4] = { WSPR_C37[m / 1369u], WSPR_C37[m / 37u % 37u], WSPR_C37[m % 37u], 0 };
            char ft[4]; wspr__trim(ft, f); if (!ft[0]) return 0;
            q = wspr__ps(o->call, ft); *q++ = '/'; wspr__ps(q, base);
        } else {
            uint32_t v = m - 60000u;
            q = wspr__ps(o->call, base); *q++ = '/';
            if (v < 36u) { *q++ = WSPR_C37[v]; *q = 0; }
            else if (v < 136u) { *q++ = (char)('0' + (v - 36u) / 10u); *q++ = (char)('0' + (v - 36u) % 10u); *q = 0; }
            else return 0;
        }
        o->dbm = p; o->type = 2;
        q = wspr__ps(o->msg, o->call); *q++ = ' '; wspr__pi(q, p, 2);
    } else if (ntype < 0) {                                                  /* type 3                           */
        int p = -(ntype + 1); if (!wspr__pwr_ok(p)) return 0;
        o->grid[0] = c6[5]; for (int i = 0; i < 5; i++) o->grid[i + 1] = c6[i];
        o->grid[6] = 0;
        if (!wspr_grid6_ok(o->grid)) return 0;
        o->hash = ng; o->dbm = p; o->type = 3;
        const char *cs = T ? wspr_calls_find(T, ng) : 0;
        q = o->msg; *q++ = '<'; q = wspr__ps(q, cs ? cs : "..."); *q++ = '>'; *q++ = ' '; q = wspr__ps(q, o->grid); *q++ = ' '; wspr__pi(q, p, 2);
        if (cs) wspr__ps(o->call, cs);
    } else return 0;
    if (o->type != 3 && T) wspr_calls_add(T, o->call);
    return o->type;
}
#endif
