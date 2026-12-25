/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of DXCLUS.APP's cluster stream (apps/dxclus/dxspot.h): telnet refusals, lines from pieces, the login
 * prompt, both spot forms (DX Spider / AR-Cluster / CC Cluster live lines, DX Spider SHOW/DX), WWV, the mode word and
 * the band-plan guess, the store (dedup, newest first, full, age-out), the band / mode filter, where a touch tunes, and
 * the command rule. Also a captured-style session file through the whole path (test/session.txt, made here: N0 calls).
 *   cc -O1 -Wall -o t_dxspot t_dxspot.c && ./t_dxspot       (exit 0 = all pass) */
#include "../../contest/test/memcard.h"          /* potalog.h's file hooks (dxspot.h uses no file)       */
#include "../dxspot.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_lines(void)
{
    struct dx_spot s;
    CHECK(dx_parse("DX de N0SPT:     14025.0  N0ABC        CW 599 up 1                    1801Z FN42", &s), "live line");
    CHECK(s.hz100 == 140250 && !strcmp(s.call, "N0ABC") && !strcmp(s.spotter, "N0SPT") && !strcmp(s.comment, "CW 599 up 1") && s.hhmm == 1801
          && s.band == pl_band(14025) && !strcmp(s.mode, "CW") && s.grp == DXM_CW && !s.guess, "fields: %u %s %s [%s] %u %s", s.hz100, s.call, s.spotter, s.comment, s.hhmm, s.mode);
    CHECK(dx_parse("DX de N0SKM-#:    7074.3  n0dx         FT8 -12 dB from EM73 1500Hz     2359Z", &s) && !strcmp(s.spotter, "N0SKM-#")
          && !strcmp(s.call, "N0DX") && !strcmp(s.mode, "FT8") && s.hhmm == 2359 && s.hz100 == 70743, "skimmer FT8: %s %s %u", s.spotter, s.mode, s.hz100);
    CHECK(dx_parse("dx de N0SPT: 21295.5 N0SSB 5/9 in AL 1200Z", &s) && !strcmp(s.mode, "SSB") && s.guess && s.grp == DXM_PH, "no mode word: plan guess SSB (%s)", s.mode);
    CHECK(dx_parse("DX de N0SPT: 14072.0 N0RTY  RTTY 45 Bd 1200Z", &s) && !strcmp(s.mode, "RTTY") && s.grp == DXM_DG, "RTTY");
    CHECK(dx_parse("DX de N0SPT: 14070.5 N0PSK PSK31 CQ 1200Z", &s) && !strcmp(s.mode, "PSK"), "PSK31 -> PSK");
    CHECK(dx_parse("DX de N0SPT: 14025.0 N0CWO CWOPS member 1200Z", &s) && strcmp(s.mode, "CW") == 0 && s.guess, "CWOPS is not the word CW (guessed CW)");
    CHECK(dx_parse("DX de N0SPT: 14074.0 N0GUE 1200Z", &s) && !strcmp(s.mode, "FT8") && s.guess && !s.comment[0], "no comment, FT8 by dial");
    CHECK(dx_parse("DX de N0SPT: 50125.0 N0SIX TNX 1200Z EM73", &s) && !strcmp(s.mode, "SSB") && s.band == pl_band(50125), "6 m SSB guess, locator after the time");
    CHECK(dx_parse("DX de N0SPT: 50313.0 N0SIX 1200Z", &s) && !strcmp(s.mode, "FT8"), "6 m FT8");
    CHECK(dx_parse("DX de N0SPT: 50050.0 N0SIX 1200Z", &s) && !strcmp(s.mode, "CW"), "6 m CW");
    CHECK(dx_parse("DX de N0SPT: 146520.0 N0FM 1200Z", &s) && !strcmp(s.mode, "FM"), "2 m FM: %s", s.mode);
    CHECK(dx_parse("DX de N0SPT: 432100.0 N0UHF 1200Z", &s) && !strcmp(s.mode, "SSB"), "70 cm SSB: %s", s.mode);
    CHECK(dx_parse("DX de N0SPT: 446000.0 N0UHF 1200Z", &s) && !strcmp(s.mode, "FM"), "70 cm FM");
    CHECK(dx_parse("DX de N0SPT: 10136.0 N0THR 1200Z", &s) && !strcmp(s.mode, "FT8"), "30 m FT8");
    CHECK(dx_parse("DX de N0SPT: 7047.5 N0FT4 1200Z", &s) && !strcmp(s.mode, "FT4"), "40 m FT4");
    CHECK(dx_parse("DX de N0SPT: 28500.0 N0TEN no time", &s) && s.hhmm == 0 && !strcmp(s.comment, "no time"), "a line without the time");
    /* SHOW/DX form */
    CHECK(dx_parse("  14025.0  N0ABC       25-Dec-2026 1801Z  CW 599 TNX              <N0SPT>", &s) && s.hz100 == 140250 && !strcmp(s.call, "N0ABC")
          && s.hhmm == 1801 && !strcmp(s.comment, "CW 599 TNX") && !strcmp(s.spotter, "N0SPT") && !strcmp(s.mode, "CW"), "SHOW/DX: [%s] %s", s.comment, s.spotter);
    CHECK(dx_parse(" 7185.0  N0LSB  25-Dec-2026 0102Z   <N0SPT>", &s) && !s.comment[0] && !strcmp(s.mode, "SSB"), "SHOW/DX, no comment");
    /* refusals */
    const char *bad[] = { "DX de N0SPT 14025.0 N0ABC CW 1801Z", "DX de : 14025.0 N0ABC 1801Z", "DX de N0SPT: abc N0ABC 1801Z",
        "DX de N0SPT: 14025.0 ABC 1801Z", "DX de N0SPT: 13000.0 N0ABC 1801Z", "DX de N0SPT: 14025.0", "DX de N0SPT: 99999999.0 N0ABC",
        "N0ABC de N0SPT 25-Dec-2026 2359Z dxspider >", "Hello N0TEST, this is N0NODE in Somewhere", "14025.0 N0ABC 25-Dec-2026 1801Z no spotter",
        "  14025.0  N0ABC  2026 1801Z  CW <N0SPT>", "", "login: ", "To ALL de N0SPT: hello" };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) CHECK(!dx_parse(bad[i], &s), "refused: '%s'", bad[i]);
    /* WWV */
    struct dx_wwv w = { 0 };
    CHECK(dx_wwv("WWV de N0WWV <18Z> :   SFI=150, A=12, K=3, No Storms -> No Storms", &w) && w.sfi == 150 && w.a == 12 && w.k == 3 && w.hhmm == 1800, "WWV: %d %d %d %u", w.sfi, w.a, w.k, w.hhmm);
    CHECK(dx_wwv("WWV de N0WWV <3Z> : SFI=70, A=5, K=1", &w) && w.hhmm == 300, "WWV one-digit hour");
    CHECK(!dx_wwv("DX de N0SPT: 14025.0 N0ABC 1801Z", &w) && !dx_wwv("WWVB", &w), "not WWV");
    /* prompts */
    CHECK(dx_is_prompt("login: ") && dx_is_prompt("Please enter your call: ") && dx_is_prompt("Callsign:") && !dx_is_prompt("Hello N0TEST"), "prompts");
    /* commands */
    CHECK(dx_cmd_ok("") && dx_cmd_ok("sh/dx 30") && dx_cmd_ok("SET/NOWWV") && dx_cmd_ok("unset/beep") && !dx_cmd_ok("DX 14025 N0ABC test") && !dx_cmd_ok("talk N0X hi") && !dx_cmd_ok("bye"), "commands");
}

static char got[64][DX_LINE]; static int ngot;
static void on_line(void *ctx, const char *l) { (void)ctx; if (ngot < 64) snprintf(got[ngot++], DX_LINE, "%s", l); }
static void test_stream(void)
{
    struct dx_stream t; dx_stream_init(&t); ngot = 0;
    static const uint8_t in[] = { 255, 251, 1, 255, 253, 24, 'H', 'i', '\r', '\n', 255, 250, 24, 1, 255, 240, 'l', 'o', 0x1b, '[', '1', 'm',
                                  'g', 'i', 'n', ':', ' ', 255, 255, 0x81, 255, 241 };
    for (unsigned i = 0; i < sizeof in; i += 3) dx_feed(&t, in + i, sizeof in - i < 3 ? (int)(sizeof in - i) : 3, on_line, 0);   /* 3-byte pieces */
    CHECK(ngot == 1 && !strcmp(got[0], "Hi"), "one line 'Hi': %d '%s'", ngot, ngot ? got[0] : "");
    CHECK(t.nreply == 6 && t.reply[0] == 255 && t.reply[1] == 254 && t.reply[2] == 1 && t.reply[3] == 255 && t.reply[4] == 252 && t.reply[5] == 24,
          "WILL ECHO -> DONT, DO TTYPE -> WONT (%d)", t.nreply);
    CHECK(!strcmp(t.line, "login: ") && dx_is_prompt(t.line), "the prompt so far, SB and the ANSI sequence skipped: '%s'", t.line);
    /* a long line is cut, not overrun */
    dx_stream_init(&t); ngot = 0; char big[400]; memset(big, 'A', sizeof big); big[399] = '\n';
    dx_feed(&t, (const uint8_t *)big, sizeof big, on_line, 0); CHECK(ngot == 1 && strlen(got[0]) == DX_LINE - 1, "cut at %d", DX_LINE - 1);
}

static void test_store(void)
{
    static struct dx_store S; dx_store_init(&S); struct dx_spot s;
    dx_parse("DX de N0SPT: 14025.0 N0ABC CW 1801Z", &s); dx_add(&S, &s, 100);
    dx_parse("DX de N0SPT: 7185.0 N0LSB 1802Z", &s); dx_add(&S, &s, 110);
    dx_parse("DX de N0OTH: 14025.8 N0ABC CW up 1803Z", &s); dx_add(&S, &s, 120);   /* the same station again           */
    CHECK(S.n == 2 && !strcmp(S.s[0].call, "N0ABC") && S.s[0].count == 2 && S.s[0].hz100 == 140258 && !strcmp(S.s[0].comment, "CW up") && S.s[0].seen == 120,
          "dedup moves it to the top: %d %s %d", S.n, S.s[0].call, S.s[0].count);
    dx_parse("DX de N0SPT: 21025.0 N0ABC CW 1804Z", &s); dx_add(&S, &s, 130);    /* another band: a new entry          */
    CHECK(S.n == 3, "another band");
    CHECK(dx_count(&S, 0, 0) == 3 && dx_count(&S, pl_band(14025), 0) == 1 && dx_count(&S, 0, DXM_CW) == 2 && dx_count(&S, 0, DXM_PH) == 1, "filters");
    CHECK(dx_nth(&S, 0, 0, DXM_PH) == 2 && dx_nth(&S, 1, 0, DXM_PH) == -1, "nth");
    dx_prune(&S, 1000, 885); CHECK(S.n == 2, "age-out: %d", S.n);
    dx_prune(&S, 1000, 0); CHECK(S.n == 2, "age 0: never");
    dx_store_init(&S); char l[80];
    for (int i = 0; i < DX_NSPOT + 5; i++) { snprintf(l, sizeof l, "DX de N0SPT: %d.0 N%dA%c 1200Z", 14000 + (i % 300), i % 10, 'A' + i / 10); dx_parse(l, &s); dx_add(&S, &s, (uint32_t)i); }
    CHECK(S.n == DX_NSPOT && S.s[0].seen == DX_NSPOT + 4 && S.s[DX_NSPOT - 1].seen == 5, "full: the oldest dropped (%u)", S.s[DX_NSPOT - 1].seen);
    /* tune */
    int fmd;
    dx_parse("DX de N0SPT: 14075.3 N0FT8 FT8 1200Z", &s); CHECK(dx_tune_hz(&s, &fmd) == 14074000u && fmd == 2, "FT8: the dial, USB-D");
    dx_parse("DX de N0SPT: 7048.9 N0FT4 FT4 1200Z", &s); CHECK(dx_tune_hz(&s, &fmd) == 7047000u && fmd == 2, "FT4: the dial");
    dx_parse("DX de N0SPT: 14025.3 N0CW 1200Z", &s); CHECK(dx_tune_hz(&s, &fmd) == 14025300u && fmd == 0, "CW: the spot, mode kept");
    dx_parse("DX de N0SPT: 14090.0 N0FT8 FT8 far 1200Z", &s); CHECK(dx_tune_hz(&s, &fmd) == 14090000u && fmd == 0, "FT8 off the calling frequency: as spotted");
}

/* a whole session: the file has the node's banner, prompt, SHOW/DX answer, live spots and chatter */
static void on_sess(void *ctx, const char *l)
{
    struct dx_store *S = (struct dx_store *)ctx; struct dx_spot s;
    if (dx_parse(l, &s)) dx_add(S, &s, 1); else dx_wwv(l, &S->wwv);
}
static void test_session(void)
{
    FILE *f = fopen("session.txt", "rb"); CHECK(f != 0, "session.txt"); if (!f) return;
    static uint8_t b[8192]; int n = (int)fread(b, 1, sizeof b, f); fclose(f);
    static struct dx_store S; dx_store_init(&S); struct dx_stream t; dx_stream_init(&t);
    for (int i = 0; i < n; i += 7) dx_feed(&t, b + i, n - i < 7 ? n - i : 7, on_sess, &S);
    CHECK(S.n == 9 && S.wwv.ok && S.wwv.k == 2, "session: %d spots, WWV %d", S.n, S.wwv.ok);
    CHECK(!strcmp(S.s[0].call, "N0LAST") && !strcmp(S.s[S.n - 1].call, "N0OLD1"), "order newest first: %s .. %s", S.s[0].call, S.s[S.n - 1].call);
}

int main(void)
{
    test_lines(); test_stream(); test_store(); test_session();
    printf("t_dxspot: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
