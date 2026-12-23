/* aprsis.h: TNC2 -> AX.25 (Task 2) and the client state machine against a fake transport (Task 3). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../aprs_parse.h"
#if __has_include("../../../bicat/sdk/icap.h")       /* third-party SDK header: not in the public tree */
#include "../../../bicat/sdk/icap.h"                 /* ICAP_E_*: aprsis.h checks its AIS_E_* against them */
#endif
#include "../aprsis.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int conv(const char *l, uint8_t *f, int fn) { return ais_to_ax25(l, (int)strlen(l), f, fn); }

static void test_ax25(void)
{
    uint8_t f[300]; struct aprs_pkt k; const char *l; int n;
    l = "N5ABC-9>APRS,TCPIP*,qAC,T2TEST:!3443.80N/08635.16W>hello";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k), "valid line parses");
    CHECK(!strcmp(k.src.c, "N5ABC-9") && !strcmp(k.dst.c, "APRS"), "src %s dst %s", k.src.c, k.dst.c);
    CHECK(k.nvia == 1 && !strcmp(k.via[0].c, "IS") && k.heard == 0, "one via IS*, heard via it");
    CHECK(k.has_pos && k.lat == 34730000, "position %d", (int)k.lat);
    l = "TOOLONGCALL>APRS:>x";           CHECK(conv(l, f, sizeof f) == 0, "7-char call refused");
    l = "n5abc>APRS:>x";                 CHECK(conv(l, f, sizeof f) == 0, "lower case refused");
    l = "N5ABC-16>APRS:>x";              CHECK(conv(l, f, sizeof f) == 0, "SSID 16 refused");
    l = "N5ABC>APRS";                    CHECK(conv(l, f, sizeof f) == 0, "no colon refused");
    l = "N5ABC>APRS:";                   CHECK(conv(l, f, sizeof f) == 0, "empty info refused");
    l = "N5ABC>APRS:>x";                 CHECK(conv(l, f, 24) == 0, "frame buffer too small");
    /* SSID rule as igate.h: 1..15 without leading zero, "-0" tolerated */
    l = "N5ABC-01>APRS:>x";              CHECK(conv(l, f, sizeof f) == 0, "SSID -01 refused");
    l = "N5ABC->APRS:>x";                CHECK(conv(l, f, sizeof f) == 0, "empty SSID refused");
    l = "N5ABC-00>APRS:>x";              CHECK(conv(l, f, sizeof f) == 0, "SSID -00 refused");
    l = "N5ABC-1X>APRS:>x";              CHECK(conv(l, f, sizeof f) == 0, "SSID -1X refused");
    l = "N5ABC-0>APRS:>x";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && !strcmp(k.src.c, "N5ABC"), "-0 parses as no SSID (%s)", k.src.c);
    l = "N5ABC-15>APRS:>x";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && !strcmp(k.src.c, "N5ABC-15"), "SSID 15 ok");
    /* info length: 256 max */
    char big[400]; int m = 0; memcpy(big, "N5ABC>APRS:", 11); m = 11;
    for (int i = 0; i < 256; i++) big[m++] = 'a';
    big[m] = 0;
    n = conv(big, f, sizeof f);
    CHECK(n == 23 + 256, "256-byte info ok (%d)", n);
    big[m++] = 'a';
    big[m] = 0;
    CHECK(conv(big, f, sizeof f) == 0, "257-byte info refused");
    /* destination with SSID */
    l = "N5ABC>APRS-1:>x";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && !strcmp(k.dst.c, "APRS-1"), "dst SSID (%s)", k.dst.c);
    /* ':' before any '>' */
    l = "N5:ABC>APRS:>x";                CHECK(conv(l, f, sizeof f) == 0, "colon before > refused");
    /* IS path with qAR etc. dropped */
    l = "N5ABC>APRS,WIDE1*,WIDE2-1,qAR,N0TEST-10:>x";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && k.nvia == 1 && !strcmp(k.via[0].c, "IS") && k.heard == 0, "path dropped, via IS only");
    l = "A>B>C:x";                       CHECK(conv(l, f, sizeof f) == 0, "second > in dst refused");
    l = "X>:x";                          CHECK(conv(l, f, sizeof f) == 0, "empty dst refused");
    l = "X>,P:x";                        CHECK(conv(l, f, sizeof f) == 0, "empty dst before path refused");
    CHECK(ais_to_ax25("X>Y:x", 0, f, sizeof f) == 0, "n = 0 refused");
    CHECK(ais_to_ax25("X>Y:x", -1, f, sizeof f) == 0, "n = -1 refused");
    /* info with colons stays whole */
    l = "N5ABC>APRS::N0TEST   :hi{1";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && k.infolen == 15 && !memcmp(k.info, ":N0TEST   :hi{1", 15), "info keeps colons (%d)", k.infolen);
    l = "N5ABC>APRS,TCPIP*:>a:b>c";
    n = conv(l, f, sizeof f);
    CHECK(n > 0 && aprs_parse(f, n, &k) && k.infolen == 6 && !memcmp(k.info, ">a:b>c", 6), "info with > and :");
}

/* ---- fake transport: one connection; what the client sends is kept in SENT, what it should receive in RXQ ---- */
static int f_status = 0, f_open_ret = 0, f_opens, f_closes, f_open_flags = -1; static uint32_t f_open_to;
static char SENT[4096]; static int sentn; static char RXQ[4096]; static int rxq, rxr; static int f_peer_closed, f_send_fail, f_recv_neg;
static int fs_status(void) { return f_status; }
static int fs_open(const char *h, uint32_t p, uint32_t fl, uint32_t to) { (void)h; (void)p; f_opens++; f_open_flags = (int)fl; f_open_to = to; return f_open_ret; }
static int fs_send(int h, const void *b, uint32_t n, uint32_t to) { (void)h; (void)to; if (f_send_fail) return -11; memcpy(SENT + sentn, b, n); sentn += (int)n; SENT[sentn] = 0; return (int)n; }
static int fs_recv(int h, void *b, uint32_t n, uint32_t to)
{
    (void)to; if (h < 0) { f_recv_neg++; return -11; } if (rxr == rxq) return f_peer_closed ? 0 : -12;   /* icap.h: 0 closed, ICAP_E_TIMEOUT nothing */
    int k = rxq - rxr; if (k > (int)n) k = (int)n; if (k > 37) k = 37;   /* odd chunk size: lines split across reads */
    memcpy(b, RXQ + rxr, (size_t)k); rxr += k; return k;
}
static int fs_close(int h) { (void)h; f_closes++; return 0; }
static const struct ais_io FIO = { fs_status, fs_open, fs_send, fs_recv, fs_close };
static void srv(const char *s) { int n = (int)strlen(s); memcpy(RXQ + rxq, s, (size_t)n); rxq += n; }
static char GOT[8][200]; static int ngot;
static void on_line(void *u, const char *l, int n) { (void)u; if (ngot < 8) { memcpy(GOT[ngot], l, (size_t)n); GOT[ngot][n] = 0; } ngot++; }

static int cb_mode; static struct ais *cb_a;
static void on_line_re(void *u, const char *l, int n)
{
    (void)u; (void)l; (void)n;
    if (cb_mode == 1) ais_send(cb_a, "x\r\n", 3); else if (cb_mode == 2) ais_enable(cb_a, 0, 0);
}
static void test_reentrancy(void)
{
    static struct ais d; char st[64];
    f_open_ret = 0; f_peer_closed = 0; f_send_fail = 0; rxq = rxr = 0; sentn = 0; SENT[0] = 0; cb_a = &d;
    ais_config(&d, &FIO, "10.1.2.3", "N0TEST-10", "12345", 25); ais_enable(&d, 1, 0);
    ais_tick(&d, 1000, 1, 34730000, -86586000, on_line_re, 0);
    /* callback sends while the transport fails: client drops cleanly */
    cb_mode = 1; f_send_fail = 1; f_recv_neg = 0;
    srv("A>B:>1\r\nC>D:>2\r\n"); ais_tick(&d, 2000, 1, 34730000, -86586000, on_line_re, 0);
    CHECK(d.st == AIS_WAIT && d.rxn == 0, "callback send failure: st %d rxn %d", d.st, d.rxn);
    CHECK(f_recv_neg == 0, "no recv on a closed handle: %d", f_recv_neg);
    ais_status(&d, 2000, 0, st); CHECK(!strcmp(st, "IS closed, retry 30s"), "backoff from now: %s", st);
    /* callback disables */
    f_send_fail = 0; cb_mode = 2; rxq = rxr = 0; ais_enable(&d, 0, 5000); ais_enable(&d, 1, 5000);
    ais_tick(&d, 5000, 1, 34730000, -86586000, on_line_re, 0);
    srv("A>B:>1\r\nC>D:>2\r\n"); f_recv_neg = 0; ais_tick(&d, 6000, 1, 34730000, -86586000, on_line_re, 0);
    CHECK(d.st == AIS_OFF && f_recv_neg == 0, "disable in callback: st %d", d.st);
    /* send failure outside a data tick uses the tick's time, not the stale t_rx */
    cb_mode = 0; rxq = rxr = 0; ais_config(&d, &FIO, "10.1.2.3", "N0TEST-10", "12345", 25); ais_enable(&d, 1, 10000);
    ais_tick(&d, 10000, 1, 34730000, -86586000, on_line_re, 0);
    ais_tick(&d, 60000, 1, 34730000, -86586000, on_line_re, 0);       /* 50 s silent: t_rx is 10000 */
    f_send_fail = 1; CHECK(ais_send(&d, "x\r\n", 3) == -1, "send fails");
    ais_status(&d, 60000, 0, st); CHECK(!strcmp(st, "IS closed, retry 30s"), "full backoff after late send failure: %s", st);
    { int o = f_opens; ais_tick(&d, 60001, 1, 34730000, -86586000, on_line_re, 0); CHECK(f_opens == o, "no reconnect 1 ms later"); }
    f_send_fail = 0;
}

static void test_client(void)
{
    static struct ais a; char st[64];
    ais_config(&a, &FIO, "rotate.aprs2.net:14580", "N0TEST-10", "12345", 50);
    CHECK(!strcmp(a.host, "rotate.aprs2.net") && a.port == 14580, "server parsed: %s %u", a.host, (unsigned)a.port);
    ais_status(&a, 0, 0, st); CHECK(!strcmp(st, "IS off"), "status off: %s", st);
    ais_enable(&a, 1, 0);
    ais_tick(&a, 0, 0, 0, 0, on_line, 0);                       /* no position yet */
    ais_status(&a, 0, 0, st); CHECK(!strcmp(st, "IS no position"), "status: %s", st);
    CHECK(f_opens == 0, "no connect without a position");
    ais_tick(&a, 30000, 1, 34730000, -86586000, on_line, 0);     /* position: connect + login */
    CHECK(f_opens == 1 && f_open_flags == 0 && f_open_to == AIS_OPEN_MS, "one plain TCP open, AIS_OPEN_MS (800 ms)");
    CHECK(!strcmp(SENT, "user N0TEST-10 pass 12345 vers " AIS_VERS " filter r/34.730/-86.586/50\r\n"), "login: %s", SENT);
    srv("# aprsc 2.1.4-g408ed49\r\n# logresp N0TEST-10 verified, server T2TEST\r\n");
    srv("N5ABC-9>APRS,TCPIP*,qAC,T2TEST:>hello\r\nW1AW>APRS,TCPIP*:>second\n");
    for (uint32_t i = 0; i < 4; i++) ais_tick(&a, 31000 + i, 1, 34730000, -86586000, on_line, 0);   /* 37-byte reads */
    CHECK(a.verified == 1, "verified after logresp");
    CHECK(ngot == 2 && !strcmp(GOT[0], "N5ABC-9>APRS,TCPIP*,qAC,T2TEST:>hello") && !strcmp(GOT[1], "W1AW>APRS,TCPIP*:>second"),
          "two packet lines, # lines not passed: %d [%s]", ngot, GOT[0]);
    ais_status(&a, 31000, 7, st); CHECK(!strcmp(st, "IS up 0m rx 2 gated 7"), "status up: %s", st);
    /* moved 20 km north (> 50/4 km): one #filter line */
    sentn = 0; SENT[0] = 0;
    ais_tick(&a, 32000, 1, 34910000, -86586000, on_line, 0);
    CHECK(!strcmp(SENT, "#filter r/34.910/-86.586/50\r\n"), "filter re-sent: %s", SENT);
    sentn = 0; SENT[0] = 0;
    ais_tick(&a, 33000, 1, 34920000, -86586000, on_line, 0);
    CHECK(sentn == 0, "1 km more: no new filter");
    /* send a gated line */
    CHECK(ais_send(&a, "X>Y,qAR,N0TEST-10:>z\r\n", 22) == 0 && !strcmp(SENT, "X>Y,qAR,N0TEST-10:>z\r\n"), "send");
    /* watchdog: 90 s of silence -> closed, retry after 30 s */
    uint32_t w = a.t_rx;                                          /* the last time data arrived */
    ais_tick(&a, w + 89999, 1, 34920000, -86586000, on_line, 0); CHECK(a.st == AIS_UP, "89.9 s: still up");
    ais_tick(&a, w + 90000, 1, 34920000, -86586000, on_line, 0);
    CHECK(a.st == AIS_WAIT && f_closes == 1 && a.verified == 0, "90 s silent: dropped");
    ais_status(&a, w + 90000, 0, st); CHECK(!strcmp(st, "IS silent, retry 30s"), "status: %s", st);
    /* backoff after that: 30 (silent), then failures at 60, 120, 300, 300 s */
    uint32_t t = w + 90000; int exp[5] = { 30, 60, 120, 300, 300 }; f_open_ret = -10;      /* ICAP_E_DNS */
    for (int i = 0; i < 5; i++) {
        int o = f_opens; t += (uint32_t)exp[i] * 1000u - 1u;
        ais_tick(&a, t, 1, 34920000, -86586000, on_line, 0); CHECK(f_opens == o, "retry %d not early", i);
        t += 1u; ais_tick(&a, t, 1, 34920000, -86586000, on_line, 0); CHECK(f_opens == o + 1, "retry %d after %d s", i, exp[i]);
    }
    ais_status(&a, t, 0, st); CHECK(!strcmp(st, "IS DNS fail, retry 300s"), "status: %s", st);
    f_open_ret = -9; t += 300000u; ais_tick(&a, t, 1, 34920000, -86586000, on_line, 0);   /* ICAP_E_NONET */
    ais_status(&a, t, 0, st); CHECK(!strcmp(st, "IS no WLAN"), "status: %s", st);
    /* read-only (no passcode) and unverified */
    static struct ais b; f_open_ret = 0; sentn = 0; rxq = rxr = 0;
    ais_config(&b, &FIO, "10.1.2.3", "N0TEST-10", "", 25); ais_enable(&b, 1, 0);
    CHECK(b.port == 14580, "default port");
    ais_tick(&b, 0, 1, 34730000, -86586000, on_line, 0);
    CHECK(strstr(SENT, " pass -1 ") != 0, "no passcode -> pass -1: %s", SENT);
    srv("# logresp N0TEST-10 unverified, server T2TEST\r\n"); ais_tick(&b, 1000, 1, 34730000, -86586000, on_line, 0);
    ais_status(&b, 1000, 0, st); CHECK(b.verified == 0 && !strcmp(st, "IS up 0m rx 0 gated 0 read-only"), "status: %s", st);
    /* a line longer than the buffer is dropped whole, the next one still arrives */
    ngot = 0; for (int i = 0; i < 600; i++) srv("A"); srv("\r\nW1AW>APRS:>after\r\n");
    for (int i = 0; i < 40; i++) ais_tick(&b, 2000 + (uint32_t)i, 1, 34730000, -86586000, on_line, 0);
    CHECK(ngot == 1 && !strcmp(GOT[0], "W1AW>APRS:>after"), "long line dropped: %d [%s]", ngot, GOT[0]);
    /* peer closed */
    f_peer_closed = 1; ais_tick(&b, 3000, 1, 34730000, -86586000, on_line, 0);
    CHECK(b.st == AIS_WAIT, "peer close -> wait");
    ais_enable(&b, 0, 3000); CHECK(b.st == AIS_OFF, "disable");
    /* hardening: config values cannot inject text into the login line */
    static struct ais c; f_open_ret = 0; f_peer_closed = 0; sentn = 0; SENT[0] = 0; rxq = rxr = 0;
    ais_config(&c, &FIO, "h.example\r\nX:1", "N0TEST-10\r\nX", "12 34", 25); ais_enable(&c, 1, 0);
    CHECK(!strcmp(c.host, "h.example"), "host stops at control: %s", c.host);
    ais_tick(&c, 0, 1, 34730000, -86586000, on_line, 0);
    CHECK(!strncmp(SENT, "user N0TEST-10 pass 12 vers ", 28), "login sanitized: %s", SENT);
    { static struct ais e; f_open_ret = 0; sentn = 0; SENT[0] = 0; rxq = rxr = 0;
      ais_config(&e, &FIO, "10.1.2.3", "N0TEST:X", "12:3", 25); ais_enable(&e, 1, 0); ais_tick(&e, 0, 1, 34730000, -86586000, on_line, 0);
      CHECK(!strncmp(SENT, "user N0TEST pass 12 vers ", 25), "colon cut in call and pass: %s", SENT); }
    { int crlf = 0; for (char *q = SENT; *q; q++) if (*q == '\n') crlf++; CHECK(crlf == 1, "one newline in login: %d", crlf); }
}

int main(void)
{
    test_ax25();
    test_client();
    test_reentrancy();
    printf(fails ? "t_aprsis: %d FAILED\n" : "t_aprsis: OK\n", fails);
    return fails != 0;
}
