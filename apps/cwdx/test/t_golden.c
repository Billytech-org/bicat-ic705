/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none of its own (test harness): runs cwdx_core.h on WAV files the way CWDX.APP feeds it
 * (8 kHz mono s16, blocks of 256) and writes the golden checker's JSON (tests/golden/check.py cwdx):
 *   {"files": [{"file": "inputs/x.wav", "lanes": [{"hz", "text", "wpm", "snr_db"}]}]}
 * A lane is one allocation of a channel (a channel re-used for another tone starts a new lane); hz at its first
 * character.  Usage: t_golden [-w lo hi] [-d det] [-s sql] [-v] out.json file.wav ...  (file names as given, the
 * part from "inputs/" on is written). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../cwdx_core.h"

#define NL 256
struct lane { int ch, gen; float hz; float wpm; int snr; char txt[4096]; int n; };
static struct lane L[NL]; static int nl;
static struct cdx X;
static int verbose;

static void put(void *u, int ch, char c)
{
    (void)u;
    struct cdx_ch *k = &X.ch[ch];
    int i;
    for (i = nl - 1; i >= 0; i--) if (L[i].ch == ch && L[i].gen == k->gen) break;
    if (i < 0) {
        if (c == ' ' || nl >= NL) return;
        i = nl++; memset(&L[i], 0, sizeof L[i]); L[i].ch = ch; L[i].gen = k->gen; L[i].hz = k->hz;
    }
    if (L[i].n < (int)sizeof L[i].txt - 1) L[i].txt[L[i].n++] = c;
    L[i].wpm = cdx_wpm(k); L[i].snr = cdx_snr_db(k);
}

static int16_t *readwav(const char *fn, int *n)
{
    FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) exit(1); fclose(f);
    long p = 12; int16_t *d = 0; *n = 0; int ch = 1;
    while (p + 8 <= sz) {
        long len = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (long)b[p + 7] << 24;
        if (!memcmp(b + p, "fmt ", 4)) { ch = b[p + 10]; int rate = b[p + 12] | b[p + 13] << 8 | b[p + 14] << 16; if (rate != 8000) { fprintf(stderr, "%s: %d Hz\n", fn, rate); exit(1); } }
        if (!memcmp(b + p, "data", 4)) {
            if (len > sz - p - 8) len = sz - p - 8;
            *n = (int)(len / 2 / ch); d = malloc(sizeof *d * (*n + 1));
            for (int i = 0; i < *n; i++) d[i] = (int16_t)(b[p + 8 + 2 * ch * i] | b[p + 9 + 2 * ch * i] << 8);
            break;
        }
        p += 8 + len + (len & 1);
    }
    free(b); return d;
}

static void jstr(FILE *o, const char *s)
{
    fputc('"', o);
    for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', o); fputc(*s, o); }
    fputc('"', o);
}

int main(int argc, char **argv)
{
    struct cdx_cfg cfg = { 300, 2700, 6, 12, 24 };
    int a = 1;
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "-w")) { cfg.lo_hz = atof(argv[++a]); cfg.hi_hz = atof(argv[++a]); }
        else if (!strcmp(argv[a], "-d")) cfg.det_db = atof(argv[++a]);
        else if (!strcmp(argv[a], "-s")) cfg.sql_db = atof(argv[++a]);
        else if (!strcmp(argv[a], "-v")) verbose = 1;
    }
    if (argc - a < 2) { fprintf(stderr, "usage: t_golden [opts] out.json in.wav ...\n"); return 2; }
    FILE *o = fopen(argv[a++], "w");
    fprintf(o, "{\"files\": [\n");
    for (int f = a; f < argc; f++) {
        int n; int16_t *s = readwav(argv[f], &n);
        nl = 0;
        cdx_init(&X, &cfg, put, 0);
        for (int i = 0; i < n; i += 256) cdx_feed(&X, s + i, n - i < 256 ? n - i : 256);
        free(s);
        const char *nm = strstr(argv[f], "inputs/"); if (!nm) nm = argv[f];
        fprintf(o, " {\"file\": "); jstr(o, nm); fprintf(o, ", \"lanes\": [");
        for (int i = 0; i < nl; i++) {
            L[i].txt[L[i].n] = 0;
            fprintf(o, "%s\n  {\"hz\": %.1f, \"wpm\": %.0f, \"snr_db\": %d, \"text\": ", i ? "," : "", L[i].hz, L[i].wpm, L[i].snr);
            jstr(o, L[i].txt); fprintf(o, "}");
            if (verbose) printf("%-24s %7.1f Hz %3.0f WPM %3d dB  %s\n", nm, L[i].hz, L[i].wpm, L[i].snr, L[i].txt);
        }
        fprintf(o, "]}%s\n", f + 1 < argc ? "," : "");
    }
    fprintf(o, "]}\n"); fclose(o);
    return 0;
}
