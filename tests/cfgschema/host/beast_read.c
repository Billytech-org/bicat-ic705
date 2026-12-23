/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * beast_read.c - BillyBEAST's BEAST.CFG key reader (apps/beast/beastcfg.h bc_kv, as beast.c cfg_load calls it) on the
 * PC: the 1,023 bytes cfg_load reads, the first line of a key counts, the value up to CR / LF.
 *   beast_read FILE KEY ...     prints "key=value" for every KEY found (a missing key prints nothing) */
#include <stdio.h>
#include "../../../apps/beast/beastcfg.h"

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: beast_read FILE KEY ...\n"); return 2; }
    static char b[BC_MAX + 1]; FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    int n = (int)fread(b, 1, BC_MAX, f); fclose(f);       /* cfg_load: icap_read(fd, b, BC_MAX) */
    for (int i = 2; i < argc; i++) { char v[48]; if (bc_kv(b, n, argv[i], v, sizeof v)) printf("%s=%s\n", argv[i], v); }
    return 0;
}
