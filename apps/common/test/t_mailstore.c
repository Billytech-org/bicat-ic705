/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/mailstore.h with the card as a folder of files (LOGS\X -> DIR/LOGS_X), the runtime's rules
 * kept: 4 handles, files open to read, to write from empty, or to append; no delete, no rename, no write in place.
 *   1. first start: MAILA.DAT is made; add inbox / outbox mail; the index fields (Mid, date, from, subject);
 *   2. reopen: the same index, flags and folders from the change records;
 *   3. delete half: the store copies itself into MAILB.DAT and empties MAILA.DAT; reopen picks B;
 *   4. a power loss: the last record cut at every length -> reopen keeps every whole message and copies clean;
 *   5. a copy cut before its seal: the older file stays current;
 *   6. card full: a refused write leaves the index as it was.
 *   gcc -O1 -Wall -o t_mailstore t_mailstore.c && ./t_mailstore DIR          (exit 1 on a failure) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../mailstore.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *DIR_; static FILE *fh[4]; static int full_after = -1, nopen;
static void path(char *o, const char *n) { strcpy(o, DIR_); strcat(o, "/"); o += strlen(o); for (; *n; n++) *o++ = *n == '\\' ? '_' : *n; *o = 0; }
static int h_open(const char *n, int mode)
{
    char p[512]; path(p, n); int fd = 0; while (fd < 4 && fh[fd]) fd++; if (fd == 4) return -2;
    fh[fd] = fopen(p, mode == 0 ? "rb" : mode == 1 ? "wb" : "ab"); if (!fh[fd]) return -3;
    nopen++; return fd;
}
static int h_read(int fd, void *b, uint32_t n) { return (int)fread(b, 1, n, fh[fd]); }
static int h_write(int fd, const void *b, uint32_t n)
{
    if (full_after >= 0) { if ((int)n > full_after) return -13; full_after -= (int)n; }
    return (int)fwrite(b, 1, n, fh[fd]);
}
static int h_close(int fd) { fclose(fh[fd]); fh[fd] = 0; nopen--; return 0; }
static int h_seek(int fd, uint32_t off) { return fseek(fh[fd], (long)off, SEEK_SET) ? -3 : 0; }
static const struct ms_io IO = { h_open, h_read, h_write, h_close, h_seek };
static long fsize(const char *n) { char p[512]; path(p, n); FILE *f = fopen(p, "rb"); if (!f) return -1; fseek(f, 0, SEEK_END); long s = ftell(f); fclose(f); return s; }

static const char *fromof(int i) { return i % 3 ? "N0BBS" : "SMTP:someone@example.com"; }
static int mkmsg(char *o, int i, const char *from, int bodylen)
{
    if (!from) from = fromof(i);
    char body[3000]; for (int k = 0; k < bodylen; k++) body[k] = (char)('a' + (i + k) % 26); body[bodylen] = 0;
    return sprintf(o, "Mid: MID%09d\r\nDate: 2026/12/24 %02d:%02d\r\nType: Private\r\nFrom: %s\r\nTo: N0TEST\r\nSubject: Test message %d\r\nMbo: N0BBS\r\nBody: %d\r\n\r\n%s\r\n",
                   i, i % 24, i % 60, from, i, bodylen, body);
}
static struct ms_store S, S2; static uint8_t scratch[1024];

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: t_mailstore DIR\n"); return 2; }
    DIR_ = argv[1]; char cmd[600]; snprintf(cmd, sizeof cmd, "rm -f %s/LOGS_MAIL*.DAT", DIR_); if (system(cmd)) return 2;
    /* 1 */
    CHECK(ms_open(&S, &IO, scratch, sizeof scratch) == 0 && S.n == 0 && S.cur == 0 && fsize("LOGS\\MAILA.DAT") > 0, "first start");
    char m[4000]; int ids[60];
    for (int i = 0; i < 40; i++) { int n = mkmsg(m, i, 0, 200 + i * 40); ids[i] = ms_add(&S, i < 30 ? 'I' : 'O', i < 30 ? MS_PKT : 0, (uint8_t *)m, (uint32_t)n); }
    CHECK(ids[0] == 1 && ids[39] == 40 && S.n == 40, "40 added, ids 1..40");
    struct ms_ent *e = ms_get(&S, 5);
    CHECK(e && !strcmp(e->mid, "MID000000004") && !strcmp(e->date, "12/24 04:04") && !strcmp(e->from, "N0BBS") && !strcmp(e->subj, "Test message 4"), "index fields: %s|%s|%s|%s", e->mid, e->date, e->from, e->subj);
    CHECK(!strcmp(ms_get(&S, 1)->from, "someone@exa"), "SMTP: dropped, cut to 11: %s", ms_get(&S, 1)->from);
    uint8_t rb[4000]; int n = ms_read(&S, 7, 0, rb, sizeof rb); int want = mkmsg(m, 6, 0, 200 + 6 * 40);
    CHECK(n == want && !memcmp(rb, m, (size_t)n), "message 7 read back (%d of %d)", n, want);
    CHECK(ms_read(&S, 7, 10, rb, 5) == 5 && !memcmp(rb, m + 10, 5), "read from an offset");
    CHECK(ms_has_mid(&S, "MID000000012") && !ms_has_mid(&S, "MID000000099"), "Mid lookup");
    CHECK(ms_count(&S, 'I', 1) == 30 && ms_count(&S, 'O', 0) == 10, "counts");
    CHECK(ms_set(&S, 3, 'I', MS_PKT | MS_READ) == 0 && ms_set(&S, 35, 'S', 0) == 0 && ms_set(&S, 99, 'I', 0) == MS_E_NONE, "flags, folder, unknown id");
    CHECK(nopen == 0, "no handle left open");
    /* 2 */
    CHECK(ms_open(&S2, &IO, scratch, sizeof scratch) == 0 && S2.n == 40 && S2.next_id == 41, "reopen: 40");
    CHECK(ms_get(&S2, 3)->flags == (MS_PKT | MS_READ) && ms_get(&S2, 35)->folder == 'S' && ms_count(&S2, 'I', 1) == 29, "reopen: flags and folders kept");
    CHECK(!memcmp(&S.e, &S2.e, sizeof S.e[0] * 40), "reopen: the same index");
    /* 3 */
    long before = fsize("LOGS\\MAILA.DAT");
    for (int i = 1; i <= 30; i++) ms_set(&S2, i, ms_get(&S2, i)->folder, ms_get(&S2, i)->flags | MS_DEL);
    CHECK(ms_want_compact(&S2), "half dead: copy wanted (dead %u of %u)", S2.dead, S2.size);
    CHECK(ms_compact(&S2, scratch, sizeof scratch) == 0 && S2.cur == 1 && S2.n == 10 && fsize("LOGS\\MAILA.DAT") == 0, "copied into MAILB.DAT, MAILA.DAT empty");
    CHECK(fsize("LOGS\\MAILB.DAT") < before / 2, "B smaller (%ld of %ld)", fsize("LOGS\\MAILB.DAT"), before);
    n = ms_read(&S2, 40, 0, rb, sizeof rb); want = mkmsg(m, 39, 0, 200 + 39 * 40);
    CHECK(n == want && !memcmp(rb, m, (size_t)n), "message 40 intact after the copy");
    CHECK(ms_open(&S, &IO, scratch, sizeof scratch) == 0 && S.cur == 1 && S.n == 10 && S.gen == 2 && ms_get(&S, 35)->folder == 'S', "reopen picks B, gen 2");
    int nid = ms_add(&S, 'I', 0, (uint8_t *)m, (uint32_t)want); CHECK(nid == 41, "ids go on after the copy (%d)", nid);
    /* 4: cut the last record at every length */
    { char p[512]; path(p, "LOGS\\MAILB.DAT"); FILE *f = fopen(p, "rb"); static uint8_t img[200000]; long L = (long)fread(img, 1, sizeof img, f); fclose(f);
      long cut0 = L - 1; while (cut0 > 0 && !(img[cut0] == 1 && img[cut0 + 1] == 'M')) cut0--;   /* the last record */
      int bad = 0;
      for (long cut = cut0; cut < L; cut += 7) {
          f = fopen(p, "wb"); fwrite(img, 1, (size_t)cut, f); fclose(f);
          char q[512]; path(q, "LOGS\\MAILA.DAT"); remove(q);
          if (ms_open(&S, &IO, scratch, sizeof scratch) != 0 || S.n != 10) { bad++; printf("  cut at %ld: n %d torn %d\n", cut, S.n, S.torn); continue; }
          if (cut == cut0 ? S.cur != 1 : (S.cur != 0 || fsize("LOGS\\MAILB.DAT") != 0)) { bad++;   /* on a record boundary: nothing to copy */ printf("  cut at %ld: not copied clean (cur %d)\n", cut, S.cur); }
          if (ms_open(&S2, &IO, scratch, sizeof scratch) != 0 || S2.n != 10 || S2.torn) bad++;
          f = fopen(p, "wb"); fwrite(img, 1, (size_t)L, f); fclose(f); path(q, "LOGS\\MAILA.DAT"); remove(q);
      }
      CHECK(!bad, "power loss inside the last record: %d bad cuts", bad);
      /* cut inside the seal of a copy whose old file is gone: the whole records stay */
      long seal = cut0 - 1; while (seal > 0 && !(img[seal] == 1 && img[seal + 1] == 'S')) seal--;
      f = fopen(p, "wb"); fwrite(img, 1, (size_t)seal + 2, f); fclose(f);
      CHECK(ms_open(&S, &IO, scratch, sizeof scratch) == 0 && S.n == 10 && S.cur == 0, "seal cut, old file gone: 10 kept, copied (n %d)", S.n);
      { char q[512]; path(q, "LOGS\\MAILA.DAT"); remove(q); }
      f = fopen(p, "wb"); fwrite(img, 1, (size_t)L, f); fclose(f); }
    CHECK(ms_open(&S, &IO, scratch, sizeof scratch) == 0 && S.n == 11, "whole file again: 11");
    /* 5: a copy cut before its seal leaves the old file current */
    { char p[512]; path(p, "LOGS\\MAILA.DAT"); FILE *f = fopen(p, "wb"); fputs("BICAT MAIL 1 gen=9\r\n\x01M 1 I 0 3\r\nabc\r\n", f); fclose(f); }
    CHECK(ms_open(&S, &IO, scratch, sizeof scratch) == 0 && S.cur == 1 && S.n == 11, "unsealed higher generation ignored");
    /* 6: card full */
    full_after = 10; int r = ms_add(&S, 'I', 0, (uint8_t *)m, (uint32_t)want); full_after = -1;
    CHECK(r == MS_E_FULL && S.n == 11, "card full: refused, index unchanged (%d)", r);
    full_after = 0; r = ms_set(&S, 41, 'I', MS_READ); full_after = -1;
    CHECK(r == MS_E_FULL && !(ms_get(&S, 41)->flags & MS_READ), "card full: flag change refused");
    /* the index limit */
    { int k = 0; while (S.n < MS_MAX) { int n2 = mkmsg(m, 100 + k++, "N0X", 10); if (ms_add(&S, 'I', 0, (uint8_t *)m, (uint32_t)n2) < 0) break; }
      int n2 = mkmsg(m, 999, "N0X", 10); CHECK(S.n == MS_MAX && ms_add(&S, 'I', 0, (uint8_t *)m, (uint32_t)n2) == MS_E_FULL, "index full at %d", MS_MAX); }
    CHECK(nopen == 0, "no handle left open at the end");
    printf("t_mailstore: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
