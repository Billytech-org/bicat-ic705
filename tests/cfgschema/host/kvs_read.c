/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * kvs_read.c - the kvstr.h reader (apps/common/kvstr.h kvs_get, unchanged) on the PC, with an app's table copied out of
 * its source by test_cfgwrite.py (-include TABLE.h defines KVS_TABLE, KVS_N and KVS_LIMIT).
 *   kv_read FILE      reads the first KVS_LIMIT bytes as the app's kvs_load does and prints what kvs_get keeps, one
 *                     "key=value" line each, in table order */
#include <stdio.h>
#include <stdint.h>
#define KVS_OPEN(n, m) (-1)
#define KVS_READ(f, b, n) (-1)
#define KVS_WRITE(f, b, n) (-1)
#define KVS_CLOSE(f) (0)
#include "../../../apps/common/kvstr.h"
#include KVS_TABLE_H

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: kv_read FILE\n"); return 2; }
    static char b[KVS_LIMIT + 1]; FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    size_t n = fread(b, 1, KVS_LIMIT, f); fclose(f); b[n] = 0;
    for (int i = 0; i < KVS_N; i++) { char v[KVS_VMAX]; kvs_get(&KVS_TABLE[i], b, v); printf("%s=%s\n", KVS_TABLE[i].key, v); }
    return 0;
}
