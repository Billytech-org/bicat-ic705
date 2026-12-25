/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * WX.APP's download code (apps/wx/wxnet.h) over POSIX sockets against tools/wx_fakeom.py on the loopback (never a real
 * service): the forecast by http_get (chunked answer, request checked by the fake server) read by wx_read, and
 * NOAA SWPC's wwv.txt form by ftp_get (passive FTP, two connections) read by ww_read.   t_wxnet HTTPPORT FTPPORT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "../../common/httpmsg.h"
#include "../../common/httpbody.h"
#include "../../common/ftpget.h"
#include "../../common/wwvtxt.h"
#include "../wxcore.h"
static int h_open(const char *host, int port, int tmo)
{
    (void)tmo; struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port);
    if (!strcmp(host, "wx.example.org") || !strcmp(host, "ftp.example.org")) host = "127.0.0.1";   /* as emu_netsim --host */
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) return -10;
    int s = socket(AF_INET, SOCK_STREAM, 0); if (connect(s, (struct sockaddr *)&a, sizeof a)) { close(s); return -11; }
    return s;
}
static int h_recv(int c, void *b, unsigned n, int tmo)
{
    struct timeval tv = { tmo / 1000, tmo % 1000 * 1000 }; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ssize_t r = recv(c, b, n, 0); return r < 0 ? -12 : (int)r;
}
static uint32_t h_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
#define WN_OPEN(h, p, t)     h_open(h, p, t)
#define WN_SEND(c, b, n, t)  ((int)send(c, b, n, 0))
#define WN_RECV(c, b, n, t)  h_recv(c, b, n, t)
#define WN_CLOSE(c)          close(c)
#define WN_TICKS()           h_ticks()
#define WN_STOP()            0
#define WN_E_TIMEOUT         (-12)
#include "../wxnet.h"
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    static char buf[6144], url[480]; struct wx W; struct ww S;
    snprintf(buf, sizeof buf, "http://wx.example.org:%s/v1/forecast", argv[1]);
    wx_url(url, sizeof url, buf, 3473456, -8658765, 1, 'f', "mph", 'i');
    int n = http_get(url, buf, sizeof buf);
    CHECK(n > 0);
    if (n > 0) { CHECK(wx_read(buf, n, &W) == 0); CHECK(W.nh == 7); CHECK(W.t > 320); CHECK(W.off == -21600);
                 printf("forecast: %d B, now %d.%d F, %d hours\n", n, W.t / 10, W.t % 10, W.nh); }
    snprintf(url, sizeof url, "ftp://ftp.example.org:%s/pub/latest/wwv.txt", argv[2]);
    uint32_t t0 = h_ticks(); n = ftp_get(url, buf, sizeof buf);
    CHECK(n > 0); CHECK(h_ticks() - t0 < 3000u);                               /* 150 + 226 in one read: no wait */
    printf("ftp_get: %u ms\n", h_ticks() - t0);
    if (n > 0) { CHECK(ww_read(buf, n, &S) == 1); CHECK(S.sfi == 137 && S.a == 12 && S.k100 == 267 && S.k_hhmm == 1800);
                 printf("wwv.txt: %d B, SFI %d A %d K %d.%02d\n", n, S.sfi, S.a, S.k100 / 100, S.k100 % 100); }
    snprintf(url, sizeof url, "ftp://ftp.example.org:%s/pub/latest/nothing.txt", argv[2]);
    CHECK(ftp_get(url, buf, sizeof buf) < 0);                                   /* 550: refused, no hang            */
    printf("t_wxnet: %s\n", fails ? "FAILED" : "all pass");
    return fails != 0;
}
