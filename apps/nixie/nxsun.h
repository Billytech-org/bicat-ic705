/* NIXIE MAP: the Sun's position for the gray-line map. The NOAA solar calculator equations (after J. Meeus,
 * Astronomical Algorithms): mean longitude and anomaly, equation of centre, apparent longitude, obliquity,
 * declination and the equation of time. Good to well under a minute of time, which is a fraction of a map pixel
 * (0.75 degree = 3 minutes). Elevation classes for the shading: day, civil, nautical, astronomical twilight, night.
 * Host tests: apps/nixie/test/t_sun.c against the US Naval Observatory's tables.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef NXSUN_H
#define NXSUN_H
#include <stdint.h>
#include "nxmath.h"

/* days from 2000-01-01 to y-m-d (proleptic Gregorian, negative before 2000) */
NX_FN int32_t nx_days(int y, int m, int d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 730425;                /* 730425 = days from 0000-03-01 to 2000-01-01 */
}
/* the inverse: y-m-d of a day number */
NX_FN void nx_civil(int32_t z, int *y, int *m, int *d)
{
    z += 730425;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

struct nx_sun {
    double dec;      /* declination, degrees                                    */
    double eot;      /* equation of time, minutes (apparent - mean solar time) */
    double ss_lat;   /* sub-solar point, degrees (= dec)                       */
    double ss_lon;   /* degrees east, -180..180                                 */
};
/* the Sun at day (nx_days) + sec seconds of that day, UTC (UT1 ~ UTC: the 0.9 s difference is far below a pixel) */
NX_FN void nx_sun_at(struct nx_sun *s, int32_t day, double sec)
{
    double jd = 2451544.5 + (double)day + sec / 86400.0;
    double T = (jd - 2451545.0) / 36525.0;
    double L0 = nx_fmod(280.46646 + T * (36000.76983 + T * 0.0003032), 360.0);
    double M = 357.52911 + T * (35999.05029 - 0.0001537 * T);
    double e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T);
    double C = nx_sind(M) * (1.914602 - T * (0.004817 + 0.000014 * T)) + nx_sind(2 * M) * (0.019993 - 0.000101 * T)
             + nx_sind(3 * M) * 0.000289;
    double om = 125.04 - 1934.136 * T;
    double lam = L0 + C - 0.00569 - 0.00478 * nx_sind(om);
    double eps0 = 23.0 + (26.0 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60.0) / 60.0;
    double eps = eps0 + 0.00256 * nx_cosd(om);
    s->dec = nx_asin(nx_sind(eps) * nx_sind(lam)) * NX_R2D;
    double y = nx_tan(eps * NX_D2R / 2.0); y *= y;
    double eq = y * nx_sind(2 * L0) - 2 * e * nx_sind(M) + 4 * e * y * nx_sind(M) * nx_cosd(2 * L0)
              - 0.5 * y * y * nx_sind(4 * L0) - 1.25 * e * e * nx_sind(2 * M);
    s->eot = 4.0 * eq * NX_R2D;
    s->ss_lat = s->dec;
    double lon = -(sec / 240.0 - 180.0 + s->eot / 4.0);     /* -GHA: 15 degrees per hour from noon, plus the EoT */
    lon = nx_fmod(lon + 180.0, 360.0) - 180.0;
    s->ss_lon = lon;
}
/* the Sun's geometric elevation (degrees) seen from lat, lon */
NX_FN double nx_sun_elev(const struct nx_sun *s, double lat, double lon)
{
    double h = nx_sind(lat) * nx_sind(s->dec) + nx_cosd(lat) * nx_cosd(s->dec) * nx_cosd(lon - s->ss_lon);
    return nx_asin(h) * NX_R2D;
}
/* rise and set of the Sun's centre at the given elevation (-0.833: sunrise / sunset with refraction; -6 civil,
 * -12 nautical, -18 astronomical twilight) on the UTC day: minutes after 00:00 UTC of that day, from the solar noon
 * nearest the longitude's local noon (so they can fall outside 0..1440). Two refinements at the event time.
 * Returns 0, 1 when the Sun stays above all day, -1 when it stays below. */
NX_FN int nx_sun_event(int32_t day, double lat, double lon, double elev, double *rise, double *set)
{
    double ev[2];
    for (int pass = 0; pass < 2; pass++) {
        double t = 720.0 - 4.0 * lon;                       /* start at the local mean noon */
        for (int k = 0; k < 4; k++) {
            struct nx_sun s; nx_sun_at(&s, day, t * 60.0);
            double c = (nx_sind(elev) - nx_sind(lat) * nx_sind(s.dec)) / (nx_cosd(lat) * nx_cosd(s.dec));
            if (c < -1.0) return 1;
            if (c > 1.0) return -1;
            double ha = nx_acos(c) * NX_R2D, noon = 720.0 - 4.0 * lon - s.eot;
            t = pass ? noon + 4.0 * ha : noon - 4.0 * ha;
        }
        ev[pass] = t;
    }
    *rise = ev[0]; *set = ev[1];
    return 0;
}

/* shading classes: 0 day, 1 civil twilight, 2 nautical, 3 astronomical, 4 night */
#define NX_SH_N 5
__attribute__((unused)) static const double NX_SH_DEG[4] = { -0.833, -6.0, -12.0, -18.0 };
NX_FN inline int nx_sh_class(double elev_deg)
{
    int c = 0;
    while (c < 4 && elev_deg < NX_SH_DEG[c]) c++;
    return c;
}
#endif
