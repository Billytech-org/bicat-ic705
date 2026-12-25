/* ctlog.h - CONTEST.APP's log: seven contest kinds, the exchange check, dupes as you type, serial numbers, points,
 * multipliers and the claimed score, the QSO rate, FT8 / FT4 / JS8 contacts picked up from B-ICAT's QSO log, FIX and
 * DEL, and the export as Cabrillo 3.0 and ADIF 3.1.4 (docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G27). Built on
 * POTA.APP's log engine (apps/pota/potalog.h: bands, modes, the ADIF field writer and reader, the FT log reader).
 * Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: ADIF 3.1.4 (adif.org: CONTEST_ID, SRX / STX, SRX_STRING / STX_STRING, CLASS, ARRL_SECT, STATE,
 * CQZ, ITUZ, GRIDSQUARE, APP_ fields); Cabrillo 3.0 (apps/common/cabrillo.h); ARRL Field Day rules (arrl.org/field-day:
 * the exchange is class and ARRL / RAC section, CW and digital contacts 2 points, phone 1, a station once per band and
 * mode, the power multiplier; bonus points are not entered here); Winter Field Day (winterfieldday.org: class = number
 * of transmitters and H / I / O / M, then the section, points as Field Day); the ARRL / RAC section list (arrl.org,
 * "ARRL Sections"); CQ zones 1-40 (CQ WW rules), ITU zones 1-90; the Maidenhead square.
 *
 * Kinds and their exchange (what is typed in Exch; the RST fields are separate and start at 599 / 59):
 *   FD     ARRL Field Day        class + section   "3A CT"      points CW / data 2, phone 1; score x power (1, 2, 5)
 *   WFD    Winter Field Day      class + section   "2O AL"      the same, classes H I O M
 *   SERIAL RST + serial number   their number      "12"         1 point; score = points (the sponsor's mults vary)
 *   STATE  RST + state / prov.   "CT", "ON", "DX"               1 point; x states and provinces (DX not a mult)
 *   CQZ    RST + CQ zone         "4"                            1 point; x zones per band
 *   ITUZ   RST + ITU zone        "8"                            1 point; x zones per band
 *   GRID   grid square           "FN42"                         1 point; x squares per band (VHF style)
 * Dupes (dupe= in CONTEST.CFG): bm - the same call on the same band and mode group (CW, phone, data; the default), b -
 * the same band, 1 - once per contest. A dupe is logged and exported (sponsors want it left in) but scores nothing; a
 * contact whose exchange is missing or wrong (an FT contact picked up) is BAD: kept, not scored, left out of the
 * Cabrillo file until FIX gives it an exchange.
 *
 * Files (one folder level under LOGS; names of 12 characters at most):
 *   LOGS\CONTEST.ADI  the working log: every contact appended as it is logged, FIX and DEL as further records
 *                     (APP_BICAT_EDIT / APP_BICAT_DEL with the contact's number APP_BICAT_NR); APP_BICAT_CLOG is the
 *                     log a record belongs to (NEW starts the next log: nothing is deleted, the card has no rename)
 *   CONTEST.STA       the log in progress: log=, kind=, sent=, start= (written by the app)
 *   CONTEST.CFG       the settings (the setup wizard or SETUP; apps/contest/contest.c CT_CK)
 *   LOGS\FDnnnn.LOG   the export: Cabrillo 3.0 of log nnnn (FD, WF, SN, ST, CQ, IT, GR by kind) and FDnnnn.ADI
 * Hooks (host tests override): PL_OPEN PL_READ PL_WRITE PL_CLOSE (potalog.h's). */
#ifndef CTLOG_H
#define CTLOG_H
#include <stdint.h>
#include "../pota/potalog.h"
#include "../common/cabrillo.h"

#define CT_FN PL_FN
#define CT_LOG "LOGS\\CONTEST.ADI"
#define CT_STA "CONTEST.STA"
#ifndef CT_NREC
#define CT_NREC 900
#endif
#define CT_EXLEN 16
enum { CT_FD, CT_WFD, CT_SERIAL, CT_STATE, CT_CQZ, CT_ITUZ, CT_GRID, CT_NKIND };
enum { CT_DUPE_BM, CT_DUPE_B, CT_DUPE_ONCE };
#define CT_E_EXCH (-30)
#define CT_E_SENT (-31)
struct ct_kind { const char *id, *name, *cab, *file, *hint; };
static const struct ct_kind CT_KIND[CT_NKIND] = {
    { "FD", "FIELD DAY", "ARRL-FD", "FD", "3A CT" }, { "WFD", "WINTER FD", "WFD", "WF", "2O AL" },
    { "SERIAL", "RST+SERIAL", "", "SN", "12" }, { "STATE", "RST+STATE", "", "ST", "CT" },
    { "CQZ", "RST+CQ ZONE", "", "CQ", "4" }, { "ITUZ", "RST+ITU ZONE", "", "IT", "8" }, { "GRID", "GRID", "", "GR", "FN42" },
};
/* ARRL and RAC sections (arrl.org "ARRL Sections", 2026: 71 US, 14 Canadian), then DX */
static const char CT_SECT[] =
    "CT EMA ME NH RI VT WMA ENY NLI NNJ NNY SNJ WNY DE EPA MDC WPA AL GA KY NC NFL SC SFL WCF TN VA PR VI AK AZ EWA ID "
    "MT NV OR UT WWA WY EB LAX ORG SB SCV SDG SF SJV SV PAC AR LA MS NM NTX OK STX WTX MI OH WV IL IN WI CO IA KS MN MO "
    "NE ND SD AB BC GH MB NB NL NS ONE ONN ONS PE QC SK TER DX";
/* US states and DC, Canadian provinces and territories, then DX */
static const char CT_STATES[] =
    "AL AK AZ AR CA CO CT DE FL GA HI ID IL IN IA KS KY LA ME MD MA MI MN MS MO MT NE NV NH NJ NM NY NC ND OH OK OR PA "
    "RI SC SD TN TX UT VT VA WA WV WI WY DC AB BC MB NB NL NS NT NU ON PE QC SK YT DX";

struct ct_qso {
    char call[12], exch[CT_EXLEN], rs[4], rr[4], mode[13], sub[8];
    uint32_t date, time, khz;
    uint16_t nr;                                       /* our number of the contact (the serial sent), never reused  */
    uint8_t band, src, dupe, bad, del, pad;
};
struct ctlog {
    struct ct_qso *q; int nq, maxq;
    int kind, dupe_rule, pmult;
    char me[12], grid[7], sent[CT_EXLEN], name[32];
    uint32_t logno, start_date, start_time;
    int nqso, ndupe, nbad, points, mult; uint32_t score;  /* ct_stats                                           */
};

/* ---------------------------------------------------------------- text helpers */
static __attribute__((unused)) int ct__word(const char *list, const char *w)   /* w one of the blank-separated words */
{
    int n = pl__len(w); if (!n) return 0;
    for (const char *p = list; *p; ) {
        int k = 0; while (p[k] && p[k] != ' ') k++;
        if (k == n) { int i = 0; while (i < n && p[i] == w[i]) i++; if (i == n) return 1; }
        p += k; while (*p == ' ') p++;
    }
    return 0;
}
CT_FN int ct_kind_of(const char *id) { for (int i = 0; i < CT_NKIND; i++) if (pl__eq(CT_KIND[i].id, id)) return i; return -1; }
/* "  3a  ct " -> "3A CT" (upper case, single blanks); the tokens */
CT_FN int ct__norm(const char *in, char *out, int max)
{
    int n = 0, tok = 0, blank = 1;
    for (; *in; in++) {
        char c = *in; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == ' ' || c == ',') { blank = 1; continue; }
        if (n >= max - 2) break;
        if (blank && n) out[n++] = ' ';
        if (blank) tok++;
        blank = 0; out[n++] = c;
    }
    out[n] = 0; return tok;
}
CT_FN int ct__num(const char *s, int lo, int hi)        /* digits only, lo..hi; else -1                               */
{
    int v = 0, d = 0; while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); if (++d > 5) return -1; }
    return d && !*s && v >= lo && v <= hi ? v : -1;
}

/* ---------------------------------------------------------------- the exchange */
/* check an exchange of kind k (received, or ours as sent) and write it normalised to out (CT_EXLEN): 0 or CT_E_EXCH.
 * FD / WFD "3A CT" (also "3ACT"); SERIAL a number 1-99999 (leading zeros dropped); STATE a state, province or DX; CQZ
 * 1-40; ITUZ 1-90; GRID a 4-character square (a 6-character one is cut to 4) */
CT_FN int ct_exch(int k, const char *in, char *out)
{
    char t[CT_EXLEN + 8]; int nt = ct__norm(in, t, sizeof t); out[0] = 0;
    if (k == CT_FD || k == CT_WFD) {
        int i = 0, cls = 0; while (t[i] >= '0' && t[i] <= '9') cls = cls * 10 + (t[i++] - '0');
        if (i < 1 || i > 2 || cls < 1) return CT_E_EXCH;
        char l = t[i++];
        if (k == CT_FD ? !(l >= 'A' && l <= 'F') : !(l == 'H' || l == 'I' || l == 'O' || l == 'M')) return CT_E_EXCH;
        if (t[i] == ' ') i++;
        if (!ct__word(CT_SECT, t + i) || nt > 2) return CT_E_EXCH;
        char *p = pl__pu(out, (uint32_t)cls, 1); *p++ = l; *p++ = ' '; pl__ps(p, t + i);
        return 0;
    }
    if (nt != 1) return CT_E_EXCH;
    int v;
    switch (k) {
    case CT_SERIAL: if ((v = ct__num(t, 1, 99999)) < 0) return CT_E_EXCH; pl__pu(out, (uint32_t)v, 1); return 0;
    case CT_STATE: if (!ct__word(CT_STATES, t)) return CT_E_EXCH; pl__ps(out, t); return 0;
    case CT_CQZ: if ((v = ct__num(t, 1, 40)) < 0) return CT_E_EXCH; pl__pu(out, (uint32_t)v, 1); return 0;
    case CT_ITUZ: if ((v = ct__num(t, 1, 90)) < 0) return CT_E_EXCH; pl__pu(out, (uint32_t)v, 1); return 0;
    case CT_GRID:
        if (!(t[0] >= 'A' && t[0] <= 'R' && t[1] >= 'A' && t[1] <= 'R' && t[2] >= '0' && t[2] <= '9' && t[3] >= '0' && t[3] <= '9')) return CT_E_EXCH;
        if (t[4] && !(t[4] >= 'A' && t[4] <= 'X' && t[5] >= 'A' && t[5] <= 'X' && !t[6])) return CT_E_EXCH;
        out[0] = t[0]; out[1] = t[1]; out[2] = t[2]; out[3] = t[3]; out[4] = 0; return 0;
    }
    return CT_E_EXCH;
}
/* the kinds with a report (RST) in the exchange */
CT_FN int ct_has_rst(int k) { return k == CT_SERIAL || k == CT_STATE || k == CT_CQZ || k == CT_ITUZ; }

/* ---------------------------------------------------------------- the log in memory */
CT_FN void ct_init(struct ctlog *L, struct ct_qso *buf, int max, const char *me, const char *grid)
{
    L->q = buf; L->nq = 0; L->maxq = max; L->kind = CT_FD; L->dupe_rule = CT_DUPE_BM; L->pmult = 2;
    pl__cpy(L->me, me ? me : "", sizeof L->me); pl__upper(L->me); pl__cpy(L->grid, grid ? grid : "", sizeof L->grid);
    L->sent[0] = L->name[0] = 0; L->logno = 1; L->start_date = L->start_time = 0;
    L->nqso = L->ndupe = L->nbad = L->points = L->mult = 0; L->score = 0;
}
/* the dupe rule between a contact and an earlier one */
CT_FN int ct__same(const struct ctlog *L, const struct ct_qso *o, const char *call, uint8_t band, int grp)
{
    if (o->del || o->bad || !pl__eq(o->call, call)) return 0;
    if (L->dupe_rule == CT_DUPE_ONCE) return 1;
    if (o->band != band) return 0;
    return L->dupe_rule == CT_DUPE_B || pl_mgroup(o->mode) == grp;
}
CT_FN int ct__dupe_upto(const struct ctlog *L, const char *call, uint8_t band, int grp, int upto)
{
    for (int i = 0; i < upto; i++) if (ct__same(L, &L->q[i], call, band, grp)) return 1;
    return 0;
}
/* the dupe check while the call is typed */
CT_FN int ct_is_dupe(const struct ctlog *L, const char *call, uint32_t khz, const char *mode)
{
    char c[12]; pl__cpy(c, call, sizeof c); pl__upper(c);
    return ct__dupe_upto(L, c, pl_band(khz), pl_mgroup(mode), L->nq);
}
/* the points of a contact (0: dupe, bad, deleted) */
CT_FN int ct_points(const struct ctlog *L, const struct ct_qso *o)
{
    if (o->del || o->dupe || o->bad) return 0;
    if (L->kind == CT_FD || L->kind == CT_WFD) return pl_mgroup(o->mode) == PL_PH ? 1 : 2;
    return 1;
}
/* o's exchange is a multiplier (per band for zones and squares, once for states); is it the first scoring one? */
CT_FN int ct__mult_first(const struct ctlog *L, int i)
{
    const struct ct_qso *o = &L->q[i];
    if (!ct_points(L, o)) return 0;
    if (L->kind == CT_STATE && pl__eq(o->exch, "DX")) return 0;
    for (int j = 0; j < i; j++) { const struct ct_qso *p = &L->q[j];
        if (ct_points(L, p) && pl__eq(p->exch, o->exch) && (L->kind == CT_STATE || p->band == o->band)) return 0; }
    return 1;
}
CT_FN int ct_has_mults(int k) { return k == CT_STATE || k == CT_CQZ || k == CT_ITUZ || k == CT_GRID; }
/* would exch on khz be a new multiplier (the green NEW MULT while typing) */
CT_FN int ct_new_mult(const struct ctlog *L, uint32_t khz, const char *exch)
{
    if (!ct_has_mults(L->kind)) return 0;
    char x[CT_EXLEN]; if (ct_exch(L->kind, exch, x)) return 0;
    if (L->kind == CT_STATE && pl__eq(x, "DX")) return 0;
    uint8_t b = pl_band(khz);
    for (int j = 0; j < L->nq; j++) { const struct ct_qso *p = &L->q[j];
        if (ct_points(L, p) && pl__eq(p->exch, x) && (L->kind == CT_STATE || p->band == b)) return 0; }
    return 1;
}
/* QSOs, dupes, bad, points, multipliers, the claimed score */
CT_FN void ct_stats(struct ctlog *L)
{
    L->nqso = L->ndupe = L->nbad = L->points = L->mult = 0;
    for (int i = 0; i < L->nq; i++) {
        const struct ct_qso *o = &L->q[i]; if (o->del) continue;
        L->nqso++; L->ndupe += o->dupe; L->nbad += o->bad && !o->dupe;
        L->points += ct_points(L, o);
        if (ct_has_mults(L->kind)) L->mult += ct__mult_first(L, i);
    }
    uint32_t m = L->kind == CT_FD || L->kind == CT_WFD ? (uint32_t)L->pmult : ct_has_mults(L->kind) ? (uint32_t)L->mult : 1u;
    L->score = (uint32_t)L->points * m;
}
/* minutes since 2000-01-01 of a date and time (the rate) */
CT_FN uint32_t ct_minute(uint32_t date, uint32_t time)
{
    int y = (int)(date / 10000u), m = (int)(date / 100u % 100u), d = (int)(date % 100u);
    if (m < 3) { y--; m += 12; }
    int32_t days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 730426;   /* 0 = 2000-01-01 */
    return (uint32_t)days * 1440u + time / 10000u * 60u + time / 100u % 100u;
}
/* contacts (not deleted) in the last span minutes before (date, time) */
CT_FN int ct_rate(const struct ctlog *L, uint32_t date, uint32_t time, int span)
{
    uint32_t now = ct_minute(date, time); int n = 0;
    for (int i = 0; i < L->nq; i++) { const struct ct_qso *o = &L->q[i];
        if (o->del) continue;
        uint32_t t = ct_minute(o->date, o->time);
        n += t <= now && now - t < (uint32_t)span; }
    return n;
}
CT_FN int ct_next_nr(const struct ctlog *L) { int n = 0; for (int i = 0; i < L->nq; i++) if (L->q[i].nr > n) n = L->q[i].nr; return n + 1; }
CT_FN int ct_find_nr(const struct ctlog *L, int nr) { for (int i = 0; i < L->nq; i++) if (L->q[i].nr == nr) return i; return -1; }

/* ---------------------------------------------------------------- ADIF records */
/* the exchange of o in ADIF's own fields of the kind (export and working log) */
CT_FN char *ct__kfields(const struct ctlog *L, const struct ct_qso *o, char *p, const char *e)
{
    char v[CT_EXLEN];
    if (o->bad || !o->exch[0]) return p;
    switch (L->kind) {
    case CT_FD: case CT_WFD: {
        int i = 0; while (o->exch[i] && o->exch[i] != ' ') i++;
        pl__cpy(v, o->exch, i + 1); p = pl__f(p, e, "CLASS", v);
        if (o->exch[i]) p = pl__f(p, e, "ARRL_SECT", o->exch + i + 1);
        break; }
    case CT_SERIAL: p = pl__f(p, e, "SRX", o->exch); break;
    case CT_STATE: if (!pl__eq(o->exch, "DX")) p = pl__f(p, e, "STATE", o->exch); break;
    case CT_CQZ: p = pl__f(p, e, "CQZ", o->exch); break;
    case CT_ITUZ: p = pl__f(p, e, "ITUZ", o->exch); break;
    case CT_GRID: p = pl__f(p, e, "GRIDSQUARE", o->exch); break;
    }
    return p;
}
/* the exchange we sent with o, as text ("599 12", "1B AL", "EM73") */
CT_FN void ct_sent_text(const struct ctlog *L, const struct ct_qso *o, char *out)
{
    char *p = out; *p = 0;
    if (ct_has_rst(L->kind)) { p = pl__ps(p, o->rs[0] ? o->rs : "599"); *p++ = ' '; *p = 0; }
    if (L->kind == CT_SERIAL) pl__pu(p, o->nr, 1); else pl__ps(p, L->sent);
}
CT_FN void ct_rcvd_text(const struct ctlog *L, const struct ct_qso *o, char *out)
{
    char *p = out; *p = 0;
    if (ct_has_rst(L->kind)) { p = pl__ps(p, o->rr[0] ? o->rr : "599"); *p++ = ' '; *p = 0; }
    pl__ps(p, o->exch);
}
CT_FN const char *ct_contest_id(const struct ctlog *L) { return L->name[0] ? L->name : CT_KIND[L->kind].cab[0] ? CT_KIND[L->kind].cab : CT_KIND[L->kind].id; }
/* one ADIF record of o; work: the working log's APP_ fields (log number, our number, FIX / DEL: what = 'E' / 'D') */
CT_FN int ct_adif(const struct ctlog *L, const struct ct_qso *o, int work, char what, char *b, int max)
{
    char v[40], *p = b, *e = b + max;
    p = pl__f(p, e, "STATION_CALLSIGN", L->me); p = pl__f(p, e, "CALL", o->call);
    pl__pu(v, o->date, 8); p = pl__f(p, e, "QSO_DATE", v); pl__pu(v, o->time, 6); p = pl__f(p, e, "TIME_ON", v);
    p = pl__f(p, e, "BAND", pl_band_name(o->band));
    if (o->khz) { char *z = pl__pu(v, o->khz / 1000u, 1); *z++ = '.'; pl__pu(z, o->khz % 1000u, 3); p = pl__f(p, e, "FREQ", v); }
    p = pl__f(p, e, "MODE", o->mode); p = pl__f(p, e, "SUBMODE", o->sub);
    p = pl__f(p, e, "RST_SENT", o->rs); p = pl__f(p, e, "RST_RCVD", o->rr);
    p = pl__f(p, e, "CONTEST_ID", ct_contest_id(L));
    if (L->kind == CT_SERIAL) { pl__pu(v, o->nr, 1); p = pl__f(p, e, "STX", v); }
    ct_sent_text(L, o, v); p = pl__f(p, e, "STX_STRING", v);
    if (!o->bad) { ct_rcvd_text(L, o, v); p = pl__f(p, e, "SRX_STRING", v); }
    p = ct__kfields(L, o, p, e);
    p = pl__f(p, e, "MY_GRIDSQUARE", L->grid);
    if (o->src == PL_SRC_FT) p = pl__f(p, e, "APP_BICAT_SRC", "FT");
    if (o->dupe) p = pl__f(p, e, "APP_BICAT_DUPE", "Y");
    if (o->bad) p = pl__f(p, e, "APP_BICAT_BAD", "Y");
    if (work) {
        pl__pu(v, L->logno, 1); p = pl__f(p, e, "APP_BICAT_CLOG", v);
        pl__pu(v, o->nr, 1); p = pl__f(p, e, "APP_BICAT_NR", v);
        pl__cpy(v, o->exch, sizeof v); p = pl__f(p, e, "APP_BICAT_EXCH", v);      /* as typed (also when BAD)        */
        if (what == 'E') p = pl__f(p, e, "APP_BICAT_EDIT", "Y");
        if (what == 'D') p = pl__f(p, e, "APP_BICAT_DEL", "Y");
    }
    if (!p || p + 8 > e) return -1;
    p = pl__ps(p, "<EOR>\r\n");
    return (int)(p - b);
}
static const char CT_HDR[] = "B-ICAT CONTEST log\r\n<ADIF_VER:5>3.1.4 <PROGRAMID:6>B-ICAT <PROGRAMVERSION:3>1.0 <EOH>\r\n";
CT_FN int ct__append(const char *rec, int n)
{
    int fresh = 1, fd = PL_OPEN(CT_LOG, 0);
    if (fd >= 0) { char c; fresh = PL_READ(fd, &c, 1) <= 0; PL_CLOSE(fd); }
    fd = PL_OPEN(CT_LOG, PL_O_APPEND);
    if (fd < 0) return fd;
    int err = 0, w;
    if (fresh && (w = PL_WRITE(fd, CT_HDR, sizeof CT_HDR - 1)) != (int)sizeof CT_HDR - 1) err = w < 0 ? w : PL_E_IO;
    if (!err && (w = PL_WRITE(fd, rec, (uint32_t)n)) != n) err = w < 0 ? w : PL_E_IO;
    PL_CLOSE(fd);
    return err;
}
/* the dupe and bad marks of q among the contacts before index upto */
CT_FN void ct__mark(const struct ctlog *L, struct ct_qso *q, int upto)
{
    char x[CT_EXLEN]; q->bad = (uint8_t)(ct_exch(L->kind, q->exch, x) != 0);
    if (!q->bad) pl__cpy(q->exch, x, sizeof q->exch);
    q->dupe = (uint8_t)(!q->bad && ct__dupe_upto(L, q->call, q->band, pl_mgroup(q->mode), upto));
}
/* a new contact: our number, band, dupe and bad marks, CONTEST.ADI, the list. The list index or an error (nothing logged:
 * PL_E_LIST, PL_E_CALL, CT_E_SENT (our own exchange is not set or wrong), PL_E_FULL, the file service's error) */
CT_FN int ct_log(struct ctlog *L, const struct ct_qso *q0)
{
    struct ct_qso q = *q0; pl__upper(q.call);
    if (!pl_call_ok(q.call)) return PL_E_CALL;
    if (L->nq >= L->maxq) return PL_E_LIST;
    char x[CT_EXLEN]; if (L->kind != CT_SERIAL && ct_exch(L->kind, L->sent, x)) return CT_E_SENT;
    q.band = pl_band(q.khz); q.nr = (uint16_t)ct_next_nr(L); q.del = 0;
    if (!q.rs[0] && ct_has_rst(L->kind)) pl__rst(q.rs, q.mode);
    if (!q.rr[0] && ct_has_rst(L->kind)) pl__rst(q.rr, q.mode);
    ct__mark(L, &q, L->nq);
    char b[600]; int n = ct_adif(L, &q, 1, 0, b, sizeof b);
    if (n < 0) return PL_E_IO;
    int r = ct__append(b, n); if (r) return r;
    L->q[L->nq] = q;
    return L->nq++;
}
/* every later contact's dupe mark again (after FIX / DEL changed an earlier one) */
CT_FN void ct__remark(struct ctlog *L) { for (int i = 0; i < L->nq; i++) if (!L->q[i].del) ct__mark(L, &L->q[i], i); }
/* FIX contact i: a new call, exchange and reports (NULL keeps); 0 or an error (nothing changed) */
CT_FN int ct_fix(struct ctlog *L, int i, const char *call, const char *exch, const char *rs, const char *rr)
{
    if (i < 0 || i >= L->nq || L->q[i].del) return PL_E_LIST;
    struct ct_qso q = L->q[i];
    if (call && call[0]) { pl__cpy(q.call, call, sizeof q.call); pl__upper(q.call); }
    if (!pl_call_ok(q.call)) return PL_E_CALL;
    if (exch) pl__cpy(q.exch, exch, sizeof q.exch);
    if (rs && rs[0]) pl__cpy(q.rs, rs, sizeof q.rs);
    if (rr && rr[0]) pl__cpy(q.rr, rr, sizeof q.rr);
    ct__mark(L, &q, i);
    char b[600]; int n = ct_adif(L, &q, 1, 'E', b, sizeof b);
    if (n < 0) return PL_E_IO;
    int r = ct__append(b, n); if (r) return r;
    L->q[i] = q; ct__remark(L);
    return 0;
}
CT_FN int ct_del(struct ctlog *L, int i)
{
    if (i < 0 || i >= L->nq || L->q[i].del) return PL_E_LIST;
    char b[600]; int n = ct_adif(L, &L->q[i], 1, 'D', b, sizeof b);
    if (n < 0) return PL_E_IO;
    int r = ct__append(b, n); if (r) return r;
    L->q[i].del = 1; ct__remark(L);
    return 0;
}

/* ---------------------------------------------------------------- reading the working log back */
struct ct__rd { struct ctlog *L; struct ct_qso q; uint32_t clog; char what; int full; };
CT_FN void ct__rd_clear(struct ct__rd *r)
{
    struct ct_qso *q = &r->q; q->call[0] = q->exch[0] = q->rs[0] = q->rr[0] = q->mode[0] = q->sub[0] = 0;
    q->date = q->time = q->khz = 0; q->nr = 0; q->band = q->src = q->dupe = q->bad = q->del = 0; r->clog = 0; r->what = 0;
}
CT_FN void ct__rd_cb(void *ctx, const char *t, const char *v, int vl)
{
    struct ct__rd *r = (struct ct__rd *)ctx; struct ct_qso *q = &r->q; struct ctlog *L = r->L; (void)vl;
    if (!v) {
        if (t[2] == 'R' && q->call[0] && q->nr && r->clog == L->logno) {
            q->band = pl_band(q->khz);
            int i = ct_find_nr(L, q->nr);
            if (r->what == 'D') { if (i >= 0) L->q[i].del = 1; }
            else if (i >= 0) L->q[i] = *q;                                           /* FIX (or a repeated record)  */
            else if (L->nq < L->maxq) L->q[L->nq++] = *q;
            else r->full = 1;
        }
        ct__rd_clear(r); return;
    }
    if (pl__eq(t, "CALL")) { pl__cpy(q->call, v, sizeof q->call); pl__upper(q->call); }
    else if (pl__eq(t, "QSO_DATE")) q->date = pl__num(v, 0);
    else if (pl__eq(t, "TIME_ON")) { q->time = pl__num(v, 0); if (pl__len(v) == 4) q->time *= 100u; }
    else if (pl__eq(t, "FREQ")) {
        uint32_t mhz = 0, k = 0; const char *p = v;
        while (*p >= '0' && *p <= '9') mhz = mhz * 10u + (uint32_t)(*p++ - '0');
        if (*p == '.') { p++; for (int j = 0; j < 3; j++) { k = k * 10u + (*p >= '0' && *p <= '9' ? (uint32_t)(*p - '0') : 0u); if (*p >= '0' && *p <= '9') p++; } }
        q->khz = mhz * 1000u + k;
    }
    else if (pl__eq(t, "MODE")) pl__cpy(q->mode, v, sizeof q->mode);
    else if (pl__eq(t, "SUBMODE")) pl__cpy(q->sub, v, sizeof q->sub);
    else if (pl__eq(t, "RST_SENT")) pl__cpy(q->rs, v, sizeof q->rs);
    else if (pl__eq(t, "RST_RCVD")) pl__cpy(q->rr, v, sizeof q->rr);
    else if (pl__eq(t, "APP_BICAT_EXCH")) pl__cpy(q->exch, v, sizeof q->exch);
    else if (pl__eq(t, "APP_BICAT_NR")) q->nr = (uint16_t)pl__num(v, 0);
    else if (pl__eq(t, "APP_BICAT_CLOG")) r->clog = pl__num(v, 0);
    else if (pl__eq(t, "APP_BICAT_SRC")) q->src = v[0] == 'F' ? PL_SRC_FT : PL_SRC_MAN;
    else if (pl__eq(t, "APP_BICAT_EDIT")) r->what = 'E';
    else if (pl__eq(t, "APP_BICAT_DEL")) r->what = 'D';
}
/* the contacts of the log in progress (L->logno) from CONTEST.ADI; how many (deleted ones are kept, marked) */
CT_FN int ct_load(struct ctlog *L)
{
    L->nq = 0;
    int fd = PL_OPEN(CT_LOG, 0); if (fd < 0) return 0;
    static struct ct__rd R; static struct adr A; char b[256]; int n;
    R.L = L; R.full = 0; ct__rd_clear(&R); adr_init(&A);
    while ((n = PL_READ(fd, b, sizeof b)) > 0) adr_feed(&A, b, n, ct__rd_cb, &R);
    PL_CLOSE(fd);
    ct__remark(L);
    return L->nq;
}

/* ---------------------------------------------------------------- the log in progress (CONTEST.STA) */
CT_FN int ct_save_sta(const struct ctlog *L)
{
    char b[160], *p = pl__ps(b, "# CONTEST.APP: the log in progress. Written by CONTEST.APP.\r\nlog=");
    p = pl__pu(p, L->logno, 1); p = pl__ps(p, "\r\nkind="); p = pl__ps(p, CT_KIND[L->kind].id);
    p = pl__ps(p, "\r\nsent="); p = pl__ps(p, L->sent); p = pl__ps(p, "\r\nstart=");
    p = pl__pu(p, L->start_date, 8); *p++ = ' '; p = pl__pu(p, L->start_time, 6); p = pl__ps(p, "\r\n");
    int fd = PL_OPEN(CT_STA, 1); if (fd < 0) return fd;
    int w = PL_WRITE(fd, b, (uint32_t)(p - b)); PL_CLOSE(fd);
    return w == (int)(p - b) ? 0 : w < 0 ? w : PL_E_IO;
}
/* CONTEST.STA into L (log number, kind, sent, start); 1 when it was there */
CT_FN int ct_load_sta(struct ctlog *L)
{
    char b[200]; int fd = PL_OPEN(CT_STA, 0), n = 0, r;
    if (fd < 0) return 0;
    while (n < (int)sizeof b - 1 && (r = PL_READ(fd, b + n, (uint32_t)(sizeof b - 1 - n))) > 0) n += r;
    PL_CLOSE(fd); b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char c = *e; *e = 0;
        if (l[0] == 'l' && l[1] == 'o' && l[2] == 'g' && l[3] == '=') { uint32_t v = pl__num(l + 4, 0); if (v) L->logno = v; }
        if (l[0] == 'k' && l[1] == 'i' && l[2] == 'n' && l[3] == 'd' && l[4] == '=') { int k = ct_kind_of(l + 5); if (k >= 0) L->kind = k; }
        if (l[0] == 's' && l[1] == 'e' && l[2] == 'n' && l[3] == 't' && l[4] == '=') pl__cpy(L->sent, l + 5, sizeof L->sent);
        if (l[0] == 's' && l[1] == 't' && l[2] == 'a' && l[3] == 'r' && l[4] == 't' && l[5] == '=') {
            char *p = l + 6; uint32_t d = 0, t = 0;
            while (*p >= '0' && *p <= '9') d = d * 10u + (uint32_t)(*p++ - '0');
            if (*p == ' ') { p++; while (*p >= '0' && *p <= '9') t = t * 10u + (uint32_t)(*p++ - '0'); }
            L->start_date = d; L->start_time = t;
        }
        *e = c; l = *e ? e + 1 : e;
    }
    return 1;
}
/* NEW: the next log (empty), of kind with our exchange sent, starting now */
CT_FN int ct_new(struct ctlog *L, int kind, const char *sent, uint32_t date, uint32_t time)
{
    L->logno++; L->nq = 0; L->kind = kind; pl__cpy(L->sent, sent, sizeof L->sent);
    char x[CT_EXLEN]; if (!ct_exch(kind, L->sent, x)) pl__cpy(L->sent, x, sizeof L->sent);
    L->start_date = date; L->start_time = time;
    return ct_save_sta(L);
}

/* ---------------------------------------------------------------- FT pick-up (ICAPQSO.ADI, written by the FT apps) */
struct ct__pick { struct ctlog *L; uint32_t d1, t1; int got, err; };
CT_FN int ct__pick_rec(struct pl__rd *r, void *ctx)
{
    struct ct__pick *k = (struct ct__pick *)ctx; struct ctlog *L = k->L; const struct pl_qso *f = &r->q;
    if (pl__before(f->date, f->time, L->start_date, L->start_time) || pl__before(k->d1, k->t1, f->date, f->time)) return 0;
    for (int i = 0; i < L->nq; i++) { const struct ct_qso *o = &L->q[i];
        if (o->src == PL_SRC_FT && o->date == f->date && o->time == f->time && pl__eq(o->call, f->call)) return 0; }
    struct ct_qso q; pl__cpy(q.call, f->call, sizeof q.call); q.date = f->date; q.time = f->time; q.khz = f->khz;
    pl__cpy(q.mode, f->mode[0] ? f->mode : "FT8", sizeof q.mode); pl__cpy(q.sub, f->sub, sizeof q.sub);
    pl__cpy(q.rs, f->rs, sizeof q.rs); pl__cpy(q.rr, f->rr, sizeof q.rr);
    pl__cpy(q.exch, L->kind == CT_GRID ? f->grid : "", sizeof q.exch);            /* a square is the GRID exchange   */
    q.src = PL_SRC_FT; q.dupe = q.bad = q.del = 0; q.nr = 0; q.band = 0; q.pad = 0;
    int i = ct_log(L, &q);
    if (i == PL_E_LIST || i == PL_E_FULL || i == PL_E_IO || i == CT_E_SENT) { k->err = i; return 1; }
    k->got += i >= 0;
    return 0;
}
/* contacts the FT apps logged between the log's start and (end_date, end_time), not taken before; how many (< 0: the
 * error that stopped it). Without an exchange they are BAD until FIX (GRID: their square is the exchange) */
CT_FN int ct_pickup(struct ctlog *L, uint32_t end_date, uint32_t end_time)
{
    if (!L->start_date) return 0;
    struct ct__pick k = { L, end_date, end_time, 0, 0 };
    pl__scan(0, PL_FT, ct__pick_rec, &k);
    return k.err ? k.err : k.got;
}

/* ---------------------------------------------------------------- export: Cabrillo 3.0 and ADIF */
struct ct_hdrv { const char *cat_op, *cat_assisted, *cat_band, *cat_mode, *cat_power, *cat_station, *cat_tx, *location, *operators, *club; };
struct ct_exp { char cab[18], adi[18]; int n, left, err; };
/* the files of the log in progress: LOGS\<FD><nnnn>.LOG and .ADI; e: what was written (n contacts, left = BAD ones
 * not in the Cabrillo file); 0 or the error */
CT_FN int ct_export(struct ctlog *L, const struct ct_hdrv *h, struct ct_exp *e)
{
    ct_stats(L);
    char *f = pl__ps(e->cab, "LOGS\\"); f = pl__ps(f, CT_KIND[L->kind].file); f = pl__pu(f, L->logno % 10000u, 4);
    pl__cpy(e->adi, e->cab, sizeof e->adi); pl__ps(f, ".LOG"); pl__ps(e->adi + (f - e->cab), ".ADI");
    e->n = e->left = 0; e->err = 0;
    static char b[1024]; char loc[CT_EXLEN];
    const char *location = h->location;
    if (!location[0] && (L->kind == CT_FD || L->kind == CT_WFD)) { int i = 0; while (L->sent[i] && L->sent[i] != ' ') i++; pl__cpy(loc, L->sent[i] ? L->sent + i + 1 : "", sizeof loc); location = loc; }
    if (!location[0] && L->kind == CT_STATE) location = L->sent;
    struct cab_hdr H = { ct_contest_id(L), L->me, location, h->cat_op, h->cat_assisted, h->cat_band, h->cat_mode, h->cat_power,
                         h->cat_station, h->cat_tx, h->operators, h->club, L->grid, "B-ICAT CONTEST 1.0", L->score };
    int fc = PL_OPEN(e->cab, 1); if (fc < 0) return e->err = fc;
    int fa = PL_OPEN(e->adi, 1); if (fa < 0) { PL_CLOSE(fc); return e->err = fa; }
    int n = cab_header(b, sizeof b, &H), w = 0;
    if (n < 0 || (w = PL_WRITE(fc, b, (uint32_t)n)) != n) e->err = n < 0 ? PL_E_IO : w < 0 ? w : PL_E_IO;
    if (!e->err && (w = PL_WRITE(fa, CT_HDR, sizeof CT_HDR - 1)) != (int)sizeof CT_HDR - 1) e->err = w < 0 ? w : PL_E_IO;
    for (int i = 0; i < L->nq && !e->err; i++) {
        const struct ct_qso *o = &L->q[i]; if (o->del) continue;
        n = ct_adif(L, o, 0, 0, b, sizeof b);
        if (n < 0 || (w = PL_WRITE(fa, b, (uint32_t)n)) != n) { e->err = n < 0 ? PL_E_IO : w < 0 ? w : PL_E_IO; break; }
        e->n++;
        if (o->bad) { e->left++; continue; }
        char s[CT_EXLEN + 8], r[CT_EXLEN + 8]; ct_sent_text(L, o, s); ct_rcvd_text(L, o, r);
        n = cab_qso(b, sizeof b, o->khz, cab_mode(o->mode), o->date, o->time, L->me, s, o->call, r);
        if (n < 0 || (w = PL_WRITE(fc, b, (uint32_t)n)) != n) { e->err = n < 0 ? PL_E_IO : w < 0 ? w : PL_E_IO; break; }
    }
    if (!e->err) { n = cab_end(b, sizeof b); if ((w = PL_WRITE(fc, b, (uint32_t)n)) != n) e->err = w < 0 ? w : PL_E_IO; }
    PL_CLOSE(fc); PL_CLOSE(fa);
    return e->err;
}
#endif
