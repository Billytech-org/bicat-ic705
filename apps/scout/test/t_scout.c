/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_scout.c - SCOUT.APP's core (scout.h): SCOUT.TXT lines, the hop schedule over a simulated hour (FT8 entries hop
 * 14.6 s into their last slot, every slot captured is one tuned at least 0.3 s before it began, activity entries keep
 * their dwell, rounds counted, midnight), the sender / locator of FT8 messages, distances. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../scout.h"

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

int main(void)
{
    /* ---- SCOUT.TXT */
    struct { const char *l; int r; uint32_t hz; int mode, dwell; const char *label; } L[] = {
        { "14.074 FT8", 1, 14074000, SC_FT8, 30, "" },
        { "  7.074  ft8  45  40 m FT8", 1, 7074000, SC_FT8, 45, "40 m FT8" },
        { "146.52 FM-D 20 simplex", 1, 146520000, SC_FMD, 20, "simplex" },
        { "7.030\tKEEP\t60\tCW QRP watering hole", 1, 7030000, SC_KEEP, 60, "CW QRP wate" },
        { "121.5 AM", 1, 121500000, SC_AM, 30, "" },
        { "10.1404 usb-d 15", 1, 10140400, SC_USBD, 15, "" },
        { "# comment", 0, 0, 0, 0, 0 }, { "", 0, 0, 0, 0, 0 },
        { "14.074 SSB", -1, 0, 0, 0, 0 }, { "14.074", -1, 0, 0, 0, 0 }, { "0.010 AM", -1, 0, 0, 0, 0 },
        { "500 FT8", -1, 0, 0, 0, 0 }, { "14.074 FT8 5", -1, 0, 0, 0, 0 }, { "14.074 FT8 9999", -1, 0, 0, 0, 0 },
        { "14x074 FT8", -1, 0, 0, 0, 0 }, { "14.074 FT8 30x", -1, 0, 0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) {
        struct sc_entry e; int r = sc_line(L[i].l, (int)strlen(L[i].l), 30, &e);
        if (r != L[i].r) { FAIL("'%s': %d want %d", L[i].l, r, L[i].r); continue; }
        if (r == 1 && (e.hz != L[i].hz || e.mode != L[i].mode || e.dwell_s != L[i].dwell || strcmp(e.label, L[i].label)))
            FAIL("'%s': %u %d %d '%s'", L[i].l, e.hz, e.mode, e.dwell_s, e.label);
    }
    struct sc_entry t; sc_line("1.840 FT8 15", 12, 30, &t); if (sc_slots(&t) != 1) FAIL("15 s = 1 slot");
    sc_line("1.840 FT8 30", 12, 30, &t); if (sc_slots(&t) != 2) FAIL("30 s = 2 slots");
    sc_line("1.840 FT8 40", 12, 30, &t); if (sc_slots(&t) != 3) FAIL("40 s = 3 slots (rounded)");

    /* ---- the schedule: a list of FT8 and activity entries, an hour from 23:40 (midnight inside), 100 ms steps.
     * The app's rule, as sc.c runs it: at each slot start a capture begins if sc_slot_ok; it completes 14.6 s in, then
     * slots_done++; sc_next_action is asked every step. */
    struct sc_entry E[4];
    sc_line("14.074 FT8 30", 13, 30, &E[0]); sc_line("7.030 KEEP 20", 13, 30, &E[1]);
    sc_line("7.074 FT8 15", 12, 30, &E[2]); sc_line("146.52 FM-D 45", 14, 30, &E[3]);
    struct sc_sched S; uint32_t now = (23u * 3600u + 40u * 60u + 7u) * 1000u; sc_start(&S, E, now);
    int capturing = 0, rounds = 0, hops = 0, caps = 0, bad = 0; uint32_t cap_slot = 0;
    uint32_t t_entry = now;
    for (int step = 0; step < 36000; step++) {
        now = (now + 100u) % 86400000u;
        uint32_t pos = now % SC_SLOT_MS, slot0 = now - pos;
        if (E[S.cur].mode == SC_FT8) {
            if (!capturing && pos < 100u && sc_slot_ok(&S, slot0)) { capturing = 1; cap_slot = slot0; }
            if (capturing && pos >= SC_CAP_MS && slot0 == cap_slot) { capturing = 0; S.slots_done++; caps++;
                if (sc__elapsed(t_entry, cap_slot) < 300u) bad++; }
        }
        if (sc_next_action(&S, E, 1, now) == SC_HOP) {
            const struct sc_entry *c = &E[S.cur];
            uint32_t stay = sc__elapsed(t_entry, now);
            if (c->mode == SC_FT8) { if (pos < SC_CAP_MS || pos > SC_CAP_MS + 100u) FAIL("FT8 hop at %u ms into the slot", pos); }
            else if (stay < c->dwell_s * 1000u || stay > c->dwell_s * 1000u + 100u) FAIL("%s stayed %u ms", c->label, stay);
            rounds += sc_hop(&S, E, 4, now); hops++; t_entry = now; capturing = 0;
        }
    }
    if (bad) FAIL("%d captures of a slot that began before the entry was tuned", bad);
    if (rounds < 10 || S.round != rounds) FAIL("rounds %d / %d", rounds, S.round);
    printf("schedule: an hour across midnight: %d hops, %d FT8 slots captured, %d rounds\n", hops, caps, rounds);
    /* decoding off: FT8 entries keep their dwell like the others */
    sc_start(&S, E, 1000); if (sc_next_action(&S, E, 0, 1000 + 29999) != SC_STAY || sc_next_action(&S, E, 0, 1000 + 30000) != SC_HOP) FAIL("FT8 without decode: dwell");

    /* ---- senders and locators */
    struct { const char *m, *call, *grid; int r; } M[] = {
        { "CQ K1ABC FN42", "K1ABC", "FN42", 0 }, { "CQ DX JA1XYZ PM95", "JA1XYZ", "PM95", 0 }, { "CQ POTA W9XYZ EN37", "W9XYZ", "EN37", 0 },
        { "K1ABC W9XYZ EN37", "W9XYZ", "EN37", 0 }, { "W9XYZ K1ABC -12", "K1ABC", "", 0 }, { "W9XYZ K1ABC RR73", "K1ABC", "", 0 },
        { "W9XYZ K1ABC R-05", "K1ABC", "", 0 }, { "CQ VE3/K1ABC", "VE3/K1ABC", "", 0 }, { "K1ABC <PJ4/W9XYZ> 73", "PJ4/W9XYZ", "", 0 },
        { "TNX BOB 73 GL", "", "", -1 }, { "CQ", "", "", -1 }, { "", "", "", -1 }, { "a1b2c3d4e5f6g7h8 xx", "", "", -1 },
    };
    for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++) {
        char c[12], g[5]; int r = sc_sender(M[i].m, c, g);
        if (r != M[i].r || (r == 0 && (strcmp(c, M[i].call) || strcmp(g, M[i].grid)))) FAIL("'%s': %d '%s' '%s'", M[i].m, r, c, g);
    }
    double a, b, c, d;
    if (sc_loc("FN42", &a, &b) || fabs(a - 42.5) > 1e-9 || fabs(b + 71.0) > 1e-9) FAIL("FN42 %f %f", a, b);
    if (!sc_loc("RR73X", &a, &b) || !sc_loc("ZZ00", &a, &b)) FAIL("bad locators taken");
    sc_loc("IO91wm", &a, &b); sc_loc("FN30as", &c, &d);              /* London - New York: about 5,570 km             */
    double km = sc_km(a, b, c, d); if (fabs(km - 5570) > 40) FAIL("London - New York %.0f km", km);
    if (fabs(sc_km(0, 0, 0, 180) - 20015.1) > 1) FAIL("half the equator %.1f", sc_km(0, 0, 0, 180));
    /* SCOUT.CFG */
    int32_t v[SCOUT_NCK]; kv_load("dwell=45\r\ndecode=0\r\nrounds=3\r\n", SCOUT_CK, SCOUT_NCK, v);
    if (v[0] != 45 || v[1] != 0 || v[2] != 3) FAIL("SCOUT.CFG");
    printf(fails ? "t_scout: %d FAILED\n" : "t_scout: ALL PASS\n", fails);
    return fails != 0;
}
