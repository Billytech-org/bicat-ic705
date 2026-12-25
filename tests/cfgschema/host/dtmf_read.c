/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * dtmf_read.c - DTMF.APP's DTMF.CFG reader (apps/common/dtmf.h dt_rules_init, unchanged) on the PC.
 *   dtmf_read FILE      reads the first 511 bytes as dtmf.c load() does (static char b[512]) and prints what the
 *                       rules keep, one "key=value" line each, in DT_CK order, then the DT_CS text keys (v1.1) */
#include <stdio.h>
#include "../../../apps/common/dtmf.h"

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: dtmf_read FILE\n"); return 2; }
    static char b[512]; FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
    struct dt_rules r; dt_rules_init(&r, b);
    const uint8_t v[DT_NCK] = { r.c.tries, r.c.lockmin, r.c.gap_s, r.c.again_s, r.c.tmo_s, r.c.ka_s };
    for (int i = 0; i < DT_NCK; i++) printf("%s=%u\n", DT_CK[i].key, (unsigned)v[i]);
    const char *t[DT_NCS] = { r.mq_host, r.mq_user };
    for (int i = 0; i < DT_NCS; i++) printf("%s=%s\n", DT_CS[i].key, t[i]);
    return 0;
}
