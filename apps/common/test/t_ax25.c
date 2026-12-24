/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/ax25.h (AX.25 v2.2, TAPR):
 *   1. calls: parse / format, refusals;
 *   2. frames: the exact bytes of a SABM (address encoding, C bits, extension bit, control byte), build -> parse of
 *      every frame type, digipeater H bits, refusals of broken frames;
 *   3. the state machine, one transition per case (the SDL of appendix C4 as far as the module implements it): the
 *      frame each event sends and the state it leaves;
 *   4. two links over a simulated channel (loss 0 / 10 / 25 %, collisions when both send in the same slot): every byte
 *      arrives once and in order both ways, then DISC / UA; T1 retries to N2 give up when the peer is gone.
 *   gcc -O1 -Wall -o t_ax25 t_ax25.c && ./t_ax25          (exit 1 on a failure; -v prints the channel log) */
#include <stdio.h>
#include <string.h>
#include "../ax25.h"

static int fails, checks, verbose, quiet;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- helpers */
struct side { struct ax25_link L; uint8_t got[20000]; int ngot; int ev[32]; int nev; };
static void on_data(void *u, const uint8_t *p, int n) { struct side *s = u; for (int i = 0; i < n && s->ngot < (int)sizeof s->got; i++) s->got[s->ngot++] = p[i]; }
static void on_ev(void *u, int e) { struct side *s = u; if (s->nev < 32) s->ev[s->nev++] = e; }
static int last_ev(const struct side *s) { return s->nev ? s->ev[s->nev - 1] : 0; }
static void mk(struct side *s, const char *me)
{
    memset(s, 0, sizeof *s); struct ax25_addr a; ax25_call(&a, me); ax25_link_init(&s->L, &a, on_data, on_ev, s);
    s->L.t1_ms = 3000; s->L.n2 = 6;
}
/* one frame out of a link, parsed (0 if none) */
static int out1(struct side *s, struct ax25_frame *f, uint8_t *buf, uint32_t now) { int n = ax25_out(&s->L, buf, AX25_MAXFRAME, now); return n > 0 && ax25_parse(buf, n, f) ? n : 0; }
/* feed a frame built from text fields into a link */
static int feed(struct side *s, const char *src, const char *dst, int cmd, uint8_t ctl, const char *info, uint32_t now)
{
    struct ax25_addr d, a; ax25_call(&d, dst); ax25_call(&a, src);
    uint8_t b[AX25_MAXFRAME]; int il = info ? (int)strlen(info) : 0;
    int n = ax25_build(b, sizeof b, &d, &a, 0, 0, cmd, ctl, info ? AX_PID_NONE : -1, (const uint8_t *)info, il);
    struct ax25_frame f; if (n < 0 || !ax25_parse(b, n, &f)) return -1;
    return ax25_rx(&s->L, &f, now);
}

static void test_calls(void)
{
    struct ax25_addr a; char t[16];
    CHECK(ax25_call(&a, "n0test-15") && !strcmp(a.call, "N0TEST") && a.ssid == 15, "lower case, SSID 15");
    ax25_fmt(t, &a); CHECK(!strcmp(t, "N0TEST-15"), "format %s", t);
    CHECK(ax25_call(&a, "N0BBS") && a.ssid == 0 && (ax25_fmt(t, &a), !strcmp(t, "N0BBS")), "no SSID");
    CHECK(ax25_call(&a, "WIDE1-1*") && a.bit7 == 1, "H marker");
    CHECK(!ax25_call(&a, "N0TESTX"), "7 characters refused");
    CHECK(!ax25_call(&a, "N0T-16"), "SSID 16 refused");
    CHECK(!ax25_call(&a, "N0T-"), "empty SSID refused");
    CHECK(!ax25_call(&a, "N0T-1A"), "SSID garbage refused");
    CHECK(!ax25_call(&a, ""), "empty refused");
    CHECK(!ax25_call(&a, "N0/T"), "/ refused");
}

static void test_frames(void)
{
    struct ax25_addr d, s, v[2]; ax25_call(&d, "N0BBS"); ax25_call(&s, "N0TEST-1");
    uint8_t b[AX25_MAXFRAME];
    int n = ax25_build(b, sizeof b, &d, &s, 0, 0, 1, AX_SABM | AX_PF, -1, 0, 0);
    static const uint8_t want[15] = { 0x9c, 0x60, 0x84, 0x84, 0xa6, 0x40, 0xe0,          /* N0BBS, C=1 (command)  */
                                      0x9c, 0x60, 0xa8, 0x8a, 0xa6, 0xa8, 0x63,          /* N0TEST-1, C=0, last   */
                                      0x3f };                                            /* SABM with P            */
    CHECK(n == 15 && !memcmp(b, want, 15), "SABM bytes (TAPR 3.12 / 4.3.3.1, 6.1.2)");
    struct ax25_frame f;
    CHECK(ax25_parse(b, n, &f) && f.kind == AX_U && f.type == AX_SABM && f.pf && f.cmd == 1 && f.ndigi == 0, "SABM parsed");
    n = ax25_build(b, sizeof b, &d, &s, 0, 0, 0, AX_UA | AX_PF, -1, 0, 0);
    CHECK(b[6] == 0x60 && b[13] == 0xe3, "response: C bit in the source (%02x %02x)", b[6], b[13]);
    CHECK(ax25_parse(b, n, &f) && f.cmd == 0 && f.type == AX_UA, "UA response parsed");
    ax25_call(&v[0], "N0DIG-2*"); ax25_call(&v[1], "WIDE2-1");
    const char *txt = "Hello BBS";
    n = ax25_build(b, sizeof b, &d, &s, v, 2, 1, (uint8_t)(3 << 1 | 5 << 5 | AX_PF), AX_PID_NONE, (const uint8_t *)txt, 9);
    CHECK(ax25_parse(b, n, &f) && f.kind == AX_I && f.ns == 3 && f.nr == 5 && f.pf && f.pid == 0xf0 && f.ilen == 9 && !memcmp(f.info, txt, 9), "I-frame fields");
    CHECK(f.ndigi == 2 && f.digi[0].bit7 == 1 && f.digi[1].bit7 == 0 && f.digi[0].ssid == 2, "digipeaters and H bits");
    char line[160]; ax25_describe(line, &f); CHECK(!strcmp(line, "N0TEST-1>N0BBS,N0DIG-2*,WIDE2-1 I3,5 P"), "describe: %s", line);
    for (int t = 0; t < 4; t++) {
        static const uint8_t S[4] = { AX_RR, AX_RNR, AX_REJ, AX_SREJ };
        n = ax25_build(b, sizeof b, &d, &s, 0, 0, 0, (uint8_t)(S[t] | 6 << 5), -1, 0, 0);
        CHECK(ax25_parse(b, n, &f) && f.kind == AX_S && f.type == S[t] && f.nr == 6 && !f.pf, "S frame %02x", S[t]);
    }
    static const uint8_t U[9] = { AX_SABM, AX_SABME, AX_DISC, AX_DM, AX_UA, AX_FRMR, AX_UI, AX_XID, AX_TEST };
    for (int t = 0; t < 9; t++) {
        n = ax25_build(b, sizeof b, &d, &s, 0, 0, 1, U[t], U[t] == AX_UI ? AX_PID_NONE : -1, 0, 0);
        CHECK(ax25_parse(b, n, &f) && f.kind == AX_U && f.type == U[t], "U frame %02x", U[t]);
    }
    n = ax25_build(b, sizeof b, &d, &s, 0, 0, 1, AX_UI, AX_PID_NONE, (const uint8_t *)"x", 1);
    CHECK(ax25_parse(b, n, &f) && f.type == AX_UI && f.ilen == 1 && f.info[0] == 'x', "UI with text");
    /* refusals */
    uint8_t c[AX25_MAXFRAME]; memcpy(c, b, (size_t)n);
    CHECK(!ax25_parse(c, 14, &f), "too short");
    c[2] |= 1; CHECK(!ax25_parse(c, n, &f), "extension bit inside an address");
    memcpy(c, b, (size_t)n); c[13] &= (uint8_t)~1; CHECK(!ax25_parse(c, n, &f), "address field never ends");
    memcpy(c, b, (size_t)n); c[1] = (uint8_t)('#' << 1); CHECK(!ax25_parse(c, n, &f), "bad character");
    n = ax25_build(b, sizeof b, &d, &s, 0, 0, 0, AX_RR, -1, 0, 0); b[n++] = 'z';
    CHECK(!ax25_parse(b, n, &f), "S frame with info refused");
    uint8_t big[300]; memset(big, 'a', sizeof big);
    CHECK(ax25_build(b, sizeof b, &d, &s, 0, 0, 1, 0, AX_PID_NONE, big, 257) < 0, "info over 256 refused");
}

/* ---- single transitions */
static void test_transitions(void)
{
    struct side A; uint8_t b[AX25_MAXFRAME]; struct ax25_frame f; uint32_t t = 1000;
    mk(&A, "N0TEST");
    /* Disconnected, silent: a SABM to us is not taken and nothing is sent */
    CHECK(feed(&A, "N0CALLR", "N0TEST", 1, AX_SABM | AX_PF, 0, t) == 0 && !out1(&A, &f, b, t) && A.L.state == AXS_DISC, "silent: no answer to SABM");
    A.L.answer = AX25_ANSWER_DM;
    CHECK(feed(&A, "N0X", "N0TEST", 1, AX_SABM | AX_PF, 0, t) == 1 && out1(&A, &f, b, t) && f.type == AX_DM && f.pf && f.cmd == 0, "DM mode: SABM -> DM F");
    A.L.answer = AX25_ANSWER_SILENT;
    /* connect: SABM P, T1 */
    CHECK(ax25_connect(&A.L, "N0BBS-3", "N0DIG", t) == 0 && A.L.state == AXS_AWAIT_CONN, "connect");
    CHECK(out1(&A, &f, b, t) && f.type == AX_SABM && f.pf && f.cmd == 1 && f.ndigi == 1 && f.dst.ssid == 3, "SABM P via N0DIG");
    CHECK(!out1(&A, &f, b, t), "one SABM only");
    CHECK(ax25_connect(&A.L, "N0BBS", "", t) < 0, "second connect refused while busy");
    /* T1 expiry: SABM again, RC counts; a frame from someone else is not ours */
    ax25_tick(&A.L, t + 3000); CHECK(out1(&A, &f, b, t) && f.type == AX_SABM && A.L.rc == 1, "T1: SABM again");
    CHECK(feed(&A, "N0OTHER", "N0TEST", 0, AX_UA | AX_PF, 0, t) == 0, "UA from another station: not this link");
    /* the UA via the digipeater must have H set to count; ours direct */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_UA | AX_PF, 0, t) == 1 && A.L.state == AXS_CONN && last_ev(&A) == AXE_CONNECTED, "UA F -> connected");
    CHECK(A.L.t3_on && !A.L.t1_on, "T3 runs, T1 stopped");
    /* data: I-frames numbered from 0, P clear, T1 starts */
    A.L.paclen = 4; ax25_send(&A.L, (const uint8_t *)"abcdefghij", 10);
    CHECK(out1(&A, &f, b, t) && f.kind == AX_I && f.ns == 0 && f.nr == 0 && f.ilen == 4 && !memcmp(f.info, "abcd", 4), "I0,0 abcd");
    CHECK(out1(&A, &f, b, t) && f.ns == 1 && out1(&A, &f, b, t) && f.ns == 2 && f.ilen == 2, "I1, I2 (2 bytes)");
    CHECK(!out1(&A, &f, b, t) && A.L.t1_on && !A.L.t3_on, "queue empty; T1 on");
    /* RR1: frame 0 acknowledged, T1 restarted */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | 1 << 5, 0, t) == 1 && A.L.va == 1 && A.L.t1_on, "RR1");
    /* REJ1: resend from 1 */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_REJ | 1 << 5, 0, t) == 1 && A.L.vs == 1, "REJ1: V(S) back to 1");
    CHECK(out1(&A, &f, b, t) && f.ns == 1 && !memcmp(f.info, "efgh", 4) && out1(&A, &f, b, t) && f.ns == 2, "I1, I2 again");
    /* incoming I0 in sequence: data up, RR1 owed; out of sequence: REJ once */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, 0 << 1 | 3 << 5, "Hi", t) == 1 && A.ngot == 2 && A.L.va == 3 && !A.L.t1_on, "I0,3 in sequence (acks all three)");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, 2 << 1 | 3 << 5, "lost", t) == 1 && A.ngot == 2, "I2 out of sequence: dropped");
    CHECK(out1(&A, &f, b, t) && f.kind == AX_S && f.type == AX_REJ && f.nr == 1, "REJ1 sent");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, 3 << 1 | 3 << 5, "again", t) == 1 && !out1(&A, &f, b, t), "a second out-of-sequence frame: no second REJ");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, 1 << 1 | 3 << 5 | AX_PF, "ok", t) == 1 && A.ngot == 4, "I1 P in sequence");
    CHECK(out1(&A, &f, b, t) && f.type == AX_RR && f.nr == 2 && f.pf && f.cmd == 0, "RR2 F (answer to P)");
    /* enquiry from the peer: RR P command -> RR F response */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, AX_RR | AX_PF | 3 << 5, 0, t) == 1 && out1(&A, &f, b, t) && f.type == AX_RR && f.pf && f.cmd == 0, "enquiry answered");
    /* RNR: peer busy, no I-frames until RR */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RNR | 3 << 5, 0, t) == 1 && A.L.peer_busy, "RNR: peer busy");
    ax25_send(&A.L, (const uint8_t *)"zz", 2); CHECK(!out1(&A, &f, b, t), "no I-frame while the peer is busy");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | 3 << 5, 0, t) == 1 && out1(&A, &f, b, t) && f.kind == AX_I && f.ns == 3 && f.nr == 2, "RR: I3,2 goes");
    /* T1 expiry in Connected: Timer Recovery, enquiry RR P */
    ax25_tick(&A.L, t + 10000);
    CHECK(A.L.state == AXS_RECOV && out1(&A, &f, b, t) && f.type == AX_RR && f.pf && f.cmd == 1, "T1: recovery, RR P");
    /* the answer RR F (N(R) = 3: frame 3 lost): back to Connected, resend I3 */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | AX_PF | 3 << 5, 0, t) == 1 && A.L.state == AXS_CONN && A.L.vs == 3, "RR F: connected, V(S) = 3");
    CHECK(out1(&A, &f, b, t) && f.kind == AX_I && f.ns == 3, "I3 again");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | 4 << 5, 0, t) == 1 && A.L.va == 4 && !A.L.t1_on && A.L.t3_on, "RR4: all acknowledged, T3");
    /* N(R) out of the window: re-establish with SABM */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | 7 << 5, 0, t) == 1 && A.L.state == AXS_AWAIT_CONN && last_ev(&A) == AXE_RESET, "bad N(R): reset");
    CHECK(out1(&A, &f, b, t) && f.type == AX_SABM, "SABM after the N(R) error");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_UA | AX_PF, 0, t) == 1 && A.L.state == AXS_CONN, "connected again");
    /* T3: idle, enquiry */
    ax25_tick(&A.L, t + 200000); CHECK(A.L.state == AXS_RECOV && out1(&A, &f, b, t) && f.type == AX_RR && f.pf, "T3: enquiry");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_RR | AX_PF | 0 << 5, 0, t) == 1 && A.L.state == AXS_CONN, "answered");
    /* the peer resets with SABM while connected: UA, still connected */
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 1, AX_SABM | AX_PF, 0, t) == 1 && out1(&A, &f, b, t) && f.type == AX_UA && f.pf && A.L.vs == 0, "SABM while connected: UA, reset");
    /* disconnect: DISC P, then UA */
    ax25_disconnect(&A.L, t); CHECK(A.L.state == AXS_AWAIT_REL && out1(&A, &f, b, t) && f.type == AX_DISC && f.pf && f.cmd == 1, "DISC P");
    ax25_tick(&A.L, t + 3000); CHECK(out1(&A, &f, b, t) && f.type == AX_DISC, "T1: DISC again");
    CHECK(feed(&A, "N0BBS-3", "N0TEST", 0, AX_UA | AX_PF, 0, t) == 1 && A.L.state == AXS_DISC && last_ev(&A) == AXE_DISCONNECTED, "UA: disconnected");
    /* refused: DM F to our SABM */
    ax25_connect(&A.L, "N0BBS", "", t); out1(&A, &f, b, t);
    CHECK(feed(&A, "N0BBS", "N0TEST", 0, AX_DM | AX_PF, 0, t) == 1 && A.L.state == AXS_DISC && last_ev(&A) == AXE_REFUSED, "DM: refused");
    /* nobody answers: N2 retries, then give up */
    ax25_connect(&A.L, "N0GONE", "", t); int sabm = 0;
    for (int i = 0; i < 40 && A.L.state != AXS_DISC; i++) { while (out1(&A, &f, b, t)) sabm += f.type == AX_SABM; t += 3000; ax25_tick(&A.L, t); }
    CHECK(A.L.state == AXS_DISC && last_ev(&A) == AXE_TIMEOUT && sabm == 1 + A.L.n2, "N2 = %d: %d SABMs, then timeout", A.L.n2, sabm);
    /* the peer disconnects us */
    ax25_connect(&A.L, "N0BBS", "", t); out1(&A, &f, b, t); feed(&A, "N0BBS", "N0TEST", 0, AX_UA | AX_PF, 0, t);
    CHECK(feed(&A, "N0BBS", "N0TEST", 1, AX_DISC | AX_PF, 0, t) == 1 && A.L.state == AXS_DISC && out1(&A, &f, b, t) && f.type == AX_UA && f.pf, "DISC: UA F, disconnected");
    /* SABME (modulo 128) is refused with DM so the peer falls back to SABM */
    struct side B; mk(&B, "N0PMS"); B.L.answer = AX25_ANSWER_ACCEPT;
    CHECK(feed(&B, "N0X", "N0PMS", 1, AX_SABME | AX_PF, 0, t) == 1 && out1(&B, &f, b, t) && f.type == AX_DM && B.L.state == AXS_DISC, "SABME: DM");
    CHECK(feed(&B, "N0X", "N0PMS", 1, AX_SABM | AX_PF, 0, t) == 1 && B.L.state == AXS_CONN && out1(&B, &f, b, t) && f.type == AX_UA && f.pf, "accept mode: SABM -> UA");
}

/* ---- two links over a lossy channel */
static uint32_t rng = 1;
static int lost(int pct) { rng = rng * 1103515245u + 12345u; return (int)((rng >> 16) % 100) < pct; }
static int run_pair(int loss, int nbytes_a, int nbytes_b, uint32_t seed)
{
    static struct side A, B; mk(&A, "N0TEST"); mk(&B, "N0BBS"); B.L.answer = AX25_ANSWER_ACCEPT;
    A.L.n2 = B.L.n2 = 10;                  /* the module's default: at 25 % loss an enquiry and its answer fail 44 % of the time */
    A.L.k = B.L.k = 4; A.L.paclen = 128; B.L.paclen = 100; rng = seed;
    static uint8_t da[12000], db[12000]; for (int i = 0; i < nbytes_a; i++) da[i] = (uint8_t)(i * 7 + 1); for (int i = 0; i < nbytes_b; i++) db[i] = (uint8_t)(i * 13 + 5);
    uint32_t t = 0; ax25_connect(&A.L, "N0BBS", "", t);
    int sa = 0, sb = 0, phase = 0, frames = 0;
    for (int step = 0; step < 40000; step++, t += 100) {
        struct side *S[2] = { &A, &B }; uint8_t pk[2][8][AX25_MAXFRAME]; int pn[2][8], np[2] = { 0, 0 };
        if (A.L.state == AXS_CONN && sa < nbytes_a) sa += ax25_send(&A.L, da + sa, nbytes_a - sa > 300 ? 300 : nbytes_a - sa);
        /* the answering side sends once it has heard from the caller on the link: a UA lost on the way is followed by
         * the caller's second SABM, which resets the link and drops whatever was outstanding (SDL), as on the air */
        if (B.L.state == AXS_CONN && B.ngot > 0 && sb < nbytes_b) sb += ax25_send(&B.L, db + sb, nbytes_b - sb > 300 ? 300 : nbytes_b - sb);
        if (step % 3 == 0)                    /* a slot every 300 ms; p-persistence 1/2 as the app's channel access */
            for (int k = 0; k < 2; k++) { int n; if (lost(50)) continue; while (np[k] < 8 && (n = ax25_out(&S[k]->L, pk[k][np[k]], AX25_MAXFRAME, t)) > 0) pn[k][np[k]++] = n; }
        int collide = np[0] && np[1];
        for (int k = 0; k < 2; k++) {
            if (np[k]) ax25_sent(&S[k]->L, t);
            for (int i = 0; i < np[k]; i++) {
                frames++;
                int drop = collide || lost(loss);
                struct ax25_frame f; int okp = ax25_parse(pk[k][i], pn[k][i], &f);
                if (verbose > 1 && okp) { char d[160]; ax25_describe(d, &f); printf("    %6u %s %s len %d%s\n", t, k ? "B" : "A", d, f.ilen, drop ? (collide ? " COLLIDED" : " LOST") : ""); }
                if (!drop && okp) ax25_rx(&S[!k]->L, &f, t);
            }
        }
        ax25_tick(&A.L, t); ax25_tick(&B.L, t);
        if (verbose && step % 200 == 0)
            printf("    t=%6u A s%d vs%d va%d vr%d top%d t1%d t3%d q%d b%d | B s%d vs%d va%d vr%d top%d t1%d t3%d q%d b%d | got %d %d\n", t,
                   A.L.state, A.L.vs, A.L.va, A.L.vr, A.L.vtop, A.L.t1_on, A.L.t3_on, A.L.qn, A.L.peer_busy,
                   B.L.state, B.L.vs, B.L.va, B.L.vr, B.L.vtop, B.L.t1_on, B.L.t3_on, B.L.qn, B.L.peer_busy, A.ngot, B.ngot);
        if (phase == 0 && sa == nbytes_a && sb == nbytes_b && A.ngot == nbytes_b && B.ngot == nbytes_a && ax25_idle(&A.L)) { ax25_disconnect(&A.L, t); phase = 1; }
        if (phase == 1 && A.L.state == AXS_DISC) break;
        if (A.L.state == AXS_DISC && phase == 0 && step > 10) break;     /* gave up */
    }
    if (verbose && !quiet) { printf("    A events:"); for (int i = 0; i < A.nev; i++) printf(" %d", A.ev[i]); printf("  B events:"); for (int i = 0; i < B.nev; i++) printf(" %d", B.ev[i]); printf("\n"); }
    int ok = A.ngot == nbytes_b && B.ngot == nbytes_a && !memcmp(A.got, db, (size_t)nbytes_b) && !memcmp(B.got, da, (size_t)nbytes_a);
    CHECK(ok, "loss %d%%: A got %d of %d, B got %d of %d", loss, A.ngot, nbytes_b, B.ngot, nbytes_a);
    CHECK(phase == 1 && A.L.state == AXS_DISC, "loss %d%%: clean disconnect (phase %d, A state %d, B state %d)", loss, phase, A.L.state, B.L.state);
    CHECK(B.L.state == AXS_DISC || loss > 0, "loss 0: the peer is disconnected too");
    if (!quiet) printf("  loss %2d%%: %5d + %5d bytes, %5d frames on the channel, %4u retries, %.0f s\n", loss, nbytes_a, nbytes_b, frames, A.L.retries + B.L.retries, t / 1000.0);
    return ok;
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v") ? 1 : argc > 1 && !strcmp(argv[1], "-vv") ? 2 : 0;
    test_calls(); test_frames(); test_transitions();
    run_pair(0, 3000, 1500, 7);
    run_pair(10, 5000, 2500, 11);
    run_pair(25, 4000, 4000, 99);
    for (uint32_t s = 1; s <= 300; s++) { int c = fails; quiet = 1; run_pair(5 + (int)(s % 4) * 6, 2000 + (int)(s % 5) * 700, 900 + (int)(s % 3) * 500, s * 7919); quiet = 0; if (fails != c) { printf("  seed %u failed\n", s); break; } }
    printf("  300 more runs, loss 5-23 %%: %s\n", fails ? "FAILED" : "all clean");
    printf("t_ax25: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
