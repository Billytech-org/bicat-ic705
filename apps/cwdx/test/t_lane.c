/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none of its own (test harness): a host model of what CWDX.APP shows (cwdx.c): the core
 * (cwdx_core.h) on every signal, the CW-lab engine (apps/cwlab) on the automatically selected signal (the one
 * printing most, checked once a second, as cwdx.c), and which copy the selected line shows (cdx_eng_shown).
 *   t_lane [-e NN|MF|FIT|OFF] file.wav   -> JSON {"lanes": [{hz, snr, text}], "eng": [{hz, text}],
 *                                            "sel_hz", "shown": "eng"|"core"}   (the engine runs on 8 kHz s16 mono)
 * Build: gcc -O2 -fno-math-errno -I.. -I../../cwlab -o t_lane t_lane.c ../../cwlab/cwl_front.c
 *        ../../cwlab/eng_nn.c ../../cwlab/eng_mf.c ../../cwlab/eng_fit.c -lm      (NN: the built-in weights) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../cwdx_core.h"
#include "../../cwlab/cwlab.h"

static struct cdx X;
#define NL 64
static struct lane { int ch, gen; float hz; int snr; char txt[8192]; int n; } L[NL]; static int nl;
static struct es { int ch; float hz; char txt[8192]; int n; } E[NL]; static int ne;
static uint32_t rate[CDX_MAXCH]; static uint16_t sgen[CDX_MAXCH];

static void put(void *u, int ch, char c)
{
    (void)u; struct cdx_ch *k = &X.ch[ch]; int i;
    if (sgen[ch] != k->gen) { sgen[ch] = k->gen; rate[ch] = 0; }
    if (c != ' ') rate[ch] += 16;
    for (i = nl - 1; i >= 0; i--) if (L[i].ch == ch && L[i].gen == k->gen) break;
    if (i < 0) { if (c == ' ' || nl >= NL) return; i = nl++; memset(&L[i], 0, sizeof L[i]); L[i].ch = ch; L[i].gen = k->gen; L[i].hz = k->hz; }
    if (L[i].n < 8000) L[i].txt[L[i].n++] = c;
    L[i].snr = cdx_snr_db(k);
}
static int16_t *readwav(const char *fn, int *n)
{
    FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) exit(1); fclose(f);
    long p = 12; int16_t *d = 0; *n = 0;
    while (p + 8 <= sz) {
        long len = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (long)b[p + 7] << 24;
        if (!memcmp(b + p, "data", 4)) { if (len > sz - p - 8) len = sz - p - 8; *n = (int)(len / 2); d = malloc(len + 2); memcpy(d, b + p + 8, len); break; }
        p += 8 + len + (len & 1);
    }
    free(b); return d;
}
static void js(const char *s)
{
    putchar('"');
    for (; *s; s++) { if (*s == '"' || *s == '\\') putchar('\\'); if ((unsigned char)*s >= 32 && (unsigned char)*s < 127) putchar(*s); }
    putchar('"');
}
int main(int argc, char **argv)
{
    const cwl_engine_t *eng = &cwl_eng_nn; int a = 1;
    if (argc > 3 && !strcmp(argv[1], "-e")) {
        a = 3;
        if (!strcmp(argv[2], "MF")) eng = &cwl_eng_mf; else if (!strcmp(argv[2], "FIT")) eng = &cwl_eng_fit; else if (!strcmp(argv[2], "OFF")) eng = 0;
    }
    if (a >= argc) { fprintf(stderr, "usage: t_lane [-e NN|MF|FIT|OFF] file.wav\n"); return 2; }
    int n; int16_t *s = readwav(argv[a], &n);
    struct cdx_cfg cfg = { 300, 2700, 6, 12, 24 };
    cdx_init(&X, &cfg, put, 0);
    for (int k = 0; k < CDX_MAXCH; k++) sgen[k] = 0xffff;
    void *st = eng ? aligned_alloc(16, (eng->state_bytes + 15) & ~15u) : 0;
    int sel = -1, on = 0, shown = 0; char eout[256];
    for (int i = 0; i < n; i += 256) {
        int m = n - i < 256 ? n - i : 256;
        cdx_feed(&X, s + i, m);
        if (on) {                                              /* cwdx.c: one space between words, none first   */
            int k = eng->run(st, s + i, m, eout, sizeof eout); struct es *e = &E[ne - 1];
            for (int j = 0; j < k; j++) if (!(eout[j] == ' ' && (!e->n || e->txt[e->n - 1] == ' ')) && e->n < 8000) e->txt[e->n++] = eout[j];
        }
        if ((i / 256 + 1) % 31 == 0) {                         /* about once a second, as cwdx.c              */
            int best = -1; uint32_t br = 0;
            for (int k = 0; k < CDX_MAXCH; k++) {
                rate[k] -= rate[k] >> 5;
                if (X.ch[k].used && sgen[k] == X.ch[k].gen && rate[k] > br) { br = rate[k]; best = k; }
            }
            if (best != sel) {
                sel = best; on = 0; shown = 0;
                if (eng && best >= 0 && ne < NL) {
                    cwl_cfg_t c; cwl_cfg_default(&c);
                    c.tone_hz = X.ch[best].hz; c.tone_min = X.ch[best].hz - 100; c.tone_max = X.ch[best].hz + 100;
                    c.wpm = cdx_wpm(&X.ch[best]);
                    eng->init(st, &c); on = 1;
                    memset(&E[ne], 0, sizeof E[ne]); E[ne].ch = best; E[ne].hz = X.ch[best].hz; ne++;
                }
            }
            if (on) shown = cdx_eng_shown(&X.ch[sel], shown);
        }
    }
    printf("{\"lanes\": [");
    for (int i = 0; i < nl; i++) { L[i].txt[L[i].n] = 0; printf("%s{\"hz\": %.1f, \"snr\": %d, \"text\": ", i ? ", " : "", L[i].hz, L[i].snr); js(L[i].txt); putchar('}'); }
    printf("], \"eng\": [");
    for (int i = 0; i < ne; i++) { E[i].txt[E[i].n] = 0; printf("%s{\"hz\": %.1f, \"text\": ", i ? ", " : "", E[i].hz); js(E[i].txt); putchar('}'); }
    printf("], \"sel_hz\": %.1f, \"shown\": \"%s\"}\n", sel >= 0 ? X.ch[sel].hz : 0.0, on && shown && E[ne - 1].n >= 6 ? "eng" : "core");
    return 0;
}
