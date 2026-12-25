/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * apps/common/mqtt311.h's one-shot session (the code DTMF.APP runs) over a real TCP socket, against test/fake_broker.py
 * (run_tests.sh starts it). Received bytes arrive in pieces of at most 3, as net_recv may deliver them.
 *   t_mqtt_live PORT TOPIC PAYLOAD RETAIN [USER [PASSWORD]]   -> prints "RESULT <code> <refused>" */
#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "../../common/mqtt311.h"

static int h_open(const char *h, uint32_t port, uint32_t f, uint32_t t)
{
    (void)h; (void)f; (void)t;
    int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7f000001);
    return connect(s, (struct sockaddr *)&a, sizeof a) ? -6 : s;
}
static int h_send(int h, const void *b, uint32_t n, uint32_t t) { (void)t; return (int)send(h, b, n, 0) == (int)n ? (int)n : -6; }
static int h_recv(int h, void *b, uint32_t n, uint32_t t)
{
    struct pollfd p = { h, POLLIN, 0 };
    if (poll(&p, 1, (int)t) == 0) return -9;
    int k = (int)recv(h, b, n < 3 ? n : 3, 0);
    return k < 0 ? -6 : k;
}
static int h_close(int h) { return close(h); }
static uint32_t h_ticks(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000); }
static const struct mq_net NET = { h_open, h_send, h_recv, h_close, h_ticks, 0, -9 };
int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    char id[24]; mq_client_id(id, "N0TEST");
    struct mq_job j = { "127.0.0.1", (uint16_t)atoi(argv[1]), id, argc > 5 ? argv[5] : 0, argc > 6 ? argv[6] : 0, 60,
                        argv[2], (const uint8_t *)argv[3], (int)strlen(argv[3]), atoi(argv[4]), 3000, 0, 0 };
    static uint8_t buf[256];
    int r = mq_publish_once(&NET, &j, buf, sizeof buf);
    printf("RESULT %d %d\n", r, j.refused); return 0;
}
