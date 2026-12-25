/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: apps/morse/morsetrain.h (ITU-R M.1677-1 signs and timing, PARIS, Farnsworth spacing after Bloom /
 * ARRL 1990, the Koch method, Levenshtein copy score). The sidetone goes to the speaker only: MORSE.APP never
 * transmits and never keys the radio (it calls no transmit service at all).
 *
 * MORSE - a Morse trainer (docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md G33), v1.
 *   PLAY     a test of chars= signs of the Koch lesson (lesson 1 = K M; each lesson one more sign), in groups of
 *            group=, at wpm= character speed with eff= Farnsworth spacing, tone= Hz on the speaker (Icom's voice-player
 *            path; the receiver is muted while it plays). Type what you hear on the on-screen keyboard (or a PC
 *            keyboard), during or after; OK scores it.
 *   score    the percentage of signs copied (edit distance), the signs you missed most, sent and copied text; 90 % or
 *            more passes the lesson: the next lesson (one new sign) is saved to MORSE.CFG.
 *   NEW      plays the lesson's newest sign five times, shown on the screen.
 *   HEAR     type anything and OK: it is played back (listen to how a text sounds).
 *   REPLAY   the last test again (in CALLS: the call again, for half the points). SET: speeds, tone, lesson, signs,
 *            group, level, the CALLS drill (MORSE.CFG).
 *   CALLS    (1.1, 2026-12-25) the call sign drill: calls= calls one at a time at the drill's speed (from wpm=, standard
 *            spacing); type it and OK: right = 1 WPM faster and speed x letters points, wrong = 1 WPM slower; at the
 *            end the score, right calls and top speed go to the daily log. form=0 N0 calls, 1 every usual form.
 * Memory: big stack (20 KB, the full screen); window bss: the element list of a test (10 KB), the score table. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/osk.h"
#include "../common/txtfmt.h"
#include "morsetrain.h"

void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.1"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x50, 0xd0, 0x70)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define OSK_Y 118
#define OSK_H 132

static struct view V; static struct gfx_surf S;
static int32_t CFG[MORSE_NCK];
#define C_WPM CFG[0]
#define C_EFF CFG[1]
#define C_TONE CFG[2]
#define C_LESSON CFG[3]
#define C_CHARS CFG[4]
#define C_GROUP CFG[5]
#define C_VOL CFG[6]
#define C_CALLS CFG[7]
#define C_FORM CFG[8]
static struct mt_gen G; static struct mt_rng RNG;
static char sent[160], copy[160]; static int ncopy, playing, mode;   /* mode 0 test, 1 hear, 2 new sign, 3 CALLS   */
static struct mt_drill D; static int d_last = -1; static char d_prev[12];   /* CALLS: last answer right / wrong   */
static struct mt_score SC; static int scored, passed; static char missed[12];   /* the signs missed most, "K R "  */
static int dirty = 1, quit, ui;                                   /* ui 0 main, 1 SET form                          */
static char msg[64]; static uint32_t msg_until;

static void say(const char *t) { char *p = msg; for (int i = 0; t[i] && i < 63; i++) *p++ = t[i]; *p = 0; msg_until = icap_ticks() + 6000u; dirty = 1; }
static int read_file(const char *name, char *b, int max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return fd;
    int n = 0, r;
    while (n < max - 1 && (r = icap_read(fd, b + n, (uint32_t)(max - 1 - n))) > 0) n += r;
    icap_close(fd); b[n] = 0; return n;
}
static int cfg_save(void)
{
    char b[256]; int n = kv_text(b, sizeof b, "MORSE.CFG (MORSE.APP writes it: SET, a passed lesson); see the manual", MORSE_CK, MORSE_NCK, CFG);
    if (n < 0) return -1;
    int fd = icap_open("MORSE.CFG", ICAP_O_WRITE); if (fd < 0) return fd;
    int w = icap_write(fd, b, (uint32_t)n); icap_close(fd);
    return w == n ? 0 : w < 0 ? w : -1;
}

/* ---------------------------------------------------------------- sound */
static void play(const char *txt, int m)
{
    struct mt_timing t = m == 3 ? mt_timing(D.wpm, D.wpm) : mt_timing(C_WPM, C_EFF);
    bicat_spk_stop();
    mt_gen_init(&G, txt, &t, C_TONE, C_VOL / 10.0);
    playing = 1; mode = m; dirty = 1;
}
static void pump_audio(void)
{
    if (!playing) return;
    static int16_t b[400]; static int bn, bo;
    for (int guard = 0; guard < 8; guard++) {
        if (bo >= bn) { bn = mt_gen_audio(&G, b, 400); bo = 0; if (bn <= 0) { playing = 0; bn = 0; dirty = 1; return; } }
        int k = bicat_spk_write(b + bo, bn - bo);
        if (k < 0) { playing = 0; bn = bo = 0; say("speaker playback not offered (B-ICAT API 4)"); return; }
        if (k == 0) return;
        bo += k;
    }
}
static void stop_audio(void) { if (playing) { bicat_spk_stop(); playing = 0; dirty = 1; } }

/* ---------------------------------------------------------------- actions */
static void new_test(void)
{
    mt_lesson_text(&RNG, C_LESSON, C_CHARS, C_GROUP, sent, sizeof sent);
    ncopy = 0; copy[0] = 0; scored = 0; passed = 0;
    play(sent, 0);
}
static void drill_next(void) { mt_drill_next(&D, &RNG, C_FORM); ncopy = 0; copy[0] = 0; play(D.call, 3); }
static void drill_answer(void)
{
    stop_audio();
    int i = 0; for (; D.call[i]; i++) d_prev[i] = D.call[i]; d_prev[i] = 0;
    d_last = mt_drill_answer(&D, copy);
    if (!mt_drill_done(&D)) { drill_next(); return; }
    char t[64], *p = tf_s(t, "MORSE CALLS: "); p = tf_u(p, (uint32_t)D.right); *p++ = '/'; p = tf_u(p, (uint32_t)D.n);
    p = tf_s(p, " right, top "); p = tf_u(p, (uint32_t)D.top); p = tf_s(p, " wpm, score "); tf_u(p, (uint32_t)D.score);
    icap_decode_out(t);                                            /* the training record                           */
    say(t + 6); ncopy = 0; copy[0] = 0; dirty = 1;
}
static void score(void)
{
    if (mode == 1) { play(copy, 1); return; }                     /* HEAR: play what was typed                     */
    if (mode == 3) { if (!mt_drill_done(&D)) drill_answer(); return; }   /* CALLS: the answer, then the next call   */
    if (!sent[0]) { say("PLAY first"); return; }
    stop_audio();
    mt_score(sent, copy, &SC); scored = 1; passed = mt_pass(SC.pct);
    {   uint8_t m[64]; for (int c = 0; c < 64; c++) m[c] = SC.miss[c];
        char *q = missed;
        for (int k = 0; k < 4; k++) {                              /* the four signs missed most                    */
            int best = -1, bv = 0; for (int c = 0; c < 64; c++) if (m[c] > bv) { bv = m[c]; best = c; }
            if (best < 0) break;
            *q++ = (char)(best + 32); *q++ = ' '; m[best] = 0;
        }
        *q = 0; }
    char t[64], *p = tf_s(t, "MORSE lesson "); p = tf_u(p, (uint32_t)C_LESSON); p = tf_s(p, ": "); p = tf_u(p, (uint32_t)SC.pct); tf_s(p, " % copied");
    icap_decode_out(t);                                            /* B-ICAT's daily log: the training record       */
    if (passed && C_LESSON < 40) {
        C_LESSON++;
        int e = cfg_save();
        p = tf_s(t, "passed: lesson "); p = tf_u(p, (uint32_t)C_LESSON); p = tf_s(p, " adds "); *p++ = MT_KOCH[mt_lesson_chars(C_LESSON) - 1]; *p = 0;
        if (e) tf_s(p, " (not saved)");
        say(t);
    } else if (passed) say("passed the last lesson: all 41 signs");
    else say("under 90 %: the same lesson again (PLAY)");
    dirty = 1;
}
static void key(int c)
{
    if (c == 0x0d) { score(); return; }
    if (c == 0x08) { if (ncopy) copy[--ncopy] = 0; dirty = 1; return; }
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c < ' ' || c > 'Z' || ncopy >= (int)sizeof copy - 1) return;
    if (scored && mode != 3) { scored = 0; ncopy = 0; }
    copy[ncopy++] = (char)c; copy[ncopy] = 0; dirty = 1;
}

/* ---------------------------------------------------------------- SET (B-ICAT's form) */
static char fv[MORSE_NCK][6]; static struct bicat_field ff[MORSE_NCK]; static struct bicat_form F;
static const char *const FL[MORSE_NCK] = { "Character speed (wpm)", "Effective speed (wpm)", "Tone (Hz)", "Koch lesson (1-40)",
                                           "Signs per test", "Signs per group", "Level (1-10)", "CALLS: calls per drill",
                                           "CALLS: 0 N0 calls, 1 all forms" };
static void set_open(void)
{
    stop_audio();
    for (int i = 0; i < MORSE_NCK; i++) { tf_i(fv[i], CFG[i]); ff[i].label = FL[i]; ff[i].val = fv[i]; ff[i].max = 4; ff[i].kind = BICAT_FK_NUM; ff[i].rsv = 0; ff[i].opts = 0; }
    for (unsigned i = 0; i < sizeof F; i++) ((char *)&F)[i] = 0;
    F.title = "MORSE SETTINGS (MORSE.CFG)"; F.fld = ff; F.n = (uint8_t)MORSE_NCK;
    ui = 1;
}
static void set_poll(void)
{
    int r = bicat_form_poll(&F);
    if (r == BICAT_FORM_SAVE) {
        for (int i = 0; i < MORSE_NCK; i++) {
            int32_t v = 0; for (const char *p = fv[i]; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
            CFG[i] = v < MORSE_CK[i].min ? MORSE_CK[i].min : v > MORSE_CK[i].max ? MORSE_CK[i].max : v;
            tf_i(fv[i], CFG[i]);
        }
        int e = cfg_save();
        F.status = e == 0 ? "saved" : e == ICAP_E_FULL ? "SD card full: not saved" : "SD card: not saved"; if (e) F.dirty = 1; F.redraw = 1;
    }
    if (r == BICAT_FORM_EXIT) { ui = 0; dirty = 1; }
}

/* ---------------------------------------------------------------- screen */
static void title(void)
{
    char t[80], *p;
    gfx_fill(&S, 0, 0, W, 20, C_BAR); gfx_hline(&S, 0, 19, W, C_ACC);
    gfx_text(&S, 6, 2, "MORSE", GFX_FONT_S, C_ACC);
    p = tf_s(t, "lesson "); p = tf_u(p, (uint32_t)C_LESSON); p = tf_s(p, "  "); p = tf_u(p, (uint32_t)C_WPM); *p++ = '/';
    p = tf_u(p, (uint32_t)(C_EFF < C_WPM ? C_EFF : C_WPM)); p = tf_s(p, " wpm  "); p = tf_u(p, (uint32_t)C_TONE); tf_s(p, " Hz  speaker only");
    gfx_text(&S, 56, 2, t, GFX_FONT_S, C_TXT);
    gfx_text(&S, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void line(int y, const char *lab, const char *txt, gfx_px c)
{
    gfx_text(&S, 6, y, lab, GFX_FONT_S, C_DIM);
    char b[56]; int i = 0; for (; i < 52 && txt[i]; i++) b[i] = txt[i]; b[i] = 0;
    gfx_text(&S, 62, y, b, GFX_FONT_S, c);
}
static void draw(void)
{
    title();
    gfx_fill(&S, 0, 20, W, S.h - 20, C_BG);
    int nn = mt_lesson_chars(C_LESSON); char t[64], *p;
    p = tf_s(t, "signs: "); for (int i = 0; i < nn && i < 41; i++) *p++ = MT_KOCH[i]; *p = 0;
    gfx_text(&S, 6, 22, t, GFX_FONT_S, C_DIM);
    { char s1[2] = { MT_KOCH[nn - 1], 0 }; gfx_text(&S, 6 + gfx_text_w(t, GFX_FONT_S) - 8, 22, s1, GFX_FONT_S, C_ACC); }
    if (mode == 2 && playing) { char s2[2] = { MT_KOCH[nn - 1], 0 }; gfx_text(&S, 220, 40, s2, GFX_FONT_L, C_ACC); gfx_text(&S, 250, 46, "new sign", GFX_FONT_S, C_DIM); }
    else if (mode == 1) line(42, "hear:", copy[0] ? copy : "type, then OK", copy[0] ? C_TXT : C_DIM);
    else if (mode == 3) {                                          /* CALLS: progress, the last call, the copy      */
        p = tf_s(t, "call "); p = tf_u(p, (uint32_t)(D.n < D.total ? D.n + 1 : D.total)); *p++ = '/'; p = tf_u(p, (uint32_t)D.total);
        p = tf_s(p, "  "); p = tf_u(p, (uint32_t)D.wpm); p = tf_s(p, " wpm  right "); p = tf_u(p, (uint32_t)D.right);
        p = tf_s(p, "  top "); p = tf_u(p, (uint32_t)D.top); p = tf_s(p, "  score "); tf_u(p, (uint32_t)D.score);
        gfx_text(&S, 6, 40, t, GFX_FONT_S, C_TXT);
        if (d_last >= 0) line(56, d_last ? "right:" : "was:", d_prev, d_last ? C_OK : C_BAD);
        line(72, "copy:", mt_drill_done(&D) ? "CALLS again for a new drill" : copy, mt_drill_done(&D) ? C_DIM : C_TXT);
    }
    else if (scored) {
        line(40, "sent:", sent, C_TXT); line(56, "copy:", copy, passed ? C_OK : C_TXT);
        p = tf_u(t, (uint32_t)SC.pct); p = tf_s(p, " %  ("); p = tf_u(p, (uint32_t)SC.errors); p = tf_s(p, " errors)");
        if (missed[0]) { p = tf_s(p, "  missed most: "); tf_s(p, missed); }
        gfx_text(&S, 6, 72, t, GFX_FONT_S, passed ? C_OK : C_BAD);
    } else {
        line(40, "", playing ? "playing: listen and type what you hear" : sent[0] ? "OK scores your copy" : "PLAY starts a test", C_DIM);
        line(56, "copy:", copy, C_TXT);
    }
    static const char *const B[7] = { "PLAY", "REPLAY", "NEW", "HEAR", "CALLS", "SET", "EXIT" };
    for (int i = 0; i < 7; i++) {
        int x = i * 68 + 2; gfx_px bc = (i == 3 && mode == 1) || (i == 4 && mode == 3) ? C_ACC : C_BTN;
        gfx_fill(&S, x + 1, 92, 66, 22, bc);
        gfx_text(&S, x + 34 - gfx_text_w(B[i], GFX_FONT_S) / 2, 95, B[i], GFX_FONT_S, C_TXT);
    }
    osk_draw(&S, 0, OSK_Y, W, OSK_H);
    if (icap_ticks() < msg_until) { gfx_fill(&S, 0, 72, W, 18, C_BAR); gfx_text(&S, 4, 73, msg, GFX_FONT_S, C_ACC); }
    view_present(&V); dirty = 0;
}
static void touch(int x, int y)
{
    if (y < 20 && x >= 450) {
        static const char *const AB[] = { "Morse trainer: Koch lessons at full", "character speed, Farnsworth spacing,", "90 % = next lesson; CALLS: call drill.",
                                          "Sidetone on the speaker only:", "never transmits, never keys.", "Settings: MORSE.CFG / SET." };
        stop_audio(); about_show(&S, "MORSE", VERSION, "morse", AB, 6); dirty = 1; return; }
    if (y >= 90 && y < 116) {
        int b = (x - 2) / 68;
        if (b == 0) { mode = 0; new_test(); }
        else if (b == 1 && mode == 3) { if (!mt_drill_done(&D)) { D.replays++; play(D.call, 3); } }
        else if (b == 1) { if (sent[0]) { mode = 0; ncopy = 0; copy[0] = 0; scored = 0; play(sent, 0); } else say("PLAY first"); }
        else if (b == 2) { char s5[16]; char c = MT_KOCH[mt_lesson_chars(C_LESSON) - 1]; for (int i = 0; i < 5; i++) { s5[2 * i] = c; s5[2 * i + 1] = ' '; } s5[10] = 0; play(s5, 2); }
        else if (b == 3) { stop_audio(); mode = mode == 1 ? 0 : 1; ncopy = 0; copy[0] = 0; scored = 0; dirty = 1; }
        else if (b == 4) { mode = 3; scored = 0; d_last = -1; mt_drill_init(&D, C_WPM, C_CALLS); drill_next(); }
        else if (b == 5) set_open();
        else quit = 1;
        return;
    }
    if (y >= OSK_Y) { int c = osk_hit(0, OSK_Y, W, OSK_H, x, y); if (c) key(c); }
}
int app_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || view_open(&V, 0) != 0 || V.half) {
        if (V.open) view_close(&V);
        icap_set_line(0, "MORSE: needs B-ICAT's full screen (BICAT.CFG t2exec=1)");
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
    S = V.s;
    { static char b[256]; if (read_file("MORSE.CFG", b, sizeof b) < 0) b[0] = 0; kv_load(b, MORSE_CK, MORSE_NCK, CFG); }
    RNG.s = icap_ticks() * 2654435761u + 705u;
    bicat_spk_set_mute(BICAT_MUTE_PLAYING);
    say("v" VERSION ": PLAY, then type what you hear; OK scores");
    struct bicat_input ev; uint32_t last = 0;
    while (!quit && !icap_should_stop()) {
        if (ui == 1) { set_poll(); if (ui == 1) { icap_sleep_ms(20); continue; } }
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) quit = 1;
            else if (ev.type == BICAT_IN_CHAR) { if (ev.code == 0x1b) quit = 1; else key(ev.code); }
            else if (ev.type == BICAT_IN_TOUCH_DOWN) { int y = view_y(&V, &ev); if (y >= 0) touch(ev.x, y); }
        }
        pump_audio();
        if (dirty || icap_ticks() - last >= 1000u) { last = icap_ticks(); draw(); }
        icap_sleep_ms(playing ? 10 : 20);
    }
    stop_audio();
    view_close(&V);
    return 0;
}
