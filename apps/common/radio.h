/* The radio's receive settings for an app's title bar (owner's A7): "FIL2 2.4k" plus "PBT +250/-100" when shifted.
 * From B-ICAT's statistics block (API 22+, fields added 2026-11-29); empty on an older runtime. Header-only, no libc.
 *   char t[32]; radio_filter(t);
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_RADIO_H
#define APP_RADIO_H
#include "bicat.h"
static char *radio__pi(char *p, int v) { char t[8]; int n = 0; if (v < 0) { *p++ = '-'; v = -v; } do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static char *radio_filter(char *out)
{
    char *p = out; *p = 0;
    const struct bicat_stats *s = bicat_stats();
    if (!s || s->size < (uint32_t)(offsetof(struct bicat_stats, utc_time) + 6) || !s->filter) return out;
    p[0] = 'F'; p[1] = 'I'; p[2] = 'L'; p[3] = (char)('0' + s->filter); p[4] = ' '; p += 5;
    unsigned bw = s->bw_hz;                                   /* 2400 -> "2.4k", 500 -> "500"                   */
    if (bw >= 1000) { p = radio__pi(p, (int)(bw / 1000)); *p++ = '.'; *p++ = (char)('0' + bw / 100 % 10); *p++ = 'k'; }
    else p = radio__pi(p, (int)bw);
    if (s->pbt_in_hz || s->pbt_out_hz) {
        p[0] = ' '; p[1] = 'P'; p[2] = 'B'; p[3] = 'T'; p += 4;
        if (s->pbt_in_hz >= 0) *p++ = '+';
        p = radio__pi(p, s->pbt_in_hz); *p++ = '/'; if (s->pbt_out_hz >= 0) *p++ = '+'; p = radio__pi(p, s->pbt_out_hz);
    }
    *p = 0; return out;
}
#endif
