/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/lzhuf.h:
 *   1. round trip of many inputs (empty, one byte, runs that copy over themselves, text, random bytes, 60 KB of text so
 *      the adaptive tree is rescaled several times);
 *   2. the stream is the LZHUF / -lh1- format: every encoded input is wrapped in an LZH level-0 archive (method -lh1-,
 *      CRC-16 of the original) and handed to an independent -lh1- decoder used as a black box (lhasa, ISC licence; only
 *      its binary runs, nobody reads its code). Set LHASA=/path/to/lhasa; without it this part is SKIPPED (exit 0, said);
 *   3. a reference to text before the start reads spaces; a cut stream is refused;
 *   4. the B2F container: CRC + length + stream, a flipped byte shows as a CRC mismatch, too-big refused.
 *   gcc -O2 -Wall -o t_lzhuf t_lzhuf.c && LHASA=... ./t_lzhuf          (exit 1 on a failure) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lzhuf.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static struct lzh T;
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }

static uint16_t crc_arc(const uint8_t *p, uint32_t n)          /* CRC-16/ARC: the LZH archive's checksum */
{ uint16_t c = 0; for (uint32_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xa001 : c >> 1; } return c; }

static const char *lhasa; static int lh_runs, lh_ok;
static void blackbox(const uint8_t *in, uint32_t n, const uint8_t *bits, int32_t nb, int idx)
{
    if (!lhasa) return;
    char dir[256], arc[300], cmd[900], out[300];
    snprintf(dir, sizeof dir, "%s/lh%d", getenv("TMPD") ? getenv("TMPD") : "/tmp", idx);
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", dir, dir); if (system(cmd)) return;
    snprintf(arc, sizeof arc, "%s/t.lzh", dir);
    FILE *f = fopen(arc, "wb"); if (!f) return;
    const char *name = "T.TXT"; int fl = 5; uint8_t h[64]; int k = 0;
    h[k++] = (uint8_t)(22 + fl); h[k++] = 0; memcpy(h + k, "-lh1-", 5); k += 5;
    for (int i = 0; i < 4; i++) h[k++] = (uint8_t)((uint32_t)nb >> 8 * i);
    for (int i = 0; i < 4; i++) h[k++] = (uint8_t)(n >> 8 * i);
    h[k++] = 0; h[k++] = 0; h[k++] = 0x21; h[k++] = 0x5d;           /* DOS time / date 2026-12-01 00:00          */
    h[k++] = 0x20; h[k++] = 0; h[k++] = (uint8_t)fl; memcpy(h + k, name, (size_t)fl); k += fl;
    uint16_t c = crc_arc(in, n); h[k++] = (uint8_t)c; h[k++] = (uint8_t)(c >> 8);
    uint8_t s = 0; for (int i = 2; i < k; i++) s = (uint8_t)(s + h[i]); h[1] = s;
    fwrite(h, 1, (size_t)k, f); fwrite(bits, 1, (size_t)nb, f); fputc(0, f); fclose(f);
    snprintf(cmd, sizeof cmd, "cd %s && %s xfq t.lzh >/dev/null 2>&1", dir, lhasa);
    int r = system(cmd); lh_runs++;
    snprintf(out, sizeof out, "%s/t.txt", dir);            /* lhasa lower-cases level-0 names */
    f = fopen(out, "rb"); uint8_t *got = malloc(n + 1); size_t gn = f ? fread(got, 1, n + 1, f) : 0; if (f) fclose(f);
    int same = r == 0 && gn == n && !memcmp(got, in, n); free(got);
    lh_ok += same;
    CHECK(same, "input %d (%u bytes): the -lh1- black-box decoder disagrees (exit %d, %zu bytes back)", idx, n, r, gn);
}

static void round_trip(const uint8_t *in, uint32_t n, int idx)
{
    uint32_t cap = n + n / 8 + 64; uint8_t *bits = malloc(cap), *back = malloc(n + 1);
    int32_t nb = lzh_encode(&T, in, n, bits, cap);
    CHECK(nb >= 0, "input %d: encode failed", idx);
    if (nb >= 0) {
        CHECK(lzh_decode(&T, bits, (uint32_t)nb, back, n) == 0 && !memcmp(back, in, n), "input %d (%u bytes): round trip", idx, n);
        if (n > 4 && nb > 1) CHECK(lzh_decode(&T, bits, (uint32_t)nb / 2, back, n) != 0, "input %d: half a stream accepted", idx);
        printf("  input %2d: %6u -> %6d bytes\n", idx, n, nb);
        blackbox(in, n, bits, nb, idx);
    }
    free(bits); free(back);
}

static uint32_t text(uint8_t *o, uint32_t n)                     /* English-like text from a small word list */
{
    static const char *W[] = { "the", "radio", "message", "winlink", "packet", "station", "and", "of", "to", "73", "de",
                               "N0TEST", "frequency", "antenna", "weather", "report", "is", "on", "band", "mailbox" };
    uint32_t k = 0;
    while (k < n) {
        const char *w = W[rnd() % 20]; while (*w && k < n) o[k++] = (uint8_t)*w++;
        if (k < n) o[k++] = rnd() % 11 == 0 ? '\r' : ' ';
        if (k < n && o[k - 1] == '\r') o[k++] = '\n';
    }
    return n;
}

int main(void)
{
    lhasa = getenv("LHASA");
    static uint8_t buf[70000];
    int idx = 0;
    round_trip(buf, 0, idx++);
    buf[0] = 'A'; round_trip(buf, 1, idx++);
    memset(buf, 'x', 500); round_trip(buf, 500, idx++);                  /* a run: copies over themselves            */
    { for (int i = 0; i < 300; i++) buf[i] = (uint8_t)"abc"[i % 3]; } round_trip(buf, 300, idx++);
    round_trip((const uint8_t *)"Hello, Hello, Hello! The quick brown fox.\r\n", 43, idx++);
    text(buf, 2000); round_trip(buf, 2000, idx++);
    { for (int i = 0; i < 3000; i++) buf[i] = (uint8_t)rnd(); } round_trip(buf, 3000, idx++);   /* incompressible   */
    text(buf, 60000); round_trip(buf, 60000, idx++);                    /* > 32,454 symbols: rescaled                 */
    { for (int i = 0; i < 70000; i++) buf[i] = (uint8_t)(rnd() % 4 == 0 ? rnd() : 'A' + i % 7); } round_trip(buf, 70000, idx++);
    { for (int i = 0; i < 256; i++) buf[i] = (uint8_t)i; } round_trip(buf, 256, idx++);   /* every literal              */

    /* a stream made by hand: literal 'Z', then a 5-byte reference 3 back: 2 spaces from before the start, then Z, then the 2 spaces again */
    { uint8_t s[16]; struct lzh_bits b = { s, 0, sizeof s, 0, 0, 0, 0, 0, 0, 0 }; lzh_reset(&T);
      lzh__put_sym(&T, &b, 'Z'); lzh__put_sym(&T, &b, 5 + 253); lzh__put(&b, lzh__dcode(0), lzh__dlen(0)); lzh__put(&b, 2, 6);
      if (b.nacc) lzh__put(&b, 0, 8 - b.nacc);
      uint8_t o[6];
      CHECK(lzh_decode(&T, s, b.n, o, 6) == 0 && !memcmp(o, "Z  Z  ", 6), "reference before the start reads spaces: '%.6s'", o); }
    /* the code table: canonical, prefix-free, Kraft sum exactly 1 */
    { double kr = 0; for (int u = 0; u < 64; u++) kr += 1.0 / (1 << lzh__dlen(u));
      CHECK(kr == 1.0, "distance code Kraft sum %f", kr);
      for (int a = 0; a < 64; a++) for (int c = 0; c < 64; c++) if (a != c) {
          int la = lzh__dlen(a), lc = lzh__dlen(c);
          if (la <= lc) CHECK((lzh__dcode(c) >> (lc - la)) != lzh__dcode(a), "code %d is a prefix of %d", a, c); }
      CHECK(lzh__dcode(0) == 0 && lzh__dcode(1) == 2 && lzh__dcode(4) == 10 && lzh__dcode(63) == 255, "first codes"); }

    /* B2F container */
    { uint8_t in[3000], pk[4000], out[3000]; text(in, sizeof in);
      int32_t n = lzh_pack_b2(&T, in, sizeof in, pk, sizeof pk); uint32_t L = 0; int ok = 0;
      CHECK(n > 6 && lzh_b2_len(pk, (uint32_t)n) == sizeof in, "container length field");
      CHECK(lzh_unpack_b2(&T, pk, (uint32_t)n, out, sizeof out, &L, &ok) == 0 && ok && L == sizeof in && !memcmp(in, out, L), "container round trip");
      CHECK(lzh_unpack_b2(&T, pk, (uint32_t)n, out, 100, &L, &ok) == -2, "too big refused");
      pk[n - 3] ^= 0x10; int r = lzh_unpack_b2(&T, pk, (uint32_t)n, out, sizeof out, &L, &ok);
      CHECK(!ok, "a flipped byte must fail the CRC (decode %d)", r);
      CHECK(lzh_unpack_b2(&T, pk, 4, out, sizeof out, &L, &ok) == -1, "short container refused");
      CHECK(lzh_crc16((const uint8_t *)"123456789", 9) == 0x31c3, "CRC-16/XMODEM check value 0x31c3: %04x", lzh_crc16((const uint8_t *)"123456789", 9)); }

    if (!lhasa) printf("t_lzhuf: black-box -lh1- check SKIPPED (set LHASA=)\n");
    else printf("t_lzhuf: black-box -lh1- decoder agreed on %d of %d inputs\n", lh_ok, lh_runs);
    printf("t_lzhuf: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
