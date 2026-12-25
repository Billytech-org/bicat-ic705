/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_foxcalc.c - FOX.APP's arithmetic (foxcalc.h): the reading ring and its peak hold, the bearing of the loudest point
 * of a turn (SWEEP), distance and bearing between two places, and where bearings marked from several places cross.
 * The fox is a made-up transmitter; the hound's antenna a cardioid-like pattern with noise. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../foxcalc.h"

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)
static double adiff(double a, double b) { double d = fmod(fabs(a - b), 360.0); return d > 180 ? 360 - d : d; }

int main(void)
{
    srand(705);
    /* ---- the ring: newest last, the peak of the last N seconds, min and max of the run */
    struct fx_ring R; fx_ring_init(&R);
    for (int i = 0; i < 500; i++) fx_ring_add(&R, (uint16_t)(i % 100 == 37 ? 900 : 300 + i % 7), (uint32_t)i);
    if (R.n != FX_RING) FAIL("ring count %d", R.n);
    if (fx_ring_at(&R, 0) != 300 + 499 % 7) FAIL("newest %u", fx_ring_at(&R, 0));
    if (fx_peak(&R, 5) != 300 + 6) FAIL("peak of 5 s %u", fx_peak(&R, 5));
    if (fx_peak(&R, 70) != 900) FAIL("peak of 70 s %u", fx_peak(&R, 70));   /* 437 is 62 s back                      */
    if (R.max != 900 || R.min != 300) FAIL("run min %u max %u", R.min, R.max);

    /* ---- SWEEP: a turn of 360 degrees clockwise from 30 deg in 40 s; the fox at 250 deg */
    for (int trial = 0; trial < 50; trial++) {
        double fox = rand() % 360, start = rand() % 360, secs = 20 + rand() % 60;
        int dir = trial & 1 ? -1 : 1;
        struct fx_sweep S; fx_sweep_start(&S, start, dir, 0);
        for (int t = 0; t <= (int)secs; t++) {
            double hdg = start + dir * 360.0 * t / secs, off = adiff(hdg, fox) * M_PI / 180;
            double lvl = 500 + 300 * (0.5 + 0.5 * cos(off)) + (rand() % 41 - 20);      /* +-20 raw of noise         */
            fx_sweep_add(&S, (uint16_t)lvl, (uint32_t)t * 1000u);
        }
        double b; int q = fx_sweep_end(&S, (uint32_t)(secs * 1000), &b);
        if (q != 0) { FAIL("sweep %d: refused %d", trial, q); continue; }
        if (adiff(b, fox) > 12) FAIL("sweep %d (dir %d): bearing %.1f, fox at %.0f", trial, dir, b, fox);
    }
    { struct fx_sweep S; fx_sweep_start(&S, 0, 1, 0); fx_sweep_add(&S, 400, 0); fx_sweep_add(&S, 400, 1000);
      double b; if (fx_sweep_end(&S, 2000, &b) != FX_E_SHORT) FAIL("a 2 s sweep was taken"); }
    { struct fx_sweep S; fx_sweep_start(&S, 0, 1, 0); for (int t = 0; t < 30; t++) fx_sweep_add(&S, 400, (uint32_t)t * 1000u);
      double b; if (fx_sweep_end(&S, 30000, &b) != FX_E_FLAT) FAIL("a flat sweep gave a bearing"); }

    /* ---- distance and bearing (equirectangular near, checked against a spherical-earth hand value) */
    { double d, brg; fx_range(34.0, -86.0, 34.0 + 1.0 / 60, -86.0, &d, &brg);           /* 1 arc minute north = 1,852 m */
      if (fabs(d - 1853.2) > 3 || adiff(brg, 0) > 0.01) FAIL("north: %.1f m %.2f deg", d, brg);
      fx_range(34.0, -86.0, 34.0, -86.0 + 0.01, &d, &brg);
      if (fabs(d - 922.0) > 3 || adiff(brg, 90) > 0.01) FAIL("east: %.1f m %.2f deg", d, brg); }

    /* ---- crossing: the fox at a place, bearings from 2-4 places with +-3 degrees of error */
    int nbad = 0; double worst = 0;
    for (int trial = 0; trial < 200; trial++) {
        double flat = 34.7 + (rand() % 1000) / 1e5, flon = -86.6 + (rand() % 1000) / 1e5;
        int nm = 2 + rand() % 3; struct fx_mark M[4];
        for (int k = 0; k < nm; k++) {
            double sep = nm == 2 ? 90 : 360.0 / nm;                 /* two marks: across, not on one line       */
            double ang = (k * sep + rand() % 40 - 20) * M_PI / 180, r = 400 + rand() % 800;   /* 400-1200 m away  */
            M[k].lat = flat + r * cos(ang) / 111320.0; M[k].lon = flon + r * sin(ang) / (111320.0 * cos(flat * M_PI / 180));
            double d, brg; fx_range(M[k].lat, M[k].lon, flat, flon, &d, &brg);
            M[k].bearing = brg + (rand() % 61 - 30) / 10.0; M[k].has_pos = 1;
        }
        double la, lo, spread; int r = fx_cross(M, nm, &la, &lo, &spread);
        if (r != 0) { FAIL("trial %d: crossing refused %d", trial, r); continue; }
        double d, brg; fx_range(la, lo, flat, flon, &d, &brg);
        if (d > worst) worst = d;
        if (d > 150) nbad++;
    }
    printf("crossing: worst %.0f m from the fox over 200 trials (marks 400-1200 m away, +-3 deg), %d over 150 m\n", worst, nbad);
    if (nbad > 6) FAIL("%d crossings more than 150 m off", nbad);
    /* parallel bearings: no crossing; marks without a position are skipped */
    { struct fx_mark M[2] = { { 34.7, -86.6, 45, 1 }, { 34.701, -86.6, 45, 1 } }; double a, b, c;
      if (fx_cross(M, 2, &a, &b, &c) != FX_E_PARALLEL) FAIL("parallel bearings crossed"); }
    { struct fx_mark M[3] = { { 34.7, -86.6, 45, 1 }, { 0, 0, 120, 0 }, { 34.7, -86.59, 315, 1 } }; double a, b, c;
      if (fx_cross(M, 3, &a, &b, &c) != 0) FAIL("2 marks with a position and one without: refused"); }
    /* behind: the lines cross behind both marks (bearings pointing away from each other) */
    { struct fx_mark M[2] = { { 34.7, -86.6, 225, 1 }, { 34.7, -86.59, 135, 1 } }; double a, b, c;
      if (fx_cross(M, 2, &a, &b, &c) != FX_E_BEHIND) FAIL("a crossing behind the marks was taken"); }
    printf(fails ? "t_foxcalc: %d FAILED\n" : "t_foxcalc: ALL PASS\n", fails);
    return fails != 0;
}
