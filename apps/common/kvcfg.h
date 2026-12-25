/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * kvcfg.h - the settings files of SAT, FOX, SCOUT and MORSE: "key=value" lines of whole numbers. No algorithm source.
 *
 * One table per file, { key, default, min, max }, which tools/cfgschema.py mirrors (tests/cfgschema/test_schema.py
 * reads the table and fails on a difference). Header-only, no libc.
 *   kv_load(text, TABLE, n, values)    every key's default, then each line "key=value" sets it: leading spaces / tabs
 *       skipped, '#' lines and unknown keys ignored, lines end at LF, CR LF or a lone CR, a value outside min..max or
 *       not a number keeps the default, a later line of the same key wins.
 *   kv_text(out, max, header, TABLE, n, values)   the file again (a '#' header line, every key in table order, CR LF);
 *       bytes, or -1 when it does not fit.
 *   kv_get(TABLE, n, values, "key")     a value by name (the table's default when the key is not in the table). */
#ifndef APP_KVCFG_H
#define APP_KVCFG_H
#include <stdint.h>

struct kv_key { const char *key; int32_t def, min, max; };

static int kv__num(const char *p, const char *e, int32_t *out)
{
    int neg = 0, nd = 0; int32_t v = 0;
    if (p < e && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
    while (p < e && *p >= '0' && *p <= '9' && nd < 9) { v = v * 10 + (*p - '0'); p++; nd++; }
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    if (!nd || p != e) return -1;
    *out = neg ? -v : v;
    return 0;
}
static void kv_load(const char *b, const struct kv_key *k, int n, int32_t *v)
{
    for (int i = 0; i < n; i++) v[i] = k[i].def;
    for (const char *l = b; *l; ) {
        const char *e = l;
        while (*e && *e != '\n' && *e != '\r') e++;
        const char *p = l;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        for (int i = 0; p < e && *p != '#' && i < n; i++) {
            const char *q = k[i].key, *s = p;
            while (*q && s < e && *s == *q) { s++; q++; }
            int32_t x;
            if (!*q && s < e && *s == '=' && kv__num(s + 1, e, &x) == 0 && x >= k[i].min && x <= k[i].max) v[i] = x;
        }
        l = *e ? e + 1 : e;
    }
}
static int kv_text(char *o, int max, const char *header, const struct kv_key *k, int n, const int32_t *v)
{
    int m = 0;
#define KV__PUT(c) do { if (m >= max - 1) return -1; o[m++] = (c); } while (0)
    if (header) { KV__PUT('#'); KV__PUT(' '); for (const char *h = header; *h; h++) KV__PUT(*h); KV__PUT('\r'); KV__PUT('\n'); }
    for (int i = 0; i < n; i++) {
        for (const char *q = k[i].key; *q; q++) KV__PUT(*q);
        KV__PUT('=');
        int32_t x = v[i]; char t[12]; int d = 0;
        if (x < 0) { KV__PUT('-'); x = -x; }
        do { t[d++] = (char)('0' + x % 10); x /= 10; } while (x);
        while (d) KV__PUT(t[--d]);
        KV__PUT('\r'); KV__PUT('\n');
    }
#undef KV__PUT
    o[m] = 0;
    return m;
}
static int32_t kv_get(const struct kv_key *k, int n, const int32_t *v, const char *key)
{
    for (int i = 0; i < n; i++) { const char *a = k[i].key, *b = key; while (*a && *a == *b) { a++; b++; } if (!*a && !*b) return v[i]; }
    return 0;
}
#endif /* APP_KVCFG_H */
