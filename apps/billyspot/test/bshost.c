/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * BillySpot's engine (apps/common/spot_core.h) on the host against a fake server (tools/bspot_fake.py,
 * tools/m17_fakerefl.py) over a real UDP socket: datagrams from any other address dropped (as B-ICAT's net_recv does);
 * the transmitter is a ring drained at 24 samples per ms of the real clock; FRANKEN's receiver decodes what was
 * transmitted (loopback) so the relay is checked through the air; a handheld call can be played into the receiver.
 *
 *   bshost mkcall MODE FILE [N]          write a network call of N voice units (real air frames, dv_tx test call)
 *                                        as hex payload lines for the fake server (--call FILE); stdout: the units' bits
 *   bshost rfwav MODE OUT.wav [SRC DST]  a handheld call as a 48 kHz WAV for the emulator's receive audio
 *   bshost decode MODE DR_AF.wav [CH]    an emulator recording (channel CH, 0 = L: the TX audio while keyed) through FRANKEN's receiver
 *   bshost run MODE HOST PORT SECONDS [k=v ...]
 *      k=v: rfside=0|1|2 hhtx= hhrx= rftx=0|1 pw=PASSWORD dmrid= tg= speed=K rfcall=SECONDS[,SRC,DST] m17listen=0|1
 *           gate=N (B-ICAT's gate refusal) net=BM|FDMR|DMRPLUS opts=1 (TS2=91 statics)
 * Prints "LOG <line>", "AIR <type> <nbits>" per frame put on the air, "LB <n> <hexbits>" per voice frame FRANKEN's
 * receiver decoded from the transmitted audio, and "END state=.. links=.. lost=.. keyups=.. cwid=.. tot=.. rf_units=..
 * net_units=.. gatecalls=.. begins=.. underruns=.." */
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
#include "../../common/spot_core.h"

static int sd = -1; static struct sockaddr_in peer; static const char *host; static int port; static double speed = 1.0;
static double t_start;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static uint32_t ms(void) { return (uint32_t)((now_s() - t_start) * 1000.0 * speed) + 1000u; }
static int reopen(void)
{
    if (sd >= 0) close(sd);
    struct addrinfo hi = { 0 }, *r; hi.ai_family = AF_INET; hi.ai_socktype = SOCK_DGRAM;
    char pst[8]; snprintf(pst, sizeof pst, "%d", port);
    if (getaddrinfo(host, pst, &hi, &r)) return -10;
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
/* the transmitter: a ring that the "radio" drains in real time; everything written is kept for the loopback */
static int g_gate, gate_calls, begins, keyed; static uint32_t t0k, written, underruns;
static int16_t *AUD; static uint32_t naud, aud_cap = 24000u * 600u;
static int o_gate(void) { gate_calls++; return g_gate; }
static int o_rate(uint32_t hz) { return (int)hz; }
static int o_begin(void) { begins++; keyed = 1; t0k = ms(); written = 0; printf("LOG KEY UP\n"); return 10; }
static int o_write(const int16_t *b, int n)
{
    if (!keyed) return -1;
    uint32_t c = (ms() - t0k) * 24u; uint32_t q = written > c ? written - c : 0;
    if (!q && written > 2400) underruns++;
    if (written < c) written = c;
    if (q >= 24000u) return 0;
    if ((uint32_t)n > 24000u - q) n = (int)(24000u - q);
    for (int i = 0; i < n && naud < aud_cap; i++) AUD[naud++] = b[i];
    written += (uint32_t)n; return n;
}
static void o_end(void) { keyed = 0; printf("LOG KEY DOWN\n"); }
static uint32_t o_ticks(void) { return ms(); }
static void o_sleep(uint32_t m) { usleep((useconds_t)(m * 1000 / speed)); }
static int o_stop(void) { return 0; }
static const struct tg_ops OPS = { o_gate, o_rate, o_begin, o_write, o_end, o_ticks, o_sleep, o_stop, 0, 0 };
static uint32_t rf_hz = 446550000u;
static int p_radio(struct spot_radio *r) { r->freq_hz = rf_hz; r->fmd = 1; r->ptt = 0; r->other_tx = 0; r->power_pct = 10; return 0; }
static int p_hb(void) { return 0; }
static void lg(const char *s) { printf("LOG %s\n", s); fflush(stdout); }
static int nvoice_local;
static void p_voice(void *c, int dir, int mode, int codec, const uint8_t *b, int n) { (void)c; (void)dir; (void)mode; (void)codec; (void)b; (void)n; nvoice_local++; }
static void p_air(void *c, const struct dv_txframe *f) { (void)c; printf("AIR %d %d\n", f->type, f->nbits); }
static struct spot_plat PL = { reopen, snd, rcv, &OPS, p_radio, p_hb, lg, ms, p_voice, 0, p_air, 0 };
static struct spot S; static struct spot_set C; static struct hbp_cfg HC;
static int stop_req; static void on_term(int s) { (void)s; stop_req = 1; }

static int mode_of(const char *s) { return !strcmp(s, "DMR") ? DV_MODE_DMR : !strcmp(s, "P25") ? DV_MODE_P25 : !strcmp(s, "NXDN") ? DV_MODE_NXDN : !strcmp(s, "YSF") ? DV_MODE_YSF : DV_MODE_M17; }
/* ---------------------------------------------------------------- mkcall: a network call's payloads from real air frames */
static struct dv_txframe TF[400]; static int ntf;
static void collect(void *c, const struct dv_txframe *f) { (void)c; if (ntf < 400) TF[ntf++] = *f; }
static void hex(FILE *o, const uint8_t *b, int n) { for (int i = 0; i < n; i++) fprintf(o, "%02x", b[i]); fprintf(o, "\n"); }
static int mkcall(int mode, const char *path, int n)
{
    struct dv_txparam p = { 1, 0x293, 1, 0, 3109999, 3100, "K1ABC", "ALL", 0, 0 };
    ntf = 0; dv_tx_test_call(mode, &p, n, &TF[0], collect, 0);
    FILE *o = fopen(path, "w"); if (!o) return 1;
    int k = 0;
    for (int i = 0; i < ntf; i++) {
        const struct dv_txframe *f = &TF[i]; uint8_t b[216];
        switch (mode) {
        case DV_MODE_DMR: {                                   /* "H|V|T seq" + the 33-byte burst; voice bits vary per unit */
            uint8_t bits[264]; memcpy(bits, f->bits, 264);
            if (f->type == DV_TXF_VOICE) { for (int j = 0; j < 108; j++) { bits[j] = (uint8_t)(((k * 7 + j) >> 2) & 1); bits[156 + j] = (uint8_t)(((k * 5 + j) >> 3) & 1); } k++; }
            dv_bits_to_bytes(b, bits, 264);
            fprintf(o, "%c%d ", f->type == DV_TXF_VOICE ? 'V' : f->type == DV_TXF_TERM ? 'T' : 'H', f->seq); hex(o, b, 33); break; }
        case DV_MODE_YSF:
            dv_bits_to_bytes(b, f->bits, 960); fprintf(o, "%c0 ", f->type == DV_TXF_VOICE ? 'V' : f->type == DV_TXF_TERM ? 'T' : 'H'); hex(o, b, 120); break;
        case DV_MODE_P25:
            if (f->type == DV_TXF_TERM) { fprintf(o, "T0 00\n"); break; }
            if (f->type != DV_TXF_VOICE) break;
            {   uint8_t d[1680]; p25_strip_status(f->bits, P25_LDU_BITS * 70 / 72, d);
                for (int j = 0; j < 9; j++) { uint16_t w[8]; int e[7]; uint8_t b88[88]; vimbe_decode_air(d + p25_vc_pos[j], w, e);
                    w[1] = (uint16_t)((k * 9 + j) & 0xFFF); vimbe_u_to_bits(w, b88); dv_bits_to_bytes(b + 11 * j, b88, 88); }
                k++; fprintf(o, "V%d ", f->seq); hex(o, b, 99); }
            break;
        case DV_MODE_NXDN:
            if (f->type != DV_TXF_VOICE) break;
            memset(b, k++, 33); fprintf(o, "V0 "); hex(o, b, 33); break;
        default: break;
        }
    }
    fclose(o); printf("mkcall %d frames\n", ntf);
    return 0;
}
/* ---------------------------------------------------------------- loopback: what went on the air, decoded */
static void lb_vframe(void *c, int mode, const uint8_t *b, int n)
{
    (void)c; int nb = (mode & 15) == DV_MODE_M17 ? 8 : (n + 7) / 8; uint8_t by[200];
    if ((mode & 15) == DV_MODE_M17) memcpy(by, b, 8); else dv_bits_to_bytes(by, b, n);
    if ((mode & 15) == DV_MODE_P25) { uint16_t w[8]; int e[7]; uint8_t b88[88]; vimbe_decode_air(b, w, e); vimbe_u_to_bits(w, b88); dv_bits_to_bytes(by, b88, 88); nb = 11; }
    printf("LB %d ", n); for (int i = 0; i < nb; i++) printf("%02x", by[i]); printf("\n");
}
static struct dv_voice_sink LBV = { 0, lb_vframe };
static void lb_frame(void *c, const struct dv_frame *f) { (void)c; if (!f->bad) printf("LBF %d\n", f->ftype); }
/* ---------------------------------------------------------------- a handheld call into the receiver */
static int16_t ab[24000 * 40]; static int nab;
static void ab_out(void *c, int16_t v) { (void)c; if (nab < 24000 * 40) ab[nab++] = v; }
static void rs_frame(void *c, const struct dv_frame *f) { (void)c; spot_rf_frame(&S, f); }
static void rs_voice(void *c, int mode, const uint8_t *b, int n) { (void)c; spot_rf_voice(&S, mode & 15, b, n); }
static void rs_end(void *c, const struct dv_callrec *r) { (void)c; (void)r; spot_rf_call_end(&S); }
static struct dv_voice_sink RSV = { 0, rs_voice };
static struct dv_rx RR;
int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "mkcall")) return mkcall(mode_of(argv[2]), argv[3], argc > 4 ? atoi(argv[4]) : 24);
    if (argc >= 4 && !strcmp(argv[1], "rfwav")) {                 /* a handheld call as a 48 kHz WAV (emu_local audio) */
        int mode = mode_of(argv[2]); uint32_t src = argc > 4 ? (uint32_t)atoi(argv[4]) : 3123456, dst = argc > 5 ? (uint32_t)atoi(argv[5]) : 3100;
        struct dv_txparam p = { 1, 0x293, 1, 0, src, dst, "N0TEST", "ALL", 0, 0 };
        ntf = 0; dv_tx_test_call(mode, &p, mode == DV_MODE_P25 ? 8 : 30, &TF[0], collect, 0);
        static struct dv_mod M; dv_mod_init(&M, mode, ab_out, 0); nab = 0;
        for (int i = 0; i < 24000; i++) ab_out(0, 0);
        for (int i = 0; i < ntf; i++) dv_mod_txframe(&M, &TF[i]);
        dv_mod_flush(&M); for (int i = 0; i < 24000; i++) ab_out(0, 0);
        FILE *f = fopen(argv[3], "wb"); if (!f) return 1;
        uint32_t n = (uint32_t)nab * 2, b = n * 2, v; uint16_t s16; uint8_t h[44];
        memcpy(h, "RIFF", 4); v = 36 + b; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8); v = 16; memcpy(h + 16, &v, 4);
        s16 = 1; memcpy(h + 20, &s16, 2); memcpy(h + 22, &s16, 2); v = 48000; memcpy(h + 24, &v, 4); v = 96000; memcpy(h + 28, &v, 4);
        s16 = 2; memcpy(h + 32, &s16, 2); s16 = 16; memcpy(h + 34, &s16, 2); memcpy(h + 36, "data", 4); memcpy(h + 40, &b, 4);
        fwrite(h, 1, 44, f);
        for (int i = 0; i < nab; i++) { int16_t x = ab[i], y = i + 1 < nab ? (int16_t)((ab[i] + ab[i + 1]) / 2) : ab[i]; fwrite(&x, 2, 1, f); fwrite(&y, 2, 1, f); }
        fclose(f); printf("rfwav %d frames, %u samples at 48 kHz\n", ntf, n); return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "decode")) {                /* an emulator DR_AF recording (48 kHz stereo) through
                                                                     FRANKEN's receiver; channel argv[4] (0 = L)       */
        int mode = mode_of(argv[2]); FILE *f = fopen(argv[3], "rb"); if (!f) return 1;
        fseek(f, 44, SEEK_SET); static int16_t st[2 * 4096]; static int16_t o[2048]; size_t n;
        static struct dv_rx R; dv_rx_init(&R, 24000); R.enabled = 1 << (mode - 1); R.voice = &LBV; R.sink.frame = lb_frame;
        int ch = argc > 4 ? atoi(argv[4]) : 0;                   /* DR_AF L carries the app's TX audio while keyed
                                                                     (it shares L with the speaker: AUDIO_PATHS.md)  */
        while ((n = fread(st, 4, 4096, f)) > 0) { int k = 0; for (size_t i = 0; i + 1 < n; i += 2) o[k++] = (int16_t)((st[2 * i + ch] + st[2 * i + 2 + ch]) / 2); dv_rx_process(&R, o, k); }
        dv_rx_flush(&R); fclose(f); return 0;
    }
    if (argc < 6 || strcmp(argv[1], "run")) { fprintf(stderr, "usage: bshost mkcall MODE FILE [N] | run MODE HOST PORT SECONDS [k=v ...]\n"); return 2; }
    int mode = mode_of(argv[2]); host = argv[3]; port = atoi(argv[4]); double secs = atof(argv[5]);
    memset(&C, 0, sizeof C);
    C.mode = mode; C.rfmode = SP_RF_BRIDGE; C.rftx_on = 1; C.rfshow = 1; C.rf_hz = rf_hz; strcpy(C.call, "N0TEST");
    C.dmrid = 3123456; C.nxdnid = 12345; C.p25id = 1234567; C.cc = 1; C.slot = 2; C.nac = 0x293; C.ran = 1; C.tg = 3100; C.selfonly = 1;
    C.pwrcap = 10; C.satguard = 1; C.cwid_min = 10; C.cwid_wpm = 20; C.attended = 1; C.presmin = 15; C.idlemin = 60; C.tot_s = 180; C.txmax_s = 600;
    C.callsph = 60; C.netrun = 10; C.netjit_ms = 360; C.txhang_ms = 1000; C.rfhang_ms = 10000; C.nethang_ms = 3000; C.hear = 1;
    const char *pw = "passw0rd"; int m17listen = 0; double rfcall_at = -1; uint32_t rsrc = 3123456, rdst = 9990; const char *net = "BM";
    for (int i = 6; i < argc; i++) {
        char *v = strchr(argv[i], '='); if (!v) continue; *v++ = 0; const char *k = argv[i];
        if (!strcmp(k, "rfside")) C.rfmode = atoi(v); else if (!strcmp(k, "hhtx")) C.hhtx = atoi(v); else if (!strcmp(k, "hhrx")) C.hhrx = atoi(v);
        else if (!strcmp(k, "rftx")) C.rftx_on = atoi(v); else if (!strcmp(k, "pw")) pw = v; else if (!strcmp(k, "speed")) speed = atof(v);
        else if (!strcmp(k, "m17listen")) m17listen = atoi(v); else if (!strcmp(k, "gate")) g_gate = atoi(v); else if (!strcmp(k, "net")) net = v;
        else if (!strcmp(k, "cwid")) C.cwid_min = atoi(v); else if (!strcmp(k, "tot")) C.tot_s = atoi(v);
        else if (!strcmp(k, "rfcall")) { rfcall_at = atof(v); char *c = strchr(v, ','); if (c) { rsrc = (uint32_t)strtoul(c + 1, &c, 10); if (*c == ',') rdst = (uint32_t)strtoul(c + 1, 0, 10); } }
    }
    AUD = malloc(sizeof(int16_t) * aud_cap);
    static char opts[64] = "";
    if (!strcmp(net, "FDMR")) strcpy(opts, "TS2=91;VOICE=0;"); else if (!strcmp(net, "DMRPLUS")) strcpy(opts, "StartRef=4000;RelinkTime=60;UserLink=1;TS2_1=91;");
    HC.id = 312345601u; HC.call = C.call; HC.rx_hz = HC.tx_hz = rf_hz; HC.power = 1; HC.cc = 1; HC.lat = "34.7300"; HC.lon = "-86.5861"; HC.height = 180;
    HC.loc = "Huntsville"; HC.desc = "BillySpot IC-705"; HC.url = ""; HC.sw = "BillySpot 1.0"; HC.pkg = "B-ICAT"; HC.options = opts; HC.password = pw;
    t_start = now_s();
    if (spot_init(&S, &PL, &C, &HC, 'C', m17listen)) { printf("END state=REFUSED_LOCAL\n"); return 1; }
    spot_power_ack(&S, 1);
    signal(SIGTERM, on_term);
    spot_start(&S);
    double t0 = now_s(); int rf_done = 0;
    while (!stop_req && now_s() - t0 < secs) {
        spot_poll(&S);
        if (!rf_done && rfcall_at >= 0 && now_s() - t0 >= rfcall_at) {
            rf_done = 1;
            struct dv_txparam p = { 1, 0x293, 1, 0, rsrc, rdst, "N0TEST", "ALL", 0, 0 };
            ntf = 0; dv_tx_test_call(mode, &p, mode == DV_MODE_P25 ? 8 : 24, &TF[0], collect, 0);
            static struct dv_mod M; dv_mod_init(&M, mode, ab_out, 0); nab = 0;
            for (int i = 0; i < 2400; i++) ab_out(0, 0);
            for (int i = 0; i < ntf; i++) dv_mod_txframe(&M, &TF[i]);
            dv_mod_flush(&M); for (int i = 0; i < 4800; i++) ab_out(0, 0);
            dv_rx_init(&RR, 24000); RR.enabled = 1 << (mode - 1); RR.sink.frame = rs_frame; RR.sink.call_end = rs_end; RR.voice = &RSV;
            printf("LOG RF call from the handheld %u -> %u\n", rsrc, rdst);
            for (int i = 0; i < nab && !stop_req; i += 240) {           /* in real time, 10 ms at a time       */
                dv_rx_process(&RR, ab + i, nab - i < 240 ? nab - i : 240); spot_poll(&S); usleep((useconds_t)(10000 / speed));
            }
            dv_rx_flush(&RR);
        }
        usleep(5000);
    }
    spot_stop(&S);
    for (double t1 = now_s(); S.L->st == SL_CLOSING && now_s() - t1 < 2.5; ) { spot_poll(&S); usleep(20000); }
    /* the loopback: FRANKEN's receiver on everything transmitted */
    static struct dv_rx R; dv_rx_init(&R, 24000); R.enabled = 1 << (mode - 1); R.voice = &LBV; R.sink.frame = lb_frame;
    int16_t z[2400] = { 0 }; dv_rx_process(&R, z, 2400); dv_rx_process(&R, AUD, (int)naud); dv_rx_process(&R, z, 2400); dv_rx_flush(&R);
    printf("END state=%s links=%u lost=%u keyups=%u cwid=%u tot=%u rf_units=%u net_units=%u gatecalls=%d begins=%d underruns=%u heard=%d refused=%u voice=%d\n",
           sl_state_name(S.L->st), S.L->n_links, S.L->n_lost, S.n_keyups, S.n_cwid, S.n_tot, S.n_rf_units, S.n_net_units, gate_calls, begins,
           underruns, S.n_heard, S.n_sel_refused, nvoice_local);
    for (int i = 0; i < S.n_heard; i++) printf("HEARD dir=%d src=%u dst=%u scall=%s why=%d\n", S.heard[i].dir, S.heard[i].src, S.heard[i].dst, S.heard[i].scall, S.heard[i].why);
    return 0;
}
