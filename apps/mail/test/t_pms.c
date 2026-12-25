/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of MAIL's answering mailbox (apps/mail/pms.h) against a simulated peer: a second AX.25 link (apps/common/
 * ax25.h, as a caller's TNC would run it) over a simulated 1200 Bd channel (air time per frame, optional loss), with
 * the mail store (apps/common/mailstore.h) on files in a folder. N0 calls only. Cases:
 *   the exact UA bytes; connect + banner; S (subject, text, /EX and Ctrl-Z), L, R n, K n; what a caller may not see
 *   (the owner's other mail, mail for others); delivery of mail left for the caller (outbox -> SENT); the 2 KB and
 *   20-message limits; no forwarding; B and the disconnect; digipeater T1; a lossy channel (retries, the session still
 *   whole); the peer gone (T1 / N2 -> timeout); the 3-minute idle limit; disarmed (gates closed): silence, the frame
 *   left for MAIL's v1 "connect attempt"; a gate closing after the connect: dropped, nothing transmitted.
 *   gcc -O1 -Wall -I../../common -o t_pms t_pms.c && ./t_pms DIR       (DIR: an empty folder for the store; exit 1 on a failure) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../pms.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the card (files in DIR) */
static const char *DIR_; static FILE *fh[4];
static void path(char *o, const char *n) { strcpy(o, DIR_); strcat(o, "/"); o += strlen(o); for (; *n; n++) *o++ = *n == '\\' ? '_' : *n; *o = 0; }
static int h_open(const char *n, int mode) { char p[512]; path(p, n); int fd = 0; while (fd < 4 && fh[fd]) fd++; if (fd == 4) return -2; fh[fd] = fopen(p, mode == 0 ? "rb" : mode == 1 ? "wb" : "ab"); return fh[fd] ? fd : -3; }
static int h_read(int fd, void *b, uint32_t n) { return (int)fread(b, 1, n, fh[fd]); }
static int h_write(int fd, const void *b, uint32_t n) { return (int)fwrite(b, 1, n, fh[fd]); }
static int h_close(int fd) { fclose(fh[fd]); fh[fd] = 0; return 0; }
static int h_seek(int fd, uint32_t off) { return fseek(fh[fd], (long)off, SEEK_SET) ? -3 : 0; }
static const struct ms_io IO = { h_open, h_read, h_write, h_close, h_seek };
static uint8_t scratch[1024];

/* ---------------------------------------------------------------- the station (MAIL's side) and the log */
static struct ms_store MS; static struct pms P; static struct ax25_link PL; static char PW[6144];
static char LOG[8192]; static int nlog;
static void c_log(void *u, const char *l) { (void)u; int n = (int)strlen(l); if (nlog + n + 2 < (int)sizeof LOG) { memcpy(LOG + nlog, l, n); nlog += n; LOG[nlog++] = '\n'; LOG[nlog] = 0; } }
static uint32_t midn;
static void c_stamp(void *u, char mid[13], char date[20]) { (void)u; b2f_mid(mid, ++midn * 2654435761u); strcpy(date, "2026/12/25 03:10"); }
static const struct pms_cb CB = { c_log, c_stamp, 0 };
static void station(int reopen)
{
    if (reopen) { char p[600]; for (int i = 0; i < 2; i++) { path(p, MS_FILE[i]); unlink(p); } }
    memset(&MS, 0, sizeof MS); ms_open(&MS, &IO, scratch, sizeof scratch);
    struct ax25_addr me; ax25_call(&me, "N0TEST-1");
    pms_init(&P, &PL, PW, sizeof PW, &me, "N0TEST", &MS, &CB); pms_config(&P, 3000, 6, 128, 4); pms_arm(&P, 1);
    nlog = 0; LOG[0] = 0;
}
static int add_msg(char folder, int flags, const char *from, const char *to, const char *subj, const char *body)
{
    static char m[4096]; char mid[13]; b2f_mid(mid, ++midn * 40503u);
    int n = b2f_msg_build(m, sizeof m, mid, "2026/12/24 20:00", from, to, subj, from, body, (int)strlen(body));
    return ms_add(&MS, folder, flags, (const uint8_t *)m, (uint32_t)n);
}

/* ---------------------------------------------------------------- the peer and the channel */
struct peer { struct ax25_link L; char got[16384]; int ngot; int ev[16]; int nev; };
static struct peer Q;
static void q_data(void *u, const uint8_t *p, int n) { struct peer *q = u; for (int i = 0; i < n && q->ngot < (int)sizeof q->got - 1; i++) q->got[q->ngot++] = (char)p[i]; q->got[q->ngot] = 0; }
static void q_ev(void *u, int e) { struct peer *q = u; if (q->nev < 16) q->ev[q->nev++] = e; }
static void peer_init(const char *call) { memset(&Q, 0, sizeof Q); struct ax25_addr a; ax25_call(&a, call); ax25_link_init(&Q.L, &a, q_data, q_ev, &Q); Q.L.t1_ms = 3000; Q.L.n2 = 6; }
static uint32_t now = 1000, rng = 99; static int loss, gate_closed, peer_gone, frames_on_air, refused;
static int lost(void) { if (!loss) return 0; rng = rng * 1103515245u + 12345u; return (int)((rng >> 16) % 100) < loss; }
static uint8_t last_pms[AX25_MAXFRAME]; static int last_pms_n;
/* one transmission of a link (what MAIL's link_service does): every frame it has, then T1 from the end */
static void send_all(struct ax25_link *from, int from_pms)
{
    uint8_t b[AX25_MAXFRAME]; int n, k = 0; uint32_t air = 300;            /* TX delay                              */
    if (from_pms && gate_closed) { refused++; pms_tx_refused(&P, 2); return; }
    while (k < 8 && (n = ax25_out(from, b, sizeof b, now)) > 0) {
        k++; air += (uint32_t)(n + 4) * 8u * 1000u / 1200u + 1;
        if (from_pms) { frames_on_air++; memcpy(last_pms, b, (size_t)n); last_pms_n = n; }
        struct ax25_frame f; if (!ax25_parse(b, n, &f)) { CHECK(0, "bad frame on air"); continue; }
        if (lost()) continue;
        if (from_pms) { if (!peer_gone) ax25_rx(&Q.L, &f, now); }
        else pms_rx(&P, &f, now);
    }
    now += air; ax25_sent(from, now);
}
static void run(uint32_t ms)
{
    for (uint32_t end = now + ms; (int32_t)(now - end) < 0; ) {
        now += 100;
        pms_tick(&P, now); if (!peer_gone) ax25_tick(&Q.L, now);
        if (ax25_pending(P.L)) send_all(P.L, 1);
        if (!peer_gone && ax25_pending(&Q.L)) send_all(&Q.L, 0);
    }
}
static void type(const char *s) { ax25_send(&Q.L, (const uint8_t *)s, (int)strlen(s)); }
static void clear_got(void) { Q.ngot = 0; Q.got[0] = 0; }
static int has(const char *s) { return strstr(Q.got, s) != 0; }
static int connect_peer(const char *call)
{
    peer_init(call); clear_got(); ax25_connect(&Q.L, "N0TEST-1", "", now); run(8000);
    return Q.L.state == AXS_CONN;
}

/* ---------------------------------------------------------------- cases */
static void t_ua_bytes(void)
{
    station(1);
    struct ax25_addr d, s; ax25_call(&d, "N0TEST-1"); ax25_call(&s, "N0ABC-3");
    uint8_t b[AX25_MAXFRAME]; int n = ax25_build(b, sizeof b, &d, &s, 0, 0, 1, AX_SABM | AX_PF, -1, 0, 0);
    struct ax25_frame f; ax25_parse(b, n, &f);
    CHECK(pms_rx(&P, &f, now) == 1 && P.L->state == AXS_CONN && P.st == PMS_CMD, "armed: SABM taken, session open");
    n = ax25_out(P.L, b, sizeof b, now);
    static const uint8_t want[15] = { 0x9c, 0x60, 0x82, 0x84, 0x86, 0x40, 0x66,       /* N0ABC-3, C bit 0 (response)  */
                                      0x9c, 0x60, 0xa8, 0x8a, 0xa6, 0xa8, 0xe3,       /* N0TEST-1, C bit 1, last addr */
                                      0x73 };                                          /* UA with F                     */
    CHECK(n == 15 && !memcmp(b, want, 15), "UA bytes (n %d): %02x %02x .. %02x", n, b[0], b[6], b[14]);
    n = ax25_out(P.L, b, sizeof b, now); ax25_parse(b, n, &f);
    if (n <= 16) printf("  second frame: n %d state %d qn %d vs %d va %d\n", n, P.L->state, P.L->qn, P.L->vs, P.L->va);
    CHECK(n > 16 && f.kind == AX_I && f.ns == 0 && f.nr == 0 && f.cmd == 1 && f.pid == AX_PID_NONE, "then the banner as I0,0 (pid F0)");
    CHECK(f.ilen > 20 && !memcmp(f.info, "[BICAT-1.1-PMS]\r", 16), "banner starts with the SID line");
    CHECK(strstr(LOG, "PMS N0ABC-3 connected") != 0, "connect logged: %s", LOG);
}
static void t_uninitialised(void)       /* MAIL before the mailbox has a link (role 0): emulator fault 2026-12-25 */
{
    struct pms z; memset(&z, 0, sizeof z);
    pms_arm(&z, 0); pms_arm(&z, 1);
    struct ax25_frame f; memset(&f, 0, sizeof f);
    CHECK(!z.armed && !pms_busy(&z) && pms_rx(&z, &f, now) == 0, "no link yet: arming, busy and rx are safe no-ops");
    pms_tick(&z, now); pms_tx_refused(&z, 2);
}
static void t_disarmed(void)
{
    station(1); pms_arm(&P, 0); peer_init("N0ABC"); frames_on_air = 0;
    ax25_connect(&Q.L, "N0TEST-1", "", now);
    uint8_t b[64]; int n = ax25_out(&Q.L, b, sizeof b, now); struct ax25_frame f; ax25_parse(b, n, &f);
    CHECK(pms_rx(&P, &f, now) == 0, "disarmed: the SABM is not taken (MAIL stores it as a connect attempt)");
    CHECK(!ax25_pending(P.L) && P.L->state == AXS_DISC, "disarmed: nothing to send");
    ax25_sent(&Q.L, now); run(30000);
    CHECK(frames_on_air == 0 && Q.L.state == AXS_DISC && Q.nev && Q.ev[Q.nev - 1] == AXE_TIMEOUT, "disarmed: 0 frames on air in 30 s, the caller times out");
    CHECK(nlog == 0, "disarmed: nothing logged by the mailbox");
}
static void t_session(void)
{
    station(1);
    int own_in = add_msg('I', MS_READ, "N0BBS", "N0TEST", "Owner's own mail", "private");
    int for_abc = add_msg('O', MS_READ, "N0TEST", "N0ABC", "For you, N0ABC", "Pick-up text for N0ABC.");
    int for_xyz = add_msg('O', MS_READ, "N0TEST", "N0XYZ", "For N0XYZ", "Not yours.");
    int wl = add_msg('O', MS_READ, "N0TEST", "n0abc@example.com", "Winlink mail", "e-mail, not packet");
    CHECK(connect_peer("N0ABC-3"), "connected (state %d)", Q.L.state);
    CHECK(has("[BICAT-1.1-PMS]") && has("N0TEST personal mailbox") && has("Hello N0ABC-3. 1 message for you, 0 from you, room for 20 more.") && has("N0TEST-1>"),
          "banner: %s", Q.got);
    clear_got(); type("S\r"); run(6000); CHECK(has("Subject:"), "S asks the subject: %s", Q.got);
    clear_got(); type("Hello from N0ABC\r"); run(6000); CHECK(has("End with /EX or Ctrl-Z"), "then the text");
    clear_got(); type("Line one.\rLine two.\r/EX\r"); run(9000);
    CHECK(has("Message stored as "), "stored: %s", Q.got);
    int sid = 0; { const char *p = strstr(Q.got, "stored as "); if (p) sid = atoi(p + 10); }
    struct ms_ent *e = ms_get(&MS, sid);
    CHECK(e && e->folder == 'I' && (e->flags & MS_PKT) && !(e->flags & MS_READ) && !strcmp(e->from, "N0ABC-3") && !strcmp(e->subj, "Hello from N0ABC"), "store entry");
    { static char m[4096]; int n = e ? ms_read(&MS, sid, 0, (uint8_t *)m, sizeof m) : 0; m[n > 0 ? n : 0] = 0; char to[16];
      CHECK(n > 0 && strstr(m, "Line one.\r\nLine two.\r\n") && b2f_hdr(m, n, "To", to, sizeof to) && !strcmp(to, "N0TEST"), "message text and To: N0TEST"); }
    clear_got(); type("L\r"); run(8000);
    char t[16]; sprintf(t, "%d ", for_abc);
    CHECK(has("Msg#") && has("For you, N0ABC") && has("Hello from N0ABC"), "L lists theirs: %s", Q.got);
    CHECK(!has("Owner's own mail") && !has("For N0XYZ") && !has("Winlink mail"), "L hides the owner's other mail");
    clear_got(); sprintf(t, "R %d\r", own_in); type(t); run(6000); CHECK(has("No such message for you."), "R of the owner's mail refused");
    clear_got(); sprintf(t, "R %d\r", for_xyz); type(t); run(6000); CHECK(has("No such message for you."), "R of N0XYZ's mail refused");
    clear_got(); sprintf(t, "r %d\r", for_abc); type(t); run(9000);
    CHECK(has("From: N0TEST") && has("Subject: For you, N0ABC") && has("Pick-up text for N0ABC.") && has("*** end"), "R reads it: %s", Q.got);
    e = ms_get(&MS, for_abc); CHECK(e && e->folder == 'S', "read mail left for the caller moves to SENT (delivered)");
    CHECK(ms_get(&MS, wl)->folder == 'O' && ms_get(&MS, for_xyz)->folder == 'O', "the others stay in the outbox");
    clear_got(); sprintf(t, "K %d\r", own_in); type(t); run(6000); CHECK(has("only messages you left"), "K of the owner's mail refused");
    clear_got(); sprintf(t, "K %d\r", sid); type(t); run(6000); CHECK(has("killed") && (ms_get(&MS, sid)->flags & MS_DEL), "K of their own");
    clear_got(); type("S N0XYZ\r"); run(6000); CHECK(has("No forwarding"), "S to another call refused");
    clear_got(); type("SP N0TEST\r"); run(5000); CHECK(has("Subject:"), "SP N0TEST accepted");
    clear_got(); type("Ctrl-Z test\rOne line\x1a"); run(9000); CHECK(has("Message stored as "), "Ctrl-Z ends the text: %s", Q.got);
    clear_got(); type("X\r?\r"); run(8000); CHECK(has("Unknown command") && has("L list"), "unknown command, help");
    clear_got(); type("B\r"); run(15000);
    CHECK(has("73 de N0TEST") && Q.L.state == AXS_DISC && P.L->state == AXS_DISC && P.st == PMS_IDLE, "B: 73, then disconnected (%d / %d)", Q.L.state, P.L->state);
    CHECK(strstr(LOG, "stored") && strstr(LOG, "read (delivered)") && strstr(LOG, "killed") && strstr(LOG, "disconnected: bye"), "the session in the log:\n%s", LOG);
    CHECK(!strstr(LOG, "Line one") && !strstr(LOG, "Pick-up text"), "no message text in the log");
}
static void t_limits(void)
{
    station(1);
    for (int i = 0; i < PMS_PER_SENDER - 1; i++) add_msg('I', MS_PKT, "N0ABC", "N0TEST", "old", "x");
    CHECK(connect_peer("N0ABC"), "connected");
    CHECK(has("19 from you, room for 1 more"), "banner counts: %s", Q.got);
    clear_got(); type("S\rbig\r"); run(9000);
    static char big[2200]; for (int i = 0; i < 2100; i++) big[i] = (char)('a' + i % 26);
    for (int i = 60; i < 2100; i += 61) big[i] = '\r';
    big[2099] = '\r'; big[2100] = 0; for (int i = 0; i < 2100; i += 500) { char c = big[i + 500 < 2100 ? i + 500 : 2100]; big[i + 500 < 2100 ? i + 500 : 2100] = 0; type(big + i); big[i + 500 < 2100 ? i + 500 : 2100] = c; run(20000); }
    type("/EX\r"); run(20000);
    if (!has("message too long")) printf("  dbg P st %d pst %d bn %d over %d qn %d vs %d va %d | Q st %d qn %d vs %d va %d ngot %d\n", P.L->state, P.st, P.bn, P.over, P.L->qn, P.L->vs, P.L->va, Q.L.state, Q.L.qn, Q.L.vs, Q.L.va, Q.ngot);
    CHECK(has("message too long") && pms__count_from(&P) == 19, "over 2 KB: not stored: %.80s", Q.got + (Q.ngot > 80 ? Q.ngot - 80 : 0));
    clear_got(); type("S\rlast\rok\r/EX\r"); run(15000); CHECK(has("stored as"), "the 20th is stored");
    clear_got(); type("S\r"); run(6000); CHECK(has("20 messages here already"), "the 21st refused: %s", Q.got);
    type("B\r"); run(15000);
}
static void t_digi_t1(void)
{
    station(1);
    struct ax25_addr d, s, v; ax25_call(&d, "N0TEST-1"); ax25_call(&s, "N0ABC"); ax25_call(&v, "N0DIG"); v.bit7 = 1;
    uint8_t b[80]; int n = ax25_build(b, sizeof b, &d, &s, &v, 1, 1, AX_SABM | AX_PF, -1, 0, 0);
    struct ax25_frame f; ax25_parse(b, n, &f);
    CHECK(pms_rx(&P, &f, now) == 1 && P.L->t1_ms == 9000 && P.L->npath == 1, "via one digipeater: T1 3 s x 3 = %u, path %d", P.L->t1_ms, P.L->npath);
    n = ax25_out(P.L, b, sizeof b, now); ax25_parse(b, n, &f);
    CHECK(f.ndigi == 1 && !strcmp(f.digi[0].call, "N0DIG") && !f.digi[0].bit7, "the UA goes back through N0DIG");
    v.bit7 = 0; n = ax25_build(b, sizeof b, &d, &s, &v, 1, 1, AX_SABM | AX_PF, -1, 0, 0); ax25_parse(b, n, &f);
    station(1); CHECK(pms_rx(&P, &f, now) == 0 || P.L->state == AXS_DISC, "a SABM not yet digipeated is not ours yet");
}
static void t_lossy(void)
{
    for (int pass = 0; pass < 6; pass++) {
        station(1); loss = 20; rng = 1234u + (uint32_t)pass * 77u;
        int ok = connect_peer("N0ABC-7");
        if (!ok) { run(20000); ok = Q.L.state == AXS_CONN; }
        CHECK(ok, "lossy %d: connected after retries (%u)", pass, P.L->retries);
        clear_got(); type("S\rLossy\rThe quick brown fox jumps over the lazy dog 0123456789.\rSecond line.\r/EX\r"); run(60000);
        int n = pms__count_from(&P);
        CHECK(n == 1, "lossy %d: the message stored once (%d), retries %u / %u", pass, n, P.L->retries, Q.L.retries);
        clear_got(); type("L\r"); run(30000); CHECK(has("Lossy"), "lossy %d: L after retries", pass);
        type("B\r"); run(60000);
        CHECK(P.L->state == AXS_DISC, "lossy %d: ends disconnected", pass);
        loss = 0;
    }
}
static void t_gone_idle(void)
{
    station(1); CHECK(connect_peer("N0ABC"), "connected");
    peer_gone = 1; pms__out(&P, "text the caller never acknowledges\r"); run(60000);
    CHECK(P.L->state == AXS_DISC && P.st == PMS_IDLE && strstr(LOG, "no answer (N2 retries)"), "peer gone: T1 x N2, then the session ends (%d)\n%s", P.L->state, LOG);
    peer_gone = 0;
    station(1); CHECK(connect_peer("N0ABC"), "connected");
    clear_got(); run(PMS_IDLE_MS + 20000);
    CHECK(has("idle for 3 minutes") && P.L->state == AXS_DISC && strstr(LOG, "disconnected: idle timeout"), "idle 3 min: told, then disconnected (%d)", P.L->state);
    station(1); CHECK(connect_peer("N0ABC"), "connected");
    for (int i = 0; i < 4; i++) { type("?\r"); run(60000); }
    CHECK(P.L->state == AXS_CONN, "4 commands a minute apart: not idle");
    type("B\r"); run(15000);
}
static void t_gate_closes(void)
{
    station(1); peer_init("N0ABC"); frames_on_air = 0; refused = 0; gate_closed = 1;
    ax25_connect(&Q.L, "N0TEST-1", "", now); run(4000);
    CHECK(refused >= 1 && frames_on_air == 0, "gate closed after arming: the UA is refused, 0 frames on air (%d)", frames_on_air);
    CHECK(P.L->state == AXS_DISC && P.st == PMS_IDLE && strstr(LOG, "transmit refused"), "the half-open session is dropped");
    pms_arm(&P, 0); run(30000);
    CHECK(frames_on_air == 0, "and nothing later either");
    gate_closed = 0;
}
int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: t_pms DIR\n"); return 2; }
    DIR_ = argv[1];
    t_uninitialised(); t_ua_bytes(); t_disarmed(); t_session(); t_limits(); t_digi_t1(); t_lossy(); t_gone_idle(); t_gate_closes();
    printf("t_pms: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
