/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * BillySpot gateway unit tests: every packet built and parsed against docs/research/billyspot_protocols.md's tables,
 * the login / poll state machines, keep-alive and lost-link timers, refusal paths. Host only (ASan / UBSan).
 *   cc -fsanitize=address,undefined -I../../common t_net.c -o t_net && ./t_net */
#include <stdio.h>
#include <string.h>
#include "../../common/spot_net.h"
#include "../../common/net_hbp.h"
#include "../../common/net_ysf.h"
#include "../../common/net_p25.h"
#include "../../common/net_nxdn.h"
#include "../../common/net_m17.h"

static int n_ok, n_bad;
#define CHECK(c, ...) do { if (c) n_ok++; else { n_bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void hexb(const char *h, uint8_t *o) { for (int i = 0; h[2 * i]; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } }

static void t_hbp(void)
{
    struct hbp_cfg c = { 312345601u, "n0test", 446550000u, 446550000u, 1, 1, "34.7300", "-86.5861", "Huntsville", "BillySpot IC-705",
                         "", "BillySpot 1.0", "B-ICAT", 100, "", "passw0rd" };
    struct hbp g; hbp_init(&g, &c); uint8_t o[SPOT_PKT_MAX], b[64]; struct spot_unit u; int got, n;
    n = hbp_start(&g, 1000, o);
    CHECK(n == 8 && !memcmp(o, "RPTL", 4) && sn_get32(o + 4) == 312345601u, "RPTL 8 bytes, binary ID");
    CHECK(g.L.st == SL_CONNECTING, "connecting");
    /* salt */
    memcpy(b, "RPTACK", 6); b[6] = 0x12; b[7] = 0x34; b[8] = 0x56; b[9] = 0x78;
    n = hbp_rx(&g, 1100, b, 10, o, &u, &got);
    uint8_t want[32]; hexb("1b62774a1d39478330a0eb983912f567067b1753766ff1d3dc302d7cb6cf8dc8", want);
    CHECK(n == 40 && !memcmp(o, "RPTK", 4) && sn_get32(o + 4) == 312345601u && !memcmp(o + 8, want, 32), "RPTK = ID + sha256(salt + password), 40 bytes");
    memcpy(b, "RPTACK", 6); sn_be32(b + 6, 312345601u);
    n = hbp_rx(&g, 1200, b, 10, o, &u, &got);
    CHECK(n == HBP_RPTC_LEN && !memcmp(o, "RPTC", 4), "RPTC 302 bytes (%d)", n);
    CHECK(!memcmp(o + 8, "N0TEST  ", 8), "RPTC call upper-cased, padded to 8");
    CHECK(!memcmp(o + 16, "446550000", 9) && !memcmp(o + 25, "446550000", 9), "RPTC RX = TX Hz (simplex)");
    CHECK(!memcmp(o + 34, "01", 2) && !memcmp(o + 36, "01", 2), "RPTC power 01, colour code 01");
    CHECK(!memcmp(o + 38, "34.7300 ", 8) && !memcmp(o + 46, "-86.5861 ", 9) && !memcmp(o + 55, "100", 3), "RPTC lat 8 lon 9 height 3");
    CHECK(!memcmp(o + 58, "Huntsville          ", 20) && !memcmp(o + 78, "BillySpot IC-705   ", 19) && o[97] == HBP_SLOTS_DMO, "RPTC location 20, description 19, slots");
    CHECK(o[98] == ' ' && !memcmp(o + 222, "BillySpot 1.0", 13) && !memcmp(o + 262, "B-ICAT", 6), "RPTC URL 124 at 98, software 40 at 222, package 40 at 262");
    n = hbp_rx(&g, 1300, b, 10, o, &u, &got);
    CHECK(n == 0 && g.L.st == SL_LINKED, "linked after the config ack (no options)");
    /* keep-alive and lost link */
    n = hbp_tick(&g, 6400, o);
    CHECK(n == 11 && !memcmp(o, "RPTPING", 7) && sn_get32(o + 7) == 312345601u, "RPTPING after 5 s");
    memcpy(b, "MSTPONG", 7); sn_be32(b + 7, 312345601u); hbp_rx(&g, 6450, b, 11, o, &u, &got);
    for (uint32_t t = 6500; t < 66400; t += 1000) hbp_tick(&g, t, o);
    CHECK(g.L.st == SL_LINKED, "still linked 60 s after the last pong minus 50 ms");
    hbp_tick(&g, 66500, o);
    CHECK(g.L.st == SL_WAIT && g.L.why == SL_WHY_LOST, "lost after 60 s without a pong");
    n = hbp_tick(&g, 71600, o);
    CHECK(n == 8 && !memcmp(o, "RPTL", 4) && g.L.st == SL_CONNECTING && (g.L.flags & SL_F_REOPEN), "re-login on a new socket after the wait");
    /* DMRD */
    static const uint8_t burst[33] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33 };
    g.L.st = SL_LINKED; g.L.t_rx = 72000;
    uint8_t d[55]; memcpy(d, "DMRD", 4); d[4] = 7; sn_be24(d + 5, 3123456); sn_be24(d + 8, 3100); sn_be32(d + 11, 1); d[15] = 0x80 | 0x10 | 0;
    sn_be32(d + 16, 0xCAFEBABEu); memcpy(d + 20, burst, 33);
    hbp_rx(&g, 72100, d, 53, o, &u, &got);
    CHECK(got && u.mode == 1 && u.src == 3123456 && u.dst == 3100 && u.slot == 2 && (u.flags & SUF_SYNC) && u.seq == 0 && u.sid == 0xCAFEBABEu && !memcmp(u.d, burst, 33),
          "DMRD 53: source, TG, TS2, voice sync A, stream id, burst");
    d[15] = 0x80 | 0x40 | 0x20 | 2; hbp_rx(&g, 72110, d, 55, o, &u, &got);
    CHECK(got && (u.flags & SUF_PRIV) && (u.flags & SUF_DATA) && u.type == SU_TERM, "DMRD 55 (BER, RSSI) accepted: private, data sync, terminator");
    hbp_rx(&g, 72120, d, 54, o, &u, &got);
    CHECK(!got && g.n_short == 1, "DMRD of another length refused");
    struct spot_unit tu; memset(&tu, 0, sizeof tu); tu.src = 3123456; tu.dst = 9990; tu.slot = 2; tu.flags = SUF_DATA; tu.dt = 1; tu.sid = 0x1234; tu.n = 33; memcpy(tu.d, burst, 33);
    n = hbp_send(&g, &tu, 0, o);
    /* the same bytes as research/billyspot/hbp_proto.py dmrd(0, 3123456, 9990, RID, 2, 0, 2, 1, 0x1234, burst) */
    CHECK(n == 53 && o[4] == 0 && sn_get24(o + 5) == 3123456 && sn_get24(o + 8) == 9990 && sn_get32(o + 11) == 312345601u && o[15] == 0xA1 && sn_get32(o + 16) == 0x1234,
          "DMRD out: seq 0, flags 0xA1 (TS2, data sync, voice LC header)");
    tu.flags = 0; tu.seq = 3; n = hbp_send(&g, &tu, 0, o);
    CHECK(o[4] == 1 && o[15] == 0x83, "DMRD out: sequence counts, voice C = 0x83");
    tu.sid = 0x9999; hbp_send(&g, &tu, 0, o); CHECK(o[4] == 0, "a new stream starts the sequence at 0");
    CHECK(hbp_send(&g, &tu, 1, o) == 0, "one datagram per unit");
    /* close */
    n = hbp_stop(&g, 80000, o);
    CHECK(n == 9 && !memcmp(o, "RPTCL", 5) && g.L.st == SL_CLOSING, "RPTCL at exit");
    hbp_tick(&g, 81100, o); hbp_tick(&g, 82200, o);
    CHECK(g.L.st == SL_CLOSED, "closed after the goodbye (no reply expected)");
}
static void hbp_login(struct hbp *g, uint32_t t, int nak_key)
{
    uint8_t o[SPOT_PKT_MAX], b[16]; struct spot_unit u; int got;
    memcpy(b, "RPTACK", 6); memset(b + 6, 0x55, 4); hbp_rx(g, t, b, 10, o, &u, &got);
    if (nak_key) { memcpy(b, "MSTNAK", 6); hbp_rx(g, t + 10, b, 10, o, &u, &got); return; }
    hbp_rx(g, t + 10, b, 10, o, &u, &got); hbp_rx(g, t + 20, b, 10, o, &u, &got);
}
static void t_hbp_refuse(void)
{
    struct hbp_cfg c = { 3123456u, "N0TEST", 446550000u, 446550000u, 1, 1, "", "", "", "", "", "", "", 0, "TS2=91;", "bad" };
    struct hbp g; hbp_init(&g, &c); uint8_t o[SPOT_PKT_MAX], b[16]; struct spot_unit u; int got, n;
    hbp_start(&g, 0, o); hbp_login(&g, 100, 1);
    CHECK(g.L.st == SL_WAIT && g.L.why == SL_WHY_PASSWORD && g.L.backoff == SL_PASSWORD_MS, "password refused: wait a minute");
    CHECK(hbp_tick(&g, 59000, o) == 0, "no retry before a minute");
    n = hbp_tick(&g, 60200, o); CHECK(n == 8, "retry after a minute");
    hbp_login(&g, 60300, 1); hbp_tick(&g, 121000, o); hbp_login(&g, 121100, 1);
    CHECK(g.L.st == SL_REFUSED && g.L.why == SL_WHY_PASSWORD, "REFUSED after three refusals (%d)", g.L.st);
    for (uint32_t t = 121200; t < 400000; t += 1000) CHECK(hbp_tick(&g, t, o) == 0, "REFUSED sends nothing");
    /* options packet */
    hbp_init(&g, &c); hbp_start(&g, 0, o);
    memcpy(b, "RPTACK", 6); memset(b + 6, 1, 4);
    hbp_rx(&g, 10, b, 10, o, &u, &got); hbp_rx(&g, 20, b, 10, o, &u, &got); n = hbp_rx(&g, 30, b, 10, o, &u, &got);
    CHECK(n == 8 + 7 && !memcmp(o, "RPTO", 4) && !memcmp(o + 8, "TS2=91;", 7) && g.L.st == SL_CONNECTING, "RPTO with the options after the config");
    hbp_rx(&g, 40, b, 10, o, &u, &got); CHECK(g.L.st == SL_LINKED, "linked after the options ack");
    memcpy(b, "MSTCL", 5); sn_be32(b + 5, 3123456); hbp_rx(&g, 50, b, 9, o, &u, &got);
    CHECK(g.L.st == SL_WAIT && g.L.why == SL_WHY_CLOSED, "MSTCL: the master closed, wait and log in again");
    /* no answer at all: retries then back-off */
    hbp_init(&g, &c); hbp_start(&g, 0, o); int sent = 1;
    for (uint32_t t = 0; t <= 15000; t += 100) if (hbp_tick(&g, t, o)) sent++;
    CHECK(sent == 5 && g.L.st == SL_WAIT && g.L.why == SL_WHY_NOANSWER, "5 logins unanswered, then a back-off (%d)", sent);
}
static void t_ysf(void)
{
    struct ysfg g; ysfg_init(&g, "n0test"); uint8_t o[SPOT_PKT_MAX], b[160]; struct spot_unit u; int got, n;
    n = ysfg_start(&g, 0, o);
    CHECK(n == 14 && !memcmp(o, "YSFP", 4) && !memcmp(o + 4, "N0TEST    ", 10), "YSFP + call padded to 10");
    memcpy(b, "YSFP", 4); memcpy(b + 4, "FAKE-REFL ", 10); ysfg_rx(&g, 100, b, 14, o, &u, &got);
    CHECK(g.L.st == SL_LINKED && !strcmp(g.refl, "FAKE-REFL"), "linked on the poll answer, reflector name");
    CHECK(ysfg_tick(&g, 5200, o) == 14 && !memcmp(o, "YSFP", 4), "poll every 5 s");
    memcpy(b, "YSFD", 4); memcpy(b + 4, "GW1       ", 10); memcpy(b + 14, "K1ABC     ", 10); memcpy(b + 24, "ALL       ", 10);
    b[34] = 5 << 1; for (int i = 0; i < 120; i++) b[35 + i] = (uint8_t)i;
    ysfg_rx(&g, 5300, b, 155, o, &u, &got);
    CHECK(got && u.mode == 4 && !strcmp(u.scall, "K1ABC") && !strcmp(u.dcall, "ALL") && u.seq == 5 && u.type == SU_VOICE && u.n == 120 && u.d[119] == 119,
          "YSFD 155: source, destination, frame counter, the 120-byte air frame");
    uint32_t sid = u.sid; b[34] = 6 << 1 | 1; ysfg_rx(&g, 5400, b, 155, o, &u, &got);
    CHECK(u.type == SU_TERM && u.sid == sid, "byte 34 bit 0: end of transmission, same stream");
    b[34] = 0; ysfg_rx(&g, 6000, b, 155, o, &u, &got); CHECK(u.sid != sid, "the next transmission: a new stream");
    ysfg_rx(&g, 6000, b, 154, o, &u, &got); CHECK(!got, "YSFD of another length refused");
    struct spot_unit tu; memset(&tu, 0, sizeof tu); tu.n = 120; tu.sid = 7; strcpy(tu.scall, "N0TEST"); tu.type = SU_VOICE;
    n = ysfg_send(&g, &tu, 0, o);
    CHECK(n == 155 && !memcmp(o + 4, "N0TEST    ", 10) && !memcmp(o + 14, "N0TEST    ", 10) && !memcmp(o + 24, "ALL       ", 10) && o[34] == 0, "YSFD out: gateway, source, ALL, counter 0");
    tu.type = SU_TERM; ysfg_send(&g, &tu, 0, o); CHECK(o[34] == (1 << 1 | 1), "YSFD out: counter 1 + end bit");
    n = ysfg_stop(&g, 9000, o); CHECK(n == 14 && !memcmp(o, "YSFU", 4), "YSFU at exit");
    /* lost */
    ysfg_init(&g, "N0TEST"); ysfg_start(&g, 0, o); memcpy(b, "YSFP", 4); ysfg_rx(&g, 10, b, 14, o, &u, &got);
    for (uint32_t t = 20; t <= 60100; t += 100) ysfg_tick(&g, t, o);
    CHECK(g.L.st == SL_WAIT && g.L.why == SL_WHY_LOST, "lost after 60 s of nothing");
}
static void t_p25(void)
{
    struct p25g g; p25g_init(&g, "N0TEST"); uint8_t o[SPOT_PKT_MAX], b[32]; struct spot_unit u, tu; int got, n;
    n = p25g_start(&g, 0, o);
    CHECK(n == 11 && o[0] == 0xF0 && !memcmp(o + 1, "N0TEST    ", 10), "poll 0xF0 + call 10");
    b[0] = 0xF0; memcpy(b + 1, "P25 10200 ", 10); p25g_rx(&g, 100, b, 11, o, &u, &got);
    CHECK(g.L.st == SL_LINKED, "linked on the poll answer");
    /* an LDU1 out, parsed back */
    memset(&tu, 0, sizeof tu); tu.mode = 2; tu.type = SU_VOICE; tu.seq = 0; tu.src = 1234567; tu.dst = 10200; tu.n = 99; tu.sid = 1;
    for (int i = 0; i < 99; i++) tu.d[i] = (uint8_t)(i * 7);
    int lens[9], tot = 0; uint8_t rec[9][32];
    for (int k = 0; k < 10; k++) { n = p25g_send(&g, &tu, k, o); if (k < 9) { lens[k] = n; memcpy(rec[k], o, (size_t)n); tot += n; } else CHECK(n == 0, "nine records per LDU"); }
    CHECK(rec[0][0] == 0x62 && lens[0] == 22 && lens[1] == 14 && lens[2] == 17 && lens[8] == 16 && rec[8][0] == 0x6A, "LDU1 record ids 0x62..0x6A, lengths 22 14 17.. 16");
    CHECK(sn_get24(rec[3] + 1) == 10200 && sn_get24(rec[4] + 1) == 1234567, "talk group in 0x65, source in 0x66");
    CHECK(!memcmp(rec[0] + 10, tu.d, 11) && !memcmp(rec[1] + 1, tu.d + 11, 11) && !memcmp(rec[8] + 4, tu.d + 88, 11), "IMBE info at offsets 10, 1, .., 4");
    struct p25g r; p25g_init(&r, "N0TEST"); p25g_start(&r, 0, o); b[0] = 0xF0; p25g_rx(&r, 1, b, 11, o, &u, &got);
    int units = 0;
    for (int k = 0; k < 9; k++) { p25g_rx(&r, 10 + (uint32_t)k, rec[k], lens[k], o, &u, &got); if (got) units++; }
    CHECK(units == 1 && u.src == 1234567 && u.dst == 10200 && u.seq == 0 && !u.lost && !memcmp(u.d, tu.d, 99) && (u.flags & SUF_LC), "the nine records back into the same LDU");
    /* LDU2, one record lost, encryption flag */
    tu.seq = 1;
    for (int k = 0; k < 9; k++) { n = p25g_send(&g, &tu, k, o); lens[k] = n; memcpy(rec[k], o, (size_t)n); }
    CHECK(rec[0][0] == 0x6B && rec[8][0] == 0x73 && rec[5][1] == 0x80, "LDU2 0x6B..0x73, ALGID 0x80 (clear) in 0x70");
    units = 0;
    for (int k = 0; k < 9; k++) { if (k == 4) continue; p25g_rx(&r, 20 + (uint32_t)k, rec[k], lens[k], o, &u, &got); if (got) units++; }
    CHECK(units == 1 && u.seq == 1 && u.lost == (1 << 4) && (u.flags & SUF_LOST) && !(u.flags & SUF_ENC), "a lost record: its frame marked lost");
    rec[5][1] = 0xAA; units = 0;
    for (int k = 0; k < 9; k++) { p25g_rx(&r, 40 + (uint32_t)k, rec[k], lens[k], o, &u, &got); if (got) units++; }
    CHECK(units == 1 && (u.flags & SUF_ENC), "ALGID not 0x80: encrypted");
    n = p25g_send(&g, &(struct spot_unit){ .type = SU_TERM }, 0, o);
    CHECK(n == 17 && o[0] == 0x80, "end record 0x80, 17 bytes");
    p25g_rx(&r, 60, o, 17, o, &u, &got); CHECK(got && u.type == SU_TERM, "end record parsed");
    rec[2][0] = 0x64; p25g_rx(&r, 70, rec[2], 16, o, &u, &got); CHECK(!got && r.L.n_bad > 0, "a record of the wrong length refused");
    CHECK(p25g_stop(&g, 100, o) == 11 && o[0] == 0xF1, "unlink 0xF1 + call");
}
static void t_nxdn(void)
{
    struct nxdng g; nxdng_init(&g, "n0test", 65000); uint8_t o[SPOT_PKT_MAX], b[64]; struct spot_unit u, tu; int got, n;
    n = nxdng_start(&g, 0, o);
    CHECK(n == 17 && !memcmp(o, "NXDNP", 5) && !memcmp(o + 5, "N0TEST    ", 10) && o[15] == 0xFD && o[16] == 0xE8, "NXDNP + call + TG 65000");
    nxdng_rx(&g, 10, o, 17, o, &u, &got); CHECK(g.L.st == SL_LINKED, "linked on the poll answer");
    memset(&tu, 0, sizeof tu); tu.src = 12345; tu.dst = 65000; tu.n = 33; tu.type = SU_VOICE; for (int i = 0; i < 33; i++) tu.d[i] = (uint8_t)(200 - i);
    n = nxdng_send(&g, &tu, 0, o);
    CHECK(n == 43 && !memcmp(o, "NXDND", 5) && o[5] == 0x30 && o[6] == 0x39 && o[7] == 0xFD && o[8] == 0xE8 && o[9] == NXDN_FL_GROUP && o[10] == 200, "NXDND 43: src, dst, group flag, frame");
    memcpy(b, o, 43); nxdng_rx(&g, 20, b, 43, o, &u, &got);
    CHECK(got && u.src == 12345 && u.dst == 65000 && !(u.flags & SUF_PRIV) && u.type == SU_VOICE && !memcmp(u.d, tu.d, 33), "NXDND parsed back");
    b[9] = NXDN_FL_END; nxdng_rx(&g, 30, b, 43, o, &u, &got); CHECK(u.type == SU_TERM && (u.flags & SUF_PRIV), "end flag, individual call");
    CHECK(nxdng_stop(&g, 40, o) == 17 && !memcmp(o, "NXDNU", 5), "NXDNU at exit");
}
static void t_m17(void)
{
    struct m17g g; uint8_t o[SPOT_PKT_MAX], b[64]; struct spot_unit u, tu; int got, n;
    CHECK(m17g_init(&g, "N0CALL", 'A', 0) == -1, "N0CALL refused");
    CHECK(m17g_init(&g, "N0TEST", '1', 0) == -2, "module must be A-Z");
    CHECK(m17g_init(&g, "N0TEST", 'c', 0) == 0, "lower-case module accepted");
    n = m17g_start(&g, 0, o);
    CHECK(n == 11 && !memcmp(o, "CONN", 4) && o[10] == 'C', "CONN (BillySpot relays: not LSTN)");
    memcpy(b, "ACKN", 4); m17g_rx(&g, 10, b, 4, o, &u, &got); CHECK(g.L.st == SL_LINKED, "linked (state mirrored)");
    memset(&tu, 0, sizeof tu); tu.n = 44; tu.sid = 0x4242; tu.type = SU_VOICE; uint8_t a6[6]; m17_addr_encode("N0TEST", a6); memcpy(tu.d + 6, a6, 6);
    tu.d[13] = 0x05; for (int i = 0; i < 16; i++) tu.d[28 + i] = (uint8_t)i;
    n = m17g_send(&g, &tu, 0, o); CHECK(n == 54 && m17_crc16(o, 54) == 0 && o[34] == 0 && o[35] == 0, "stream packet 54 B, CRC, FN 0");
    memcpy(b, o, 54); m17g_rx(&g, 20, b, 54, o, &u, &got);
    CHECK(got && u.sid == 0x4242 && !strcmp(u.scall, "N0TEST") && u.type == SU_VOICE && u.dt == 2 && u.d[28 + 15] == 15, "stream parsed back: caller, voice 3200, payload");
    tu.type = SU_TERM; m17g_send(&g, &tu, 0, o); CHECK(o[34] == 0x80 && o[35] == 1, "last frame: FN bit 15");
    b[40] ^= 1; m17g_rx(&g, 30, b, 54, o, &u, &got); CHECK(!got && g.n_crc == 1, "CRC error refused");
    struct m17g l; m17g_init(&l, "N0TEST", 'A', 1); n = m17g_start(&l, 0, o); CHECK(!memcmp(o, "LSTN", 4), "listen=1: LSTN");
    memcpy(b, "ACKN", 4); m17g_rx(&l, 1, b, 4, o, &u, &got); CHECK(m17g_send(&l, &tu, 0, o) == 0, "listen only: nothing sent to the reflector");
}
static void t_backoff(void)
{
    struct spot_link L; sl_init(&L); struct sl_par p = { 2000u, 5u, 60000u, 5000u };
    sl_start(&L, 0); int r1 = 0; uint32_t waits[4] = { 0 }; int nw = 0; uint32_t t;
    for (t = 0; t < 400000 && nw < 4; t += 100) { int st = L.st; if (sl_tick(&L, &p, t) == 1 && st == SL_WAIT) waits[nw++] = t; r1++; }
    CHECK(nw == 4, "four rounds");
    /* round 1: tries at 0-8 s, unanswered at 10 s, waits 10 s; round 2 from 20 s, waits 20 s; then 40, 60 */
    CHECK(waits[0] == 20000 && waits[1] == 50000 && waits[2] == 100000 && waits[3] == 170000, "back-off 10, 20, 40, 60 s (%u %u %u %u)", waits[0], waits[1], waits[2], waits[3]);
}
int main(void)
{
    t_hbp(); t_hbp_refuse(); t_ysf(); t_p25(); t_nxdn(); t_m17(); t_backoff();
    printf("t_net: %d ok, %d failed\n", n_ok, n_bad);
    return n_bad != 0;
}
