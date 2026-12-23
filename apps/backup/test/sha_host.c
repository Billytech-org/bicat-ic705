/* Host harness for apps/common/sha256.h: reads stdin, feeds it in chunks of argv[1] bytes, prints the hex digest.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include "../../common/sha256.h"
int main(int argc, char **argv)
{
    int chunk = argc > 1 ? atoi(argv[1]) : 4096;
    static unsigned char b[1 << 16];
    struct sha256 s; sha256_init(&s);
    size_t n;
    while ((n = fread(b, 1, (size_t)chunk, stdin)) > 0) sha256_update(&s, b, (uint32_t)n);
    unsigned char d[32]; char h[65];
    sha256_final(&s, d); sha256_hex(d, h); puts(h);
    return 0;
}
