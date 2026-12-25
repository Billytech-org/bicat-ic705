/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: textbook geometry. Distance and bearing on a local flat earth (equirectangular projection, the
 * metres per degree of the WGS-84 meridian and parallel at the mean latitude: under 0.1 % off within a few km, a fox
 * hunt's range); bearing lines crossed by linear least squares (the point that minimises the sum of squared
 * perpendicular distances to the lines: sum (I - d d^T) x = sum (I - d d^T) p); the loudest direction of a turn as
 * the circular mean of the headings weighed by the readings over the middle of their range (the centre of the loud
 * lobe; directional statistics, Mardia 1972). No libc.
 *
 * FOX.APP's arithmetic. Header-only.
 *   struct fx_ring   the readings (S-meter raw 0..1023, one a second), newest last; fx_peak(&R, s) the peak hold,
 *                    R.min / R.max over the run (the chart's scale)
 *   struct fx_sweep  SWEEP: start at a heading, turn a full circle at an even pace (dir +1 clockwise, -1 anticlockwise),
 *                    stop: the heading of the loud lobe's centre, assuming the turn was even (the screen says so)
 *   fx_range         distance (m) and bearing (degrees from north) from place 1 to place 2
 *   fx_cross         where bearing lines from two or more places cross (marks without a position are skipped) */
#ifndef FOX_CALC_H
#define FOX_CALC_H
#include <stdint.h>
#include "../common/dmath.h"
#include "../common/kvcfg.h"

/* FOX.CFG (tools/cfgschema.py mirrors it) */
static const struct kv_key FOX_CK[] = {
    { "hold", 5, 1, 30 },           /* peak hold, seconds                                                              */
    { "span", 180, 60, 360 },       /* the chart, seconds                                                              */
    { "step", 5, 1, 45 },           /* degrees per touch of < and >                                                    */
    { "log", 1, 0, 1 },             /* 1: every reading to LOGS\FOXLOG.CSV; 0: marks and sweeps only                  */
};
#define FOX_NCK ((int)(sizeof FOX_CK / sizeof FOX_CK[0]))

#define FX_RING 360
#define FX_E_SHORT    1     /* sweep: under 8 readings or 5 s                                                       */
#define FX_E_FLAT     2     /* sweep: the loudest is not 3 raw steps over the quietest: no direction                */
#define FX_E_FEW      3     /* cross: fewer than two marks with a position                                           */
#define FX_E_PARALLEL 4     /* cross: the bearings are (nearly) parallel                                             */
#define FX_E_BEHIND   5     /* cross: the lines meet behind a mark (a bearing is 180 degrees off, or reflections)   */

struct fx_ring { uint16_t v[FX_RING]; uint32_t t[FX_RING]; int head, n; uint16_t min, max; };
static void fx_ring_init(struct fx_ring *r) { r->head = r->n = 0; r->min = 0xffff; r->max = 0; }
static void fx_ring_add(struct fx_ring *r, uint16_t v, uint32_t t_s)
{
    r->v[r->head] = v; r->t[r->head] = t_s; r->head = (r->head + 1) % FX_RING; if (r->n < FX_RING) r->n++;
    if (v < r->min) r->min = v;
    if (v > r->max) r->max = v;
}
/* k readings back (0 = the newest); k < n */
static uint16_t fx_ring_at(const struct fx_ring *r, int k) { return r->v[(r->head - 1 - k + 2 * FX_RING) % FX_RING]; }
static uint32_t fx_ring_t(const struct fx_ring *r, int k) { return r->t[(r->head - 1 - k + 2 * FX_RING) % FX_RING]; }
/* the highest reading of the last s seconds (by the readings' own times) */
static uint16_t fx_peak(const struct fx_ring *r, uint32_t s)
{
    if (!r->n) return 0;
    uint32_t now = fx_ring_t(r, 0); uint16_t m = 0;
    for (int k = 0; k < r->n && now - fx_ring_t(r, k) < s; k++) if (fx_ring_at(r, k) > m) m = fx_ring_at(r, k);
    return m;
}

/* ---------------------------------------------------------------- SWEEP */
#define FX_SW 240
struct fx_sweep { double start; int dir; uint32_t t0; uint16_t v[FX_SW]; uint32_t t[FX_SW]; int n; };
static void fx_sweep_start(struct fx_sweep *s, double start_deg, int dir, uint32_t t0_ms) { s->start = start_deg; s->dir = dir < 0 ? -1 : 1; s->t0 = t0_ms; s->n = 0; }
static void fx_sweep_add(struct fx_sweep *s, uint16_t v, uint32_t t_ms) { if (s->n < FX_SW) { s->v[s->n] = v; s->t[s->n] = t_ms; s->n++; } }
static double fx_norm(double a) { a = dm_fmod(a, 360.0); return a < 0 ? a + 360.0 : a; }
/* the heading at time t of an even turn from t0 to t1 */
static double fx_sweep_heading(const struct fx_sweep *s, uint32_t t, uint32_t t1)
{
    double f = t1 > s->t0 ? (double)(t - s->t0) / (double)(t1 - s->t0) : 0;
    return fx_norm(s->start + s->dir * 360.0 * f);
}
static int fx_sweep_end(const struct fx_sweep *s, uint32_t t1_ms, double *bearing)
{
    if (s->n < 8 || t1_ms - s->t0 < 5000u) return FX_E_SHORT;
    int n = s->n; double lo = 1e9, hi = -1;
    for (int i = 0; i < n; i++) { if (s->v[i] > hi) hi = s->v[i]; if (s->v[i] < lo) lo = s->v[i]; }
    if (hi - lo < 3.0) return FX_E_FLAT;
    /* the circular mean of the headings, each weighed by how far its reading is over the middle of the range: the
     * centre of the loud lobe (a single loudest reading moves with the noise) */
    double mid = lo + 0.5 * (hi - lo), se = 0, ce = 0;
    for (int i = 0; i < n; i++) {
        double w = s->v[i] - mid; if (w <= 0) continue;
        double sn, cs; dm_sincos(fx_sweep_heading(s, s->t[i], t1_ms) * DM_PI / 180.0, &sn, &cs);
        se += w * sn; ce += w * cs;
    }
    if (se * se + ce * ce < 1e-9) return FX_E_FLAT;
    *bearing = fx_norm(dm_atan2(se, ce) * 180.0 / DM_PI);
    return 0;
}

/* ---------------------------------------------------------------- places */
#define FX_MLAT 111132.954                                     /* metres per degree of latitude (WGS-84, mid)        */
static void fx_enu(double lat0, double lon0, double lat, double lon, double *e, double *nn)
{
    double c = dm_cos((lat0 + lat) * 0.5 * DM_PI / 180.0);
    *e = (lon - lon0) * FX_MLAT * c * 1.00336;                 /* the parallel is 0.34 % longer than the meridian    */
    *nn = (lat - lat0) * FX_MLAT;
}
static void fx_range(double lat1, double lon1, double lat2, double lon2, double *m, double *brg)
{
    double e, n; fx_enu(lat1, lon1, lat2, lon2, &e, &n);
    *m = dm_sqrt(e * e + n * n);
    *brg = fx_norm(dm_atan2(e, n) * 180.0 / DM_PI);
}
struct fx_mark { double lat, lon, bearing; int has_pos; };
/* the least-squares crossing of the marks' bearing lines; *spread = the RMS distance (m) of the point from the lines */
static int fx_cross(const struct fx_mark *m, int n, double *lat, double *lon, double *spread)
{
    int k0 = -1, used = 0;
    double a11 = 0, a12 = 0, a22 = 0, b1 = 0, b2 = 0;
    for (int i = 0; i < n; i++) {
        if (!m[i].has_pos) continue;
        if (k0 < 0) k0 = i;
        double e, nn; fx_enu(m[k0].lat, m[k0].lon, m[i].lat, m[i].lon, &e, &nn);
        double s, c; dm_sincos(m[i].bearing * DM_PI / 180.0, &s, &c);   /* direction (east, north) = (sin, cos)    */
        double p11 = 1 - s * s, p12 = -s * c, p22 = 1 - c * c;
        a11 += p11; a12 += p12; a22 += p22; b1 += p11 * e + p12 * nn; b2 += p12 * e + p22 * nn; used++;
    }
    if (used < 2) return FX_E_FEW;
    double det = a11 * a22 - a12 * a12;
    if (det < 0.25 * used * used * 0.0076) return FX_E_PARALLEL;   /* sin^2 5 degrees: the bearings under 5 apart     */
    double x = (a22 * b1 - a12 * b2) / det, y = (a11 * b2 - a12 * b1) / det, ss = 0;
    for (int i = 0; i < n; i++) {
        if (!m[i].has_pos) continue;
        double e, nn; fx_enu(m[k0].lat, m[k0].lon, m[i].lat, m[i].lon, &e, &nn);
        double s, c; dm_sincos(m[i].bearing * DM_PI / 180.0, &s, &c);
        double dx = x - e, dy = y - nn, along = dx * s + dy * c, perp = dx * c - dy * s;
        if (along < -50.0) return FX_E_BEHIND;                  /* the point is behind this mark                     */
        ss += perp * perp;
    }
    *spread = dm_sqrt(ss / used);
    double c0 = dm_cos(m[k0].lat * DM_PI / 180.0);
    *lat = m[k0].lat + y / FX_MLAT;
    *lon = m[k0].lon + x / (FX_MLAT * c0 * 1.00336);
    return 0;
}
#endif /* FOX_CALC_H */
