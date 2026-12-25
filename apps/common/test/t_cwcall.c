/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/cwcall.h (CW call sign assistant) and apps/common/scp.h (sorted call list on the card).
 *   cc -O1 -Wall -fsanitize=address,undefined -I.. -o t_cwcall t_cwcall.c && ./t_cwcall        (N0 calls only) */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../cwcall.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *DB[] = { "N0ABC", "N0ABD", "N0DIG", "N0LOC", "N0WX", "N0XYZ", "N0Q", 0 };
static int has(void *u, const char *c) { (void)u; for (int i = 0; DB[i]; i++) if (!strcmp(DB[i], c)) return 1; return 0; }

static void feed(struct cc_lane *L, const char *t, uint32_t *now)
{
    for (; *t; t++) { cc_put(L, *t, *now); *now += 60; }
    cc_flush(L, *now);
}

int main(void)
{
    /* element distance */
    CHECK(cc_eldist('E', 'I') == 1, "E/I");
    CHECK(cc_eldist('E', 'T') == 1, "E/T");
    CHECK(cc_eldist('N', 'D') == 1, "N/D");
    CHECK(cc_eldist('5', '4') == 1, "5/4");
    CHECK(cc_eldist('B', 'D') == 1, "B/D");
    CHECK(cc_eldist('C', 'K') == 1, "C/K");
    CHECK(cc_eldist('A', 'A') == 0, "A/A");
    CHECK(cc_eldist('0', '9') == 1, "0/9");
    CHECK(cc_eldist('B', 'E') == 3, "B/E %d", cc_eldist('B', 'E'));
    CHECK(cc_eldist('*', 'E') == 9, "no sign");
    /* call shape */
    CHECK(cc_shape("N0ABC"), "N0ABC");
    CHECK(cc_shape("N0ABC/P"), "N0ABC/P");
    CHECK(cc_shape("N0Q"), "N0Q");
    CHECK(!cc_shape("5NN"), "5NN");
    CHECK(!cc_shape("599"), "599");
    CHECK(!cc_shape("TEST"), "TEST");
    CHECK(!cc_shape("TU5NN"), "TU5NN");
    CHECK(!cc_shape("N0"), "N0");
    CHECK(!cc_shape("EE5E"), "EE5E: %d", cc_shape("EE5E"));
    CHECK(cc_word_ok("5NN") && cc_word_ok("1TT") && cc_word_ok("001") && cc_word_ok("TU"), "words");

    struct cc_lane L; uint32_t now = 1000;
    /* two identical readings: trust 3 without a list */
    cc_init(&L, 0, 0); feed(&L, "CQ CQ DE N0ABC N0ABC K", &now);
    CHECK(!strcmp(L.best, "N0ABC") && L.trust == 3, "repeat: %s %d", L.best, L.trust);
    /* one wrong reading out of three: the vote gives the call */
    cc_init(&L, 0, 0); feed(&L, "N0AEC DE N0XYZ", &now); now += 20000; feed(&L, "N0ABC N0ABC", &now);
    CHECK(!strcmp(L.best, "N0ABC") && L.trust == 3, "vote: %s %d", L.best, L.trust);
    cc_init(&L, 0, 0); feed(&L, "TEST N0IBC N0ABC N0ABC", &now);
    CHECK(!strcmp(L.last, "N0ABC") && L.ltrust == 3, "vote 2: %s %d", L.last, L.ltrust);
    /* two half-ruined readings (each one element off, in different places): no list = a tie (trust 1) ... */
    cc_init(&L, 0, 0); feed(&L, "N0ADC N0ABK", &now);
    CHECK(L.ltrust == 1, "tie without a list: %s %d", L.last, L.ltrust);
    /* ... the list knows exactly one combination: the call */
    cc_init(&L, has, 0); feed(&L, "N0ADC N0ABK", &now);
    CHECK(!strcmp(L.last, "N0ABC") && L.ltrust == 2, "tie with the list: %s %d", L.last, L.ltrust);
    /* one reading the list knows: trust 2; one reading the list snaps (one element off): trust 1, the list call */
    cc_init(&L, has, 0); feed(&L, "DE N0DIG K", &now);
    CHECK(!strcmp(L.best, "N0DIG") && L.trust == 2, "known: %s %d", L.best, L.trust);
    cc_init(&L, has, 0); feed(&L, "DE N0DIM K", &now);                 /* M = --, G = --. : one element     */
    CHECK(!strcmp(L.best, "N0DIG") && L.trust == 1, "snap: %s %d", L.best, L.trust);
    /* N0ABC / N0ABD are both in the list: a reading N0ABK (one element from C, two from D) is not forced */
    cc_init(&L, has, 0); feed(&L, "N0ABK", &now);
    CHECK(L.trust == 1, "snap ambiguous? %s %d", L.best, L.trust);
    /* a QSO lane: two calls; the shown call stays a sure one */
    cc_init(&L, 0, 0); feed(&L, "N0XYZ DE N0LOC TNX FER CALL UR 579 579 BK N0XYZ DE N0LOC", &now);
    CHECK(L.trust == 3 && (!strcmp(L.best, "N0LOC") || !strcmp(L.best, "N0XYZ")), "qso: %s %d", L.best, L.trust);
    /* a call split at a long letter gap is joined when an earlier reading says so */
    cc_init(&L, 0, 0); feed(&L, "CQ DE N0XYZ N0X YZ K", &now);
    CHECK(!strcmp(L.last, "N0XYZ") && L.ltrust == 3, "join: %s %d", L.last, L.ltrust);
    /* glued at a lost word gap, a noise dot at the end, a call that looks like a cut number */
    CHECK(cc_shape("N0O") && !cc_word_ok("N0O") && cc_word_ok("TT7"), "N0O / TT7");
    CHECK(!cc_shape("N0LCEN0LC"), "two calls glued are not one call");
    { char o[2][CC_W]; int k = cc_split("DEN0W", o); CHECK(k == 1 && !strcmp(o[0], "N0W"), "split DEN0W %d %s", k, o[0]);
      k = cc_split("N0LCEN0LC", o); CHECK(k == 2 && !strcmp(o[0], "N0LC") && !strcmp(o[1], "N0LC"), "split two %d", k);
      k = cc_split("EEN0Q", o); CHECK(k == 1 && !strcmp(o[0], "N0Q"), "split EEN0Q"); CHECK(!cc_split("EIEIT", o), "noise"); }
    cc_init(&L, 0, 0); feed(&L, "DEN0W N0W", &now);
    CHECK(!strcmp(L.last, "N0W") && L.ltrust == 3, "glued + plain: %s %d", L.last, L.ltrust);
    cc_init(&L, 0, 0); feed(&L, "N0LCEN0LC", &now);
    CHECK(L.nev == 2 && !strcmp(L.last, "N0LC") && L.ltrust == 3, "two glued: %d %s %d", L.nev, L.last, L.ltrust);
    cc_init(&L, 0, 0); feed(&L, "N0TM N0TME", &now);
    CHECK(!strcmp(L.last, "N0TM") && L.ltrust == 3, "noise dot: %s %d", L.last, L.ltrust);
    /* readings far apart in time are not voted together */
    cc_init(&L, 0, 0); feed(&L, "N0ABC", &now); now += CC_AGE + 1000; feed(&L, "N0ABC", &now);
    CHECK(L.ltrust == 1, "age: %d", L.ltrust);
    /* text trust: a real over scores high, noise letters low */
    CHECK(cc_trust_text("CQ CQ DE N0ABC N0ABC K") == 100, "trust cq %d", cc_trust_text("CQ CQ DE N0ABC N0ABC K"));
    CHECK(cc_trust_text("GM OM NAME ED QTH DALLAS") >= 90, "trust plain %d", cc_trust_text("GM OM NAME ED QTH DALLAS"));
    CHECK(cc_trust_text("E I T EE IT S H TE IE ES5") < 30, "trust noise %d", cc_trust_text("E I T EE IT S H TE IE ES5"));
    printf("t_cwcall: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
