/* kiss_tcp - MAIL's KISS TNC service (apps/mail/mailkiss.h) on real TCP sockets of the host, for tools/kiss_client.py:
 *   kiss_tcp PORT SECONDS     listens on 127.0.0.1:PORT, plays three "heard" frames to the client once it is there,
 *                             prints every frame the client queues for transmit ("tx: SRC>DST...") with kisstx=1
 * The air is not involved (MAIL's transmit path and receiver: t_kiss.c). N0 calls only.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "../../beast/aprs_tx.h"
#include "../mailkiss.h"

static int fds[3] = { -1, -1, -1 };
static int t_listen(uint32_t port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7f000001);
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 1)) { close(s); return MK_E_INUSE; }
    fcntl(s, F_SETFL, O_NONBLOCK); fds[2] = s; return 2;
}
static int t_accept(int lh)
{
    int c = accept(fds[lh], 0, 0); if (c < 0) return MK_E_TIMEOUT;
    int h = fds[0] < 0 ? 0 : fds[1] < 0 ? 1 : -1; if (h < 0) { close(c); return -8; }
    fcntl(c, F_SETFL, O_NONBLOCK); fds[h] = c; return h;
}
static int t_send(int h, const void *b, uint32_t n) { ssize_t r = send(fds[h], b, n, MSG_NOSIGNAL); return r < 0 ? (errno == EAGAIN ? MK_E_TIMEOUT : -1) : (int)r; }
static int t_recv(int h, void *b, uint32_t n) { ssize_t r = recv(fds[h], b, n, 0); return r < 0 ? (errno == EAGAIN ? MK_E_TIMEOUT : -1) : (int)r; }
static int t_close(int h) { if (fds[h] >= 0) close(fds[h]); fds[h] = -1; return 0; }
static uint32_t t_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000); }
static const struct mk_net NET = { t_listen, t_accept, t_send, t_recv, t_close, t_now };

int main(int argc, char **argv)
{
    uint32_t port = argc > 1 ? (uint32_t)atoi(argv[1]) : 18001; int secs = argc > 2 ? atoi(argv[2]) : 10;
    static struct mailkiss K; mk_init(&K, &NET, port, 1, 1, 300);
    uint32_t t0 = t_now(); int played = 0;
    printf("listening 127.0.0.1:%u\n", port); fflush(stdout);
    while ((int)(t_now() - t0) < secs * 1000) {
        mk_service(&K);
        if (K.ch >= 0 && !played) {
            static const char *T[3] = { "!3330.00N/08454.00W-N0ABC heard 1", "N0XYZ test \xC0\xDB escapes", ">status from N0DEF" };
            static const char *S[3] = { "N0ABC", "N0XYZ", "N0DEF-9" };
            for (int i = 0; i < 3; i++) { uint8_t f[KISS_MAXF]; int n = tx_frame(f, sizeof f, S[i], "APZBST", i == 2 ? "" : "WIDE2-1", (const uint8_t *)T[i], (int)strlen(T[i])); mk_heard(&K, f, n); }
            played = 1;
        }
        const uint8_t *q; int n;
        while ((n = mk_peek(&K, &q)) > 0) {
            printf("tx: %d bytes, from ", n); for (int i = 7; i < 13; i++) if (q[i] >> 1 != ' ') putchar(q[i] >> 1);
            printf(" txdelay %u ms\n", K.par.txdelay_ms); fflush(stdout); mk_pop(&K);
        }
        usleep(2000);
    }
    printf("to_pc %u from_pc %u sent %u dropped %u clients %u\n", K.to_pc, K.from_pc, K.sent, K.dropped, K.clients);
    mk_stop(&K);
    return 0;
}
