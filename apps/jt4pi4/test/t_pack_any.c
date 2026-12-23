/* t_pack_any - jt4_pack_any: a standard message longer than 13 characters is still sent as a standard message
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <string.h>
#include "../../common/jt4_msg.h"

static int fails;
static void want(const char *m, int rc, int std)
{
    uint8_t d[9]; int s = -1, r = jt4_pack_any(m, d, &s);
    int ok = r == rc && (r || s == std);
    if (ok && !r && std) { char u[32]; ok = !jt4_unpack(d, u) && !strcmp(u, m); }
    printf("%s  '%s' -> %d std=%d (want %d std=%d)\n", ok ? "PASS" : "FAIL", m, r, s, rc, std);
    fails += !ok;
}

int main(void)
{
    want("N0ABC N0XYZ EM73", 0, 1);          /* 16 characters: the usual QSO call, standard */
    want("N0ABC N0XYZ -15", 0, 1);
    want("N0ABC N0XYZ RRR", 0, 1);
    want("CQ N0XYZ EM73", 0, 1);
    want("TNX 73 GL", 0, 0);                  /* free text */
    want("THIS IS TOO LONG TEXT", JT4_E_LEN, 0);   /* neither standard nor 13 characters */
    printf("%d failed\n", fails);
    return fails != 0;
}
