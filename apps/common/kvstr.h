/* kvstr.h - a table-driven key=value settings file: one table per app (key, kind, default, min, max, choices), read
 * into one value buffer per key, and written back whole. Header-only, freestanding (no libc). Used by CONTEST.APP
 * (CONTEST.CFG) and DXCLUS.APP (DXCLUS.CFG); tools/cfgschema.py describes the same keys for the setup wizard and
 * tests/cfgschema/test_schema.py compares the two (kvs_drift there parses the tables).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. The file form is B-ICAT's (BICAT.CFG and the app files): text lines key=value, '#' comments, CR LF or LF;
 * the first line of a key counts. A value that does not fit its key keeps the default:
 *   'i' a whole number min..max;  'c' one of the blank-separated choices;  't' text of at most max characters (a longer
 *   value is cut), blank allowed. Hooks: KVS_OPEN KVS_READ KVS_WRITE KVS_CLOSE (host tests override). */
#ifndef KVSTR_H
#define KVSTR_H
#include <stdint.h>

#if defined(__arm__)
#define KVS_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define KVS_FN static __attribute__((unused))
#endif
#ifndef KVS_OPEN
#define KVS_OPEN(n, m)      icap_open(n, m)
#define KVS_READ(f, b, n)   icap_read(f, b, n)
#define KVS_WRITE(f, b, n)  icap_write(f, b, n)
#define KVS_CLOSE(f)        icap_close(f)
#endif
#define KVS_VMAX 48                                     /* a value buffer: max + 1 <= KVS_VMAX                         */

struct kvs_ck { const char *key; char kind; const char *def; int min, max; const char *choices; };

static __attribute__((unused)) int kvs__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static __attribute__((unused)) void kvs__cpy(char *d, const char *s, int n) { int i = 0; while (s[i] && i < n) { d[i] = s[i]; i++; } d[i] = 0; }
/* 1 when v (n bytes) is one of the blank-separated words of list */
KVS_FN int kvs_choice(const char *list, const char *v, int n)
{
    for (const char *w = list; *w; ) {
        int k = 0; while (w[k] && w[k] != ' ') k++;
        if (k == n) { int i = 0; while (i < n && w[i] == v[i]) i++; if (i == n) return 1; }
        w += k; while (*w == ' ') w++;
    }
    return 0;
}
/* the value of key k in text b (the first line counts): its start and length, or -1 */
KVS_FN int kvs_find(const char *b, const char *k, const char **v)
{
    for (const char *l = b; l && *l; ) {
        int i = 0; while (k[i] && l[i] == k[i]) i++;
        if (!k[i] && l[i] == '=') {
            const char *s = l + i + 1; int n = 0;
            while (s[n] && s[n] != '\r' && s[n] != '\n') n++;
            while (n && s[n - 1] == ' ') n--;
            *v = s; return n;
        }
        while (*l && *l != '\n') l++;
        if (*l) l++;
    }
    return -1;
}
/* one key from text b into out (KVS_VMAX bytes): the value, or the default when it is missing or does not fit */
KVS_FN void kvs_get(const struct kvs_ck *c, const char *b, char *out)
{
    const char *v = 0; int n = b ? kvs_find(b, c->key, &v) : -1, ok = n >= 0;
    if (ok && c->kind == 'i') {
        int neg = n && v[0] == '-', x = 0, d = 0;
        for (int i = neg; i < n; i++) { if (v[i] < '0' || v[i] > '9' || ++d > 6) { ok = 0; break; } x = x * 10 + (v[i] - '0'); }
        if (neg) x = -x;
        ok = ok && d && x >= c->min && x <= c->max;
    } else if (ok && c->kind == 'c') ok = kvs_choice(c->choices, v, n);
    else if (ok && n > c->max) n = c->max;                              /* text: cut                                  */
    if (ok) kvs__cpy(out, v, n); else kvs__cpy(out, c->def, KVS_VMAX - 1);
}
/* the whole file into vals[i] (KVS_VMAX each); 1 when the file was there */
KVS_FN int kvs_load(const char *name, const struct kvs_ck *t, int nk, char (*vals)[KVS_VMAX], char *buf, int max)
{
    int fd = KVS_OPEN(name, 0), n = 0, r;
    if (fd >= 0) { while (n < max - 1 && (r = KVS_READ(fd, buf + n, (uint32_t)(max - 1 - n))) > 0) n += r; KVS_CLOSE(fd); }
    buf[n] = 0;
    for (int i = 0; i < nk; i++) kvs_get(&t[i], fd >= 0 ? buf : 0, vals[i]);
    return fd >= 0;
}
/* every key as key=value (CR LF) after a comment line; 0 or the file service's error (-3: too long for buf) */
KVS_FN int kvs_save(const char *name, const char *comment, const struct kvs_ck *t, int nk, char (*vals)[KVS_VMAX], char *buf, int max)
{
    char *p = buf, *e = buf + max;
    for (const char *c = comment; *c && p < e; ) *p++ = *c++;
    for (int i = 0; i < nk; i++) {
        if (p + kvs__len(t[i].key) + kvs__len(vals[i]) + 4 > e) return -3;
        for (const char *c = t[i].key; *c; ) *p++ = *c++;
        *p++ = '=';
        for (const char *c = vals[i]; *c; ) *p++ = *c++;
        *p++ = '\r'; *p++ = '\n';
    }
    int fd = KVS_OPEN(name, 1); if (fd < 0) return fd;
    int w = KVS_WRITE(fd, buf, (uint32_t)(p - buf)); KVS_CLOSE(fd);
    return w == (int)(p - buf) ? 0 : w < 0 ? w : -3;
}
#endif
