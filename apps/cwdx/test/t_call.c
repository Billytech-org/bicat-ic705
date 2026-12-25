/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none of its own (test harness): CWDX's core (cwdx_core.h) on every signal, as cwdx.c, with the
 * call assistant (apps/common/cwcall.h, optional call list through apps/common/scp.h) and the CQ spot finder (spot.h)
 * on each signal's characters.
 *   t_call [-l MASTER.SCP] file.wav  -> JSON {"lanes": [{hz, text, words: [call-shaped words printed],
 *                                     calls: [{call, trust}] (every judged call), best, trust}], "spots": [...],
 *                                     "lookups", "reads"}
 * Build: gcc -O2 -fno-math-errno -I.. -o t_call t_call.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "../cwdx_core.h"
#include "../spot.h"
#include "../../common/cwcall.h"
#include "../../common/pileup.h"
#define SCP_OPEN(name)      open(name, O_RDONLY)
#define SCP_READ(fd, p, n)  ((int)read(fd, p, n))
#define SCP_SEEK(fd, off)   (lseek(fd, off, SEEK_SET) == (off_t)(off) ? 0 : -1)
#define SCP_CLOSE(fd)       close(fd)
#include "../../common/scp.h"

static struct cdx X;
#define NL 64
static struct lane { int ch, gen; float hz; char txt[8192]; int n; struct cc_lane cc; struct spot sp;
                     char calls[32][CC_W]; int ctr[32], nc; char words[32][16]; int nw; char wcur[16]; int nwc; } L[NL];
static int nl; static uint32_t now_ms;
static char spots[64][16]; static int nsp; static char spots2[64][16]; static int nsp2;
static struct pu PU; static struct { float hz; uint32_t t; } REP[64]; static int nrep;
static void add2(const char *c) { int dup = 0; for (int j = 0; j < nsp2; j++) dup |= !strcmp(spots2[j], c); if (!dup && nsp2 < 64) strcpy(spots2[nsp2++], c); }
static struct scp SC; static struct scp_ix IX[256]; static char SB[8192]; static int use_list;
static int has(void *u, const char *c) { (void)u; return scp_has(&SC, c); }

static void word_end(struct lane *l)
{
    if (!l->nwc) return;
    l->wcur[l->nwc] = 0; l->nwc = 0;
    if (!cc_shape(l->wcur) || l->nw >= 32) return;
    for (int i = 0; i < l->nw; i++) if (!strcmp(l->words[i], l->wcur)) return;
    strcpy(l->words[l->nw++], l->wcur);
}
static void put(void *u, int ch, char c)
{
    (void)u; struct cdx_ch *k = &X.ch[ch]; int i;
    for (i = nl - 1; i >= 0; i--) if (L[i].ch == ch && L[i].gen == k->gen) break;
    if (i < 0) {
        if (c == ' ' || nl >= NL) return;
        i = nl++; memset(&L[i], 0, sizeof L[i]); L[i].ch = ch; L[i].gen = k->gen; L[i].hz = k->hz;
        cc_init(&L[i].cc, use_list ? has : 0, 0); spot_init(&L[i].sp);
    }
    struct lane *l = &L[i];
    if (l->n < 8000) l->txt[l->n++] = c;
    if (c == ' ') {                                   /* the pile-up tracker as cwdx.c: UP / QRZ = the DX, a report  */
        if (l->nwc) { l->wcur[l->nwc] = 0;
            if (!strcmp(l->wcur, "UP") || !strcmp(l->wcur, "QRZ")) pu_dx(&PU, k->hz, now_ms);
            else if (pu_is_report(l->wcur) && pu_report(&PU, k->hz, now_ms) && nrep < 64) { REP[nrep].hz = k->hz; REP[nrep++].t = now_ms; } }
        word_end(l);
    } else if (l->nwc < 15) l->wcur[l->nwc++] = c;
    int ne = cc_put(&l->cc, c, now_ms);
    const char *s = spot_put(&l->sp, c); char o[CC_W];
    if (s && nsp < 64) { int dup = 0; for (int j = 0; j < nsp; j++) dup |= !strcmp(spots[j], s); if (!dup) strcpy(spots[nsp++], s); }
    if (s && cc_spot(&l->cc, s, now_ms, o)) add2(o);
    else if (ne && cc_spot_ready(&l->cc, now_ms, o)) add2(o);
    for (int e = 0; e < ne; e++) {
        int j = 0; for (; j < l->nc; j++) if (!strcmp(l->calls[j], l->cc.ev[e])) break;
        if (j == l->nc && l->nc < 32) { strcpy(l->calls[l->nc], l->cc.ev[e]); l->ctr[l->nc++] = 0; }
        if (j < 32 && l->cc.evtr[e] > l->ctr[j]) l->ctr[j] = l->cc.evtr[e];
    }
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
    int a = 1;
    if (argc > 3 && !strcmp(argv[1], "-l")) {
        int r = scp_open(&SC, argv[2], IX, 256, SB, sizeof SB);
        if (r) { fprintf(stderr, "call list %s: %d\n", argv[2], r); return 2; }
        use_list = 1; a = 3;
    }
    if (a >= argc) { fprintf(stderr, "usage: t_call [-l MASTER.SCP] file.wav\n"); return 2; }
    int n; int16_t *s = readwav(argv[a], &n);
    struct cdx_cfg cfg = { 300, 2700, 6, 12, 24 };
    cdx_init(&X, &cfg, put, 0); pu_init(&PU);
    for (int i = 0; i < n; i += 256) { int m = n - i < 256 ? n - i : 256; now_ms = (uint32_t)(i / 8); cdx_feed(&X, s + i, m); }
    static const int16_t z[256];                        /* 3 s of silence: the last letters out                  */
    for (int i = 0; i < 24000; i += 256) { now_ms = (uint32_t)((n + i) / 8); cdx_feed(&X, z, 256); }
    for (int i = 0; i < nl; i++) put(0, L[i].ch, ' ');
    uint32_t look = 0; for (int i = 0; i < nl; i++) look += L[i].cc.lookups;
    printf("{\"lanes\": [");
    for (int i = 0; i < nl; i++) {
        struct lane *l = &L[i]; l->txt[l->n] = 0;
        printf("%s{\"hz\": %.1f, \"text\": ", i ? ", " : "", l->hz); js(l->txt);
        printf(", \"words\": ["); for (int j = 0; j < l->nw; j++) { printf(j ? ", " : ""); js(l->words[j]); }
        printf("], \"calls\": ["); for (int j = 0; j < l->nc; j++) { printf("%s{\"call\": ", j ? ", " : ""); js(l->calls[j]); printf(", \"trust\": %d}", l->ctr[j]); }
        printf("], \"best\": "); js(l->cc.best); printf(", \"trust\": %d, \"textrust\": %d}", l->cc.trust, cc_trust_text(l->txt));
    }
    printf("], \"spots\": ["); for (int j = 0; j < nsp; j++) { printf(j ? ", " : ""); js(spots[j]); }
    printf("], \"spots2\": ["); for (int j = 0; j < nsp2; j++) { printf(j ? ", " : ""); js(spots2[j]); }
    struct pu_res pr; pu_predict(&PU, &pr);
    printf("], \"pile\": {\"n\": %d, \"pattern\": %d, \"prev\": %.1f, \"last\": %.1f, \"next\": %.1f, \"dx\": %.1f}", pr.n, pr.pattern, pr.prev, pr.last, pr.next, PU.dx);
    printf(", \"lookups\": %u, \"reads\": %u}\n", look, SC.reads);
    return 0;
}
