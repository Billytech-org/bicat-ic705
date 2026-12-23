/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/autoslot.h (the FT-family user slots, AUTOSET's check): every starter slot is valid; every
 * valid FT slot is packed into 77 bits and unpacked back to the same text (CQ slots as the whole CQ "CQ POTA N0BIC
 * EM73"); JT4 / JS8 slots pack too; unpackable slots are refused with a plain reason; the slot uses (CQ, closing, once).
 *   gcc -O1 -Wall -o t_autoslot t_autoslot.c && ./t_autoslot          (exit 1 on a failure; -v prints every slot) */
#include <stdio.h>
#include <string.h>
#include "../autoslot.h"

static int fails, checks, verbose;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* an FT slot: pack it the way the app sends it (CQ slot: the whole CQ) and unpack it; the text must come back */
static void ft_round(const char *slot, const char *me, const char *grid)
{
    char t[40], why[80], m[48]; strcpy(t, slot);
    const char *e = sl_check(SL_FT, t, me, grid, why);
    CHECK(!e, "FT slot '%s' refused: %s", slot, e ? e : "");
    if (e || !t[0]) return;
    if (sl_kind(t) == SL_CQ) snprintf(m, sizeof m, "%s %s %.4s", t, me, grid); else strcpy(m, t);
    uint8_t a[10]; char back[48]; struct ftx_hashtab ht; ftx_hash_clear(&ht);
    int r = ftx_pack(m, a, FTX_RULES_ANY), u = r ? -9 : ftx_unpack(a, back, &ht);
    CHECK(!r && !u && !strcmp(back, m), "FT '%s': pack %d unpack %d -> '%s'", m, r, u, u ? "" : back);
    if (verbose) printf("FT  %-16s -> i3 %u n3 %u -> '%s'\n", m, ftx__get(a, 74, 3), ftx__get(a, 71, 3), back);
    /* FT8.APP sends with STRICT rules, then ftx_pack_slot: the same 77 bits as the full rules */
    uint8_t b[10]; int strict = ftx_pack(m, b, FTX_RULES_STRICT) == 0, rs = !strict && ftx_pack_slot(m, b);
    char b2[48] = ""; if (!rs) ftx_unpack(b, b2, &ht);
    CHECK(!rs && (strict ? !strcmp(b2, m) : !memcmp(a, b, 10)), "FT8 packing of '%s' (%d): '%s'", m, rs, b2);   /* STRICT: RR73 as a locator */
}
static void jt4_round(const char *slot)
{
    char t[40], why[80]; strcpy(t, slot);
    const char *e = sl_check(SL_JT4, t, "N0BIC", "EM73", why);
    CHECK(!e, "JT4 slot '%s' refused: %s", slot, e ? e : "");
    if (e || !t[0]) return;
    uint8_t d[9]; int std = 0; char back[32];
    int r = jt4_pack_any(t, d, &std), u = r ? -9 : jt4_unpack(d, back);
    CHECK(!r && !u && !strcmp(back, t), "JT4 '%s': pack %d unpack %d -> '%s'", t, r, u, u ? "" : back);
    if (verbose) printf("JT4 %-16s -> '%s'\n", t, back);
}
static void js8_ok(const char *slot)
{
    char t[40], why[80]; strcpy(t, slot);
    const char *e = sl_check(SL_JS8, t, "N0BIC", "EM73", why);
    CHECK(!e, "JS8 slot '%s' refused: %s", slot, e ? e : "");
    if (e || !t[0]) return;
    if (sl_kind(t) == SL_CQ || !strcmp(t, "CQ")) {               /* the heartbeat CQ with that form decodes back as it   */
        int f = sl_js8_form(t); uint8_t p9[9]; char out[72]; int kind;
        CHECK(f >= 0 && !js8_pack_hb(p9, "N0BIC", "EM73", 1, f), "JS8 form %s", t);
        js8_frame_text(p9, JS8_T_FIRST | JS8_T_LAST, out, &kind);
        CHECK(strstr(out, t) != 0, "JS8 CQ '%s' decodes as '%s'", t, out);
        if (verbose) printf("JS8 %-16s -> form %d '%s'\n", t, f, out);
        return;
    }
    char to[16]; int i = 0; uint32_t c; while (t[i] && t[i] != ' ') { to[i] = t[i]; i++; } to[i] = 0;
    const char *text = t;
    if (!js8_pack28(to, &c)) {                                   /* directed: the frames carry the text after the call */
        struct js8_frame F[8]; int err = 0, n = js8_typed("N0BIC", t, F, 8, &err);
        CHECK(n >= 2 && !err, "JS8 '%s': %d frames err %d", t, n, err);
        text = t + i + 1;
        char all[64] = ""; for (int k = 1; k < n; k++) { char o[72]; int kind; js8_frame_text(F[k].p9, F[k].type, o, &kind); strcat(all, o); }
        CHECK(!strcmp(all, text), "JS8 '%s' text frames '%s'", t, all);
        if (verbose) printf("JS8 %-16s -> %d frames, text '%s'\n", t, n, all);
    } else {                                                     /* plain text (the closing): data frames only          */
        char all[72] = ""; int pos = 0, nf = 0;
        while (text[pos] && nf < 8) { uint8_t p9[9]; char o[72]; int kind, used = js8_pack_data(p9, text + pos); if (!used) break;
                                      js8_frame_text(p9, 0, o, &kind); strcat(all, o); pos += used; nf++; }
        CHECK(!strcmp(all, text), "JS8 text '%s' -> '%s' (%d frames)", text, all, nf);
        if (verbose) printf("JS8 %-16s -> %d text frames '%s'\n", t, nf, all);
    }
}
static void refused(int proto, const char *slot, const char *want)
{
    char t[48], why[80]; strcpy(t, slot);
    const char *e = sl_check(proto, t, "N0BIC", "EM73", why);
    CHECK(e && strstr(e, want), "%d '%s' should be refused (%s): %s", proto, slot, want, e ? e : "accepted");
    if (verbose && e) printf("refused %d %-18s: %s\n", proto, slot, e);
}

int main(int argc, char **argv)
{
    verbose = argc > 1;
    for (int i = 0; i < 8; i++) { ft_round(SL_START_FT[i], "N0BIC", "EM73"); jt4_round(SL_START_JT4[i]); js8_ok(SL_START_JS8[i]); }
    /* more FT slots: CQ words of every kind, free texts, a standard message, lower case and blanks */
    const char *ft[] = { "CQ TEST", "CQ 145", "CQ A", "CQ ZZZZ", "CQ JA", "TNX 73", "PSE QSY 7074", "GL 73 +-./?",
                         "K1ABC N0BIC RR73", "  tnx  fb 73 ", "QRZ?", "HI ALL" };
    for (unsigned i = 0; i < sizeof ft / sizeof *ft; i++) ft_round(ft[i], "N0BIC", "EM73");
    ft_round("CQ POTA", "W1AW", "FN31"); ft_round("CQ SOTA", "VK2XX", "QF56");
    { char t[40] = "  tnx  fb 73 ", why[80]; sl_check(SL_FT, t, "N0BIC", "EM73", why); CHECK(!strcmp(t, "TNX FB 73"), "normalised '%s'", t); }
    /* every FT slot the editor can hold: 1-4 letters / 3 digits as CQ words (all 26^1..26^2 + digits sampled) */
    { int bad = 0; char s[12];
      for (int a = 'A'; a <= 'Z'; a++) for (int b = 'A'; b <= 'Z'; b++) { snprintf(s, sizeof s, "CQ %c%c", a, b); char t[12]; strcpy(t, s);
          char why[80]; if (sl_check(SL_FT, t, "N0BIC", "EM73", why)) bad++; else { char m[40]; snprintf(m, sizeof m, "%s N0BIC EM73", t);
          uint8_t q[10]; char back[48]; if (ftx_pack(m, q, FTX_RULES_ANY) || ftx_unpack(q, back, 0) || strcmp(back, m)) bad++; } }
      for (int d = 0; d < 1000; d += 37) { snprintf(s, sizeof s, "CQ %03d", d); char t[12], why[80]; strcpy(t, s); char m[40]; snprintf(m, sizeof m, "%s N0BIC EM73", t);
          uint8_t q[10]; char back[48]; if (sl_check(SL_FT, t, "N0BIC", "EM73", why) || ftx_pack(m, q, FTX_RULES_ANY) || ftx_unpack(q, back, 0) || strcmp(back, m)) bad++; }
      CHECK(!bad, "%d of the 2-letter / 3-digit CQ words did not round-trip", bad); }
    /* refusals with a plain reason */
    refused(SL_FT, "CQ POTAS", "1-4 letters");
    refused(SL_FT, "CQ 12", "1-4 letters or 3 digits");
    refused(SL_FT, "CQ DX NOW", "one word");
    refused(SL_FT, "HELLO WORLD!", "'!' cannot be sent");
    refused(SL_FT, "THIS IS TOO LONG", "13 characters");
    refused(SL_FT, "TNX_73", "'_' cannot be sent");
    { char t[16] = "CQ POTA", why[80]; const char *e = sl_check(SL_FT, t, "PJ4/K1ABC", "FK52", why);
      CHECK(e && strstr(e, "standard calls"), "non-standard own call with a CQ word: %s", e ? e : "accepted"); }
    refused(SL_JT4, "CQ DX", "no CQ words");
    refused(SL_JT4, "TNX FB QSO 73 GL", "13 characters");
    refused(SL_JT4, "TNX #1", "'#' cannot be sent");
    refused(SL_JS8, "CQ POTA", "JS8 CQ");
    refused(SL_JS8, "@FOO HELLO", "@ALLCALL");
    refused(SL_JS8, "TNX #1", "no JS8 code");
    refused(SL_JS8, "K1ABC TNX FER THE FB QSO 73 ES GL DR OM", "31 characters");
    /* JS8 CQ forms 2-5 and 7 (owner 2026-12-10): named only in the original line's build (-DJS8_CQ_GPLTABLE); the
     * own-code build has no name for them: not sendable, a received one shows as "CQ(n)" */
    { static const int unk[] = { 2, 3, 4, 5, 7 };
      for (int i = 0; i < 5; i++) { int f = unk[i];
#ifdef JS8_CQ_GPLTABLE
        CHECK(JS8_CQ[f] != 0, "GPL table: form %d has a name", f); if (JS8_CQ[f]) js8_ok(JS8_CQ[f]);
#else
        CHECK(JS8_CQ[f] == 0, "own build: form %d must have no name", f);
        uint8_t p9[9]; char out[72], want[8]; int kind; snprintf(want, sizeof want, "CQ(%d)", f);
        CHECK(!js8_pack_hb(p9, "N0BIC", "EM73", 1, f), "pack form %d", f);
        js8_frame_text(p9, JS8_T_FIRST | JS8_T_LAST, out, &kind);
        CHECK(strstr(out, want) && strstr(out, "EM73"), "form %d decodes as '%s'", f, out);
#endif
      }
#ifndef JS8_CQ_GPLTABLE
      refused(SL_JS8, "CQ", "JS8 CQ");
#endif
      for (int i = 0; i < 8; i++) { char t[40]; strcpy(t, SL_START_JS8[i]);    /* every starter is a known form or text */
        if (sl_kind(t) == SL_CQ) CHECK(sl_js8_form(t) >= 0, "starter '%s' is no known form", t); } }
    /* uses */
    { char t[40], why[80];
      strcpy(t, "TNX 73 GL"); CHECK(sl_use(SL_FT, t, SL_USE_CQ, "N0BIC", "EM73", why) != 0, "a text is no CQ");
      strcpy(t, "CQ POTA"); CHECK(sl_use(SL_FT, t, SL_USE_CQ, "N0BIC", "EM73", why) == 0, "CQ POTA as CQ");
      strcpy(t, "CQ POTA"); CHECK(sl_use(SL_FT, t, SL_USE_END, "N0BIC", "EM73", why) != 0, "CQ is no closing");
      strcpy(t, "TNX 73 GL"); CHECK(sl_use(SL_FT, t, SL_USE_ONCE, "N0BIC", "EM73", why) == 0, "text once");
      strcpy(t, ""); CHECK(sl_use(SL_FT, t, SL_USE_END, "N0BIC", "EM73", why) != 0, "empty slot");
      strcpy(t, "CQ CQ CQ"); CHECK(sl_use(SL_JS8, t, SL_USE_CQ, "N0BIC", "EM73", why) == 0, "JS8 CQ CQ CQ");
      strcpy(t, "TNX FB QSO 73 GL"); CHECK(sl_use(SL_JS8, t, SL_USE_END, "N0BIC", "EM73", why) == 0, "JS8 closing text");
      strcpy(t, "TNX FB QSO 73 GL"); CHECK(sl_use(SL_JS8, t, SL_USE_ONCE, "N0BIC", "EM73", why) != 0, "JS8 once needs a call");
      strcpy(t, "@ALLCALL QRT 73"); CHECK(sl_use(SL_JS8, t, SL_USE_ONCE, "N0BIC", "EM73", why) == 0, "JS8 @ALLCALL once"); }
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
