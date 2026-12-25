/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * kv_read.c - the SAT / FOX / SCOUT / MORSE settings reader (apps/common/kvcfg.h kv_load, unchanged) on the PC, with
 * one app's table: built with -DHDR='"../../../apps/sat/satfile.h"' -DTAB=SAT_CK -DNTAB=SAT_NCK.
 *   kv_read FILE      reads the first 255 bytes as the apps do (static char b[256], read_file sizeof b) and prints
 *                     what kv_load keeps, one "key=value" line each, in table order */
#include <stdio.h>
#include HDR

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: kv_read FILE\n"); return 2; }
    static char b[256]; FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
    int32_t v[NTAB]; kv_load(b, TAB, NTAB, v);
    for (int i = 0; i < NTAB; i++) printf("%s=%d\n", TAB[i].key, (int)v[i]);
    return 0;
}
