/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * MAIL's Winlink session (mailwl.h + b2f.h + lzhuf.h + mailstore.h, exactly as the app has them) on the host, with POSIX
 * TCP sockets in place of the runtime's net_* and a folder in place of the card. For test/run.sh against
 * test/fake_cms.py; it must never be pointed at a real Winlink server.
 *   host_wl DIR HOST:PORT CALL [pr]            run one session; DIR holds LOGS_MAILA.DAT / LOGS_MAILB.DAT
 *   host_wl DIR add TO SUBJECT BODY            put a message in the outbox
 *   host_wl DIR list                           folder, flags, Mid, subject of every message
 *   host_wl DIR cat ID                         one message
 * "pr": answer a ;PQ with test/fake_cms.py's TEST-ONLY stand-in (not Winlink's construction, which is not published). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include "../../common/md5.h"
#include "../mailwl.h"

static const char *DIR_; static FILE *fh[4];
static void path(char *o, const char *n) { strcpy(o, DIR_); strcat(o, "/"); o += strlen(o); for (; *n; n++) *o++ = *n == '\\' ? '_' : *n; *o = 0; }
static int f_open(const char *n, int mode) { char p[512]; path(p, n); int fd = 0; while (fd < 4 && fh[fd]) fd++; if (fd == 4) return -2; fh[fd] = fopen(p, mode == 0 ? "rb" : mode == 1 ? "wb" : "ab"); return fh[fd] ? fd : -3; }
static int f_read(int fd, void *b, uint32_t n) { return (int)fread(b, 1, n, fh[fd]); }
static int f_write(int fd, const void *b, uint32_t n) { return (int)fwrite(b, 1, n, fh[fd]); }
static int f_close(int fd) { fclose(fh[fd]); fh[fd] = 0; return 0; }
static int f_seek(int fd, uint32_t off) { return fseek(fh[fd], (long)off, SEEK_SET) ? -3 : 0; }
static const struct ms_io IO = { f_open, f_read, f_write, f_close, f_seek };

static int fds[2] = { -1, -1 };
static int n_open(const char *host, uint32_t port, uint32_t fl, uint32_t to)
{
    (void)fl; (void)to; struct hostent *he = gethostbyname(host); if (!he) return -10;
    int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port);
    memcpy(&a.sin_addr, he->h_addr_list[0], 4);
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -11; }
    int h = fds[0] < 0 ? 0 : 1; fds[h] = s; return h;
}
static int n_send(int h, const void *b, uint32_t n, uint32_t to) { (void)to; return (int)send(fds[h], b, n, 0); }
static int n_recv(int h, void *b, uint32_t n, uint32_t to)
{
    struct pollfd p = { fds[h], POLLIN, 0 }; int r = poll(&p, 1, (int)to); if (r == 0) return -12; if (r < 0) return -11;
    int k = (int)recv(fds[h], b, n, 0); return k < 0 ? -11 : k;
}
static int n_close(int h) { close(fds[h]); fds[h] = -1; return 0; }
static const struct wl_net NET = { n_open, n_send, n_recv, n_close };

static void wlog(void *u, const char *l) { (void)u; printf("  | %s\n", l); }
static int test_pr(void *u, const char *c, char out[9])     /* TEST ONLY: fake_cms.py's stand-in, not Winlink's */
{
    (void)u; char t[64]; snprintf(t, sizeof t, "%s%s", c, getenv("WL_TESTPASS") ? getenv("WL_TESTPASS") : "");
    uint8_t d[16]; md5((uint8_t *)t, (uint32_t)strlen(t), d);
    uint32_t v = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)(d[3] & 0x3f) << 24;
    snprintf(out, 9, "%08u", v % 100000000u); return 0;
}
static struct ms_store MS; static struct wl_run W; static struct lzh LZ; static uint8_t CB[24576], UB[24576], SC[1024];
static uint32_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: see the source\n"); return 2; }
    DIR_ = argv[1];
    if (ms_open(&MS, &IO, SC, sizeof SC) < 0) { fprintf(stderr, "store: cannot open\n"); return 2; }
    if (!strcmp(argv[2], "add") && argc == 6) {
        char m[8000], mid[13]; b2f_mid(mid, (uint32_t)time(0) ^ (uint32_t)getpid() << 8);
        int n = b2f_msg_build(m, sizeof m, mid, "2026/12/24 16:00", "N0TEST", argv[3], argv[4], "N0TEST", argv[5], (int)strlen(argv[5]));
        int id = ms_add(&MS, 'O', 0, (uint8_t *)m, (uint32_t)n); printf("added %d %s\n", id, mid); return id < 0;
    }
    if (!strcmp(argv[2], "list")) {
        for (int i = 0; i < MS.n; i++) printf("%d %c %x %s %s|%s\n", MS.e[i].id, MS.e[i].folder, MS.e[i].flags, MS.e[i].mid, MS.e[i].from, MS.e[i].subj);
        return 0;
    }
    if (!strcmp(argv[2], "cat") && argc == 4) {
        static uint8_t b[30000]; int n = ms_read(&MS, atoi(argv[3]), 0, b, sizeof b); if (n < 0) return 1; fwrite(b, 1, (size_t)n, stdout); return 0;
    }
    W.log = wlog; W.pr = argc > 4 && !strcmp(argv[4], "pr") ? test_pr : 0;
    if (wl_start(&W, &MS, &NET, argv[3], argv[2], CB, sizeof CB, UB, sizeof UB, &LZ, now_ms()) < 0) { printf("RESULT start failed %d\n", W.result); return 1; }
    while (wl_step(&W, now_ms(), 200)) ;
    printf("RESULT %s rx %d/%d defer %d tx %d/%d crc_bad %d err '%s'\n", W.s.st == B2S_DONE ? "done" : "failed", W.s.rx_ok, W.s.rx_props,
           W.s.rx_defer, W.s.tx_ok, W.s.tx_props, W.s.crc_bad, W.s.err);
    return W.s.st == B2S_DONE ? 0 : 1;
}
