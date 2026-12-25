/* swl.h - SWLIST.APP's logic without the screen: the SWLIST.BIN records (tools/mkswlist.py from an EiBi schedule),
 * whether an entry is on the air at a given UTC time and date, the shortwave broadcast bands. Header-only,
 * freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: EiBi's README.TXT section C (the schedule's fields: times in UTC, end 2400, days of operation,
 * dated entries); ITU Radio Regulations Article 5 (the HF broadcasting band edges: 2 300-2 495 kHz .. 25 670-26 100
 * kHz); the tropical bands and MW / LW as broadcasters use them.
 *   sw_rec(p, &R)                       one 48-byte record -> R
 *   sw_on(&R, hhmm, wday, mmdd, pmmdd)  1 when on the air: wday 0 = Monday .. 6 = Sunday; mmdd today, pmmdd yesterday
 *                                       (an entry past midnight belongs to the day it started)
 *   sw_band(khz)                        index into SW_BANDS (0 = not in a broadcast band)
 *   SW_BANDS[] / SW_NBAND               name, low, high kHz */
#ifndef SWL_H
#define SWL_H
#include <stdint.h>
#include "../common/kvcfg.h"
#if defined(__arm__)
#define SW_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define SW_FN static __attribute__((unused))
#endif
#define SW_HDR 16
#define SW_RECSZ 48
#define SW_F_IRR 1
#define SW_F_LSB 2
#define SW_F_USB 4
#define SW_F_DATED 8
struct sw_rec { uint32_t f10; uint16_t start, end, from, to; uint8_t days, flags; char itu[4], lang[4], tgt[4], name[25]; };
static const struct { const char *name; uint16_t lo, hi; } SW_BANDS[] = {
    { "-", 0, 0 }, { "LW", 148, 284 }, { "MW", 526, 1706 }, { "120m", 2300, 2495 }, { "90m", 3200, 3400 },
    { "75m", 3900, 4000 }, { "60m", 4750, 5060 }, { "49m", 5900, 6200 }, { "41m", 7200, 7450 }, { "31m", 9400, 9900 },
    { "25m", 11600, 12100 }, { "22m", 13570, 13870 }, { "19m", 15100, 15800 }, { "16m", 17480, 17900 },
    { "15m", 18900, 19020 }, { "13m", 21450, 21850 }, { "11m", 25670, 26100 },
};
#define SW_NBAND 17

/* ---------------------------------------------------------------- SWLIST.CFG (tools/cfgschema.py SWLIST; test_w1rx_drift reads the table; kvcfg.h kv_load) */
static const struct kv_key SWL_CK[] = {
    { "utcoff", 0, -720, 840 },
    { "tune", 1, 0, 1 },
    { "am", 1, 0, 1 },
    { "irr", 1, 0, 1 },
};
#define SWL_NCK ((int)(sizeof SWL_CK / sizeof SWL_CK[0]))

SW_FN void sw__s(char *d, const uint8_t *s, int n) { int i = 0; for (; i < n && s[i]; i++) d[i] = s[i] >= ' ' && s[i] <= '~' ? (char)s[i] : '?'; d[i] = 0; }
SW_FN void sw_rec(const uint8_t *p, struct sw_rec *R)
{
    R->f10 = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    R->start = (uint16_t)(p[4] | p[5] << 8); R->end = (uint16_t)(p[6] | p[7] << 8);
    R->days = p[8]; R->flags = p[9];
    R->from = (uint16_t)(p[10] | p[11] << 8); R->to = (uint16_t)(p[12] | p[13] << 8);
    sw__s(R->itu, p + 14, 3); sw__s(R->lang, p + 17, 3); sw__s(R->tgt, p + 20, 3); sw__s(R->name, p + 23, 24);
}
SW_FN int sw__date(const struct sw_rec *R, int md)           /* a dated entry's MMDD range (may wrap the year end)    */
{
    if (!(R->flags & SW_F_DATED)) return 1;
    return R->from <= R->to ? md >= R->from && md <= R->to : md >= R->from || md <= R->to;
}
SW_FN int sw_on(const struct sw_rec *R, int hhmm, int wday, int mmdd, int pmmdd)
{
    int s = R->start, e = R->end, yd = (wday + 6) % 7;
    if (s == e || (s == 0 && e == 2400)) return (R->days >> wday & 1) && sw__date(R, mmdd);   /* all day          */
    if (s < e) return hhmm >= s && hhmm < e && (R->days >> wday & 1) && sw__date(R, mmdd);
    if (hhmm >= s) return (R->days >> wday & 1) && sw__date(R, mmdd);                         /* before midnight  */
    return hhmm < e && (R->days >> yd & 1) && sw__date(R, pmmdd);                             /* after: yesterday's */
}
SW_FN int sw_band(uint32_t khz)
{
    for (int b = 1; b < SW_NBAND; b++) if (khz >= SW_BANDS[b].lo && khz <= SW_BANDS[b].hi) return b;
    return 0;
}
#endif /* SWL_H */
