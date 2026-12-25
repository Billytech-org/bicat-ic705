/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: binary search over a sorted file through a sparse in-memory index (one key per block), as any
 * textbook external search (D. E. Knuth, TAOCP vol. 3, 6.2.1 and 6.2.4). Own code.
 *
 * A sorted call list on the card, looked up without loading it: MASTER.SCP (the contest "super check partial" list:
 * one call per line, '#' comments) or any file of that form. Header-only, no libc, no malloc.
 *   struct scp s; scp_open(&s, "MASTER.SCP", idx, nidx, buf, nbuf)   0 = ready, < 0 = none / not sorted / too big
 *       reads the file once: the first call of every block (a block doubles until the index holds the file) and checks
 *       that the calls are in byte order (a list out of order is refused: scp_has would miss calls)
 *   scp_has(&s, "N0ABC")          1 = in the list, 0 = not, < 0 = no list; one block read from the card per miss of
 *                                 the one-block cache
 *   s.ncalls, s.reads (block reads since open, for tests and SYSMON)
 * IO: SCP_OPEN(name) / SCP_READ(fd, p, n) / SCP_SEEK(fd, off) / SCP_CLOSE(fd), the B-ICAT calls by default (the file
 * stays open while the app runs; f_seek is B-ICAT API 8). Host tests define them before the include. */
#ifndef APP_SCP_H
#define APP_SCP_H
#ifndef SCP_FN
#define SCP_FN static        /* an app may make these Thumb-2 and out of line (window room) */
#endif
#include <stdint.h>
#ifndef SCP_OPEN
#define SCP_OPEN(name)       icap_open(name, ICAP_O_READ)
#define SCP_READ(fd, p, n)   icap_read(fd, p, n)
#define SCP_SEEK(fd, off)    bicat_f_seek(fd, off)
#define SCP_CLOSE(fd)        icap_close(fd)
#endif
#define SCP_CALL 12                               /* longest call kept + NUL                                      */
#define SCP_BLK0 1024                             /* first block size; doubles while the index is full           */

struct scp_ix { uint32_t off; char call[SCP_CALL]; };
struct scp {
    int fd, ok, sorted; uint32_t size, blk, ncalls, reads;
    struct scp_ix *ix; int nix, maxix;
    char *buf; uint32_t nbuf; int cached; uint32_t clen;   /* cache: the bytes of index entry `cached`             */
};

SCP_FN int scp__cmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (int)(uint8_t)*a - (int)(uint8_t)*b; }

/* a line -> the call (upper case, no spaces, no comment); 0 = nothing on it */
SCP_FN int scp__line(const char *l, int n, char *out)
{
    int a = 0; while (a < n && (l[a] == ' ' || l[a] == '\t' || l[a] == '\r')) a++;
    if (a >= n || l[a] == '#') return 0;
    int k = 0;
    for (; a < n && l[a] != ' ' && l[a] != '\t' && l[a] != '\r' && l[a] != ','; a++) {
        char c = l[a]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (k < SCP_CALL - 1) out[k++] = c; else return 0;             /* too long for a call: not one             */
    }
    out[k] = 0; return k;
}

SCP_FN int scp_open(struct scp *s, const char *name, struct scp_ix *ix, int maxix, char *buf, uint32_t nbuf)
{
    char *p = (char *)s; for (unsigned i = 0; i < sizeof *s; i++) p[i] = 0;
    s->ix = ix; s->maxix = maxix; s->buf = buf; s->nbuf = nbuf; s->cached = -1; s->blk = SCP_BLK0; s->sorted = 1;
    if (maxix < 2 || nbuf < 2 * SCP_BLK0) return -1;
    s->fd = SCP_OPEN(name);
    if (s->fd < 0) return -1;
    /* one pass: lines are cut from a 512-byte window; the index takes the first call starting in each block */
    char last[SCP_CALL] = { 0 }, line[64]; int nl = 0; uint32_t off = 0, lstart = 0; int skip = 0;
    char w[512]; int n;
    while ((n = SCP_READ(s->fd, w, sizeof w)) > 0) {
        for (int i = 0; i < n; i++, off++) {
            char c = w[i];
            if (c != '\n') { if (nl < (int)sizeof line) line[nl++] = c; else skip = 1; continue; }
            char call[SCP_CALL];
            if (!skip && scp__line(line, nl, call)) {
                if (last[0] && scp__cmp(call, last) <= 0) s->sorted = 0;
                for (int k = 0; k < SCP_CALL; k++) last[k] = call[k];
                s->ncalls++;
                if (!s->nix || lstart / s->blk != s->ix[s->nix - 1].off / s->blk) {
                    if (s->nix == s->maxix) {                                   /* index full: blocks twice as long  */
                        if (2 * s->blk + 64 > s->nbuf) { SCP_CLOSE(s->fd); s->fd = -1; return -3; }
                        s->blk *= 2; int j = 0;
                        for (int k = 0; k < s->nix; k++) if (!j || s->ix[k].off / s->blk != s->ix[j - 1].off / s->blk) s->ix[j++] = s->ix[k];
                        s->nix = j;
                    }
                    if (!s->nix || lstart / s->blk != s->ix[s->nix - 1].off / s->blk) {
                        s->ix[s->nix].off = lstart; for (int k = 0; k < SCP_CALL; k++) s->ix[s->nix].call[k] = call[k]; s->nix++;
                    }
                }
            }
            nl = 0; skip = 0; lstart = off + 1;
        }
    }
    if (nl && !skip) {                                                      /* a last line without '\n'             */
        char call[SCP_CALL];
        if (scp__line(line, nl, call)) {
            if (last[0] && scp__cmp(call, last) <= 0) s->sorted = 0;
            s->ncalls++;
            if (!s->nix || (lstart / s->blk != s->ix[s->nix - 1].off / s->blk && s->nix < s->maxix)) {
                s->ix[s->nix].off = lstart; for (int k = 0; k < SCP_CALL; k++) s->ix[s->nix].call[k] = call[k]; s->nix++;
            }
        }
    }
    s->size = off + (nl ? (uint32_t)nl : 0);
    if (!s->ncalls) { SCP_CLOSE(s->fd); s->fd = -1; return -1; }
    if (!s->sorted) { SCP_CLOSE(s->fd); s->fd = -1; return -2; }
    s->ok = 1;
    return 0;
}

SCP_FN int scp_has(struct scp *s, const char *call)
{
    if (!s->ok) return -1;
    int lo = 0, hi = s->nix - 1;
    if (scp__cmp(call, s->ix[0].call) < 0) return 0;
    while (lo < hi) {                                                       /* the last entry whose call <= call   */
        int m = (lo + hi + 1) / 2;
        if (scp__cmp(s->ix[m].call, call) <= 0) lo = m; else hi = m - 1;
    }
    if (s->cached != lo) {
        uint32_t a = s->ix[lo].off, b = lo + 1 < s->nix ? s->ix[lo + 1].off : s->size, len = b - a;
        if (len > s->nbuf) len = s->nbuf;
        s->cached = -1;
        if (SCP_SEEK(s->fd, a) < 0) return -1;
        uint32_t got = 0; int k;
        while (got < len && (k = SCP_READ(s->fd, s->buf + got, len - got)) > 0) got += (uint32_t)k;
        s->clen = got; s->cached = lo; s->reads++;
    }
    for (uint32_t i = 0; i < s->clen; ) {
        uint32_t e = i; while (e < s->clen && s->buf[e] != '\n') e++;
        char c[SCP_CALL];
        if (e - i < 64 && scp__line(s->buf + i, (int)(e - i), c)) {
            int d = scp__cmp(c, call);
            if (!d) return 1;
            if (d > 0) return 0;                                            /* sorted: past it                     */
        }
        i = e + 1;
    }
    return 0;
}
SCP_FN void scp_close(struct scp *s) { if (s->fd >= 0 && s->ok) SCP_CLOSE(s->fd); s->ok = 0; s->fd = -1; }
#endif
