/* httpbody.h - the body of an HTTP/1.1 response read whole into one buffer (the client sent "Connection: close"):
 * where the header ends, a header field's value, and the body itself, with chunked transfer coding removed in place.
 * The companion of httpmsg.h (request and status line). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: RFC 9112 section 6 (message body length: Transfer-Encoding chunked, Content-Length, read to
 * close), section 7.1 (chunked transfer coding: hex chunk-size, chunk extensions, last chunk, trailer section),
 * RFC 9110 section 5 (field names are case-insensitive, optional whitespace around a field value).
 *   hb_head_end(b, n)                    index after the CRLF CRLF that ends the header, or -1 (not complete yet)
 *   hb_field(b, hend, "name", val, max)  1 = found (value copied, cut to max - 1), 0 = missing
 *   hb_body(b, n, closed, &off)          body length (at b + off; chunked coding removed in place, only once the
 *                                        whole body is there: a short answer is left as it was), or
 *                                        HB_E_SHORT (not all there yet / cut off), HB_E_BAD (malformed)
 * closed: 1 = the server closed the connection (all bytes are in), so a body without a length ends at n. */
#ifndef HTTPBODY_H
#define HTTPBODY_H
#include <stdint.h>
#if defined(__arm__)
#define HB_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define HB_FN static __attribute__((unused))
#endif
#define HB_E_SHORT (-1)
#define HB_E_BAD   (-2)

HB_FN int hb_head_end(const char *b, int n)
{
    for (int i = 0; i + 3 < n; i++) if (b[i] == '\r' && b[i + 1] == '\n' && b[i + 2] == '\r' && b[i + 3] == '\n') return i + 4;
    return -1;
}
HB_FN int hb__lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
HB_FN int hb_field(const char *b, int hend, const char *name, char *val, int max)
{
    int i = 0;
    while (i < hend && b[i] != '\n') i++;                    /* skip the status line                                 */
    for (i++; i < hend; ) {
        int e = i; while (e < hend && b[e] != '\n') e++;
        int k = 0;
        while (name[k] && i + k < e && hb__lc(b[i + k]) == hb__lc(name[k])) k++;
        if (!name[k] && i + k < e && b[i + k] == ':') {
            int a = i + k + 1, z = e;
            if (z > a && b[z - 1] == '\r') z--;
            while (a < z && (b[a] == ' ' || b[a] == '\t')) a++;
            while (z > a && (b[z - 1] == ' ' || b[z - 1] == '\t')) z--;
            int m = 0; while (a < z && m < max - 1) val[m++] = b[a++];
            val[m] = 0;
            return 1;
        }
        i = e + 1;
    }
    return 0;
}
/* 1 when the comma-separated list v names token t (any case) */
HB_FN int hb__has(const char *v, const char *t)
{
    for (const char *p = v; *p; ) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        int k = 0; while (t[k] && hb__lc(p[k]) == t[k]) k++;
        if (!t[k] && (p[k] == 0 || p[k] == ',' || p[k] == ' ' || p[k] == ';' || p[k] == '\t')) return 1;
        while (*p && *p != ',') p++;
    }
    return 0;
}
HB_FN int hb__hex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
/* the chunked body from b[h]: its length (write: also moved together in place), or HB_E_SHORT / HB_E_BAD */
HB_FN int hb__chunks(char *b, int n, int h, int write)
{
    int r = h, w = h;                                       /* read / write positions: the body shrinks in place    */
    for (;;) {
        int sz = 0, nd = 0, d;
        while (r < n && (d = hb__hex(b[r])) >= 0) { if (++nd > 7) return HB_E_BAD; sz = sz * 16 + d; r++; }
        if (r >= n) return HB_E_SHORT;
        if (!nd) return HB_E_BAD;
        while (r < n && b[r] != '\n') r++;                   /* chunk extensions (;name=value) and the CR            */
        if (r >= n) return HB_E_SHORT;
        r++;
        if (!sz) return w - h;                              /* last chunk; the trailer (if any) is not read         */
        if (n - r < sz + 2) return HB_E_SHORT;
        if (b[r + sz] != '\r' || b[r + sz + 1] != '\n') return HB_E_BAD;
        if (write) for (int k = 0; k < sz; k++) b[w + k] = b[r + k];
        w += sz; r += sz + 2;
    }
}
HB_FN int hb_body(char *b, int n, int closed, int *off)
{
    int h = hb_head_end(b, n);
    if (h < 0) return closed ? HB_E_BAD : HB_E_SHORT;
    *off = h;
    char v[64];
    if (hb_field(b, h, "transfer-encoding", v, sizeof v) && hb__has(v, "chunked")) {
        int r = hb__chunks(b, n, h, 0);                     /* check it all first: a short answer stays untouched   */
        return r < 0 ? r : hb__chunks(b, n, h, 1);
    }
    if (hb_field(b, h, "content-length", v, sizeof v)) {
        int len = 0, nd = 0;
        for (const char *p = v; *p; p++) { if (*p < '0' || *p > '9' || ++nd > 9) return HB_E_BAD; len = len * 10 + (*p - '0'); }
        if (!nd) return HB_E_BAD;
        if (n - h < len) return HB_E_SHORT;
        return len;
    }
    return closed ? n - h : HB_E_SHORT;                     /* no length: the body ends when the server closes      */
}
#endif /* HTTPBODY_H */
