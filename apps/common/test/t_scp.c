/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/scp.h (a sorted call list on the card, looked up through a sparse index). N0 calls only.
 *   cc -O1 -Wall -fsanitize=address,undefined -o t_scp t_scp.c && ./t_scp DIR */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#define SCP_OPEN(name)      open(name, O_RDONLY)
#define SCP_READ(fd, p, n)  ((int)read(fd, p, n))
#define SCP_SEEK(fd, off)   (lseek(fd, off, SEEK_SET) == (off_t)(off) ? 0 : -1)
#define SCP_CLOSE(fd)       close(fd)
#include "../scp.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void call_of(int i, char *o) { sprintf(o, "N0%c%c%c", 'A' + i / 676 % 26, 'A' + i / 26 % 26, 'A' + i % 26); }

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "/tmp";
    char fn[512], c[16]; snprintf(fn, sizeof fn, "%s/t_scp_master.scp", dir);
    FILE *f = fopen(fn, "w");
    fprintf(f, "# test list\r\n# second comment line\r\n");
    int n = 0;
    for (int i = 0; i < 17576; i++) if (i % 3 != 1) { call_of(i, c); fprintf(f, i % 7 ? "%s\r\n" : "%s\n", c); n++; }
    fprintf(f, "N0ZZZZ/P");                                 /* last line without a newline                         */
    fclose(f); n++;
    static struct scp_ix ix[64]; static char buf[16384]; struct scp s;
    int r = scp_open(&s, fn, ix, 64, buf, sizeof buf);
    CHECK(r == 0, "open %d", r);
    CHECK((int)s.ncalls == n, "calls %u of %d", s.ncalls, n);
    CHECK(s.blk > SCP_BLK0, "index doubled (blk %u, %d entries)", s.blk, s.nix);
    int miss = 0, false_hit = 0;
    for (int i = 0; i < 17576; i++) { call_of(i, c); int h = scp_has(&s, c); if (i % 3 != 1 && h != 1) miss++; if (i % 3 == 1 && h != 0) false_hit++; }
    CHECK(!miss && !false_hit, "miss %d false %d", miss, false_hit);
    CHECK(scp_has(&s, "N0ZZZZ/P") == 1, "last line");
    CHECK(scp_has(&s, "A0AAA") == 0 && scp_has(&s, "ZZ9ZZ") == 0, "outside");
    uint32_t r0 = s.reads; scp_has(&s, "N0ABC"); scp_has(&s, "N0ABD"); scp_has(&s, "N0ABF");
    CHECK(s.reads - r0 <= 1, "neighbours share a block read (%u)", s.reads - r0);
    printf("t_scp: %u calls, %d index entries of %u-byte blocks, %u block reads for %d lookups\n", s.ncalls, s.nix, s.blk, s.reads, 17576 + 6);
    scp_close(&s);
    /* out of order: refused */
    f = fopen(fn, "w"); fprintf(f, "N0ABC\nN0ABB\nN0XYZ\n"); fclose(f);
    CHECK(scp_open(&s, fn, ix, 64, buf, sizeof buf) == -2, "unsorted refused");
    /* too big for the cache: refused, not wrong */
    f = fopen(fn, "w"); for (int i = 0; i < 17576; i++) { call_of(i, c); fprintf(f, "%s\n", c); } fclose(f);
    CHECK(scp_open(&s, fn, ix, 4, buf, 2048) == -3, "too big refused");
    CHECK(scp_open(&s, "/nonexistent/MASTER.SCP", ix, 64, buf, sizeof buf) == -1, "no file");
    CHECK(scp_has(&s, "N0ABC") < 0, "no list: < 0");
    unlink(fn);
    printf("t_scp: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
