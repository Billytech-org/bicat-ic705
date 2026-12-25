/* wxnet.h - WX.APP's blocking downloads of one small text: passive anonymous FTP (RFC 959) and plain HTTP GET, over
 * B-ICAT's TCP client (API 13). Hooks for the host test (apps/wx/test/t_wxnet.c runs this code over POSIX sockets
 * against tools/wx_fakeom.py): WN_OPEN WN_SEND WN_RECV WN_CLOSE WN_TICKS WN_STOP and the error codes.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: RFC 959, RFC 1635 (anonymous FTP), RFC 9110 / 9112 (HTTP) via ftpget.h, httpmsg.h, httpbody.h.
 *   ftp_get(url, buf, max)   bytes of the file (buf NUL-ended), or < 0
 *   http_get(url, buf, max)  the body's bytes (moved to buf[0]), or < 0 */
#ifndef WXNET_H
#define WXNET_H
#ifndef WN_OPEN
#define WN_OPEN(h, p, t)     icap_net_open(h, p, 0, t)
#define WN_SEND(c, b, n, t)  icap_net_send(c, b, n, t)
#define WN_RECV(c, b, n, t)  icap_net_recv(c, b, n, t)
#define WN_CLOSE(c)          icap_net_close(c)
#define WN_TICKS()           icap_ticks()
#define WN_STOP()            icap_should_stop()
#define WN_E_TIMEOUT         ICAP_E_TIMEOUT
#endif
#ifndef WN_AGENT
#define WN_AGENT "B-ICAT-WX/1.0"
#endif
static char *wn__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char rb[512];                                     /* one FTP reply / the solar text                          */
static int rbn, rbuse;                                   /* bytes in rb; bytes of the reply the caller has read     */
static int ctl_reply(int c, int *code)                   /* one complete FTP reply on the control connection, at rb */
{
    for (int i = rbuse; i < rbn; i++) rb[i - rbuse] = rb[i];  /* a server may send two replies at once (150 + 226)   */
    rbn -= rbuse; rbuse = 0;
    uint32_t t0 = WN_TICKS();
    for (;;) {
        int r = fg_reply(rb, rbn, code);
        if (r > 0) { rbuse = r; return 0; }
        if (r < 0 || rbn >= (int)sizeof rb - 1 || WN_TICKS() - t0 > 8000u || WN_STOP()) return -1;
        int k = WN_RECV(c, rb + rbn, (uint32_t)(sizeof rb - 1 - (uint32_t)rbn), 200);
        if (k == 0) return -1;
        if (k > 0) rbn += k; else if (k != WN_E_TIMEOUT) return -1;
    }
}
static int ctl_cmd(int c, const char *a, const char *b, int *code)
{
    char t[96], *p = wn__ps(t, a); if (b) p = wn__ps(p, b); p = wn__ps(p, "\r\n");
    if (WN_SEND(c, t, (uint32_t)(p - t), 3000) < 0) return -1;
    return ctl_reply(c, code);
}
static int read_all(int d, char *b, int max)             /* until the server closes (or max - 1 bytes, or 10 s)     */
{
    int n = 0; uint32_t t0 = WN_TICKS();
    while (n < max - 1 && WN_TICKS() - t0 < 10000u && !WN_STOP()) {
        int k = WN_RECV(d, b + n, (uint32_t)(max - 1 - n), 200);
        if (k == 0) break;
        if (k > 0) n += k; else if (k != WN_E_TIMEOUT) return -1;
    }
    b[n] = 0; return n;
}
static int ftp_get(const char *url, char *b, int max)    /* RFC 959 passive mode, anonymous, one file: bytes or <0  */
{
    char host[48], path[64], ip[16]; uint16_t port, dport; int code, n = -1;
    if (fg_url(url, host, sizeof host, &port, path, sizeof path)) return -1;
    int c = WN_OPEN(host, port, 4000); if (c < 0) return c;
    rbn = rbuse = 0;
    if (ctl_reply(c, &code) || code != 220) goto out;
    if (ctl_cmd(c, "USER anonymous", 0, &code)) goto out;
    if (code == 331 && ctl_cmd(c, "PASS b-icat@", 0, &code)) goto out;       /* RFC 1635: anonymous login           */
    if (code != 230 || ctl_cmd(c, "TYPE I", 0, &code) || ctl_cmd(c, "PASV", 0, &code) || code != 227) goto out;
    if (fg_pasv(rb, rbuse, ip, &dport)) goto out;
    {   int d = WN_OPEN(ip, dport, 4000); if (d < 0) goto out;
        if (ctl_cmd(c, "RETR ", path, &code) == 0 && (code == 150 || code == 125)) n = read_all(d, b, max);
        WN_CLOSE(d); }
    if (n >= 0) { ctl_reply(c, &code); ctl_cmd(c, "QUIT", 0, &code); }
out:
    WN_CLOSE(c);
    return n;
}
static int http_get(const char *url, char *b, int max)   /* the same text from a plain http:// mirror               */
{
    char host[48], path[440]; uint16_t port; int code = 0; char rs[8];
    if (hm_url(url, host, sizeof host, &port, path, sizeof path)) return -1;
    int h2 = WN_OPEN(host, port, 4000); if (h2 < 0) return h2;
    int n = hm_request(b, max, 0, host, port, path, 0, WN_AGENT);
    if (n < 0 || WN_SEND(h2, b, (uint32_t)n, 3000) < 0) { WN_CLOSE(h2); return -1; }
    n = read_all(h2, b, max); WN_CLOSE(h2);
    int off; if (n <= 0 || hm_status(b, n, &code, rs, sizeof rs) <= 0 || code != 200) return -1;
    int len = hb_body(b, n, 1, &off); if (len < 0) return -1;
    for (int i = 0; i < len; i++) b[i] = b[off + i];
    b[len] = 0; return len;
}
#endif /* WXNET_H */
