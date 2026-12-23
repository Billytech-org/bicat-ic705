/* wsprtx - host test of the WSPR encoder: reads tests/golden/wspr/tx/tx_expected.json's messages (one per line on
 * stdin, as extracted by run_golden.sh) and writes the checker's JSON ({"messages": [{"msg", "tones" | "error"}]}).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/wspr_fec.h"
#include "../../common/wspr_msg.h"
int main(void)
{
    char line[256]; int first = 1;
    printf("{\"app\": \"wspr\", \"messages\": [\n");
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        uint8_t d[7], t[WSPR_NSYM]; int r = wspr_pack_text(line, d);
        printf("%s  {\"msg\": \"%s\", ", first ? "" : ",\n", line); first = 0;
        if (r < 0) { printf("\"error\": %d}", r); continue; }
        wspr_encode_tones(d, t);
        printf("\"tones\": \""); for (int i = 0; i < WSPR_NSYM; i++) putchar('0' + t[i]); printf("\"}");
    }
    printf("\n]}\n");
    return 0;
}
