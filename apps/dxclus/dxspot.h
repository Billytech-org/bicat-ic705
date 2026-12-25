/* dxspot.h - DXCLUS.APP's cluster stream: telnet option refusal, lines from the byte stream, the login prompt, spot
 * lines (live "DX de" and DX Spider's SHOW/DX form), WWV lines, the spot store (newest first, dedup, age-out) and the
 * band / mode filter (docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G30). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Sources: RFC 854 / RFC 855 (telnet: IAC, WILL / WONT / DO / DONT, SB .. SE; a client that wants no option
 * answers DO with WONT and WILL with DONT); the DX cluster spot line as DX Spider, AR-Cluster and CC Cluster send it
 * (DX Spider manual, "DX" and "SHOW/DX"): "DX de <spotter>:  <kHz>  <call>  <comment>  <HHMM>Z [<locator>]" and the
 * SHOW/DX answer "<kHz>  <call>  <dd-Mon-yyyy> <HHMM>Z  <comment>  <<spotter>>"; WWV "WWV de <call> <<hh>Z> :
 * SFI=nnn, A=n, K=n, ...". The mode is read from a mode word in the comment; without one it is guessed from the band
 * plan (IARU / US band plans, the usual CW, data and phone segments) and marked as a guess. Bands: apps/pota/potalog.h
 * (ADIF 3.1.4 Band enumeration). DXCLUS.APP never sends a spot: login, then the user's one SHOW / SET command. */
#ifndef DXSPOT_H
#define DXSPOT_H
#include <stdint.h>
#include "../pota/potalog.h"

#define DX_FN PL_FN
#define DX_NSPOT 64
#define DX_LINE 160
enum { DXM_ANY = 0, DXM_CW = 1, DXM_PH = 2, DXM_DG = 3 };          /* mode filter groups (= potalog's PL_CW ...)    */

struct dx_spot {
    char call[12], spotter[12], comment[32], mode[6];
    uint32_t hz100;                                    /* the frequency in units of 100 Hz (14025.3 kHz = 140253)    */
    uint32_t seen;                                     /* the caller's clock (s) when last heard                      */
    uint16_t hhmm; uint8_t band, grp, guess, count, shown;   /* shown: from a SHOW/DX answer (newest first)     */
};
struct dx_wwv { int sfi, a, k; uint16_t hhmm; uint8_t ok; };
struct dx_stream {
    uint8_t tst, tcmd;                                 /* telnet state                                                */
    uint8_t reply[24]; int nreply;                     /* telnet refusals to send                                     */
    char line[DX_LINE]; int n;                         /* the line being assembled (also the prompt so far)            */
};
struct dx_store { struct dx_spot s[DX_NSPOT]; int n; struct dx_wwv wwv; };

/* ---------------------------------------------------------------- small helpers */
static __attribute__((unused)) int dx__up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
DX_FN int dx__has(const char *s, const char *w)            /* w in s, case-insensitive                             */
{
    for (; *s; s++) { int i = 0; while (w[i] && dx__up((uint8_t)s[i]) == dx__up((uint8_t)w[i])) i++; if (!w[i]) return 1; }
    return 0;
}
DX_FN const char *dx__tok(const char *p, char *out, int max)   /* the next blank-separated token; past it        */
{
    while (*p == ' ' || *p == '\t') p++;
    int n = 0; while (*p && *p != ' ' && *p != '\t') { if (n < max - 1) out[n++] = *p; p++; }
    out[n] = 0; return p;
}
/* "14025.3" -> 140253 (100 Hz units); 0 if not a frequency */
DX_FN uint32_t dx_freq(const char *t)
{
    uint32_t k = 0; int d = 0, f = 0, frac = 0;
    while (*t >= '0' && *t <= '9') { if (++d > 7) return 0; k = k * 10u + (uint32_t)(*t++ - '0'); }
    if (!d) return 0;
    if (*t == '.') { t++; while (*t >= '0' && *t <= '9') { if (f++ == 0) frac = *t - '0'; t++; } }
    return *t ? 0 : k * 10u + (uint32_t)frac;
}
DX_FN int dx__call_ok(const char *c)
{
    int n = 0, d = 0, l = 0;
    for (; c[n]; n++) { char ch = c[n]; if (ch >= '0' && ch <= '9') d++; else if (ch >= 'A' && ch <= 'Z') l++; else if (ch != '/') return 0; }
    return n >= 3 && n <= 11 && d && l;
}
DX_FN int dx__hhmmz(const char *t)                          /* "1801Z" -> 1801; -1 if not                          */
{
    for (int i = 0; i < 4; i++) if (t[i] < '0' || t[i] > '9') return -1;
    if (dx__up((uint8_t)t[4]) != 'Z' || t[5]) return -1;
    int v = (t[0] - '0') * 1000 + (t[1] - '0') * 100 + (t[2] - '0') * 10 + (t[3] - '0');
    return v / 100 < 24 && v % 100 < 60 ? v : -1;
}

/* ---------------------------------------------------------------- the mode of a spot */
static const struct { const char *w, *m; uint8_t g; } DX_WORDS[] = {
    { "FT8", "FT8", DXM_DG }, { "FT4", "FT4", DXM_DG }, { "JS8", "JS8", DXM_DG }, { "RTTY", "RTTY", DXM_DG },
    { "PSK", "PSK", DXM_DG }, { "Q65", "Q65", DXM_DG }, { "MSK144", "MSK", DXM_DG }, { "OLIVIA", "OLIV", DXM_DG },
    { "SSTV", "SSTV", DXM_DG }, { "DIGI", "DIGI", DXM_DG }, { "CW", "CW", DXM_CW }, { "SSB", "SSB", DXM_PH },
    { "USB", "SSB", DXM_PH }, { "LSB", "SSB", DXM_PH }, { "AM", "AM", DXM_PH }, { "FM", "FM", DXM_PH },
};
/* the band plan's guess: { band low kHz, data from, phone from, band high } (CW below data; data to phone) */
static const uint32_t DX_PLAN[][4] = {
    { 1800, 1838, 1843, 2000 }, { 3500, 3570, 3600, 4000 }, { 5060, 5354, 5360, 5450 }, { 7000, 7040, 7100, 7300 },
    { 10100, 10130, 10150, 10150 }, { 14000, 14070, 14100, 14350 }, { 18068, 18095, 18110, 18168 },
    { 21000, 21070, 21150, 21450 }, { 24890, 24915, 24930, 24990 }, { 28000, 28070, 28300, 29700 },
    { 50000, 50300, 50100, 54000 }, { 144000, 144170, 144100, 148000 }, { 420000, 432200, 432100, 450000 },
};
/* the mode word of the comment (a whole word: "CW" in "CW 599", not in "CWOPS"), else the plan's guess */
DX_FN void dx_mode(struct dx_spot *s)
{
    const char *c = s->comment;
    for (const char *p = c; *p; ) {
        while (*p == ' ') p++;
        const char *b = p; while (*p && *p != ' ') p++;
        int n = (int)(p - b);
        for (unsigned i = 0; i < sizeof DX_WORDS / sizeof DX_WORDS[0]; i++) {
            const char *w = DX_WORDS[i].w; int k = 0; while (w[k] && k < n && dx__up((uint8_t)b[k]) == w[k]) k++;
            if (!w[k] && (k == n || (i == 4 && k <= n))) { pl__ps(s->mode, DX_WORDS[i].m); s->grp = DX_WORDS[i].g; s->guess = 0; return; }
        }
    }
    uint32_t k = s->hz100 / 10u; s->guess = 1;
    for (unsigned i = 0; i < sizeof PL_FT8_DIAL / sizeof PL_FT8_DIAL[0]; i++) if (k >= PL_FT8_DIAL[i] && k <= PL_FT8_DIAL[i] + 3u) { pl__ps(s->mode, "FT8"); s->grp = DXM_DG; return; }
    for (unsigned i = 0; i < sizeof PL_FT4_DIAL / sizeof PL_FT4_DIAL[0]; i++) if (k >= PL_FT4_DIAL[i] && k <= PL_FT4_DIAL[i] + 3u) { pl__ps(s->mode, "FT4"); s->grp = DXM_DG; return; }
    for (unsigned i = 0; i < sizeof DX_PLAN / sizeof DX_PLAN[0]; i++) {
        const uint32_t *b = DX_PLAN[i]; if (k < b[0] || k > b[3]) continue;
        if (b[2] < b[1]) {                                   /* VHF: CW, phone, then data / beacons                     */
            if (i == 12 && (k < 432000 || k >= 432200)) { pl__ps(s->mode, "FM"); s->grp = DXM_PH; }    /* 70 cm      */
            else if (k < b[2]) { pl__ps(s->mode, "CW"); s->grp = DXM_CW; } else if (k < b[1]) { pl__ps(s->mode, "SSB"); s->grp = DXM_PH; }
            else if (i == 10 && k >= 51000) { pl__ps(s->mode, "FM"); s->grp = DXM_PH; }
            else if (i >= 11 && k >= b[0] + 400) { pl__ps(s->mode, "FM"); s->grp = DXM_PH; }
            else { pl__ps(s->mode, "DIGI"); s->grp = DXM_DG; }
            return;
        }
        if (k < b[1]) { pl__ps(s->mode, "CW"); s->grp = DXM_CW; } else if (k < b[2]) { pl__ps(s->mode, "DIGI"); s->grp = DXM_DG; }
        else if (i == 9 && k >= 29500) { pl__ps(s->mode, "FM"); s->grp = DXM_PH; }
        else { pl__ps(s->mode, "SSB"); s->grp = DXM_PH; }
        return;
    }
    pl__ps(s->mode, "?"); s->grp = DXM_ANY;
}

/* ---------------------------------------------------------------- lines */
/* a spot line (either form) into s: 1, else 0 (s->seen untouched) */
DX_FN int dx_parse(const char *l, struct dx_spot *s)
{
    char t[40]; const char *p = l, *q;
    s->spotter[0] = s->comment[0] = 0; s->hhmm = 0; s->count = 1; s->shown = 0;
    while (*p == ' ') p++;
    if (dx__up((uint8_t)p[0]) == 'D' && dx__up((uint8_t)p[1]) == 'X' && p[2] == ' ' && dx__up((uint8_t)p[3]) == 'D' && dx__up((uint8_t)p[4]) == 'E' && p[5] == ' ') {
        p += 6; while (*p == ' ') p++;
        int n = 0; while (*p && *p != ':' && *p != ' ') { if (n < 11) s->spotter[n++] = (char)dx__up((uint8_t)*p); p++; }
        s->spotter[n] = 0;
        while (*p == ' ') p++;
        if (*p != ':' || !n) return 0;
        p++; p = dx__tok(p, t, sizeof t); if (!(s->hz100 = dx_freq(t))) return 0;
        p = dx__tok(p, t, sizeof t); pl__upper(t); if (!dx__call_ok(t)) return 0; pl__cpy(s->call, t, sizeof s->call);
        /* the rest: comment, then the time HHMMZ and an optional locator */
        const char *c0 = p, *tm = 0; int hh = -1;
        for (q = p; *q; ) { const char *b = q; q = dx__tok(q, t, sizeof t); int v = dx__hhmmz(t); if (v >= 0) { tm = b; hh = v; } if (!t[0]) break; }
        const char *c1 = tm ? tm : q;
        while (c0 < c1 && *c0 == ' ') c0++;
        while (c1 > c0 && (c1[-1] == ' ' || c1[-1] == '\t')) c1--;
        n = 0; while (c0 < c1 && n < (int)sizeof s->comment - 1) s->comment[n++] = *c0++;
        s->comment[n] = 0; s->hhmm = (uint16_t)(hh < 0 ? 0 : hh);
    } else {                                                   /* SHOW/DX: kHz call date HHMMZ comment <spotter>   */
        p = dx__tok(p, t, sizeof t); if (!(s->hz100 = dx_freq(t))) return 0;
        p = dx__tok(p, t, sizeof t); pl__upper(t); if (!dx__call_ok(t)) return 0; pl__cpy(s->call, t, sizeof s->call);
        p = dx__tok(p, t, sizeof t);
        if (!(pl__len(t) >= 9 && t[2] == '-' && t[6] == '-')) return 0;                 /* dd-Mon-yyyy            */
        p = dx__tok(p, t, sizeof t); int v = dx__hhmmz(t); if (v < 0) return 0; s->hhmm = (uint16_t)v;
        while (*p == ' ') p++;
        const char *lt = 0; for (q = p; *q; q++) if (*q == '<') lt = q;
        if (!lt) return 0;
        const char *c1 = lt; while (c1 > p && c1[-1] == ' ') c1--;
        int n = 0; while (p < c1 && n < (int)sizeof s->comment - 1) s->comment[n++] = *p++;
        s->comment[n] = 0;
        n = 0; for (q = lt + 1; *q && *q != '>' && n < 11; q++) s->spotter[n++] = (char)dx__up((uint8_t)*q);
        s->spotter[n] = 0; if (*q != '>') return 0;
        s->shown = 1;
    }
    s->band = pl_band(s->hz100 / 10u);
    if (!s->band) return 0;
    dx_mode(s);
    return 1;
}
/* "WWV de N0CALL <18Z> :   SFI=150, A=12, K=3, ..." into w: 1, else 0 */
DX_FN int dx_wwv(const char *l, struct dx_wwv *w)
{
    while (*l == ' ') l++;
    if (!(dx__up((uint8_t)l[0]) == 'W' && dx__up((uint8_t)l[1]) == 'W' && dx__up((uint8_t)l[2]) == 'V' && l[3] == ' ')) return 0;
    int sfi = -1, a = -1, k = -1, hh = -1;
    for (const char *p = l; *p; p++) {
        if (*p == '<' && p[1] >= '0' && p[1] <= '9') { hh = (p[1] - '0') * 10 + (p[2] >= '0' && p[2] <= '9' ? p[2] - '0' : 0); if (!(p[2] >= '0' && p[2] <= '9')) hh /= 10; }
        int *dst = 0; const char *v = 0;
        if ((p == l || p[-1] == ' ' || p[-1] == ',') && dx__up((uint8_t)p[0]) == 'S' && dx__up((uint8_t)p[1]) == 'F' && dx__up((uint8_t)p[2]) == 'I' && p[3] == '=') { dst = &sfi; v = p + 4; }
        else if (p > l && (p[-1] == ' ' || p[-1] == ',') && dx__up((uint8_t)p[0]) == 'A' && p[1] == '=') { dst = &a; v = p + 2; }
        else if (p > l && (p[-1] == ' ' || p[-1] == ',') && dx__up((uint8_t)p[0]) == 'K' && p[1] == '=') { dst = &k; v = p + 2; }
        if (dst && *v >= '0' && *v <= '9') { int x = 0; while (*v >= '0' && *v <= '9' && x < 1000) x = x * 10 + (*v++ - '0'); *dst = x; }
    }
    if (sfi < 0 && a < 0 && k < 0) return 0;
    w->sfi = sfi; w->a = a; w->k = k; w->hhmm = (uint16_t)(hh < 0 ? 0 : hh * 100); w->ok = 1;
    return 1;
}
/* the node asks for the call: "login:", "Please enter your call:", "callsign:" (the line so far, no CR LF yet) */
DX_FN int dx_is_prompt(const char *l) { return dx__has(l, "login") || dx__has(l, "call:") || dx__has(l, "callsign") || dx__has(l, "your call"); }

/* ---------------------------------------------------------------- the byte stream */
DX_FN void dx_stream_init(struct dx_stream *t) { t->tst = 0; t->tcmd = 0; t->nreply = 0; t->n = 0; t->line[0] = 0; }
/* bytes in; cb(ctx, line) for every whole line (CR dropped, control bytes and 8-bit bytes skipped, long lines cut);
 * telnet commands answered into t->reply (the caller sends and clears them); ANSI ESC [ ... sequences dropped */
DX_FN void dx_feed(struct dx_stream *t, const uint8_t *b, int n, void (*cb)(void *ctx, const char *line), void *ctx)
{
    for (int i = 0; i < n; i++) {
        uint8_t c = b[i];
        switch (t->tst) {
        case 1:                                               /* after IAC                                          */
            if (c >= 251 && c <= 254) { t->tcmd = c; t->tst = 2; }
            else if (c == 250) t->tst = 3;
            else t->tst = 0;                                  /* IAC IAC (a 255 byte), NOP, GA ...: dropped           */
            continue;
        case 2:                                               /* the option: refuse what is asked / offered          */
            if (t->nreply <= (int)sizeof t->reply - 3 && (t->tcmd == 253 || t->tcmd == 251)) {
                t->reply[t->nreply++] = 255; t->reply[t->nreply++] = t->tcmd == 253 ? 252 : 254; t->reply[t->nreply++] = c;
            }
            t->tst = 0; continue;
        case 3: if (c == 255) t->tst = 4; continue;          /* SB ... IAC SE                                       */
        case 4: t->tst = c == 240 ? 0 : 3; continue;
        case 5: t->tst = c == '[' ? 6 : 0; continue;          /* ESC: an ANSI sequence (colours some nodes send)     */
        case 6: if (c >= 0x40 && c <= 0x7e) t->tst = 0; continue;
        }
        if (c == 255) { t->tst = 1; continue; }
        if (c == 0x1b) { t->tst = 5; continue; }
        if (c == '\n') { t->line[t->n] = 0; if (t->n) cb(ctx, t->line); t->n = 0; t->line[0] = 0; continue; }
        if (c == '\t') c = ' ';
        if (c < ' ' || c > '~') continue;                     /* CR, BEL, ANSI escapes' ESC, 8-bit bytes            */
        if (t->n < DX_LINE - 1) { t->line[t->n++] = (char)c; t->line[t->n] = 0; }
    }
}

/* ---------------------------------------------------------------- the spot store */
DX_FN void dx_store_init(struct dx_store *S) { S->n = 0; S->wwv.ok = 0; }
/* spots heard longer than age seconds before now are dropped (age 0: never) */
DX_FN void dx_prune(struct dx_store *S, uint32_t now, uint32_t age)
{
    if (!age) return;
    int k = 0; for (int i = 0; i < S->n; i++) if (now - S->s[i].seen <= age) S->s[k++] = S->s[i];
    S->n = k;
}
/* a spot in, newest first: the same call within 2 kHz on the same band refreshes its entry (moved to the top, count
 * up, the newer frequency / comment); a full store drops the oldest. A SHOW/DX line (its answer lists the newest
 * first) goes below the spots held, and is dropped when the store is full */
DX_FN void dx_add(struct dx_store *S, const struct dx_spot *s0, uint32_t now)
{
    struct dx_spot s = *s0; s.seen = now;
    int at = -1;
    for (int i = 0; i < S->n && at < 0; i++) {
        const struct dx_spot *o = &S->s[i]; uint32_t d = o->hz100 > s.hz100 ? o->hz100 - s.hz100 : s.hz100 - o->hz100;
        if (o->band == s.band && d <= 20u && pl__eq(o->call, s.call)) at = i;
    }
    if (at >= 0) { if (s.shown) return; s.count = (uint8_t)(S->s[at].count < 255 ? S->s[at].count + 1 : 255); }
    else if (s.shown) { if (S->n < DX_NSPOT) S->s[S->n++] = s; return; }
    else at = S->n < DX_NSPOT ? S->n++ : DX_NSPOT - 1;
    for (int i = at; i > 0; i--) S->s[i] = S->s[i - 1];
    S->s[0] = s;
}
/* the filter: band 0 = every band, else that band (potalog's numbers); grp DXM_ANY or a group (a guessed mode counts) */
DX_FN int dx_pass(const struct dx_spot *s, int band, int grp) { return (!band || s->band == band) && (!grp || s->grp == grp); }
/* the k-th spot (newest first) that passes; -1 */
DX_FN int dx_nth(const struct dx_store *S, int k, int band, int grp)
{
    for (int i = 0; i < S->n; i++) if (dx_pass(&S->s[i], band, grp) && k-- == 0) return i;
    return -1;
}
DX_FN int dx_count(const struct dx_store *S, int band, int grp) { int n = 0; for (int i = 0; i < S->n; i++) n += dx_pass(&S->s[i], band, grp); return n; }
/* where a touch tunes: an FT8 / FT4 spot near a calling frequency -> that dial frequency in USB-D (fmd 2); anything
 * else -> the spot's frequency, the radio's mode kept (fmd 0). Hz */
DX_FN uint32_t dx_tune_hz(const struct dx_spot *s, int *fmd)
{
    uint32_t k = s->hz100 / 10u; *fmd = 0;
    if (pl__eq(s->mode, "FT8")) for (unsigned i = 0; i < sizeof PL_FT8_DIAL / sizeof PL_FT8_DIAL[0]; i++) if (k >= PL_FT8_DIAL[i] && k <= PL_FT8_DIAL[i] + 3u) { *fmd = 2; return PL_FT8_DIAL[i] * 1000u; }
    if (pl__eq(s->mode, "FT4")) for (unsigned i = 0; i < sizeof PL_FT4_DIAL / sizeof PL_FT4_DIAL[0]; i++) if (k >= PL_FT4_DIAL[i] && k <= PL_FT4_DIAL[i] + 3u) { *fmd = 2; return PL_FT4_DIAL[i] * 1000u; }
    return s->hz100 * 100u;
}
/* the one command the user may have the app send after login: SHOW / SET / UNSET ones only (never a spot or a talk) */
DX_FN int dx_cmd_ok(const char *c)
{
    if (!c[0]) return 1;
    return (dx__up((uint8_t)c[0]) == 'S' && dx__up((uint8_t)c[1]) == 'H') || (dx__up((uint8_t)c[0]) == 'S' && dx__up((uint8_t)c[1]) == 'E' && dx__up((uint8_t)c[2]) == 'T')
        || (dx__up((uint8_t)c[0]) == 'U' && dx__up((uint8_t)c[1]) == 'N' && dx__up((uint8_t)c[2]) == 'S');
}
#endif
