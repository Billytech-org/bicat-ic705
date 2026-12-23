/* cwbench -- run CW lab engines on WAV files (host build of the same engine code as the IC-705 apps).
 *
 *   cwbench ENGINE[,ENGINE...]|all FILE.wav [FILE.wav ...] [--tone HZ] [--wpm W] [--wide] [--lm X] [--json]
 *
 * ENGINE: MF FIT SKIM BAYES NN. Input: 8 kHz mono or stereo 16-bit WAV (first channel). Output per file and engine:
 * the decoded text, or with --json one line {"file","engine","text","us_per_s","state_bytes"}.
 * --tone 0 = the engine searches (default: the tone in FILE.json next to the WAV if present, else search).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../cwlab.h"

static const cwl_engine_t *const ENGINES[] = {
#ifdef ENG_MF
    &cwl_eng_mf,
#endif
#ifdef ENG_FIT
    &cwl_eng_fit,
#endif
#ifdef ENG_SKIM
    &cwl_eng_skim,
#endif
#ifdef ENG_BAYES
    &cwl_eng_bayes,
#endif
#ifdef ENG_NN
    &cwl_eng_nn,
#endif
#ifdef ENG_CWDX
    &cwl_eng_cwdx,
#endif
};
#define NENG ((int)(sizeof ENGINES / sizeof ENGINES[0]))

static int16_t *read_wav(const char *path, int *n, int *fs)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *raw = malloc(len);
    if (fread(raw, 1, len, f) != (size_t)len) { fclose(f); free(raw); return NULL; }
    fclose(f);
    int ch = raw[22] | raw[23] << 8;
    *fs = raw[24] | raw[25] << 8 | raw[26] << 16 | raw[27] << 24;
    long off = 12;
    while (off + 8 < len && memcmp(raw + off, "data", 4))
        off += 8 + (raw[off + 4] | raw[off + 5] << 8 | raw[off + 6] << 16 | (long)raw[off + 7] << 24);
    long ns = (len - off - 8) / 2 / ch;
    int16_t *x = malloc(sizeof(int16_t) * (ns + 1));
    const int16_t *s = (const int16_t *)(raw + off + 8);
    for (long i = 0; i < ns; i++) x[i] = s[i * ch];
    free(raw);
    *n = (int)ns;
    return x;
}

static float sidecar_tone(const char *wav)
{
    char p[1024]; snprintf(p, sizeof p, "%s", wav);
    char *dot = strrchr(p, '.'); if (!dot) return 0;
    strcpy(dot, ".json");
    FILE *f = fopen(p, "r"); if (!f) return 0;
    static char buf[1 << 16]; size_t k = fread(buf, 1, sizeof buf - 1, f); buf[k] = 0; fclose(f);
    char *t = strstr(buf, "\"tone\":");
    return t ? (float)atof(t + 7) : 0;
}

static void json_str(const char *s)
{
    putchar('"');
    for (; *s; s++) { if (*s == '"' || *s == '\\') putchar('\\'); if ((unsigned char)*s >= 32) putchar(*s); }
    putchar('"');
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: cwbench ENGINE[,..]|all FILE.wav... [--tone HZ] [--wpm W] [--wide] [--lm X] [--json]\n engines:");
        for (int i = 0; i < NENG; i++) fprintf(stderr, " %s", ENGINES[i]->id);
        fprintf(stderr, "\n"); return 2;
    }
    float tone = -1, wpm = 20, lm = 1; int wide = 0, json = 0;
    const char *files[4096]; int nf = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--tone") && i + 1 < argc) tone = atof(argv[++i]);
        else if (!strcmp(argv[i], "--wpm") && i + 1 < argc) wpm = atof(argv[++i]);
        else if (!strcmp(argv[i], "--lm") && i + 1 < argc) lm = atof(argv[++i]);
        else if (!strcmp(argv[i], "--wide")) wide = 1;
        else if (!strcmp(argv[i], "--json")) json = 1;
        else if (nf < 4096) files[nf++] = argv[i];
    }
    for (int fi = 0; fi < nf; fi++) {
        int n, fs;
        int16_t *x = read_wav(files[fi], &n, &fs);
        if (!x) { fprintf(stderr, "cannot read %s\n", files[fi]); continue; }
        if (fs != CWL_FS) { fprintf(stderr, "%s: %d Hz, need %d\n", files[fi], fs, CWL_FS); free(x); continue; }
        float t = tone >= 0 ? tone : sidecar_tone(files[fi]);
        for (int e = 0; e < NENG; e++) {
            const cwl_engine_t *E = ENGINES[e];
            if (strcmp(argv[1], "all") && !strstr(argv[1], E->id)) continue;
            if (strcmp(argv[1], "all")) {                /* exact token match in the comma list */
                char list[256]; snprintf(list, sizeof list, ",%s,", argv[1]);
                char tok[32]; snprintf(tok, sizeof tok, ",%s,", E->id);
                if (!strstr(list, tok)) continue;
            }
            cwl_cfg_t c; cwl_cfg_default(&c);
            c.tone_hz = t; c.wpm = wpm; c.matched = !wide; c.lm = lm;
            void *st = aligned_alloc(16, (E->state_bytes + 15) & ~15u);
            struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
            E->init(st, &c);
            size_t cap = 1 << 16, len = 0; char *txt = malloc(cap);
            int dbg = getenv("CWB_DEBUG") != NULL;
            for (int i = 0; i < n; i += 256) {
                int k = n - i < 256 ? n - i : 256;
                len += E->run(st, x + i, k, txt + len, (int)(cap - len - 1));
                if (dbg && (i / 256) % 31 == 0) {
                    cwl_stat_t s; E->stat(st, &s);
                    fprintf(stderr, "%5.1fs %s tone %6.1f wpm %5.1f snr %5.1f lock %d mark %d | %.*s\n", (double)i / CWL_FS, E->id,
                            s.tone_hz, s.wpm, s.snr_db, s.locked, s.mark, (int)len, txt);
                }
            }
            len += E->flush(st, txt + len, (int)(cap - len - 1));
            clock_gettime(CLOCK_MONOTONIC, &b);
            txt[len] = 0;
            double us = ((b.tv_sec - a.tv_sec) * 1e6 + (b.tv_nsec - a.tv_nsec) / 1e3) / ((double)n / CWL_FS);
            if (json) {
                printf("{\"file\":"); json_str(files[fi]); printf(",\"engine\":\"%s\",\"text\":", E->id); json_str(txt);
                printf(",\"us_per_s\":%.1f,\"state_bytes\":%u}\n", us, E->state_bytes);
            } else printf("%-6s %s\n", E->id, txt);
            free(txt); free(st);
        }
        free(x);
    }
    return 0;
}
