/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_look.c - look angles (sgp4.h sgp4_look_ut1) and passes (satpass.h sp_next) against an independent reference:
 * skyfield's own frame chain (test/gen_look_ref.py -> data/look_ref.csv, data/pass_ref.csv; committed). skyfield runs
 * python-sgp4 in its "improved" opsmode, so this test propagates with opsmode 'i' (t_sgp4.c checks 'a' on the vectors).
 *   t_look [DATA_DIR]
 * Pass: azimuth and elevation within 0.01 degrees (with skyfield's UT1 - UTC), 0.06 degrees with UT1 taken as UTC
 * (what SAT.APP does), range within 0.05 km, the derivative of the range within 0.2 m/s; every rise and set skyfield finds for a pass
 * that gets above 1.5 degrees is found within 2 s, its highest elevation within 0.05 degrees; no extra pass above 1.5. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../satpass.h"

static int fails;
#define FAIL(...) do { if (fails < 40) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } fails++; } while (0)

struct st { const char *name; double lat, lon, alt; } ST[] = {
    { "boulder", 40.015, -105.2705, 1.62 }, { "capetown", -33.9249, 18.4241, 0.0 },
    { "fairbanks", 64.8378, -147.7164, 0.14 }, { "quito", -0.1807, -78.4678, 2.85 } };
#define NST 4
struct sat { char id[6]; int seen; struct sgp4 s; } SAT[48]; static int nsat;

static void load_tles(const char *dir)
{
    char p[512], l[256], l1[130] = ""; snprintf(p, sizeof p, "%s/SGP4-VER.TLE", dir);
    FILE *f = fopen(p, "r"); if (!f) { FAIL("no %s", p); exit(1); }
    while (fgets(l, sizeof l, f)) {
        if (l[0] == '1' && l[1] == ' ') { memcpy(l1, l, 69); l1[69] = 0; continue; }
        if (l[0] != '2' || l[1] != ' ' || !l1[0]) continue;
        int dup = 0; for (int i = 0; i < nsat; i++) if (!memcmp(SAT[i].id, l + 2, 5)) dup = 1;
        if (dup || nsat >= 46) continue;
        struct sgp4_tle t; l[69] = 0;
        if (sgp4_tle_parse(l1, l, &t, 0)) continue;
        memcpy(SAT[nsat].id, l + 2, 5); SAT[nsat].id[5] = 0;
        sgp4_init(&SAT[nsat].s, &t, 'i'); nsat++;
    }
    fclose(f);
    struct sgp4_tle t;                                             /* the ISS example of the generator            */
    sgp4_tle_parse("1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927",
                   "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537", &t, 1);
    strcpy(SAT[nsat].id, "25544"); sgp4_init(&SAT[nsat].s, &t, 'i'); nsat++;
}
static struct sgp4 *find(const char *id) { for (int i = 0; i < nsat; i++) if (!strcmp(SAT[i].id, id)) return &SAT[i].s; return 0; }
static const struct st *station(const char *n) { for (int i = 0; i < NST; i++) if (!strcmp(ST[i].name, n)) return &ST[i]; return 0; }
static double adiff(double a, double b) { double d = fmod(fabs(a - b), 360.0); return d > 180 ? 360 - d : d; }

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "data";
    load_tles(dir);
    char p[512], l[256]; snprintf(p, sizeof p, "%s/look_ref.csv", dir);
    FILE *f = fopen(p, "r"); if (!f) { FAIL("no %s", p); return 1; }
    int n = 0, nup = 0; double w_az = 0, w_el = 0, w_az0 = 0, w_el0 = 0, w_r = 0, w_rr = 0, w_rn = 0;
    while (fgets(l, sizeof l, f)) {
        if (l[0] == '#') continue;
        char id[8], sn[16]; double jd, dut1, az, el, rg, rr;
        if (sscanf(l, "%5[^,],%15[^,],%lf,%lf,%lf,%lf,%lf,%lf", id, sn, &jd, &dut1, &az, &el, &rg, &rr) != 8) continue;
        struct sgp4 *s = find(id); const struct st *t = station(sn);
        for (int i = 0; i < nsat; i++) if (!strcmp(SAT[i].id, id)) SAT[i].seen = 1;
        if (!s || !t) { FAIL("unknown %s %s", id, sn); continue; }
        struct sgp4_station q; sgp4_station_set(&q, t->lat, t->lon, t->alt);
        struct sgp4_look k, k0;
        if (sgp4_look_ut1(s, jd, dut1, &q, &k) || sgp4_look_at(s, jd, &q, &k0)) { FAIL("%s %.5f: propagator error", id, jd); continue; }
        double daz = el < 89.0 ? adiff(k.az, az) * cos(el * M_PI / 180) : 0, del = fabs(k.el - el);    /* azimuth on the sky */
        double daz0 = el < 89.0 ? adiff(k0.az, az) * cos(el * M_PI / 180) : 0, del0 = fabs(k0.el - el);
        w_az = fmax(w_az, daz); w_el = fmax(w_el, del); w_r = fmax(w_r, fabs(k.range_km - rg)); w_rr = fmax(w_rr, fabs(k.rate_kms - rr));
        if (el > 0) { w_az0 = fmax(w_az0, daz0); w_el0 = fmax(w_el0, del0); nup++; }
        if (daz > 0.01 || del > 0.01) FAIL("%s %s %.6f: az %.4f/%.4f el %.4f/%.4f", id, sn, jd, k.az, az, k.el, el);
        if (el > 0 && (daz0 > 0.06 || del0 > 0.06)) FAIL("%s %s %.6f (UT1 = UTC): az %.4f/%.4f el %.4f/%.4f", id, sn, jd, k0.az, az, k0.el, el);
        if (fabs(k.range_km - rg) > 0.05) FAIL("%s %s %.6f: range %.3f/%.3f", id, sn, jd, k.range_km, rg);
        /* SGP4's velocity is its own analytic expression, not exactly the derivative of its position (metres per
         * second apart for some orbits): the frame math is checked on the derivative of our own range, the analytic
         * rate (what SAT.APP's Doppler uses) to 0.03 km/s (13 Hz at 145 MHz) */
        struct sgp4_look ka, kb; sgp4_look_ut1(s, jd - 0.5 / 86400, dut1, &q, &ka); sgp4_look_ut1(s, jd + 0.5 / 86400, dut1, &q, &kb);
        double nrate = kb.range_km - ka.range_km;
        w_rn = fmax(w_rn, fabs(nrate - rr));
        if (fabs(nrate - rr) > 0.0002) FAIL("%s %s %.6f: d(range)/dt %.5f/%.5f", id, sn, jd, nrate, rr);
        if (fabs(k.rate_kms - rr) > 0.03) FAIL("%s %s %.6f: rate %.5f/%.5f", id, sn, jd, k.rate_kms, rr);
        n++;
    }
    fclose(f);
    printf("look: %d rows (%d above the horizon): worst az %.5f el %.5f deg; UT1=UTC above the horizon az %.4f el %.4f deg; "
           "range %.4f km, rate %.2f m/s (analytic) %.3f m/s (derivative)\n", n, nup, w_az, w_el, w_az0, w_el0, w_r, w_rr * 1000, w_rn * 1000);

    /* passes: per satellite and station, skyfield's rise / culminate / set from the epoch over 2 days */
    snprintf(p, sizeof p, "%s/pass_ref.csv", dir);
    f = fopen(p, "r"); if (!f) { FAIL("no %s", p); return 1; }
    struct ev { char id[8], sn[16]; int kind; double jd, el; } *E = calloc(4000, sizeof *E); int ne = 0;
    while (fgets(l, sizeof l, f) && ne < 4000) {
        if (l[0] == '#') continue;
        struct ev *e = &E[ne];
        if (sscanf(l, "%5[^,],%15[^,],%d,%lf,%lf", e->id, e->sn, &e->kind, &e->jd, &e->el) == 5) ne++;
    }
    fclose(f);
    int npass = 0; double w_aos = 0, w_los = 0, w_max = 0;
    for (int i = 0; i < nsat; i++) for (int j = 0; j < NST; j++) {
        if (!SAT[i].seen) continue;                                /* only the generator's satellites             */
        struct sgp4 *s = &SAT[i].s; struct sgp4_station q; sgp4_station_set(&q, ST[j].lat, ST[j].lon, ST[j].alt);
        double from = s->jdepoch, to = s->jdepoch + 2.0;
        /* skyfield's passes: rise .. culmination(s) .. set; a pass already on at the epoch is skipped (its set moves the
         * start), one still on at the end is not listed */
        struct rp { double aos, los, maxel; int hit; } R[64]; int nr = 0; double rise = -1, top = -90;
        for (int m = 0; m < ne; m++) {
            if (strcmp(E[m].id, SAT[i].id) || strcmp(E[m].sn, ST[j].name)) continue;
            if (E[m].kind == 0) { rise = E[m].jd; top = -90; }
            else if (E[m].kind == 1) { if (E[m].el > top) top = E[m].el; }
            else if (rise < 0) from = E[m].jd + 1.0 / 86400;
            else if (nr < 64) { R[nr].aos = rise; R[nr].los = E[m].jd; R[nr].maxel = top; R[nr].hit = 0; nr++; rise = -1; }
        }
        if (rise > 0 && nr < 64) { R[nr].aos = rise; R[nr].los = -1; R[nr].maxel = top; R[nr].hit = 0; nr++; }   /* open at the end */
        { int dec = 0; double r[3], v[3]; for (double u = from; u <= to; u += 900.0 / 86400) if (sgp4_run(s, (u - s->jdepoch) * 1440.0, r, v)) dec = 1;
          if (dec) { if (j == 0) printf("note: %s decays within the 2 days: no pass check\n", SAT[i].id); continue; } }
        double t = from; struct sat_pass P;
        for (int guard = 0; guard < 200; guard++) {
            int r = sp_next(s, &q, t, to, 1.0, &P);
            if (r != 1) { if (r < 0) FAIL("%s %s: propagator error %d", SAT[i].id, ST[j].name, r); break; }
            if (P.flags & SP_UP_ALL) break;                        /* runs past the end: not in skyfield's list   */
            int k = -1; for (int m = 0; m < nr; m++) if (fabs(R[m].aos - P.aos) * 86400 < 30) k = m;
            if (k < 0) { if (P.maxel > 1.5) FAIL("%s %s: extra pass at %.5f max %.2f", SAT[i].id, ST[j].name, P.aos, P.maxel); }
            else {
                if (R[k].los < 0) { R[k].hit = 1; t = P.los + 1.0 / 86400; continue; }     /* skyfield's list ends inside it */
                double da = fabs(P.aos - R[k].aos) * 86400, dl = fabs(P.los - R[k].los) * 86400, dm = fabs(P.maxel - R[k].maxel);
                w_aos = fmax(w_aos, da); w_los = fmax(w_los, dl); w_max = fmax(w_max, dm); R[k].hit = 1; npass++;
                if (da > 2 || dl > 2 || dm > 0.05)
                    FAIL("%s %s: AOS %+.1f s LOS %+.1f s max %.3f/%.3f", SAT[i].id, ST[j].name, (P.aos - R[k].aos) * 86400,
                         (P.los - R[k].los) * 86400, P.maxel, R[k].maxel);
            }
            t = P.los + 1.0 / 86400;
        }
        for (int m = 0; m < nr; m++) if (!R[m].hit && R[m].maxel > 1.5) FAIL("%s %s: pass at %.5f (max %.2f) not found", SAT[i].id, ST[j].name, R[m].aos, R[m].maxel);
    }
    printf("passes: %d checked: worst AOS %.2f s, LOS %.2f s, highest elevation %.4f deg\n", npass, w_aos, w_los, w_max);
    printf(fails ? "t_look: %d FAILED\n" : "t_look: ALL PASS\n", fails);
    return fails != 0;
}
