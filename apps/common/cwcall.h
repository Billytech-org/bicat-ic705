/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the Morse signs of Recommendation ITU-R M.1677-1 Part I 1.1 (apps/common/morse.h CW_TAB); the
 * amateur call sign form of the ITU Radio Regulations Art. 19.68-19.69 (prefix with a digit, then a suffix); edit
 * distance (V. I. Levenshtein, 1965) over a sign's dots and dashes; a per-position medoid vote (the character with
 * the least total distance to every reading). Own code, no outside source (docs/research/CWKEY_PRO_COMPARISON.md:
 * the idea "a call is sent two or three times: add the readings up" is general CW practice, CWK PRO's manual
 * describes the same idea in words; nothing of theirs was read but their user manual and web page).
 *
 * CW call sign assistant for one decoded text stream (CWDX: one per signal). Header-only, no libc, no malloc.
 *
 *  cc_eldist(a, b)        dots-and-dashes edit distance of two signs (E/I 1, N/D 1, 5/4 1; 9 = not comparable)
 *  cc_shape(w)            1 when w has the form of a call sign (3-10 of A-Z 0-9 /, a digit between, not a report,
 *                         not only E I S H T 5: the signs noise prints)
 *  cc_word_ok(w)          the word is a usual CW word, report or number (CQ DE TU 5NN 599 73 NAME ...)
 *  cc_split(w, out)       calls glued to a neighbour at a lost word gap (DEN0W, EEN0Q, N0LCEN0LC): 0-2 calls
 *  struct cc_lane L; cc_init(&L, has, u);  cc_put(&L, c, t_ms)  ->  calls judged in the word just ended (0-2):
 *      L.ev[i] / L.evtr[i]; L.last / L.ltrust = the last of them
 *      (L.best / L.trust: the call shown for the signal; a sure call (trust >= 2) stays until another sure one)
 *      Every call-shaped word is a reading. Readings of the same length that differ by at most CC_MAXD elements in
 *      a position, in at most one position (two from 5 characters, 2 x CC_MAXD elements in all) are the same call:
 *      per position the medoid of the readings is taken; where two readings disagree (a tie) the call list may pick
 *      the one combination it knows ("two half-ruined listens give the call").
 *      trust 1 = one reading, or a tie nothing decided; 2 = several readings that agree after the vote, or one of 5+
 *      characters the call list confirms; 3 = two identical readings, or agreeing readings the list knows too. A single reading
 *      one element away from exactly one list call is snapped to it (trust 1, shown as "maybe").
 *      A call split in two at a long letter gap ("N0X YZ") is joined when the joined word matches an earlier reading
 *      or the call list.
 *      has(u, call): optional call list (MASTER.SCP through apps/common/scp.h; 0 = none): 1 = known.
 *  cc_spot(&L, call, t, out) / cc_spot_ready(&L, t, out)   a CQ spot waits until its call is sure (trust >= 2)
 *  cc_trust_text(txt)     0..100: the share of the text's letters in usual words, numbers or call-shaped words
 *                         (noise prints E I T S H N 5 runs: low).
 */
#ifndef APP_CWCALL_H
#define APP_CWCALL_H
#ifndef CC_FN
#define CC_FN static        /* an app may make these Thumb-2 and out of line (window room) */
#endif
#include <stdint.h>
#include "morse.h"

#define CC_W     11                       /* longest call kept + NUL                                          */
#define CC_OBS   8                        /* readings kept per signal                                         */
#define CC_MAXD  2                        /* elements a position may differ by                               */
#define CC_AGE   180000u                  /* a reading older than this (ms) is not voted with                 */

CC_FN int cc__len(const char *s) { int n = 0; while (s[n]) n++; return n; }
CC_FN int cc__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
CC_FN void cc__cpy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }

/* elements of a sign as 0 / 1 (dash), n = count; 0 when c has no sign */
CC_FN int cc__els(int c, uint8_t *e)
{
    int code = cw_code(c), n = 0, top = 7;
    if (!code) return 0;
    while (top > 0 && !(code >> top & 1)) top--;
    for (int b = top - 1; b >= 0; b--) e[n++] = (uint8_t)(code >> b & 1);
    return n;
}

CC_FN int cc_eldist(int a, int b)
{
    if (a == b) return 0;
    uint8_t x[8], y[8]; int n = cc__els(a, x), m = cc__els(b, y);
    if (!n || !m) return 9;
    int d[9][9];
    for (int i = 0; i <= n; i++) d[i][0] = i;
    for (int j = 0; j <= m; j++) d[0][j] = j;
    for (int i = 1; i <= n; i++) for (int j = 1; j <= m; j++) {
        int v = d[i - 1][j - 1] + (x[i - 1] != y[j - 1]), u = d[i - 1][j] + 1, w = d[i][j - 1] + 1;
        d[i][j] = v < u ? (v < w ? v : w) : (u < w ? u : w);
    }
    return d[n][m];
}

CC_FN int cc_word_ok(const char *w)      /* usual CW words, Q codes and reports                              */
{
    static const char *const K[] = { "CQ", "DE", "K", "KN", "BK", "SK", "AR", "R", "RR", "TU", "TNX", "TKS", "FB",
        "UR", "RST", "5NN", "599", "579", "559", "449", "NAME", "OP", "QTH", "ES", "HR", "HW", "HW?", "GM", "GA", "GE",
        "GN", "DR", "OM", "YL", "73", "72", "88", "TEST", "QRZ", "QRZ?", "QRL", "QRL?", "QSL", "QSO", "QRP", "QRO",
        "QSB", "QRM", "QRN", "QRS", "QRQ", "QSY", "AGN", "AGN?", "PSE", "NR", "NR?", "CL", "CL?", "CALL", "FER", "WX",
        "RIG", "ANT", "PWR", "W", "WATTS", "SRI", "CUL", "GL", "BCNU", "EE", "UP", "DN", "QRX", "POTA", "SOTA", "DX",
        "TEMP", "CFM", "INFO", "BURO", "LOTW", "AGE", "ABT", "AND", "THE", "IS", "MY", "YR", "VY", "TNX", "QRT", "5NNTU",
        "TU5NN", "ENN", "<SK>", "<KA>", "<AS>", "<SN>", 0 };
    for (int i = 0; K[i]; i++) if (cc__eq(w, K[i])) return 1;
    int n = 0, dig = 0, cut = 0;           /* numbers, cut numbers (5NN, 1TT), RST 3 digits                     */
    for (; w[n]; n++) { if (w[n] >= '0' && w[n] <= '9') dig++; else if (w[n] == 'N' || w[n] == 'T' || w[n] == 'O') cut++; else return 0; }
    for (int i = 1; i + 1 < n; i++)        /* letter, digit, letter: a call (N0O), not a cut number (5NN, TT7)  */
        if (w[i] >= '0' && w[i] <= '9' && w[i - 1] >= 'A' && w[i + 1] >= 'A') return 0;
    if (n < 3 && !(w[0] >= '0' && w[0] <= '9')) return 0;   /* N0, T1: not numbers                               */
    return n && dig && dig + cut == n && n <= 5;
}

CC_FN int cc_shape(const char *w)
{
    int n = 0, dig = 0, let = 0;
    for (; w[n]; n++) {
        char c = w[n];
        if (c >= '0' && c <= '9') dig++;
        else if (c >= 'A' && c <= 'Z') let++;
        else if (c != '/') return 0;
    }
    if (n < 3 || n > CC_W - 1 || !dig || !let || w[0] == '/' || w[n - 1] == '/') return 0;
    if (cc_word_ok(w)) return 0;
    int shortel = 0;                       /* only E I S H T 5: the letters noise prints                         */
    for (int i = 0; i < n; i++) { char c = w[i]; shortel += c == 'E' || c == 'I' || c == 'S' || c == 'H' || c == 'T' || c == '5'; }
    if (shortel == n) return 0;
    int lead = 0; while (w[lead] >= '0' && w[lead] <= '9') lead++;
    if (lead >= 2) return 0;
    int ld = 0;                            /* letter -> digit steps between two slashes: a call has one (N0LCEN0LC: two) */
    for (int i = 1; i < n; i++) {
        if (w[i] == '/') ld = 0;
        else if (w[i] >= '0' && w[i] <= '9' && w[i - 1] >= 'A' && w[i - 1] <= 'Z' && ++ld > 1) return 0;
    }
    for (int i = 1; i < n - 1; i++)
        if (w[i] >= '0' && w[i] <= '9' && w[i + 1] >= 'A' && w[i + 1] <= 'Z') return 1;
    return 0;
}

/* the rest of a word around a call: nothing, a usual word, or one or two E / T / I (noise dots at a lost gap) */
CC_FN int cc__glue(const char *w, int a, int b)
{
    if (a >= b) return 1;
    char t[16]; int n = 0, junk = 1;
    if (b - a > 15) return 0;
    for (int i = a; i < b; i++) { t[n++] = w[i]; junk &= w[i] == 'E' || w[i] == 'T' || w[i] == 'I'; }
    t[n] = 0;
    return (junk && n <= 2) || cc_word_ok(t);
}
/* calls glued to their neighbours where a word gap was lost (DEN0W, EEN0Q, N0LCEN0LC): 0-2 calls into out[] */
CC_FN int cc_split(const char *w, char out[2][CC_W])
{
    int n = cc__len(w), bi = -1, bj = -1;
    char t[CC_W];
    if (cc_shape(w)) {                    /* call-shaped, but 3+ letters before the digit: DE / EE / TU glued in front */
        int pre = 0; while (w[pre] >= 'A' && w[pre] <= 'Z') pre++;
        for (int k = pre - 1; pre >= 3 && k >= 1; k--)
            if (pre - k <= 2 && cc__glue(w, 0, k) && cc_shape(w + k)) { cc__cpy(out[0], w + k, CC_W); return 1; }
        cc__cpy(out[0], w, CC_W); return 1;
    }
    for (int i = 0; i + 3 <= n; i++)
        for (int j = n; j >= i + 3; j--) {
            if (j - i > CC_W - 1 || (bi >= 0 && j - i <= bj - bi)) continue;
            int k = 0; for (int x = i; x < j; x++) t[k++] = w[x]; t[k] = 0;
            if (cc_shape(t) && cc__glue(w, 0, i) && cc__glue(w, j, n)) { bi = i; bj = j; }
        }
    if (bi >= 0) { int k = 0; for (int x = bi; x < bj; x++) out[0][k++] = w[x]; out[0][k] = 0; return 1; }
    int best = 99, ba = 0, bb = 0;          /* two calls: A + glue + B, the fewest letters before each digit     */
    for (int i = 3; i < n - 2; i++)
        for (int j = i; j <= i + 2 && j < n - 2; j++) {
            if (i > CC_W - 1 || n - j > CC_W - 1 || !cc__glue(w, i, j)) continue;
            char a[CC_W], b[CC_W]; int k = 0;
            for (int x = 0; x < i; x++) { a[k++] = w[x]; } a[k] = 0;
            k = 0; for (int x = j; x < n; x++) b[k++] = w[x]; b[k] = 0;
            if (!cc_shape(a) || !cc_shape(b)) continue;
            int pa = 0, pb = 0; while (a[pa] >= 'A') pa++; while (b[pb] >= 'A') pb++;
            int pen = pa + pb;
            if (pen < best) { best = pen; ba = i; bb = j; }
        }
    if (best == 99) return 0;
    { int k = 0; for (int x = 0; x < ba; x++) out[0][k++] = w[x]; out[0][k] = 0;
      k = 0; for (int x = bb; x < n; x++) out[1][k++] = w[x]; out[1][k] = 0; }
    return 2;
}

/* distance of two readings of the same length: -1 when they are not the same call */
CC_FN int cc__rdist(const char *a, const char *b)
{
    int n = cc__len(a);
    if (n != cc__len(b)) return -1;
    int pos = 0, tot = 0, maxpos = n >= 5 ? 2 : 1;
    for (int i = 0; i < n; i++) {
        if (a[i] == b[i]) continue;
        int d = cc_eldist(a[i], b[i]);
        if (d > CC_MAXD) return -1;
        if ((a[i] >= '0' && a[i] <= '9') != (b[i] >= '0' && b[i] <= '9') && (i == 0 || i == n - 1)) return -1;
        pos++; tot += d;
        if (pos > maxpos || tot > 2 * CC_MAXD) return -1;
    }
    return tot;
}

struct cc_obs { char w[CC_W]; uint32_t t; };
struct cc_lane {
    struct cc_obs o[CC_OBS]; int no;      /* readings, o[no - 1] newest                                       */
    char cur[CC_W + 1]; int ncur, over;   /* the word being received                                          */
    char prev[CC_W]; uint32_t t_prev;     /* the previous word (for joins)                                    */
    char best[CC_W]; int trust;           /* the call shown for this signal (trust 0: none yet)               */
    char last[CC_W]; int ltrust;          /* the call of the last call-shaped word and its trust              */
    char ev[2][CC_W]; int evtr[2], nev;   /* the calls judged in the last word (a glued word may hold two)    */
    char hold[CC_W]; uint32_t t_hold;     /* a CQ spot waiting for its call to be sure                         */
    int (*has)(void *u, const char *call); void *u;
    uint32_t lookups;                     /* call list lookups (host tests)                                  */
};

CC_FN void cc_init(struct cc_lane *L, int (*has)(void *, const char *), void *u)
{
    char *p = (char *)L; for (unsigned i = 0; i < sizeof *L; i++) p[i] = 0;
    L->has = has; L->u = u;
}

CC_FN int cc__has(struct cc_lane *L, const char *w) { if (!L->has) return 0; L->lookups++; return L->has(L->u, w) > 0; }

/* exactly one call of the list one element from w (in one position): 1 and the call in out */
CC_FN int cc__snap(struct cc_lane *L, const char *w, char *out)
{
    static const char AL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    if (!L->has) return 0;
    int n = cc__len(w), hits = 0; char t[CC_W];
    for (int i = 0; i < n; i++) {
        if (w[i] == '/') continue;
        for (int k = 0; AL[k]; k++) {
            if (AL[k] == w[i] || cc_eldist(AL[k], w[i]) != 1) continue;
            cc__cpy(t, w, CC_W); t[i] = AL[k];
            if (!cc_shape(t) || !cc__has(L, t)) continue;
            if (++hits > 1) return 0;
            cc__cpy(out, t, CC_W);
        }
    }
    return hits == 1;
}

/* the readings of w's call (same length, close): their medoid per position (the letter with the least total element
 * distance to the readings, then the most often read); a position with two equal best letters is a tie: alt[] */
CC_FN int cc__vote(struct cc_lane *L, const char *w, uint32_t now, char *out, char *alt, int *same, int *tie)
{
    const char *r[CC_OBS + 1]; int nr = 0;
    for (int i = 0; i < L->no; i++)
        if (now - L->o[i].t <= CC_AGE && cc__rdist(L->o[i].w, w) >= 0) r[nr++] = L->o[i].w;
    r[nr++] = w;
    int n = cc__len(w); *tie = 0; *same = 0;
    for (int p = 0; p < n; p++) {
        int bc = w[p], bd = 1 << 20, bn = 0, ac = 0;
        for (int a = 0; a < nr; a++) {
            int c = r[a][p], d = 0, cnt = 0;
            for (int b = 0; b < nr; b++) { int e = c == r[b][p] ? 0 : cc_eldist(c, r[b][p]); d += e; cnt += e == 0; }
            if (d < bd || (d == bd && cnt > bn)) { bd = d; bc = c; bn = cnt; ac = 0; }
            else if (d == bd && cnt == bn && c != bc) ac = c;
        }
        if (ac) { if (bc != w[p]) { ac = bc; bc = w[p]; } (*tie)++; }    /* keep the newest reading's letter first */
        out[p] = (char)bc; alt[p] = (char)ac;
    }
    out[n] = 0;
    for (int a = 0; a < nr; a++) *same += cc__eq(r[a], out);
    return nr;
}

CC_FN void cc__push(struct cc_lane *L, const char *w, uint32_t now)
{
    if (L->no == CC_OBS) { for (int i = 1; i < CC_OBS; i++) L->o[i - 1] = L->o[i]; L->no--; }
    cc__cpy(L->o[L->no].w, w, CC_W); L->o[L->no].t = now; L->no++;
}

/* how sure we are of the call read as w, given its readings (see the header) */
CC_FN int cc__judge(struct cc_lane *L, const char *w, uint32_t now, char *out)
{
    int same, tie; char v[CC_W], alt[CC_W], s[CC_W];
    int nr = cc__vote(L, w, now, v, alt, &same, &tie);
    int known = cc__has(L, v), tr;
    if (!known && tie && tie <= 3) {      /* ties the list can decide: exactly one combination is a known call   */
        int n = cc__len(v), pos[3], np = 0, hits = 0;
        for (int i = 0; i < n; i++) if (alt[i]) pos[np++] = i;
        for (int m = 1; m < 1 << np; m++) {
            char t[CC_W]; cc__cpy(t, v, CC_W);
            for (int b = 0; b < np; b++) if (m >> b & 1) t[pos[b]] = alt[pos[b]];
            if (cc_shape(t) && cc__has(L, t)) { if (++hits > 1) break; cc__cpy(s, t, CC_W); }
        }
        if (hits == 1) { cc__cpy(v, s, CC_W); known = 3; }
    }
    if (!known && (nr == 1 || tie) && cc__snap(L, v, s)) { cc__cpy(v, s, CC_W); known = 2; }   /* agreeing readings are not snapped */
    if (same >= 2) tr = 3;                                    /* two identical readings                      */
    else if (nr >= 2 && !tie) tr = known ? 3 : 2;             /* readings that agree after the vote          */
    else if (nr >= 2) tr = known == 3 ? 2 : 1;                /* a tie only the list decided                 */
    else tr = known == 1 && cc__len(v) >= 5 ? 2 : 1;          /* one reading the list confirms (a short call */
                                                              /* is too often a longer one with letters lost) */
    cc__cpy(out, v, CC_W);
    return tr;
}

CC_FN void cc__event(struct cc_lane *L, const char *v, int tr)
{
    if (L->nev < 2) { cc__cpy(L->ev[L->nev], v, CC_W); L->evtr[L->nev++] = tr; }
    cc__cpy(L->last, v, CC_W); L->ltrust = tr;
    /* a sure call stays shown until another sure one (a QSO's lane carries two calls) */
    if (tr >= 2 || L->trust < 2) { cc__cpy(L->best, v, CC_W); L->trust = tr; }
}

CC_FN int cc__word(struct cc_lane *L, const char *w, uint32_t now)
{
    L->nev = 0;
    char j[2 * CC_W], v[CC_W]; int tr = 0, changed = 0;
    /* a call split at a long letter gap: the previous word + this one, when an earlier reading or the list says so */
    int lp = cc__len(L->prev), lw = cc__len(w);
    if (lp && lw && lp + lw < CC_W && now - L->t_prev < 3000u && !cc_word_ok(w) && !cc_word_ok(L->prev)) {
        int k = 0; for (int i = 0; i < lp; i++) j[k++] = L->prev[i]; for (int i = 0; i < lw; i++) j[k++] = w[i]; j[k] = 0;
        if (cc_shape(j)) {
            int seen = 0;
            for (int i = 0; i < L->no; i++) if (cc__rdist(L->o[i].w, j) >= 0) seen = 1;
            if (seen || cc__has(L, j)) {
                if (L->no && cc__eq(L->o[L->no - 1].w, L->prev)) L->no--;      /* the half was taken as a reading     */
                tr = cc__judge(L, j, now, v); cc__push(L, j, now); goto got;
            }
        }
    }
    {
        char sp[2][CC_W]; int ns;
        if (!(ns = cc_split(w, sp))) goto done;
        for (int q = 0; q < ns; q++) {
            char *x = sp[q]; int n = cc__len(x);
            /* an earlier reading with a noise dot or a word glued on (N0TME, N0CZUDE): that reading */
            for (int i = L->no - 1; i >= 0; i--) {
                const char *r = L->o[i].w; int m = cc__len(r);
                if (m >= n || m < 3) continue;
                for (int a = 0; a + m <= n; a++) {
                    int k = 0; while (k < m && x[a + k] == r[k]) k++;
                    if (k == m && cc__glue(x, 0, a) && cc__glue(x, a + m, n)) { cc__cpy(x, r, CC_W); n = m; i = 0; break; }
                }
            }
            tr = cc__judge(L, x, now, v); cc__push(L, x, now);
            if (q + 1 < ns) cc__event(L, v, tr);
        }
    }
got:
    cc__event(L, v, tr); changed = L->nev;
done:
    cc__cpy(L->prev, w, CC_W); L->t_prev = now;
    return changed;
}

CC_FN int cc_put(struct cc_lane *L, char c, uint32_t now)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c == ' ' || c == '\n') {
        if (!L->ncur) return 0;
        L->cur[L->ncur] = 0; int r = 0;
        if (!L->over) r = cc__word(L, L->cur, now); else { L->prev[0] = 0; }
        L->ncur = 0; L->over = 0;
        return r;
    }
    if (L->ncur < CC_W - 1) L->cur[L->ncur++] = c; else L->over = 1;
    return 0;
}
CC_FN int cc_flush(struct cc_lane *L, uint32_t now) { return cc_put(L, ' ', now); }

/* A CQ / TEST spot (spot.h) goes out only with a sure call: cc_spot(L, call, now, out) right after the word -> 1 and
 * the sure (voted, corrected) call in out, or 0: held; cc_spot_ready(L, now, out) after later words -> 1 when a sure
 * reading of the held call came within CC_HOLD ms. */
#define CC_HOLD 120000u
CC_FN int cc_spot(struct cc_lane *L, const char *call, uint32_t now, char *out)
{
    for (int i = 0; i < L->nev; i++)
        if (L->evtr[i] >= 2 && cc__rdist(L->ev[i], call) >= 0) { cc__cpy(out, L->ev[i], CC_W); L->hold[0] = 0; return 1; }
    cc__cpy(L->hold, call, CC_W); L->t_hold = now;
    return 0;
}
CC_FN int cc_spot_ready(struct cc_lane *L, uint32_t now, char *out)
{
    if (!L->hold[0]) return 0;
    if (now - L->t_hold > CC_HOLD) { L->hold[0] = 0; return 0; }
    for (int i = 0; i < L->nev; i++)
        if (L->evtr[i] >= 2 && cc__rdist(L->ev[i], L->hold) >= 0) { cc__cpy(out, L->ev[i], CC_W); L->hold[0] = 0; return 1; }
    return 0;
}

CC_FN int cc_trust_text(const char *t)
{
    int good = 0, all = 0;
    while (*t) {
        while (*t == ' ') t++;
        if (!*t) break;
        char w[16]; int n = 0;
        while (t[n] && t[n] != ' ') { if (n < 15) w[n] = t[n]; n++; }
        w[n < 15 ? n : 15] = 0;
        int ok = n <= 15 && (cc_word_ok(w) || cc_shape(w));
        if (!ok && n >= 2 && n <= 15) {   /* a plain word with vowels and consonants (NAME ED, QTH DALLAS)    */
            int v = 0, cons = 0, junk = 1;
            for (int i = 0; i < n; i++) {
                char c = w[i];
                if (c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U' || c == 'Y') v++; else if (c >= 'A' && c <= 'Z') cons++;
                if (c != 'E' && c != 'I' && c != 'T' && c != 'S' && c != 'H' && c != '5') junk = 0;
            }
            ok = v && cons && !junk;
        }
        all += n; if (ok) good += n;
        t += n;
    }
    return all ? good * 100 / all : 0;
}
#endif
