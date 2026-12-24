/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/mail/mailrx.h: which frames become mail for N0TEST (UI to us, connect attempts, I-frame text, BBS
 * traffic naming us), the SSID list, the 10-minute repeat filter, and what must not count (our own frames, other
 * calls that merely start with ours, a "TO:" for someone else).
 *   gcc -O1 -Wall -I../../common -o t_mailrx t_mailrx.c && ./t_mailrx */
#include <stdio.h>
#include <string.h>
#include "../mailrx.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint8_t buf[AX25_MAXFRAME]; static struct ax25_frame F;
static struct ax25_frame *fr(const char *src, const char *dst, uint8_t ctl, int cmd, const char *info)
{
    struct ax25_addr s, d; ax25_call(&s, src); ax25_call(&d, dst);
    int pid = (ctl & 1) == 0 || ctl == AX_UI ? AX_PID_NONE : -1, il = info ? (int)strlen(info) : 0;
    int n = ax25_build(buf, sizeof buf, &d, &s, 0, 0, cmd, ctl, pid, (const uint8_t *)info, il);
    return n > 0 && ax25_parse(buf, n, &F) ? &F : 0;
}
int main(void)
{
    struct mrx M; struct ax25_addr me; ax25_call(&me, "N0TEST"); mrx_init(&M, &me, 0); uint32_t t = 1000;
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST", AX_UI, 1, "You have mail"), t) == MRX_UI, "UI to us");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST", AX_UI, 1, "You have mail"), t + 5000) == MRX_NONE, "the same again within 10 min: once");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST", AX_UI, 1, "You have mail"), t + 700000) == MRX_UI, "after 10 min: again");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST-7", AX_UI, 1, "x"), t) == MRX_UI, "any SSID when mailssid= is empty");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST", AX_UI, 1, 0), t) == MRX_NONE, "UI without text: nothing");
    CHECK(mrx_classify(&M, fr("N0FRND", "N0TEST", AX_SABM | AX_PF, 1, 0), t) == MRX_TRIED, "SABM: tried to connect");
    CHECK(mrx_classify(&M, fr("N0FRND", "N0TEST", AX_SABM | AX_PF, 1, 0), t + 3000) == MRX_NONE, "SABM retries: once");
    CHECK(mrx_classify(&M, fr("N0FRND", "N0TEST", 0 << 1 | 0 << 5, 1, "Hi Billy, are you there?"), t) == MRX_IFRAME, "I-frame text to us");
    CHECK(mrx_classify(&M, fr("N0FRND", "N0TEST", AX_RR, 0, 0), t) == MRX_NONE, "RR: nothing");
    CHECK(mrx_classify(&M, fr("N0TEST-3", "N0TEST", AX_UI, 1, "own"), t) == MRX_NONE, "our own frame (other SSID)");
    /* BBS traffic */
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 2 << 1, 1, "SP N0TEST @ N0BBS.#NCA.CA.USA.NOAM\r"), t) == MRX_HEARD, "SP N0TEST");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 3 << 1, 1, "Msg# 1234\rTo: n0test\rFrom: N0FRND\r"), t) == MRX_HEARD, "To: (lower case)");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0BBS2", 4 << 1, 1, "FB P N0FRND N0BBS N0TEST 24657_N0BBS 1345\rF> 3A\r"), t) == MRX_HEARD, "FBB proposal for us");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0BBS2", 5 << 1, 1, "FB P N0FRND N0TEST N0OTHR 24658_N0BBS 1345\r"), t) == MRX_NONE, "FBB proposal through us as the BBS field: not ours");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 6 << 1, 1, "SP N0TESTX\r"), t) == MRX_NONE, "N0TESTX is not N0TEST");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 7 << 1, 1, "To: N0OTHR\rcc N0TEST later\r"), t) == MRX_NONE, "a mention is not a recipient");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 1 << 1, 1, "ESP N0TEST\r"), t) == MRX_NONE, "SP inside a word");
    CHECK(mrx_classify(&M, fr("N0BBS", "N0OTHR", 1 << 1, 1, "SP N0TEST/P\r"), t) == MRX_NONE, "N0TEST/P is another call");
    /* SSID list */
    uint16_t mk = 0; CHECK(mrx_ssids("0,7, 10", &mk) == 0 && mk == (1 | 1 << 7 | 1 << 10), "mailssid= list");
    CHECK(mrx_ssids("16", &mk) < 0 && mrx_ssids("1;2", &mk) < 0, "bad lists refused");
    CHECK(mrx_ssids("", &mk) == 0 && mk == 0, "empty: any");
    mrx_init(&M, &me, 1 | 1 << 7);
    CHECK(mrx_classify(&M, fr("N0BBS", "N0TEST-7", AX_UI, 1, "seven"), t) == MRX_UI && mrx_classify(&M, fr("N0BBS", "N0TEST-5", AX_UI, 1, "five"), t) == MRX_NONE, "only the listed SSIDs");
    printf("t_mailrx: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
