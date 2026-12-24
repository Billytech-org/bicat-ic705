/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/b2f.h (the B2F client session) against a scripted server in this file, written from the same
 * published texts (Open B2F, the WDT data-flow document, the F6FBB protocol pages):
 *   1. the message structure: build, the header fields, the body, several To:;
 *   2. proposals: FC lines, the F> checksum (the FC lines' bytes and the checksum byte sum to 0), FC parsing, every FS
 *      answer form (the F6FBB example "YLA3350RH" included);
 *   3. whole sessions: telnet login, SID, ;PQ / ;PR through the host's pr() (a TEST-ONLY answer here: the Winlink
 *      construction is not published), our proposals, FS +-, our blocks taken apart and decompressed, the server's
 *      proposals and blocks (250-byte STX blocks), FS ++, the store, FF / FQ;
 *   4. refusals: proposal checksum, message checksum, a ;PQ with no answer (nothing sent but the login), "***" errors,
 *      a non-B2F server, too big (left on the server with =), already here (-), resume from an offset (!n).
 *   gcc -O1 -Wall -o t_b2f t_b2f.c && ./t_b2f          (exit 1 on a failure) */
#include <stdio.h>
#include <string.h>
#include "../md5.h"
#include "../b2f.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the client's host: outbox of 3, an inbox, the bytes it sent */
static uint8_t sent[200000]; static int nsent, sent_mark;
static char outbox[3][3000]; static int outlen[3], nout = 2, out_done[3];
static char inbox[4][4000]; static int inlen[4], nin, card_full;
static const char *have = "";
static char logs[4000];
static int pr_mode = 1, pr_calls;
static int h_send(void *u, const void *b, int n) { (void)u; memcpy(sent + nsent, b, (size_t)n); nsent += n; return n; }
static int h_out_count(void *u) { (void)u; return nout; }
static int h_out_get(void *u, int i, uint8_t *b, int max) { (void)u; if (outlen[i] > max) return -1; memcpy(b, outbox[i], (size_t)outlen[i]); return outlen[i]; }
static void h_out_sent(void *u, int i) { (void)u; out_done[i]++; }
static int h_have(void *u, const char *mid) { (void)u; return strstr(have, mid) != 0; }
static int h_store(void *u, const uint8_t *m, int n) { (void)u; if (card_full) return -13; memcpy(inbox[nin], m, (size_t)n); inlen[nin++] = n; return 0; }
static void h_log(void *u, const char *l) { (void)u; strcat(logs, l); strcat(logs, "|"); }
/* TEST ONLY: a stand-in answer so the plumbing can be tested; NOT Winlink's construction (unpublished, D13) */
static int h_pr(void *u, const char *c, char out[9])
{
    (void)u; pr_calls++; if (!pr_mode) return -1;
    char t[64]; snprintf(t, sizeof t, "%s%s", c, "testpass"); uint8_t d[16]; md5((uint8_t *)t, (uint32_t)strlen(t), d);
    uint32_t v = (uint32_t)d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)(d[3] & 0x3f) << 24;
    snprintf(out, 9, "%08u", v % 100000000u); return 0;
}
static const struct b2f_host H = { h_send, h_out_count, h_out_get, h_out_sent, h_have, h_store, h_log, h_pr };
static struct b2f S; static struct lzh LZ; static uint8_t CB[8000], UB[8000];
static void feed(const char *t) { b2f_feed(&S, (const uint8_t *)t, (int)strlen(t)); }
static void feedb(const uint8_t *b, int n) { b2f_feed(&S, b, n); }
static const char *sent_since(void) { static char t[20000]; int n = nsent - sent_mark; memcpy(t, sent + sent_mark, (size_t)n); t[n] = 0; sent_mark = nsent; return t; }

/* the server's side of a message: header, STX blocks of 250, EOT checksum */
static int server_blocks(uint8_t *o, const char *title, const uint8_t *img, int n)
{
    int k = 0, tl = (int)strlen(title); o[k++] = 1; o[k++] = (uint8_t)(tl + 3); memcpy(o + k, title, (size_t)tl); k += tl; o[k++] = 0; o[k++] = '0'; o[k++] = 0;
    uint8_t sum = 0;
    for (int i = 0; i < n; ) { int b = n - i > 250 ? 250 : n - i; o[k++] = 2; o[k++] = (uint8_t)b; for (int j = 0; j < b; j++) { o[k++] = img[i + j]; sum = (uint8_t)(sum + img[i + j]); } i += b; }
    o[k++] = 4; o[k++] = (uint8_t)-sum; return k;
}
/* take the client's blocks apart: the compressed image (and how it started) */
static int client_blocks(const uint8_t *b, int n, uint8_t *img, char *title, uint32_t *off, int *consumed)
{
    if (n < 2 || b[0] != 1) return -1;
    int hl = b[1], k = 2; strcpy(title, (const char *)b + k); const char *o = (const char *)b + k + strlen(title) + 1; *off = (uint32_t)atoi(o); k += hl;
    int m = 0; uint8_t sum = 0;
    while (k < n && b[k] == 2) { int L = b[k + 1] ? b[k + 1] : 256; for (int i = 0; i < L; i++) { img[m++] = b[k + 2 + i]; sum = (uint8_t)(sum + b[k + 2 + i]); } k += 2 + L; }
    if (k + 1 >= n || b[k] != 4 || (uint8_t)(sum + b[k + 1]) != 0) return -2;
    *consumed = k + 2; return m;
}
static void mkout(int i, const char *to, const char *subj, int blen)
{
    char body[2500], mid[13]; for (int k = 0; k < blen; k++) body[k] = (char)(k % 61 == 60 ? '\n' : 'A' + (k * 7 + i) % 26);
    b2f_mid(mid, 1000u + (uint32_t)i);
    outlen[i] = b2f_msg_build(outbox[i], sizeof outbox[i], mid, "2026/12/24 15:30", "N0TEST", to, subj, "N0TEST", body, blen);
}
static void start(int with_pq)
{
    nsent = sent_mark = 0; nin = 0; logs[0] = 0; memset(out_done, 0, sizeof out_done); pr_calls = 0;
    b2f_init(&S, &H, 0, "N0TEST", CB, sizeof CB, UB, sizeof UB, &LZ);
    feed("Callsign :"); CHECK(!strcmp(sent_since(), "N0TEST\r"), "call sign sent at the prompt");
    feed("\r\nPassword :"); CHECK(!strcmp(sent_since(), "CMSTELNET\r"), "telnet passcode sent");
    feed("\r\n[WL2K-5.0-B2FWIHJM$]\r\nWelcome to the test CMS\r\n");
    if (with_pq) feed(";PQ: 23753528\r\n");
}

static void test_message(void)
{
    char m[2000], v[100]; int off, len;
    int n = b2f_msg_build(m, sizeof m, "ABCDEF123456", "2026/12/24 15:30", "N0TEST", "N0BBS; someone@example.com ;", "Hello there", "N0TEST", "Line 1\r\nLine 2", 14);
    CHECK(n > 0 && !memcmp(m, "Mid: ABCDEF123456\r\nDate: 2026/12/24 15:30\r\nType: Private\r\nFrom: N0TEST\r\nTo: N0BBS\r\nTo: someone@example.com\r\nSubject: Hello there\r\nMbo: N0TEST\r\nBody: 14\r\n\r\nLine 1\r\nLine 2\r\n", (size_t)n), "message bytes:\n%.*s", n, m);
    CHECK(b2f_hdr(m, n, "subject", v, sizeof v) && !strcmp(v, "Hello there"), "header (case does not matter)");
    CHECK(b2f_hdr(m, n, "To", v, sizeof v) && !strcmp(v, "N0BBS"), "first To");
    CHECK(!b2f_hdr(m, n, "Cc", v, sizeof v), "no Cc");
    CHECK(b2f_body(m, n, &off, &len) == 0 && len == 14 && !memcmp(m + off, "Line 1\r\nLine 2", 14), "body");
    CHECK(b2f_msg_build(m, 100, "X", "D", "F", "T", "S", "M", "body", 4) < 0, "too long refused");
    char a[13], b[13]; b2f_mid(a, 1); b2f_mid(b, 2);
    CHECK(strlen(a) == 12 && strcmp(a, b), "Mid: 12 characters, differ by seed (%s %s)", a, b);
}
static void test_proposals(void)
{
    char l[64]; int n = b2f_fc_line(l, "ABCDEF123456", 1302, 807);
    CHECK(n == 28 && !memcmp(l, "FC EM ABCDEF123456 1302 807\r", 28), "FC line");
    uint8_t sum = b2f__sum(l, n, 0); char e[8]; b2f_fend_line(e, sum);
    unsigned v; sscanf(e + 3, "%2X", &v); CHECK((uint8_t)(sum + v) == 0 && e[5] == '\r', "F> checksum: sum + HH = 0 (%.5s)", e);
    struct b2f_prop p[5];
    CHECK(b2f_fc_parse("FC EM 12345_N0ABC 3556 1203 0", &p[0]) && !strcmp(p[0].mid, "12345_N0ABC") && p[0].us == 3556 && p[0].cs == 1203, "FC parse (extra field ignored)");
    CHECK(!b2f_fc_parse("FC EM 1234567890123 1 1", &p[0]), "Mid over 12 refused");
    CHECK(!b2f_fc_parse("FB P N0A N0B N0C 1_N0A 100", &p[0]), "FB is not FC");
    CHECK(b2f_fs_parse("FS YLA3350RH", p, 5) == 0 && p[0].ans == '+' && p[1].ans == '=' && p[2].ans == '+' && p[2].off == 3350 && p[3].ans == 'R' && p[4].ans == 'H', "FS YLA3350RH (F6FBB example)");
    CHECK(b2f_fs_parse("FS +L!3350RH", p, 5) == 0 && p[2].off == 3350 && p[1].ans == '=', "FS +L!3350RH");
    CHECK(b2f_fs_parse("FS +-", p, 3) < 0 && b2f_fs_parse("FS +-=+", p, 3) < 0 && b2f_fs_parse("FS +X", p, 2) < 0, "wrong FS counts / letters refused");
}

static void session_full(void)
{
    mkout(0, "N0BBS", "First test", 900); mkout(1, "someone@example.com", "Second", 400); nout = 2; have = "";
    start(1);
    feed("CMS>\r\n");
    const char *t = sent_since();
    CHECK(pr_calls == 1 && !strncmp(t, B2F_SID "\r;PR: ", strlen(B2F_SID) + 6), "SID then ;PR (got %.40s)", t);
    char pr[9]; h_pr(0, "23753528", pr);
    CHECK(strstr(t, pr) != 0, "the ;PR answer is the host's (%s)", pr);
    CHECK(!strstr(t, "testpass") && !strstr(logs, "testpass"), "the password is not sent or logged");
    /* our two proposals and their checksum */
    const char *fc = strstr(t, "FC EM "); CHECK(fc != 0, "proposals follow");
    uint8_t sum = 0; const char *q = fc; int np = 0;
    while (!strncmp(q, "FC ", 3)) { const char *e = strchr(q, '\r'); sum = b2f__sum(q, (int)(e - q) + 1, sum); q = e + 1; np++; }
    unsigned v = 999; CHECK(np == 2 && sscanf(q, "F> %2X\r", &v) == 1 && (uint8_t)(sum + v) == 0, "2 proposals, checksum ok (%d, %02x)", np, v);
    struct b2f_prop pp[2]; char l1[64], l2[64]; sscanf(fc, "%63[^\r]\r%63[^\r]", l1, l2); b2f_fc_parse(l1, &pp[0]); b2f_fc_parse(l2, &pp[1]);
    CHECK(pp[0].us == (uint32_t)outlen[0] && pp[1].us == (uint32_t)outlen[1], "plain sizes in the proposals");
    /* the server takes the first, has the second */
    feed("FS +-\r");
    int c = 0; uint8_t img[8000]; char title[100]; uint32_t off; int m = client_blocks(sent + sent_mark, nsent - sent_mark, img, title, &off, &c);
    CHECK(m == (int)pp[0].cs && !strcmp(title, "First test") && off == 0, "our blocks: %d bytes (proposed %u), title '%s'", m, pp[0].cs, title);
    uint32_t L = 0; int crc = 0; static uint8_t back[8000];
    CHECK(m > 0 && lzh_unpack_b2(&LZ, img, (uint32_t)m, back, sizeof back, &L, &crc) == 0 && crc && L == (uint32_t)outlen[0] && !memcmp(back, outbox[0], L), "the server decompresses our message");
    CHECK(c == nsent - sent_mark, "nothing else after the blocks"); sent_mark = nsent;
    CHECK(!out_done[0] && !out_done[1], "not marked sent before the server's next line");
    /* the server's turn: two messages for us */
    char sm[2][2500]; int sl[2]; uint8_t simg[2][3000]; int32_t sc[2]; char fcl[200] = ""; uint8_t ssum = 0;
    for (int i = 0; i < 2; i++) {
        char body[1500]; for (int k = 0; k < 600 + 500 * i; k++) body[k] = (char)("winlink test message "[k % 21]);
        char mid[13]; b2f_mid(mid, 77u + (uint32_t)i);
        sl[i] = b2f_msg_build(sm[i], sizeof sm[i], mid, "2026/12/24 15:31", "SMTP:friend@example.com", "N0TEST", i ? "Reply two" : "Reply one", "CMS", body, 600 + 500 * i);
        sc[i] = lzh_pack_b2(&LZ, (uint8_t *)sm[i], (uint32_t)sl[i], simg[i], sizeof simg[i]);
        char x[64]; int n = b2f_fc_line(x, mid, (uint32_t)sl[i], (uint32_t)sc[i]); x[n] = 0; strcat(fcl, x); ssum = b2f__sum(x, n, ssum);
    }
    char fe[8]; b2f_fend_line(fe, ssum); fe[6] = 0; strcat(fcl, fe);
    feed(fcl);
    CHECK(out_done[0] == 1 && out_done[1] == 1, "the server's next line: our 2 marked sent (taken / already there)");
    CHECK(!strcmp(sent_since(), "FS ++\r"), "FS ++");
    uint8_t blk[8000]; int bn = server_blocks(blk, "Reply one", simg[0], sc[0]); bn += server_blocks(blk + bn, "Reply two", simg[1], sc[1]);
    feedb(blk, bn);
    CHECK(nin == 2 && inlen[0] == sl[0] && !memcmp(inbox[0], sm[0], (size_t)sl[0]) && inlen[1] == sl[1] && !memcmp(inbox[1], sm[1], (size_t)sl[1]), "2 messages stored intact (%d)", nin);
    CHECK(!strcmp(sent_since(), "FF\r"), "then FF (nothing left)");
    feed("FQ\r");
    CHECK(S.st == B2S_DONE && S.rx_ok == 2 && S.tx_ok == 1, "done: 2 received, 1 taken (st %d err %s)", S.st, S.err);
}
static void session_variants(void)
{
    /* no ;PQ, prompt without CR, nothing to send, the server sends FQ after our FF */
    nout = 0; start(0); feed("CMS>");
    CHECK(!strcmp(sent_since(), B2F_SID "\rFF\r") && pr_calls == 0, "no challenge: SID, FF");
    feed("FQ\r"); CHECK(S.st == B2S_DONE, "FQ: done");
    /* ;PQ and no answer available: nothing but the login is sent */
    pr_mode = 0; nout = 1; mkout(0, "N0BBS", "x", 10); start(1); feed("CMS>\r");
    CHECK(S.st == B2S_FAIL && nsent == sent_mark && strstr(S.err, "D13"), "no ;PR: stopped, nothing sent (%s)", S.err);
    pr_mode = 1;
    /* a server error line */
    start(1); feed("*** Secure login failed\r"); CHECK(S.st == B2S_FAIL && strstr(S.err, "Secure login failed"), "*** line stops");
    /* not a B2F server */
    nsent = sent_mark = 0; b2f_init(&S, &H, 0, "N0TEST", CB, sizeof CB, UB, sizeof UB, &LZ); feed("[FBB-7.00-FHM$]\r");
    CHECK(S.st == B2S_FAIL, "SID without B2F refused");
    /* proposal checksum error */
    nout = 0; start(0); feed("CMS>\r"); sent_since();
    feed("FC EM AAAABBBBCCCC 100 80\rF> 00\r"); CHECK(S.st == B2S_FAIL && strstr(S.err, "checksum"), "bad proposal checksum");
    /* already here, too big, FB proposal: - = = */
    have = "HAVE00000001"; nout = 0; start(0); feed("CMS>\r"); sent_since();
    { char x[200] = "", y[64]; uint8_t s2 = 0; int n;
      n = b2f_fc_line(y, "HAVE00000001", 100, 80); y[n] = 0; strcat(x, y); s2 = b2f__sum(y, n, s2);
      n = b2f_fc_line(y, "BIGBIGBIGBIG", 60000, 30000); y[n] = 0; strcat(x, y); s2 = b2f__sum(y, n, s2);
      strcpy(y, "FB P N0A N0BBS N0TEST 12_N0A 100\r"); strcat(x, y); s2 = b2f__sum(y, (int)strlen(y), s2);
      b2f_fend_line(y, s2); y[6] = 0; strcat(x, y); feed(x); }
    CHECK(!strcmp(sent_since(), "FS -==\rFF\r") && S.rx_defer == 1, "FS -== then FF");
    CHECK(strstr(logs, "too big") != 0, "too big is said on the screen");
    have = "";
    /* message checksum error */
    nout = 0; start(0); feed("CMS>\r"); sent_since();
    { char mm[600]; char mid[13] = "CKSUMERR0001"; int n = b2f_msg_build(mm, sizeof mm, mid, "2026/12/24 15:31", "N0X", "N0TEST", "s", "N0X", "hello hello", 11);
      uint8_t im[700]; int32_t c = lzh_pack_b2(&LZ, (uint8_t *)mm, (uint32_t)n, im, sizeof im); char x[100]; int k = b2f_fc_line(x, mid, (uint32_t)n, (uint32_t)c);
      b2f_fend_line(x + k, b2f__sum(x, k, 0)); x[k + 6] = 0; feed(x); sent_since();
      uint8_t blk[1000]; int bn = server_blocks(blk, "s", im, c); blk[bn - 1] ^= 1; feedb(blk, bn); }
    CHECK(S.st == B2S_FAIL && strstr(S.err, "checksum") && nin == 0, "bad message checksum: nothing stored");
    /* card full while storing */
    nout = 0; start(0); feed("CMS>\r"); sent_since(); card_full = 1;
    { char mm[600]; char mid[13] = "CARDFULL0001"; int n = b2f_msg_build(mm, sizeof mm, mid, "2026/12/24 15:31", "N0X", "N0TEST", "s", "N0X", "hello", 5);
      uint8_t im[700]; int32_t c = lzh_pack_b2(&LZ, (uint8_t *)mm, (uint32_t)n, im, sizeof im); char x[100]; int k = b2f_fc_line(x, mid, (uint32_t)n, (uint32_t)c);
      b2f_fend_line(x + k, b2f__sum(x, k, 0)); x[k + 6] = 0; feed(x); sent_since();
      uint8_t blk[1000]; int bn = server_blocks(blk, "s", im, c); feedb(blk, bn); }
    CHECK(S.st == B2S_FAIL && strstr(S.err, "card full"), "card full: stopped before acknowledging");
    card_full = 0;
    /* resume: the server asks for our message from byte 100 */
    mkout(0, "N0BBS", "Resumed", 1500); nout = 1; start(0); feed("CMS>\r"); sent_since();
    feed("FS !100\r");
    { uint8_t img[8000]; char title[100]; uint32_t off; int c = 0; const uint8_t *b = sent + sent_mark; int n = nsent - sent_mark;
      /* header, then STX 06 + the 6 leading bytes, then the data from 100 */
      int hl = b[1]; int k = 2 + hl; strcpy(title, (const char *)b + 2); off = (uint32_t)atoi((const char *)b + 2 + strlen(title) + 1);
      CHECK(b[0] == 1 && off == 100 && b[k] == 2 && b[k + 1] == 6, "resume header: offset 100, STX 6 lead bytes");
      uint8_t full[8000]; struct b2f_prop q; int32_t cs = b2f__pack(&S, 0, &q, 0, 0); memcpy(full, CB, (size_t)cs);
      CHECK(!memcmp(b + k + 2, full, 6), "the 6 leading bytes (CRC + length)");
      uint8_t rest[8000]; int m = 0; uint8_t sum = 0; for (int i = 0; i < 6; i++) sum = (uint8_t)(sum + b[k + 2 + i]); k += 8;
      while (k < n && b[k] == 2) { int L = b[k + 1]; memcpy(rest + m, b + k + 2, (size_t)L); for (int i = 0; i < L; i++) sum = (uint8_t)(sum + b[k + 2 + i]); m += L; k += 2 + L; }
      CHECK(m == cs - 100 && !memcmp(rest, full + 100, (size_t)m), "data from byte 100 (%d of %d)", m, cs - 100);
      CHECK(b[k] == 4 && (uint8_t)(sum + b[k + 1]) == 0, "checksum over what was sent"); (void)img; (void)c; }
}

int main(void)
{
    test_message(); test_proposals(); session_full(); session_variants();
    printf("t_b2f: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
