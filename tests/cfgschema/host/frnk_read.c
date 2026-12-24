/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * frnk_read.c - FRANKEN 2's own FRNK.CFG reader (apps/franken2/franken2.c cfg_load, unchanged) on the PC.
 *   frnk_read FILE      prints every value cfg_load() keeps, one "key=value" line each, in the FLD/KEY order,
 *                       then the file-only keys (modes txtest bench dmradj txlevel txinv rxpol; rxpol as written:
 *                       0, 1, 2 for cfg_load's 0, 1, -1)
 * The fake service table is the file part of apps/franken2/test/fkhost.c. */
#define FK_HOST 1
#define memcpy fk_memcpy
#define memset fk_memset
#include "../../../apps/franken2/franken2.c"
#undef memcpy
#undef memset
#include <stdio.h>
#include <string.h>

static const char *PATHNAME; static FILE *FD;
static int f_open(const char *name, int mode)
{
    if ((mode & 15) != ICAP_O_READ || strcmp(name, "FRNK.CFG") || FD) return -2;
    FD = fopen(PATHNAME, "rb"); return FD ? 0 : -2;
}
static int f_read(int fd, void *b, uint32_t n) { return fd == 0 && FD ? (int)fread(b, 1, n, FD) : -1; }
static int f_close(int fd) { if (fd == 0 && FD) { fclose(FD); FD = 0; } return 0; }
static void f_decode(const char *s) { fprintf(stderr, "decode_out: %s\n", s); }
static struct bicat_svc SV;
int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: frnk_read FILE\n"); return 2; }
    PATHNAME = argv[1];
    SV.icap.abi_version = 3; SV.icap.size = sizeof SV;
    SV.icap.f_open = f_open; SV.icap.f_read = f_read; SV.icap.f_close = f_close; SV.icap.decode_out = f_decode;
    icap_use(&SV.icap);
    cfg_load();
    for (int f = 0; f < NFLD; f++) if (KEY[f]) printf("%s=%s\n", KEY[f], FLD[f].val);
    printf("modes=%s\ntxtest=%s\nbench=%s\ndmradj=%d\ntxlevel=%d\ntxinv=%d\nrxpol=%d\n", c_modes, c_txtest, c_bench, dmradj, txlevel, txinv, rxpol < 0 ? 2 : rxpol);
    return 0;
}
