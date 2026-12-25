/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the Morse signs and their timing, Recommendation ITU-R M.1677-1 (dash = 3 dots, element space 1,
 * letter space 3, word space 7) through apps/common/morse.h's sign table; the PARIS standard word (dot = 1200 / WPM
 * ms); Farnsworth spacing as specified by J. Bloom, KE3Z, "A Standard for Morse Timing Using the Farnsworth Technique"
 * (ARRL, QEX 1990): ta = (60 c - 37.2 s) / (c s) s, letter space 3 ta / 19, word space 7 ta / 19; the Koch method
 * (L. Koch, 1936: full character speed, one new sign per lesson, the next lesson at 90 % copy) in the sign order that
 * LCWO and most Koch trainers use; edit distance (V. I. Levenshtein, 1965) with a back-trace for the copy score;
 * xorshift32 (G. Marsaglia, J. Stat. Soft. 8 (14), 2003) for the practice text.
 *
 * MORSE.APP's trainer core: speaker sidetone only (the app never transmits). Header-only, no libc.
 *   mt_timing(wpm, eff)         dot, letter and word space in ms (eff >= wpm: standard spacing)
 *   mt_elements(text, &T, el, max)   the on / off elements of a text (unknown signs skipped)
 *   mt_gen_init / mt_gen_audio  8 kHz sidetone samples with 5 ms raised-cosine edges
 *   mt_lesson_text              practice groups of a Koch lesson; mt_score / mt_pass  the copy and the 90 % rule
 *   mt_call(r, form, out)       a random call for the CALLS drill (form 0: N0 + 1-3 letters; 1: the usual forms of
 *                               ITU RR Art. 19.68-19.69, prefix of 1-2 letters or letter + digit, a digit, 1-3 letters,
 *                               sometimes /P or /M; made up at random, never transmitted)
 *   mt_drill_*                  the CALLS drill: one call at a time at the drill's speed; right = 1 WPM faster and
 *                               points (speed x letters, half after a replay), wrong = 1 WPM slower (10-60 WPM) */
#ifndef MORSE_TRAIN_H
#define MORSE_TRAIN_H
#include <stdint.h>
#include "../common/morse.h"
#include "../common/kvcfg.h"

/* MORSE.CFG (tools/cfgschema.py mirrors it; MORSE.APP writes it back when a lesson is passed or SET saves) */
static const struct kv_key MORSE_CK[] = {
    { "wpm", 20, 5, 50 },           /* character speed                                                                 */
    { "eff", 10, 3, 50 },           /* effective (Farnsworth) speed; at or above wpm = standard spacing                */
    { "tone", 600, 300, 1200 },     /* sidetone, Hz                                                                    */
    { "lesson", 1, 1, 40 },         /* Koch lesson: lesson 1 = K M, each lesson one more sign                         */
    { "chars", 25, 10, 100 },       /* signs per test                                                                  */
    { "group", 5, 2, 8 },           /* signs per group                                                                 */
    { "vol", 5, 1, 10 },            /* sidetone level, tenths of full scale                                           */
    { "calls", 25, 5, 100 },        /* CALLS drill: calls per run                                                       */
    { "form", 0, 0, 1 },            /* CALLS drill: 0 = N0 calls only, 1 = calls of every usual form (made up, random)  */
};
#define MORSE_NCK ((int)(sizeof MORSE_CK / sizeof MORSE_CK[0]))

static const char MT_KOCH[] = "KMURESNAPTLWI.JZ=FOY,VG5/Q92H38B?47C1D60X";
static int mt_lesson_chars(int lesson) { int n = lesson + 1; return n < 2 ? 2 : n > 41 ? 41 : n; }

struct mt_timing { double dot, cgap, wgap; };      /* ms                                                             */
static struct mt_timing mt_timing(int wpm, int eff)
{
    struct mt_timing t; t.dot = 1200.0 / wpm;
    if (eff >= wpm || eff <= 0) { t.cgap = 3 * t.dot; t.wgap = 7 * t.dot; return t; }
    double ta = (60.0 * wpm - 37.2 * eff) / ((double)wpm * eff) * 1000.0;
    t.cgap = 3.0 * ta / 19.0; t.wgap = 7.0 * ta / 19.0;
    return t;
}
struct mt_el { uint8_t on; double ms; };
/* every sign: its elements with 1-dot spaces, then the letter space (the word space when a space follows) */
static int mt_elements(const char *txt, const struct mt_timing *t, struct mt_el *el, int max)
{
    int n = 0;
    for (int i = 0; txt[i]; i++) {
        int code = cw_code(txt[i]);
        if (!code) { if (txt[i] == ' ' && n > 0 && !el[n - 1].on) el[n - 1].ms = t->wgap; continue; }
        int bits = 0; while ((code >> (bits + 1)) != 0) bits++;  /* elements after the leading marker              */
        for (int b = bits - 1; b >= 0 && n + 2 <= max; b--) {
            el[n].on = 1; el[n].ms = (code >> b & 1) ? 3 * t->dot : t->dot; n++;
            el[n].on = 0; el[n].ms = b ? t->dot : t->cgap; n++;
        }
    }
    return n;
}
static double mt_duration_ms(const char *txt, const struct mt_timing *t)
{
    struct mt_el el[512]; int n = mt_elements(txt, t, el, 512); double d = 0;
    for (int i = 0; i < n; i++) d += el[i].ms;
    return d;
}

/* ---------------------------------------------------------------- sidetone */
#define MT_FS 8000
#define MT_EDGE 40                                 /* 5 ms raised-cosine edges, samples                              */
struct mt_gen {
    struct mt_el el[640]; int n, i;                /* the elements; the current one                                  */
    double carry; int left, len, k;                /* samples left / total in it, sample index                       */
    uint32_t ph, inc; int amp;
    int16_t sn[256]; int16_t edge[MT_EDGE];
};
static void mt_gen_init(struct mt_gen *g, const char *txt, const struct mt_timing *t, int hz, double level)
{
    double c = 0.99969881869620425, s = 0.024541228522912288, x = 1, y = 0;   /* cos / sin (2 pi / 256)            */
    for (int k = 0; k < 256; k++) { g->sn[k] = (int16_t)(y * 32767.0); double nx = x * c - y * s; y = x * s + y * c; x = nx; }
    for (int k = 0; k < MT_EDGE; k++) {                            /* (1 - cos(pi (k + 0.5) / EDGE)) / 2, via the table */
        int q = (int)((k + 0.5) * 128.0 / MT_EDGE);                /* angle pi (k + .5) / EDGE = q * 2 pi / 256         */
        int cq = g->sn[(q + 64) & 255];
        g->edge[k] = (int16_t)((32767 - cq) / 2);
    }
    g->n = mt_elements(txt, t, g->el, 640); g->i = -1; g->left = 0; g->carry = 0; g->ph = 0;
    g->inc = (uint32_t)(hz * (4294967296.0 / MT_FS)); g->amp = (int)(level * 32767.0);
}
/* up to max samples; 0 at the end */
static int mt_gen_audio(struct mt_gen *g, int16_t *out, int max)
{
    int m = 0;
    while (m < max) {
        if (g->left == 0) {
            if (++g->i >= g->n) break;
            double ns = g->el[g->i].ms * (MT_FS / 1000.0) + g->carry;
            g->len = g->left = (int)ns; g->carry = ns - g->len; g->k = 0;
            if (g->el[g->i].on) g->ph = 0;
            continue;
        }
        int v = 0;
        if (g->el[g->i].on) {
            int e = 32767, k = g->k, r = g->len - 1 - k;
            if (k < MT_EDGE) e = g->edge[k]; else if (r < MT_EDGE) e = g->edge[r];
            v = (int)(((int32_t)g->sn[g->ph >> 24] * g->amp >> 15) * (int32_t)e >> 15);
            g->ph += g->inc;
        }
        out[m++] = (int16_t)v; g->k++; g->left--;
    }
    return m;
}

/* ---------------------------------------------------------------- lessons */
struct mt_rng { uint32_t s; };
static uint32_t mt_rand(struct mt_rng *r) { uint32_t x = r->s ? r->s : 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; r->s = x; return x; }
static uint32_t mt_below(struct mt_rng *r, uint32_t n) { return (uint32_t)(((uint64_t)mt_rand(r) * n) >> 32); }
/* nchars signs of the lesson in groups of g, spaces between groups; the newest sign comes 30 % of the time (or its
 * fair share when that is more), so it is practised most */
static int mt_lesson_text(struct mt_rng *r, int lesson, int nchars, int g, char *out, int max)
{
    int nn = mt_lesson_chars(lesson), m = 0;
    for (int i = 0; i < nchars && m < max - 2; i++) {
        if (i && i % g == 0) out[m++] = ' ';
        int newest = nn > 3 ? mt_below(r, 10) < 3 : 0;
        out[m++] = newest ? MT_KOCH[nn - 1] : MT_KOCH[mt_below(r, (uint32_t)nn)];
    }
    out[m] = 0;
    return m;
}

/* ---------------------------------------------------------------- copy score */
struct mt_score { int sent, errors, pct; uint8_t miss[64]; };   /* miss[c - 32]: how often sign c was not copied   */
static int mt__norm(const char *s, char *o, int max)            /* upper case, spaces dropped                       */
{
    int n = 0; for (int i = 0; s[i] && n < max; i++) { char c = s[i]; if (c == ' ') continue; if (c >= 'a' && c <= 'z') c = (char)(c - 32); o[n++] = c; }
    return n;
}
#define MT_SMAX 128
static void mt_score(const char *sent, const char *copy, struct mt_score *sc)
{
    static uint8_t dp[MT_SMAX + 1][MT_SMAX + 1];
    char a[MT_SMAX], b[MT_SMAX]; int n = mt__norm(sent, a, MT_SMAX), m = mt__norm(copy, b, MT_SMAX);
    for (int i = 0; i < 64; i++) sc->miss[i] = 0;
    for (int i = 0; i <= n; i++) dp[i][0] = (uint8_t)i;
    for (int j = 0; j <= m; j++) dp[0][j] = (uint8_t)(j > 255 ? 255 : j);
    for (int i = 1; i <= n; i++) for (int j = 1; j <= m; j++) {
        int x = dp[i - 1][j - 1] + (a[i - 1] != b[j - 1]), y = dp[i - 1][j] + 1, z = dp[i][j - 1] + 1;
        int v = x < y ? x : y; v = v < z ? v : z; dp[i][j] = (uint8_t)(v > 255 ? 255 : v);
    }
    for (int i = n, j = m; i > 0; ) {                               /* back-trace: which sent signs were not copied   */
        if (j > 0 && dp[i][j] == dp[i - 1][j - 1] + (a[i - 1] != b[j - 1])) { if (a[i - 1] != b[j - 1] && a[i - 1] >= 32 && a[i - 1] < 96) sc->miss[a[i - 1] - 32]++; i--; j--; }
        else if (dp[i][j] == dp[i - 1][j] + 1) { if (a[i - 1] >= 32 && a[i - 1] < 96) sc->miss[a[i - 1] - 32]++; i--; }
        else j--;
    }
    sc->sent = n; sc->errors = dp[n][m];
    sc->pct = n ? (n - sc->errors) * 100 / n : 0;
    if (sc->pct < 0) sc->pct = 0;
}
static int mt_pass(int pct) { return pct >= 90; }
/* ---------------------------------------------------------------- CALLS drill */
static int mt_call(struct mt_rng *r, int form, char *o)
{
    static const char L[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    int n = 0;
    if (!form) { o[n++] = 'N'; o[n++] = '0'; }
    else {
        int k = (int)mt_below(r, 10);
        o[n++] = L[mt_below(r, 26)];
        if (k >= 4 && k < 8) o[n++] = L[mt_below(r, 26)];               /* two-letter prefix                         */
        else if (k >= 8) o[n++] = (char)('2' + mt_below(r, 8));          /* letter + digit prefix (E7, 9A ...)        */
        o[n++] = (char)('0' + mt_below(r, 10));
    }
    int suf = 1 + (int)mt_below(r, 3); if (mt_below(r, 4)) suf = suf < 2 ? 2 : suf;
    for (int i = 0; i < suf; i++) o[n++] = L[mt_below(r, 26)];
    if (form && mt_below(r, 12) == 0) { o[n++] = '/'; o[n++] = mt_below(r, 2) ? 'P' : 'M'; }
    o[n] = 0;
    return n;
}
struct mt_drill { int wpm, n, total, right, score, top, replays; char call[12]; };
static void mt_drill_init(struct mt_drill *d, int wpm, int total)
{
    d->wpm = wpm < 10 ? 10 : wpm > 60 ? 60 : wpm; d->n = 0; d->total = total; d->right = 0; d->score = 0; d->top = 0;
    d->replays = 0; d->call[0] = 0;
}
static void mt_drill_next(struct mt_drill *d, struct mt_rng *r, int form) { mt_call(r, form, d->call); d->replays = 0; }
/* the answer to the current call: 1 right (copy equal, case and spaces ignored), 0 wrong */
static int mt_drill_answer(struct mt_drill *d, const char *copy)
{
    char a[16], b[16]; int n = mt__norm(d->call, a, 16), m = mt__norm(copy, b, 16), ok = n == m;
    for (int i = 0; ok && i < n; i++) ok = a[i] == b[i];
    d->n++;
    if (ok) {
        d->right++; d->score += d->wpm * n / (d->replays ? 2 : 1);
        if (d->wpm > d->top) d->top = d->wpm;
        if (d->wpm < 60) d->wpm++;
    } else if (d->wpm > 10) d->wpm--;
    return ok;
}
static int mt_drill_done(const struct mt_drill *d) { return d->n >= d->total; }
#endif /* MORSE_TRAIN_H */
