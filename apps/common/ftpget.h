/* ftpget.h - the pieces of a small passive-mode FTP download (one file, anonymous, binary): a URL split into host,
 * port and path, the server's replies (multi-line ones too) and the PASV answer's address. The sockets stay with the
 * caller (B-ICAT's TCP client, API 13). Plain FTP has no TLS, which is why WX.APP can use it today. Header-only,
 * freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: RFC 959 (FTP: USER, PASS, TYPE, PASV, RETR, QUIT; reply codes; multi-line replies "123-" ...
 * "123 "; the 227 reply's h1,h2,h3,h4,p1,p2), RFC 1635 (anonymous FTP), RFC 1738 section 3.2 (ftp:// URLs).
 *   fg_url(url, host, hmax, &port, path, pmax)  0, or -1 (not ftp://, no host, too long)
 *   fg_reply(buf, n, &code)                      index after one complete reply (its last line), 0 = not complete yet,
 *                                                -1 = not an FTP reply
 *   fg_pasv(buf, n, ip, &port)                   the 227 reply's address as "a.b.c.d" and the port; 0, or -1 */
#ifndef FTPGET_H
#define FTPGET_H
#include <stdint.h>
#if defined(__arm__)
#define FG_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define FG_FN static __attribute__((unused))
#endif

FG_FN int fg_url(const char *u, char *host, int hmax, uint16_t *port, char *path, int pmax)
{
    static const char P[] = "ftp://";
    for (int i = 0; i < 6; i++) if ((u[i] | (u[i] >= 'A' && u[i] <= 'Z' ? 32 : 0)) != P[i]) return -1;
    u += 6;
    int h = 0;
    while (*u && *u != '/' && *u != ':') {
        char c = *u++;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return -1;
        if (h >= hmax - 1) return -1;
        host[h++] = c;
    }
    host[h] = 0;
    if (!h) return -1;
    uint32_t pt = 21;
    if (*u == ':') { u++; pt = 0; int d = 0; while (*u >= '0' && *u <= '9') { pt = pt * 10u + (uint32_t)(*u++ - '0'); if (++d > 5) return -1; } if (!d || !pt || pt > 65535) return -1; }
    if (*u != '/' || !u[1]) return -1;
    int p = 0;
    for (; *u; u++) { if (*u <= ' ' || *u > '~' || p >= pmax - 1) return -1; path[p++] = *u; }
    path[p] = 0; *port = (uint16_t)pt;
    return 0;
}
FG_FN int fg__code(const char *b) { return b[0] >= '1' && b[0] <= '5' && b[1] >= '0' && b[1] <= '9' && b[2] >= '0' && b[2] <= '9'; }
FG_FN int fg_reply(const char *b, int n, int *code)
{
    if (n < 4) return 0;
    if (!fg__code(b) || (b[3] != ' ' && b[3] != '-' && b[3] != '\r')) return -1;
    int c = (b[0] - '0') * 100 + (b[1] - '0') * 10 + (b[2] - '0');
    for (int i = 0; i < n; ) {                              /* the reply ends with a line "ccc " (or "ccc\r\n")      */
        int e = i; while (e < n && b[e] != '\n') e++;
        if (e >= n) return 0;
        if (e - i >= 3 && b[i] == b[0] && b[i + 1] == b[1] && b[i + 2] == b[2] && (b[i + 3] == ' ' || b[i + 3] == '\r' || b[3] != '-')) { *code = c; return e + 1; }
        i = e + 1;
    }
    return 0;
}
FG_FN int fg_pasv(const char *b, int n, char *ip, uint16_t *port)
{
    if (n < 4 || b[0] != '2' || b[1] != '2' || b[2] != '7') return -1;
    int i = 4; while (i < n && !(b[i] >= '0' && b[i] <= '9')) { if (b[i] == '\n') return -1; i++; }
    int v[6], k = 0;
    while (k < 6 && i < n) {
        int x = 0, d = 0; while (i < n && b[i] >= '0' && b[i] <= '9') { x = x * 10 + (b[i++] - '0'); if (++d > 3) return -1; }
        if (!d || x > 255) return -1;
        v[k++] = x;
        if (k < 6) { if (i >= n || b[i] != ',') return -1; i++; }
    }
    if (k < 6) return -1;
    char *p = ip;
    for (int j = 0; j < 4; j++) { int x = v[j]; if (x >= 100) *p++ = (char)('0' + x / 100); if (x >= 10) *p++ = (char)('0' + x / 10 % 10); *p++ = (char)('0' + x % 10); if (j < 3) *p++ = '.'; }
    *p = 0;
    *port = (uint16_t)(v[4] * 256 + v[5]);
    return *port ? 0 : -1;
}
#endif /* FTPGET_H */
