/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_morse.c - MORSE.APP's trainer core (morsetrain.h): the Koch order, Farnsworth timing against the ARRL / Bloom
 * formula (and PARIS = 50 dots), the element sequence of a text, the sidetone (its length, its pitch by zero
 * crossings, its raised-cosine edges, silence between), lesson groups, copy scoring and the 90 % rule. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../morsetrain.h"

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

int main(void)
{
    /* ---- Koch order: 41 distinct signs, each with a Morse code */
    if (strlen(MT_KOCH) != 41) FAIL("Koch order has %zu signs", strlen(MT_KOCH));
    for (int i = 0; MT_KOCH[i]; i++) { if (!cw_code(MT_KOCH[i])) FAIL("no code for %c", MT_KOCH[i]); for (int j = 0; j < i; j++) if (MT_KOCH[i] == MT_KOCH[j]) FAIL("%c twice", MT_KOCH[i]); }
    if (mt_lesson_chars(1) != 2 || mt_lesson_chars(40) != 41 || mt_lesson_chars(99) != 41 || mt_lesson_chars(0) != 2) FAIL("lesson sizes");

    /* ---- timing: standard (eff >= wpm): dot 1200/wpm, gaps 3 and 7 dots; PARIS takes one minute per word */
    struct mt_timing T = mt_timing(20, 20);
    if (fabs(T.dot - 60.0) > 1e-9 || fabs(T.cgap - 180.0) > 1e-9 || fabs(T.wgap - 420.0) > 1e-9) FAIL("20/20: %f %f %f", T.dot, T.cgap, T.wgap);
    double d = mt_duration_ms("PARIS ", &T);
    if (fabs(d - 3000.0) > 1e-6) FAIL("PARIS at 20 wpm: %.1f ms (want 3000)", d);
    /* Farnsworth: ta = (60c - 37.2s) / (cs) s, tc = 3 ta / 19, tw = 7 ta / 19; "PARIS " then takes 60/s seconds */
    for (int c = 15; c <= 30; c += 5) for (int s = 5; s < c; s += 3) {
        struct mt_timing F = mt_timing(c, s);
        double ta = (60.0 * c - 37.2 * s) / (c * s) * 1000.0;
        if (fabs(F.cgap - 3 * ta / 19) > 1e-6 || fabs(F.wgap - 7 * ta / 19) > 1e-6 || fabs(F.dot - 1200.0 / c) > 1e-9) FAIL("%d/%d timing", c, s);
        double w = mt_duration_ms("PARIS ", &F);
        if (fabs(w - 60000.0 / s) > 1.0) FAIL("%d/%d: PARIS %.1f ms, want %.1f", c, s, w, 60000.0 / s);
    }
    struct mt_timing X = mt_timing(18, 25);                          /* effective above character speed: standard   */
    if (fabs(X.cgap - 3 * X.dot) > 1e-9) FAIL("eff > wpm not clamped");

    /* ---- the elements of a text: on / off times */
    struct mt_el el[64]; int n = mt_elements("AE N", &T, el, 64);
    /* A .- : dot gap dash ; char gap ; E . ; word gap ; N -. */
    double want[][2] = { { 1, 60 }, { 0, 60 }, { 1, 180 }, { 0, 180 }, { 1, 60 }, { 0, 420 }, { 1, 180 }, { 0, 60 }, { 1, 60 }, { 0, 180 } };
    if (n != 10) FAIL("AE N: %d elements", n);
    for (int i = 0; i < n && i < 10; i++) if (el[i].on != (int)want[i][0] || fabs(el[i].ms - want[i][1]) > 1e-9) FAIL("element %d: %d %.1f", i, el[i].on, el[i].ms);
    if (mt_elements("#~", &T, el, 64) != 0) FAIL("signs without a code made elements");

    /* ---- sidetone: 8 kHz samples, the tone's pitch, the length, silence in the gaps, no clicks */
    struct mt_gen G; mt_gen_init(&G, "PARIS ", &T, 700, 0.5);
    static int16_t pcm[40000]; int ns = 0, k;
    while ((k = mt_gen_audio(&G, pcm + ns, 256 < 40000 - ns ? 256 : 40000 - ns)) > 0) ns += k;
    if (abs(ns - 24000) > 2) FAIL("PARIS at 20 wpm: %d samples, want 24000", ns);
    int zc = 0, on = 0, peak = 0, jump = 0;
    for (int i = 1; i < 480; i++) { if ((pcm[i - 1] < 0) != (pcm[i] < 0)) zc++; }          /* the first dot: 60 ms  */
    if (abs(zc - 84) > 3) FAIL("first dot: %d zero crossings in 60 ms, want 84 (700 Hz)", zc);
    for (int i = 0; i < ns; i++) { int a = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (a > peak) peak = a; if (a > 100) on++;
        }
    for (int i = 0; i < 4; i++) if (abs(pcm[i]) > 1500 || abs(pcm[476 + i]) > 1500) jump++;   /* raised-cosine edges */
    if (peak < 15000 || peak > 17000) FAIL("level %d (0.5 of full scale)", peak);
    if (jump) FAIL("%d samples at an element edge over 1500: clicks", jump);
    for (int i = 480 + 40; i < 960 - 40; i++) if (pcm[i] != 0) { FAIL("the element gap is not silent at %d", i); break; }
    /* the gen can be stopped and restarted */
    mt_gen_init(&G, "E", &T, 600, 0.3); ns = 0; while ((k = mt_gen_audio(&G, pcm + ns, 100)) > 0) ns += k;
    if (abs(ns - 480 - 1440) > 2) FAIL("E: %d samples (a dot and the closing gap)", ns);

    /* ---- lesson groups: only the lesson's signs, groups of g, the newest sign well represented */
    struct mt_rng R = { 705 }; char txt[256];
    for (int les = 1; les <= 40; les++) {
        mt_lesson_text(&R, les, 50, 5, txt, sizeof txt);
        int nn = mt_lesson_chars(les), cnt_new = 0, chars = 0;
        for (int i = 0; txt[i]; i++) {
            if (txt[i] == ' ') { if ((i + 1) % 6) FAIL("lesson %d: space at %d", les, i); continue; }
            chars++; if (!strchr(MT_KOCH, txt[i]) || strchr(MT_KOCH, txt[i]) - MT_KOCH >= nn) FAIL("lesson %d: '%c' not taught yet", les, txt[i]);
            if (txt[i] == MT_KOCH[nn - 1]) cnt_new++;
        }
        if (chars != 50) FAIL("lesson %d: %d signs", les, chars);
        if (cnt_new < 50 / (2 * nn)) FAIL("lesson %d: the new sign only %d times", les, cnt_new);
    }

    /* ---- scoring: edit distance, per-sign misses, the 90 % rule */
    struct mt_score S;
    mt_score("KMKMK MMKKM", "KMKMK MMKKM", &S); if (S.sent != 10 || S.errors != 0 || S.pct != 100) FAIL("perfect: %d %d %d", S.sent, S.errors, S.pct);
    mt_score("KMKMK MMKKM", "kmkm  mmkkm", &S); if (S.errors != 1 || S.pct != 90) FAIL("one missed: %d %d", S.errors, S.pct);
    mt_score("KMKMK MMKKM", "KMKMK MMKKMK", &S); if (S.errors != 1) FAIL("one extra: %d", S.errors);
    mt_score("KMKMK MMKKM", "KMRMK MMKKM", &S); if (S.errors != 1 || S.miss['K' - 32] != 1) FAIL("one wrong: %d, K missed %d", S.errors, S.miss['K' - 32]);
    mt_score("KMKMK MMKKM", "", &S); if (S.pct != 0 || S.errors != 10) FAIL("nothing copied: %d %d", S.pct, S.errors);
    mt_score("ABCDE", "  ABCDE  ", &S); if (S.errors) FAIL("spaces counted");
    if (!mt_pass(90) || mt_pass(89)) FAIL("90 %% rule");
    /* MORSE.CFG */
    int32_t v[MORSE_NCK]; kv_load("wpm=25\r\neff=12\r\ntone=650\r\nlesson=7\r\n", MORSE_CK, MORSE_NCK, v);
    if (v[0] != 25 || v[1] != 12 || v[2] != 650 || v[3] != 7) FAIL("MORSE.CFG");
    /* ---- CALLS drill: calls of the asked form, the speed follows the answers, points */
    struct mt_rng R2 = { 12345 }; char c[16]; int n0 = 0, other = 0;
    for (int i = 0; i < 2000; i++) {
        int n = mt_call(&R2, 0, c);
        if (c[0] != 'N' || c[1] != '0' || n < 3 || n > 5) { FAIL("form 0 call %s", c); break; }
        n = mt_call(&R2, 1, c);
        if (n < 3 || n > 9 || !cw_code(c[0])) { FAIL("form 1 call %s", c); break; }
        int dig = 0; for (int k = 0; c[k]; k++) dig += c[k] >= '0' && c[k] <= '9';
        if (!dig) { FAIL("form 1 call without a digit %s", c); break; }
        if (c[0] == 'N' && c[1] == '0') n0++; else other++;
    }
    if (other < 1900) FAIL("form 1 is mostly not N0 (%d / %d)", other, n0);
    struct mt_drill D; mt_drill_init(&D, 20, 4);
    mt_drill_next(&D, &R2, 0); strcpy(D.call, "N0ABC");
    if (!mt_drill_answer(&D, "n0abc") || D.wpm != 21 || D.score != 20 * 5 || D.top != 20) FAIL("right: %d %d %d", D.wpm, D.score, D.top);
    strcpy(D.call, "N0XYZ");
    if (mt_drill_answer(&D, "N0XY") || D.wpm != 20 || D.right != 1) FAIL("wrong: %d %d", D.wpm, D.right);
    strcpy(D.call, "N0Q"); D.replays = 1;
    if (!mt_drill_answer(&D, "N0Q") || D.score != 100 + 20 * 3 / 2) FAIL("replayed: half points %d", D.score);
    mt_drill_answer(&D, "x");
    if (!mt_drill_done(&D) || D.n != 4 || D.right != 2) FAIL("done: %d %d", D.n, D.right);
    mt_drill_init(&D, 5, 1); if (D.wpm != 10) FAIL("drill floor 10 WPM");
    kv_load("calls=30\r\nform=1\r\n", MORSE_CK, MORSE_NCK, v);
    if (v[7] != 30 || v[8] != 1) FAIL("MORSE.CFG calls / form: %d %d", v[7], v[8]);
    printf(fails ? "t_morse: %d FAILED\n" : "t_morse: ALL PASS\n", fails);
    return fails != 0;
}
