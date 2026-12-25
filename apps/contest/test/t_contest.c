/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of CONTEST.APP's log (apps/contest/ctlog.h), the Cabrillo writer (apps/common/cabrillo.h) and the settings
 * reader (apps/common/kvstr.h) on an in-memory card: the exchange of each kind, dupes by the three rules, serials,
 * points, multipliers and the claimed score, the rate, FIX / DEL / NEW and the working log read back, the FT pick-up,
 * and the export (Cabrillo 3.0 + ADIF). Writes the exported files to OUTDIR for cab_check.py (the second reader).
 *   cc -O1 -Wall -o t_contest t_contest.c && ./t_contest [OUTDIR]       (exit 0 = all pass) */
#include "memcard.h"
#include "../ctlog.h"
#include "../../common/kvstr.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct ct_qso REC[CT_NREC];
static struct ctlog L;
static void fresh(int kind, const char *sent)
{
    for (int i = 0; i < NF; i++) F[i].used = 0;
    ct_init(&L, REC, CT_NREC, "N0TEST", "EM73AB");
    ct_new(&L, kind, sent, 20260627, 180000);
}
static int add(const char *call, const char *exch, uint32_t time, uint32_t khz, const char *mode)
{
    struct ct_qso q; memset(&q, 0, sizeof q);
    snprintf(q.call, sizeof q.call, "%s", call); snprintf(q.exch, sizeof q.exch, "%s", exch);
    snprintf(q.mode, sizeof q.mode, "%s", mode); q.date = 20260627; q.time = time; q.khz = khz;
    return ct_log(&L, &q);
}
static int count(const char *text, const char *s) { int n = 0; for (const char *p = text; (p = strstr(p, s)); p++) n++; return n; }

static void test_cabrillo(void)
{
    char f[12];
    cab_freq(f, 7030); CHECK(strcmp(f, "7030") == 0, "7030 kHz: %s", f);
    cab_freq(f, 1812); CHECK(strcmp(f, "1812") == 0, "160 m");
    cab_freq(f, 50125); CHECK(strcmp(f, "50") == 0, "6 m: %s", f);
    cab_freq(f, 144200); CHECK(strcmp(f, "144") == 0, "2 m: %s", f);
    cab_freq(f, 432100); CHECK(strcmp(f, "432") == 0, "70 cm: %s", f);
    CHECK(!strcmp(cab_mode("CW"), "CW") && !strcmp(cab_mode("SSB"), "PH") && !strcmp(cab_mode("AM"), "PH") && !strcmp(cab_mode("FM"), "FM")
          && !strcmp(cab_mode("RTTY"), "RY") && !strcmp(cab_mode("FT8"), "DG") && !strcmp(cab_mode("MFSK"), "DG") && !strcmp(cab_mode("DIGITALVOICE"), "PH"), "modes");
    char b[200];
    int n = cab_qso(b, sizeof b, 14025, "CW", 20260627, 180100, "N0TEST", "1B AL", "K1ABC", "3A CT");
    CHECK(n > 0 && strcmp(b, "QSO: 14025 CW 2026-06-27 1801 N0TEST        1B  AL  K1ABC         3A  CT\r\n") == 0, "QSO line: [%s]", b);
    n = cab_qso(b, sizeof b, 50125, "PH", 20260613, 2359, "N0TEST", "EM73", "N0ABC/R", "FN42");
    CHECK(n > 0 && strcmp(b, "QSO: 50    PH 2026-06-13 0023 N0TEST        EM73 N0ABC/R       FN42\r\n") == 0, "VHF line: [%s]", b);
    CHECK(cab_qso(b, 20, 14025, "CW", 20260627, 180100, "N0TEST", "1B AL", "K1ABC", "3A CT") < 0, "too small: -1");
    struct cab_hdr h = { "ARRL-FD", "N0TEST", "AL", "SINGLE-OP", "", "ALL", "MIXED", "LOW", "", "ONE", "", "", "EM73", "B-ICAT", 410 };
    static char big[1024]; n = cab_header(big, sizeof big, &h);
    CHECK(n > 0 && strncmp(big, "START-OF-LOG: 3.0\r\nCREATED-BY: B-ICAT\r\nCONTEST: ARRL-FD\r\nCALLSIGN: N0TEST\r\n", 70) == 0, "header start:\n%s", big);
    CHECK(strstr(big, "CLAIMED-SCORE: 410\r\n") && !strstr(big, "CATEGORY-ASSISTED") && !strstr(big, "OPERATORS") && strstr(big, "GRID-LOCATOR: EM73\r\n"), "header tags:\n%s", big);
    n = cab_end(b, sizeof b); CHECK(n == 13 && strcmp(b, "END-OF-LOG:\r\n") == 0, "end");
}

static const struct kvs_ck T[] = {
    { "contest", 'c', "FD", 0, 0, "FD WFD SERIAL" }, { "power", 'i', "2", 1, 5, "" }, { "exch", 't', "", 0, 7, "" },
};
static void test_kvstr(void)
{
    char v[3][KVS_VMAX], buf[256];
    for (int i = 0; i < NF; i++) F[i].used = 0;
    CHECK(kvs_load("X.CFG", T, 3, v, buf, sizeof buf) == 0 && !strcmp(v[0], "FD") && !strcmp(v[1], "2") && !v[2][0], "no file: defaults");
    put("X.CFG", "# c\r\ncontest=SERIAL\r\npower=5\r\nexch=1B AL   \r\ncontest=WFD\r\n");
    kvs_load("X.CFG", T, 3, v, buf, sizeof buf);
    CHECK(!strcmp(v[0], "SERIAL") && !strcmp(v[1], "5") && !strcmp(v[2], "1B AL"), "values (first line counts, blanks at the end dropped): %s %s [%s]", v[0], v[1], v[2]);
    put("X.CFG", "contest=SER\npower=6\nexch=0123456789\n");
    kvs_load("X.CFG", T, 3, v, buf, sizeof buf);
    CHECK(!strcmp(v[0], "FD") && !strcmp(v[1], "2") && !strcmp(v[2], "0123456"), "bad choice, out of range: defaults; text cut: %s %s %s", v[0], v[1], v[2]);
    put("X.CFG", "power=-1\npower=3\n"); kvs_load("X.CFG", T, 3, v, buf, sizeof buf); CHECK(!strcmp(v[1], "2"), "the first line counts even when bad");
    put("X.CFG", "power=03x\n"); kvs_load("X.CFG", T, 3, v, buf, sizeof buf); CHECK(!strcmp(v[1], "2"), "not a number");
    strcpy(v[0], "WFD"); strcpy(v[1], "1"); strcpy(v[2], "2O AL");
    CHECK(kvs_save("X.CFG", "# test\r\n", T, 3, v, buf, sizeof buf) == 0, "save");
    CHECK(!strcmp(get("X.CFG"), "# test\r\ncontest=WFD\r\npower=1\r\nexch=2O AL\r\n"), "saved:\n%s", get("X.CFG"));
    char w[3][KVS_VMAX]; kvs_load("X.CFG", T, 3, w, buf, sizeof buf); CHECK(!strcmp(w[2], "2O AL") && !strcmp(w[0], "WFD"), "read back");
    CHECK(kvs_save("X.CFG", "# test\r\n", T, 3, v, buf, 20) == -3, "buffer too small");
}

static void test_exchange(void)
{
    char x[CT_EXLEN];
    CHECK(ct_exch(CT_FD, "3a ct", x) == 0 && !strcmp(x, "3A CT"), "FD 3A CT: %s", x);
    CHECK(ct_exch(CT_FD, "12F  ONE", x) == 0 && !strcmp(x, "12F ONE"), "FD 12F ONE");
    CHECK(ct_exch(CT_FD, "1DDX", x) == 0 && !strcmp(x, "1D DX"), "FD 1DDX: %s", x);
    CHECK(ct_exch(CT_FD, "3G CT", x) && ct_exch(CT_FD, "3A XX", x) && ct_exch(CT_FD, "A CT", x) && ct_exch(CT_FD, "100A CT", x)
          && ct_exch(CT_FD, "0A CT", x) && ct_exch(CT_FD, "3A CT X", x) && ct_exch(CT_FD, "", x) && ct_exch(CT_FD, "3H CT", x), "FD refusals");
    CHECK(ct_exch(CT_WFD, "2o al", x) == 0 && !strcmp(x, "2O AL") && ct_exch(CT_WFD, "1H STX", x) == 0 && ct_exch(CT_WFD, "1A AL", x), "WFD");
    CHECK(ct_exch(CT_SERIAL, "007", x) == 0 && !strcmp(x, "7") && ct_exch(CT_SERIAL, "0", x) && ct_exch(CT_SERIAL, "12A", x) && ct_exch(CT_SERIAL, "123456", x), "serial");
    CHECK(ct_exch(CT_STATE, "on", x) == 0 && !strcmp(x, "ON") && ct_exch(CT_STATE, "dx", x) == 0 && ct_exch(CT_STATE, "ZZ", x) && ct_exch(CT_STATE, "AL AL", x), "state");
    CHECK(ct_exch(CT_CQZ, "05", x) == 0 && !strcmp(x, "5") && ct_exch(CT_CQZ, "41", x) && ct_exch(CT_ITUZ, "90", x) == 0 && ct_exch(CT_ITUZ, "91", x), "zones");
    CHECK(ct_exch(CT_GRID, "fn42", x) == 0 && !strcmp(x, "FN42") && ct_exch(CT_GRID, "EM73ab", x) == 0 && !strcmp(x, "EM73")
          && ct_exch(CT_GRID, "SN42", x) && ct_exch(CT_GRID, "FN4", x) && ct_exch(CT_GRID, "FN42YZ", x), "grid");
    int us = 0, ca = 0;
    for (const char *p = CT_SECT; *p; ) {
        char w[8], t[12]; int k = 0; while (p[k] && p[k] != ' ') { w[k] = p[k]; k++; } w[k] = 0; p += k; while (*p == ' ') p++;
        if (strcmp(w, "DX") == 0) continue;
        snprintf(t, sizeof t, " %s ", w);
        if (strstr(" AB BC GH MB NB NL NS ONE ONN ONS PE QC SK TER ", t)) ca++; else us++;
    }
    CHECK(us == 71 && ca == 14, "ARRL 71 US + RAC 14 sections: %d %d", us, ca);
    int st = 0; for (const char *p = CT_STATES; *p; p++) st += *p == ' '; CHECK(st + 1 == 51 + 13 + 1, "51 + 13 + DX: %d", st + 1);
}

static void test_fd(const char *dir)
{
    fresh(CT_FD, "1b al");
    CHECK(!strcmp(L.sent, "1B AL"), "our exchange normalised: %s", L.sent);
    int a = add("K1ABC", "3A CT", 180100, 14025, "CW");
    int b = add("K1ABC", "3A CT", 180200, 14030, "CW");          /* dupe                                              */
    int c = add("K1ABC", "3A CT", 180300, 14250, "SSB");         /* phone: new                                       */
    int d = add("K1ABC", "3A CT", 180400, 14074, "FT8");         /* data: new                                        */
    int e = add("K1ABC", "3A CT", 180500, 7030, "CW");           /* another band: new                                */
    int f = add("N0XYZ", "3G CT", 180600, 7030, "CW");           /* bad exchange                                     */
    CHECK(a >= 0 && !L.q[a].dupe && L.q[b].dupe && !L.q[c].dupe && !L.q[d].dupe && !L.q[e].dupe && L.q[f].bad, "FD dupes and bad");
    CHECK(L.q[a].nr == 1 && L.q[f].nr == 6, "numbers 1..6");
    ct_stats(&L);
    CHECK(L.nqso == 6 && L.ndupe == 1 && L.nbad == 1 && L.points == 2 + 1 + 2 + 2 && L.score == 7u * 2u, "FD score: %d QSOs %d pts %u", L.nqso, L.points, L.score);
    L.pmult = 5; ct_stats(&L); CHECK(L.score == 35, "x5: %u", L.score); L.pmult = 2;
    CHECK(ct_is_dupe(&L, "k1abc", 14010, "CW") && !ct_is_dupe(&L, "K1ABC", 21025, "CW") && !ct_is_dupe(&L, "N0XYZ", 7030, "CW"), "dupe while typing (bad does not block)");
    CHECK(ct_log(&L, &(struct ct_qso){ .call = "X", .mode = "CW", .date = 20260627, .time = 1, .khz = 7030 }) == PL_E_CALL, "bad call refused");
    /* FIX the bad one, DEL the dupe */
    CHECK(ct_fix(&L, f, 0, "2a wwa", 0, 0) == 0 && !L.q[f].bad && !strcmp(L.q[f].exch, "2A WWA"), "FIX: %s", L.q[f].exch);
    CHECK(ct_del(&L, b) == 0 && L.q[b].del, "DEL");
    ct_stats(&L); CHECK(L.nqso == 5 && L.ndupe == 0 && L.points == 9, "after FIX / DEL: %d %d %d", L.nqso, L.ndupe, L.points);
    CHECK(ct_next_nr(&L) == 7, "numbers are not reused");
    /* DEL the first: the next CW 20 m contact of K1ABC is no longer a dupe after reload */
    /* read back */
    int nq = L.nq; struct ct_qso keep[16]; memcpy(keep, REC, sizeof keep);
    ct_init(&L, REC, CT_NREC, "N0TEST", "EM73AB");
    CHECK(ct_load_sta(&L) && L.logno == 2 && L.kind == CT_FD && !strcmp(L.sent, "1B AL") && L.start_date == 20260627 && L.start_time == 180000, "CONTEST.STA: log %u kind %d", L.logno, L.kind);
    CHECK(ct_load(&L) == nq, "read back %d of %d", L.nq, nq);
    int same = 1; for (int i = 0; i < nq; i++) same &= !strcmp(REC[i].call, keep[i].call) && !strcmp(REC[i].exch, keep[i].exch) && REC[i].nr == keep[i].nr
                                                      && REC[i].del == keep[i].del && (REC[i].del || REC[i].dupe == keep[i].dupe) && REC[i].bad == keep[i].bad && REC[i].khz == keep[i].khz
                                                      && !strcmp(REC[i].mode, keep[i].mode) && REC[i].time == keep[i].time;
    CHECK(same, "the same list after reload (FIX and DEL applied)");
    if (!same) for (int i = 0; i < nq; i++) printf("  %d %s/%s %s/%s nr %d/%d del %d/%d dupe %d/%d bad %d/%d khz %u/%u %s/%s %u/%u\n", i, REC[i].call, keep[i].call, REC[i].exch, keep[i].exch,
        REC[i].nr, keep[i].nr, REC[i].del, keep[i].del, REC[i].dupe, keep[i].dupe, REC[i].bad, keep[i].bad, REC[i].khz, keep[i].khz, REC[i].mode, keep[i].mode, REC[i].time, keep[i].time);
    ct_stats(&L); CHECK(L.points == 9 && L.score == 18, "same score after reload: %u", L.score);
    /* the rate */
    CHECK(ct_rate(&L, 20260627, 180600, 10) == 5 && ct_rate(&L, 20260627, 181600, 10) == 0 && ct_rate(&L, 20260627, 190000, 60) == 5
          && ct_rate(&L, 20260627, 190100, 60) == 4, "rate: %d %d %d %d", ct_rate(&L, 20260627, 180600, 10), ct_rate(&L, 20260627, 181600, 10), ct_rate(&L, 20260627, 190000, 60), ct_rate(&L, 20260627, 190100, 60));
    CHECK(ct_minute(20260628, 0) - ct_minute(20260627, 235900) == 1 && ct_minute(20000301, 0) - ct_minute(20000228, 0) == 2 * 1440, "minutes across midnight and 29 Feb 2000");
    /* export */
    struct ct_hdrv H = { "SINGLE-OP", "", "ALL", "MIXED", "LOW", "PORTABLE", "ONE", "", "", "" };
    add("N0BAD", "", 181000, 21025, "CW");                         /* bad: in the ADIF, not in Cabrillo                 */
    struct ct_exp E; CHECK(ct_export(&L, &H, &E) == 0, "export");
    CHECK(!strcmp(E.cab, "LOGS\\FD0002.LOG") && !strcmp(E.adi, "LOGS\\FD0002.ADI"), "names %s %s", E.cab, E.adi);
    CHECK(E.n == 6 && E.left == 1, "6 in the ADIF, 1 left out: %d %d", E.n, E.left);
    const char *t = get(E.cab);
    CHECK(t && strncmp(t, "START-OF-LOG: 3.0\r\n", 19) == 0 && strstr(t, "CONTEST: ARRL-FD\r\n") && strstr(t, "LOCATION: AL\r\n") && strstr(t, "CLAIMED-SCORE: 18\r\n")
          && count(t, "QSO: ") == 5 && strstr(t, "END-OF-LOG:\r\n") && !strstr(t, "N0BAD"), "Cabrillo:\n%s", t ? t : "-");
    CHECK(t && strstr(t, "QSO: 7030  CW 2026-06-27 1806 N0TEST        1B  AL  N0XYZ         2A  WWA\r\n"), "the fixed line:\n%s", t);
    t = get(E.adi);
    CHECK(t && count(t, "<EOR>") == 6 && strstr(t, "<CONTEST_ID:7>ARRL-FD") && strstr(t, "<CLASS:2>3A") && strstr(t, "<ARRL_SECT:2>CT")
          && strstr(t, "<STX_STRING:5>1B AL") && strstr(t, "<SRX_STRING:5>3A CT") && !strstr(t, "APP_BICAT_CLOG") && strstr(t, "<APP_BICAT_BAD:1>Y"), "ADIF:\n%s", t ? t : "-");
    dump(dir, "FD");
    /* NEW: the old log is not read for the new one */
    ct_new(&L, CT_FD, "1B AL", 20260628, 0); CHECK(L.logno == 3 && L.nq == 0, "NEW");
    ct_init(&L, REC, CT_NREC, "N0TEST", "EM73AB"); ct_load_sta(&L);
    CHECK(L.logno == 3 && ct_load(&L) == 0, "the new log is empty after reload: %d", L.nq);
    /* our exchange not set: refused */
    fresh(CT_FD, ""); CHECK(add("K1ABC", "3A CT", 180100, 14025, "CW") == CT_E_SENT, "no sent exchange: refused");
}

static void test_rules_and_kinds(const char *dir)
{
    /* dupe rules */
    fresh(CT_FD, "1B AL"); L.dupe_rule = CT_DUPE_B;
    add("K1ABC", "3A CT", 180100, 14025, "CW"); int b = add("K1ABC", "3A CT", 180200, 14250, "SSB");
    CHECK(L.q[b].dupe, "rule b: another mode on the same band is a dupe");
    fresh(CT_FD, "1B AL"); L.dupe_rule = CT_DUPE_ONCE;
    add("K1ABC", "3A CT", 180100, 14025, "CW"); b = add("K1ABC", "3A CT", 180200, 7030, "CW");
    CHECK(L.q[b].dupe, "rule 1: another band is a dupe");
    /* SERIAL: numbers sent, RST */
    fresh(CT_SERIAL, "");
    for (int i = 0; i < 3; i++) { char c[12]; snprintf(c, sizeof c, "N0AB%c", 'A' + (i & 7)); add(c, i == 2 ? "015" : "1", 180100 + i * 100, 14025, "CW"); }
    add("N0ABA", "2", 180500, 14030, "CW");                             /* dupe                                       */
    ct_stats(&L); CHECK(L.points == 3 && L.score == 3, "SERIAL: points = score: %u", L.score);
    struct ct_hdrv H = { "SINGLE-OP", "NON-ASSISTED", "20M", "CW", "QRP", "", "", "", "N0TEST N0OP", "Test Club" };
    pl__ps(L.name, "CQ-WPX-CW");
    struct ct_exp E; ct_export(&L, &H, &E);
    const char *t = get(E.cab);
    CHECK(t && strstr(t, "CONTEST: CQ-WPX-CW\r\n") && strstr(t, "QSO: 14025 CW 2026-06-27 1803 N0TEST        599 3   N0ABC         599 15\r\n")
          && strstr(t, "OPERATORS: N0TEST N0OP\r\n") && strstr(t, "CLUB: Test Club\r\n") && strstr(t, "CATEGORY-POWER: QRP\r\n") && !strstr(t, "LOCATION"), "SERIAL Cabrillo:\n%s", t ? t : "-");
    t = get(E.adi); CHECK(t && strstr(t, "<STX:1>3") && strstr(t, "<SRX:2>15") && strstr(t, "<RST_SENT:3>599"), "SERIAL ADIF");
    CHECK(!strcmp(E.cab, "LOGS\\SN0002.LOG"), "SN name");
    dump(dir, "SN");
    /* STATE: mults once (DX none) */
    fresh(CT_STATE, "al");
    add("K1ABC", "CT", 180100, 14025, "CW"); add("N0ABD", "CT", 180200, 7025, "CW"); add("VE3AB", "ON", 180300, 14025, "CW");
    add("N0DX", "DX", 180400, 14025, "CW");
    CHECK(ct_new_mult(&L, 14025, "MA") && !ct_new_mult(&L, 21025, "CT") && !ct_new_mult(&L, 14025, "DX"), "NEW MULT while typing");
    ct_stats(&L); CHECK(L.points == 4 && L.mult == 2 && L.score == 8, "STATE: %d x %d", L.points, L.mult);
    ct_export(&L, &H, &E); t = get(E.cab);
    CHECK(t && strstr(t, "LOCATION: AL\r\n") && strstr(t, "N0TEST        599 AL  VE3AB         599 ON\r\n"), "STATE Cabrillo:\n%s", t ? t : "-");
    t = get(E.adi); CHECK(t && strstr(t, "<STATE:2>ON") && !strstr(t, "<STATE:2>DX"), "STATE ADIF (no STATE for DX)");
    dump(dir, "ST");
    /* CQZ: per band */
    fresh(CT_CQZ, "4");
    add("K1ABC", "5", 180100, 14025, "CW"); add("N0ABD", "5", 180200, 7025, "CW"); add("N0ABE", "05", 180300, 14030, "CW");
    ct_stats(&L); CHECK(L.points == 3 && L.mult == 2 && L.score == 6, "CQZ per band: %d x %d", L.points, L.mult);
    ct_export(&L, &H, &E); t = get(E.adi); CHECK(t && strstr(t, "<CQZ:1>5"), "CQZ field"); dump(dir, "CQ");
    fresh(CT_ITUZ, "8"); add("K1ABC", "8", 180100, 14025, "CW"); ct_export(&L, &H, &E); t = get(E.adi); CHECK(t && strstr(t, "<ITUZ:1>8"), "ITUZ field"); dump(dir, "IT");
    /* GRID: VHF lines, no RST */
    fresh(CT_GRID, "em73");
    add("N0ABC", "FN42", 180100, 50125, "SSB"); add("N0ABD", "FN42", 180200, 144200, "SSB"); add("N0ABE", "fn42hl", 180300, 50130, "SSB");
    ct_stats(&L); CHECK(L.points == 3 && L.mult == 2 && L.score == 6, "GRID per band: %d x %d", L.points, L.mult);
    ct_export(&L, &H, &E); t = get(E.cab);
    CHECK(t && strstr(t, "QSO: 50    PH 2026-06-27 1801 N0TEST        EM73 N0ABC         FN42\r\n") && strstr(t, "QSO: 144   PH"), "GRID Cabrillo:\n%s", t ? t : "-");
    dump(dir, "GR");
    /* WFD */
    fresh(CT_WFD, "2O AL"); add("K1ABC", "1H CT", 180100, 7030, "CW"); add("N0ABD", "3I ENY", 180200, 7185, "SSB");
    ct_stats(&L); CHECK(L.points == 3 && L.score == 6, "WFD: %u", L.score);
    ct_export(&L, &H, &E); t = get(E.cab); CHECK(t && strstr(t, "CONTEST: WFD\r\n") && strstr(t, "2O  AL  N0ABD         3I  ENY"), "WFD Cabrillo:\n%s", t ? t : "-");
    dump(dir, "WF");
}

static const char *ICAPQSO =
    "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>\r\n"
    "<CALL:5>N0EAR <GRIDSQUARE:4>EM72 <MODE:3>FT8 <RST_SENT:3>-10 <RST_RCVD:3>-12 <QSO_DATE:8>20260627 <TIME_ON:6>175900 <FREQ:9>50.313200 <EOR>\r\n"
    "<CALL:5>N0FT8 <GRIDSQUARE:4>FN42 <MODE:3>FT8 <RST_SENT:3>-05 <RST_RCVD:3>+02 <QSO_DATE:8>20260627 <TIME_ON:6>181015 <FREQ:9>50.313600 <EOR>\r\n"
    "<CALL:5>N0FT4 <GRIDSQUARE:4>EN91 <MODE:4>MFSK <SUBMODE:3>FT4 <QSO_DATE:8>20260627 <TIME_ON:6>182000 <FREQ:9>50.318000 <EOR>\r\n"
    "<CALL:5>N0LTE <MODE:3>FT8 <QSO_DATE:8>20260627 <TIME_ON:6>230000 <FREQ:9>50.313000 <EOR>\r\n";
static void test_pickup(void)
{
    fresh(CT_GRID, "EM73"); put(PL_FT, ICAPQSO);
    int n = ct_pickup(&L, 20260627, 200000);
    CHECK(n == 2 && L.nq == 2 && !strcmp(L.q[0].exch, "FN42") && !L.q[0].bad && L.q[0].src == PL_SRC_FT && !strcmp(L.q[1].sub, "FT4"), "GRID pick-up: %d", n);
    CHECK(ct_pickup(&L, 20260627, 200000) == 0, "a second pick-up adds nothing");
    ct_del(&L, 0); CHECK(ct_pickup(&L, 20260627, 200000) == 0, "a deleted FT contact is not picked up again");
    ct_init(&L, REC, CT_NREC, "N0TEST", "EM73AB"); ct_load_sta(&L); ct_load(&L);
    CHECK(ct_pickup(&L, 20260627, 200000) == 0 && L.nq == 2, "nor after a restart");
    /* FD: no exchange in an FT record: BAD until FIX */
    fresh(CT_FD, "1B AL"); put(PL_FT, ICAPQSO);
    CHECK(ct_pickup(&L, 20260627, 200000) == 2 && L.q[0].bad && L.q[1].bad, "FD pick-up: BAD");
    ct_stats(&L); CHECK(L.points == 0 && L.nbad == 2, "BAD scores nothing");
    ct_fix(&L, 0, 0, "1D NTX", 0, 0); ct_stats(&L); CHECK(L.points == 2, "FIX: data 2 points (%d)", L.points);
    fresh(CT_FD, "1B AL"); CHECK(ct_pickup(&L, 20260627, 200000) == 0, "no FT log: nothing");
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : 0;
    test_cabrillo(); test_kvstr(); test_exchange(); test_fd(dir); test_rules_and_kinds(dir); test_pickup();
    printf("t_contest: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
