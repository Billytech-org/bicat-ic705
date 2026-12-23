/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of B-BIT 2.2's pure logic (../bb2core.h, the code the app runs):
 *   gcc -O1 -Wall -o t_core t_core.c && ./t_core          (prints the starter BBITBAND.TXT with -p) */
#include <stdio.h>
#include <string.h>
#include "../bb2core.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(int argc, char **argv)
{
    /* call signs */
    const char *yes[] = { "K1ABC", "W1AW", "N0CALL", "2E0ABC", "VK2XX", "3Y0J", "DL1XYZ", "VK2XX/P", "W1AW/QRP", "KH6/K1ABC", "9A1AA", "G4ABC" };
    const char *no[] = { "599", "5NN", "73", "RST", "UR", "CQ", "DE", "TU", "QTH", "14070", "K1", "1ABC", "ABC1", "K1ABCDE", "", "EM73" };
    for (unsigned i = 0; i < sizeof yes / sizeof *yes; i++) CHECK(bb_iscall(yes[i]), "call %s", yes[i]);
    for (unsigned i = 0; i < sizeof no / sizeof *no; i++) CHECK(!bb_iscall(no[i]), "not a call %s", no[i]);
    CHECK(bb_mycall("N0BIC", "N0BIC") && bb_mycall("ON0BIC", "N0BIC") && bb_mycall("U0BIC", "N0BIC"), "own call, garbled start");
    CHECK(bb_lead_lc("ooN0BIC") == 2 && bb_lead_lc("eK1ABC") == 1 && !bb_lead_lc("N0BIC") && !bb_lead_lc("test") && !bb_lead_lc("oo") &&
          bb_lead_lc("tnx599") == 3 && !bb_lead_lc(""), "lower-case noise in front of a call");
    CHECK(!bb_mycall("K1ABC", "N0BIC") && !bb_mycall("XYN0BIC", "N0BIC") && !bb_mycall("N0", "N0BIC") && !bb_mycall("U0BIX", "N0BIC"), "not our call");
    /* RST */
    char r[4] = "";
    bb_rst_scan("N0CALL DE K1ABC UR 579 579 QTH EM73", r); CHECK(!strcmp(r, "579"), "rst %s", r);
    r[0] = 0; bb_rst_scan("tnx ur rst 5nn 5nn bk", r); CHECK(!strcmp(r, "599"), "rst 5nn -> %s", r);
    r[0] = 0; bb_rst_scan("CQ CQ DE N0CALL 599 K", r); CHECK(!r[0], "599 without UR/RST: %s", r);
    strcpy(r, "559"); bb_rst_scan("nothing here", r); CHECK(!strcmp(r, "559"), "kept %s", r);
    r[0] = 0; bb_rst_scan("RPT 339", r); CHECK(!strcmp(r, "339"), "rpt %s", r);
    r[0] = 0; bb_rst_scan("N0BIC DE K1ABC UR 57V 579 NAME BOB", r); CHECK(!strcmp(r, "579"), "garbled first: %s", r);
    r[0] = 0; bb_rst_scan("N0BIC DE K1ABC UR 5 d9 579 NAME", r); CHECK(!strcmp(r, "579"), "split by noise: %s", r);
    r[0] = 0; bb_rst_scan("UR NAME IS BOB 599", r); CHECK(!r[0], "too far: %s", r);
    /* FREE: busy band, signals every 300 Hz, one wide gap 1400-2100 Hz; Olivia 8/250 + 2 x 50 Hz guard = 22 bins */
    uint8_t occ[192]; memset(occ, 2, sizeof occ);                   /* noise: 1.5 dB over the floor           */
    int sig[] = { 500, 800, 1100, 1400, 2100, 2400, 2700 };
    for (unsigned i = 0; i < sizeof sig / sizeof *sig; i++) { int b = (int)(sig[i] / 15.625f); for (int k = -2; k <= 2; k++) occ[b + k] = 40; }
    int pk = -1, nb = 22, s = bb_free_scan(occ, 192, nb, 20, 173, 64, &pk);
    float f = (s + (nb - 1) * 0.5f) * 15.625f;
    CHECK(s >= 0 && f > 1500 && f < 2050 && pk == 1, "gap at %.0f Hz (peak %d)", f, pk);
    /* a gap too narrow (5 bins) for the run: the least busy place is chosen and its peak is high */
    memset(occ, 30, sizeof occ); for (int b = 100; b < 105; b++) occ[b] = 0;
    s = bb_free_scan(occ, 192, 10, 20, 173, 64, &pk); CHECK(s >= 0 && pk == 15, "no gap: peak %d", pk);
    /* equal quiet: the nearest to the operator */
    memset(occ, 0, sizeof occ); s = bb_free_scan(occ, 192, 6, 20, 173, 100, &pk); CHECK(s == 97, "nearest: %d", s);
    /* window edges respected */
    memset(occ, 50, sizeof occ); for (int b = 0; b < 30; b++) occ[b] = 0;
    s = bb_free_scan(occ, 192, 6, 20, 173, 100, &pk); CHECK(s >= 20 && s + 6 <= 30, "edge: %d", s);
    /* band table: every starter line parses back to the table */
    char l[200]; int bad = 0;
    for (int row = 0; row < BT_ROWS; row++) {
        int n = bb_bt_starter(l, row); l[n] = 0;
        if (argc > 1) fputs(l, stdout);
        uint32_t fq[BT_BANDS]; uint16_t au[BT_BANDS]; memset(fq, 0xff, sizeof fq);
        int rr = bb_bt_line(l, l + n, BT_NAME, BT_ROWS, fq, au, BT_BANDS);
        if (rr != row) bad++;
        for (int b = 0; b < BT_BANDS; b++) if (fq[b] != BT_DEF[row][b] || au[b] != (BT_DEF[row][b] ? BT_AUD[row] : 0)) { bad++; printf("row %d band %d: %u@%u\n", row, b, fq[b], au[b]); }
    }
    CHECK(!bad, "starter round trip (%d differences)", bad);
    { const char *t = "olivia  -  3583.25@1500  x\r"; uint32_t fq[BT_BANDS] = { 7 }; uint16_t au[BT_BANDS] = { 9 };
      int rr = bb_bt_line(t, t + strlen(t), BT_NAME, BT_ROWS, fq, au, BT_BANDS);
      CHECK(rr == 3 && fq[0] == 0 && fq[1] == 35832 && au[1] == 1500, "lower case, - and 2 decimals: row %d %u %u@%u", rr, fq[0], fq[1], au[1]); }
    { const char *t = "# PSK 14070"; uint32_t fq[1]; uint16_t au[1]; CHECK(bb_bt_line(t, t + strlen(t), BT_NAME, BT_ROWS, fq, au, 1) < 0, "comment"); }
    { const char *t = "PSKX 14070"; uint32_t fq[1]; uint16_t au[1]; CHECK(bb_bt_line(t, t + strlen(t), BT_NAME, BT_ROWS, fq, au, 1) < 0, "PSKX is no row"); }
    /* TXMEM check */
    CHECK(bb_txm_check("# c\r\n[CQ]\r\nCQ DE {CALL}\r\n", 4096, 8, 12, 64) == 0, "plain");
    CHECK(bb_txm_check("[A]\r\nx\r\n# inside\r\n[B]\r\ny\r\n", 4096, 8, 12, 64) == 2, "comment inside");
    { char t[2000] = "[A]\n"; for (int i = 0; i < 13; i++) strcat(t, "m\n"); CHECK(bb_txm_check(t, 4096, 8, 12, 64) == 1, "13 macros"); }
    { char t[2000] = ""; for (int i = 0; i < 9; i++) strcat(t, "[G]\nm\n"); CHECK(bb_txm_check(t, 4096, 8, 12, 64) == 1, "9 groups"); }
    { char t[200] = "[A]\n"; for (int i = 0; i < 70; i++) strcat(t, "x"); CHECK(bb_txm_check(t, 4096, 8, 12, 64) == 1, "70 chars"); }
    printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAIL" : "PASS");
    return fails != 0;
}
