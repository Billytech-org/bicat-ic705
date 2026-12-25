/* potalog.h - POTA.APP's log (Parks and Summits on the Air): activator and hunter / chaser contacts, dupes, the
 * 10-contact (park) and 4-station (summit) counters, the activation kept in POTA.CFG, FT / JS8 contacts picked up from
 * B-ICAT's QSO log, and the export of one ADIF file per park or summit and UTC day
 * (docs/superpowers/specs/2026-12-24-eight-features-design.md feature 8; SOTA: docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md
 * G26). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: ADIF 3.1.4 (adif.org: the ADI format, the Band enumeration, MODE / SUBMODE, MY_SIG / MY_SIG_INFO /
 * SIG / SIG_INFO, MY_POTA_REF / POTA_REF, APP_ fields); POTA's rules (docs.pota.app: 10 contacts per park and UTC day
 * for a valid activation; one log per park and day; a station may be worked again on another band or mode - the modes
 * being CW, phone and data). Nothing of POTA's park list is shipped: the user types the reference (owner decision D15).
 * SOTA (ADIF 3.1.4 SOTA_REF / MY_SOTA_REF; SOTA General Rules, sota.org.uk: a summit reference is association /
 * region-number, like W4C/CM-001; an activation earns the summit's points with at least 4 QSOs with different stations;
 * a chaser scores a summit once per UTC day, whatever the band or mode). No summit list is shipped either. An
 * activation may be one summit, one or two parks, or one summit with one or two parks (each counted by its own rule).
 *
 * Files (B-ICAT's file service; the runtime allows one folder level under LOGS and names of 12 characters at most):
 *   LOGS\POTALOG.ADI   every POTA contact, appended as it is logged (the master log; read back for the day at start)
 *   LOGS\ICAPQSO.ADI   B-ICAT's QSO log, written by the FT apps (autoseq.h); only read here (the FT apps do not change)
 *   POTA.CFG           active=US-1234[,US-5678] and start=YYYYMMDD HHMMSS of the activation in progress
 *   LOGS\Pyymmddx.ADI  the export: one file per park and UTC day (x = A, B, ... per day); LOGS\POTAEXP.TXT lists
 *                      each with the name POTA's uploader suggests (<call>@<park>-<yyyymmdd>.adi): rename on the PC
 *   LOGS\Syymmddx.ADI  the same per summit and UTC day (SOTA's database takes the ADIF file as it is)
 * The day in memory: at most PL_NREC contacts (today's, read back from POTALOG.ADI, plus those of this session).
 * Dupes: activator - the same call, band, mode group and UTC day at a park this contact is for (a two-fer QSO counts at
 * both parks); hunter - the same park (theirs), band and UTC day; chaser - the same summit and UTC day (any band). On a
 * summit the counter counts different stations (portable suffixes ignored), so a station worked again on another
 * band is logged and counts for a park of the activation, not for the summit. A dupe is logged and exported (marked
 * APP_BICAT_DUPE), but not counted. Times are the radio's clock (UTC, as autoseq.h logs them).
 * Hooks (host tests override): PL_OPEN PL_READ PL_WRITE PL_CLOSE. */
#ifndef POTALOG_H
#define POTALOG_H
#include <stdint.h>
#include "../common/adifrd.h"

#if defined(__arm__)
#define PL_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define PL_FN static __attribute__((unused))
#endif
#ifndef PL_OPEN
#define PL_OPEN(n, m)      icap_open(n, m)
#define PL_READ(f, b, n)   icap_read(f, b, n)
#define PL_WRITE(f, b, n)  icap_write(f, b, n)
#define PL_CLOSE(f)        icap_close(f)
#endif
#define PL_O_APPEND 0x41                       /* ICAP_O_WRITE | BICAT_O_APPEND (API 10)                              */
#define PL_LOG    "LOGS\\POTALOG.ADI"
#define PL_FT     "LOGS\\ICAPQSO.ADI"
#define PL_EXPIDX "LOGS\\POTAEXP.TXT"
#define PL_CFG    "POTA.CFG"
#ifndef PL_NREC
#define PL_NREC 600
#endif
#define PL_NPARK 16                            /* parks of the day (bit mask per contact)                            */
#define PL_NEXP  32                            /* park-days one export writes                                         */
#define PL_NSEEN 400                           /* FT contacts already taken (pick-up)                                 */
#define PL_VALID 10                            /* contacts per park and UTC day for a valid activation               */
#define PL_VALID_SOTA 4                        /* different stations on a summit for its points                       */
#define PL_REFLEN 12
#define PL_NREF 3                              /* references of one activation: a summit and two parks at most        */
enum { PL_ACT = 1, PL_HUNT = 2 };
enum { PL_POTA = 1, PL_SOTA = 2 };             /* the program of a reference                                         */
enum { PL_SRC_MAN = 0, PL_SRC_FT = 1 };
enum { PL_CW = 1, PL_PH = 2, PL_DG = 3 };      /* POTA's mode groups                                                  */
#define PL_E_FULL (-13)                        /* = ICAP_E_FULL: the card is full                                     */
#define PL_E_LIST (-20)                        /* the day's list is full                                              */
#define PL_E_CALL (-21)
#define PL_E_PARK (-22)
#define PL_E_IO   (-3)

struct pl_qso {
    char call[12], ref[PL_REFLEN], grid[7], st[3];   /* ref: their park (park to park, hunter); st: their state      */
    char mode[13], sub[8], rs[5], rr[5];
    uint32_t date, time, khz;                        /* YYYYMMDD, HHMMSS, kHz                                         */
    uint16_t pk;                                     /* our parks (bits into potalog.parks), activator only           */
    uint8_t band, kind, src, dupe;
};
struct potalog {
    struct pl_qso *q; int nq, maxq;
    char parks[PL_NPARK][PL_REFLEN]; int npark;
    char me[12], op[12], grid[7];
    int active, nact; uint16_t amask; uint32_t act_date, act_time;
    char why[40];
};
struct pl_exp { char park[PL_REFLEN], file[18], longname[44]; uint32_t date; int n, valid, err, kind; uint32_t seen[PL_VALID_SOTA]; };

/* ---------------------------------------------------------------- small text helpers */
static __attribute__((unused)) int pl__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static __attribute__((unused)) int pl__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static __attribute__((unused)) char *pl__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static __attribute__((unused)) void pl__cpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static __attribute__((unused)) char *pl__pu(char *p, uint32_t v, int w)   /* v in at least w digits                    */
{
    char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n < w) t[n++] = '0';
    while (n) *p++ = t[--n];
    *p = 0; return p;
}
static __attribute__((unused)) uint32_t pl__num(const char *s, int *ok)   /* digits only                               */
{
    uint32_t v = 0; int d = 0; while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s++ - '0'); d++; }
    if (ok) *ok = d > 0 && !*s;
    return v;
}
static __attribute__((unused)) void pl__upper(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }

/* ---------------------------------------------------------------- bands (ADIF 3.1.4 Band enumeration, kHz) */
static const struct { const char *name; uint32_t lo, hi; } PL_BANDS[] = {
    { "", 0, 0 }, { "2190m", 135, 138 }, { "630m", 472, 479 }, { "560m", 501, 504 }, { "160m", 1800, 2000 },
    { "80m", 3500, 4000 }, { "60m", 5060, 5450 }, { "40m", 7000, 7300 }, { "30m", 10100, 10150 }, { "20m", 14000, 14350 },
    { "17m", 18068, 18168 }, { "15m", 21000, 21450 }, { "12m", 24890, 24990 }, { "10m", 28000, 29700 },
    { "8m", 40000, 45000 }, { "6m", 50000, 54000 }, { "5m", 54001, 69900 }, { "4m", 70000, 71000 },
    { "2m", 144000, 148000 }, { "1.25m", 222000, 225000 }, { "70cm", 420000, 450000 },
};
#define PL_NBAND (int)(sizeof PL_BANDS / sizeof PL_BANDS[0])
static __attribute__((unused)) uint8_t pl_band(uint32_t khz)
{
    for (int i = 1; i < PL_NBAND; i++) if (khz >= PL_BANDS[i].lo && khz <= PL_BANDS[i].hi) return (uint8_t)i;
    return 0;
}
static __attribute__((unused)) const char *pl_band_name(int b) { return b > 0 && b < PL_NBAND ? PL_BANDS[b].name : ""; }

/* ---------------------------------------------------------------- modes */
PL_FN int pl_mgroup(const char *m)
{
    if (pl__eq(m, "CW")) return PL_CW;
    if (pl__eq(m, "SSB") || pl__eq(m, "FM") || pl__eq(m, "AM") || pl__eq(m, "DIGITALVOICE")) return PL_PH;
    return PL_DG;
}
/* ADIF MODE / SUBMODE from the radio: Icom's mode number (0 LSB 1 USB 2 CW 3 CW-R 4 RTTY 5 RTTY-R 6 AM 7 FM 8 WFM 9 DV),
 * the data bit and the frequency (data on an FT8 / FT4 calling frequency: that mode; other data: FT8, the usual POTA
 * data mode; the MODE button changes it). mode: 13 bytes, sub: 8 */
static const uint32_t PL_FT8_DIAL[] = { 1840, 3573, 5357, 7074, 10136, 14074, 18100, 21074, 24915, 28074, 50313, 144174 };
static const uint32_t PL_FT4_DIAL[] = { 3575, 7047, 10140, 14080, 18104, 21140, 24919, 28180, 50318, 144170 };
PL_FN void pl_mode_of_radio(int m, int data, uint32_t hz, char *mode, char *sub)
{
    uint32_t k = hz / 1000u; sub[0] = 0;
    if (data && (m <= 1 || m == 6 || m == 7)) {
        for (unsigned i = 0; i < sizeof PL_FT4_DIAL / sizeof PL_FT4_DIAL[0]; i++)
            if (k >= PL_FT4_DIAL[i] && k <= PL_FT4_DIAL[i] + 3u) { pl__ps(mode, "MFSK"); pl__ps(sub, "FT4"); return; }
        pl__ps(mode, "FT8"); return;
    }
    switch (m) {
    case 0: pl__ps(mode, "SSB"); pl__ps(sub, "LSB"); return;
    case 1: pl__ps(mode, "SSB"); pl__ps(sub, "USB"); return;
    case 2: case 3: pl__ps(mode, "CW"); return;
    case 4: case 5: pl__ps(mode, "RTTY"); return;
    case 6: pl__ps(mode, "AM"); return;
    case 9: pl__ps(mode, "DIGITALVOICE"); pl__ps(sub, "DSTAR"); return;
    default: pl__ps(mode, "FM"); return;
    }
}
/* the report a contact starts with: 59 phone, 599 CW, none for data (the FT apps give theirs) */
PL_FN void pl__rst(char *r, const char *mode) { int g = pl_mgroup(mode); pl__ps(r, g == PL_CW ? "599" : g == PL_PH ? "59" : ""); }

/* ---------------------------------------------------------------- park references (typed by the user) */
/* "US-1234": 1-4 of A-Z 0-9, '-', 4 or 5 digits (POTA's reference form; the location suffix is not used) */
PL_FN int pl_ref_ok(const char *r)
{
    int i = 0;
    while ((r[i] >= 'A' && r[i] <= 'Z') || (r[i] >= '0' && r[i] <= '9')) i++;
    if (i < 1 || i > 4 || r[i] != '-') return 0;
    int d = 0; i++;
    while (r[i] >= '0' && r[i] <= '9') { i++; d++; }
    return (d == 4 || d == 5) && !r[i];
}
/* "W4C/CM-001": a SOTA summit - association (1-4 of A-Z 0-9, a letter among them), '/', region (2 of A-Z 0-9), '-', 3
 * digits (SOTA's reference form) */
PL_FN int pl_sota_ok(const char *r)
{
    int i = 0, l = 0;
    while ((r[i] >= 'A' && r[i] <= 'Z') || (r[i] >= '0' && r[i] <= '9')) l += r[i++] >= 'A';
    if (i < 1 || i > 4 || !l || r[i] != '/') return 0;
    const char *g = r + i + 1;
    for (int k = 0; k < 2; k++) if (!((g[k] >= 'A' && g[k] <= 'Z') || (g[k] >= '0' && g[k] <= '9'))) return 0;
    if (g[2] != '-') return 0;
    for (int k = 3; k < 6; k++) if (g[k] < '0' || g[k] > '9') return 0;
    return !g[6];
}
PL_FN int pl_ref_kind(const char *r) { return pl_ref_ok(r) ? PL_POTA : pl_sota_ok(r) ? PL_SOTA : 0; }
PL_FN int pl_need(const char *r) { return pl_sota_ok(r) ? PL_VALID_SOTA : PL_VALID; }
/* the same station: calls equal once a portable suffix is dropped (/P /M /MM /AM /QRP /A or one digit) */
PL_FN int pl__base_len(const char *c)
{
    int n = pl__len(c), s = n; while (s > 0 && c[s - 1] != '/') s--;
    if (!s) return n;
    const char *x = c + s; int k = n - s;
    if ((k == 1 && ((x[0] >= '0' && x[0] <= '9') || x[0] == 'P' || x[0] == 'M' || x[0] == 'A' || x[0] == 'p' || x[0] == 'm' || x[0] == 'a'))
        || ((k == 2) && (x[1] == 'M' || x[1] == 'm') && (x[0] == 'M' || x[0] == 'A' || x[0] == 'm' || x[0] == 'a'))
        || (k == 3 && (x[0] == 'Q' || x[0] == 'q') && (x[1] == 'R' || x[1] == 'r') && (x[2] == 'P' || x[2] == 'p'))) return s - 1;
    return n;
}
PL_FN int pl_same_station(const char *a, const char *b)
{
    int n = pl__base_len(a); if (n != pl__base_len(b)) return 0;
    for (int i = 0; i < n; i++) { char x = a[i], y = b[i]; if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32; if (x != y) return 0; }
    return 1;
}
/* "us-1234, W4C/CM-001" -> out[], upper case; the number of references (1 to 3: two parks and one summit at most), or
 * PL_E_PARK */
PL_FN int pl_parse_parks(const char *t, char out[PL_NREF][PL_REFLEN])
{
    int n = 0, np = 0, ns = 0;
    while (*t) {
        while (*t == ' ' || *t == ',') t++;
        if (!*t) break;
        char r[PL_REFLEN]; int k = 0;
        while (*t && *t != ' ' && *t != ',') { if (k >= PL_REFLEN - 1) return PL_E_PARK; r[k++] = *t++; }
        r[k] = 0; pl__upper(r);
        int kind = pl_ref_kind(r);
        if (!kind) return PL_E_PARK;
        int dup = 0; for (int i = 0; i < n; i++) dup |= pl__eq(out[i], r);
        if (dup) continue;
        if (kind == PL_POTA ? ++np > 2 : ++ns > 1) return PL_E_PARK;
        pl__cpy(out[n++], r, PL_REFLEN);
    }
    return n ? n : PL_E_PARK;
}
/* the index of park r in the day's table; add: put it in when missing (-1 when the table is full or add is 0) */
PL_FN int pl_park_idx(struct potalog *P, const char *r, int add)
{
    for (int i = 0; i < P->npark; i++) if (pl__eq(P->parks[i], r)) return i;
    if (!add || P->npark >= PL_NPARK) return -1;
    pl__cpy(P->parks[P->npark], r, PL_REFLEN);
    return P->npark++;
}

/* ---------------------------------------------------------------- the log in memory */
PL_FN void pl_init(struct potalog *P, struct pl_qso *buf, int max, const char *me, const char *op, const char *grid)
{
    P->q = buf; P->nq = 0; P->maxq = max; P->npark = 0;
    pl__cpy(P->me, me ? me : "", sizeof P->me); pl__cpy(P->op, op && op[0] ? op : P->me, sizeof P->op);
    pl__cpy(P->grid, grid ? grid : "", sizeof P->grid); pl__upper(P->me); pl__upper(P->op);
    P->active = 0; P->nact = 0; P->amask = 0; P->act_date = P->act_time = 0; P->why[0] = 0;
}
PL_FN void pl_qso_new(struct pl_qso *q, int kind, const char *call, uint32_t date, uint32_t time, uint32_t khz,
                      const char *mode, const char *sub)
{
    pl__cpy(q->call, call, sizeof q->call); pl__upper(q->call);
    q->ref[0] = q->grid[0] = q->st[0] = 0;
    pl__cpy(q->mode, mode, sizeof q->mode); pl__cpy(q->sub, sub ? sub : "", sizeof q->sub);
    pl__rst(q->rs, q->mode); pl__rst(q->rr, q->mode);
    q->date = date; q->time = time; q->khz = khz; q->band = pl_band(khz);
    q->pk = 0; q->kind = (uint8_t)kind; q->src = PL_SRC_MAN; q->dupe = 0;
}
PL_FN void pl_set_ref(struct pl_qso *q, const char *r) { pl__cpy(q->ref, r, sizeof q->ref); pl__upper(q->ref); }
PL_FN int pl_call_ok(const char *c)
{
    int n = 0, d = 0;
    for (; c[n]; n++) { char ch = c[n]; if (ch >= '0' && ch <= '9') d++; else if (!((ch >= 'A' && ch <= 'Z') || ch == '/')) return 0; }
    return n >= 3 && n <= 11 && d > 0;
}
/* a contact like this one already in the day's list (see the header for the rules) */
PL_FN int pl__dupe_of(const struct potalog *P, int kind, const char *call, const char *ref, uint8_t band, int grp,
                      uint32_t date, uint16_t pk, int upto)
{
    int anyband = kind == PL_HUNT && ref && pl_sota_ok(ref);             /* a chaser: a summit once a UTC day          */
    for (int i = 0; i < upto; i++) {
        const struct pl_qso *o = &P->q[i];
        if (o->kind != kind || o->date != date || (o->band != band && !anyband)) continue;
        if (kind == PL_ACT) { if ((o->pk & pk) && pl__eq(o->call, call) && pl_mgroup(o->mode) == grp) return 1; }
        else if (ref && ref[0] && pl__eq(o->ref, ref)) return 1;
    }
    return 0;
}
/* the dupe check while the contact is typed (activator: at the activation's parks) */
PL_FN int pl_is_dupe(const struct potalog *P, int kind, const char *call, const char *ref, uint32_t khz, const char *mode, uint32_t date)
{
    char c[12]; pl__cpy(c, call, sizeof c); pl__upper(c);
    return pl__dupe_of(P, kind, c, ref, pl_band(khz), pl_mgroup(mode), date, P->amask, P->nq);
}
/* contacts that count at reference index k on date (activator, not dupes; a summit: different stations) */
PL_FN int pl_count(const struct potalog *P, int k, uint32_t date)
{
    int n = 0; if (k < 0) return 0;
    int sota = pl_sota_ok(P->parks[k]);
    for (int i = 0; i < P->nq; i++) {
        const struct pl_qso *o = &P->q[i];
        if (o->kind != PL_ACT || o->date != date || o->dupe || !(o->pk >> k & 1)) continue;
        int again = 0;
        if (sota) for (int j = 0; j < i && !again; j++) { const struct pl_qso *p = &P->q[j];
            again = p->kind == PL_ACT && p->date == date && !p->dupe && (p->pk >> k & 1) && pl_same_station(p->call, o->call); }
        n += !again;
    }
    return n;
}
/* call already worked as activator on date at the activation's references (any band: the summit hint) */
PL_FN int pl_worked(const struct potalog *P, const char *call, uint32_t date)
{
    for (int i = 0; i < P->nq; i++) { const struct pl_qso *o = &P->q[i];
        if (o->kind == PL_ACT && o->date == date && (o->pk & P->amask) && pl_same_station(o->call, call)) return 1; }
    return 0;
}

/* ---------------------------------------------------------------- ADIF records */
PL_FN char *pl__f(char *p, const char *e, const char *tag, const char *v)   /* "<TAG:n>v " (nothing for an empty v) */
{
    int n = pl__len(v), t = pl__len(tag);
    if (!n) return p;
    if (!p || p + t + n + 8 > e) return 0;
    *p++ = '<'; p = pl__ps(p, tag); *p++ = ':'; p = pl__pu(p, (uint32_t)n, 1); *p++ = '>'; p = pl__ps(p, v); *p++ = ' '; *p = 0;
    return p;
}
/* our references of q of one program as text: all of them ("US-1234,US-5678", park < 0) or one (park = table index) */
PL_FN void pl__myrefs(const struct potalog *P, const struct pl_qso *q, int park, char *out, int kind)
{
    char *p = out; *p = 0;
    for (int i = 0; i < P->npark; i++) if ((q->pk >> i & 1) && (park < 0 || park == i) && pl_ref_kind(P->parks[i]) == kind) { if (p != out) *p++ = ','; p = pl__ps(p, P->parks[i]); }
}
/* one ADIF record of q (park: < 0 = the master log, with every park of the contact; else that park only); bytes or -1 */
PL_FN int pl_adif(const struct potalog *P, const struct pl_qso *q, int park, char *b, int max)
{
    char v[40], *p = b, *e = b + max;
    p = pl__f(p, e, "STATION_CALLSIGN", P->me); p = pl__f(p, e, "OPERATOR", P->op);
    p = pl__f(p, e, "CALL", q->call);
    pl__pu(v, q->date, 8); p = pl__f(p, e, "QSO_DATE", v);
    pl__pu(v, q->time, 6); p = pl__f(p, e, "TIME_ON", v);
    p = pl__f(p, e, "BAND", pl_band_name(q->band));
    if (q->khz) { char *z = pl__pu(v, q->khz / 1000u, 1); *z++ = '.'; pl__pu(z, q->khz % 1000u, 3); p = pl__f(p, e, "FREQ", v); }
    p = pl__f(p, e, "MODE", q->mode); p = pl__f(p, e, "SUBMODE", q->sub);
    p = pl__f(p, e, "RST_SENT", q->rs); p = pl__f(p, e, "RST_RCVD", q->rr);
    if (q->kind == PL_ACT) {
        char r[PL_NPARK * PL_REFLEN]; pl__myrefs(P, q, park, r, PL_POTA);
        if (r[0]) { p = pl__f(p, e, "MY_SIG", "POTA"); p = pl__f(p, e, "MY_SIG_INFO", r); p = pl__f(p, e, "MY_POTA_REF", r); }
        pl__myrefs(P, q, park, r, PL_SOTA); p = pl__f(p, e, "MY_SOTA_REF", r);
    }
    p = pl__f(p, e, "MY_GRIDSQUARE", P->grid);
    if (q->ref[0] && pl_sota_ok(q->ref)) p = pl__f(p, e, "SOTA_REF", q->ref);
    else if (q->ref[0]) { p = pl__f(p, e, "SIG", "POTA"); p = pl__f(p, e, "SIG_INFO", q->ref); p = pl__f(p, e, "POTA_REF", q->ref); }
    p = pl__f(p, e, "GRIDSQUARE", q->grid); p = pl__f(p, e, "STATE", q->st);
    p = pl__f(p, e, "APP_BICAT_POTA", q->kind == PL_ACT ? "ACT" : "HUNT");
    if (q->src == PL_SRC_FT) p = pl__f(p, e, "APP_BICAT_SRC", "FT");
    if (q->dupe) p = pl__f(p, e, "APP_BICAT_DUPE", "Y");
    if (!p || p + 8 > e) return -1;
    p = pl__ps(p, "<EOR>\r\n");
    return (int)(p - b);
}
static const char PL_HDR[] = "B-ICAT POTA log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <PROGRAMVERSION:3>1.0 <EOH>\r\n";
/* append one record to file name (the header first when the file is new or empty); 0 or the file service's error */
PL_FN int pl__append(const char *name, const char *rec, int n)
{
    int fresh = 1, fd = PL_OPEN(name, 0);
    if (fd >= 0) { char c; fresh = PL_READ(fd, &c, 1) <= 0; PL_CLOSE(fd); }
    fd = PL_OPEN(name, PL_O_APPEND);
    if (fd < 0) return fd;
    int err = 0, w;
    if (fresh && (w = PL_WRITE(fd, PL_HDR, sizeof PL_HDR - 1)) != (int)sizeof PL_HDR - 1) err = w < 0 ? w : PL_E_IO;
    if (!err && (w = PL_WRITE(fd, rec, (uint32_t)n)) != n) err = w < 0 ? w : PL_E_IO;
    PL_CLOSE(fd);
    return err;
}
/* the dupe mark and the list place of q (no file) */
PL_FN int pl__add(struct potalog *P, const struct pl_qso *q)
{
    if (P->nq >= P->maxq) return PL_E_LIST;
    struct pl_qso *d = &P->q[P->nq]; *d = *q;
    d->dupe = (uint8_t)pl__dupe_of(P, d->kind, d->call, d->ref, d->band, pl_mgroup(d->mode), d->date, d->pk, P->nq);
    return P->nq++;
}
/* log a contact: our parks (activator), the dupe mark, POTALOG.ADI, the list. The list index, or an error (nothing
 * logged: PL_E_LIST, PL_E_CALL, PL_E_FULL, the file service's error) */
PL_FN int pl_log(struct potalog *P, const struct pl_qso *q0)
{
    struct pl_qso q = *q0; pl__upper(q.call);
    if (!pl_call_ok(q.call)) return PL_E_CALL;
    if (P->nq >= P->maxq) return PL_E_LIST;
    if (q.kind == PL_ACT && !q.pk) q.pk = P->amask;
    q.band = pl_band(q.khz);
    q.dupe = (uint8_t)pl__dupe_of(P, q.kind, q.call, q.ref, q.band, pl_mgroup(q.mode), q.date, q.pk, P->nq);
    char b[512]; int n = pl_adif(P, &q, -1, b, sizeof b);
    if (n < 0) return PL_E_IO;
    int r = pl__append(PL_LOG, b, n);
    if (r) return r;
    return pl__add(P, &q);
}

/* ---------------------------------------------------------------- reading records back (POTALOG.ADI, ICAPQSO.ADI) */
struct pl__rd { struct potalog *P; struct pl_qso q; char myref[PL_NPARK * PL_REFLEN]; int app, inrec;
                int (*rec)(struct pl__rd *r, void *ctx); void *ctx; int stop; };
PL_FN void pl__rd_clear(struct pl__rd *r)
{
    pl_qso_new(&r->q, 0, "", 0, 0, 0, "", ""); r->q.rs[0] = r->q.rr[0] = 0; r->myref[0] = 0; r->app = 0;
}
PL_FN void pl__rd_cb(void *ctx, const char *t, const char *v, int vl)
{
    struct pl__rd *r = (struct pl__rd *)ctx; struct pl_qso *q = &r->q;
    if (r->stop) return;
    if (!v) { if (t[2] == 'R' && q->call[0] && r->rec(r, r->ctx)) r->stop = 1; pl__rd_clear(r); return; }
    (void)vl;
    if (pl__eq(t, "CALL")) { pl__cpy(q->call, v, sizeof q->call); pl__upper(q->call); }
    else if (pl__eq(t, "QSO_DATE")) q->date = pl__num(v, 0);
    else if (pl__eq(t, "TIME_ON")) { q->time = pl__num(v, 0); if (pl__len(v) == 4) q->time *= 100u; }
    else if (pl__eq(t, "FREQ")) {                                     /* MHz with a fraction -> kHz                  */
        uint32_t mhz = 0, k = 0; const char *p = v;
        while (*p >= '0' && *p <= '9') mhz = mhz * 10u + (uint32_t)(*p++ - '0');
        if (*p == '.') { p++; for (int j = 0; j < 3; j++) { k = k * 10u + (*p >= '0' && *p <= '9' ? (uint32_t)(*p - '0') : 0u); if (*p >= '0' && *p <= '9') p++; } }
        q->khz = mhz * 1000u + k;
    }
    else if (pl__eq(t, "MODE")) pl__cpy(q->mode, v, sizeof q->mode);
    else if (pl__eq(t, "SUBMODE")) pl__cpy(q->sub, v, sizeof q->sub);
    else if (pl__eq(t, "RST_SENT")) pl__cpy(q->rs, v, sizeof q->rs);
    else if (pl__eq(t, "RST_RCVD")) pl__cpy(q->rr, v, sizeof q->rr);
    else if (pl__eq(t, "GRIDSQUARE")) pl__cpy(q->grid, v, sizeof q->grid);
    else if (pl__eq(t, "STATE")) pl__cpy(q->st, v, sizeof q->st);
    else if (pl__eq(t, "POTA_REF")) pl__cpy(q->ref, v, sizeof q->ref);
    else if (pl__eq(t, "SOTA_REF")) pl__cpy(q->ref, v, sizeof q->ref);
    else if (pl__eq(t, "MY_POTA_REF") || pl__eq(t, "MY_SOTA_REF")) {                /* both: one list              */
        int n = pl__len(r->myref);
        if (n && n < (int)sizeof r->myref - 1) r->myref[n++] = ',';
        pl__cpy(r->myref + n, v, (int)sizeof r->myref - n);
    }
    else if (pl__eq(t, "APP_BICAT_POTA")) q->kind = v[0] == 'A' ? PL_ACT : PL_HUNT;
    else if (pl__eq(t, "APP_BICAT_SRC")) q->src = v[0] == 'F' ? PL_SRC_FT : PL_SRC_MAN;
    else if (pl__eq(t, "APP_BICAT_DUPE")) q->dupe = v[0] == 'Y';
}
/* every record of a file through rec (1 = stop); 0, or -1 when the file cannot be opened */
PL_FN int pl__scan(struct potalog *P, const char *name, int (*rec)(struct pl__rd *r, void *ctx), void *ctx)
{
    int fd = PL_OPEN(name, 0); if (fd < 0) return -1;
    static struct pl__rd R; static struct adr A; char b[256]; int n;
    R.P = P; R.rec = rec; R.ctx = ctx; R.stop = 0; pl__rd_clear(&R); adr_init(&A);
    while (!R.stop && (n = PL_READ(fd, b, sizeof b)) > 0) adr_feed(&A, b, n, pl__rd_cb, &R);
    PL_CLOSE(fd);
    return 0;
}
/* the record's parks (MY_POTA_REF list) as bits of the day's table; 0 when none fits */
PL_FN uint16_t pl__mask(struct potalog *P, const char *list)
{
    uint16_t m = 0; char r[PL_REFLEN]; int k = 0;
    for (const char *p = list; ; p++) {
        if (*p && *p != ',' && *p != ' ') { if (k < PL_REFLEN - 1) r[k++] = *p; continue; }
        r[k] = 0; if (k) { pl__upper(r); int i = pl_park_idx(P, r, 1); if (i >= 0) m |= (uint16_t)(1u << i); }
        k = 0; if (!*p) break;
    }
    return m;
}
PL_FN int pl__load_rec(struct pl__rd *r, void *ctx)
{
    uint32_t day = *(uint32_t *)ctx; struct pl_qso q = r->q;
    if (q.date != day || !q.kind) return 0;
    q.band = pl_band(q.khz); q.pk = q.kind == PL_ACT ? pl__mask(r->P, r->myref) : 0;
    return pl__add(r->P, &q) == PL_E_LIST;
}
/* the contacts of day (YYYYMMDD) from POTALOG.ADI into the list; how many */
PL_FN int pl_load(struct potalog *P, uint32_t day)
{
    int n0 = P->nq; pl__scan(P, PL_LOG, pl__load_rec, &day);
    return P->nq - n0;
}

/* ---------------------------------------------------------------- the activation (POTA.CFG) */
PL_FN int pl__save_cfg(const struct potalog *P)
{
    char b[160], *p = pl__ps(b, "# POTA.APP: the activation in progress (active= empty: none). Written by POTA.APP.\r\nactive=");
    if (P->active) for (int i = 0, k = 0; i < P->npark; i++) if (P->amask >> i & 1) { if (k++) *p++ = ','; p = pl__ps(p, P->parks[i]); }
    p = pl__ps(p, "\r\nstart=");
    if (P->active) { p = pl__pu(p, P->act_date, 8); *p++ = ' '; p = pl__pu(p, P->act_time, 6); }
    p = pl__ps(p, "\r\n");
    int fd = PL_OPEN(PL_CFG, 1); if (fd < 0) return fd;
    int w = PL_WRITE(fd, b, (uint32_t)(p - b)); PL_CLOSE(fd);
    return w == (int)(p - b) ? 0 : w < 0 ? w : PL_E_IO;
}
/* start an activation at the park(s) typed ("US-1234" or "US-1234,US-5678"); 0 or PL_E_PARK / a file error */
PL_FN int pl_start(struct potalog *P, const char *parks, uint32_t date, uint32_t time)
{
    char a[PL_NREF][PL_REFLEN]; int n = pl_parse_parks(parks, a);
    if (n < 0) return n;
    uint16_t m = 0;
    for (int i = 0; i < n; i++) { int k = pl_park_idx(P, a[i], 1); if (k < 0) return PL_E_PARK; m |= (uint16_t)(1u << k); }
    P->active = 1; P->nact = n; P->amask = m; P->act_date = date; P->act_time = time;
    return pl__save_cfg(P);
}
PL_FN int pl_stop(struct potalog *P) { P->active = 0; P->nact = 0; P->amask = 0; return pl__save_cfg(P); }
/* POTA.CFG: an activation still in progress (the app was left for FT8 and started again); 1 = resumed */
PL_FN int pl_resume(struct potalog *P)
{
    char b[200]; int fd = PL_OPEN(PL_CFG, 0), n = 0, r;
    if (fd < 0) return 0;
    while (n < (int)sizeof b - 1 && (r = PL_READ(fd, b + n, (uint32_t)(sizeof b - 1 - n))) > 0) n += r;
    PL_CLOSE(fd); b[n] = 0;
    char parks[48] = ""; uint32_t d = 0, t = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char c = *e; *e = 0;
        if (l[0] == 'a' && l[1] == 'c' && l[2] == 't' && l[3] == 'i' && l[4] == 'v' && l[5] == 'e' && l[6] == '=') pl__cpy(parks, l + 7, sizeof parks);
        if (l[0] == 's' && l[1] == 't' && l[2] == 'a' && l[3] == 'r' && l[4] == 't' && l[5] == '=') {
            char *p = l + 6; while (*p >= '0' && *p <= '9') d = d * 10u + (uint32_t)(*p++ - '0');
            if (*p == ' ') { p++; while (*p >= '0' && *p <= '9') t = t * 10u + (uint32_t)(*p++ - '0'); }
        }
        *e = c; l = *e ? e + 1 : e;
    }
    if (!parks[0] || d < 20000101u) return 0;
    char a[PL_NREF][PL_REFLEN]; int k = pl_parse_parks(parks, a);
    if (k < 0) return 0;
    uint16_t m = 0;
    for (int i = 0; i < k; i++) { int x = pl_park_idx(P, a[i], 1); if (x >= 0) m |= (uint16_t)(1u << x); }
    P->active = 1; P->nact = k; P->amask = m; P->act_date = d; P->act_time = t;
    return 1;
}

/* ---------------------------------------------------------------- FT pick-up (ICAPQSO.ADI, written by the FT apps) */
struct pl__seen { uint32_t h, date, time; };
static struct pl__seen PL_SEEN[PL_NSEEN]; static int pl_nseen;
static __attribute__((unused)) uint32_t pl__hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static __attribute__((unused)) int pl__before(uint32_t d1, uint32_t t1, uint32_t d2, uint32_t t2) { return d1 < d2 || (d1 == d2 && t1 < t2); }
struct pl__pick { uint32_t d0, t0, d1, t1; int got, err; };
PL_FN int pl__seen_rec(struct pl__rd *r, void *ctx)
{
    (void)ctx;
    if (r->q.src == PL_SRC_FT && pl_nseen < PL_NSEEN) { struct pl__seen *s = &PL_SEEN[pl_nseen++]; s->h = pl__hash(r->q.call); s->date = r->q.date; s->time = r->q.time; }
    return 0;
}
PL_FN int pl__pick_rec(struct pl__rd *r, void *ctx)
{
    struct pl__pick *k = (struct pl__pick *)ctx; struct pl_qso q = r->q;
    if (pl__before(q.date, q.time, k->d0, k->t0) || pl__before(k->d1, k->t1, q.date, q.time)) return 0;
    uint32_t h = pl__hash(q.call);
    for (int i = 0; i < pl_nseen; i++) if (PL_SEEN[i].h == h && PL_SEEN[i].date == q.date && PL_SEEN[i].time == q.time) return 0;
    if (!q.mode[0]) pl__ps(q.mode, "FT8");
    q.kind = PL_ACT; q.src = PL_SRC_FT; q.pk = 0; q.ref[0] = 0;
    int i = pl_log(r->P, &q);
    if (i == PL_E_LIST || i == PL_E_FULL || i == PL_E_IO) { k->err = i; return 1; }
    if (i >= 0) { k->got++; if (pl_nseen < PL_NSEEN) { struct pl__seen *s = &PL_SEEN[pl_nseen++]; s->h = h; s->date = q.date; s->time = q.time; } }
    return 0;
}
/* contacts the FT apps logged between the activation's start and (end_date, end_time), not taken before: logged as
 * this activation's (POTALOG.ADI, the list). How many (< 0: the error that stopped it) */
PL_FN int pl_pickup(struct potalog *P, uint32_t end_date, uint32_t end_time)
{
    if (!P->active) return 0;
    pl_nseen = 0; pl__scan(P, PL_LOG, pl__seen_rec, 0);
    struct pl__pick k = { P->act_date, P->act_time, end_date, end_time, 0, 0 };
    pl__scan(P, PL_FT, pl__pick_rec, &k);
    return k.err ? k.err : k.got;
}

/* ---------------------------------------------------------------- export: one file per park and UTC day */
struct pl__ex { struct pl_exp *E; int n, max; int cur; char *buf; int fd, err; };
PL_FN int pl__ex_find(struct pl__rd *r, void *ctx)
{
    struct pl__ex *x = (struct pl__ex *)ctx; struct pl_qso *q = &r->q;
    if (q->kind != PL_ACT || !r->myref[0]) return 0;
    char ref[PL_REFLEN]; int k = 0;
    for (const char *p = r->myref; ; p++) {
        if (*p && *p != ',') { if (k < PL_REFLEN - 1) ref[k++] = *p; continue; }
        ref[k] = 0; k = 0;
        int i = 0; while (i < x->n && !(x->E[i].date == q->date && pl__eq(x->E[i].park, ref))) i++;
        if (i == x->n && x->n < x->max) {
            struct pl_exp *e = &x->E[x->n++]; pl__cpy(e->park, ref, PL_REFLEN); e->date = q->date; e->n = e->valid = e->err = 0;
            e->kind = pl_ref_kind(ref) == PL_SOTA ? PL_SOTA : PL_POTA;
            int letter = 0; for (int j = 0; j < x->n - 1; j++) letter += x->E[j].date == q->date && x->E[j].kind == e->kind;
            char *f = pl__ps(e->file, e->kind == PL_SOTA ? "LOGS\\S" : "LOGS\\P"); f = pl__pu(f, q->date % 1000000u, 6); *f++ = (char)('A' + letter % 26); pl__ps(f, ".ADI");
            char *l = e->longname; for (const char *c = r->P->me; *c && l < e->longname + 14; c++) *l++ = *c == '/' ? '-' : *c;
            *l++ = '@'; for (const char *c = ref; *c; c++) *l++ = *c == '/' ? '-' : *c;
            *l++ = '-'; l = pl__pu(l, q->date, 8); pl__ps(l, ".adi");
        }
        if (i < x->n && x->E[i].kind == PL_SOTA) {                         /* a summit: different stations, 4 kept       */
            struct pl_exp *e = &x->E[i]; e->n++;
            if (!q->dupe && e->valid < PL_VALID_SOTA) {
                char b[12]; int bl = pl__base_len(q->call); pl__cpy(b, q->call, bl + 1 < (int)sizeof b ? bl + 1 : (int)sizeof b); pl__upper(b);
                uint32_t h = pl__hash(b); int seen = 0;
                for (int j = 0; j < e->valid; j++) seen |= e->seen[j] == h;
                if (!seen) e->seen[e->valid++] = h;
            }
        } else if (i < x->n) { x->E[i].n++; x->E[i].valid += !q->dupe; }
        if (!*p) break;
    }
    return 0;
}
PL_FN int pl__ex_write(struct pl__rd *r, void *ctx)
{
    struct pl__ex *x = (struct pl__ex *)ctx; struct pl_exp *e = &x->E[x->cur]; struct pl_qso q = r->q;
    if (q.kind != PL_ACT || q.date != e->date) return 0;
    int in = 0; char ref[PL_REFLEN]; int k = 0;
    for (const char *p = r->myref; ; p++) {
        if (*p && *p != ',') { if (k < PL_REFLEN - 1) ref[k++] = *p; continue; }
        ref[k] = 0; k = 0; in |= pl__eq(ref, e->park);
        if (!*p) break;
    }
    if (!in) return 0;
    int pi = pl_park_idx(r->P, e->park, 1); if (pi < 0) { x->err = PL_E_PARK; return 1; }
    q.pk = (uint16_t)(1u << pi); q.band = pl_band(q.khz);              /* BAND is not read back: from FREQ          */
    int n = pl_adif(r->P, &q, pi, x->buf, 512);
    if (n < 0) { x->err = PL_E_IO; return 1; }
    int w = PL_WRITE(x->fd, x->buf, (uint32_t)n);
    if (w != n) { x->err = w < 0 ? w : PL_E_IO; return 1; }
    return 0;
}
/* every park-day of POTALOG.ADI's activator contacts: E[] (at most max) and their files; how many */
PL_FN int pl_export(struct potalog *P, struct pl_exp *E, int max)
{
    struct pl__ex x = { E, 0, max, 0, 0, -1, 0 };
    if (pl__scan(P, PL_LOG, pl__ex_find, &x) < 0) return 0;
    static char rec[512]; x.buf = rec;
    for (x.cur = 0; x.cur < x.n; x.cur++) {
        struct pl_exp *e = &E[x.cur];
        x.fd = PL_OPEN(e->file, 1); x.err = 0;
        if (x.fd < 0) { e->err = x.fd; continue; }
        int w = PL_WRITE(x.fd, PL_HDR, sizeof PL_HDR - 1);
        if (w != (int)sizeof PL_HDR - 1) x.err = w < 0 ? w : PL_E_IO;
        else pl__scan(P, PL_LOG, pl__ex_write, &x);
        PL_CLOSE(x.fd);
        e->err = x.err;
    }
    int fd = PL_OPEN(PL_EXPIDX, 1);                                    /* the index: 8.3 name -> the uploader's name   */
    if (fd >= 0) {
        static const char h[] = "POTA.APP export: rename each P file to the name after it before you upload it to POTA; S files (SOTA) go to the SOTA database as they are.\r\n";
        PL_WRITE(fd, h, sizeof h - 1);
        for (int i = 0; i < x.n; i++) {
            char l[120], *p = pl__ps(l, E[i].file + 5); p = pl__ps(p, "  "); p = pl__ps(p, E[i].longname); p = pl__ps(p, "  ");
            p = pl__pu(p, (uint32_t)E[i].n, 1); p = pl__ps(p, " QSOs, "); p = pl__pu(p, (uint32_t)E[i].valid, 1);
            if (E[i].kind == PL_SOTA) p = pl__ps(p, E[i].valid >= PL_VALID_SOTA ? " stations: 4 or more (SOTA points)\r\n" : " stations: fewer than 4 (SOTA)\r\n");
            else p = pl__ps(p, E[i].valid >= PL_VALID ? " count: valid\r\n" : " count: fewer than 10\r\n");
            PL_WRITE(fd, l, (uint32_t)(p - l));
        }
        PL_CLOSE(fd);
    }
    return x.n;
}
#endif
