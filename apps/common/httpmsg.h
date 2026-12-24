/* httpmsg.h - the HTTP/1.1 messages of a small client (DTMF.APP's webhooks): an http:// URL split into host, port
 * and path, a GET or POST request built in one buffer, and the response's status line. No TLS (B-ICAT's net.c has
 * none), no chunked bodies, no redirects: a webhook answers with a status, and only the status is shown.
 * Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: RFC 9110 (HTTP semantics: methods, status codes, Host, Content-Length, Content-Type),
 * RFC 9112 (HTTP/1.1 message syntax: request-line, status-line, CRLF field lines, Connection: close),
 * RFC 3986 section 3 (URI: scheme, authority, path; userinfo is refused here).
 *   hm_url(url, host, hmax, &port, path, pmax)     0, HM_E_TLS for https://, HM_E_URL otherwise
 *   hm_request(out, max, post, host, port, path, body, agent)   bytes, or HM_E_URL (CR / LF / space in a part, or no room)
 *   hm_status(buf, n, &code, reason, rmax)          1 = the status line is complete, 0 = not yet, HM_E_RESP = not HTTP */
#ifndef HTTPMSG_H
#define HTTPMSG_H
#include <stdint.h>
#define HM_FN static __attribute__((unused))

#define HM_E_URL  (-1)
#define HM_E_TLS  (-2)
#define HM_E_RESP (-3)
HM_FN int hm__lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
HM_FN int hm__pre(const char *s, const char *p) { while (*p) if (hm__lc(*s++) != *p++) return 0; return 1; }
HM_FN int hm_url(const char *u, char *host, int hmax, uint16_t *port, char *path, int pmax)
{
    if (hm__pre(u, "https://")) return HM_E_TLS;
    if (!hm__pre(u, "http://")) return HM_E_URL;
    u += 7;
    int h = 0;
    while (*u && *u != '/' && *u != ':' && *u != '?') {
        char c = *u++;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return HM_E_URL;
        if (h >= hmax - 1) return HM_E_URL;
        host[h++] = c;
    }
    host[h] = 0;
    if (!h) return HM_E_URL;
    uint32_t pt = 80;
    if (*u == ':') {
        u++; pt = 0; int d = 0;
        while (*u >= '0' && *u <= '9') { pt = pt * 10u + (uint32_t)(*u++ - '0'); if (++d > 5) return HM_E_URL; }
        if (!d || pt < 1 || pt > 65535) return HM_E_URL;
    }
    *port = (uint16_t)pt;
    int p = 0;
    if (*u != '/') { if (pmax < 2) return HM_E_URL; path[p++] = '/'; }
    while (*u) {
        char c = *u++;
        if (c <= ' ' || c > '~') return HM_E_URL;
        if (p >= pmax - 1) return HM_E_URL;
        path[p++] = c;
    }
    path[p] = 0;
    return 0;
}
/* append s to out (o: position); chk 1: refuse CR / LF, 2: also a blank (a value must not end its line early);
 * -1 when refused or it does not fit */
HM_FN int hm__put(char *out, int o, int max, const char *s, int chk)
{
    if (o < 0) return -1;
    for (; *s; s++) {
        if (chk && (*s == '\r' || *s == '\n' || (chk > 1 && *s == ' '))) return -1;
        if (o >= max) return -1;
        out[o++] = *s;
    }
    return o;
}
HM_FN int hm__num(char *out, int o, int max, uint32_t v)
{
    char t[12]; int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n && o >= 0) { if (o >= max) return -1; out[o++] = t[--n]; }
    return o;
}
/* "POST /path HTTP/1.1" + Host, User-Agent, Connection: close [+ Content-Type: application/json + Content-Length] */
HM_FN int hm_request(char *out, int max, int post, const char *host, uint16_t port, const char *path, const char *body,
                      const char *agent)
{
    int o = hm__put(out, 0, max, post ? "POST " : "GET ", 0);
    o = hm__put(out, o, max, path, 2); o = hm__put(out, o, max, " HTTP/1.1\r\nHost: ", 0); o = hm__put(out, o, max, host, 2);
    if (port != 80) { o = hm__put(out, o, max, ":", 0); o = hm__num(out, o, max, port); }
    o = hm__put(out, o, max, "\r\nUser-Agent: ", 0); o = hm__put(out, o, max, agent, 1);
    o = hm__put(out, o, max, "\r\nConnection: close\r\n", 0);
    if (post) {
        int bl = 0; if (body) while (body[bl]) bl++;
        if (bl) o = hm__put(out, o, max, "Content-Type: application/json\r\n", 0);
        o = hm__put(out, o, max, "Content-Length: ", 0); o = hm__num(out, o, max, (uint32_t)bl);
        o = hm__put(out, o, max, "\r\n\r\n", 0);
        if (bl) o = hm__put(out, o, max, body, 1);
    } else o = hm__put(out, o, max, "\r\n", 0);
    return o < 0 ? HM_E_URL : o;
}
/* the status line "HTTP/1.x NNN reason" at the start of buf (n bytes) */
HM_FN int hm_status(const char *b, int n, int *code, char *reason, int rmax)
{
    static const char v[] = "HTTP/1.";
    for (int i = 0; i < 7; i++) { if (i >= n) return 0; if (b[i] != v[i]) return HM_E_RESP; }
    int e = 0; while (e < n && b[e] != '\n') e++;
    if (e >= n) return n > 200 ? HM_E_RESP : 0;
    if (e < 12 || !(b[7] >= '0' && b[7] <= '9') || b[8] != ' ') return HM_E_RESP;
    int c = 0;
    for (int i = 9; i < 12; i++) { if (b[i] < '0' || b[i] > '9') return HM_E_RESP; c = c * 10 + (b[i] - '0'); }
    if (c < 100 || c > 599) return HM_E_RESP;
    int r = 0, i = 12;
    if (i < e && b[i] == ' ') i++;
    while (i < e && b[i] != '\r' && r < rmax - 1) { char ch = b[i++]; reason[r++] = ch >= ' ' && ch <= '~' ? ch : '?'; }
    reason[r] = 0; *code = c;
    return 1;
}
#endif
