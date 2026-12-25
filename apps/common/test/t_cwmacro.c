/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/cwmacro.h (CW macros and the contest Enter flow for cw_send, runtime RD). N0 calls only.
 *   cc -O1 -Wall -fsanitize=address,undefined -o t_cwmacro t_cwmacro.c && ./t_cwmacro */
#include <stdio.h>
#include <string.h>
#include "../cwmacro.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *join(struct cm_chunk *c, int n, char *o)
{
    o[0] = 0; for (int i = 0; i < n; i++) { if (i) strcat(o, "|"); strcat(o, c[i].t); }
    return o;
}

int main(void)
{
    struct cm_ctx c = { "N0ABC", "N0XYZ", "ED", "599", "5NN 007", "3A AL", "EM73", 7, 6, -12, 25, 0 };
    struct cm_chunk ch[16]; char o[512]; int n;
    n = cm_expand("CQ CQ DE {MYCALL} {MYCALL} K", &c, ch, 16);
    CHECK(n == 1 && !strcmp(ch[0].t, "CQ CQ DE N0ABC N0ABC K") && ch[0].wpm == 25, "cq: %d %s", n, join(ch, n, o));
    n = cm_expand("{CALL} 5NN {NR}", &c, ch, 16);
    CHECK(n == 1 && !strcmp(ch[0].t, "N0XYZ 5NN 007"), "exch %s", join(ch, n, o));
    c.cut = 1; n = cm_expand("{CALL} 5NN {NR}", &c, ch, 16);
    CHECK(!strcmp(ch[0].t, "N0XYZ 5NN TT7"), "cut 1 %s", ch[0].t);
    c.cut = 2; c.nr = 159; n = cm_expand("{NR}", &c, ch, 16);
    CHECK(!strcmp(ch[0].t, "AEN"), "cut 2 %s", ch[0].t);
    c.cut = 0; c.nr = 1234; n = cm_expand("{NR}", &c, ch, 16);
    CHECK(!strcmp(ch[0].t, "1234"), "4 digits %s", ch[0].t);
    c.nr = 7;
    /* speed steps: a new chunk at +2 WPM, back at the base for the next macro */
    n = cm_expand("5NN >TU<", &c, ch, 16);
    CHECK(n == 2 && !strcmp(ch[0].t, "5NN ") && ch[0].wpm == 25 && !strcmp(ch[1].t, "TU") && ch[1].wpm == 27, "speed: %s %d %d", join(ch, n, o), ch[0].wpm, n > 1 ? ch[1].wpm : 0);
    /* prosigns joined, lower case, characters without a sign dropped */
    n = cm_expand("tu 73 |SK| ee#", &c, ch, 16);
    CHECK(n == 1 && !strcmp(ch[0].t, "TU 73 ^SK EE"), "prosign %s", ch[0].t);
    CHECK(cm_expand("|XX|", &c, ch, 16) < 0, "unknown prosign refused");
    CHECK(cm_expand("{FOO}", &c, ch, 16) < 0, "unknown field refused");
    CHECK(cm_expand("{CALL", &c, ch, 16) < 0, "open field refused");
    /* long texts: cut at spaces into <= 30 characters, the word gap kept at the end of a chunk */
    n = cm_expand("{CALL} DE {MYCALL} TNX FER CALL UR RST {RST} {RST} NAME {NAME} QTH {LOC} HW?", &c, ch, 16);
    int ok = n >= 2; for (int i = 0; i < n; i++) ok &= strlen(ch[i].t) <= CM_CHUNK;
    char all[512] = ""; for (int i = 0; i < n; i++) strcat(all, ch[i].t);
    CHECK(ok && !strcmp(all, "N0XYZ DE N0ABC TNX FER CALL UR RST 599 599 NAME ED QTH EM73 HW?"), "chunks %d: %s", n, join(ch, n, o));
    CHECK(cm_expand("N0XYZN0XYZN0XYZN0XYZN0XYZN0XYZN0", &c, ch, 16) < 0, "a word over 30 refused");
    n = cm_expand("{SNR} {EXCH} {RCV}", &c, ch, 16);
    CHECK(n == 1 && !strcmp(ch[0].t, "-12 3A AL 5NN 007"), "snr exch rcv %s", ch[0].t);
    /* the contest Enter flow, run (CQ) */
    struct cm_esm e; cm_esm_init(&e, 1, 1);
    CHECK(cm_enter(&e, 0, 0) == CM_SEND_CQ, "run: empty = CQ");
    CHECK(cm_enter(&e, 1, 0) == CM_SEND_EXCH, "run: call = exchange");
    CHECK(cm_enter(&e, 1, 0) == CM_SEND_AGN, "run: no exchange copied = AGN?");
    CHECK(cm_enter(&e, 1, 1) == CM_SEND_TU_LOG, "run: their exchange = TU + log");
    CHECK(e.serial == 1, "serial before the log"); cm_esm_logged(&e);
    CHECK(e.serial == 2 && e.st == CM_IDLE, "serial after the log");
    CHECK(cm_enter(&e, 1, 0) == CM_SEND_EXCH, "run: next caller answered directly");
    /* search and pounce */
    cm_esm_init(&e, 0, 5);
    CHECK(cm_enter(&e, 0, 0) == CM_SEND_NONE, "s&p: empty = nothing");
    CHECK(cm_enter(&e, 1, 0) == CM_SEND_MYCALL, "s&p: call = my call");
    CHECK(cm_enter(&e, 1, 1) == CM_SEND_EXCH_LOG, "s&p: their exchange = mine + log");
    printf("t_cwmacro: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
