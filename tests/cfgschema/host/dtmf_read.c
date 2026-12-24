/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * dtmf_read.c - DTMF.APP's DTMF.CFG reader (apps/common/dtmf.h dt_rules_init, unchanged) on the PC.
 *   dtmf_read FILE      reads the first 255 bytes as dtmf.c load() does (static char b[256]) and prints what the
 *                       rules keep, one "key=value" line each, in DT_CK order */
#include <stdio.h>
#include "../../../apps/common/dtmf.h"

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: dtmf_read FILE\n"); return 2; }
    static char b[256]; FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
    struct dt_rules r; dt_rules_init(&r, b);
    const uint8_t v[5] = { r.c.tries, r.c.lockmin, r.c.gap_s, r.c.again_s, r.c.tmo_s };
    for (int i = 0; i < 5; i++) printf("%s=%u\n", DT_CK[i].key, (unsigned)v[i]);
    return 0;
}
