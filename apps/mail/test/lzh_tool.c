/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * The B2F container (apps/common/lzhuf.h) as a filter for test/fake_cms.py:
 *   lzh_tool c < plain > image        CRC + length + LZHUF stream
 *   lzh_tool d < image > plain        exit 1 if broken; exit 3 if only the CRC differs */
#include <stdio.h>
#include <string.h>
#include "../../common/lzhuf.h"
static uint8_t in[1 << 20], out[1 << 20]; static struct lzh T;
int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    size_t n = fread(in, 1, sizeof in, stdin);
    if (argv[1][0] == 'c') { int32_t r = lzh_pack_b2(&T, in, (uint32_t)n, out, sizeof out); if (r < 0) return 1; fwrite(out, 1, (size_t)r, stdout); return 0; }
    uint32_t L = 0; int crc = 0; if (lzh_unpack_b2(&T, in, (uint32_t)n, out, sizeof out, &L, &crc)) return 1;
    fwrite(out, 1, L, stdout); return crc ? 0 : 3;
}
