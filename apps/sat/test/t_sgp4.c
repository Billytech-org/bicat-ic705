/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_sgp4.c - apps/common/sgp4.h against the published verification set of Vallado et al., "Revisiting Spacetrack
 * Report #3", AIAA 2006-6753 (CelesTrak, AIAA-2006-6753.zip: sgp4/mat/SGP4-VER.TLE and the reference states
 * sgp4/mat/tmatverDec2015.out, copied unchanged to test/data/).
 *   t_sgp4 [DATA_DIR] [opsmode a|i]
 * Every reference state (position km, velocity km/s at minutes from the epoch) is propagated and compared. Where the
 * reference stops before the case's stop time (decay, the error-code cases) the next step must give an error here.
 * Two quirks of that MATLAB run are handled, not hidden: case 33334 (Vallado: "try and check error code 2") prints the
 * state left over from the case before (33333 at 20 min) because its initialisation failed - such a stale row must be
 * an error here too; and the file ends in one overlong line of joined states after the stop time, which is skipped.
 * Pass: every state within 1 mm and 1e-9 km/s (1 um/s); prints the worst. Also the TLE parser's checksum and field
 * checks on hand-made bad lines. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/sgp4.h"

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

struct tcase { char l1[130], l2[200]; double start, stop, step; };
static struct tcase TC[64]; static int ntc;

static void read_tle(const char *path)
{
    FILE *f = fopen(path, "r"); if (!f) { FAIL("cannot open %s", path); exit(1); }
    char l[256], l1[130] = "";
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (l[0] == '1' && l[1] == ' ') strcpy(l1, l);
        else if (l[0] == '2' && l[1] == ' ' && l1[0]) {
            struct tcase *t = &TC[ntc++];
            strcpy(t->l1, l1); strcpy(t->l2, l);
            if (sscanf(l + 69, "%lf %lf %lf", &t->start, &t->stop, &t->step) != 3) FAIL("no start/stop/step: %s", l);
            l1[0] = 0;
        }
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "data";
    char ops = argc > 2 ? argv[2][0] : 'a';
    char p[512];
    snprintf(p, sizeof p, "%s/SGP4-VER.TLE", dir); read_tle(p);
    snprintf(p, sizeof p, "%s/tmatverDec2015.out", dir);
    FILE *f = fopen(p, "r"); if (!f) { FAIL("cannot open %s", p); return 1; }
    static char l[8192], prev_row[256], last_row[256]; int ci = -1, nstate = 0, ncase = 0, nerr_ok = 0; struct sgp4 S; struct sgp4_tle T;
    double worst_r = 0, worst_v = 0, last_t = 0; int worst_sat = 0; double worst_t = 0;
    int inited = 0;
    /* the case just finished: when its reference ended before the stop time, the propagator must refuse the next step */
#define CLOSE_CASE() do { if (ci >= 0 && inited) { const struct tcase *c = &TC[ci]; \
        if (last_t + c->step < c->stop - 1e-9 || (last_t < c->stop - 1e-9 && last_t + c->step > c->stop)) { \
            double r[3], v[3], nt = last_t + c->step > c->stop ? c->stop : last_t + c->step; \
            if (sgp4_run(&S, nt, r, v) == 0) FAIL("sat %u: reference stops at %.1f min, propagator still runs at %.1f", T.norad, last_t, nt); \
            else nerr_ok++; } } } while (0)
    while (fgets(l, sizeof l, f)) {
        unsigned sat;
        if (strstr(l, "xx")) {
            CLOSE_CASE();
            strcpy(prev_row, last_row);
            if (sscanf(l, "%u", &sat) != 1) { FAIL("header %s", l); continue; }
            ci++;                                              /* the reference lists the cases in the file's order     */
            if (ci >= ntc) { FAIL("more reference cases than TLEs"); break; }
            int e = sgp4_tle_parse(TC[ci].l1, TC[ci].l2, &T, 0);
            if (e || T.norad != sat) { FAIL("case %d: parse %d norad %u want %u", ci, e, T.norad, sat); inited = 0; continue; }
            e = sgp4_init(&S, &T, ops);
            inited = 1; ncase++;
            if (e) printf("note: sat %u init error %d\n", sat, e);
            continue;
        }
        double t, rr[3], vv[3];
        if (strlen(l) > 250) { printf("note: skipped an overlong line (%zu characters) after case %u\n", strlen(l), T.norad); continue; }
        if (sscanf(l, "%lf %lf %lf %lf %lf %lf %lf", &t, &rr[0], &rr[1], &rr[2], &vv[0], &vv[1], &vv[2]) != 7 || !inited) continue;
        double r[3], v[3];
        int e = sgp4_run(&S, t, r, v);
        { char row[256]; snprintf(row, sizeof row, "%.60s", l + 17); strcpy(last_row, row);
          if (prev_row[0] && !strcmp(row, prev_row)) {                 /* the stale row of a failed initialisation */
              if (e) nerr_ok++; else FAIL("sat %u t %.3f: stale reference row (init failed there), propagator runs", T.norad, t);
              inited = 0; continue; } }
        if (e && e != SGP4_E_DECAY) { FAIL("sat %u t %.3f: error %d, the reference has a state", T.norad, t, e); continue; }
        double dr = 0, dv = 0;
        for (int k = 0; k < 3; k++) { dr = fmax(dr, fabs(r[k] - rr[k])); dv = fmax(dv, fabs(v[k] - vv[k])); }
        if (dr > worst_r) { worst_r = dr; worst_sat = (int)T.norad; worst_t = t; }
        if (dv > worst_v) worst_v = dv;
        if (dr > 1e-6 || dv > 1e-9) FAIL("sat %u t %.3f: |dr| %.3g km |dv| %.3g km/s", T.norad, t, dr, dv);
        nstate++; last_t = t;
    }
    CLOSE_CASE();
    fclose(f);
    printf("opsmode %c: %d cases, %d states, worst position %.3g mm (sat %d at %.1f min), worst velocity %.3g mm/s, "
           "%d reference stops matched by a propagator error\n", ops, ncase, nstate, worst_r * 1e6, worst_sat, worst_t, worst_v * 1e6, nerr_ok);
    if (ncase != ntc) FAIL("%d cases in the reference, %d TLEs", ncase, ntc);

    /* ---- the parser: checksums, columns, Alpha-5, the exponent fields */
    {
        const char *a = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
        const char *b = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";
        struct sgp4_tle t;
        if (sgp4_tle_parse(a, b, &t, 1)) FAIL("ISS example (Space-Track's) refused");
        else {
            if (t.norad != 25544 || t.epyr != 2008 || fabs(t.epday - 264.51782528) > 1e-9) FAIL("ISS header fields");
            if (fabs(t.bstar + 0.11606e-4) > 1e-15 || fabs(t.ndot + 0.00002182) > 1e-15 || t.nddot != 0) FAIL("ISS drag fields %g %g", t.bstar, t.ndot);
            if (fabs(t.ecc - 0.0006703) > 1e-12 || fabs(t.no - 15.72125391) > 1e-9 || t.revnum != 56353) FAIL("ISS line 2 fields");
            if (fabs(t.jdepoch - 2454730.01782528) > 1e-8) FAIL("ISS epoch JD %.8f", t.jdepoch);
        }
        char bad[80]; strcpy(bad, a); bad[68] = '8';
        if (sgp4_tle_parse(bad, b, &t, 1) != SGP4_E_CSUM) FAIL("checksum not checked");
        if (sgp4_tle_parse(bad, b, &t, 0) != 0) FAIL("checksum off still refuses");
        strcpy(bad, b); bad[2] = '3';
        if (sgp4_tle_parse(a, bad, &t, 0) != SGP4_E_FORMAT) FAIL("lines of two satellites taken");
        strcpy(bad, b); bad[57] = 'x';
        if (sgp4_tle_parse(a, bad, &t, 0) != SGP4_E_FORMAT) FAIL("letter in mean motion taken");
        if (sgp4_tle_parse(a, "2 25544  51.6416", &t, 0) != SGP4_E_FORMAT) FAIL("short line taken");
        char al[80], bl[80]; strcpy(al, a); strcpy(bl, b); al[2] = bl[2] = 'B';        /* Alpha-5 B5544 = 115544      */
        if (sgp4_tle_parse(al, bl, &t, 0) || t.norad != 115544) FAIL("Alpha-5 %u", t.norad);
        strcpy(al, a); memcpy(al + 53, "+12345+2", 8);
        if (sgp4_tle_parse(al, b, &t, 0) || fabs(t.bstar - 12.345) > 1e-12) FAIL("bstar exponent + %g", t.bstar);
    }
    /* ---- GMST against Vallado 2013 example 3-5: 1992 August 20 12:14 UT1 -> 152.578788 deg */
    {
        double g = sgp4_gmst(sgp4_jday(1992, 8, 20, 12, 14, 0)) / SGP4_DEG;
        if (fabs(g - 152.578788) > 1e-5) FAIL("GMST %.6f", g);
    }
    printf(fails ? "t_sgp4: %d FAILED\n" : "t_sgp4: ALL PASS\n", fails);
    return fails != 0;
}
