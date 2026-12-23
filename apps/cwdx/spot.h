/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: amateur CW calling practice (ITU-R M.1677-1 Part II 1.1: "CQ ... DE <call> K"; contest
 * "TEST <call>"); amateur call sign form: prefix with a digit, then a suffix (ITU Radio Regulations Art. 19.68-19.69).
 *
 * CQ / TEST spot finder for one CW text stream (CWDX: one per signal). Feed it the decoded characters; it returns a
 * call sign when a station calls:  CQ [CQ ...] [DX|POTA|SOTA|NA|EU|AS|AF|OC|SA|JA|TEST|QRP|WW|FD|...] [DE] <call>
 * or  TEST <call>. A call: 3-10 characters of A-Z 0-9 /, at least one letter and one digit, not a report (5NN, 599).
 * Header-only, no libc.
 *   struct spot s; spot_init(&s);  const char *call = spot_put(&s, c);   (0, or the call, valid until the next put)
 */
#ifndef CWDX_SPOT_H
#define CWDX_SPOT_H
#include <stdint.h>

#define SPOT_W 12                                   /* characters kept per word                               */
struct spot {
    char w[6][SPOT_W + 1];                          /* the last words, w[5] newest                            */
    char cur[SPOT_W + 1]; int n, over;
    char call[SPOT_W + 1];
};

static inline void spot_init(struct spot *s) { char *p = (char *)s; for (unsigned i = 0; i < sizeof *s; i++) p[i] = 0; }

static int spot__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static int spot__qual(const char *w)                /* words between CQ and the call                          */
{
    static const char *const Q[] = { "CQ", "DE", "DX", "POTA", "SOTA", "IOTA", "WWFF", "NA", "EU", "AS", "AF", "OC",
                                     "SA", "JA", "TEST", "QRP", "WW", "FD", "SST", "CWT", "MST", "NS", "K", 0 };
    for (int i = 0; Q[i]; i++) if (spot__eq(w, Q[i])) return 1;
    return 0;
}

static int spot__call(const char *w)
{
    int n = 0, dig = 0, let = 0;
    for (; w[n]; n++) {
        char c = w[n];
        if (c >= '0' && c <= '9') dig++;
        else if (c >= 'A' && c <= 'Z') let++;
        else if (c != '/') return 0;
    }
    if (n < 3 || n > 10 || !dig || !let || w[0] == '/' || w[n - 1] == '/') return 0;
    if (spot__eq(w, "5NN") || spot__eq(w, "TU5NN") || spot__qual(w)) return 0;
    int lead = 0; while (w[lead] >= '0' && w[lead] <= '9') lead++;
    if (lead >= 2) return 0;                        /* 599, 73, 001, 5NN5 ...                                 */
    for (int i = 1; i < n - 1; i++)                 /* a digit with something before it and a letter after it */
        if (w[i] >= '0' && w[i] <= '9' && w[i + 1] >= 'A' && w[i + 1] <= 'Z') return 1;
    return 0;
}

static const char *spot__word(struct spot *s)       /* a word just ended                                      */
{
    for (int i = 0; i < 5; i++) for (int k = 0; k <= SPOT_W; k++) s->w[i][k] = s->w[i + 1][k];
    for (int k = 0; k <= SPOT_W; k++) s->w[5][k] = s->cur[k];
    const char *c = s->w[5];
    if (!spot__call(c)) return 0;
    /* walk back over qualifiers to a CQ (or TEST directly before the call) */
    if (spot__eq(s->w[4], "TEST")) goto hit;
    for (int i = 4; i >= 0; i--) {
        if (spot__eq(s->w[i], "CQ")) goto hit;
        if (!spot__qual(s->w[i])) return 0;
    }
    return 0;
hit:
    for (int k = 0; k <= SPOT_W; k++) s->call[k] = c[k];
    return s->call;
}

static const char *spot_put(struct spot *s, char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch == ' ') {
        if (!s->n) return 0;
        s->cur[s->n] = 0;
        const char *r = s->over ? 0 : spot__word(s);
        if (s->over) { for (int i = 0; i < 5; i++) for (int k = 0; k <= SPOT_W; k++) s->w[i][k] = s->w[i + 1][k]; s->w[5][0] = 0; }
        s->n = 0; s->over = 0;
        return r;
    }
    if (s->n < SPOT_W) s->cur[s->n++] = ch; else s->over = 1;
    return 0;
}
#endif
