/* t_jt65msg - host test of jt65_msg.h / rs63.h against the black-box vectors (vectors.txt, derive.py) and of the
 * RS decoder (errors, erasures, errors + erasures, beyond capacity).
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/jt65_msg.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static int nums(char *s, int *v, int max) { int n = 0; char *t = strtok(s, " "); while (t && n < max) { v[n++] = atoi(t); t = strtok(0, " "); } return n; }

int main(void)
{
    FILE *f = fopen("vectors.txt", "r"); if (!f) { printf("no vectors.txt\n"); return 2; }
    char line[2048]; int nv = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        line[strcspn(line, "\r\n")] = 0;
        char *fld[4]; int k = 0; char *p = line;
        for (k = 0; k < 4; k++) { fld[k] = p; p = strchr(p, '|'); if (!p) { k++; break; } *p++ = 0; }
        if (k < 4) continue;
        int pk[12], ch[63], t9[85];
        uint8_t d[9]; int std;
        CHECK(jt4_pack_any(fld[0], d, &std) == 0, "pack %s", fld[0]);
        uint8_t s[12]; jt65_d2s(d, s);
        CHECK(nums(fld[1], pk, 12) == 12, "vec"); for (int i = 0; i < 12; i++) CHECK(s[i] == pk[i], "%s packed %d: %d != %d", fld[0], i, s[i], pk[i]);
        uint8_t dd[9]; jt65_s2d(s, dd); CHECK(!memcmp(dd, d, 9), "s2d %s", fld[0]);
        uint8_t v[63]; jt65_data(d, v);
        CHECK(nums(fld[2], ch, 63) == 63, "vec"); for (int i = 0; i < 63; i++) CHECK(v[i] == ch[i], "%s JT65 sym %d: %d != %d", fld[0], i, v[i], ch[i]);
        uint8_t t[85]; jt9_tones(d, t);
        CHECK(nums(fld[3], t9, 85) == 85, "vec"); for (int i = 0; i < 85; i++) CHECK(t[i] == t9[i], "%s JT9 tone %d: %d != %d", fld[0], i, t[i], t9[i]);
        uint8_t t65[126]; jt65_tones(d, 0, t65); int ns = 0; for (int i = 0; i < 126; i++) ns += t65[i] == 0;
        CHECK(ns == 63, "JT65 sync count %d", ns);
        char txt[32]; CHECK(jt4_unpack(d, txt) == 0, "unpack %s", fld[0]);
        nv++;
    }
    fclose(f);
    printf("vectors: %d messages\n", nv);
    CHECK(nv >= 10, "too few vectors");

    /* RS decoder */
    uint32_t seed = 12345; int okc = 0, total = 0, fals = 0;
    for (int trial = 0; trial < 3000; trial++) {
        uint8_t m[12], c[63], r[63], S[51], out[63], er[51];
        for (int i = 0; i < 12; i++) m[i] = (uint8_t)(rs63__rnd(&seed) & 63u);
        rs63_encode(m, c);
        CHECK(!rs63_syn(c, S), "codeword syndromes");
        int ne = (int)(rs63__rnd(&seed) % 52u), nerr = (51 - ne) / 2;   /* within capacity              */
        int over = trial % 10 == 9; if (over) nerr += 1 + (int)(rs63__rnd(&seed) % 4u);
        if (ne + nerr > 63) nerr = 63 - ne;
        memcpy(r, c, 63);
        uint8_t used[63] = { 0 };
        for (int i = 0; i < ne; i++) { int p; do p = (int)(rs63__rnd(&seed) % 63u); while (used[p]); used[p] = 1; er[i] = (uint8_t)p; if (rs63__rnd(&seed) & 1) r[p] = (uint8_t)(rs63__rnd(&seed) & 63u); }
        for (int i = 0; i < nerr; i++) { int p; do p = (int)(rs63__rnd(&seed) % 63u); while (used[p]); used[p] = 1; r[p] ^= (uint8_t)(1 + rs63__rnd(&seed) % 63u); }
        rs63_syn(r, S);
        int x = rs63_decode_ee(r, S, er, ne, out);
        if (!over) { total++; if (x >= 0 && !memcmp(out, c, 63)) okc++; else printf("FAIL rs ne=%d nerr=%d -> %d\n", ne, nerr, x); }
        else if (x >= 0 && memcmp(out, c, 63)) fals++;
    }
    CHECK(okc == total, "RS within capacity %d / %d", okc, total);
    printf("RS: %d / %d within capacity, %d wrong codewords beyond capacity (allowed)\n", okc, total, fals);
    printf(fails ? "t_jt65msg: %d FAILED\n" : "t_jt65msg: all passed\n", fails);
    return fails != 0;
}
