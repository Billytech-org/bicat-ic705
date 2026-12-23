/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/autoseq.h: full-auto QSO, semi-auto CQ answering, JT4 / JS8 styles, worked-today block,
 * cooldown, prefix filters, the CQ-word filter, priorities, rest period, TX audio window, one ADIF record per QSO, card full, the log scan.
 *   gcc -O1 -Wall -o t_autoseq t_autoseq.c && ./t_autoseq        (prints PASS / FAIL lines, exit 1 on a failure) */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

struct icap_time { uint16_t year; uint8_t mon, day, hour, min, sec, wday; };
struct icap_radio { uint32_t freq_hz, sub_freq_hz; uint8_t mode, is_tx, reserved[2]; };
static struct icap_time T = { 2026, 12, 8, 12, 0, 0, 2 };
static char LOGF[8192]; static int logn, log_full, opened_w;
static char TXF[96] = "st=0 err=4 n=0 beacon=0 owner=0 clk=1 gate=7";
static int rd_pos[4], rd_which[4];
static char SENDF[64]; static int send_full;          /* AUTOSEND.TXT; send_full: the card refuses to empty it */
static int f_open(const char *n, int m)
{
    int fd = 0; while (fd < 4 && rd_which[fd]) fd++;
    if (fd == 4) return -2;
    if (!strcmp(n, "@TX")) { rd_which[fd] = 2; rd_pos[fd] = 0; return fd; }
    if (!strcmp(n, "AUTOSEND.TXT")) {
        if ((m & 15) == 0) { if (!SENDF[0]) return -3; rd_which[fd] = 4; rd_pos[fd] = 0; return fd; }
        if (send_full) return -13;
        SENDF[0] = 0; rd_which[fd] = 5; return fd;
    }
    if (strcmp(n, "LOGS\\ICAPQSO.ADI")) return -3;
    if ((m & 15) == 0 && !logn) return -3;
    rd_which[fd] = (m & 15) ? 3 : 1; rd_pos[fd] = 0; if (m & 15) opened_w++;
    return fd;
}
static int f_read(int fd, void *b, uint32_t n)
{
    const char *src = rd_which[fd] == 2 ? TXF : rd_which[fd] == 4 ? SENDF : LOGF;
    int len = rd_which[fd] == 2 ? (int)strlen(TXF) : rd_which[fd] == 4 ? (int)strlen(SENDF) : logn;
    int k = len - rd_pos[fd]; if (k > (int)n) k = (int)n; if (k < 0) k = 0;
    memcpy(b, src + rd_pos[fd], (size_t)k); rd_pos[fd] += k; return k;
}
static int f_write(int fd, const void *b, uint32_t n) { (void)fd; if (log_full) return -13; memcpy(LOGF + logn, b, n); logn += (int)n; return (int)n; }
static int f_close(int fd) { rd_which[fd] = 0; return 0; }
static int clock_now(struct icap_time *t) { *t = T; return 0; }
static int icap_radio_state(struct icap_radio *r) { memset(r, 0, sizeof *r); r->mode = 0x11; r->freq_hz = 14080000; return 0; }
#define AS_OPEN(n, m)     f_open(n, m)
#define AS_READ(f, b, n)  f_read(f, b, n)
#define AS_WRITE(f, b, n) f_write(f, b, n)
#define AS_CLOSE(f)       f_close(f)
#define AS_CLOCK(t)       clock_now(t)
static uint32_t FREQ = 14080000u; static char OUTL[4096];
#define AS_FREQ()         FREQ
#define AS_OUT(s)         (strcat(OUTL, s), strcat(OUTL, "\n"))
#include "../autoseq.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void adv(int s) { int t = T.hour * 3600 + T.min * 60 + T.sec + s; if (t >= 86400) { t -= 86400; T.day++; } T.hour = (uint8_t)(t / 3600); T.min = (uint8_t)(t / 60 % 60); T.sec = (uint8_t)(t % 60); }
static int count(const char *h, const char *n) { int c = 0; for (const char *p = h; (p = strstr(p, n)); p++) c++; return c; }
static struct autoseq A; static struct as_ent TAB[64];
static void init(const char *cfg, int style)
{
    as_init(&A, cfg, "N0CALL", "EM73", style == AS_JT4 ? "JT4" : "FT4", style == AS_JT4 ? "JT4A" : "", style, TAB, sizeof TAB);
}
/* one slot of parity par: decodes (msg, snr) then the slot end; returns what we send in the following slot (or "") */
static const char *slot(int par, const char *const *msgs, const int *snr, int n, int sent_ok)
{
    static char out[48];
    for (int i = 0; i < n; i++) as_rx(&A, msgs[i], snr[i], 1200 + 100 * i, par);
    as_slot_end(&A); adv(15);
    out[0] = 0;
    if (as_want_tx(&A, par ^ 1)) { strcpy(out, A.tx); as_sent(&A, sent_ok); }
    adv(15);
    return out;
}
#define S1(par, m, s) slot(par, (const char *[]){ m }, (int[]){ s }, 1, 1)
#define S0(par) slot(par, 0, 0, 0, 1)

static int refuse_slots(const char *m) { return strstr(m, "POTA") || strstr(m, "TNX") ? -1 : 0; }
int main(void)
{
    /* distance and markers */
    CHECK(as_km("EM73", "JO62") > 7300 && as_km("EM73", "JO62") < 7900, "EM73-JO62 %d km", as_km("EM73", "JO62"));
    CHECK(as_km("EM73", "FN42") > 1350 && as_km("EM73", "FN42") < 1600, "EM73-FN42 %d km", as_km("EM73", "FN42"));
    CHECK(as_km("JO62QM", "JO62QM") == 0 && as_km("EM73", "") < 0, "same / missing locator");
    CHECK(as_km("FN31", "PM95") > 10500 && as_km("FN31", "PM95") < 11200, "FN31-PM95 %d km", as_km("FN31", "PM95"));

    /* 1. full auto: listen one slot, call the first CQ heard (priority: order), report, 73, one ADIF record */
    init("auto=2\r\ntries=3\r\n", AS_FT);
    as_start(&A);
    CHECK(A.st == AS_S_SEARCH && !as_want_tx(&A, 1), "full auto starts by listening");
    const char *r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ DL1XYZ JO62" }, (int[]){ -10, -3 }, 2, 1);
    CHECK(!strcmp(r, "K1ABC N0CALL EM73"), "call the first CQ: '%s'", r);
    r = S1(0, "N0CALL K1ABC -12", -11);
    CHECK(!strcmp(r, "K1ABC N0CALL R-11"), "R-report: '%s'", r);
    r = S1(0, "N0CALL K1ABC RR73", -11);
    CHECK(!strcmp(r, "K1ABC N0CALL 73"), "73 after RR73: '%s'", r);
    CHECK(count(LOGF, "<EOR>") == 1 && strstr(LOGF, "<CALL:5>K1ABC") && strstr(LOGF, "<RST_SENT:3>-11") && strstr(LOGF, "<RST_RCVD:3>-12")
          && strstr(LOGF, "<GRIDSQUARE:4>FN42") && strstr(LOGF, "<MODE:3>FT4") && strstr(LOGF, "<EOH>") && strstr(LOGF, "<FREQ:9>14.080000"),
          "ADIF record: %s", LOGF);
    CHECK(A.st == AS_S_SEARCH, "after the QSO: search again (st %d)", A.st);
    /* worked today: K1ABC is not called again; DL1XYZ is */
    r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ DL1XYZ JO62" }, (int[]){ 5, -3 }, 2, 1);
    CHECK(!strcmp(r, "DL1XYZ N0CALL EM73"), "worked today skipped: '%s'", r);
    char mk[32]; as_mark(&A, "CQ K1ABC FN42", mk, sizeof mk); CHECK(strstr(mk, "wkd") != 0, "worked mark '%s'", mk);
    as_mark(&A, "CQ DL1XYZ JO62", mk, sizeof mk); CHECK(strstr(mk, "DX 7") != 0, "DX mark '%s'", mk);
    as_mark(&A, "CQ W1AW FN31", mk, sizeof mk); CHECK(mk[0] == 0, "no mark '%s'", mk);
    /* DL1XYZ does not answer: tries 3, then cooldown and the next station / CQ */
    r = S0(0); CHECK(!strcmp(r, "DL1XYZ N0CALL EM73"), "try 2 '%s'", r);
    r = S0(0); CHECK(!strcmp(r, "DL1XYZ N0CALL EM73"), "try 3 '%s'", r);
    r = S0(0); CHECK(r[0] == 0 && A.st == AS_S_SEARCH && as_cooling(&A, "DL1XYZ"), "gave up after 3 tries: '%s' st %d", r, A.st);
    r = slot(0, (const char *[]){ "CQ DL1XYZ JO62" }, (int[]){ 0 }, 1, 1);
    CHECK(!strcmp(r, "CQ N0CALL EM73"), "cooldown blocks the re-call, CQ instead: '%s'", r);
    adv(11 * 60);
    CHECK(!as_cooling(&A, "DL1XYZ"), "10 min cooldown over");
    /* CQ x tries, then the new candidate */
    S0(0); S0(0);
    r = slot(0, (const char *[]){ "CQ DL1XYZ JO62" }, (int[]){ 0 }, 1, 1);
    CHECK(!strcmp(r, "DL1XYZ N0CALL EM73"), "after the cooldown: '%s'", r);
    as_halt(&A);
    CHECK(count(LOGF, "<EOR>") == 1, "still one record");

    /* 2. filters and priorities */
    init("auto=2\r\npri=1\r\ninc=K W\r\nexc=K1\r\n", AS_FT);
    as_start(&A);
    r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ DL1XYZ JO62", "CQ W9AAA EN52", "CQ K5ZZ EM10" }, (int[]){ 10, 9, -20, -5 }, 4, 1);
    CHECK(!strcmp(r, "K5ZZ N0CALL EM73"), "ONLY K/W, SKIP K1, strongest: '%s'", r);
    CHECK(as_refuse(&A, "DL1XYZ") && as_refuse(&A, "K1ABC") && !as_refuse(&A, "W9AAA"), "refuse reasons");
    as_halt(&A);
    /* CQ-word filter (cqw=, owner 2026-12-11: hunting POTA / SOTA activators): only CQs with a listed word */
    init("auto=2\r\npri=1\r\ncqw=pota SOTA\r\n", AS_FT);
    as_start(&A);
    r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ DX W9AAA EN52", "CQ POTA K5ZZ EM10", "CQ SOTA W7XX DN31", "CQ POTAS K2BB FN20" }, (int[]){ 10, 9, -20, -12, 5 }, 5, 1);
    CHECK(!strcmp(r, "W7XX N0CALL EM73"), "cqw=POTA SOTA, strongest of the two: '%s'", r);
    as_halt(&A);
    init("auto=2\r\npri=1\r\ncqw=POTA\r\n", AS_FT);
    as_start(&A);
    r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ DX W9AAA EN52", "CQ PO K2BB FN20" }, (int[]){ 10, 9, 5 }, 3, 1);
    CHECK(!r[0] || !strcmp(r, "CQ N0CALL EM73"), "cqw=POTA, none heard: no call, '%s'", r);
    CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "CQ N0CALL EM73"), "cqw=POTA, none heard: our own CQ (st %d '%s')", A.st, A.tx);
    as_halt(&A);
    init("auto=2\r\npri=1\r\ncqw=POTA CQ\r\n", AS_FT);
    as_start(&A);
    r = slot(0, (const char *[]){ "CQ DX W9AAA EN52", "CQ K4QQ EM64", "CQ POTA K5ZZ EM10" }, (int[]){ 9, 10, -20 }, 3, 1);
    CHECK(!strcmp(r, "K4QQ N0CALL EM73"), "cqw=POTA CQ: a plain CQ too, not CQ DX: '%s'", r);
    as_halt(&A);
    { struct as_cfg c; as_cfg_parse(&c, "cqw=POTA SOTA  \r\nclassic=1\r\n"); CHECK(!c.cqword[0], "classic clears cqw");
      as_cfg_parse(&c, "cqw=POTA SOTA  \r\n"); CHECK(!strcmp(c.cqword, "POTA SOTA"), "cqw parsed '%s'", c.cqword); }
    init("auto=2\r\npri=2\r\n", AS_FT);
    as_start(&A);
    r = slot(0, (const char *[]){ "CQ K1ABC FN42", "CQ VK2XX QF56", "CQ DL1XYZ JO62", "CQ NOGRID" }, (int[]){ 10, -20, -5, 3 }, 4, 1);
    CHECK(!strcmp(r, "VK2XX N0CALL EM73"), "farthest: '%s'", r);
    as_halt(&A);
    init("auto=2\r\ncool=0\r\ntries=1\r\n", AS_FT);              /* cooldown for the rest of the day                 */
    as_start(&A);
    r = S1(0, "CQ ZS6AA KG33", -1); CHECK(!strcmp(r, "ZS6AA N0CALL EM73"), "%s", r);
    r = S0(0); adv(3 * 3600);
    CHECK(as_cooling(&A, "ZS6AA"), "day cooldown holds 3 h later");
    T.day++; CHECK(!as_cooling(&A, "ZS6AA"), "next UTC day: free"); T.day--;
    as_halt(&A);

    /* 3. semi-auto CQ: a caller is answered, RR73, one record; CQ again; a repeated R-report gets RR73, not a 2nd log */
    logn = 0; memset(LOGF, 0, sizeof LOGF);
    init("auto=1\r\nhzlo=500\r\nhzhi=2000\r\n", AS_FT);
    A.tx_hz = 2500; as_start(&A);
    CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "CQ N0CALL EM73") && A.tx_hz == 2000, "semi CQ, TX Hz in window: %s %d", A.tx, A.tx_hz);
    as_sent(&A, 1);
    int par = A.tx_par ^ 1;
    r = slot(par, (const char *[]){ "N0CALL W1AW FN31" }, (int[]){ -7 }, 1, 1);
    CHECK(!strcmp(r, "W1AW N0CALL -07"), "report to the caller: '%s'", r);
    r = slot(par, (const char *[]){ "N0CALL W1AW R-09" }, (int[]){ -7 }, 1, 1);
    CHECK(!strcmp(r, "W1AW N0CALL RR73") && count(LOGF, "<EOR>") == 1, "RR73 + logged: '%s'", r);
    r = slot(par, (const char *[]){ "N0CALL W1AW R-09" }, (int[]){ -7 }, 1, 1);
    CHECK(!strcmp(r, "W1AW N0CALL RR73") && count(LOGF, "<EOR>") == 1, "repeated R-report: RR73 again, no 2nd log: '%s' %d", r, count(LOGF, "<EOR>"));
    r = S1(par, "N0CALL W1AW 73", -7);
    CHECK(!strcmp(r, "CQ N0CALL EM73"), "back to CQ: '%s'", r);
    CHECK(strstr(LOGF, "<CALL:4>W1AW") && strstr(LOGF, "<RST_RCVD:3>-09"), "W1AW logged");

    /* 4. cancelled TX logs nothing; card full is reported */
    logn = 0; memset(LOGF, 0, sizeof LOGF);
    init("auto=0\r\n", AS_FT);
    as_touch(&A, "CQ JA1ZZZ PM95", -12, 900, 0);
    CHECK(as_want_tx(&A, 1) && !strcmp(A.tx, "JA1ZZZ N0CALL EM73"), "manual touch: %s", A.tx); as_sent(&A, 1);
    r = slot(0, (const char *[]){ "N0CALL JA1ZZZ -15" }, (int[]){ -12 }, 1, 1);
    CHECK(!strcmp(r, "JA1ZZZ N0CALL R-12"), "manual: R-report goes by itself: '%s'", r);
    r = slot(0, (const char *[]){ "N0CALL JA1ZZZ RR73" }, (int[]){ -12 }, 1, 0);
    CHECK(!strcmp(r, "JA1ZZZ N0CALL 73") && logn == 0, "cancelled 73: no record (%d)", logn);
    log_full = 1;
    CHECK(as_want_tx(&A, 1), "73 again"); as_sent(&A, 1);
    CHECK(strstr(A.why, "card full") != 0 && logn == 0, "card full: '%s'", A.why);
    log_full = 0;

    /* 5. JT4 style: report -1..-30, RRR */
    init("auto=1\r\n", AS_JT4);
    as_start(&A); as_want_tx(&A, A.tx_par); as_sent(&A, 1); par = A.tx_par ^ 1;
    r = slot(par, (const char *[]){ "N0CALL OK1AA JN79" }, (int[]){ 3 }, 1, 1);
    CHECK(!strcmp(r, "OK1AA N0CALL -01"), "JT4 report clamp: '%s'", r);
    r = slot(par, (const char *[]){ "N0CALL OK1AA R-15" }, (int[]){ -20 }, 1, 1);
    CHECK(!strcmp(r, "OK1AA N0CALL RRR"), "JT4 RRR: '%s'", r);
    CHECK(strstr(LOGF, "<SUBMODE:4>JT4A") != 0, "JT4 submode logged");

    /* 6. rest period: run 1 min, rest 2 min */
    init("auto=1\r\nrun=1\r\nrest=2\r\n", AS_FT);
    as_start(&A);
    CHECK(as_want_tx(&A, A.tx_par), "CQ before the rest"); as_sent(&A, 1);
    adv(61);
    CHECK(!as_want_tx(&A, A.tx_par) && A.st == AS_S_REST, "rest after 1 min (st %d)", A.st);
    char stl[80]; as_status(&A, stl, sizeof stl); CHECK(strstr(stl, "REST 1:59") || strstr(stl, "REST 2:00"), "status '%s'", stl);
    adv(60); CHECK(!as_want_tx(&A, A.tx_par), "still resting");
    r = slot(A.tx_par ^ 1, (const char *[]){ "N0CALL W1AW FN31" }, (int[]){ -7 }, 1, 1);
    CHECK(r[0] == 0, "no answer during the rest: '%s'", r);
    adv(60); CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "CQ N0CALL EM73"), "resumed CQ after the rest: st %d", A.st);

    /* 7. the log scan: worked before (other day), worked today */
    strcpy(LOGF, "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <EOH>\r\n<CALL:4>K9XX <QSO_DATE:8>20251001 <EOR>\r\n<call:5>VE3AB <qso_date:8>20261208 <eor>\r\n");
    logn = (int)strlen(LOGF);
    init("auto=2\r\n", AS_FT);
    CHECK(as_flags(&A, "K9XX") == AS_F_WB && as_flags(&A, "VE3AB") == (AS_F_WB | AS_F_WT), "scan flags %u %u", as_flags(&A, "K9XX"), as_flags(&A, "VE3AB"));
    CHECK(!as_refuse(&A, "K9XX") && as_refuse(&A, "VE3AB"), "worked before: may call; worked today: not");

    /* 8. gate reasons */
    CHECK(as_gate(0) == 4 && strstr(as_why(4), "DATA MOD"), "own app: err=4");
    CHECK(as_gate(1) == 4, "decoder app: gate 7 in USB-D = DATA MOD");
    strcpy(TXF, "st=0 err=0 n=0 beacon=0 owner=1 clk=1 gate=0"); CHECK(as_gate(1) == 20, "STOP latched");
    strcpy(TXF, "st=0 err=0 n=0 beacon=0 owner=0 clk=1 gate=3"); CHECK(as_gate(1) == 2, "not armed");

    /* 9. settings parse: clamps */
    struct as_cfg c; as_cfg_parse(&c, "tries=40\r\nhzlo=2790\r\nhzhi=100\r\ninc=K W  \r\ncool=2\r\n");
    CHECK(c.tries == 15 && c.hz_lo == 2700 && c.hz_hi == 2800 && !strcmp(c.inc, "K W") && c.cool == AS_COOL_30, "cfg %d %d %d '%s'", c.tries, c.hz_lo, c.hz_hi, c.inc);

    char ct[200] = "dec=1\r\nauto=2\r\nexc=K1\r\n";
    as_cfg_put(ct, sizeof ct, "auto", "0"); as_cfg_put(ct, sizeof ct, "inc", "W");
    CHECK(!strcmp(ct, "dec=1\r\nexc=K1\r\nauto=0\r\ninc=W\r\n"), "cfg_put '%s'", ct);
    char ct2[40] = "dec=0"; as_cfg_put(ct2, sizeof ct2, "dec", "1"); CHECK(!strcmp(ct2, "dec=1\r\n"), "cfg_put last line '%s'", ct2);

    /* 10. beyond BI1BIF: queue, per-band, watch list, schedule, strip, stats, log line, classic */
    logn = 0; memset(LOGF, 0, sizeof LOGF); OUTL[0] = 0;
    init("auto=1\r\n", AS_FT);
    as_touch(&A, "CQ K1ABC FN42", -10, 1200, 0);
    CHECK(as_touch(&A, "CQ W1AW FN31", -5, 900, 0) == 0 && as_touch(&A, "CQ VE3XX FN03", -5, 700, 0) == 0 && A.nq == 2, "queued 2 (%d) %s", A.nq, A.why);
    char sl[96]; as_strip(&A, 4200, 1, sl, sizeof sl); CHECK(strstr(sl, "TX in 4.2 s call K1ABC 1/5 +2 queued") != 0, "strip '%s'", sl);
    as_want_tx(&A, 1); as_sent(&A, 1);
    r = slot(0, (const char *[]){ "N0CALL K1ABC -10" }, (int[]){ -9 }, 1, 1);
    r = slot(0, (const char *[]){ "N0CALL K1ABC RR73" }, (int[]){ -9 }, 1, 1);
    CHECK(!strcmp(r, "K1ABC N0CALL 73") && A.st == AS_S_CALL && !strcmp(A.q.dx, "W1AW"), "after the QSO the queue: W1AW (%s, st %d)", A.q.dx, A.st);
    CHECK(strstr(OUTL, "QSO K1ABC FN42 sent -09 rcvd -10 FT4 ") != 0 && strstr(OUTL, " kHz") != 0, "log line: %s", OUTL);
    as_halt(&A); CHECK(A.nq == 0, "HALT empties the queue");
    /* per band: K1ABC worked today on 20 m, not on 40 m */
    CHECK(as_refuse(&A, "K1ABC") != 0, "worked on 20 m");
    FREQ = 7074000u; as_slot_end(&A); CHECK(A.band == 4 && !as_refuse(&A, "K1ABC"), "40 m: a new station (band %d)", A.band);
    FREQ = 14074000u; as_slot_end(&A); CHECK(A.band == 6 && as_refuse(&A, "K1ABC"), "20 m again: worked");
    char st2[80]; as_stats(&A, st2, sizeof st2); CHECK(strstr(st2, "QSO 1 called 2") != 0, "stats '%s'", st2);
    /* watch list: alert once, and full auto calls the watched station before a stronger one */
    OUTL[0] = 0; init("auto=2\r\nwatch=VK ZL1ABC\r\n", AS_FT); as_start(&A);
    r = slot(0, (const char *[]){ "CQ DL1XYZ JO62", "CQ VK2XX QF56" }, (int[]){ 10, -20 }, 2, 1);
    CHECK(!strcmp(r, "VK2XX N0CALL EM73") && strstr(OUTL, "WATCH: CQ VK2XX QF56") && A.n.alerts == 1, "watched first: '%s' / %s", r, OUTL);
    as_rx(&A, "CQ VK2XX QF56", -20, 900, 0); CHECK(A.n.alerts == 1, "one alert per call");
    as_halt(&A);
    /* schedule: CQ only in the first 2 of every 5 minutes */
    init("auto=1\r\nsched=5\r\nslen=2\r\n", AS_FT); as_start(&A);
    CHECK(as_want_tx(&A, A.tx_par), "CQ inside the window"); as_sent(&A, 1);
    adv(150); CHECK(!as_want_tx(&A, A.tx_par) && strstr(A.why, "CQ window in 2:30"), "outside: '%s'", A.why);
    {   char sl[96]; as_strip(&A, 700, A.tx_par, sl, sizeof sl);  /* emulator 2026-12-10: the strip said "TX in 0.7 s CQ" */
        CHECK(!strstr(sl, "TX in") && strstr(sl, "RX CQ") && strstr(sl, "CQ window in"), "strip outside the window: '%s'", sl);
        CHECK(!as_will_tx(&A, A.tx_par), "no TX announced outside the window"); }
    adv(150); CHECK(as_want_tx(&A, A.tx_par), "next window");
    {   char sl[96]; as_strip(&A, 700, A.tx_par, sl, sizeof sl); CHECK(strstr(sl, "TX in 0.7 s CQ") != 0, "strip inside: '%s'", sl); }
    as_halt(&A);
    /* classic: manual, 8 tries, no marks / queue / rest / strip */
    init("classic=1\r\nauto=2\r\nrun=5\r\nqueue=1\r\n", AS_FT);
    CHECK(A.c.mode == AS_MANUAL && A.c.tries == 8 && !A.c.run && !A.c.queue && !A.c.dx_km && !A.c.strip, "classic settings");
    as_mark(&A, "CQ DL1XYZ JO62", mk, sizeof mk); CHECK(mk[0] == 0, "classic: no marks");

    /* user slots (docs/AUTOSEQ.md section 8): the CQ word, the closing text, one message once from AUTOSEND.TXT */
    init("auto=1\r\ncqslot=2\r\nslot1=TNX 73 GL\r\nslot2=CQ POTA\r\nendslot=1\r\n", AS_FT); as_start(&A);
    CHECK(!strcmp(A.tx, "CQ POTA N0CALL EM73") && A.c.cqs == 2 && A.c.ends == 1, "CQ slot: '%s'", A.tx);
    CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "CQ POTA N0CALL EM73"), "the CQ goes out with its word"); as_sent(&A, 1);
    r = S1(A.tx_par ^ 1, "N0CALL K1ABC FN42", -7); CHECK(!strcmp(r, "K1ABC N0CALL -07"), "answer to CQ POTA: '%s'", r);
    r = S1(A.tx_par ^ 1, "N0CALL K1ABC R-11", -7); CHECK(!strcmp(r, "K1ABC N0CALL RR73"), "RR73 stays fixed: '%s'", r);
    as_halt(&A); init("auto=1\r\nendslot=1\r\nslot1=TNX 73 GL\r\n", AS_FT);
    CHECK(as_touch(&A, "CQ W7AAA DM42", -3, 1500, 0) == 0 && as_want_tx(&A, 1) && !strcmp(A.tx, "W7AAA N0CALL EM73"), "call W7AAA"); as_sent(&A, 1);
    r = S1(0, "N0CALL W7AAA -11", -3); CHECK(!strcmp(r, "W7AAA N0CALL R-03"), "R-report '%s'", r);
    r = S1(0, "N0CALL W7AAA RR73", -3);
    CHECK(!strcmp(r, "TNX 73 GL") && A.logged == 1, "closing slot after their RR73: '%s' logged %d", r, A.logged);
    as_halt(&A);
    /* the app's packer refuses a slot: back to the protocol's message */
    init("auto=1\r\ncqslot=1\r\nslot1=CQ POTA\r\nendslot=2\r\nslot2=TNX 73 GL\r\n", AS_FT); A.pack_ok = refuse_slots; as_start(&A);
    CHECK(!strcmp(A.tx, "CQ N0CALL EM73") && strstr(A.why, "CQ slot cannot be sent"), "bad CQ slot: '%s' / %s", A.tx, A.why);
    as_sent(&A, 1); r = S1(A.tx_par ^ 1, "N0CALL K1ABC FN42", -7); r = S1(A.tx_par ^ 1, "N0CALL K1ABC RR73", -7);
    CHECK(!strcmp(r, "K1ABC N0CALL 73"), "bad closing slot: plain 73 '%s'", r);
    as_halt(&A);
    /* send once: taken from AUTOSEND.TXT (file emptied), sent at the first TX after the start, then the CQ goes on */
    strcpy(SENDF, "FT4 QRT 73 ALL\r\n"); init("auto=1\r\n", AS_FT);
    CHECK(A.uo == 1 && !strcmp(A.one, "QRT 73 ALL") && !SENDF[0], "once taken: uo %d '%s' file '%s'", A.uo, A.one, SENDF);
    CHECK(!as_want_tx(&A, 0) && !as_want_tx(&A, 1), "nothing before the start");
    as_start(&A); CHECK(A.uo == 2 && strstr(A.why, "next TX once: QRT 73 ALL"), "armed: %s", A.why);
    CHECK(as_will_tx(&A, A.tx_par) && as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "QRT 73 ALL"), "once: '%s'", A.tx);
    as_sent(&A, 0); CHECK(A.uo == 2, "refused: still armed");
    CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "QRT 73 ALL"), "once again after a refusal"); as_sent(&A, 1);
    CHECK(A.uo == 0 && !A.one[0] && A.cqn == 0 && as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "CQ N0CALL EM73"), "then CQ: '%s' cqn %u", A.tx, A.cqn);
    as_halt(&A);
    strcpy(SENDF, "FT8 TNX 73\r\n"); init("auto=1\r\n", AS_FT); CHECK(A.uo == 0 && !strcmp(SENDF, "FT8 TNX 73\r\n"), "another app's message stays");
    send_full = 1; strcpy(SENDF, "FT4 TNX 73\r\n"); init("auto=1\r\n", AS_FT); CHECK(A.uo == 0, "not emptied: not taken (never twice)"); send_full = 0;
    strcpy(SENDF, "FT4 TNX 73\r\n"); init("auto=1\r\n", AS_FT); as_start(&A); as_halt(&A); CHECK(A.uo == 0, "HALT drops an armed message");
    strcpy(SENDF, "FT4 TNX 73\r\n"); init("classic=1\r\ncqslot=1\r\nslot1=CQ DX\r\n", AS_FT); as_start(&A);
    CHECK(A.uo == 0 && !strcmp(A.tx, "CQ N0CALL EM73"), "classic: no slots '%s'", A.tx); SENDF[0] = 0;
    /* full auto: the once message goes out while it searches, then the station of the slot is called */
    strcpy(SENDF, "FT4 QRV 20M\r\n"); init("auto=2\r\n", AS_FT); as_start(&A);
    CHECK(as_want_tx(&A, A.tx_par) && !strcmp(A.tx, "QRV 20M"), "full auto once '%s'", A.tx); as_sent(&A, 1);
    r = S1(0, "CQ W5XYZ EM12", -5); CHECK(!strcmp(r, "W5XYZ N0CALL EM73"), "then the search: '%s'", r);
    as_halt(&A);
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
