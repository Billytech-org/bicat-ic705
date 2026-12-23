/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * B-BIT 2.3 QSO scripts and beacon / ID slots: the file (BBITSCR.TXT: parse, write, starter), the macro references and
 * the script state machine. Pure logic shared by the app (bbit2.c, Thumb-2) and its host test (test/t_scr.c): no
 * B-ICAT calls, no libc. Own code; the QSO shape follows ordinary keyboard-mode practice (CQ, a call, reports, RR,
 * 73 / SK; the over ends with K, KN, BK, SK or AR) as the B-BIT 2 manual describes it.
 *
 * A script maps each step of a QSO to a user macro of TXMEM.TXT and says how it goes out: off, offer (the macro is
 * highlighted and the operator taps it) or auto. Steps:
 *   cq       our CQ (the CQ repeat: listen window, count, schedule, rest as before)
 *   answer   our answer to a CQ heard (the station of the CQ becomes {DX})
 *   reply    our reply when our call is heard (the caller becomes {DX}; usually with our report)
 *   report   our report / exchange after their report (the answer path)
 *   confirm  RR / QSL
 *   close    73 / SK: the QSO is complete (logged, cooldown), back to CQ or to listening
 *   noans    optional: sent when {DX} stopped answering (attempt limit), then the script gives the station up
 * Order of our overs: after our CQ: reply, confirm, close; after their CQ: answer, report, confirm, close. A step that
 * is off is skipped. Their 73 / SK takes the script to close. Each of our overs waits for their over; none within the
 * wait time: the step again (attempts), then noans and give up. A macro reference is "3" (macro 3 of the script's
 * group), "Group:3", or a label: the first macro that contains it (the script's group first, then all groups).
 * anycall (contests): 0 off; 1 = while we call CQ a lone call sign is a caller, and the caller's next over must carry
 * our call or theirs (strict: a call-less over may be meant for someone else); 2 = also take a call-less exchange with
 * a report (TU 599 FN42) as the caller's over after our reply (the starter Contest script's default, owner 2026-12-11).
 * Needs bb2core.h (bb_isrst) included first, as the app and the test do. */
#ifndef BBSCR_H
#define BBSCR_H
#include <stdint.h>

#define BS_NSCR  8                                      /* script slots                                             */
#define BS_NBCN  4                                      /* beacon / ID slots                                        */
#define BS_NSTEP 7
#define BS_REFN  16
#define BS_TXTN  64
enum { BS_CQ, BS_ANSWER, BS_REPLY, BS_REPORT, BS_CONFIRM, BS_CLOSE, BS_NOANS };
enum { BS_OFF, BS_OFFER, BS_AUTO };
static const char *const BS_STEP[BS_NSTEP] = { "cq", "answer", "reply", "report", "confirm", "close", "noans" };
static const char *const BS_HOW[3] = { "off", "offer", "auto" };
struct bs_step { uint8_t how; char ref[BS_REFN]; };
struct bs_script { char name[16], grp[16]; uint8_t anycall; struct bs_step s[BS_NSTEP]; };
struct bs_beacon { char name[16], text[BS_TXTN]; uint16_t every; uint8_t max; };   /* every: minutes; max 0 = no limit */
struct bs_file { struct bs_script sc[BS_NSCR]; struct bs_beacon bc[BS_NBCN]; };

/* ---------------------------------------------------------------- small helpers (own, no libc) */
static int bs__up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int bs__ieq(const char *a, const char *b) { while (*a && bs__up(*a) == bs__up(*b)) { a++; b++; } return !*a && !*b; }
static int bs__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int bs__has(const char *h, const char *n)        /* case-blind "contains"                                     */
{
    if (!n[0]) return 0;
    for (; *h; h++) { int i = 0; while (n[i] && bs__up(h[i]) == bs__up(n[i])) i++; if (!n[i]) return 1; }
    return 0;
}
static void bs__cpy(char *d, const char *s, const char *e, int max) { int i = 0; while (s < e && *s && i < max - 1) d[i++] = *s++; d[i] = 0; }
static char *bs__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *bs__pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int bs__num(const char *s) { int v = 0; while (*s == ' ') s++; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return v; }

/* ---------------------------------------------------------------- BBITSCR.TXT */
static const char BS_HDR[] =
    "# B-BIT 2 QSO scripts and beacons (BBITSCR.TXT). Edit on the radio (MEM > SCRIPTS) or here; # = comment.\r\n"
    "# [script NAME]: group=TXMEM group of the macros; one line per step: cq answer reply report confirm close noans\r\n"
    "#   = off | offer | auto, then the macro: 3 (number in the group), Group:3, or a label (the first macro that\r\n"
    "#   contains it). anycall=1: during CQ a lone call sign counts as a caller (contests); anycall=2: also take\r\n"
    "#   their exchange without a call (TU 599 FN42) after our reply. [beacon NAME]: text=\r\n"
    "#   ({CALL} {LOC}), every= minutes, max= transmissions (0 = no limit). Manual: BBIT2_MANUAL.md chapter 16.\r\n";
/* the starter (the app writes it with bs_section when the file is missing): per script its name, group, anycall and
 * per step how << 4 | macro number (0 = none) in the group; the macros of the Scripts group are BS_MACROS below */
struct bs_seed { const char *name, *grp; uint8_t anycall, st[BS_NSTEP]; };
#define O(n) (0x10 | (n))                               /* offer macro n                                            */
#define U(n) (0x20 | (n))                               /* auto macro n                                             */
static const struct bs_seed BS_SEED[BS_NSCR] = {
    { "Ragchew", "Scripts", 0, { U(1), O(5), O(6), O(7), O(8), O(9), 0 } },
    { "Quick QSO", "Scripts", 0, { U(1), U(5), U(6), U(7), 0, U(9), U(12) } },
    { "Contest", "Scripts", 2, { U(4), 0, U(10), 0, 0, U(11), 0 } },
    { "DX", "Scripts", 0, { U(2), U(5), U(6), U(7), 0, U(9), U(12) } },
    { "POTA/SOTA", "Scripts", 0, { U(3), U(5), U(6), U(7), 0, U(9), 0 } },
    { "Hunt", "Scripts", 0, { 0, U(5), O(6), U(7), 0, U(9), 0 } },
    { "Custom 1", "B-Bit", 0, { U(1), 0, O(2), 0, 0, O(3), 0 } },
    { "Custom 2", "Scripts", 0, { O(1), O(5), O(6), O(7), O(8), O(9), O(12) } } };
#undef O
#undef U
static const struct { const char *name, *text; uint8_t every, max; } BS_BSEED[BS_NBCN] = {
    { "ID", "DE {CALL} {CALL} {LOC}", 10, 6 }, { "Beacon", "{CALL} {LOC} B-ICAT IC-705 BEACON", 15, 4 },
    { "QRV", "QRV {CALL} PSE K", 5, 3 }, { "Custom", "", 10, 0 } };
static void bs__sc(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static void bs_seed(struct bs_file *F)
{
    for (unsigned i = 0; i < sizeof *F; i++) ((char *)F)[i] = 0;
    for (int k = 0; k < BS_NSCR; k++) {
        struct bs_script *S = &F->sc[k]; const struct bs_seed *d = &BS_SEED[k];
        bs__sc(S->name, d->name, 16); bs__sc(S->grp, d->grp, 16); S->anycall = d->anycall;
        for (int s = 0; s < BS_NSTEP; s++) { S->s[s].how = (uint8_t)(d->st[s] >> 4); if (d->st[s] & 15) bs__pu(S->s[s].ref, d->st[s] & 15u); }
    }
    for (int k = 0; k < BS_NBCN; k++) { bs__sc(F->bc[k].name, BS_BSEED[k].name, 16); bs__sc(F->bc[k].text, BS_BSEED[k].text, BS_TXTN);
                                        F->bc[k].every = BS_BSEED[k].every; F->bc[k].max = BS_BSEED[k].max; }
}
/* the TXMEM.TXT group the starter scripts use (added once by the app when it writes the starter and TXMEM.TXT has room);
 * 2.4: the reports are {RST}, the measured report (bbrpt.h) */
#define BS_GROUP "Scripts"
static const char *const BS_MACROS[12] = {
    "CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K", "CQ DX CQ DX DE {CALL} {CALL} DX K", "CQ POTA SOTA DE {CALL} {CALL} {LOC} K",
    "CQ TEST {CALL} {CALL} TEST", "{DX} DE {CALL} {CALL} K", "{DX} DE {CALL} TNX FER CALL UR {RST} {RST} QTH {LOC} BK",
    "{DX} DE {CALL} R R UR {RST} {RST} QTH {LOC} BK", "{DX} DE {CALL} RR TNX FER RPT ES QSO BK", "{DX} DE {CALL} TNX QSO 73 GL SK",
    "{DX} {RST} {LOC} {LOC}", "TU {CALL} TEST", "QRZ? DE {CALL} K" };

/* the text: 0 = read, 1 = more sections than slots (the editor is read only: a save would drop them) */
static int bs_parse(struct bs_file *F, const char *t)
{
    for (unsigned i = 0; i < sizeof *F; i++) ((char *)F)[i] = 0;
    for (int i = 0; i < BS_NBCN; i++) F->bc[i].every = 10;
    int cs = -1, cb = -1, ns = 0, nb = 0, over = 0;
    for (const char *l = t; *l; ) {
        const char *e = l; while (*e && *e != '\n') e++;
        const char *n = *e ? e + 1 : e;
        while (e > l && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
        while (l < e && (*l == ' ' || *l == '\t')) l++;
        if (l < e && *l == '[') {
            const char *q = l + 1, *r = e; if (r > q && r[-1] == ']') r--;
            int sc = (e - q > 7 && bs__up(q[0]) == 'S' && bs__up(q[1]) == 'C' && bs__up(q[2]) == 'R' && bs__up(q[3]) == 'I' && bs__up(q[4]) == 'P' && bs__up(q[5]) == 'T' && q[6] == ' ');
            int bc = (e - q > 7 && bs__up(q[0]) == 'B' && bs__up(q[1]) == 'E' && bs__up(q[2]) == 'A' && bs__up(q[3]) == 'C' && bs__up(q[4]) == 'O' && bs__up(q[5]) == 'N' && q[6] == ' ');
            cs = cb = -1;
            if (sc) { if (ns < BS_NSCR) { cs = ns++; bs__cpy(F->sc[cs].name, q + 7, r, 16); } else over = 1; }
            else if (bc) { if (nb < BS_NBCN) { cb = nb++; bs__cpy(F->bc[cb].name, q + 7, r, 16); } else over = 1; }
        } else if (l < e && *l != '#') {
            const char *v = l; while (v < e && *v != '=') v++;
            if (v < e) {
                char k[12]; const char *ke = v; while (ke > l && ke[-1] == ' ') ke--;
                bs__cpy(k, l, ke, sizeof k); v++; while (v < e && *v == ' ') v++;
                if (cs >= 0) {
                    struct bs_script *S = &F->sc[cs];
                    if (bs__ieq(k, "group")) bs__cpy(S->grp, v, e, 16);
                    else if (bs__ieq(k, "anycall")) S->anycall = (uint8_t)(*v == '2' ? 2 : *v == '1');
                    else for (int s = 0; s < BS_NSTEP; s++) if (bs__ieq(k, BS_STEP[s])) {
                        const char *w = v; while (w < e && *w != ' ') w++;
                        char h[8]; bs__cpy(h, v, w, sizeof h); S->s[s].how = BS_OFF;
                        for (int j = 0; j < 3; j++) if (bs__ieq(h, BS_HOW[j])) S->s[s].how = (uint8_t)j;
                        while (w < e && *w == ' ') w++;
                        bs__cpy(S->s[s].ref, w, e, BS_REFN);
                    }
                } else if (cb >= 0) {
                    struct bs_beacon *B = &F->bc[cb];
                    if (bs__ieq(k, "text")) bs__cpy(B->text, v, e, BS_TXTN);
                    else if (bs__ieq(k, "every")) { int x = bs__num(v); B->every = (uint16_t)(x < 1 ? 1 : x > 1440 ? 1440 : x); }
                    else if (bs__ieq(k, "max")) { int x = bs__num(v); B->max = (uint8_t)(x > 99 ? 99 : x); }
                }
            }
        }
        l = n;
    }
    for (int i = 0; i < BS_NSCR; i++) if (!F->sc[i].name[0]) { char *p = bs__ps(F->sc[i].name, "Script "); bs__pu(p, (uint32_t)i + 1u); }
    for (int i = 0; i < BS_NBCN; i++) if (!F->bc[i].name[0]) { char *p = bs__ps(F->bc[i].name, "Beacon "); bs__pu(p, (uint32_t)i + 1u); }
    return over;
}
/* one section as text (k = 0 .. BS_NSCR - 1 scripts, then the beacons); returns its length (b: 512 bytes) */
static int bs_section(const struct bs_file *F, int k, char *b)
{
    char *p = b;
    if (k < BS_NSCR) {
        const struct bs_script *S = &F->sc[k];
        p = bs__ps(p, "[script "); p = bs__ps(p, S->name); p = bs__ps(p, "]\r\ngroup="); p = bs__ps(p, S->grp); p = bs__ps(p, "\r\n");
        if (S->anycall) { p = bs__ps(p, "anycall="); *p++ = (char)('0' + S->anycall); p = bs__ps(p, "\r\n"); }
        for (int s = 0; s < BS_NSTEP; s++) {
            p = bs__ps(p, BS_STEP[s]); *p++ = '='; p = bs__ps(p, BS_HOW[S->s[s].how % 3]);
            if (S->s[s].ref[0]) { *p++ = ' '; p = bs__ps(p, S->s[s].ref); }
            p = bs__ps(p, "\r\n");
        }
    } else {
        const struct bs_beacon *B = &F->bc[k - BS_NSCR];
        p = bs__ps(p, "[beacon "); p = bs__ps(p, B->name); p = bs__ps(p, "]\r\ntext="); p = bs__ps(p, B->text);
        p = bs__ps(p, "\r\nevery="); p = bs__pu(p, B->every); p = bs__ps(p, "\r\nmax="); p = bs__pu(p, B->max); p = bs__ps(p, "\r\n");
    }
    return (int)(p - b);
}

/* ---------------------------------------------------------------- macro references (TXMEM.TXT, struct txmem) */
static int bs__grp(const struct txmem *T, const char *name)
{
    for (int g = 0; g < T->ng; g++) if (bs__ieq(T->gname[g], name)) return g;
    return -1;
}
/* ref -> group g, macro m (0-based); grp: the script's group ("" or missing: the group shown, cur); 0 or -1 */
static int bs_resolve(const struct txmem *T, const char *grp, const char *ref, int cur, int *g, int *m)
{
    if (!T || !T->ng || !ref[0]) return -1;
    const char *c = ref; while (*c && *c != ':') c++;
    int gi = -1; const char *r = ref;
    if (*c) { char gn[16]; bs__cpy(gn, ref, c, sizeof gn); gi = bs__grp(T, gn); if (gi < 0) return -1; r = c + 1; }
    else if (grp[0]) gi = bs__grp(T, grp);
    if (gi < 0) gi = cur < T->ng ? cur : 0;
    int dig = r[0] != 0; for (const char *q = r; *q; q++) if (*q < '0' || *q > '9') dig = 0;
    if (dig) { int k = bs__num(r); if (k < 1 || k > T->n[gi]) return -1; *g = gi; *m = k - 1; return 0; }
    for (int i = 0; i < T->n[gi]; i++) if (bs__has(T->m[gi][i], r)) { *g = gi; *m = i; return 0; }
    if (*c) return -1;
    for (int x = 0; x < T->ng; x++) for (int i = 0; i < T->n[x]; i++) if (bs__has(T->m[x][i], r)) { *g = x; *m = i; return 0; }
    return -1;
}

/* ---------------------------------------------------------------- the script state machine */
enum { BR_IDLE, BR_CQ, BR_HUNT, BR_WAIT, BR_OFFER };
enum { BA_NONE, BA_SEND, BA_OFFER, BA_DONE, BA_GIVEUP, BA_IGNORE };
struct bs_run {
    uint8_t st, home, path, step, tries, last_how;      /* home: BR_CQ / BR_HUNT; path 0: after our CQ, 1: after theirs */
    uint8_t last_ok;                                     /* the last QSO was completed (1) or given up (0)            */
    char dx[12], last[12], why[48];                      /* the station; the last one worked (ignored for 2 min)     */
    uint32_t t_wait, t_last, ov_last;                    /* ms ticks: our over ended, last QSO done, last character  */
    uint8_t ov_n, ov_me, ov_dx, ov_cq, ov_73, ov_end, ov_de, ov_other, ov_rst;   /* the over being received (ov_rst: a
                                                                                    report: 599, 5NN)                 */
    char ov_call[12], ov_first[12];                      /* the call after DE; the first call of the over            */
};
struct bs_cfg { uint32_t wait_ms, gap_ms; uint8_t tries; };   /* wait for their over; silence that ends an over; attempts */

static void bs_ov_reset(struct bs_run *R) { R->ov_n = R->ov_me = R->ov_dx = R->ov_cq = R->ov_73 = R->ov_end = R->ov_de = R->ov_other = R->ov_rst = 0; R->ov_call[0] = R->ov_first[0] = 0; }
static void bs_halt(struct bs_run *R) { R->st = BR_IDLE; R->dx[0] = 0; bs_ov_reset(R); }
/* start the script (CQ press): CQ when its cq step is on, else listening for CQs to answer; -1: neither */
static int bs_start(struct bs_run *R, const struct bs_script *S)
{
    bs_halt(R); R->tries = 0; R->why[0] = 0;
    if (S->s[BS_CQ].how != BS_OFF) R->st = BR_CQ;
    else if (S->s[BS_ANSWER].how != BS_OFF) R->st = BR_HUNT;
    else return -1;
    R->home = R->st; return 0;
}
/* every received word (upper case); me: our call; iscall / mycall: bb2core.h's tests */
static void bs_word(struct bs_run *R, const char *w, const char *me, int (*iscall)(const char *), int (*mycall)(const char *, const char *))
{
    if (R->st == BR_IDLE || !w[0]) return;
    R->ov_n++;
    if (mycall(w, me)) { R->ov_me = 1; R->ov_de = 0; R->ov_end = 0; return; }
    if (bs__eq(w, "DE")) { R->ov_de = 1; R->ov_end = 0; return; }
    if (bs__eq(w, "CQ") || bs__eq(w, "QRZ") || bs__eq(w, "QRZ?")) { R->ov_cq = 1; R->ov_end = 0; return; }
    if (bs__eq(w, "K") || bs__eq(w, "KN") || bs__eq(w, "BK") || bs__eq(w, "SK") || bs__eq(w, "AR")) { R->ov_end = 1; R->ov_de = 0; if (w[0] == 'S') R->ov_73 = 1; return; }
    if (bs__eq(w, "73")) { R->ov_73 = 1; return; }
    R->ov_end = 0;
    if (iscall(w)) {                                     /* after DE: the last of the calls in a row ("DE J1ABC K1ABC":
                                                            the first copy is the one the decoder garbles most)      */
        if (R->dx[0] && bs__eq(w, R->dx)) R->ov_dx = 1;
        if (!R->ov_first[0]) bs__cpy(R->ov_first, w, w + 11, 12);
        if (R->ov_de) bs__cpy(R->ov_call, w, w + 11, 12);
        return;
    }
    if (bb_isrst(w)) R->ov_rst = 1;
    R->ov_de = 0; R->ov_other++;
}
static void bs_char(struct bs_run *R, uint32_t now) { R->ov_last = now; }
/* the next of our overs after step cur (h73: they sent 73 / SK: straight to close); -1 = none (the QSO is complete) */
static int bs_next(const struct bs_script *S, int path, int cur, int h73)
{
    static const uint8_t P0[3] = { BS_REPLY, BS_CONFIRM, BS_CLOSE }, P1[4] = { BS_ANSWER, BS_REPORT, BS_CONFIRM, BS_CLOSE };
    const uint8_t *o = path ? P1 : P0; int n = path ? 4 : 3, i = 0;
    while (i < n && o[i] != cur) i++;
    if (cur == BS_CLOSE) return -1;
    if (h73 && S->s[BS_CLOSE].how != BS_OFF) return BS_CLOSE;
    for (int j = i + 1; j < n; j++) if (S->s[o[j]].how != BS_OFF) return o[j];
    return -1;
}
/* go to step k: BA_SEND (auto), BA_OFFER (offer: R->step is the offered one), BA_DONE (nothing left) */
static int bs__go(struct bs_run *R, const struct bs_script *S, int k)
{
    R->step = (uint8_t)k; R->last_how = S->s[k].how;
    if (S->s[k].how == BS_AUTO) { R->st = BR_WAIT; return BA_SEND; }
    if (S->s[k].how == BS_OFFER) { R->st = BR_OFFER; return BA_OFFER; }
    return BA_DONE;
}
/* once per main-loop pass: what to do now. refuse(call): 0 = may be worked, else the reason (cooldown, worked) */
static int bs_tick(struct bs_run *R, const struct bs_script *S, const struct bs_cfg *C, uint32_t now, const char *me,
                   const char *(*refuse)(const char *))
{
    if (R->st == BR_IDLE) return BA_NONE;
    int ended = R->ov_n && ((R->ov_end && now - R->ov_last >= 1500u) || now - R->ov_last >= C->gap_ms);
    if (ended) {
        const char *who = R->ov_call[0] ? R->ov_call : R->ov_first;
        int act = BA_NONE;
        char call[12]; bs__cpy(call, who, who + 11, 12);
        int recent = R->last[0] && bs__eq(call, R->last) && now - R->t_last < 120000u;
        if (R->st == BR_CQ || R->st == BR_HUNT) {
            int to_us = R->ov_me || (R->st == BR_CQ && S->anycall && !R->ov_cq && R->ov_other <= 1);
            int k = -1, path = 0;
            if (to_us && call[0] && !bs__eq(call, me) && S->s[BS_REPLY].how != BS_OFF) { k = BS_REPLY; path = 0; }
            else if (R->ov_cq && !R->ov_me && call[0] && S->s[BS_ANSWER].how != BS_OFF) { k = BS_ANSWER; path = 1; }
            if (k >= 0) {
                /* a station given up a moment ago is in its cooldown, not "worked" (emulator 2026-12-10) */
                const char *why = recent && R->last_ok ? "worked just now" : refuse ? refuse(call) : 0;
                if (!why && recent) why = "no answer just now";
                if (why) { char *p = bs__ps(R->why, call); p = bs__ps(p, ": not called, "); int i = 0;
                           while (why[i] && p < R->why + sizeof R->why - 1) *p++ = why[i++];
                           *p = 0; act = BA_IGNORE; }
                else { bs__cpy(R->dx, call, call + 11, 12); R->path = (uint8_t)path; R->tries = 0; act = bs__go(R, S, k); }
            }
        } else if (R->st == BR_WAIT || R->st == BR_OFFER) {
            /* anycall=2: the caller's exchange after our reply may come without any call (TU 599 FN42) */
            int xch = S->anycall == 2 && R->step == BS_REPLY && R->ov_rst && !R->ov_first[0] && !R->ov_cq;
            if (R->ov_me || R->ov_dx || xch) {
                int k = bs_next(S, R->path, R->step, R->ov_73);
                if (R->st == BR_OFFER && R->ov_73 && S->s[BS_CLOSE].how != BS_OFF) k = BS_CLOSE;
                else if (R->st == BR_OFFER) k = -2;                 /* still offered: their repeat changes nothing      */
                if (k >= 0) { R->tries = 0; act = bs__go(R, S, k); }
                else if (k == -1) act = BA_DONE;
                R->t_wait = now;
            }
        }
        bs_ov_reset(R);
        return act;
    }
    if (R->st == BR_WAIT && R->t_wait != 0xffffffffu && now - R->t_wait >= C->wait_ms && now - R->ov_last >= C->gap_ms) {   /* no answer */
        R->t_wait = now;
        if (R->step == BS_NOANS) return BA_GIVEUP;
        if (++R->tries < C->tries) return R->last_how == BS_AUTO ? BA_SEND : BA_OFFER;
        if (S->s[BS_NOANS].how != BS_OFF) { R->tries = 0; return bs__go(R, S, BS_NOANS); }
        return BA_GIVEUP;
    }
    return BA_NONE;
}
/* our over (the script's step, an offered macro the operator tapped, or anything the operator sent while a QSO runs)
 * went out in full: wait for their answer. BA_DONE after close, BA_GIVEUP after noans, else BA_NONE */
static int bs_sent(struct bs_run *R, uint32_t now, int step)
{
    if (R->st != BR_WAIT && R->st != BR_OFFER) return BA_NONE;
    R->t_wait = now; bs_ov_reset(R);
    if (step >= 0) { R->step = (uint8_t)step; R->st = BR_WAIT; }
    if (step == BS_CLOSE) return BA_DONE;
    if (step == BS_NOANS) return BA_GIVEUP;
    return BA_NONE;
}
/* the QSO is over (ok: done, 0: given up): back to where the script started (CQ or listening) */
static void bs_end(struct bs_run *R, uint32_t now, int ok)
{
    bs__cpy(R->last, R->dx, R->dx + 11, 12); R->t_last = now; R->last_ok = (uint8_t)(ok != 0);
    R->dx[0] = 0; R->st = R->home; R->tries = 0; bs_ov_reset(R);
}
/* the operator touched a call while the script runs: while it calls CQ, a caller (reply); else a station whose CQ was
 * heard (answer); a step that is off: the operator's own over comes first */
static int bs_pick(struct bs_run *R, const struct bs_script *S, const char *call)
{
    if (R->st == BR_IDLE) return BA_NONE;
    int k = R->st == BR_CQ ? BS_REPLY : BS_ANSWER;
    bs__cpy(R->dx, call, call + 11, 12); R->path = (uint8_t)(k == BS_ANSWER); R->tries = 0; bs_ov_reset(R);
    if (S->s[k].how == BS_OFF) { R->step = (uint8_t)k; R->st = BR_WAIT; R->t_wait = 0xffffffffu; return BA_NONE; }
    return bs__go(R, S, k);
}
#endif
