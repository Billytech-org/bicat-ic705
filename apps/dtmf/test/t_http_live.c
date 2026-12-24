/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * httpmsg.h against a real HTTP server (run_tests.sh starts webhook_server.py, Python's http.server): the request
 * DTMF.APP would send goes over a host TCP socket, the status line that comes back is parsed as the app parses it
 * (in pieces, as net_recv delivers them).   t_http_live PORT METHOD PATH [BODY]  -> prints "STATUS <code> <reason>" */
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "../../common/httpmsg.h"
int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    char rq[512]; int post = strcmp(argv[2], "POST") == 0;
    int n = hm_request(rq, sizeof rq, post, "127.0.0.1", (uint16_t)atoi(argv[1]), argv[3], argc > 4 ? argv[4] : 0, "B-ICAT-DTMF/1.0");
    if (n < 0) { printf("BUILD %d\n", n); return 1; }
    int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)atoi(argv[1])); a.sin_addr.s_addr = htonl(0x7f000001);
    if (connect(s, (struct sockaddr *)&a, sizeof a)) { printf("CONNECT\n"); return 1; }
    if (send(s, rq, (size_t)n, 0) != n) { printf("SEND\n"); return 1; }
    char b[256]; int got = 0, code = 0, r = 0; char rs[32];
    while (got < (int)sizeof b) { int k = (int)recv(s, b + got, 5, 0); if (k <= 0) break; got += k;   /* 5-byte pieces */
        r = hm_status(b, got, &code, rs, sizeof rs); if (r) break; }
    close(s);
    if (r != 1) { printf("STATUS? %d\n", r); return 1; }
    printf("STATUS %d %s\n", code, rs); return 0;
}
