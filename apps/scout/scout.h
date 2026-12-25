/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the FT8 message forms of the WSJT-X user guide (standard message "TO FROM GRID / report", "CQ
 * [modifier] FROM GRID") and the Maidenhead locator system; great-circle distance by the haversine formula (R. W.
 * Sinnott, Sky & Telescope 68 (2), 1984). The rest (the hop schedule) has no algorithm source.
 *
 * SCOUT.APP's core: the band list, the hop schedule, the heard-station helpers. Header-only, no libc.
 *   SCOUT.TXT  one entry per line:  MHz  MODE  [dwell_s]  [label]      (# comments)
 *              MODE FT8 (USB-D, decoded: whole 15 s slots), USB-D, FM-D, AM (tuned to that mode, activity only) or
 *              KEEP (the frequency only, the operator's mode stays: SSB, CW; activity only). dwell 15-600 s (default
 *              SCOUT.CFG dwell=); FT8 dwells are rounded to whole slots (at least one). At most SC_MAX entries.
 *              Without SCOUT.TXT: the FT8 dial frequencies of 160-6 m (SC_DEFAULT).
 *   sc_next_action  the schedule: given the time (ms of the UTC day) and what has been captured, when to hop.
 *              An FT8 entry hops when its last slot's capture is complete (14.6 s into the slot), so the next band is
 *              tuned before the next slot starts; an activity entry hops when its dwell has passed.
 *   sc_sender / sc_grid / sc_km   the sending station, its 4-character locator, the distance from us. */
#ifndef SCOUT_H
#define SCOUT_H
#include <stdint.h>
#include "../common/dmath.h"
#include "../common/kvcfg.h"

static const struct kv_key SCOUT_CK[] = {
    { "dwell", 30, 15, 600 },       /* seconds on an entry that names none                                             */
    { "decode", 1, 0, 1 },          /* 1: decode FT8 entries (needs the t2exec heap); 0: activity only everywhere      */
    { "rounds", 0, 0, 99 },         /* stop after this many rounds of the list (0: until STOP)                         */
};
#define SCOUT_NCK ((int)(sizeof SCOUT_CK / sizeof SCOUT_CK[0]))

#define SC_MAX 24
#define SC_FT8  0
#define SC_USBD 1
#define SC_FMD  2
#define SC_AM   3
#define SC_KEEP 4
static const char *const SC_MODE[5] = { "FT8", "USB-D", "FM-D", "AM", "KEEP" };
struct sc_entry {
    uint32_t hz; uint8_t mode; uint16_t dwell_s; char label[12];
    /* what the last visit heard */
    uint32_t visits, last_sod;      /* last_sod: UTC second of the day the last visit ended (+1; 0 = never)            */
    uint16_t s_max, s_avg; int16_t audio_db;     /* S-meter raw (max, mean), audio level dBFS (mean)                   */
    uint16_t heard; int16_t best_snr;            /* FT8: decodes in the last visit, the best SNR                      */
    uint16_t far_km; char far_call[12];          /* the farthest station with a locator                               */
};
static const uint32_t SC_DEFAULT[] = { 1840000, 3573000, 7074000, 10136000, 14074000, 18100000, 21074000, 24915000, 28074000, 50313000 };

static int sc__sp(char c) { return c == ' ' || c == '\t'; }
static int sc__ieq(const char *a, int n, const char *b) { for (int i = 0; i < n; i++) { char x = a[i]; if (x >= 'a' && x <= 'z') x = (char)(x - 32); if (x != b[i]) return 0; } return b[n] == 0; }
/* one SCOUT.TXT line (no line end): 1 entry, 0 blank / comment, -1 not understood */
static int sc_line(const char *l, int len, int def_dwell, struct sc_entry *o)
{
    int i = 0;
    while (i < len && sc__sp(l[i])) i++;
    if (i >= len || l[i] == '#') return 0;
    uint32_t mhz = 0, frac = 0; int ni = 0, nf = 0;
    while (i < len && l[i] >= '0' && l[i] <= '9' && ni < 4) { mhz = mhz * 10 + (uint32_t)(l[i] - '0'); i++; ni++; }
    if (i < len && l[i] == '.') { i++; while (i < len && l[i] >= '0' && l[i] <= '9') { if (nf < 6) { frac = frac * 10 + (uint32_t)(l[i] - '0'); nf++; } i++; } }
    if (!ni || (i < len && !sc__sp(l[i]))) return -1;
    while (nf < 6) { frac *= 10; nf++; }
    uint32_t hz = mhz * 1000000u + frac;
    if (hz < 30000u || hz > 470000000u) return -1;                 /* the range B-ICAT's tune takes                    */
    while (i < len && sc__sp(l[i])) i++;
    int ms = i; while (i < len && !sc__sp(l[i])) i++;
    int mode = -1; for (int m = 0; m < 5; m++) if (sc__ieq(l + ms, i - ms, SC_MODE[m])) mode = m;
    if (mode < 0) return -1;
    while (i < len && sc__sp(l[i])) i++;
    int dw = def_dwell;
    if (i < len && l[i] >= '0' && l[i] <= '9') {
        int v = 0, nd = 0; while (i < len && l[i] >= '0' && l[i] <= '9' && nd < 4) { v = v * 10 + (l[i] - '0'); i++; nd++; }
        if (i < len && !sc__sp(l[i])) return -1;
        if (v < 15 || v > 600) return -1;
        dw = v; while (i < len && sc__sp(l[i])) i++;
    }
    for (unsigned k = 0; k < sizeof *o; k++) ((uint8_t *)o)[k] = 0;
    int k = 0; while (i < len && k < 11) { char c = l[i++]; o->label[k++] = c >= ' ' && c < 127 ? c : '?'; }
    while (k > 0 && o->label[k - 1] == ' ') k--;
    o->label[k] = 0;
    o->hz = hz; o->mode = (uint8_t)mode; o->dwell_s = (uint16_t)dw; o->best_snr = -99;
    return 1;
}
static int sc_slots(const struct sc_entry *e) { int n = (e->dwell_s + 7) / 15; return n < 1 ? 1 : n; }   /* FT8 dwell in slots */

/* ---------------------------------------------------------------- the schedule */
#define SC_SLOT_MS 15000u
#define SC_CAP_MS  14600u            /* an FT8 capture is complete 14.6 s into its slot                               */
struct sc_sched {
    int cur;                         /* the entry tuned now                                                            */
    uint32_t t_in;                   /* ms of day it was tuned (activity dwell counts from here)                       */
    int slots_done, slots_want;      /* FT8: captures completed on this entry, wanted                                  */
    int round;                       /* rounds of the list completed                                                   */
};
#define SC_STAY 0
#define SC_HOP  1
static uint32_t sc__elapsed(uint32_t from, uint32_t now) { return now >= from ? now - from : now + 86400000u - from; }
/* what to do at time now (ms of the UTC day): SC_STAY or SC_HOP to the next entry (sc_hop) */
static int sc_next_action(const struct sc_sched *s, const struct sc_entry *e, int decoding, uint32_t now)
{
    const struct sc_entry *c = &e[s->cur];
    if (c->mode == SC_FT8 && decoding) return s->slots_done >= s->slots_want ? SC_HOP : SC_STAY;
    return sc__elapsed(s->t_in, now) >= (uint32_t)c->dwell_s * 1000u ? SC_HOP : SC_STAY;
}
/* move to the next entry; returns 1 when a round of the list was completed */
static int sc_hop(struct sc_sched *s, const struct sc_entry *e, int n, uint32_t now)
{
    s->cur++; int wrapped = 0;
    if (s->cur >= n) { s->cur = 0; s->round++; wrapped = 1; }
    s->t_in = now; s->slots_done = 0; s->slots_want = sc_slots(&e[s->cur]);
    return wrapped;
}
static void sc_start(struct sc_sched *s, const struct sc_entry *e, uint32_t now) { s->cur = 0; s->round = 0; s->t_in = now; s->slots_done = 0; s->slots_want = sc_slots(&e[0]); }
/* an FT8 capture of slot `slot` may start on this entry only if the entry was tuned before the slot began (+0.3 s
 * for the receiver to settle): a slot heard half on the old band is not decoded */
static int sc_slot_ok(const struct sc_sched *s, uint32_t slot_start_ms)
{
    uint32_t d = sc__elapsed(s->t_in, slot_start_ms);           /* tuned this long before the slot began            */
    return d >= 300u && d < 43200000u;
}

/* ---------------------------------------------------------------- heard stations */
static int sc__isgrid(const char *t, int n)
{
    if (n != 4) return 0;
    if (t[0] < 'A' || t[0] > 'R' || t[1] < 'A' || t[1] > 'R' || t[2] < '0' || t[2] > '9' || t[3] < '0' || t[3] > '9') return 0;
    return !(t[0] == 'R' && t[1] == 'R' && t[2] == '7' && t[3] == '3');
}
/* the message's sending station (into call, 12 bytes) and its locator (into grid, 5 bytes, "" if none); 0 / -1 */
static int sc_sender(const char *msg, char *call, char *grid)
{
    const char *tk[8]; int tn[8], n = 0;
    for (const char *p = msg; *p && n < 8; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        tk[n] = p; while (*p && *p != ' ') p++; tn[n] = (int)(p - tk[n]); n++;
    }
    call[0] = grid[0] = 0;
    if (n < 2) return -1;
    int g = sc__isgrid(tk[n - 1], tn[n - 1]);
    int ci = (tn[0] == 2 && tk[0][0] == 'C' && tk[0][1] == 'Q') ? (g ? n - 2 : n - 1) : 1;
    if (ci < 1 || ci >= n || (g && ci == n - 1)) return -1;
    const char *c = tk[ci]; int cn = tn[ci];
    if (cn >= 2 && c[0] == '<') { c++; cn -= 2; }                     /* a hashed call shown as <K1ABC>                 */
    if (cn < 3 || cn > 11) return -1;
    int dig = 0; for (int i = 0; i < cn; i++) { char x = c[i]; if (x >= '0' && x <= '9') dig = 1; else if (!((x >= 'A' && x <= 'Z') || x == '/')) return -1; }
    if (!dig) return -1;
    for (int i = 0; i < cn; i++) call[i] = c[i];
    call[cn] = 0;
    if (g) { for (int i = 0; i < 4; i++) grid[i] = tk[n - 1][i]; grid[4] = 0; }
    return 0;
}
/* the centre of a 4- or 6-character locator, degrees; 0 / -1 */
static int sc_loc(const char *g, double *lat, double *lon)
{
    int n = 0; while (g[n] && g[n] != ' ' && n < 7) n++;
    if (n != 4 && n != 6) return -1;
    char c[6]; for (int i = 0; i < n; i++) { c[i] = g[i]; if (c[i] >= 'a' && c[i] <= 'z') c[i] = (char)(c[i] - 32); }
    if (c[0] < 'A' || c[0] > 'R' || c[1] < 'A' || c[1] > 'R' || c[2] < '0' || c[2] > '9' || c[3] < '0' || c[3] > '9') return -1;
    double lo = (c[0] - 'A') * 20.0 + (c[2] - '0') * 2.0 - 180.0, la = (c[1] - 'A') * 10.0 + (c[3] - '0') - 90.0, w = 2.0, h = 1.0;
    if (n == 6) { if (c[4] < 'A' || c[4] > 'X' || c[5] < 'A' || c[5] > 'X') return -1; lo += (c[4] - 'A') * (2.0 / 24); la += (c[5] - 'A') / 24.0; w = 2.0 / 24; h = 1.0 / 24; }
    *lon = lo + w / 2; *lat = la + h / 2;
    return 0;
}
/* great-circle distance, km (mean earth radius 6371 km) */
static double sc_km(double la1, double lo1, double la2, double lo2)
{
    const double r = DM_PI / 180.0;
    double s1 = dm_sin((la2 - la1) * r * 0.5), s2 = dm_sin((lo2 - lo1) * r * 0.5);
    double a = s1 * s1 + dm_cos(la1 * r) * dm_cos(la2 * r) * s2 * s2;
    return 2.0 * 6371.0 * dm_atan2(dm_sqrt(a), dm_sqrt(1.0 - a));
}
#endif /* SCOUT_H */
