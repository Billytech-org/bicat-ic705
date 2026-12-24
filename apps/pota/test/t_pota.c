/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of POTA.APP's log (apps/pota/potalog.h) and the ADIF reader (apps/common/adifrd.h) on an in-memory card:
 * ADIF records against the ADIF 3.1.4 field definitions, the band enumeration, dupes (call, band, mode group, park,
 * UTC day; two-fers; hunter: park, band, day), the 10-contact counter, the FT pick-up from a synthetic ICAPQSO.ADI by
 * time window, the day's log read back, and the export: one file per park and UTC day, its 8.3 name and the uploader's
 * name. Writes the exported files to OUTDIR for adif_check.py (the second, Python reader).
 *   cc -O2 -Wall -o t_pota t_pota.c && ./t_pota [OUTDIR]       (exit 0 = all pass) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- an in-memory card: a few named files */
#define NF 48
static struct { char name[24]; char *d; int n, cap, used; } F[NF];
static struct { int f, pos, open; } FD[4];
static int f_find(const char *n, int make)
{
    for (int i = 0; i < NF; i++) if (F[i].used && strcmp(F[i].name, n) == 0) return i;
    if (!make) return -1;
    for (int i = 0; i < NF; i++) if (!F[i].used) { F[i].used = 1; strcpy(F[i].name, n); F[i].n = 0; return i; }
    return -1;
}
static int full_card;
static int m_open(const char *n, int m)
{
    if (strlen(n) > 17) return -4;                       /* "LOGS\" + 12: the runtime's limit (svc.c s_f_open)        */
    { const char *b = strncmp(n, "LOGS\\", 5) == 0 ? n + 5 : n; if (strchr(b, '\\') || strlen(b) > 12) return -4; }
    int f = f_find(n, (m & 1) != 0); if (f < 0) return -3;
    if ((m & 1) && full_card) return -13;
    if ((m & 0x41) == 1) F[f].n = 0;                     /* write: truncate; append keeps                            */
    for (int i = 0; i < 4; i++) if (!FD[i].open) { FD[i].open = 1; FD[i].f = f; FD[i].pos = (m & 0x40) ? F[f].n : 0; return i; }
    return -2;
}
static int m_read(int fd, void *b, unsigned n) { int f = FD[fd].f; int k = F[f].n - FD[fd].pos; if (k > (int)n) k = (int)n; if (k < 0) k = 0; memcpy(b, F[f].d + FD[fd].pos, (size_t)k); FD[fd].pos += k; return k; }
static int m_write(int fd, const void *b, unsigned n)
{
    int f = FD[fd].f; if (full_card) return -13;
    if (F[f].n + (int)n > F[f].cap) { F[f].cap = (F[f].n + (int)n) * 2 + 64; F[f].d = realloc(F[f].d, (size_t)F[f].cap); }
    memcpy(F[f].d + F[f].n, b, n); F[f].n += (int)n; FD[fd].pos = F[f].n; return (int)n;
}
static int m_close(int fd) { FD[fd].open = 0; return 0; }
static void put(const char *n, const char *text)
{
    int f = f_find(n, 1), k = (int)strlen(text); F[f].d = realloc(F[f].d, (size_t)k + 1); F[f].cap = k + 1; memcpy(F[f].d, text, (size_t)k); F[f].n = k;
}
static const char *get(const char *n)          /* the file's text, NUL-terminated (the NUL is not part of the file) */
{
    int f = f_find(n, 0); if (f < 0) return 0;
    if (F[f].n + 1 > F[f].cap) { F[f].cap = F[f].n + 1; F[f].d = realloc(F[f].d, (size_t)F[f].cap); }
    F[f].d[F[f].n] = 0; return F[f].d;
}
static void rm(const char *n) { int f = f_find(n, 0); if (f >= 0) F[f].used = 0; }

#define PL_OPEN(n, m)     m_open(n, m)
#define PL_READ(f, b, n)  m_read(f, b, n)
#define PL_WRITE(f, b, n) m_write(f, b, n)
#define PL_CLOSE(f)       m_close(f)
#include "../potalog.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct pl_qso REC[PL_NREC];
static struct potalog P;
static void fresh(void)
{
    for (int i = 0; i < NF; i++) { F[i].used = 0; }
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB");
}
static int add(int kind, const char *call, const char *ref, uint32_t date, uint32_t time, uint32_t khz, const char *mode, const char *sub)
{
    struct pl_qso q; pl_qso_new(&q, kind, call, date, time, khz, mode, sub);
    if (ref) pl_set_ref(&q, ref);
    return pl_log(&P, &q);
}
/* the value of tag in the first record of text after the header that has it ("" if none) */
static int field(const char *text, int rec, const char *tag, char *out)
{
    const char *p = strstr(text, "<EOH>"); p = p ? p + 5 : text;
    for (int r = 0; r < rec; r++) { p = strstr(p, "<EOR>"); if (!p) return -1; p += 5; }
    const char *e = strstr(p, "<EOR>"); if (!e) return -1;
    char t[40]; snprintf(t, sizeof t, "<%s:", tag);
    const char *f = strstr(p, t); out[0] = 0;
    if (!f || f > e) return 0;
    int n = atoi(f + strlen(t)); const char *v = strchr(f, '>') + 1;
    memcpy(out, v, (size_t)n); out[n] = 0; return 1;
}
static int count(const char *text, const char *s) { int n = 0; for (const char *p = text; (p = strstr(p, s)); p++) n++; return n; }

static void test_bands_and_modes(void)
{
    struct { uint32_t khz; const char *b; } B[] = { { 1840, "160m" }, { 3573, "80m" }, { 5357, "60m" }, { 7030, "40m" },
        { 10136, "30m" }, { 14074, "20m" }, { 18100, "17m" }, { 21074, "15m" }, { 24915, "12m" }, { 28074, "10m" },
        { 50313, "6m" }, { 144174, "2m" }, { 145500, "2m" }, { 432100, "70cm" }, { 13000, "" }, { 0, "" }, { 474, "630m" }, { 136, "2190m" } };
    for (unsigned i = 0; i < sizeof B / sizeof B[0]; i++) CHECK(strcmp(pl_band_name(pl_band(B[i].khz)), B[i].b) == 0, "%u kHz -> '%s' want '%s'", B[i].khz, pl_band_name(pl_band(B[i].khz)), B[i].b);
    CHECK(pl_mgroup("SSB") == PL_PH && pl_mgroup("FM") == PL_PH && pl_mgroup("AM") == PL_PH && pl_mgroup("DIGITALVOICE") == PL_PH, "phone group");
    CHECK(pl_mgroup("CW") == PL_CW, "CW group");
    CHECK(pl_mgroup("FT8") == PL_DG && pl_mgroup("MFSK") == PL_DG && pl_mgroup("RTTY") == PL_DG && pl_mgroup("PSK") == PL_DG, "data group");
    char m[13], s[8];
    pl_mode_of_radio(1, 0, 14200000u, m, s); CHECK(strcmp(m, "SSB") == 0 && strcmp(s, "USB") == 0, "USB: %s %s", m, s);
    pl_mode_of_radio(0, 0, 7150000u, m, s); CHECK(strcmp(m, "SSB") == 0 && strcmp(s, "LSB") == 0, "LSB");
    pl_mode_of_radio(2, 0, 7030000u, m, s); CHECK(strcmp(m, "CW") == 0 && !s[0], "CW");
    pl_mode_of_radio(3, 0, 7030000u, m, s); CHECK(strcmp(m, "CW") == 0, "CW-R");
    pl_mode_of_radio(7, 0, 146520000u, m, s); CHECK(strcmp(m, "FM") == 0, "FM");
    pl_mode_of_radio(6, 0, 7200000u, m, s); CHECK(strcmp(m, "AM") == 0, "AM");
    pl_mode_of_radio(1, 1, 14074000u, m, s); CHECK(strcmp(m, "FT8") == 0 && !s[0], "USB-D on 14.074: FT8 (%s)", m);
    pl_mode_of_radio(1, 1, 14080000u, m, s); CHECK(strcmp(m, "FT4") == 0 || strcmp(s, "FT4") == 0, "USB-D on 14.080: FT4 (%s %s)", m, s);
    pl_mode_of_radio(4, 0, 14085000u, m, s); CHECK(strcmp(m, "RTTY") == 0, "RTTY");
    pl_mode_of_radio(9, 0, 145000000u, m, s); CHECK(strcmp(m, "DIGITALVOICE") == 0 && strcmp(s, "DSTAR") == 0, "DV");
    CHECK(pl_ref_ok("US-1234") && pl_ref_ok("VP2V-0001") && pl_ref_ok("K-0001") && pl_ref_ok("VE-12345") && pl_ref_ok("DA-0001") && pl_ref_ok("9A-0123"), "refs ok");
    CHECK(!pl_ref_ok("US1234") && !pl_ref_ok("US-12") && !pl_ref_ok("USABC-12345") && !pl_ref_ok("us-1234") && !pl_ref_ok("US-123456") && !pl_ref_ok(""), "refs refused");
    char a[2][PL_REFLEN]; CHECK(pl_parse_parks("us-1234, US-5678", a) == 2 && strcmp(a[0], "US-1234") == 0 && strcmp(a[1], "US-5678") == 0, "two-fer list");
    CHECK(pl_parse_parks("US-1234 US-5678", a) == 2, "two-fer list with a blank");
    CHECK(pl_parse_parks("US-1234,US-1234", a) == 1, "the same park twice is one");
    CHECK(pl_parse_parks("US-1234,XX", a) < 0, "bad second park");
    CHECK(pl_parse_parks("US-1,US-2,US-3", a) < 0 && pl_parse_parks("US-0001,US-0002,US-0003", a) < 0, "three parks");
}

static void test_records(void)
{
    fresh();
    CHECK(pl_start(&P, "US-1234", 20261224, 140200) == 0, "start");
    CHECK(P.active && P.nact == 1, "active");
    int r = add(PL_ACT, "N0ABC", 0, 20261224, 140512, 14285000u / 1000u, "SSB", "USB");
    CHECK(r >= 0 && !P.q[r].dupe, "first QSO");
    strcpy(P.q[r].rs, "59"); strcpy(P.q[r].rr, "57"); strcpy(P.q[r].st, "AL");
    char b[600]; int n = pl_adif(&P, &P.q[r], -1, b, sizeof b);
    CHECK(n > 0, "record built");
    const char *want[][2] = { { "STATION_CALLSIGN", "N0TEST" }, { "OPERATOR", "N0TEST" }, { "CALL", "N0ABC" }, { "QSO_DATE", "20261224" },
        { "TIME_ON", "140512" }, { "BAND", "20m" }, { "FREQ", "14.285" }, { "MODE", "SSB" }, { "SUBMODE", "USB" }, { "RST_SENT", "59" },
        { "RST_RCVD", "57" }, { "MY_SIG", "POTA" }, { "MY_SIG_INFO", "US-1234" }, { "MY_POTA_REF", "US-1234" }, { "MY_GRIDSQUARE", "EM73AB" },
        { "STATE", "AL" }, { "APP_BICAT_POTA", "ACT" } };
    char v[64];
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) { field(b, 0, want[i][0], v); CHECK(strcmp(v, want[i][1]) == 0, "%s = '%s' want '%s'\n%s", want[i][0], v, want[i][1], b); }
    CHECK(field(b, 0, "SIG", v) == 0, "no SIG without a park-to-park ref");
    CHECK(strstr(b, "<EOR>\r\n") != 0, "record ends with <EOR> CR LF");
    /* park to park */
    r = add(PL_ACT, "N0XYZ", "K-4567", 20261224, 141000, 7185, "SSB", "LSB");
    n = pl_adif(&P, &P.q[r], -1, b, sizeof b);
    field(b, 0, "SIG", v); CHECK(strcmp(v, "POTA") == 0, "P2P SIG");
    field(b, 0, "SIG_INFO", v); CHECK(strcmp(v, "K-4567") == 0, "P2P SIG_INFO");
    field(b, 0, "POTA_REF", v); CHECK(strcmp(v, "K-4567") == 0, "P2P POTA_REF");
    field(b, 0, "BAND", v); CHECK(strcmp(v, "40m") == 0, "40m");
    /* hunter */
    r = add(PL_HUNT, "N0PRK", "US-0042", 20261224, 160000, 14062, "CW", "");
    n = pl_adif(&P, &P.q[r], -1, b, sizeof b);
    field(b, 0, "SIG_INFO", v); CHECK(strcmp(v, "US-0042") == 0, "hunter SIG_INFO");
    CHECK(field(b, 0, "MY_SIG", v) == 0 && field(b, 0, "MY_POTA_REF", v) == 0, "hunter: no MY_SIG");
    field(b, 0, "APP_BICAT_POTA", v); CHECK(strcmp(v, "HUNT") == 0, "hunter kind");
    field(b, 0, "RST_SENT", v); CHECK(strcmp(v, "599") == 0, "CW default report 599: '%s'", v);
    /* the log file has a header once and every record */
    const char *log = get(PL_LOG);
    CHECK(log && strncmp(log, "B-ICAT POTA log", 15) == 0 && count(log, "<EOH>") == 1 && count(log, "<EOR>") == 3, "POTALOG.ADI:\n%s", log ? log : "(none)");
    CHECK(log && strstr(log, "<ADIF_VER:5>3.1.4") && strstr(log, "<PROGRAMID:6>B-ICAT"), "header fields");
    /* calls are upper-cased, a call with / kept */
    r = add(PL_ACT, "n0abc/p", 0, 20261224, 141500, 14285, "SSB", "USB");
    CHECK(strcmp(P.q[r].call, "N0ABC/P") == 0, "call upper case: %s", P.q[r].call);
    /* the card full: the QSO is refused and not counted */
    int before = P.nq; full_card = 1; r = add(PL_ACT, "N0FUL", 0, 20261224, 141600, 14285, "SSB", "USB"); full_card = 0;
    CHECK(r == PL_E_FULL && P.nq == before, "card full: %d", r);
}

static void test_dupes_and_count(void)
{
    fresh(); pl_start(&P, "US-1234", 20261224, 140000);
    int a = add(PL_ACT, "N0ABC", 0, 20261224, 140100, 14285, "SSB", "USB");
    int b = add(PL_ACT, "N0ABC", 0, 20261224, 140200, 14290, "SSB", "USB");
    int c = add(PL_ACT, "N0ABC", 0, 20261224, 140300, 14250, "FM", "");
    int d = add(PL_ACT, "N0ABC", 0, 20261224, 140400, 7185, "SSB", "LSB");
    int e = add(PL_ACT, "N0ABC", 0, 20261224, 140500, 14060, "CW", "");
    int f = add(PL_ACT, "N0ABC", 0, 20261224, 140600, 14074, "FT8", "");
    int g = add(PL_ACT, "N0ABC", 0, 20261224, 140700, 14080, "MFSK", "FT4");
    CHECK(!P.q[a].dupe && P.q[b].dupe && P.q[c].dupe && !P.q[d].dupe && !P.q[e].dupe && !P.q[f].dupe && P.q[g].dupe,
          "dupes: same band+group dupe; 40m new; CW new; FT8 new; FT4 = data again: %d%d%d%d%d%d%d", P.q[a].dupe, P.q[b].dupe, P.q[c].dupe, P.q[d].dupe, P.q[e].dupe, P.q[f].dupe, P.q[g].dupe);
    CHECK(pl_is_dupe(&P, PL_ACT, "N0ABC", 0, 14200, "SSB", 20261224) && !pl_is_dupe(&P, PL_ACT, "N0ABD", 0, 14200, "SSB", 20261224), "dupe check while typing");
    CHECK(pl_count(&P, 0, 20261224) == 4, "counter counts non-dupes: %d", pl_count(&P, 0, 20261224));
    /* next UTC day: the same contact is new, the counter starts again */
    int h = add(PL_ACT, "N0ABC", 0, 20261225, 1000, 14285, "SSB", "USB");
    CHECK(!P.q[h].dupe && pl_count(&P, 0, 20261225) == 1, "next UTC day new");
    /* 10 contacts */
    fresh(); pl_start(&P, "US-1234", 20261224, 140000);
    char call[12];
    for (int i = 0; i < 12; i++) { snprintf(call, sizeof call, "N%dAB", i % 10); add(PL_ACT, call, 0, 20261224, 140100 + i, 14285, "SSB", "USB"); }
    CHECK(pl_count(&P, 0, 20261224) == 10, "12 contacts, 2 dupes: %d", pl_count(&P, 0, 20261224));
    CHECK(pl_count(&P, 0, 20261224) >= PL_VALID, "valid activation");
    /* two-fer: both parks counted, a contact is a dupe only within the same parks */
    fresh(); pl_start(&P, "US-1234,US-5678", 20261224, 140000);
    CHECK(P.nact == 2, "two-fer");
    a = add(PL_ACT, "N0ABC", 0, 20261224, 140100, 14285, "SSB", "USB");
    CHECK(pl_count(&P, 0, 20261224) == 1 && pl_count(&P, 1, 20261224) == 1, "two-fer counts both");
    pl_stop(&P); pl_start(&P, "US-5678", 20261224, 150000);
    b = add(PL_ACT, "N0ABC", 0, 20261224, 150100, 14285, "SSB", "USB");
    CHECK(P.q[b].dupe, "same contact at a park of the two-fer: dupe");
    pl_stop(&P); pl_start(&P, "US-9999", 20261224, 160000);
    c = add(PL_ACT, "N0ABC", 0, 20261224, 160100, 14285, "SSB", "USB");
    CHECK(!P.q[c].dupe, "another park: new");
    /* hunter: dupes by their park, band and day */
    fresh();
    a = add(PL_HUNT, "N0PRK", "US-0042", 20261224, 160000, 14285, "SSB", "USB");
    b = add(PL_HUNT, "N0PRL", "US-0042", 20261224, 160500, 14250, "SSB", "USB");
    c = add(PL_HUNT, "N0PRK", "US-0043", 20261224, 161000, 14285, "SSB", "USB");
    d = add(PL_HUNT, "N0PRK", "US-0042", 20261224, 161500, 7185, "SSB", "LSB");
    e = add(PL_HUNT, "N0PRK", "US-0042", 20261225, 100, 14285, "SSB", "USB");
    CHECK(!P.q[a].dupe && P.q[b].dupe && !P.q[c].dupe && !P.q[d].dupe && !P.q[e].dupe, "hunter dupes: %d%d%d%d%d", P.q[a].dupe, P.q[b].dupe, P.q[c].dupe, P.q[d].dupe, P.q[e].dupe);
    CHECK(pl_is_dupe(&P, PL_HUNT, "N0ZZZ", "US-0042", 14000, "CW", 20261224), "hunter dupe while typing");
    /* the list is full */
    fresh(); pl_start(&P, "US-1234", 20261224, 0);
    int r = 0; for (int i = 0; i < PL_NREC + 3 && r >= 0; i++) { snprintf(call, sizeof call, "N%dA%c%c", i % 10, 'A' + i / 10 % 26, 'A' + i / 260 % 26); r = add(PL_ACT, call, 0, 20261224, 1000 + i % 60, 14285, "SSB", "USB"); }
    CHECK(r == PL_E_LIST && P.nq == PL_NREC, "list full after %d: %d", PL_NREC, r);
}

static void test_reload(void)
{
    fresh(); pl_start(&P, "US-1234", 20261223, 220000);
    add(PL_ACT, "N0OLD", 0, 20261223, 230000, 14285, "SSB", "USB");         /* yesterday                                */
    add(PL_ACT, "N0ABC", 0, 20261224, 1000, 14285, "SSB", "USB");
    add(PL_ACT, "N0ABC", 0, 20261224, 1100, 14285, "SSB", "USB");           /* dupe                                     */
    add(PL_HUNT, "N0PRK", "US-0042", 20261224, 1200, 7030, "CW", "");
    const char *log = get(PL_LOG); CHECK(count(log, "<EOR>") == 4, "4 in the file");
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB");
    int n = pl_load(&P, 20261224);
    CHECK(n == 3 && P.nq == 3, "today's 3 read back: %d", n);
    CHECK(strcmp(P.q[0].call, "N0ABC") == 0 && !P.q[0].dupe && P.q[1].dupe && P.q[2].kind == PL_HUNT && strcmp(P.q[2].ref, "US-0042") == 0,
          "fields and dupes read back");
    CHECK(P.q[0].pk && strcmp(P.parks[0], "US-1234") == 0, "park read back");
    CHECK(P.q[0].khz == 14285 && P.q[0].time == 1000 && P.q[0].date == 20261224 && strcmp(P.q[0].mode, "SSB") == 0 && strcmp(P.q[0].sub, "USB") == 0, "khz/time/mode");
    CHECK(pl_count(&P, pl_park_idx(&P, "US-1234", 0), 20261224) == 1, "count after reload");
    /* the activation is kept in POTA.CFG: start, parks; a later start reads it */
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB"); pl_start(&P, "US-1234,US-5678", 20261224, 1500);
    const char *cfg = get(PL_CFG);
    CHECK(cfg && strstr(cfg, "active=US-1234,US-5678\r\n") && strstr(cfg, "start=20261224 001500\r\n"), "POTA.CFG:\n%s", cfg ? cfg : "-");
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB");
    CHECK(pl_resume(&P) == 1 && P.active && P.nact == 2 && P.act_date == 20261224 && P.act_time == 1500, "resumed");
    pl_stop(&P); cfg = get(PL_CFG);
    CHECK(cfg && strstr(cfg, "active=\r\n"), "stopped: active= empty:\n%s", cfg);
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB");
    CHECK(pl_resume(&P) == 0 && !P.active, "nothing to resume");
}

static const char *ICAPQSO =
    "B-ICAT QSO log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <EOH>\r\n"
    "<CALL:5>N0EAR <GRIDSQUARE:4>EM72 <MODE:3>FT8 <RST_SENT:3>-10 <RST_RCVD:3>-12 <QSO_DATE:8>20261224 <TIME_ON:6>135900 <TIME_OFF:6>140000 <FREQ:9>14.075200 <STATION_CALLSIGN:6>N0TEST <MY_GRIDSQUARE:6>EM73AB <EOR>\r\n"
    "<CALL:5>N0FT8 <GRIDSQUARE:4>FN42 <MODE:3>FT8 <RST_SENT:3>-05 <RST_RCVD:3>+02 <QSO_DATE:8>20261224 <TIME_ON:6>141015 <TIME_OFF:6>141145 <FREQ:9>14.075600 <STATION_CALLSIGN:6>N0TEST <MY_GRIDSQUARE:6>EM73AB <EOR>\r\n"
    "<CALL:5>N0FT4 <MODE:4>MFSK <SUBMODE:3>FT4 <RST_SENT:3>-01 <QSO_DATE:8>20261224 <TIME_ON:6>142000 <TIME_OFF:6>142030 <FREQ:9>7.048000 <STATION_CALLSIGN:6>N0TEST <EOR>\r\n"
    "<call:5>N0JS8 <mode:4>MFSK <submode:3>JS8 <qso_date:8>20261224 <time_on:6>150000 <freq:9>14.078000 <eor>\r\n"
    "<CALL:5>N0LTE <MODE:3>FT8 <QSO_DATE:8>20261224 <TIME_ON:6>170000 <FREQ:9>14.075000 <EOR>\r\n";

static void test_pickup(void)
{
    fresh(); put(PL_FT, ICAPQSO);
    pl_start(&P, "US-1234", 20261224, 140200);
    add(PL_ACT, "N0ABC", 0, 20261224, 140500, 14285, "SSB", "USB");
    int n = pl_pickup(&P, 20261224, 160000);
    CHECK(n == 3, "3 FT records inside 14:02-16:00 picked up: %d", n);
    int got[4] = { 0 };
    for (int i = 0; i < P.nq; i++) { if (strcmp(P.q[i].call, "N0FT8") == 0) got[0] = i + 1; if (strcmp(P.q[i].call, "N0FT4") == 0) got[1] = i + 1;
                                     if (strcmp(P.q[i].call, "N0JS8") == 0) got[2] = i + 1;
                                     if (strcmp(P.q[i].call, "N0EAR") == 0 || strcmp(P.q[i].call, "N0LTE") == 0) got[3] = 1; }
    CHECK(got[0] && got[1] && got[2] && !got[3], "the window: %d %d %d %d", got[0], got[1], got[2], got[3]);
    struct pl_qso *q = &P.q[got[0] - 1];
    CHECK(q->src == PL_SRC_FT && q->kind == PL_ACT && q->khz == 14075 && q->band == pl_band(14075) && strcmp(q->rs, "-05") == 0 && strcmp(q->rr, "+02") == 0 &&
          q->time == 141015 && strcmp(q->mode, "FT8") == 0, "FT8 record converted: %s %u %s %s", q->call, q->khz, q->rs, q->rr);
    q = &P.q[got[1] - 1]; CHECK(strcmp(q->mode, "MFSK") == 0 && strcmp(q->sub, "FT4") == 0 && strcmp(pl_band_name(q->band), "40m") == 0, "FT4 record");
    char b[600]; pl_adif(&P, &P.q[got[0] - 1], -1, b, sizeof b); char v[40];
    field(b, 0, "BAND", v); CHECK(strcmp(v, "20m") == 0, "BAND added to the FT record");
    field(b, 0, "MY_SIG_INFO", v); CHECK(strcmp(v, "US-1234") == 0, "MY_SIG_INFO added");
    field(b, 0, "APP_BICAT_SRC", v); CHECK(strcmp(v, "FT") == 0, "source FT");
    field(b, 0, "GRIDSQUARE", v); CHECK(strcmp(v, "FN42") == 0, "their grid kept");
    CHECK(pl_pickup(&P, 20261224, 160000) == 0, "a second pick-up adds nothing");
    pl_init(&P, REC, PL_NREC, "N0TEST", "", "EM73AB"); pl_load(&P, 20261224); pl_resume(&P);
    CHECK(pl_pickup(&P, 20261224, 160000) == 0 && P.nq == 4, "nor after a restart: %d", P.nq);
    /* an FT contact that is a dupe of a manual one is marked */
    fresh(); put(PL_FT, ICAPQSO); pl_start(&P, "US-1234", 20261224, 140200);
    add(PL_ACT, "N0FT8", 0, 20261224, 140500, 14074, "FT8", "");
    pl_pickup(&P, 20261224, 160000);
    int dup = 0; for (int i = 0; i < P.nq; i++) if (strcmp(P.q[i].call, "N0FT8") == 0 && P.q[i].src == PL_SRC_FT) dup = P.q[i].dupe;
    CHECK(dup, "picked-up dupe marked");
    /* no ICAPQSO.ADI: nothing, no error */
    fresh(); pl_start(&P, "US-1234", 20261224, 140200); CHECK(pl_pickup(&P, 20261224, 160000) == 0, "no FT log");
}

static void dump(const char *dir)
{
    if (!dir) return;
    for (int i = 0; i < NF; i++) if (F[i].used && strncmp(F[i].name, "LOGS\\", 5) == 0) {
        char p[256]; snprintf(p, sizeof p, "%s/%s", dir, F[i].name + 5);
        FILE *f = fopen(p, "wb"); if (f) { fwrite(F[i].d, 1, (size_t)F[i].n, f); fclose(f); }
    }
}
static void test_export(const char *dir)
{
    fresh(); put(PL_FT, ICAPQSO);
    pl_start(&P, "US-1234,US-5678", 20261224, 140200);
    char call[12];
    for (int i = 0; i < 11; i++) { snprintf(call, sizeof call, "N%dAB", i); add(PL_ACT, call, i == 3 ? "K-4567" : 0, 20261224, 140300 + i * 100, 14285, "SSB", "USB"); }
    add(PL_ACT, "N0AB", 0, 20261224, 141500, 14290, "SSB", "USB");          /* a dupe: exported, not counted            */
    pl_pickup(&P, 20261224, 160000);
    pl_stop(&P);
    pl_start(&P, "US-1234", 20261225, 10);                                  /* after midnight UTC: a new park-day        */
    add(PL_ACT, "N0NEW", 0, 20261225, 100, 7185, "SSB", "LSB");
    add(PL_HUNT, "N0PRK", "US-0042", 20261225, 200, 7030, "CW", "");          /* hunter: not exported                    */
    pl_stop(&P);
    struct pl_exp E[PL_NEXP]; int n = pl_export(&P, E, PL_NEXP);
    CHECK(n == 3, "3 park-days: %d", n);
    for (int i = 0; i < n; i++) printf("  export %-13s %-30s %3d QSOs %3d counted %s\n", E[i].file, E[i].longname, E[i].n, E[i].valid, E[i].err ? "ERROR" : "");
    int a = -1, b = -1, c = -1;
    for (int i = 0; i < n; i++) { if (strcmp(E[i].park, "US-1234") == 0 && E[i].date == 20261224) a = i; if (strcmp(E[i].park, "US-5678") == 0) b = i; if (E[i].date == 20261225) c = i; }
    CHECK(a >= 0 && b >= 0 && c >= 0, "the park-days");
    if (a < 0 || b < 0 || c < 0) return;
    CHECK(strcmp(E[a].longname, "N0TEST@US-1234-20261224.adi") == 0 && strcmp(E[b].longname, "N0TEST@US-5678-20261224.adi") == 0, "uploader names: %s %s", E[a].longname, E[b].longname);
    CHECK(strlen(E[a].file) == 17 && strncmp(E[a].file, "LOGS\\P261224", 12) == 0 && strcmp(E[a].file + 13, ".ADI") == 0 && strcmp(E[a].file, E[b].file) != 0, "8.3 names: %s %s", E[a].file, E[b].file);
    CHECK(E[a].n == 15 && E[a].valid == 14 && E[b].n == 15 && E[c].n == 1 && E[c].valid == 1, "counts: %d/%d %d %d", E[a].n, E[a].valid, E[b].n, E[c].n);
    const char *t = get(E[b].file); char v[40];
    CHECK(t && count(t, "<EOR>") == 15 && count(t, "<EOH>") == 1, "US-5678 file has 15 records");
    if (t) { field(t, 0, "MY_SIG_INFO", v); CHECK(strcmp(v, "US-5678") == 0, "two-fer: MY_SIG_INFO of its own park ('%s')", v);
             field(t, 0, "MY_POTA_REF", v); CHECK(strcmp(v, "US-5678") == 0, "two-fer: MY_POTA_REF of its own park");
             CHECK(!strstr(t, "US-1234"), "the other park is not in the file");
             field(t, 0, "BAND", v); CHECK(strcmp(v, "20m") == 0, "exported record keeps BAND ('%s')", v);   /* adif_check found it lost */ }
    t = get(E[c].file); CHECK(t && count(t, "<EOR>") == 1 && !strstr(t, "N0PRK"), "hunter record not exported");
    const char *ix = get(PL_EXPIDX);
    CHECK(ix && strstr(ix, "N0TEST@US-1234-20261224.adi") && strstr(ix, E[a].file + 5), "index file:\n%s", ix ? ix : "-");
    /* a second export writes the same files (no growth) */
    int l1 = (int)strlen(get(E[a].file)); pl_export(&P, E, PL_NEXP); CHECK((int)strlen(get(E[a].file)) == l1, "export again: same size");
    dump(dir);
    /* a call with / in the uploader name */
    fresh(); pl_init(&P, REC, PL_NREC, "N0TEST/P", "", ""); pl_start(&P, "US-1234", 20261224, 0); add(PL_ACT, "N0ABC", 0, 20261224, 10, 14285, "SSB", "USB");
    n = pl_export(&P, E, PL_NEXP); CHECK(n == 1 && strcmp(E[0].longname, "N0TEST-P@US-1234-20261224.adi") == 0, "call with /: %s", n ? E[0].longname : "-");
    rm(PL_LOG); CHECK(pl_export(&P, E, PL_NEXP) == 0, "no log: nothing");
}

static void test_adifrd(void)
{
    struct adr r; static char got[2048]; got[0] = 0;
    struct cb { char *o; } c = { got };
    void on(void *ctx, const char *tag, const char *val, int vl);
    const char *t = "Hdr <ADIF_VER:5>3.1.4 <EOH> <CALL:4:S>N0AB<band:3>20m <COMMENT:10>a <b> c >d <QSO_DATE:8:D>20261224 <eor>"
                    "<CALL:0> <NOTES:70>0123456789012345678901234567890123456789012345678901234567890123456789<EOR>";
    adr_init(&r);
    for (int i = 0, n = (int)strlen(t); i < n; i += 3) adr_feed(&r, t + i, n - i < 3 ? n - i : 3, on, &c);   /* 3-byte pieces */
    CHECK(strcmp(got, "ADIF_VER=3.1.4|EOH|CALL=N0AB|BAND=20m|COMMENT=a <b> c >d|QSO_DATE=20261224|EOR|CALL=|NOTES=" "012345678901234567890123456789012345678901234567890123456789012|70|EOR|") == 0,
          "adifrd: %s", got);
}
void on(void *ctx, const char *tag, const char *val, int vl)
{
    char *o = ((struct { char *o; } *)ctx)->o; o += strlen(o);
    if (!val) { sprintf(o, "%s|", tag); return; }
    if (vl > ADR_VMAX - 1) sprintf(o, "%s=%s|%d|", tag, val, vl); else sprintf(o, "%s=%s|", tag, val);
}

int main(int argc, char **argv)
{
    test_adifrd(); test_bands_and_modes(); test_records(); test_dupes_and_count(); test_reload(); test_pickup(); test_export(argc > 1 ? argv[1] : 0);
    printf("t_pota: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
