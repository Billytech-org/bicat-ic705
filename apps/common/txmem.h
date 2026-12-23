/* TX memories from the SD card (shared by the B-ICAT TX apps: HELL, SSTV, later B-Bit, RTTY, CW).
 * File \IC-705\Apps\TXMEM.TXT, edited on a PC:
 *   # comment
 *   [General]                     a group (up to TXM_GROUPS)
 *   CQ CQ DE {CALL} {CALL} K      one message per line (up to TXM_LEN characters)
 * {CALL} = BICAT.CFG mycall= (@MYCALL), {LOC} = locator= (@MYLOC), {DX} = the app's DX field.
 * Header-only, no libc. SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef TXMEM_H
#define TXMEM_H
#include "bicat.h"                 /* the app interface: app_api.h (BICAT_OWN_API) or icap.h */
#define TXM_GROUPS 8
#define TXM_PER    12
#define TXM_LEN    64
struct txmem { int ng; char gname[TXM_GROUPS][16]; int n[TXM_GROUPS]; char m[TXM_GROUPS][TXM_PER][TXM_LEN]; };

static int txm_load(struct txmem *t, char *buf, int bufsz)
{
    t->ng = 0;
    int fd = icap_open("TXMEM.TXT", ICAP_O_READ);
    if (fd < 0) return -1;
    int len = icap_read(fd, buf, (uint32_t)bufsz - 1); icap_close(fd);
    if (len <= 0) return -1;
    buf[len] = 0;
    for (int i = 0; i < len; ) {
        int e = i; while (e < len && buf[e] != '\n') e++;
        int j = e; while (j > i && (buf[j - 1] == '\r' || buf[j - 1] == ' ')) j--;
        if (j > i && buf[i] != '#') {
            if (buf[i] == '[') {
                if (t->ng < TXM_GROUPS) { int k = 0; for (int p = i + 1; p < j && buf[p] != ']' && k < 15; p++) t->gname[t->ng][k++] = buf[p];
                    t->gname[t->ng][k] = 0; t->n[t->ng] = 0; t->ng++; }
            } else {
                if (!t->ng) { const char *d = "General"; int k = 0; while (d[k]) { t->gname[0][k] = d[k]; k++; } t->gname[0][k] = 0; t->n[0] = 0; t->ng = 1; }
                int g = t->ng - 1;
                if (t->n[g] < TXM_PER) { int k = 0; for (int p = i; p < j && k < TXM_LEN - 1; p++) t->m[g][t->n[g]][k++] = buf[p]; t->m[g][t->n[g]][k] = 0; t->n[g]++; }
            }
        }
        i = e + 1;
    }
    return t->ng;
}

/* read the first line of an ICAP/B-ICAT virtual file ("@MYCALL") */
static void txm_vf(const char *name, char *out, int max)
{
    out[0] = 0;
    int fd = icap_open(name, ICAP_O_READ);
    if (fd < 0) return;
    int n = icap_read(fd, out, (uint32_t)max - 1); icap_close(fd);
    if (n < 0) n = 0;
    out[n] = 0;
    for (int i = 0; i < n; i++) if (out[i] == '\r' || out[i] == '\n') { out[i] = 0; break; }
}

/* expand {CALL} {LOC} {DX} into out */
static int txm_expand(const char *in, const char *call, const char *loc, const char *dx, char *out, int max)
{
    int o = 0;
    for (int i = 0; in[i] && o < max - 1; ) {
        const char *v = 0; int skip = 0;
        if (in[i] == '{') {
            if (in[i + 1] == 'C' && in[i + 2] == 'A' && in[i + 5] == '}') { v = call; skip = 6; }
            else if (in[i + 1] == 'L' && in[i + 2] == 'O' && in[i + 4] == '}') { v = loc; skip = 5; }
            else if (in[i + 1] == 'D' && in[i + 2] == 'X' && in[i + 3] == '}') { v = dx; skip = 4; }
        }
        if (v) { for (int k = 0; v[k] && o < max - 1; k++) out[o++] = v[k]; i += skip; }
        else out[o++] = in[i++];
    }
    out[o] = 0;
    return o;
}
#endif
