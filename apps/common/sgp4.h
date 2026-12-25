/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: F. R. Hoots and R. L. Roehrich, "Spacetrack Report No. 3: Models for Propagation of NORAD Element
 * Sets" (1980; SGP4 and the deep-space SDP4 terms); D. A. Vallado, P. Crawford, R. Hujsak, T. S. Kelso, "Revisiting
 * Spacetrack Report #3", AIAA 2006-6753 (the corrected and consolidated model: WGS-72 constants, the Lyddane choice,
 * the integrator restart, the perigee and decay checks, the AFSPC Greenwich time), and its published verification set
 * (SGP4-VER.TLE with the reference states; apps/sat/test/t_sgp4.c checks every state). Two-line element format: NORAD /
 * Space-Track TLE documentation (fixed columns, modulo-10 checksum). Greenwich mean sidereal time: IAU 1982 (Aoki et al.
 * 1982) as in Vallado, "Fundamentals of Astrodynamics and Applications", 4th ed. (2013), eq. 3-47. Geodetic station
 * and topocentric look angles (SEZ frame) and first-order Doppler: Vallado 2013 sections 3.2 and 4.4, WGS-84 ellipsoid.
 *
 * Satellite positions from two-line elements, double precision, no libc (apps/common/dmath.h). Header-only.
 *   struct sgp4_tle T; sgp4_tle_parse(line1, line2, &T, 1)          0, or SGP4_E_* (checksum, columns)
 *   struct sgp4 S; sgp4_init(&S, &T, 'a')                            0, or the propagator's error at the epoch
 *   sgp4_run(&S, minutes_since_epoch, r, v)                           TEME km and km/s; 0 or SGP4_E_* (decayed ...)
 *   sgp4_station_set(&st, lat, lon, alt_km); sgp4_look_at(&S, jd_utc, &st, &look)   azimuth, elevation, range, rate
 * Opsmode 'a' is the AFSPC way (Greenwich time at the epoch by the 1970 polynomial, angles kept in 0..2 pi in the
 * Lyddane branch), the way the published verification states were made; 'i' the "improved" variant. The look angles are
 * geometric (no refraction), the station on the WGS-84 ellipsoid, the TEME frame turned by GMST only (no polar motion,
 * no equation of the equinoxes: metres at the station, far below what a pass list or Doppler needs). */
#ifndef APP_SGP4_H
#define APP_SGP4_H
#include <stdint.h>
#include "dmath.h"

#define SGP4_E_EPOCH   1   /* mean eccentricity out of range (>= 1 or < -0.001)                                        */
#define SGP4_E_MOTION  2   /* mean motion less than 0                                                                   */
#define SGP4_E_PERT    3   /* perturbed eccentricity out of range                                                       */
#define SGP4_E_SEMI    4   /* semi-latus rectum < 0                                                                     */
#define SGP4_E_DECAY   6   /* the orbit is below the Earth's surface: decayed                                          */
#define SGP4_E_CSUM   10   /* tle_parse: a line's checksum is wrong                                                     */
#define SGP4_E_FORMAT 11   /* tle_parse: not a "1 ..." / "2 ..." pair of the same satellite, or a field is not a number */

/* WGS-72 (the constants the element sets are fitted with) */
#define SGP4_MU      398600.8
#define SGP4_RE      6378.135                       /* km                                                              */
#define SGP4_J2      0.001082616
#define SGP4_J3     -0.00000253881
#define SGP4_J4     -0.00000165597
#define SGP4_J3OJ2  (SGP4_J3 / SGP4_J2)
#define SGP4_XPDOTP (1440.0 / DM_TWOPI)             /* rev / day -> rad / min                                          */
#define SGP4_DEG    (DM_PI / 180.0)

struct sgp4_tle {
    uint32_t norad;              /* catalogue number (Alpha-5 letters decoded: A0001 = 100001)                        */
    int      epyr;               /* full year                                                                          */
    double   epday;              /* day of the year with fraction (1.0 = 1 January 0h UTC)                             */
    double   jdepoch;            /* Julian date of the epoch (UTC)                                                     */
    double   ndot, nddot, bstar; /* rev/day^2 / 2, rev/day^3 / 6, 1/earth radii (as in the TLE)                         */
    double   incl, node, ecc, argp, mo, no;   /* deg, deg, -, deg, deg, rev/day                                          */
    uint32_t revnum;
};

struct sgp4 {
    char   method, opsmode, isimp, irez;
    int    error;
    double jdepoch, bstar, ecco, argpo, inclo, mo, no, nodeo;       /* no: un-Kozai'd mean motion, rad/min            */
    /* near-earth */
    double aycof, con41, cc1, cc4, cc5, d2, d3, d4, delmo, eta, argpdot, omgcof, sinmao, t2cof, t3cof, t4cof, t5cof,
           x1mth2, x7thm1, mdot, nodedot, xlcof, xmcof, nodecf;
    /* deep space */
    double gsto, e3, ee2, peo, pgho, pho, pinco, plo, se2, se3, sgh2, sgh3, sgh4, sh2, sh3, si2, si3, sl2, sl3, sl4,
           xgh2, xgh3, xgh4, xh2, xh3, xi2, xi3, xl2, xl3, xl4, zmol, zmos;
    double d2201, d2211, d3210, d3222, d4410, d4422, d5220, d5232, d5421, d5433, dedt, del1, del2, del3, didt, dmdt,
           dnodt, domdt, xfact, xlamo, xli, xni, atime;
};

/* ---------------------------------------------------------------- time */
/* Julian date of a calendar date and time (UTC), Vallado 2013 algorithm 14 (valid 1900-2100) */
static inline double sgp4_jday(int y, int mon, int d, int h, int mi, double s)
{
    return 367.0 * y - dm_floor(7.0 * (y + dm_floor((mon + 9) / 12.0)) * 0.25) + dm_floor(275.0 * mon / 9.0) + d + 1721013.5 +
           ((s / 60.0 + mi) / 60.0 + h) / 24.0;
}
/* Greenwich mean sidereal time, radians 0..2 pi (IAU 1982) */
static inline double sgp4_gmst(double jdut1)
{
    double t = (jdut1 - 2451545.0) / 36525.0;
    double s = -6.2e-6 * t * t * t + 0.093104 * t * t + (876600.0 * 3600.0 + 8640184.812866) * t + 67310.54841;   /* s */
    s = dm_fmod(s * SGP4_DEG / 240.0, DM_TWOPI);
    return s < 0 ? s + DM_TWOPI : s;
}

/* ---------------------------------------------------------------- two-line elements */
static int sgp4__digit(char c) { return c >= '0' && c <= '9'; }
static int sgp4__csum(const char *l)                 /* digits count their value, '-' counts 1, the rest 0; col 69       */
{
    int s = 0;
    for (int i = 0; i < 68; i++) { if (!l[i]) return -1; if (sgp4__digit(l[i])) s += l[i] - '0'; else if (l[i] == '-') s++; }
    return sgp4__digit(l[68]) && (s % 10) == l[68] - '0' ? 0 : -1;
}
/* columns a..b (1-based, inclusive) as a decimal number: spaces skipped, optional sign, optional '.'; *ok = 0 when
 * the field holds anything else or no digit */
static double sgp4__num(const char *l, int a, int b, int implied_point, int *ok)
{
    double v = 0, sc = 1; int neg = 0, dot = implied_point, nd = 0, i = a - 1;
    while (i < b && l[i] == ' ') i++;
    if (i < b && (l[i] == '-' || l[i] == '+')) { neg = l[i] == '-'; i++; }
    for (; i < b && l[i] && l[i] != ' '; i++) {
        if (l[i] == '.' && !dot) { dot = 1; continue; }
        if (!sgp4__digit(l[i])) { *ok = 0; return 0; }
        if (dot) { sc *= 0.1; v += (l[i] - '0') * sc; } else v = v * 10 + (l[i] - '0');
        nd++;
    }
    while (i < b && l[i] == ' ') i++;
    if (i < b && l[i]) { *ok = 0; return 0; }                /* something after the number inside the field              */
    if (!nd && !implied_point) { *ok = 0; return 0; }
    return neg ? -v : v;
}
/* the "decimal point assumed, exponent" fields: " 12345-3" = 0.12345e-3; blanks = 0 */
static double sgp4__exp(const char *l, int a, int *ok)
{
    int i = a - 1, neg = 0;
    if (l[i] == '-') neg = 1; else if (l[i] != ' ' && l[i] != '+' && !sgp4__digit(l[i])) { *ok = 0; return 0; }
    int st = sgp4__digit(l[i]) ? i : i + 1;                 /* a field written without its sign column                  */
    double m = 0, sc = 1; int k = st;
    for (; k < st + 5; k++) { char c = l[k] == ' ' ? '0' : l[k]; if (!sgp4__digit(c)) { *ok = 0; return 0; } sc *= 0.1; m += (c - '0') * sc; }
    char es = l[k], ed = l[k + 1];
    if (es == ' ' && (ed == ' ' || ed == '0')) return neg ? -m : m;
    if ((es != '-' && es != '+' && es != ' ') || !sgp4__digit(ed)) { *ok = 0; return 0; }
    int e = ed - '0'; double p = 1; while (e--) p *= 10;
    m = es == '-' ? m / p : m * p;
    return neg ? -m : m;
}
static uint32_t sgp4__satnum(const char *l, int *ok)        /* columns 3-7; Alpha-5: a letter for the hundred-thousands  */
{
    char c = l[2]; uint32_t hi = 0;
    if (c >= 'A' && c <= 'Z' && c != 'I' && c != 'O') hi = (uint32_t)(c - 'A' + 10 - (c > 'I') - (c > 'O'));
    else if (c != ' ' && !sgp4__digit(c)) { *ok = 0; return 0; }
    else hi = c == ' ' ? 0 : (uint32_t)(c - '0');
    uint32_t v = 0;
    for (int i = 3; i < 7; i++) { char d = l[i] == ' ' ? '0' : l[i]; if (!sgp4__digit(d)) { *ok = 0; return 0; } v = v * 10 + (uint32_t)(d - '0'); }
    return hi * 10000u + v;
}
/* line 1 and line 2 (each at least 69 characters; anything after column 69 is ignored). check: test the checksums. */
static int sgp4_tle_parse(const char *l1, const char *l2, struct sgp4_tle *t, int check)
{
    for (int i = 0; i < 69; i++) if (!l1[i] || !l2[i]) return SGP4_E_FORMAT;
    if (l1[0] != '1' || l2[0] != '2' || l1[1] != ' ' || l2[1] != ' ') return SGP4_E_FORMAT;
    if (check && (sgp4__csum(l1) || sgp4__csum(l2))) return SGP4_E_CSUM;
    int ok = 1;
    t->norad = sgp4__satnum(l1, &ok);
    if (sgp4__satnum(l2, &ok) != t->norad) return SGP4_E_FORMAT;
    int yy = (int)sgp4__num(l1, 19, 20, 0, &ok);
    t->epday = sgp4__num(l1, 21, 32, 0, &ok);
    t->ndot = sgp4__num(l1, 34, 43, 0, &ok);
    t->nddot = sgp4__exp(l1, 45, &ok);
    t->bstar = sgp4__exp(l1, 54, &ok);
    t->incl = sgp4__num(l2, 9, 16, 0, &ok);
    t->node = sgp4__num(l2, 18, 25, 0, &ok);
    t->ecc = sgp4__num(l2, 27, 33, 1, &ok);
    t->argp = sgp4__num(l2, 35, 42, 0, &ok);
    t->mo = sgp4__num(l2, 44, 51, 0, &ok);
    t->no = sgp4__num(l2, 53, 63, 0, &ok);
    { int ok2 = 1; double r = sgp4__num(l2, 64, 68, 0, &ok2); t->revnum = ok2 && r >= 0 ? (uint32_t)r : 0; }
    if (!ok || t->epday < 1.0 || t->epday >= 367.0 || t->no <= 0) return SGP4_E_FORMAT;
    t->epyr = yy < 57 ? 2000 + yy : 1900 + yy;
    t->jdepoch = sgp4_jday(t->epyr, 1, 0, 0, 0, 0) + t->epday;
    return 0;
}

/* ---------------------------------------------------------------- deep space: lunar-solar periodics */
static void sgp4__dpper(const struct sgp4 *s, double t, int init, double *ep, double *inclp, double *nodep, double *argpp, double *mp)
{
    const double zns = 1.19459e-5, zes = 0.01675, znl = 1.5835218e-4, zel = 0.05490;
    double zm = init ? s->zmos : s->zmos + zns * t, sz, cz;
    double zf = zm + 2.0 * zes * dm_sin(zm); dm_sincos(zf, &sz, &cz);
    double f2 = 0.5 * sz * sz - 0.25, f3 = -0.5 * sz * cz;
    double ses = s->se2 * f2 + s->se3 * f3, sis = s->si2 * f2 + s->si3 * f3, sls = s->sl2 * f2 + s->sl3 * f3 + s->sl4 * sz,
           sghs = s->sgh2 * f2 + s->sgh3 * f3 + s->sgh4 * sz, shs = s->sh2 * f2 + s->sh3 * f3;
    zm = init ? s->zmol : s->zmol + znl * t;
    zf = zm + 2.0 * zel * dm_sin(zm); dm_sincos(zf, &sz, &cz);
    f2 = 0.5 * sz * sz - 0.25; f3 = -0.5 * sz * cz;
    double sel = s->ee2 * f2 + s->e3 * f3, sil = s->xi2 * f2 + s->xi3 * f3, sll = s->xl2 * f2 + s->xl3 * f3 + s->xl4 * sz,
           sghl = s->xgh2 * f2 + s->xgh3 * f3 + s->xgh4 * sz, shll = s->xh2 * f2 + s->xh3 * f3;
    double pe = ses + sel, pinc = sis + sil, pl = sls + sll, pgh = sghs + sghl, ph = shs + shll;
    if (init) return;                                          /* at the epoch nothing is applied                    */
    pe -= s->peo; pinc -= s->pinco; pl -= s->plo; pgh -= s->pgho; ph -= s->pho;
    *inclp += pinc; *ep += pe;
    double sinip, cosip; dm_sincos(*inclp, &sinip, &cosip);
    if (*inclp >= 0.2) {                                       /* apply the periodics directly                         */
        ph /= sinip; pgh -= cosip * ph;
        *argpp += pgh; *nodep += ph; *mp += pl;
    } else {                                                   /* Lyddane modification                                 */
        double sinop, cosop; dm_sincos(*nodep, &sinop, &cosop);
        double alfdp = sinip * sinop, betdp = sinip * cosop;
        alfdp += ph * cosop + pinc * cosip * sinop;
        betdp += -ph * sinop + pinc * cosip * cosop;
        *nodep = dm_fmod(*nodep, DM_TWOPI);
        if (*nodep < 0 && s->opsmode == 'a') *nodep += DM_TWOPI;
        double xls = *mp + *argpp + cosip * *nodep;
        xls += pl + pgh - pinc * *nodep * sinip;
        double xnoh = *nodep;
        *nodep = dm_atan2(alfdp, betdp);
        if (*nodep < 0 && s->opsmode == 'a') *nodep += DM_TWOPI;
        if (dm_fabs(xnoh - *nodep) > DM_PI) *nodep += *nodep < xnoh ? DM_TWOPI : -DM_TWOPI;
        *mp += pl;
        *argpp = xls - *mp - cosip * *nodep;
    }
}

/* the intermediate quantities dscom hands to dsinit */
struct sgp4__dc {
    double snodm, cnodm, sinim, cosim, sinomm, cosomm, day, emsq, gam, rtemsq;
    double s1, s2, s3, s4, s5, s6, s7, ss1, ss2, ss3, ss4, ss5, ss6, ss7;
    double sz1, sz2, sz3, sz11, sz12, sz13, sz21, sz22, sz23, sz31, sz32, sz33;
    double z1, z2, z3, z11, z12, z13, z21, z22, z23, z31, z32, z33;
};
/* deep space common: the lunar and solar terms at the epoch (into s->se2 ... s->zmos and c) */
static void sgp4__dscom(struct sgp4 *s, struct sgp4__dc *c, double epoch, double ep, double argpp, double tc, double inclp,
                        double nodep, double np)
{
    const double zes = 0.01675, zel = 0.05490, c1ss = 2.9864797e-6, c1l = 4.7968065e-7, zsinis = 0.39785416,
                 zcosis = 0.91744867, zcosgs = 0.1945905, zsings = -0.98088458;
    double em = ep;
    dm_sincos(nodep, &c->snodm, &c->cnodm); dm_sincos(argpp, &c->sinomm, &c->cosomm); dm_sincos(inclp, &c->sinim, &c->cosim);
    c->emsq = em * em;
    double betasq = 1.0 - c->emsq; c->rtemsq = dm_sqrt(betasq);
    s->peo = s->pinco = s->plo = s->pgho = s->pho = 0;
    c->day = epoch + 18261.5 + tc / 1440.0;
    double xnodce = dm_fmod(4.5236020 - 9.2422029e-4 * c->day, DM_TWOPI), stem, ctem; dm_sincos(xnodce, &stem, &ctem);
    double zcosil = 0.91375164 - 0.03568096 * ctem, zsinil = dm_sqrt(1.0 - zcosil * zcosil);
    double zsinhl = 0.089683511 * stem / zsinil, zcoshl = dm_sqrt(1.0 - zsinhl * zsinhl);
    c->gam = 5.8351514 + 0.0019443680 * c->day;
    double zx = 0.39785416 * stem / zsinil, zy = zcoshl * ctem + 0.91744867 * zsinhl * stem;
    zx = dm_atan2(zx, zy); zx = c->gam + zx - xnodce;
    double zcosgl, zsingl; dm_sincos(zx, &zsingl, &zcosgl);
    double zcosg = zcosgs, zsing = zsings, zcosi = zcosis, zsini = zsinis, zcosh = c->cnodm, zsinh = c->snodm, cc = c1ss,
           xnoi = 1.0 / np;
    for (int lsflg = 1; lsflg <= 2; lsflg++) {
        double a1 = zcosg * zcosh + zsing * zcosi * zsinh, a3 = -zsing * zcosh + zcosg * zcosi * zsinh,
               a7 = -zcosg * zsinh + zsing * zcosi * zcosh, a8 = zsing * zsini, a9 = zsing * zsinh + zcosg * zcosi * zcosh,
               a10 = zcosg * zsini;
        double a2 = c->cosim * a7 + c->sinim * a8, a4 = c->cosim * a9 + c->sinim * a10, a5 = -c->sinim * a7 + c->cosim * a8,
               a6 = -c->sinim * a9 + c->cosim * a10;
        double x1 = a1 * c->cosomm + a2 * c->sinomm, x2 = a3 * c->cosomm + a4 * c->sinomm, x3 = -a1 * c->sinomm + a2 * c->cosomm,
               x4 = -a3 * c->sinomm + a4 * c->cosomm, x5 = a5 * c->sinomm, x6 = a6 * c->sinomm, x7 = a5 * c->cosomm,
               x8 = a6 * c->cosomm;
        c->z31 = 12.0 * x1 * x1 - 3.0 * x3 * x3;
        c->z32 = 24.0 * x1 * x2 - 6.0 * x3 * x4;
        c->z33 = 12.0 * x2 * x2 - 3.0 * x4 * x4;
        c->z1 = 3.0 * (a1 * a1 + a2 * a2) + c->z31 * c->emsq;
        c->z2 = 6.0 * (a1 * a3 + a2 * a4) + c->z32 * c->emsq;
        c->z3 = 3.0 * (a3 * a3 + a4 * a4) + c->z33 * c->emsq;
        c->z11 = -6.0 * a1 * a5 + c->emsq * (-24.0 * x1 * x7 - 6.0 * x3 * x5);
        c->z12 = -6.0 * (a1 * a6 + a3 * a5) + c->emsq * (-24.0 * (x2 * x7 + x1 * x8) - 6.0 * (x3 * x6 + x4 * x5));
        c->z13 = -6.0 * a3 * a6 + c->emsq * (-24.0 * x2 * x8 - 6.0 * x4 * x6);
        c->z21 = 6.0 * a2 * a5 + c->emsq * (24.0 * x1 * x5 - 6.0 * x3 * x7);
        c->z22 = 6.0 * (a4 * a5 + a2 * a6) + c->emsq * (24.0 * (x2 * x5 + x1 * x6) - 6.0 * (x4 * x7 + x3 * x8));
        c->z23 = 6.0 * a4 * a6 + c->emsq * (24.0 * x2 * x6 - 6.0 * x4 * x8);
        c->z1 = c->z1 + c->z1 + betasq * c->z31;
        c->z2 = c->z2 + c->z2 + betasq * c->z32;
        c->z3 = c->z3 + c->z3 + betasq * c->z33;
        c->s3 = cc * xnoi; c->s2 = -0.5 * c->s3 / c->rtemsq; c->s4 = c->s3 * c->rtemsq; c->s1 = -15.0 * em * c->s4;
        c->s5 = x1 * x3 + x2 * x4; c->s6 = x2 * x3 + x1 * x4; c->s7 = x2 * x4 - x1 * x3;
        if (lsflg == 1) {                                      /* the solar terms; then the same for the moon            */
            c->ss1 = c->s1; c->ss2 = c->s2; c->ss3 = c->s3; c->ss4 = c->s4; c->ss5 = c->s5; c->ss6 = c->s6; c->ss7 = c->s7;
            c->sz1 = c->z1; c->sz2 = c->z2; c->sz3 = c->z3; c->sz11 = c->z11; c->sz12 = c->z12; c->sz13 = c->z13;
            c->sz21 = c->z21; c->sz22 = c->z22; c->sz23 = c->z23; c->sz31 = c->z31; c->sz32 = c->z32; c->sz33 = c->z33;
            zcosg = zcosgl; zsing = zsingl; zcosi = zcosil; zsini = zsinil;
            zcosh = zcoshl * c->cnodm + zsinhl * c->snodm; zsinh = c->snodm * zcoshl - c->cnodm * zsinhl; cc = c1l;
        }
    }
    s->zmol = dm_fmod(4.7199672 + 0.22997150 * c->day - c->gam, DM_TWOPI);
    s->zmos = dm_fmod(6.2565837 + 0.017201977 * c->day, DM_TWOPI);
    s->se2 = 2.0 * c->ss1 * c->ss6; s->se3 = 2.0 * c->ss1 * c->ss7;
    s->si2 = 2.0 * c->ss2 * c->sz12; s->si3 = 2.0 * c->ss2 * (c->sz13 - c->sz11);
    s->sl2 = -2.0 * c->ss3 * c->sz2; s->sl3 = -2.0 * c->ss3 * (c->sz3 - c->sz1); s->sl4 = -2.0 * c->ss3 * (-21.0 - 9.0 * c->emsq) * zes;
    s->sgh2 = 2.0 * c->ss4 * c->sz32; s->sgh3 = 2.0 * c->ss4 * (c->sz33 - c->sz31); s->sgh4 = -18.0 * c->ss4 * zes;
    s->sh2 = -2.0 * c->ss2 * c->sz22; s->sh3 = -2.0 * c->ss2 * (c->sz23 - c->sz21);
    s->ee2 = 2.0 * c->s1 * c->s6; s->e3 = 2.0 * c->s1 * c->s7;
    s->xi2 = 2.0 * c->s2 * c->z12; s->xi3 = 2.0 * c->s2 * (c->z13 - c->z11);
    s->xl2 = -2.0 * c->s3 * c->z2; s->xl3 = -2.0 * c->s3 * (c->z3 - c->z1); s->xl4 = -2.0 * c->s3 * (-21.0 - 9.0 * c->emsq) * zel;
    s->xgh2 = 2.0 * c->s4 * c->z32; s->xgh3 = 2.0 * c->s4 * (c->z33 - c->z31); s->xgh4 = -18.0 * c->s4 * zel;
    s->xh2 = -2.0 * c->s2 * c->z22; s->xh3 = -2.0 * c->s2 * (c->z23 - c->z21);
}

/* deep space secular rates and the resonance terms (12 h and 24 h orbits); em / inclm / ... are the mean elements at
 * time t (0 at init), changed in place; *nm the mean motion */
static void sgp4__dsinit(struct sgp4 *s, const struct sgp4__dc *c, double xke, double t, double tc, double eccsq, double xpidot,
                         double *em, double *argpm, double *inclm, double *mm, double *nm, double *nodem)
{
    const double q22 = 1.7891679e-6, q31 = 2.1460748e-6, q33 = 2.2123015e-7, root22 = 1.7891679e-6, root44 = 7.3636953e-9,
                 root54 = 2.1765803e-9, rptim = 4.37526908801129966e-3, root32 = 3.7393792e-7, root52 = 1.1428639e-7,
                 znl = 1.5835218e-4, zns = 1.19459e-5;
    s->irez = 0;
    if (*nm < 0.0052359877 && *nm > 0.0034906585) s->irez = 1;
    if (*nm >= 8.26e-3 && *nm <= 9.24e-3 && *em >= 0.5) s->irez = 2;
    double ses = c->ss1 * zns * c->ss5, sis = c->ss2 * zns * (c->sz11 + c->sz13),
           sls = -zns * c->ss3 * (c->sz1 + c->sz3 - 14.0 - 6.0 * c->emsq), sghs = c->ss4 * zns * (c->sz31 + c->sz33 - 6.0),
           shs = -zns * c->ss2 * (c->sz21 + c->sz23);
    if (*inclm < 5.2359877e-2 || *inclm > DM_PI - 5.2359877e-2) shs = 0.0;
    if (c->sinim != 0.0) shs /= c->sinim;
    double sgs = sghs - c->cosim * shs;
    s->dedt = ses + c->s1 * znl * c->s5;
    s->didt = sis + c->s2 * znl * (c->z11 + c->z13);
    s->dmdt = sls - znl * c->s3 * (c->z1 + c->z3 - 14.0 - 6.0 * c->emsq);
    double sghl = c->s4 * znl * (c->z31 + c->z33 - 6.0), shll = -znl * c->s2 * (c->z21 + c->z23);
    if (*inclm < 5.2359877e-2 || *inclm > DM_PI - 5.2359877e-2) shll = 0.0;
    s->domdt = sgs + sghl; s->dnodt = shs;
    if (c->sinim != 0.0) { s->domdt -= c->cosim / c->sinim * shll; s->dnodt += shll / c->sinim; }
    double dndt = 0.0, theta = dm_fmod(s->gsto + tc * rptim, DM_TWOPI);
    *em += s->dedt * t; *inclm += s->didt * t; *argpm += s->domdt * t; *nodem += s->dnodt * t; *mm += s->dmdt * t;
    if (!s->irez) return;
    double aonv = dm_pow(*nm / xke, 2.0 / 3.0);
    if (s->irez == 2) {                                        /* geopotential resonance, 12 h orbits                    */
        double cosisq = c->cosim * c->cosim, emo = *em; *em = s->ecco;
        double emsq = eccsq, eoc = *em * emsq, g201 = -0.306 - (*em - 0.64) * 0.440, g211, g310, g322, g410, g422, g520,
               g521, g532, g533;
        if (*em <= 0.65) {
            g211 = 3.616 - 13.2470 * *em + 16.2900 * emsq;
            g310 = -19.302 + 117.3900 * *em - 228.4190 * emsq + 156.5910 * eoc;
            g322 = -18.9068 + 109.7927 * *em - 214.6334 * emsq + 146.5816 * eoc;
            g410 = -41.122 + 242.6940 * *em - 471.0940 * emsq + 313.9530 * eoc;
            g422 = -146.407 + 841.8800 * *em - 1629.014 * emsq + 1083.4350 * eoc;
            g520 = -532.114 + 3017.977 * *em - 5740.032 * emsq + 3708.2760 * eoc;
        } else {
            g211 = -72.099 + 331.819 * *em - 508.738 * emsq + 266.724 * eoc;
            g310 = -346.844 + 1582.851 * *em - 2415.925 * emsq + 1246.113 * eoc;
            g322 = -342.585 + 1554.908 * *em - 2366.899 * emsq + 1215.972 * eoc;
            g410 = -1052.797 + 4758.686 * *em - 7193.992 * emsq + 3651.957 * eoc;
            g422 = -3581.690 + 16178.110 * *em - 24462.770 * emsq + 12422.520 * eoc;
            g520 = *em > 0.715 ? -5149.66 + 29936.92 * *em - 54087.36 * emsq + 31324.56 * eoc
                               : 1464.74 - 4664.75 * *em + 3763.64 * emsq;
        }
        if (*em < 0.7) {
            g533 = -919.22770 + 4988.6100 * *em - 9064.7700 * emsq + 5542.21 * eoc;
            g521 = -822.71072 + 4568.6173 * *em - 8491.4146 * emsq + 5337.524 * eoc;
            g532 = -853.66600 + 4690.2500 * *em - 8624.7700 * emsq + 5341.4 * eoc;
        } else {
            g533 = -37995.780 + 161616.52 * *em - 229838.20 * emsq + 109377.94 * eoc;
            g521 = -51752.104 + 218913.95 * *em - 309468.16 * emsq + 146349.42 * eoc;
            g532 = -40023.880 + 170470.89 * *em - 242699.48 * emsq + 115605.82 * eoc;
        }
        double sini2 = c->sinim * c->sinim, ci = c->cosim;
        double f220 = 0.75 * (1.0 + 2.0 * ci + cosisq), f221 = 1.5 * sini2,
               f321 = 1.875 * c->sinim * (1.0 - 2.0 * ci - 3.0 * cosisq), f322 = -1.875 * c->sinim * (1.0 + 2.0 * ci - 3.0 * cosisq),
               f441 = 35.0 * sini2 * f220, f442 = 39.3750 * sini2 * sini2,
               f522 = 9.84375 * c->sinim * (sini2 * (1.0 - 2.0 * ci - 5.0 * cosisq) + 0.33333333 * (-2.0 + 4.0 * ci + 6.0 * cosisq)),
               f523 = c->sinim * (4.92187512 * sini2 * (-2.0 - 4.0 * ci + 10.0 * cosisq) + 6.56250012 * (1.0 + 2.0 * ci - 3.0 * cosisq)),
               f542 = 29.53125 * c->sinim * (2.0 - 8.0 * ci + cosisq * (-12.0 + 8.0 * ci + 10.0 * cosisq)),
               f543 = 29.53125 * c->sinim * (-2.0 - 8.0 * ci + cosisq * (12.0 + 8.0 * ci - 10.0 * cosisq));
        double xno2 = *nm * *nm, ainv2 = aonv * aonv, temp1 = 3.0 * xno2 * ainv2, temp = temp1 * root22;
        s->d2201 = temp * f220 * g201; s->d2211 = temp * f221 * g211;
        temp1 *= aonv; temp = temp1 * root32;
        s->d3210 = temp * f321 * g310; s->d3222 = temp * f322 * g322;
        temp1 *= aonv; temp = 2.0 * temp1 * root44;
        s->d4410 = temp * f441 * g410; s->d4422 = temp * f442 * g422;
        temp1 *= aonv; temp = temp1 * root52;
        s->d5220 = temp * f522 * g520; s->d5232 = temp * f523 * g532;
        temp = 2.0 * temp1 * root54;
        s->d5421 = temp * f542 * g521; s->d5433 = temp * f543 * g533;
        s->xlamo = dm_fmod(s->mo + s->nodeo + s->nodeo - theta - theta, DM_TWOPI);
        s->xfact = s->mdot + s->dmdt + 2.0 * (s->nodedot + s->dnodt - rptim) - s->no;
        *em = emo;
    }
    if (s->irez == 1) {                                        /* synchronous resonance, 24 h orbits                     */
        double g200 = 1.0 + c->emsq * (-2.5 + 0.8125 * c->emsq), g310 = 1.0 + 2.0 * c->emsq,
               g300 = 1.0 + c->emsq * (-6.0 + 6.60937 * c->emsq);
        double f220 = 0.75 * (1.0 + c->cosim) * (1.0 + c->cosim),
               f311 = 0.9375 * c->sinim * c->sinim * (1.0 + 3.0 * c->cosim) - 0.75 * (1.0 + c->cosim), f330 = 1.0 + c->cosim;
        f330 = 1.875 * f330 * f330 * f330;
        s->del1 = 3.0 * *nm * *nm * aonv * aonv;
        s->del2 = 2.0 * s->del1 * f220 * g200 * q22;
        s->del3 = 3.0 * s->del1 * f330 * g300 * q33 * aonv;
        s->del1 = s->del1 * f311 * g310 * q31 * aonv;
        s->xlamo = dm_fmod(s->mo + s->nodeo + s->argpo - theta, DM_TWOPI);
        s->xfact = s->mdot + xpidot - rptim + s->dmdt + s->domdt + s->dnodt - s->no;
    }
    s->xli = s->xlamo; s->xni = s->no; s->atime = 0.0;
    *nm = s->no + dndt;
}

/* deep space: secular terms and the resonance integrator (steps of 720 min, restarted when t moves back past it) */
static void sgp4__dspace(struct sgp4 *s, double t, double tc, double *em, double *argpm, double *inclm, double *mm,
                         double *nodem, double *nm)
{
    const double fasx2 = 0.13130908, fasx4 = 2.8843198, fasx6 = 0.37448087, g22 = 5.7686396, g32 = 0.95240898,
                 g44 = 1.8014998, g52 = 1.0508330, g54 = 4.4108898, rptim = 4.37526908801129966e-3, stepp = 720.0,
                 stepn = -720.0, step2 = 259200.0;
    double theta = dm_fmod(s->gsto + tc * rptim, DM_TWOPI);
    *em += s->dedt * t; *inclm += s->didt * t; *argpm += s->domdt * t; *nodem += s->dnodt * t; *mm += s->dmdt * t;
    if (!s->irez) return;
    if (s->atime == 0.0 || t * s->atime <= 0.0 || dm_fabs(t) < dm_fabs(s->atime)) { s->atime = 0.0; s->xni = s->no; s->xli = s->xlamo; }
    double delt = t > 0.0 ? stepp : stepn, ft = 0.0, xndt = 0, xldot = 0, xnddt = 0;
    for (;;) {
        if (s->irez != 2) {
            xndt = s->del1 * dm_sin(s->xli - fasx2) + s->del2 * dm_sin(2.0 * (s->xli - fasx4)) + s->del3 * dm_sin(3.0 * (s->xli - fasx6));
            xldot = s->xni + s->xfact;
            xnddt = s->del1 * dm_cos(s->xli - fasx2) + 2.0 * s->del2 * dm_cos(2.0 * (s->xli - fasx4)) +
                    3.0 * s->del3 * dm_cos(3.0 * (s->xli - fasx6));
            xnddt *= xldot;
        } else {
            double xomi = s->argpo + s->argpdot * s->atime, x2omi = xomi + xomi, x2li = s->xli + s->xli;
            xndt = s->d2201 * dm_sin(x2omi + s->xli - g22) + s->d2211 * dm_sin(s->xli - g22) + s->d3210 * dm_sin(xomi + s->xli - g32) +
                   s->d3222 * dm_sin(-xomi + s->xli - g32) + s->d4410 * dm_sin(x2omi + x2li - g44) + s->d4422 * dm_sin(x2li - g44) +
                   s->d5220 * dm_sin(xomi + s->xli - g52) + s->d5232 * dm_sin(-xomi + s->xli - g52) +
                   s->d5421 * dm_sin(xomi + x2li - g54) + s->d5433 * dm_sin(-xomi + x2li - g54);
            xldot = s->xni + s->xfact;
            xnddt = s->d2201 * dm_cos(x2omi + s->xli - g22) + s->d2211 * dm_cos(s->xli - g22) + s->d3210 * dm_cos(xomi + s->xli - g32) +
                    s->d3222 * dm_cos(-xomi + s->xli - g32) + s->d5220 * dm_cos(xomi + s->xli - g52) +
                    s->d5232 * dm_cos(-xomi + s->xli - g52) +
                    2.0 * (s->d4410 * dm_cos(x2omi + x2li - g44) + s->d4422 * dm_cos(x2li - g44) + s->d5421 * dm_cos(xomi + x2li - g54) +
                           s->d5433 * dm_cos(-xomi + x2li - g54));
            xnddt *= xldot;
        }
        if (dm_fabs(t - s->atime) < stepp) { ft = t - s->atime; break; }
        s->xli += xldot * delt + xndt * step2;
        s->xni += xndt * delt + xnddt * step2;
        s->atime += delt;
    }
    *nm = s->xni + xndt * ft + xnddt * ft * ft * 0.5;
    double xl = s->xli + xldot * ft + xndt * ft * ft * 0.5;
    if (s->irez != 1) *mm = xl - 2.0 * *nodem + 2.0 * theta;
    else *mm = xl - *nodem - *argpm + theta;
    *nm = s->no + (*nm - s->no);
}

static inline double sgp4_xke(void) { return 60.0 / dm_sqrt(SGP4_RE * SGP4_RE * SGP4_RE / SGP4_MU); }

static int sgp4_run(struct sgp4 *s, double tsince, double r[3], double v[3]);

/* ---------------------------------------------------------------- initialisation */
static int sgp4_init(struct sgp4 *s, const struct sgp4_tle *t, char opsmode)
{
    for (unsigned i = 0; i < sizeof *s; i++) ((uint8_t *)s)[i] = 0;
    const double xke = sgp4_xke(), x2o3 = 2.0 / 3.0, temp4 = 1.5e-12;
    s->opsmode = opsmode; s->jdepoch = t->jdepoch; s->bstar = t->bstar;
    s->ecco = t->ecc; s->argpo = t->argp * SGP4_DEG; s->inclo = t->incl * SGP4_DEG; s->mo = t->mo * SGP4_DEG;
    s->nodeo = t->node * SGP4_DEG;
    double no_kozai = t->no / SGP4_XPDOTP, epoch = t->jdepoch - 2433281.5;
    double ss = 78.0 / SGP4_RE + 1.0, qzms2t = (120.0 - 78.0) / SGP4_RE; qzms2t *= qzms2t; qzms2t *= qzms2t;
    /* initl: un-Kozai the mean motion, the near-earth constants */
    double eccsq = s->ecco * s->ecco, omeosq = 1.0 - eccsq, rteosq = dm_sqrt(omeosq), sinio, cosio;
    dm_sincos(s->inclo, &sinio, &cosio);
    double cosio2 = cosio * cosio, ak = dm_pow(xke / no_kozai, x2o3);
    double d1 = 0.75 * SGP4_J2 * (3.0 * cosio2 - 1.0) / (rteosq * omeosq), del = d1 / (ak * ak);
    double adel = ak * (1.0 - del * del - del * (1.0 / 3.0 + 134.0 * del * del / 81.0));
    del = d1 / (adel * adel);
    s->no = no_kozai / (1.0 + del);
    double ao = dm_pow(xke / s->no, x2o3), po = ao * omeosq, con42 = 1.0 - 5.0 * cosio2;
    s->con41 = -con42 - cosio2 - cosio2;
    double posq = po * po, rp = ao * (1.0 - s->ecco);
    s->method = 'n';
    if (opsmode == 'a') {                                      /* AFSPC: the 1970 polynomial                             */
        double ds70 = epoch - 7305.0, ids70 = dm_floor(ds70 + 1.0e-8), tfrac = ds70 - ids70;
        const double c1 = 1.72027916940703639e-2, thgr70 = 1.7321343856509374, fk5r = 5.07551419432269442e-15;
        s->gsto = dm_fmod(thgr70 + c1 * ids70 + (c1 + DM_TWOPI) * tfrac + ds70 * ds70 * fk5r, DM_TWOPI);
        if (s->gsto < 0.0) s->gsto += DM_TWOPI;
    } else s->gsto = sgp4_gmst(epoch + 2433281.5);
    if (!(omeosq >= 0.0 || s->no >= 0.0)) { s->error = SGP4_E_MOTION; return s->error; }
    s->isimp = rp < 220.0 / SGP4_RE + 1.0;
    double sfour = ss, qzms24 = qzms2t, perige = (rp - 1.0) * SGP4_RE;
    if (perige < 156.0) {                                      /* low perigee: the density height moves down            */
        sfour = perige - 78.0;
        if (perige < 98.0) sfour = 20.0;
        qzms24 = (120.0 - sfour) / SGP4_RE; qzms24 *= qzms24; qzms24 *= qzms24;
        sfour = sfour / SGP4_RE + 1.0;
    }
    double pinvsq = 1.0 / posq, tsi = 1.0 / (ao - sfour);
    s->eta = ao * s->ecco * tsi;
    double etasq = s->eta * s->eta, eeta = s->ecco * s->eta, psisq = dm_fabs(1.0 - etasq);
    double tsi2 = tsi * tsi, coef = qzms24 * tsi2 * tsi2, coef1 = coef / dm_pow(psisq, 3.5);
    double cc2 = coef1 * s->no * (ao * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq)) +
                                  0.375 * SGP4_J2 * tsi / psisq * s->con41 * (8.0 + 3.0 * etasq * (8.0 + etasq)));
    s->cc1 = s->bstar * cc2;
    double cc3 = s->ecco > 1.0e-4 ? -2.0 * coef * tsi * SGP4_J3OJ2 * s->no * sinio / s->ecco : 0.0;
    s->x1mth2 = 1.0 - cosio2;
    s->cc4 = 2.0 * s->no * coef1 * ao * omeosq *
             (s->eta * (2.0 + 0.5 * etasq) + s->ecco * (0.5 + 2.0 * etasq) -
              SGP4_J2 * tsi / (ao * psisq) * (-3.0 * s->con41 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta)) +
                                               0.75 * s->x1mth2 * (2.0 * etasq - eeta * (1.0 + etasq)) * dm_cos(2.0 * s->argpo)));
    s->cc5 = 2.0 * coef1 * ao * omeosq * (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);
    double cosio4 = cosio2 * cosio2, temp1 = 1.5 * SGP4_J2 * pinvsq * s->no, temp2 = 0.5 * temp1 * SGP4_J2 * pinvsq,
           temp3 = -0.46875 * SGP4_J4 * pinvsq * pinvsq * s->no;
    s->mdot = s->no + 0.5 * temp1 * rteosq * s->con41 + 0.0625 * temp2 * rteosq * (13.0 - 78.0 * cosio2 + 137.0 * cosio4);
    s->argpdot = -0.5 * temp1 * con42 + 0.0625 * temp2 * (7.0 - 114.0 * cosio2 + 395.0 * cosio4) +
                 temp3 * (3.0 - 36.0 * cosio2 + 49.0 * cosio4);
    double xhdot1 = -temp1 * cosio;
    s->nodedot = xhdot1 + (0.5 * temp2 * (4.0 - 19.0 * cosio2) + 2.0 * temp3 * (3.0 - 7.0 * cosio2)) * cosio;
    double xpidot = s->argpdot + s->nodedot;
    s->omgcof = s->bstar * cc3 * dm_cos(s->argpo);
    s->xmcof = s->ecco > 1.0e-4 ? -x2o3 * coef * s->bstar / eeta : 0.0;
    s->nodecf = 3.5 * omeosq * xhdot1 * s->cc1;
    s->t2cof = 1.5 * s->cc1;
    s->xlcof = dm_fabs(cosio + 1.0) > 1.5e-12 ? -0.25 * SGP4_J3OJ2 * sinio * (3.0 + 5.0 * cosio) / (1.0 + cosio)
                                              : -0.25 * SGP4_J3OJ2 * sinio * (3.0 + 5.0 * cosio) / temp4;
    s->aycof = -0.5 * SGP4_J3OJ2 * sinio;
    { double d = 1.0 + s->eta * dm_cos(s->mo); s->delmo = d * d * d; }
    s->sinmao = dm_sin(s->mo);
    s->x7thm1 = 7.0 * cosio2 - 1.0;
    if (DM_TWOPI / s->no >= 225.0) {                           /* period of 225 min or more: deep space (SDP4)           */
        s->method = 'd'; s->isimp = 1;
        struct sgp4__dc c; double tc = 0.0, inclm = s->inclo;
        sgp4__dscom(s, &c, epoch, s->ecco, s->argpo, tc, s->inclo, s->nodeo, s->no);
        double ep = s->ecco, ip = s->inclo, np_ = s->nodeo, ap = s->argpo, mp = s->mo;
        sgp4__dpper(s, 0.0, 1, &ep, &ip, &np_, &ap, &mp);       /* init: computes, changes nothing                       */
        double em = s->ecco, argpm = 0.0, nodem = 0.0, mm = 0.0, nm = s->no;
        sgp4__dsinit(s, &c, xke, 0.0, tc, eccsq, xpidot, &em, &argpm, &inclm, &mm, &nm, &nodem);
    }
    if (!s->isimp) {
        double cc1sq = s->cc1 * s->cc1;
        s->d2 = 4.0 * ao * tsi * cc1sq;
        double temp = s->d2 * tsi * s->cc1 / 3.0;
        s->d3 = (17.0 * ao + sfour) * temp;
        s->d4 = 0.5 * temp * ao * tsi * (221.0 * ao + 31.0 * sfour) * s->cc1;
        s->t3cof = s->d2 + 2.0 * cc1sq;
        s->t4cof = 0.25 * (3.0 * s->d3 + s->cc1 * (12.0 * s->d2 + 10.0 * cc1sq));
        s->t5cof = 0.2 * (3.0 * s->d4 + 12.0 * s->cc1 * s->d3 + 6.0 * s->d2 * s->d2 + 15.0 * cc1sq * (2.0 * s->d2 + cc1sq));
    }
    double r[3], v[3];
    return sgp4_run(s, 0.0, r, v);
}

/* ---------------------------------------------------------------- propagation */
/* position r (km) and velocity v (km/s) in TEME at tsince minutes from the epoch; 0 or SGP4_E_* (r, v unusable) */
static int sgp4_run(struct sgp4 *s, double tsince, double r[3], double v[3])
{
    const double xke = sgp4_xke(), x2o3 = 2.0 / 3.0, temp4 = 1.5e-12, vkmpersec = SGP4_RE * xke / 60.0;
    double t = tsince;
    double xmdf = s->mo + s->mdot * t, argpdf = s->argpo + s->argpdot * t, nodedf = s->nodeo + s->nodedot * t;
    double argpm = argpdf, mm = xmdf, t2 = t * t, nodem = nodedf + s->nodecf * t2;
    double tempa = 1.0 - s->cc1 * t, tempe = s->bstar * s->cc4 * t, templ = s->t2cof * t2;
    if (!s->isimp) {
        double delomg = s->omgcof * t, dmt = 1.0 + s->eta * dm_cos(xmdf);
        double delm = s->xmcof * (dmt * dmt * dmt - s->delmo), temp = delomg + delm;
        mm = xmdf + temp; argpm = argpdf - temp;
        double t3 = t2 * t, t4 = t3 * t;
        tempa = tempa - s->d2 * t2 - s->d3 * t3 - s->d4 * t4;
        tempe = tempe + s->bstar * s->cc5 * (dm_sin(mm) - s->sinmao);
        templ = templ + s->t3cof * t3 + t4 * (s->t4cof + t * s->t5cof);
    }
    double nm = s->no, em = s->ecco, inclm = s->inclo;
    if (s->method == 'd') sgp4__dspace(s, t, t, &em, &argpm, &inclm, &mm, &nodem, &nm);
    if (nm <= 0.0) return s->error = SGP4_E_MOTION;
    double am = dm_pow(xke / nm, x2o3) * tempa * tempa;
    nm = xke / dm_pow(am, 1.5);
    em -= tempe;
    if (em >= 1.0 || em < -0.001) return s->error = SGP4_E_EPOCH;
    if (em < 1.0e-6) em = 1.0e-6;
    mm += s->no * templ;
    double xlm = mm + argpm + nodem;
    nodem = dm_fmod(nodem, DM_TWOPI); argpm = dm_fmod(argpm, DM_TWOPI); xlm = dm_fmod(xlm, DM_TWOPI);
    mm = dm_fmod(xlm - argpm - nodem, DM_TWOPI);
    double sinim, cosim; dm_sincos(inclm, &sinim, &cosim);
    double ep = em, xincp = inclm, argpp = argpm, nodep = nodem, mp = mm, sinip = sinim, cosip = cosim;
    double aycof = s->aycof, xlcof = s->xlcof, con41 = s->con41, x1mth2 = s->x1mth2, x7thm1 = s->x7thm1;
    if (s->method == 'd') {
        sgp4__dpper(s, t, 0, &ep, &xincp, &nodep, &argpp, &mp);
        if (xincp < 0.0) { xincp = -xincp; nodep += DM_PI; argpp -= DM_PI; }
        if (ep < 0.0 || ep > 1.0) return s->error = SGP4_E_PERT;
        dm_sincos(xincp, &sinip, &cosip);
        aycof = -0.5 * SGP4_J3OJ2 * sinip;
        xlcof = dm_fabs(cosip + 1.0) > 1.5e-12 ? -0.25 * SGP4_J3OJ2 * sinip * (3.0 + 5.0 * cosip) / (1.0 + cosip)
                                               : -0.25 * SGP4_J3OJ2 * sinip * (3.0 + 5.0 * cosip) / temp4;
    }
    /* long-period periodics */
    double sa, ca; dm_sincos(argpp, &sa, &ca);
    double axnl = ep * ca, temp = 1.0 / (am * (1.0 - ep * ep)), aynl = ep * sa + temp * aycof;
    double xl = mp + argpp + nodep + temp * xlcof * axnl;
    /* Kepler's equation */
    double u = dm_fmod(xl - nodep, DM_TWOPI), eo1 = u, tem5 = 9999.9, sineo1 = 0, coseo1 = 0;
    for (int ktr = 1; dm_fabs(tem5) >= 1.0e-12 && ktr <= 10; ktr++) {
        dm_sincos(eo1, &sineo1, &coseo1);
        tem5 = 1.0 - coseo1 * axnl - sineo1 * aynl;
        tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
        if (dm_fabs(tem5) >= 0.95) tem5 = tem5 > 0.0 ? 0.95 : -0.95;
        eo1 += tem5;
    }
    /* short-period periodics */
    double ecose = axnl * coseo1 + aynl * sineo1, esine = axnl * sineo1 - aynl * coseo1, el2 = axnl * axnl + aynl * aynl;
    double pl = am * (1.0 - el2);
    if (pl < 0.0) return s->error = SGP4_E_SEMI;
    double rl = am * (1.0 - ecose), rdotl = dm_sqrt(am) * esine / rl, rvdotl = dm_sqrt(pl) / rl, betal = dm_sqrt(1.0 - el2);
    temp = esine / (1.0 + betal);
    double sinu = am / rl * (sineo1 - aynl - axnl * temp), cosu = am / rl * (coseo1 - axnl + aynl * temp);
    double su = dm_atan2(sinu, cosu), sin2u = (cosu + cosu) * sinu, cos2u = 1.0 - 2.0 * sinu * sinu;
    temp = 1.0 / pl;
    double temp1 = 0.5 * SGP4_J2 * temp, temp2 = temp1 * temp;
    if (s->method == 'd') { double cosisq = cosip * cosip; con41 = 3.0 * cosisq - 1.0; x1mth2 = 1.0 - cosisq; x7thm1 = 7.0 * cosisq - 1.0; }
    double mrt = rl * (1.0 - 1.5 * temp2 * betal * con41) + 0.5 * temp1 * x1mth2 * cos2u;
    su -= 0.25 * temp2 * x7thm1 * sin2u;
    double xnode = nodep + 1.5 * temp2 * cosip * sin2u, xinc = xincp + 1.5 * temp2 * cosip * sinip * cos2u;
    double mvt = rdotl - nm * temp1 * x1mth2 * sin2u / xke, rvdot = rvdotl + nm * temp1 * (x1mth2 * cos2u + 1.5 * con41) / xke;
    double sinsu, cossu, snod, cnod, sini, cosi;
    dm_sincos(su, &sinsu, &cossu); dm_sincos(xnode, &snod, &cnod); dm_sincos(xinc, &sini, &cosi);
    double xmx = -snod * cosi, xmy = cnod * cosi;
    double ux = xmx * sinsu + cnod * cossu, uy = xmy * sinsu + snod * cossu, uz = sini * sinsu;
    double vx = xmx * cossu - cnod * sinsu, vy = xmy * cossu - snod * sinsu, vz = sini * cossu;
    r[0] = mrt * ux * SGP4_RE; r[1] = mrt * uy * SGP4_RE; r[2] = mrt * uz * SGP4_RE;
    v[0] = (mvt * ux + rvdot * vx) * vkmpersec; v[1] = (mvt * uy + rvdot * vy) * vkmpersec; v[2] = (mvt * uz + rvdot * vz) * vkmpersec;
    if (mrt < 1.0) return s->error = SGP4_E_DECAY;
    return s->error = 0;
}

/* ---------------------------------------------------------------- the station and the look angles */
struct sgp4_station { double lat, lon, alt_km; double ecef[3]; double slat, clat, slon, clon; };
struct sgp4_look { double az, el, range_km, rate_kms, sublat, sublon; };   /* degrees (az 0 = north, east = 90)      */

/* the station on the WGS-84 ellipsoid: latitude / longitude in degrees (east positive), height above it in km */
static void sgp4_station_set(struct sgp4_station *st, double lat_deg, double lon_deg, double alt_km)
{
    const double a = 6378.137, f = 1.0 / 298.257223563, e2 = f * (2.0 - f);
    st->lat = lat_deg; st->lon = lon_deg; st->alt_km = alt_km;
    dm_sincos(lat_deg * SGP4_DEG, &st->slat, &st->clat); dm_sincos(lon_deg * SGP4_DEG, &st->slon, &st->clon);
    double n = a / dm_sqrt(1.0 - e2 * st->slat * st->slat);
    st->ecef[0] = (n + alt_km) * st->clat * st->clon;
    st->ecef[1] = (n + alt_km) * st->clat * st->slon;
    st->ecef[2] = (n * (1.0 - e2) + alt_km) * st->slat;
}
/* TEME state at UTC Julian date jd -> look angles from the station; dut1 = UT1 - UTC in seconds for the earth's
 * rotation (SAT.APP passes 0: |UT1 - UTC| < 0.9 s turns the earth by at most 13 arc seconds, under 0.05 degrees of
 * azimuth for a low satellite overhead). 0 or the propagator's error. */
static int sgp4_look_ut1(struct sgp4 *s, double jd, double dut1, const struct sgp4_station *st, struct sgp4_look *lk)
{
    double r[3], v[3];
    int e = sgp4_run(s, (jd - s->jdepoch) * 1440.0, r, v);
    if (e) return e;
    const double we = 7.29211514670698e-5;                     /* earth rotation, rad/s                                  */
    double th = sgp4_gmst(jd + dut1 / 86400.0), sth, cth; dm_sincos(th, &sth, &cth);
    double x = cth * r[0] + sth * r[1], y = -sth * r[0] + cth * r[1], z = r[2];                 /* earth-fixed            */
    double vx = cth * v[0] + sth * v[1] + we * y, vy = -sth * v[0] + cth * v[1] - we * x, vz = v[2];
    double rx = x - st->ecef[0], ry = y - st->ecef[1], rz = z - st->ecef[2];
    double rng = dm_sqrt(rx * rx + ry * ry + rz * rz);
    double S = st->slat * st->clon * rx + st->slat * st->slon * ry - st->clat * rz;
    double E = -st->slon * rx + st->clon * ry;
    double Z = st->clat * st->clon * rx + st->clat * st->slon * ry + st->slat * rz;
    lk->range_km = rng;
    lk->rate_kms = (rx * vx + ry * vy + rz * vz) / rng;
    lk->el = dm_asin(Z / rng) / SGP4_DEG;
    double az = dm_atan2(E, -S) / SGP4_DEG; lk->az = az < 0 ? az + 360.0 : az;
    lk->sublat = dm_atan2(z, dm_sqrt(x * x + y * y)) / SGP4_DEG;       /* geocentric: within 0.2 degrees, for the map    */
    lk->sublon = dm_atan2(y, x) / SGP4_DEG;
    return 0;
}
static int sgp4_look_at(struct sgp4 *s, double jd, const struct sgp4_station *st, struct sgp4_look *lk) { return sgp4_look_ut1(s, jd, 0.0, st, lk); }
/* the frequency heard on the ground for a downlink of f_hz, first order: f (1 - range rate / c) */
static inline double sgp4_doppler(double f_hz, double rate_kms) { return f_hz * (1.0 - rate_kms / 299792.458); }

#endif /* APP_SGP4_H */
