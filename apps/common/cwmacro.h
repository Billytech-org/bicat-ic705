/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: usual CW contest practice (the "Enter sends the next message" flow of contest loggers: CQ, then
 * the exchange, then TU and the log; search and pounce: my call, then my exchange); cut numbers (0 = T, 9 = N, 1 = A,
 * 5 = E), the Icom keyer's text limit of 30 characters per CI-V 0x17 message (IC-705 CI-V reference). Own code
 * (docs/research/CWKEY_PRO_COMPARISON.md section 6).
 *
 * CW macros and the contest Enter flow for the planned runtime service cw_send (runtime RD, G9). Nothing here keys
 * the radio: it builds the chunks an app will hand to cw_send once B-ICAT has it. Header-only, no libc.
 *
 *  cm_expand(macro, &ctx, chunks, max)   -> number of chunks (<= 30 characters each, cut at spaces, each with its
 *                                           speed); < 0 = the text does not fit
 *      {MYCALL} {CALL} {DX} (= CALL) {NAME} {RST} {SNT} (the report sent, = RST) {RCV} (theirs) {NR} (3 digits, cut
 *      numbers as ctx.cut) {LOGNR} (the number of the last logged QSO) {EXCH} (our exchange) {LOC} {SNR}
 *      |SK| |KN| |AR| |BT| |AS| |SN|: joined signs ("^SK", the Icom keyer's join character: radio check)
 *      > / < : 2 WPM faster / slower from there on (a new chunk); the next macro starts at ctx.wpm again
 *  struct cm_esm E; cm_esm_init(&E, run);  cm_enter(&E, call_typed, exch_copied)  -> CM_SEND_* (what Enter sends)
 *      run (CQ):  empty -> CQ;  call -> exchange;  call + their exchange -> TU, log (the serial goes up after the log)
 *      S&P:       call -> my call;  call + their exchange -> my exchange, log
 *      a missing exchange after ours: AGN?   cm_esm_logged(&E) after the QSO went to the log
 */
#ifndef APP_CWMACRO_H
#define APP_CWMACRO_H
#include <stdint.h>
#ifndef CM_FN
#define CM_FN static
#endif

#define CM_CHUNK 30                               /* Icom's keyer: 30 characters per CI-V 0x17 message           */
struct cm_chunk { char t[CM_CHUNK + 1]; uint8_t wpm; };
struct cm_ctx {
    const char *mycall, *call, *name, *rst, *rcv, *exch, *loc;
    int nr, lognr, snr, wpm, cut;                 /* cut: 0 none, 1 0 -> T and 9 -> N, 2 also 1 -> A and 5 -> E   */
};

static int cm__eq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }

CM_FN int cm__num(char *o, int v, int digits, int cut)
{
    char t[12]; int n = 0; if (v < 0) v = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
    while (n < digits) t[n++] = '0';
    for (int i = 0; i < n; i++) {
        char c = t[n - 1 - i];
        if (cut >= 1 && c == '0') c = 'T'; else if (cut >= 1 && c == '9') c = 'N';
        else if (cut >= 2 && c == '1') c = 'A'; else if (cut >= 2 && c == '5') c = 'E';
        o[i] = c;
    }
    return n;
}

/* the macro with its fields filled in; speed marks kept as 0x01 (faster) / 0x02 (slower) */
CM_FN int cm__fill(const char *m, const struct cm_ctx *c, char *o, int max)
{
    int n = 0;
#define CM_PUT(s) do { const char *s_ = (s); if (s_) while (*s_) { if (n >= max - 1) return -1; o[n++] = *s_++; } } while (0)
    while (*m) {
        if (*m == '{') {
            const char *e = m; while (*e && *e != '}') e++;
            if (!*e) return -1;
            int k = (int)(e - m - 1); const char *f = m + 1; char num[16];
            if (k == 6 && cm__eq(f, "MYCALL", 6)) CM_PUT(c->mycall);
            else if ((k == 4 && cm__eq(f, "CALL", 4)) || (k == 2 && cm__eq(f, "DX", 2))) CM_PUT(c->call);
            else if (k == 4 && cm__eq(f, "NAME", 4)) CM_PUT(c->name);
            else if ((k == 3 && cm__eq(f, "RST", 3)) || (k == 3 && cm__eq(f, "SNT", 3))) CM_PUT(c->rst ? c->rst : "599");
            else if (k == 3 && cm__eq(f, "RCV", 3)) CM_PUT(c->rcv);
            else if (k == 4 && cm__eq(f, "EXCH", 4)) CM_PUT(c->exch);
            else if (k == 3 && cm__eq(f, "LOC", 3)) CM_PUT(c->loc);
            else if (k == 2 && cm__eq(f, "NR", 2)) { num[cm__num(num, c->nr, 3, c->cut)] = 0; CM_PUT(num); }
            else if (k == 5 && cm__eq(f, "LOGNR", 5)) { num[cm__num(num, c->lognr, 3, c->cut)] = 0; CM_PUT(num); }
            else if (k == 3 && cm__eq(f, "SNR", 3)) {
                int v = c->snr; if (v < 0) { CM_PUT("-"); v = -v; }
                num[cm__num(num, v, 2, 0)] = 0; CM_PUT(num);
            } else return -1;                             /* an unknown field: refuse rather than send it      */
            m = e + 1; continue;
        }
        if (*m == '|' && m[1] && m[2] && m[3] == '|') {    /* |SK|: joined signs                                 */
            static const char *const PS[] = { "SK", "KN", "AR", "BT", "AS", "SN", 0 };
            int ok = 0; for (int i = 0; PS[i]; i++) if (m[1] == PS[i][0] && m[2] == PS[i][1]) ok = 1;
            if (!ok) return -1;
            if (n >= max - 3) return -1;
            o[n++] = '^'; o[n++] = m[1]; o[n++] = m[2]; m += 4; continue;
        }
        char ch = *m++;
        if (ch == '>') ch = 1; else if (ch == '<') ch = 2;
        else if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        else if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '/' || ch == '?' ||
                   ch == '.' || ch == ',' || ch == '=' || ch == '+' || ch == '-' || ch == '^')) continue;   /* no sign */
        if (n >= max - 1) return -1;
        o[n++] = ch;
    }
    o[n] = 0;
#undef CM_PUT
    return n;
}

CM_FN int cm_expand(const char *macro, const struct cm_ctx *c, struct cm_chunk *out, int max)
{
    char t[256]; int n = cm__fill(macro, c, t, sizeof t), nc = 0, wpm = c->wpm < 6 ? 6 : c->wpm > 48 ? 48 : c->wpm;
    if (n < 0) return -1;
    int i = 0;
    while (i < n) {
        while (i < n && t[i] == ' ') i++;
        if (i >= n) break;
        if (t[i] == 1 || t[i] == 2) { wpm += t[i] == 1 ? 2 : -2; if (wpm < 6) wpm = 6; if (wpm > 48) wpm = 48; i++; continue; }
        /* the longest run up to CM_CHUNK characters ending at a space, a speed mark or the end */
        int e = i, last = -1;                     /* text up to CM_CHUNK - 1: the word gap after it fits     */
        while (e < n && t[e] != 1 && t[e] != 2 && e - i < CM_CHUNK - 1) { if (t[e] == ' ') last = e; e++; }
        if (e < n && t[e] != 1 && t[e] != 2 && t[e] != ' ') {                               /* cut at a space        */
            if (last <= i) return -1;             /* a word longer than a chunk                               */
            e = last;
        }
        while (e > i && t[e - 1] == ' ') e--;
        if (e == i) return -1;                            /* a word longer than a chunk                         */
        if (nc >= max) return -1;
        int k = 0; for (int x = i; x < e; x++) out[nc].t[k++] = t[x];
        if (e < n && (t[e] == ' ' || t[e] == 1 || t[e] == 2) && k < CM_CHUNK) {
            int sp = 0; for (int x = e; x < n && (t[x] == ' ' || t[x] == 1 || t[x] == 2); x++) sp |= t[x] == ' ';
            if (sp) out[nc].t[k++] = ' ';                 /* the word gap before the next chunk stays           */
        }
        out[nc].t[k] = 0; out[nc].wpm = (uint8_t)wpm;
        nc++; i = e;
    }
    return nc;
}

/* ---------------------------------------------------------------- the contest Enter flow */
enum { CM_SEND_NONE, CM_SEND_CQ, CM_SEND_EXCH, CM_SEND_TU_LOG, CM_SEND_MYCALL, CM_SEND_EXCH_LOG, CM_SEND_AGN };
enum { CM_IDLE, CM_CQ_SENT, CM_EXCH_SENT, CM_CALL_SENT };
struct cm_esm { int run, st, serial; };

static inline void cm_esm_init(struct cm_esm *e, int run, int serial) { e->run = run; e->st = CM_IDLE; e->serial = serial < 1 ? 1 : serial; }

CM_FN int cm_enter(struct cm_esm *e, int call_typed, int exch_copied)
{
    if (e->run) {
        if (!call_typed) { e->st = CM_CQ_SENT; return CM_SEND_CQ; }
        if (e->st != CM_EXCH_SENT) { e->st = CM_EXCH_SENT; return CM_SEND_EXCH; }
        if (!exch_copied) return CM_SEND_AGN;
        return CM_SEND_TU_LOG;
    }
    if (!call_typed) return CM_SEND_NONE;                 /* S&P: nothing to answer                             */
    if (!exch_copied) { e->st = CM_CALL_SENT; return CM_SEND_MYCALL; }
    return CM_SEND_EXCH_LOG;
}
static inline void cm_esm_logged(struct cm_esm *e) { e->serial++; e->st = CM_IDLE; }
#endif
