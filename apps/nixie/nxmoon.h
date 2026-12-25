/* NIXIE HAM face: the Moon. The low-precision lunar formulae of the Astronomical Almanac (ecliptic longitude and
 * latitude from six and four periodic terms, the horizontal parallax from four; about 0.3 degree, 0.003 degree), the
 * equatorial direction from the mean obliquity, Greenwich mean sidereal time for the sub-lunar point; the phase from
 * the Moon's angular distance to the Sun (nxsun.h); rise and set where the geocentric altitude crosses
 * 0.7275 x parallax - 0.5667 degree (the upper limb on the horizon with refraction). Own code, no tables but the
 * published coefficients. Host test: apps/nixie/test/t_moon.c against the US Naval Observatory.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXMOON_H
#define NXMOON_H
#include "nxsun.h"

struct nx_moon {
    double dec, ra;        /* degrees                                                        */
    double sl_lat, sl_lon; /* sub-lunar point, degrees (lon east, -180..180)                 */
    double par;            /* horizontal parallax, degrees                                   */
};
NX_FN void nx_moon_at(struct nx_moon *m, int32_t day, double sec)
{
    double d = (double)day - 0.5 + sec / 86400.0;             /* days from J2000.0 (2000-01-01 12:00) */
    double T = d / 36525.0;
    double lam = 218.32 + 481267.881 * T
               + 6.29 * nx_sind(135.0 + 477198.87 * T) - 1.27 * nx_sind(259.3 - 413335.36 * T)
               + 0.66 * nx_sind(235.7 + 890534.22 * T) + 0.21 * nx_sind(269.9 + 954397.74 * T)
               - 0.19 * nx_sind(357.5 + 35999.05 * T) - 0.11 * nx_sind(186.5 + 966404.03 * T);
    double bet = 5.13 * nx_sind(93.3 + 483202.02 * T) + 0.28 * nx_sind(228.2 + 960400.89 * T)
               - 0.28 * nx_sind(318.3 + 6003.15 * T) - 0.17 * nx_sind(217.6 - 407332.21 * T);
    m->par = 0.9508 + 0.0518 * nx_cosd(135.0 + 477198.87 * T) + 0.0095 * nx_cosd(259.3 - 413335.36 * T)
           + 0.0078 * nx_cosd(235.7 + 890534.22 * T) + 0.0028 * nx_cosd(269.9 + 954397.74 * T);
    double eps = 23.439291 - 0.0130042 * T;
    double cb = nx_cosd(bet), l = cb * nx_cosd(lam), mm = nx_cosd(eps) * cb * nx_sind(lam) - nx_sind(eps) * nx_sind(bet),
           n = nx_sind(eps) * cb * nx_sind(lam) + nx_cosd(eps) * nx_sind(bet);
    m->ra = nx_fmod(nx_atan2(mm, l) * NX_R2D, 360.0);
    m->dec = nx_asin(n) * NX_R2D;
    double gmst = nx_fmod(280.46061837 + 360.98564736629 * d, 360.0);
    m->sl_lat = m->dec;
    m->sl_lon = nx_fmod(m->ra - gmst + 180.0, 360.0) - 180.0;  /* -GHA */
}
/* altitude (degrees) and azimuth (degrees from north, eastwards) of a body over the sub-point slat, slon */
NX_FN double nx_altaz(double slat, double slon, double lat, double lon, double *az)
{
    double H = lon - slon;                                    /* local hour angle (west positive) */
    double sh = nx_sind(lat) * nx_sind(slat) + nx_cosd(lat) * nx_cosd(slat) * nx_cosd(H);
    if (az) {
        double y = -nx_cosd(slat) * nx_sind(H), x = nx_cosd(lat) * nx_sind(slat) - nx_sind(lat) * nx_cosd(slat) * nx_cosd(H);
        *az = nx_fmod(nx_atan2(y, x) * NX_R2D, 360.0);
    }
    return nx_asin(sh) * NX_R2D;
}
/* the Moon's topocentric altitude (degrees, parallax in altitude) */
NX_FN double nx_moon_alt(const struct nx_moon *m, double lat, double lon, double *az)
{
    double h = nx_altaz(m->sl_lat, m->sl_lon, lat, lon, az);
    return h - m->par * nx_cosd(h);
}
/* the phase: illuminated fraction 0..1, waxing 1 / waning 0, age in days since new (from the elongation) */
struct nx_phase { double illum, elong, age; int waxing; };
NX_FN void nx_moon_phase(const struct nx_moon *m, const struct nx_sun *s, struct nx_phase *p)
{
    double c = nx_sind(s->ss_lat) * nx_sind(m->sl_lat) + nx_cosd(s->ss_lat) * nx_cosd(m->sl_lat) * nx_cosd(m->sl_lon - s->ss_lon);
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    p->elong = nx_acos(c) * NX_R2D;
    p->illum = (1.0 - nx_cosd(p->elong)) / 2.0;              /* (1 + cos phase angle) / 2, the phase angle ~ 180 - elongation */
    p->waxing = nx_fmod(m->sl_lon - s->ss_lon, 360.0) < 180.0;   /* the Moon east of the Sun */
    double e = p->waxing ? p->elong : 360.0 - p->elong;
    p->age = e / 360.0 * 29.530589;
}
/* 0 new, 1 waxing crescent, 2 first quarter, 3 waxing gibbous, 4 full, 5 waning gibbous, 6 last quarter, 7 waning
 * crescent: the quarters and new / full within +-1 day of the exact phase (12.2 degrees of elongation) */
NX_FN int nx_phase_name(const struct nx_phase *p)
{
    double e = p->waxing ? p->elong : 360.0 - p->elong;
    static const double Q[4] = { 0.0, 90.0, 180.0, 270.0 };
    for (int k = 0; k < 4; k++) { double d = nx_fabs(e - Q[k]); if (d > 180) d = 360 - d; if (d < 12.2) return 2 * k; }
    return e < 90 ? 1 : e < 180 ? 3 : e < 270 ? 5 : 7;
}
/* moonrise and moonset on the UTC day (minutes after 00:00 UTC, -1 = none that day): 10-minute steps of the
 * geocentric altitude against 0.7275 x parallax - 0.5667, then bisection to a few seconds */
NX_FN double nx__moon_h(int32_t day, double min, double lat, double lon)
{
    struct nx_moon m; nx_moon_at(&m, day, min * 60.0);
    return nx_altaz(m.sl_lat, m.sl_lon, lat, lon, 0) - (0.7275 * m.par - 0.5667);
}
NX_FN void nx_moon_event(int32_t day, double lat, double lon, double *rise, double *set)
{
    *rise = *set = -1;
    double t0 = 0, h0 = nx__moon_h(day, 0, lat, lon);
    for (int k = 1; k <= 144; k++) {
        double t1 = k * 10.0, h1 = nx__moon_h(day, t1, lat, lon);
        if ((h0 < 0) != (h1 < 0)) {
            double a = t0, b = t1, ha = h0;
            for (int i = 0; i < 10; i++) { double c = (a + b) / 2, hc = nx__moon_h(day, c, lat, lon); if ((hc < 0) == (ha < 0)) { a = c; ha = hc; } else b = c; }
            if (h0 < 0) { if (*rise < 0) *rise = (a + b) / 2; } else if (*set < 0) *set = (a + b) / 2;
        }
        t0 = t1; h0 = h1;
    }
}
#endif
