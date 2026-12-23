/* autoslot.h - the user slots of the FT-family apps (FT8, FT4, Q65, JT4, JS8): starter texts and the check of a slot
 * against the app's protocol, with a plain reason when it cannot be sent. Used by AUTOSET.APP (the editor) and the host
 * test apps/common/test/t_autoslot.c; the apps themselves only read the slots (autoseq.h as__slots).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Protocol rules from the headers it calls: ftx_pack.h (QEX July/August 2020: Table 7 CQ modifiers "CQ nnn" /
 * "CQ A..ZZZZ", type 0.0 free text of 13 characters of " 0-9A-Z+-./?"), jt4_msg.h (JT65 / JT4 72-bit messages: CQ is one
 * fixed value, 13 characters of free text), js8_proto.h (JS8 heartbeat CQ forms, directed frames, Huffman text).
 *
 * A slot is one of two kinds:
 *   CQ    "CQ <word>": our CQ with that word (FT8 / FT4 / Q65: "CQ POTA N0BIC EM73"; JS8: one of the CQ forms this build knows);
 *         used through cqslot= (the automation's CQ)
 *   text  anything else: a message sent as it is (FT: a standard message or 13 characters of free text; JT4 the same;
 *         JS8: "CALL text" / "@ALLCALL text" as a directed message, or plain text for the closing 73 frame);
 *         used through endslot= (our closing 73) or AUTOSET's "send once" (AUTOSEND.TXT)
 * sl_check() upper-cases the slot in place, trims it, and returns 0 or the reason (a static string or why[]). */
#ifndef AUTOSLOT_H
#define AUTOSLOT_H
#include <stdint.h>
#include "ftx_pack.h"
#include "jt4_msg.h"
#include "js8_proto.h"

enum { SL_FT = 0, SL_JT4 = 1, SL_JS8 = 2 };             /* protocol family: FT8 / FT4 / Q65, JT4, JS8              */
enum { SL_EMPTY = 0, SL_CQ = 1, SL_TEXT = 2 };
enum { SL_USE_CQ = 1, SL_USE_END = 2, SL_USE_ONCE = 3 };
#define SL_MAX 31                                       /* characters a slot holds (JS8 directed text); FT / JT4 13  */
#define SL_JS8_FRAMES 6                                 /* a JS8 slot message: at most 6 frames (about 90 s at Normal) */

/* starter slots (AUTOSET shows them while <APP>.CFG has no slot lines; SAVE writes them) */
static const char *const SL_START_FT[8] = { "CQ DX", "CQ POTA", "CQ SOTA", "CQ NA", "CQ EU", "TNX 73 GL", "TU FER QSO 73", "QRT 73 ALL" };
static const char *const SL_START_JT4[8] = { "TNX 73 GL", "TU FER QSO 73", "QRT 73 ALL", "TNX QSO 73", "PSE QSY", "", "", "" };
/* JS8: only the CQ forms this build knows (js8_proto.h): the original line (-DJS8_CQ_GPLTABLE) has its starters in
 * js8_cqgpl.h, the own-code line uses the measured forms */
#ifdef JS8_SL_START
static const char *const SL_START_JS8[8] = JS8_SL_START;
#else
static const char *const SL_START_JS8[8] = { "CQ DX", "CQ CQ CQ", "CQ CQ", "TNX FB QSO 73 GL", "@ALLCALL QRT 73", "@ALLCALL QRV", "", "" };
#endif
#ifndef JS8_CQ_FORMS_TEXT
#define JS8_CQ_FORMS_TEXT "JS8 CQ: CQ CQ CQ, CQ DX or CQ CQ (others not measured yet)"
#endif

static char *sl__ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
/* upper case, no leading / trailing / double blanks (in place); returns the length */
static int sl_norm(char *t)
{
    int n = 0;
    for (int i = 0; t[i]; i++) {
        char c = t[i]; if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        if (c == ' ' && (n == 0 || t[n - 1] == ' ')) continue;
        t[n++] = c;
    }
    while (n && t[n - 1] == ' ') n--;
    t[n] = 0; return n;
}
static int sl_kind(const char *t) { return !t[0] ? SL_EMPTY : t[0] == 'C' && t[1] == 'Q' && t[2] == ' ' ? SL_CQ : SL_TEXT; }
static const char *sl__badch(char *why, char c, const char *set)
{
    char *p = sl__ps(why, "'"); *p++ = c; p = sl__ps(p, "' cannot be sent ("); p = sl__ps(p, set); sl__ps(p, ")");
    return why;
}
/* JS8: the CQ form number of "CQ ..." (or -1) */
static int sl_js8_form(const char *t) { for (int i = 0; i < 8; i++) if (JS8_CQ[i] && js8__eq(JS8_CQ[i], t)) return i; return -1; }

/* 0 = the slot can be sent (t normalised in place), else the reason. me / grid: our call and locator (the CQ check
 * packs the whole CQ). why: at least 64 bytes. */
static const char *sl_check(int proto, char *t, const char *me, const char *grid, char *why)
{
    int n = sl_norm(t), k = sl_kind(t);
    if (!n) return 0;
    if (n > SL_MAX) return "31 characters at most";
    if (proto == SL_JS8) {
        if (k == SL_CQ || (t[0] == 'C' && t[1] == 'Q' && !t[2])) return sl_js8_form(t) >= 0 ? 0 :
            JS8_CQ_FORMS_TEXT;
        for (int i = 0; t[i]; i++) if (t[i] != ' ' && t[i] != '@' && !js8_huff_of(t[i])) return sl__badch(why, t[i], "no JS8 code known for it");
        char to[16]; int i = 0; while (t[i] && t[i] != ' ' && i < 15) { to[i] = t[i]; i++; }
        to[i] = 0; uint32_t c;
        if (t[0] == '@' && js8_pack28(to, &c)) return "@ALLCALL or @APRSIS only";
        if (js8_pack28(to, &c) == 0 && me && me[0]) {           /* a directed message: it must fit the frames         */
            struct js8_frame F[SL_JS8_FRAMES]; int err = 0;
            js8_typed(me, t, F, SL_JS8_FRAMES, &err);
            if (err == JS8_E_FROM) return "your call cannot be sent in JS8 (standard calls only)";
            if (err == JS8_E_LONG) return "too long: more than 6 JS8 frames";
        }
        return 0;
    }
    if (proto == SL_JT4) {
        if (k == SL_CQ) return "JT4 has no CQ words (CQ is one value: CQ CALL GRID)";
        uint8_t d[9]; int std = 0, r = jt4_pack_any(t, d, &std);
        if (r == JT4_E_CHAR) { for (int i = 0; t[i]; i++) { int ok = 0; for (int j = 0; jt4_txt[j]; j++) ok |= jt4_txt[j] == t[i];
                                   if (!ok) return sl__badch(why, t[i], "JT4 text: A-Z 0-9 space + - . / ?"); } }
        if (r == JT4_E_LEN) return "13 characters at most (JT4 free text)";
        return r ? "not a JT4 message (free text: 13 characters)" : 0;
    }
    /* FT8 / FT4 / Q65: 77-bit messages */
    for (int i = 0; t[i]; i++) if (ftx__idx(FTX_C42, t[i]) < 0) return sl__badch(why, t[i], "FT text: A-Z 0-9 space + - . / ?");
    uint8_t a[10];
    if (k == SL_CQ) {
        const char *w = t + 3; int wl = 0; uint32_t c28;
        while (w[wl] && w[wl] != ' ') wl++;
        if (w[wl]) return "CQ and one word: CQ DX, CQ POTA, CQ NA, CQ 145";
        if (!ftx__cqmod(w, wl, &c28)) return "the CQ word: 1-4 letters or 3 digits (CQ POTA, CQ 145)";
        char m[48], *p = sl__ps(m, t); *p++ = ' '; p = sl__ps(p, me && me[0] ? me : "K1ABC"); *p++ = ' ';
        char g[5] = { 'F', 'N', '4', '2', 0 }; if (grid && ftx__grid4(grid)) for (int i = 0; i < 4; i++) g[i] = grid[i];
        sl__ps(p, g);
        if (ftx_pack(m, a, FTX_RULES_ANY) || ftx__get(a, 74, 3) != 1u) return "your call cannot go with a CQ word (standard calls only)";
        return 0;
    }
    int r = ftx_pack(t, a, FTX_RULES_ANY);
    if (r) return n > 13 ? "13 characters at most (FT free text)" : "not an FT message";
    return 0;
}
/* the slot as the given use: 0 = fine, else the reason (the slot itself checked first) */
static const char *sl_use(int proto, char *t, int use, const char *me, const char *grid, char *why)
{
    const char *e = sl_check(proto, t, me, grid, why); if (e) return e;
    int k = sl_kind(t);
    if (!k) return "the slot is empty";
    if (use == SL_USE_CQ) {
        if (proto == SL_JS8 && t[0] == 'C' && t[1] == 'Q') return 0;
        return k == SL_CQ ? 0 : "CQ uses a slot that starts with CQ";
    }
    if (k == SL_CQ) return "a CQ slot is sent by CQ (set it as CQ uses)";
    if (use == SL_USE_ONCE && proto == SL_JS8) {
        char to[16]; int i = 0; uint32_t c; while (t[i] && t[i] != ' ' && i < 15) { to[i] = t[i]; i++; }
        to[i] = 0; if (js8_pack28(to, &c) || !t[i]) return "JS8 sends CALL text or @ALLCALL text";
    }
    return 0;
}
#endif
