/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: as apps/common/q65_codec.h (Q65 in the WSJT-X 2.6.1 User Guide, 17.2.7) and
 * apps/common/ftx_pack.h (QEX July/August 2020, the 77-bit message).
 * Host: the app's transmit path (ftx_pack with FT4.APP's rules, as the old Q65 app's ft8_lib packer behaved, then
 * q65_tones) on the messages of tests/golden/q65/tx/tx_expected.json; writes the checker's --tx JSON.
 *   q65tx GOLDEN_TX_JSON > cand_tx.json */
#include <stdio.h>
#include <string.h>
#include "../../common/ftx_pack.h"
#include "../../common/q65_codec.h"

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: q65tx tx_expected.json\n"); return 2; }
    FILE *f = fopen(argv[1], "r"); if (!f) return 1;
    static char buf[1 << 16]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
    q65_init();
    printf("{\"app\": \"q65\", \"messages\": [");
    int first = 1;
    for (char *p = buf; (p = strstr(p, "\"msg\": \"")) != 0; ) {
        p += 8; char msg[64]; int k = 0; while (*p && *p != '"' && k < 63) msg[k++] = *p++; msg[k] = 0;
        uint8_t a[10] = { 0 }, t[85];
        int rc = ftx_pack(msg, a, FTX_RULES_ANY);
        printf("%s\n {\"msg\": \"%s\"", first ? "" : ",", msg); first = 0;
        if (rc) { printf(", \"error\": 5}"); continue; }
        printf(", \"payload\": \""); for (int i = 0; i < 10; i++) printf("%02x", a[i]);
        q65_tones(a, t);
        printf("\", \"tones\": ["); for (int i = 0; i < 85; i++) printf("%s%d", i ? ", " : "", t[i]); printf("]}");
    }
    printf("\n]}\n");
    return 0;
}
