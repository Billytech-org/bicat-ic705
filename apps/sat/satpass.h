/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: apps/common/sgp4.h (positions and look angles); a pass is found by stepping the elevation through
 * time and bisecting its sign changes (root bracketing), the highest point by golden-section search (Kiefer 1953) -
 * textbook numerical methods, nothing satellite-specific beyond the look angles.
 *
 * Pass prediction for SAT.APP. Header-only, no libc.
 *   sp_next(&S, &station, jd_from, jd_to, min_el, &pass)  the first pass whose highest point is at least min_el degrees
 *       that is still above the horizon at jd_from or rises before jd_to. 1 found, 0 none, < 0 the propagator's error.
 *   Times are UTC Julian dates; AOS / LOS to 0.5 s, the highest point to about 1 s. A satellite that never sets in the
 *   window (geostationary, high orbits) gets los = jd_to and SP_UP_ALL. Steps: 60 s while the satellite is more than
 *   15 degrees below the horizon (a low orbit cannot rise and set again within a minute from there), 15 s nearer. */
#ifndef SAT_PASS_H
#define SAT_PASS_H
#include "../common/sgp4.h"

#define SP_UP_ALL  1u      /* above the horizon from the start of the search, or still up at its end        */
#define SP_SEC     (1.0 / 86400.0)
struct sat_pass {
    double aos, tca, los;              /* rise, highest point, set (UTC JD)                                       */
    double maxel, aos_az, tca_az, los_az;
    uint32_t flags;
};

static int sp__el(struct sgp4 *s, const struct sgp4_station *st, double jd, double *el, double *az)
{
    struct sgp4_look k; int e = sgp4_look_at(s, jd, st, &k);
    if (e) return -e;
    *el = k.el; if (az) *az = k.az;
    return 0;
}
/* the time in [a, b] where the elevation changes sign (el(a) and el(b) of opposite signs), to 0.5 s */
static int sp__cross(struct sgp4 *s, const struct sgp4_station *st, double a, double b, double ela, double *t)
{
    double e;
    while (b - a > 0.5 * SP_SEC) {
        double m = 0.5 * (a + b);
        if (sp__el(s, st, m, &e, 0)) return -1;
        if ((e >= 0) == (ela >= 0)) { a = m; ela = e; } else b = m;
    }
    *t = 0.5 * (a + b);
    return 0;
}
/* the highest elevation in [a, b] (one maximum inside), golden section to 1 s */
static int sp__peak(struct sgp4 *s, const struct sgp4_station *st, double a, double b, double *t, double *el)
{
    const double g = 0.61803398874989485;
    double x1 = b - g * (b - a), x2 = a + g * (b - a), e1, e2;
    if (sp__el(s, st, x1, &e1, 0) || sp__el(s, st, x2, &e2, 0)) return -1;
    while (b - a > SP_SEC) {
        if (e1 < e2) { a = x1; x1 = x2; e1 = e2; x2 = a + g * (b - a); if (sp__el(s, st, x2, &e2, 0)) return -1; }
        else { b = x2; x2 = x1; e2 = e1; x1 = b - g * (b - a); if (sp__el(s, st, x1, &e1, 0)) return -1; }
    }
    *t = 0.5 * (a + b);
    return sp__el(s, st, *t, el, 0);
}
static double sp__step(double el) { return (el < -15.0 ? 60.0 : 15.0) * SP_SEC; }

static int sp_next(struct sgp4 *s, const struct sgp4_station *st, double from, double to, double minel, struct sat_pass *p)
{
    double t = from, el;
    int e = sp__el(s, st, t, &el, 0); if (e) return e;
    for (int guard = 0; t < to && guard < 100000; guard++) {
        p->flags = 0;
        if (el >= 0) {                                         /* up already: find where it rose (back up to 30 min)  */
            double b = t, eb = el, a = t;
            for (int k = 0; k < 120 && eb >= 0; k++) { a = b - 15.0 * SP_SEC; if (sp__el(s, st, a, &eb, 0)) { eb = 1; break; } if (eb >= 0) b = a; }
            if (eb >= 0) { p->aos = from; p->flags |= SP_UP_ALL; }
            else if (sp__cross(s, st, a, b, eb, &p->aos)) return -1;
        } else {                                               /* step to the next rise                              */
            double a = t, ea = el;
            for (;;) {
                double b = a + sp__step(ea), eb;
                if (b > to) return 0;
                if ((e = sp__el(s, st, b, &eb, 0))) return e;
                if (eb >= 0) { if (sp__cross(s, st, a, b, ea, &p->aos)) return -1; break; }
                a = b; ea = eb;
            }
        }
        /* march from the rise to the set (15 s), keeping the highest sample */
        double a = p->aos > from ? p->aos : from, ea = 0.001, best = a, beste = -90, prev = a;
        if (sp__el(s, st, a, &ea, 0)) return -1;
        if (ea < 0) ea = 0.0;
        beste = ea;
        for (;;) {
            double b = a + 15.0 * SP_SEC, eb;
            if (b > to) { p->los = to; p->flags |= SP_UP_ALL; break; }
            if ((e = sp__el(s, st, b, &eb, 0))) return e;
            if (eb > beste) { beste = eb; best = b; }
            if (eb < 0) { if (sp__cross(s, st, a, b, ea, &p->los)) return -1; break; }
            prev = a; a = b; ea = eb;
        }
        (void)prev;
        double lo = best - 15.0 * SP_SEC, hi = best + 15.0 * SP_SEC;
        if (lo < p->aos) lo = p->aos;
        if (hi > p->los) hi = p->los;
        if (hi - lo > 2.0 * SP_SEC) { if (sp__peak(s, st, lo, hi, &p->tca, &p->maxel)) return -1; if (p->maxel < beste) { p->maxel = beste; p->tca = best; } }
        else { p->tca = best; p->maxel = beste; }
        if (sp__el(s, st, p->aos, &el, &p->aos_az) || sp__el(s, st, p->tca, &el, &p->tca_az) || sp__el(s, st, p->los, &el, &p->los_az)) return -1;
        if (p->maxel >= minel) return 1;
        if (p->flags & SP_UP_ALL && p->los >= to) return 0;
        t = p->los + 1.0 * SP_SEC;                             /* too low: the next one                              */
        if ((e = sp__el(s, st, t, &el, 0))) return e;
        if (el >= 0) { t += 15.0 * SP_SEC; if ((e = sp__el(s, st, t, &el, 0))) return e; }
    }
    return 0;
}
#endif /* SAT_PASS_H */
