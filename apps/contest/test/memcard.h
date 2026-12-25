/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * memcard.h - an in-memory card for the host tests of CONTEST.APP and DXCLUS.APP (the same model as
 * apps/pota/test/t_pota.c: the runtime's name rules of svc.c s_f_open, append, truncate, a full card). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ---- an in-memory card: a few named files */
#define NF 48
static struct { char name[24]; char *d; int n, cap, used; } F[NF];
static struct { int f, pos, open; } FD[4];
static int f_find(const char *n, int make)
{
    for (int i = 0; i < NF; i++) if (F[i].used && strcmp(F[i].name, n) == 0) return i;
    if (!make) return -1;
    for (int i = 0; i < NF; i++) if (!F[i].used) { F[i].used = 1; strcpy(F[i].name, n); F[i].n = 0; return i; }
    return -1;
}
static int full_card;
static int m_open(const char *n, int m)
{
    if (strlen(n) > 17) return -4;                       /* "LOGS\" + 12: the runtime's limit (svc.c s_f_open)        */
    { const char *b = strncmp(n, "LOGS\\", 5) == 0 ? n + 5 : n; if (strchr(b, '\\') || strlen(b) > 12) return -4; }
    int f = f_find(n, (m & 1) != 0); if (f < 0) return -3;
    if ((m & 1) && full_card) return -13;
    if ((m & 0x41) == 1) F[f].n = 0;                     /* write: truncate; append keeps                            */
    for (int i = 0; i < 4; i++) if (!FD[i].open) { FD[i].open = 1; FD[i].f = f; FD[i].pos = (m & 0x40) ? F[f].n : 0; return i; }
    return -2;
}
static int m_read(int fd, void *b, unsigned n) { int f = FD[fd].f; int k = F[f].n - FD[fd].pos; if (k > (int)n) k = (int)n; if (k < 0) k = 0; memcpy(b, F[f].d + FD[fd].pos, (size_t)k); FD[fd].pos += k; return k; }
static int m_write(int fd, const void *b, unsigned n)
{
    int f = FD[fd].f; if (full_card) return -13;
    if (F[f].n + (int)n > F[f].cap) { F[f].cap = (F[f].n + (int)n) * 2 + 64; F[f].d = realloc(F[f].d, (size_t)F[f].cap); }
    memcpy(F[f].d + F[f].n, b, n); F[f].n += (int)n; FD[fd].pos = F[f].n; return (int)n;
}
static int m_close(int fd) { FD[fd].open = 0; return 0; }
static __attribute__((unused)) void put(const char *n, const char *text)
{
    int f = f_find(n, 1), k = (int)strlen(text); F[f].d = realloc(F[f].d, (size_t)k + 1); F[f].cap = k + 1; memcpy(F[f].d, text, (size_t)k); F[f].n = k;
}
static __attribute__((unused)) const char *get(const char *n)          /* the file's text, NUL-terminated (the NUL is not part of the file) */
{
    int f = f_find(n, 0); if (f < 0) return 0;
    if (F[f].n + 1 > F[f].cap) { F[f].cap = F[f].n + 1; F[f].d = realloc(F[f].d, (size_t)F[f].cap); }
    F[f].d[F[f].n] = 0; return F[f].d;
}
static __attribute__((unused)) void rm(const char *n) { int f = f_find(n, 0); if (f >= 0) F[f].used = 0; }

#define PL_OPEN(n, m)     m_open(n, m)
#define PL_READ(f, b, n)  m_read(f, b, n)
#define PL_WRITE(f, b, n) m_write(f, b, n)
#define PL_CLOSE(f)       m_close(f)

#define KVS_OPEN(n, m)     m_open(n, m)
#define KVS_READ(f, b, n)  m_read(f, b, n)
#define KVS_WRITE(f, b, n) m_write(f, b, n)
#define KVS_CLOSE(f)       m_close(f)
static __attribute__((unused)) void dump(const char *dir, const char *prefix)   /* LOGS\<prefix>* to dir */
{
    if (!dir) return;
    for (int i = 0; i < NF; i++) if (F[i].used && strncmp(F[i].name, "LOGS\\", 5) == 0 && strncmp(F[i].name + 5, prefix, strlen(prefix)) == 0) {
        char p[256]; snprintf(p, sizeof p, "%s/%s", dir, F[i].name + 5);
        FILE *f = fopen(p, "wb"); if (f) { fwrite(F[i].d, 1, (size_t)F[i].n, f); fclose(f); }
    }
}
