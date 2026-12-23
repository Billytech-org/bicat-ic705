/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of B-BIT 2.3's QSO scripts (../bbscr.h, the code the app runs): the BBITSCR.TXT starter parses and writes
 * back the same, macro references (number, Group:n, label), and the script state machine through whole QSOs: after our
 * CQ (reply, confirm, close), after their CQ (answer, report, close), offer + tap, attempts and the no-answer step, the
 * cooldown rail, contest callers (anycall), their 73 skipping ahead, operator overs.
 *   gcc -O1 -Wall -o t_scr t_scr.c && ./t_scr          (exit 1 on a failure; -p prints the starter file) */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define TXM_GROUPS 8
#define TXM_PER    12
#define TXM_LEN    64
struct txmem { int ng; char gname[TXM_GROUPS][16]; int n[TXM_GROUPS]; char m[TXM_GROUPS][TXM_PER][TXM_LEN]; };
#include "../bb2core.h"
#include "../bbscr.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct txmem TM; static struct bs_file F; static struct bs_run R; static uint32_t now = 1000;
static const struct bs_cfg C = { 30000, 6000, 3 };
static const char *cooling = "";                     /* a call in its cooldown                                 */
static const char *refuse(const char *call) { return !strcmp(call, cooling) ? "cooldown" : 0; }
static void group(const char *name, const char *const *m, int n)
{
    int g = TM.ng++; strcpy(TM.gname[g], name); TM.n[g] = n;
    for (int i = 0; i < n; i++) strcpy(TM.m[g][i], m[i]);
}
/* their over, as the receiver prints it: words, one character every 100 ms; then the time passes (ms) */
static void over(const char *text, uint32_t after)
{
    char w[16]; int n = 0;
    for (const char *p = text; ; p++) {
        int c = bb_up(*p);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '?') { if (n < 15) w[n++] = (char)c; }
        else if (n) { w[n] = 0; bs_word(&R, w, "N0BIC", bb_iscall, bb_mycall); n = 0; }
        if (*p) { now += 100; bs_char(&R, now); }
        if (!*p) break;
    }
    now += after;
}
/* run the script's clock until it asks for something (or max ms) */
static int run(uint32_t max)
{
    for (uint32_t t = 0; t <= max; t += 250) { int a = bs_tick(&R, &F.sc[0], &C, now, "N0BIC", refuse); if (a != BA_NONE) return a; now += 250; }
    return BA_NONE;
}
static const char *mac(int step)                     /* the macro text the step resolves to                   */
{
    int g, m; if (bs_resolve(&TM, F.sc[0].grp, F.sc[0].s[step].ref, 0, &g, &m)) return "(none)";
    return TM.m[g][m];
}

int main(int argc, char **argv)
{
    /* the starter file: parse, every section written back, parse again: the same */
    char file[4096] = "", sec[512]; strcat(file, BS_HDR);
    bs_seed(&F); for (int k = 0; k < BS_NSCR + BS_NBCN; k++) { int n = bs_section(&F, k, sec); sec[n] = 0; strcat(file, sec); }
    if (argc > 1) fputs(file, stdout);
    CHECK(bs_parse(&F, file) == 0, "starter parses");
    CHECK(!strcmp(F.sc[0].name, "Ragchew") && !strcmp(F.sc[1].name, "Quick QSO") && !strcmp(F.sc[2].name, "Contest") &&
          !strcmp(F.sc[3].name, "DX") && !strcmp(F.sc[4].name, "POTA/SOTA") && !strcmp(F.sc[5].name, "Hunt") &&
          !strcmp(F.sc[6].name, "Custom 1") && !strcmp(F.sc[7].name, "Custom 2"), "8 script slots");
    CHECK(F.sc[1].s[BS_CQ].how == BS_AUTO && !strcmp(F.sc[1].s[BS_NOANS].ref, "12") && F.sc[0].s[BS_REPLY].how == BS_OFFER &&
          F.sc[2].anycall == 2 && F.sc[5].s[BS_CQ].how == BS_OFF && !strcmp(F.sc[6].s[BS_CLOSE].ref, "3") && !strcmp(F.sc[6].grp, "B-Bit"), "steps");
    CHECK(!strcmp(F.bc[0].name, "ID") && !strcmp(F.bc[0].text, "DE {CALL} {CALL} {LOC}") && F.bc[0].every == 10 && F.bc[0].max == 6 &&
          F.bc[3].max == 0 && !F.bc[3].text[0], "beacons");
    { char out[4096], b[512]; strcpy(out, BS_HDR); for (int k = 0; k < BS_NSCR + BS_NBCN; k++) { int n = bs_section(&F, k, b); b[n] = 0; strcat(out, b); }
      CHECK(!strcmp(out, file), "written back the same (%zu / %zu bytes)", strlen(out), strlen(file));
      struct bs_file G; bs_parse(&G, out); CHECK(!memcmp(&G, &F, sizeof F), "parsed again the same"); }
    { struct bs_file G; char t[200] = "[script a]\n[script b]\n[script c]\n[script d]\n[script e]\n[script f]\n[script g]\n[script h]\n[script i]\n";
      CHECK(bs_parse(&G, t) == 1, "a ninth script: read only"); }
    { struct bs_file G; CHECK(bs_parse(&G, "# x\r\n  [SCRIPT  odd ]\r\nCQ = AUTO  Main:2 \r\nreply=sometimes 4\r\n[beacon b]\r\nevery=0\r\nmax=500\r\n") == 0 &&
            !strcmp(G.sc[0].name, " odd ") && G.sc[0].s[BS_CQ].how == BS_AUTO && !strcmp(G.sc[0].s[BS_CQ].ref, "Main:2") &&
            G.sc[0].s[BS_REPLY].how == BS_OFF && G.bc[0].every == 1 && G.bc[0].max == 99 && !strcmp(G.sc[1].name, "Script 2"), "lenient parse"); }

    /* macro references: the card's TXMEM groups + the [Scripts] group */
    static const char *const BB[] = { "CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K", "{DX} DE {CALL} UR 599 599 QTH {LOC} BK", "TNX QSO 73 DE {CALL} SK" };
    group("CQ", BB, 1); group("B-Bit", BB, 3); group(BS_GROUP, BS_MACROS, 12);
    int g, m;
    CHECK(!bs_resolve(&TM, "Scripts", "6", 0, &g, &m) && g == 2 && m == 5, "number in the script's group");
    CHECK(!bs_resolve(&TM, "Scripts", "b-bit:2", 0, &g, &m) && g == 1 && m == 1, "Group:n");
    CHECK(!bs_resolve(&TM, "B-Bit", "tnx qso", 0, &g, &m) && g == 1 && m == 2, "label in the group");
    CHECK(!bs_resolve(&TM, "B-Bit", "RR TNX", 0, &g, &m) && g == 2 && m == 7, "label in another group");
    CHECK(!bs_resolve(&TM, "", "2", 1, &g, &m) && g == 1 && m == 1, "no group: the group shown");
    CHECK(bs_resolve(&TM, "Scripts", "13", 0, &g, &m) && bs_resolve(&TM, "Scripts", "X:1", 0, &g, &m) && bs_resolve(&TM, "Scripts", "NOTHERE", 0, &g, &m) &&
          bs_resolve(&TM, "Scripts", "", 0, &g, &m), "bad references");
    for (int s = 0; s < BS_NSCR; s++) for (int k = 0; k < BS_NSTEP; k++) if (F.sc[s].s[k].how != BS_OFF)
        CHECK(!bs_resolve(&TM, F.sc[s].grp, F.sc[s].s[k].ref, 1, &g, &m), "starter %s step %s -> '%s'", F.sc[s].name, BS_STEP[k], F.sc[s].s[k].ref);

    /* 1. Quick QSO after our CQ: reply, close; logged; back to CQ */
    F.sc[0] = F.sc[1];
    CHECK(bs_start(&R, &F.sc[0]) == 0 && R.st == BR_CQ, "start: CQ");
    over("e N0BIC DE K1ABC K1ABC KN", 0);
    CHECK(run(1000) == BA_NONE, "not before 1.5 s after the end word");
    int a = run(2000);
    CHECK(a == BA_SEND && R.step == BS_REPLY && !strcmp(R.dx, "K1ABC") && R.path == 0, "reply to K1ABC (a %d step %d dx %s)", a, R.step, R.dx);
    CHECK(!strcmp(mac(R.step), "{DX} DE {CALL} TNX FER CALL UR {RST} {RST} QTH {LOC} BK"), "reply macro %s", mac(R.step));
    CHECK(bs_sent(&R, now, R.step) == BA_NONE && R.st == BR_WAIT, "sent: waiting");
    over("N0BIC DE K1ABC R R TNX UR 579 579 NAME BOB BK", 0); a = run(3000);
    CHECK(a == BA_SEND && R.step == BS_CLOSE, "close after their report (confirm off): a %d step %d", a, R.step);
    CHECK(bs_sent(&R, now, R.step) == BA_DONE, "close sent: done");
    bs_end(&R, now, 1); CHECK(R.st == BR_CQ && !R.dx[0] && !strcmp(R.last, "K1ABC"), "back to CQ");
    over("N0BIC DE K1ABC 73 SK", 0); a = run(3000); CHECK(a == BA_IGNORE && strstr(R.why, "worked just now"), "their last 73 ignored: %d %s", a, R.why);

    /* 2. after their CQ: answer, report, close (Quick QSO from CQ: a CQ heard in the listen window) */
    now += 200000;
    over("CQ CQ DE W1AW W1AW PSE K", 0); a = run(3000);
    CHECK(a == BA_SEND && R.step == BS_ANSWER && R.path == 1 && !strcmp(R.dx, "W1AW"), "answer W1AW: %d %d %s", a, R.step, R.dx);
    bs_sent(&R, now, R.step);
    over("N0BIC DE W1AW UR 589 589 NAME JIM QTH CT BK", 0); a = run(3000);
    CHECK(a == BA_SEND && R.step == BS_REPORT, "report: %d %d", a, R.step); bs_sent(&R, now, R.step);
    over("N0BIC DE W1AW RR TNX FB QSO 73 SK", 0); a = run(3000);
    CHECK(a == BA_SEND && R.step == BS_CLOSE, "their 73: close %d %d", a, R.step);
    CHECK(bs_sent(&R, now, R.step) == BA_DONE, "done"); bs_end(&R, now, 1);

    /* 3. no answer: the step twice more (3 attempts), then noans, then given up */
    now += 200000;
    over("N0BIC DE K9XYZ K", 0); a = run(3000); CHECK(a == BA_SEND && R.step == BS_REPLY, "reply K9XYZ"); bs_sent(&R, now, R.step);
    a = run(29000); CHECK(a == BA_NONE, "waiting 30 s");
    a = run(2000); CHECK(a == BA_SEND && R.step == BS_REPLY && R.tries == 1, "attempt 2 (%d %d %d)", a, R.step, R.tries); bs_sent(&R, now, R.step);
    a = run(32000); CHECK(a == BA_SEND && R.tries == 2, "attempt 3"); bs_sent(&R, now, R.step);
    a = run(32000); CHECK(a == BA_SEND && R.step == BS_NOANS && !strcmp(mac(R.step), "QRZ? DE {CALL} K"), "noans (%d %d)", a, R.step);
    CHECK(bs_sent(&R, now, R.step) == BA_GIVEUP, "given up"); bs_end(&R, now, 0);
    /* the station given up calls again at once: not "worked just now" (emulator 2026-12-10), the cooldown's reason */
    cooling = "K9XYZ"; over("N0BIC DE K9XYZ K", 0); a = run(3000);
    CHECK(a == BA_IGNORE && strstr(R.why, "K9XYZ: not called, cooldown") != 0, "given up, cooldown: %d '%s'", a, R.why);
    cooling = ""; over("N0BIC DE K9XYZ K", 0); a = run(3000);
    CHECK(a == BA_IGNORE && strstr(R.why, "no answer just now") != 0, "given up, no cooldown rail: %d '%s'", a, R.why);
    /* an over that is not for us does not count, characters arriving hold the timeout */
    over("N0BIC DE K8QRS K", 0); run(3000); bs_sent(&R, now, R.step);
    over("W1AW DE DL1ABC UR 599 BK", 0); a = run(3000); CHECK(a == BA_NONE && R.st == BR_WAIT && R.step == BS_REPLY, "someone else's over");
    bs_halt(&R);

    /* the decoder garbles the first copy of the call after DE: the last one of the row counts (emulator 2026-12-09) */
    bs_start(&R, &F.sc[0]);
    over("N0BIC DE J1ABC K1ABC KN", 0); a = run(3000);
    CHECK(a == BA_SEND && R.step == BS_REPLY && !strcmp(R.dx, "K1ABC"), "last call after DE: %s", R.dx);
    bs_halt(&R);
    /* 4. the cooldown rail: a station in its cooldown is not answered */
    bs_start(&R, &F.sc[0]); cooling = "K5COOL";
    over("N0BIC DE K5COOL K5COOL K", 0); a = run(3000);
    CHECK(a == BA_IGNORE && strstr(R.why, "K5COOL: not called, cooldown") && R.st == BR_CQ, "cooldown: %d %s", a, R.why);
    cooling = ""; bs_halt(&R);

    /* 5. Ragchew: every step offered; the operator taps it (bs_sent with the step), their 73 offers close */
    bs_parse(&F, file);                                          /* F.sc[0] = Ragchew again                              */
    bs_start(&R, &F.sc[0]);
    over("N0BIC DE K1ABC K1ABC K", 0); a = run(3000);
    CHECK(a == BA_OFFER && R.st == BR_OFFER && R.step == BS_REPLY, "offer reply");
    a = run(60000); CHECK(a == BA_NONE && R.st == BR_OFFER, "an offer waits for the operator");
    over("N0BIC DE K1ABC K1ABC K", 0); a = run(3000); CHECK(a == BA_NONE && R.st == BR_OFFER && R.step == BS_REPLY, "their repeat: still the reply");
    bs_sent(&R, now, BS_REPLY);
    over("N0BIC DE K1ABC UR 579 579 BK", 0); a = run(3000); CHECK(a == BA_OFFER && R.step == BS_CONFIRM, "offer confirm %d %d", a, R.step);
    over("N0BIC DE K1ABC TNX QSO 73 SK", 0); a = run(3000); CHECK(a == BA_OFFER && R.step == BS_CLOSE, "their 73 while confirm is offered: close %d %d", a, R.step);
    CHECK(bs_sent(&R, now, BS_CLOSE) == BA_DONE, "tapped close: done"); bs_end(&R, now, 1);
    /* operator overs: typing while the script waits restarts the wait */
    over("N0BIC DE W2AAA K", 0); run(3000); bs_sent(&R, now, BS_REPLY);
    now += 20000; CHECK(bs_sent(&R, now, -1) == BA_NONE && R.step == BS_REPLY && R.t_wait == now, "operator over: wait again");
    a = run(20000); CHECK(a == BA_NONE, "no attempt 20 s after the operator's over");
    bs_halt(&R);

    /* 6. Contest: a lone call sign in the CQ's listen window is a caller (anycall); strict (anycall=1, a user setting
     *    since the starter Contest takes call-less exchanges, 2026-12-11): an over without a call is not ours */
    F.sc[0] = F.sc[2]; F.sc[0].anycall = 1; bs_start(&R, &F.sc[0]);
    over("K2DEF K2DEF", 0); a = run(8000);
    CHECK(a == BA_SEND && R.step == BS_REPLY && !strcmp(R.dx, "K2DEF") && !strcmp(mac(R.step), "{DX} {RST} {LOC} {LOC}"), "contest caller %d %d %s", a, R.step, R.dx);
    bs_sent(&R, now, R.step);
    over("TU 599 EM73 EM73", 0); a = run(8000); CHECK(a == BA_NONE, "contest exchange without a call: not for us");
    over("N0BIC 599 FN42 FN42", 0); a = run(8000); CHECK(a == BA_SEND && R.step == BS_CLOSE && !strcmp(mac(R.step), "TU {CALL} TEST"), "TU %d %d", a, R.step);
    bs_halt(&R);
    /* 6b. anycall=2 (the user setting): the caller's exchange may come without a call; it must carry a report */
    F.sc[0] = F.sc[2]; F.sc[0].anycall = 2; bs_start(&R, &F.sc[0]);
    over("K2DEF K2DEF", 0); a = run(8000); CHECK(a == BA_SEND && R.step == BS_REPLY && !strcmp(R.dx, "K2DEF"), "anycall=2 caller %d %d", a, R.step);
    bs_sent(&R, now, R.step);
    over("TU FN42 FN42 K", 0); a = run(8000); CHECK(a == BA_NONE, "anycall=2: call-less over without a report: not taken %d", a);
    over("K9XX 599 FN42 FN42 K", 0); a = run(8000); CHECK(a == BA_NONE, "anycall=2: an exchange to another call: not taken %d", a);
    over("CQ TEST 599", 0); a = run(8000); CHECK(a == BA_NONE, "anycall=2: a CQ is no exchange %d", a);
    over("TU 599 FN42 FN42 K", 0); a = run(8000);
    CHECK(a == BA_SEND && R.step == BS_CLOSE && !strcmp(R.dx, "K2DEF") && !strcmp(mac(R.step), "TU {CALL} TEST"), "anycall=2: call-less exchange taken %d %d", a, R.step);
    CHECK(bs_sent(&R, now, BS_CLOSE) == BA_DONE, "anycall=2: TU sent, done"); bs_end(&R, now, 1);
    bs_halt(&R);
    { /* 5NN counts as a report; after the reply only (a call-less over while we call CQ is no caller) */
        bs_start(&R, &F.sc[0]); over("TU 5NN FN42", 0); CHECK(run(8000) == BA_NONE && R.st == BR_CQ, "anycall=2: call-less over during CQ: no caller");
        over("W4AAA W4AAA", 0); run(8000); bs_sent(&R, now, R.step);
        over("TU 5NN FN42 K", 0); a = run(8000); CHECK(a == BA_SEND && R.step == BS_CLOSE, "anycall=2: 5NN exchange %d %d", a, R.step);
        bs_halt(&R);
    }
    { /* written and read back as anycall=2; the starter's Contest takes call-less exchanges (2, owner 2026-12-11) */
        char b[512]; struct bs_file G; int n = bs_section(&F, 0, b); b[n] = 0;
        CHECK(strstr(b, "anycall=2\r\n") != 0, "anycall=2 written");
        bs_parse(&G, b); CHECK(G.sc[0].anycall == 2, "anycall=2 read back");
        struct bs_file Z; bs_seed(&Z); CHECK(Z.sc[2].anycall == 2, "starter Contest: anycall=2 (call-less exchange)");
    }
    F.sc[0] = F.sc[2];
    /* without anycall a lone call is no caller */
    F.sc[0] = F.sc[1]; bs_start(&R, &F.sc[0]); over("K1ABC K1ABC", 0); CHECK(run(8000) == BA_NONE, "no anycall");
    bs_halt(&R);

    /* 7. Hunt: listens (no CQ), answers a CQ; a touch on a call answers that call */
    F.sc[0] = F.sc[5]; CHECK(bs_start(&R, &F.sc[0]) == 0 && R.st == BR_HUNT, "hunt");
    over("CQ CQ DE VK2XX VK2XX K", 0); a = run(3000); CHECK(a == BA_SEND && R.step == BS_ANSWER && !strcmp(R.dx, "VK2XX"), "hunt answers");
    bs_halt(&R); bs_start(&R, &F.sc[0]);
    a = bs_pick(&R, &F.sc[0], "JA1ZZZ"); CHECK(a == BA_SEND && R.step == BS_ANSWER && !strcmp(R.dx, "JA1ZZZ") && R.path == 1, "touch answers");
    bs_halt(&R);
    F.sc[0] = F.sc[1]; bs_start(&R, &F.sc[0]);                   /* Quick QSO calling CQ: a touched call is a caller  */
    a = bs_pick(&R, &F.sc[0], "W3XYZ"); CHECK(a == BA_SEND && R.step == BS_REPLY && R.path == 0, "touch while CQ: reply");
    bs_halt(&R);
    /* a script with neither cq nor answer cannot start */
    { struct bs_script z; memset(&z, 0, sizeof z); CHECK(bs_start(&R, &z) == -1, "empty script refused"); }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
