/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * HOTSPOT's engine (apps/hotspot/hs_core.h) on the host: a POSIX UDP socket "connected" to the reflector (datagrams
 * from any other address dropped, as B-ICAT's net_recv does), a speaker that plays 8 samples per ms out of a
 * 4,000-sample buffer (B-ICAT's 0.5 s), every sample written saved to a WAV.
 *   hshost HOST PORT MODULE CALL SECONDS OUT.wav [prebuf_frames] [listen 0|1]
 * Prints "LOG <line>" for every log line and at the end "END state=<s> links=<n> lost=<n> pings=<n> rx=<n> crc=<n>
 * busy=<n> written=<samples> underruns=<n>". SIGTERM / SECONDS: hs_stop (DISC) and exit. */
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "../hs_core.h"

static int sd = -1; static struct sockaddr_in peer; static const char *host; static int port;
static FILE *wav; static uint32_t written, underruns; static double spk_level, spk_t; static int stop_req;
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u); }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static int reopen(void)
{
    if (sd >= 0) close(sd);
    struct addrinfo hi = { 0 }, *r; hi.ai_family = AF_INET; hi.ai_socktype = SOCK_DGRAM;
    char ps[8]; snprintf(ps, sizeof ps, "%d", port);
    if (getaddrinfo(host, ps, &hi, &r)) return -10;
    memcpy(&peer, r->ai_addr, sizeof peer); freeaddrinfo(r);
    sd = socket(AF_INET, SOCK_DGRAM, 0); if (sd < 0) return -11;
    struct sockaddr_in me = { 0 }; me.sin_family = AF_INET; bind(sd, (struct sockaddr *)&me, sizeof me);
    printf("LOG socket opened\n"); return 0;
}
static int snd(const uint8_t *b, int n) { return (int)sendto(sd, b, (size_t)n, 0, (struct sockaddr *)&peer, sizeof peer); }
static int rcv(uint8_t *b, int max)
{
    for (;;) {
        struct sockaddr_in f; socklen_t fl = sizeof f;
        ssize_t r = recvfrom(sd, b, (size_t)max, MSG_DONTWAIT, (struct sockaddr *)&f, &fl);
        if (r < 0) return 0;
        if (f.sin_addr.s_addr != peer.sin_addr.s_addr || f.sin_port != peer.sin_port) { printf("LOG dropped a datagram from another address\n"); continue; }
        if (r == 0) continue;
        return (int)r;
    }
}
static void spk_run(void) { double t = now_s(); if (spk_t) { double d = (t - spk_t) * 8000; if (spk_level > 0 && d > spk_level) underruns += written > 0; spk_level = spk_level > d ? spk_level - d : 0; } spk_t = t; }
static int room(void) { spk_run(); return 4000 - (int)spk_level; }
static int spk(const int16_t *p, int n) { int r = room(); if (n > r) n = r; if (n <= 0) return 0; fwrite(p, 2, (size_t)n, wav); written += (uint32_t)n; spk_level += n; return n; }
static void lg(const char *s) { printf("LOG %s\n", s); fflush(stdout); }
static void slp(uint32_t m) { usleep(m * 1000); }
static int stp(void) { return 0; }
static void on_term(int s) { (void)s; stop_req = 1; }
static void wav_hdr(uint32_t n)
{
    uint8_t h[44]; uint32_t b = n * 2, v; uint16_t s;
    memcpy(h, "RIFF", 4); v = 36 + b; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8); v = 16; memcpy(h + 16, &v, 4);
    s = 1; memcpy(h + 20, &s, 2); memcpy(h + 22, &s, 2); v = 8000; memcpy(h + 24, &v, 4); v = 16000; memcpy(h + 28, &v, 4);
    s = 2; memcpy(h + 32, &s, 2); s = 16; memcpy(h + 34, &s, 2); memcpy(h + 36, "data", 4); memcpy(h + 40, &b, 4);
    fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav);
}
int main(int argc, char **argv)
{
    if (argc < 7) { fprintf(stderr, "usage: hshost HOST PORT MODULE CALL SECONDS OUT.wav [prebuf] [listen]\n"); return 2; }
    host = argv[1]; port = atoi(argv[2]); double secs = atof(argv[5]);
    wav = fopen(argv[6], "wb"); wav_hdr(0);
    static struct hs H; static const struct hs_plat P = { reopen, snd, rcv, room, spk, lg, ms, slp, stp };
    int r = hs_init(&H, &P, argv[4], argv[3][0], argc > 8 ? atoi(argv[8]) : 1, argc > 7 ? atoi(argv[7]) : 12);
    if (r) { printf("LOG refused: %s\n", r == -1 ? "call sign" : "module"); printf("END state=REFUSED_LOCAL\n"); return 1; }
    signal(SIGTERM, on_term);
    hs_start(&H);
    double t0 = now_s();
    while (!stop_req && now_s() - t0 < secs) { hs_poll(&H); usleep(10000); }
    hs_stop(&H);
    wav_hdr(written); fclose(wav);
    printf("END state=%s links=%u lost=%u pings=%u rx=%u crc=%u busy=%u written=%u underruns=%u heard=%d\n", ml_state_name(H.L.st),
           H.L.n_links, H.L.n_lost, H.L.n_ping, H.n_rx, H.n_crc, H.n_busy, written, underruns, H.n_heard);
    for (int i = 0; i < H.n_heard; i++) printf("HEARD %s %s %u ms frames=%u lost=%u play=%d\n", H.heard[i].call, H.heard[i].dst, H.heard[i].ms, H.heard[i].frames, H.heard[i].lost, H.heard[i].play);
    return 0;
}
