/* json_min.h - read numbers out of a JSON text without building a tree: find a member of an object by name, an
 * element of an array by index, and read a number as a fixed-point whole number. Enough for a fixed answer such as
 * a weather service's (WX.APP); no strings are returned, no allocation, no recursion. Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Source: RFC 8259 (JSON: values, objects, arrays, strings with escapes, numbers, whitespace).
 *   jm_skip(s, n, i)            index after the value starting at s[i] (whitespace before it skipped), or -1
 *   jm_member(s, n, i, "key")   s[i] starts an object: the index of the value of its member "key", or -1
 *   jm_elem(s, n, i, k)         s[i] starts an array: the index of element k (0 = the first), or -1
 *   jm_count(s, n, i)           s[i] starts an array: how many elements, or -1
 *   jm_num(s, n, i, scale, &v)  the number at s[i] times scale (1, 10, 100, 1000), rounded half away from zero:
 *                               0, or -1 (not a number: null, a string, too long)
 *   jm_path(s, n, "a.b")        the value at member a, then its member b (any depth, '.' between names), from the
 *                               top-level object; -1 when missing
 * A key is compared byte for byte with the JSON string as written (no escapes are decoded in keys). */
#ifndef JSON_MIN_H
#define JSON_MIN_H
#include <stdint.h>
#if defined(__arm__)
#define JM_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define JM_FN static __attribute__((unused))
#endif
#define JM_DEPTH 32

JM_FN int jm__ws(const char *s, int n, int i)
{
    while (i >= 0 && i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
    return i;
}
/* s[i] == '"': the index after the closing quote, or -1 */
JM_FN int jm__str(const char *s, int n, int i)
{
    for (i++; i < n; i++) {
        if (s[i] == '\\') { i++; continue; }
        if (s[i] == '"') return i + 1;
        if ((unsigned char)s[i] < 0x20) return -1;
    }
    return -1;
}
JM_FN int jm_skip(const char *s, int n, int i)
{
    char st[JM_DEPTH]; int d = 0;
    i = jm__ws(s, n, i);
    if (i < 0 || i >= n) return -1;
    for (;;) {
        i = jm__ws(s, n, i);
        if (i >= n) return -1;
        char c = s[i];
        if (c == '"') { i = jm__str(s, n, i); if (i < 0) return -1; }
        else if (c == '{' || c == '[') { if (d >= JM_DEPTH) return -1; st[d++] = c == '{' ? '}' : ']'; i++; continue; }
        else if (c == '}' || c == ']') { if (!d || st[d - 1] != c) return -1; d--; i++; }
        else if (c == ',' || c == ':') { if (!d) return -1; i++; continue; }
        else {                                            /* number, true, false, null: up to a delimiter            */
            int k = i;
            while (k < n && s[k] != ',' && s[k] != '}' && s[k] != ']' && s[k] != ' ' && s[k] != '\t' && s[k] != '\r' && s[k] != '\n' && s[k] != ':') {
                char z = s[k];
                if (!((z >= '0' && z <= '9') || (z >= 'a' && z <= 'z') || z == '-' || z == '+' || z == '.' || z == 'E')) return -1;
                k++;
            }
            if (k == i) return -1;
            i = k;
        }
        if (!d) return i;                                 /* a whole value at the top: done                         */
    }
}
/* the value of member key: name ends at '.' or 0 (jm_path) */
JM_FN int jm__member(const char *s, int n, int i, const char *key, int klen)
{
    i = jm__ws(s, n, i);
    if (i < 0 || i >= n || s[i] != '{') return -1;
    i = jm__ws(s, n, i + 1);
    if (i < n && s[i] == '}') return -1;
    while (i < n) {
        if (s[i] != '"') return -1;
        int e = jm__str(s, n, i); if (e < 0) return -1;
        int hit = e - 2 - i == klen;
        for (int k = 0; hit && k < klen; k++) if (s[i + 1 + k] != key[k]) hit = 0;
        i = jm__ws(s, n, e);
        if (i >= n || s[i] != ':') return -1;
        i = jm__ws(s, n, i + 1);
        if (hit) return i < n ? i : -1;
        i = jm_skip(s, n, i); if (i < 0) return -1;
        i = jm__ws(s, n, i);
        if (i < n && s[i] == ',') { i = jm__ws(s, n, i + 1); continue; }
        return -1;                                        /* '}' (not found) or garbage                             */
    }
    return -1;
}
JM_FN int jm_member(const char *s, int n, int i, const char *key)
{
    int k = 0; while (key[k]) k++;
    return jm__member(s, n, i, key, k);
}
JM_FN int jm_elem(const char *s, int n, int i, int k)
{
    i = jm__ws(s, n, i);
    if (i < 0 || i >= n || s[i] != '[' || k < 0) return -1;
    i = jm__ws(s, n, i + 1);
    if (i < n && s[i] == ']') return -1;
    for (int e = 0; i < n; e++) {
        if (e == k) return i;
        i = jm_skip(s, n, i); if (i < 0) return -1;
        i = jm__ws(s, n, i);
        if (i < n && s[i] == ',') { i = jm__ws(s, n, i + 1); continue; }
        return -1;
    }
    return -1;
}
JM_FN int jm_count(const char *s, int n, int i)
{
    i = jm__ws(s, n, i);
    if (i < 0 || i >= n || s[i] != '[') return -1;
    i = jm__ws(s, n, i + 1);
    if (i < n && s[i] == ']') return 0;
    for (int e = 1; i < n; e++) {
        i = jm_skip(s, n, i); if (i < 0) return -1;
        i = jm__ws(s, n, i);
        if (i < n && s[i] == ',') { i = jm__ws(s, n, i + 1); continue; }
        return i < n && s[i] == ']' ? e : -1;
    }
    return -1;
}
JM_FN int jm_num(const char *s, int n, int i, int32_t scale, int32_t *v)
{
    i = jm__ws(s, n, i);
    if (i < 0 || i >= n) return -1;
    int neg = 0;
    if (s[i] == '-') { neg = 1; i++; }
    if (i >= n || s[i] < '0' || s[i] > '9') return -1;
    int64_t whole = 0; int nd = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') { whole = whole * 10 + (s[i++] - '0'); if (++nd > 10) return -1; }        /* 10 digits: Unix times */
    int64_t frac = 0, fs = 1; int rd = 0;               /* digits of the fraction that scale keeps; then 1 more  */
    if (i < n && s[i] == '.') {
        i++;
        if (i >= n || s[i] < '0' || s[i] > '9') return -1;
        int seen = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') {
            if (fs < scale) { frac = frac * 10 + (s[i] - '0'); fs *= 10; }
            else if (!seen) { rd = s[i] >= '5'; seen = 1; }
            i++;
        }
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) return -1;  /* exponents: not in the answers this reads              */
    while (fs < scale) { frac *= 10; fs *= 10; }
    int64_t x = whole * scale + frac + rd;
    if (x > 2147483647) return -1;
    *v = (int32_t)(neg ? -x : x);
    return 0;
}
JM_FN int jm_path(const char *s, int n, const char *path)
{
    int i = jm__ws(s, n, 0);
    while (*path) {
        int k = 0; while (path[k] && path[k] != '.') k++;
        i = jm__member(s, n, i, path, k);
        if (i < 0) return -1;
        path += k; if (*path == '.') path++;
    }
    return i;
}
#endif /* JSON_MIN_H */
