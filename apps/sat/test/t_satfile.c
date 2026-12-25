/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * t_satfile.c - SAT.APP's file readers (satfile.h) and the shared settings reader (apps/common/kvcfg.h): TLE.TXT in
 * three-line, two-line and Space-Track "0 NAME" forms, CR LF / LF, fed in pieces of every size; checksum failures
 * counted; SATS.TXT lines; locators; SAT.CFG; random bytes into every reader (no crash, no overrun). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../satfile.h"

static int fails;
#define FAIL(...) do { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } while (0)

static const char *ISS1 = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
static const char *ISS2 = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";

struct got { int n; uint32_t norad[16]; char name[16][25]; };
static void cb(void *ctx, const char *name, const struct sgp4_tle *t)
{
    struct got *g = ctx; if (g->n >= 16) return;
    g->norad[g->n] = t->norad; strcpy(g->name[g->n], name); g->n++;
}
static void feed_chunks(const char *txt, int chunk, struct got *g, struct sf_tle_rd *r)
{
    sf_tle_init(r); memset(g, 0, sizeof *g);
    int n = (int)strlen(txt);
    for (int i = 0; i < n; i += chunk) sf_tle_feed(r, txt + i, n - i < chunk ? n - i : chunk, cb, g);
    sf_tle_end(r, cb, g);
}

int main(void)
{
    /* ---- TLE.TXT */
    char txt[4096], bad2[80]; strcpy(bad2, ISS2); bad2[68] = bad2[68] == '9' ? '0' : (char)(bad2[68] + 1);
    snprintf(txt, sizeof txt,
             "ISS (ZARYA)             \r\n%s\r\n%s\r\n"          /* three-line, CR LF, padded name               */
             "%s\n%s\n"                                        /* two-line                                       */
             "0 SPACE TRACK FORM\n%s\n%s\n"                     /* "0 NAME"                                        */
             "BROKEN\n%s\n%s\n"                                /* checksum wrong: counted, not used              */
             "random text line\n2 lonely line two\n"
             "LAST NO NEWLINE\n%s\n%s",
             ISS1, ISS2, ISS1, ISS2, ISS1, ISS2, ISS1, bad2, ISS1, ISS2);
    for (int chunk = 1; chunk <= 200; chunk += (chunk < 8 ? 1 : 37)) {
        struct got g; struct sf_tle_rd r; feed_chunks(txt, chunk, &g, &r);
        if (g.n != 4 || r.bad != 1) { FAIL("chunk %d: %d sets, %u bad", chunk, g.n, r.bad); continue; }
        if (strcmp(g.name[0], "ISS (ZARYA)") || g.name[1][0] || strcmp(g.name[2], "SPACE TRACK FORM") || strcmp(g.name[3], "LAST NO NEWLINE"))
            FAIL("chunk %d: names '%s' '%s' '%s' '%s'", chunk, g.name[0], g.name[1], g.name[2], g.name[3]);
        for (int i = 0; i < 4; i++) if (g.norad[i] != 25544) FAIL("chunk %d: norad %u", chunk, g.norad[i]);
    }
    /* a line longer than 71 characters is cut, not overrun */
    { char big[800]; memset(big, 'x', 500); big[500] = '\n'; big[501] = 0; strcat(big, ISS1); strcat(big, "\n"); strcat(big, ISS2); strcat(big, "\n");
      struct got g; struct sf_tle_rd r; feed_chunks(big, 64, &g, &r); if (g.n != 1 || strlen(g.name[0]) != 24) FAIL("long name line: %d '%s'", g.n, g.name[0]); }
    /* every Vallado verification line pair has a good checksum? (counts only: they are test cases, some are not) */
    { FILE *f = fopen("data/SGP4-VER.TLE", "rb"); static char b[16384]; size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0; if (f) fclose(f); b[n] = 0;
      struct got g; struct sf_tle_rd r; feed_chunks(b, 512, &g, &r); printf("SGP4-VER.TLE: %u sets with good checksums, %u refused\n", r.sets, r.bad);
      if (r.sets + r.bad < 30) FAIL("SGP4-VER.TLE read %u + %u pairs", r.sets, r.bad); }

    /* ---- SATS.TXT */
    struct { const char *l; int r; uint32_t nr, hz; int mode; const char *name; } SL[] = {
        { "25544  145.8   FM   ISS voice", 1, 25544, 145800000, SF_M_FM, "ISS voice" },
        { "  43017 145.960 fm AO-91", 1, 43017, 145960000, SF_M_FM, "AO-91" },
        { "7530\t29.4025\tUSB\tAO-7 mode A", 1, 7530, 29402500, SF_M_USB, "AO-7 mode A" },
        { "27607 436.795 LSB SO-50 has a long name here", 1, 27607, 436795000, SF_M_LSB, "SO-50 has a lon" },
        { "40967 435.1234567 cw FOX", 1, 40967, 435123456, SF_M_CW, "FOX" },
        { "25338 137.62 - NOAA 15 (passes only)", 1, 25338, 0, SF_M_NONE, "NOAA 15 (passes" },
        { "# a comment", 0, 0, 0, 0, 0 }, { "   ", 0, 0, 0, 0, 0 }, { "", 0, 0, 0, 0, 0 },
        { "25544 145.8 DV ISS", -1, 0, 0, 0, 0 }, { "25544 0 FM x", -1, 0, 0, 0, 0 }, { "25544 4000 FM x", -1, 0, 0, 0, 0 },
        { "ISS 145.8 FM", -1, 0, 0, 0, 0 }, { "1234567 145.8 FM", -1, 0, 0, 0, 0 }, { "25544 14x5.8 FM", -1, 0, 0, 0, 0 },
        { "25544", -1, 0, 0, 0, 0 }, { "25544 145.8", -1, 0, 0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof SL / sizeof SL[0]; i++) {
        struct sf_sat s; memset(&s, 0, sizeof s);
        int r = sf_sats_line(SL[i].l, (int)strlen(SL[i].l), &s);
        if (r != SL[i].r) { FAIL("SATS '%s': %d want %d", SL[i].l, r, SL[i].r); continue; }
        if (r == 1 && (s.norad != SL[i].nr || s.down_hz != SL[i].hz || s.mode != SL[i].mode || strcmp(s.name, SL[i].name)))
            FAIL("SATS '%s': %u %u %d '%s'", SL[i].l, s.norad, s.down_hz, s.mode, s.name);
    }

    /* ---- locators */
    double la, lo;
    if (sf_locator("EM64", &la, &lo) || fabs(la - 34.5) > 1e-9 || fabs(lo + 87.0) > 1e-9) FAIL("EM64 %f %f", la, lo);
    if (sf_locator("JN58td", &la, &lo) || fabs(la - (48 + 3.5 / 24)) > 1e-9 || fabs(lo - (10 + 19.0 / 12 + 1.0 / 24)) > 1e-9) FAIL("JN58td %f %f", la, lo);
    if (sf_locator("jn58TD25", &la, &lo) || fabs(la - (48 + 3.0 / 24 + 5.5 / 240)) > 1e-9) FAIL("JN58TD25 %f", la);
    if (!sf_locator("ZZ99", &la, &lo) || !sf_locator("EM6", &la, &lo) || !sf_locator("EM64zz", &la, &lo) || !sf_locator("", &la, &lo)) FAIL("bad locators taken");

    /* ---- SAT.CFG */
    int32_t v[SAT_NCK];
    kv_load("# SAT.CFG made by the wizard\r\nminel=10\r\nhours=48\rutcoff=-300\n  alt=250\npre=99\nhours=36\nminel=x\nzzz=1\n", SAT_CK, SAT_NCK, v);
    if (v[0] != 10 || v[1] != 36 || v[2] != -300 || v[3] != 250 || v[4] != 10) FAIL("SAT.CFG %d %d %d %d %d", v[0], v[1], v[2], v[3], v[4]);
    char out[256]; int n = kv_text(out, sizeof out, "SAT.CFG test", SAT_CK, SAT_NCK, v);
    if (n < 0 || strcmp(out, "# SAT.CFG test\r\nminel=10\r\nhours=36\r\nutcoff=-300\r\nalt=250\r\npre=10\r\n")) FAIL("kv_text: %s", out);
    int32_t w[SAT_NCK]; kv_load(out, SAT_CK, SAT_NCK, w); if (memcmp(v, w, sizeof v)) FAIL("kv round trip");
    if (kv_text(out, 20, 0, SAT_CK, SAT_NCK, v) != -1) FAIL("kv_text overflow not refused");
    if (kv_get(SAT_CK, SAT_NCK, v, "alt") != 250) FAIL("kv_get");

    /* ---- random bytes into every reader */
    srand(705);
    for (int it = 0; it < 3000; it++) {
        static char junk[2048]; int m = rand() % 2047;
        for (int i = 0; i < m; i++) junk[i] = (char)(rand() % 3 ? rand() % 256 : "12 \n\r0.-#"[rand() % 9]);
        junk[m] = 0;
        struct got g; struct sf_tle_rd r; sf_tle_init(&r); memset(&g, 0, sizeof g);
        sf_tle_feed(&r, junk, m, cb, &g); sf_tle_end(&r, cb, &g);
        struct sf_sat s; sf_sats_line(junk, m < 200 ? m : 200, &s);
        kv_load(junk, SAT_CK, SAT_NCK, v);
        for (int i = 0; i < SAT_NCK; i++) if (v[i] < SAT_CK[i].min || v[i] > SAT_CK[i].max) FAIL("kv value out of range after junk");
        sf_locator(junk, &la, &lo);
    }
    printf(fails ? "t_satfile: %d FAILED\n" : "t_satfile: ALL PASS\n", fails);
    return fails != 0;
}
