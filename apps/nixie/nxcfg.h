/* NIXIE MAP: the utcoff= value of NIXIE.CFG: the hours the radio's clock is ahead of UTC, "-5", "5.5", "5.75",
 * "-3.25" (quarter hours: .0 .25 .5 .75), -12 to +14 (the time zones in use). Read by nixie.c and, on the PC, by
 * tests/cfgschema/host/nixie_utcoff.c (the settings schema's pattern is checked against it).
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXCFG_H
#define NXCFG_H
/* 1 and the minutes for a valid value, else 0 (the map then takes the radio's clock as UTC) */
static __attribute__((unused)) int nx_utcoff(const char *p, int *min)
{
    int neg = 0, h = 0, n = 0, f = 0;
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9' && n < 2) { h = h * 10 + (*p++ - '0'); n++; }
    if (!n) return 0;
    if (*p == '.') {
        p++;
        if (p[0] == '5' && !p[1]) f = 30;
        else if (p[0] == '2' && p[1] == '5' && !p[2]) f = 15;
        else if (p[0] == '7' && p[1] == '5' && !p[2]) f = 45;
        else if (p[0] == '0' && !p[1]) f = 0;
        else return 0;
    } else if (*p) return 0;
    if (h * 60 + f > (neg ? 12 * 60 : 14 * 60)) return 0;
    *min = neg ? -(h * 60 + f) : h * 60 + f;
    return 1;
}
#endif
