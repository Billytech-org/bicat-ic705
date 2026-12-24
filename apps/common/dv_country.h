/* dv_country.h - the caller's country as an ISO 3166-1 alpha-2 code ("US", "DE"), from a DMR / P25 radio ID (its MCC
 * prefix) or from a received call sign (its ITU prefix: YSF, M17, NXDN through its registry's call sign), read out of
 * the card file FRNKCC.BIN that tools/mkfrankcc.py writes (its docstring has the layout, the sources and every rule;
 * tools/mkfrankcc.py of_id / of_call are the reference this file is tested against in apps/franken2/test/fkhost.c).
 *
 * Ported 2026-12-24 from the TH-D74 FrankenVerter (own code, same owner): arm/patch/fv_flag.c (the MCC route) and
 * arm/patch/fv_pfx.h (the call sign rules), docs/CALLERID.md sections 4 and 6.3. There the answer is a 16 x 11 flag
 * glyph or two letters; here it is always the two letters.
 *
 * The table stays on the card: one lookup is one or two small reads through the caller's reader (rd), so the app keeps
 * nothing of it in RAM. No libc, no recursion; one division (the ID's MCC). Own code.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef DV_COUNTRY_H
#define DV_COUNTRY_H
#include <stdint.h>

#define DVC_MAGIC    0x43435246u          /* "FRCC", little-endian                                              */
#define DVC_MCC_LO   200u                 /* MCC 200..799: 600 two-byte entries at 16                           */
#define DVC_MCC_OFF  16u
#define DVC_PFX2_OFF 1216u                /* [first][second] call sign characters, 36 x 36 entries              */
#define DVC_PFX3_OFF 3808u                /* rows of 6 bytes: first, second, third lo, third hi, ISO            */
#define DVC_SPLIT    '*'                  /* a "**" entry: the third letter decides                             */

/* reads n bytes at file offset off into b; returns the count read (anything but n = failed) */
typedef int (*dvc_rd)(void *ctx, uint32_t off, uint8_t *b, int n);

/* an entry -> cc[3]; 1 = a country */
static int dvc__put(const uint8_t *e, char *cc)
{
    if (e[0] < 'A' || e[0] > 'Z') return 0;
    cc[0] = (char)e[0]; cc[1] = (char)e[1]; cc[2] = 0;
    return 1;
}

/* DMR / P25 radio ID: subscriber XXXYZZZ (MCC = id / 10000) or repeater XXXYWW (id / 1000); else no country */
static int dvc_id(uint32_t id, char *cc, dvc_rd rd, void *ctx)
{
    uint32_t mcc = id >= 1000000u && id <= 9999999u ? id / 10000u : id >= 100000u && id <= 999999u ? id / 1000u : 0;
    uint8_t e[2];
    cc[0] = 0;
    if (mcc < DVC_MCC_LO || mcc >= DVC_MCC_LO + 600u) return 0;
    if (rd(ctx, DVC_MCC_OFF + 2u * (mcc - DVC_MCC_LO), e, 2) != 2) return 0;
    return dvc__put(e, cc);
}

/* 0-9 -> 0-9, A-Z (either case) -> 10-35, '/' -> 36, anything else -> -1 (the end of the call sign) */
static int dvc__ch(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    return c == '/' ? 36 : -1;
}

/* a received call-sign field s[0..cap) -> cc; 1 = a country. The rules: tools/mkfrankcc.py base_call / of_call. */
static int dvc_call(const char *s, int cap, char *cc, dvc_rd rd, void *ctx)
{
    int8_t v[16];
    int n = 0, i, st[2], ln[2], np = 0, b, bl, x;
    cc[0] = 0;
    for (i = 0; i < cap && i < 16; i++) {                       /* cut at the first character not A-Z 0-9 '/'  */
        int k = dvc__ch(s[i]);
        if (k < 0) break;
        v[n++] = (int8_t)k;
    }
    for (i = 0; i <= n; ) {                                     /* split on '/', drop the suffixes, keep two    */
        int j = i;
        while (j < n && v[j] != 36) j++;
        int l = j - i;
        if (l > 0) {
            const int8_t *p = v + i;
            int drop = (l == 1 && (p[0] == 'P' - 55 || p[0] == 'M' - 55 || p[0] == 'A' - 55)) ||
                       (l == 3 && p[0] == 'Q' - 55 && p[1] == 'R' - 55 && p[2] == 'P' - 55);
            if (l == 2 && p[1] == 'M' - 55 && (p[0] == 'M' - 55 || p[0] == 'A' - 55)) return 0;   /* /MM, /AM: none */
            if (!drop && np < 2) { st[np] = i; ln[np] = l; np++; }
        }
        i = j + 1;
    }
    if (!np) return 0;
    b = st[0]; bl = ln[0];
    if (np == 2 && !(ln[1] == 1 && v[st[1]] < 10) && ln[1] < ln[0]) { b = st[1]; bl = ln[1]; }   /* the shorter part */
    for (x = 0, i = 0; i < bl; i++) x |= v[b + i] >= 10;
    if (!x) return 0;                                           /* no letter: not a call sign                   */
    int r = v[b], c = bl > 1 ? v[b + 1] : 0;                    /* a lone letter: its X0 entry (whole letters)  */
    uint8_t e[6];
    if (r > 35 || c > 35 || rd(ctx, DVC_PFX2_OFF + 2u * (uint32_t)(36 * r + c), e, 2) != 2) return 0;
    if (e[0] != DVC_SPLIT) return dvc__put(e, cc);
    if (bl < 3 || v[b + 2] < 10 || v[b + 2] > 35 || rd(ctx, 5, e, 1) != 1) return 0;   /* header byte 5: rows  */
    for (int k = 0, nr = e[0]; k < nr; k++) {
        if (rd(ctx, DVC_PFX3_OFF + 6u * (uint32_t)k, e, 6) != 6) return 0;
        if (e[0] == r && e[1] == c && e[2] <= v[b + 2] && v[b + 2] <= e[3]) return dvc__put(e + 4, cc);
    }
    return 0;
}
#endif
