/* host: ../../common/acars_rx.h on a WAV (12 or 24 kHz, 16-bit mono PCM)   achost in.wav [-v]
 * One line per checked block: "MSG <sample> <snr> <fixed> <mode> <addr> <ack> <label> <blk> <more> |<text>|"
 * (text with CR LF as \r \n). Last line: statistics. ACARS_N0=<n> starts the sample counter there (wrap test). SPDX-License-Identifier: LicenseRef-BICAT-Proprietary
 * (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/acars_rx.h"
static struct acars_rx R; static long pos; static int verbose;
static void cb(void *c, const struct acars_msg *m)
{
    (void)c;
    printf("MSG %ld %d %d %c %s %c %s %c %d |", pos, m->snr_db, m->fixed, m->mode, m->addr[0] ? m->addr : "-",
           m->ack == 0x15 ? '!' : m->ack, m->label, m->blk, m->more);
    for (const char *p = m->text; *p; p++) { if (*p == '\r') printf("\\r"); else if (*p == '\n') printf("\\n"); else putchar(*p); }
    printf("|\n");
    if (verbose) { struct acars_info inf; char L[24][ACARS_LW]; acars_info(m, &inf); int n = acars_detail(m, &inf, L, 24); for (int i = 0; i < n; i++) printf("   %s\n", L[i]); }
}
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: achost in.wav [-v]\n"); return 2; }
    verbose = argc > 2 && !strcmp(argv[2], "-v");
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    unsigned char h[44]; if (fread(h, 1, 44, f) != 44) return 1;
    int rate = h[24] | h[25] << 8 | h[26] << 16 | h[27] << 24, ch = h[22];
    if (ch != 1 || (rate != 12000 && rate != 24000)) { fprintf(stderr, "need mono 12/24 kHz, got %d ch %d Hz\n", ch, rate); return 1; }
    acars_init(&R, rate, cb, 0);
    if (getenv("ACARS_N0")) { R.n = (uint32_t)strtoul(getenv("ACARS_N0"), 0, 0); R.wrapped = 1; }   /* test: counter wrap */
    static int16_t b[4096]; size_t k;
    while ((k = fread(b, 2, 4096, f)) > 0) { for (size_t i = 0; i < k; i += 240) { int m = k - i < 240 ? (int)(k - i) : 240; acars_feed(&R, b + i, m); pos += m; } }
    int16_t z[240] = { 0 }; for (int i = 0; i < 40; i++) acars_feed(&R, z, 240);   /* flush */
    printf("STAT syncs %u frames %u bad %u fixed %u\n", R.syncs, R.frames, R.bad, R.fixedn);
    return 0;
}
