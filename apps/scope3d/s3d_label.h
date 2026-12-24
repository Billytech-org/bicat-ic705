/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none beyond the FT8 / FT4 message forms of QEX July/August 2020 (who sends a message: the second
 * call of a standard message, the call after CQ / QRZ / DE and its modifier); greedy label placement (candidate
 * positions tried in a fixed order, the first free one taken; Christensen, Marks, Shieber, ACM ToG 14, 1995, section 2).
 *
 * SCOPE3D's call-sign labels. A decode becomes a label tied to the sweep that was newest when it was decoded; as
 * sweeps arrive it travels back with that sweep and, past the back of the stack, stays pinned at the last sweep (faded)
 * until it is two periods old. Placement: newest first, then strongest; each label tries above its signal, then
 * shifted left / right, then higher, clamped inside the area, never over a label already placed; one that finds no
 * room is left out (counted).
 *   s3d_call(msg, call)                          the sending station of a decoded message ("" if none)
 *   s3d_lab_add(L, msg, line, hz, snr, sweep)    a decode (the same call again replaces its label)
 *   s3d_lab_expire(L, sweep, max_age)
 *   n = s3d_place(cand, nc, box, W, top, bottom) boxes for the candidates (anchors in screen coordinates) */
#ifndef S3D_LABEL_H
#define S3D_LABEL_H
#include <stdint.h>

#define S3D_NLAB  32
#define S3D_CH_W  8                              /* GFX_FONT_S: 8 x 16                                             */
#define S3D_LAB_H 16

struct s3d_lab { char call[12]; char line[48]; int16_t hz, snr; uint32_t sweep; uint8_t used; };
struct s3d_labs { struct s3d_lab l[S3D_NLAB]; };
struct s3d_cand { int16_t ax, ay; uint8_t len, lab; int16_t snr; uint32_t sweep; };
struct s3d_box { int16_t x, y, w, h, ax, ay; uint8_t lab; };

static int s3d__isal(char c) { return c >= 'A' && c <= 'Z'; }
static int s3d__isdg(char c) { return c >= '0' && c <= '9'; }
static int s3d__eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int s3d__words(const char *m, char w[6][14])
{
    int n = 0;
    while (*m && n < 6) { while (*m == ' ') m++; if (!*m) break; int i = 0; while (*m && *m != ' ') { if (i < 13) w[n][i++] = *m; m++; } w[n++][i] = 0; }
    return n;
}
/* a call sign: letters, digits and '/', at least one of each, 3..11 characters (brackets of a hashed call stripped) */
static int s3d__callish(const char *s)
{
    int a = 0, d = 0, n = 0;
    for (; s[n]; n++) { if (s3d__isal(s[n])) a++; else if (s3d__isdg(s[n])) d++; else if (s[n] != '/') return 0; }
    return n >= 3 && n <= 11 && a && d;
}
/* CQ modifiers: DX, POTA, a continent, a 3-digit frequency (letters only up to 4, or digits only) */
static int s3d__modifier(const char *s)
{
    int n = 0, a = 0, d = 0; for (; s[n]; n++) { if (s3d__isal(s[n])) a++; else if (s3d__isdg(s[n])) d++; else return 0; }
    return (a == n && n >= 1 && n <= 4) || (d == n && n == 3);
}
static void s3d__strip(const char *s, char *o)
{
    int i = 0, j = 0; if (s[0] == '<') i = 1;
    for (; s[i] && s[i] != '>' && j < 11; i++) o[j++] = s[i];
    o[j] = 0;
}
static int s3d_call(const char *msg, char *call)
{
    char w[6][14]; int n = s3d__words(msg, w); call[0] = 0;
    if (n == 0) return 0;
    int k;
    if (s3d__eq(w[0], "CQ") || s3d__eq(w[0], "QRZ") || s3d__eq(w[0], "DE")) k = (n > 2 && s3d__modifier(w[1]) && !s3d__callish(w[1])) ? 2 : 1;
    else k = 1;
    if (k >= n) return 0;
    char c[12]; s3d__strip(w[k], c);
    if (!s3d__callish(c)) return 0;
    for (int i = 0; i < 12; i++) { call[i] = c[i]; if (!c[i]) break; }
    return 1;
}

static void s3d_lab_add(struct s3d_labs *L, const char *msg, const char *line, int hz, int snr, uint32_t sweep)
{
    char c[12]; if (!s3d_call(msg, c)) return;
    struct s3d_lab *t = 0, *old = 0;
    for (int i = 0; i < S3D_NLAB; i++) {
        struct s3d_lab *l = &L->l[i];
        if (l->used && s3d__eq(l->call, c)) { t = l; break; }
        if (!l->used && !t) t = l;
        if (!old || (l->used && l->sweep < old->sweep)) old = l;
    }
    if (!t) t = old;
    for (int i = 0; i < 12; i++) { t->call[i] = c[i]; if (!c[i]) break; }
    int i = 0; for (; line[i] && i < 47; i++) t->line[i] = line[i]; t->line[i] = 0;
    t->hz = (int16_t)hz; t->snr = (int16_t)snr; t->sweep = sweep; t->used = 1;
}
static void s3d_lab_expire(struct s3d_labs *L, uint32_t sweep, uint32_t max_age)
{
    for (int i = 0; i < S3D_NLAB; i++) if (L->l[i].used && sweep - L->l[i].sweep > max_age) L->l[i].used = 0;
}

static int s3d__over(const struct s3d_box *a, int x, int y, int w, int h)
{
    return x < a->x + a->w && a->x < x + w && y < a->y + a->h && a->y < y + h;
}
/* place the candidates; returns boxes written (<= nc). The candidates are sorted here (newest sweep, then SNR). */
static int s3d_place(struct s3d_cand *c, int nc, struct s3d_box *box, int W, int top, int bottom)
{
    for (int i = 1; i < nc; i++) {
        struct s3d_cand t = c[i]; int j = i - 1;
        while (j >= 0 && (c[j].sweep < t.sweep || (c[j].sweep == t.sweep && c[j].snr < t.snr))) { c[j + 1] = c[j]; j--; }
        c[j + 1] = t;
    }
    static const int8_t DX[5] = { 0, -1, 1, -2, 2 };            /* in half label widths                            */
    int nb = 0;
    for (int i = 0; i < nc; i++) {
        int w = c[i].len * S3D_CH_W + 4, h = S3D_LAB_H, done = 0;
        if (w > W) w = W;
        for (int up = 0; up < 4 && !done; up++) {
            for (int d = 0; d < 5 && !done; d++) {
                int x = c[i].ax - w / 2 + DX[d] * w / 2, y = c[i].ay - h - 2 - up * h;
                if (x < 0) x = 0;
                if (x > W - w) x = W - w;
                if (y < top) y = top;
                if (y > bottom - h) y = bottom - h;
                int ok = 1; for (int b = 0; b < nb && ok; b++) if (s3d__over(&box[b], x, y, w, h)) ok = 0;
                if (!ok) continue;
                box[nb].x = (int16_t)x; box[nb].y = (int16_t)y; box[nb].w = (int16_t)w; box[nb].h = (int16_t)h;
                box[nb].ax = c[i].ax; box[nb].ay = c[i].ay; box[nb].lab = c[i].lab; nb++; done = 1;
            }
        }
    }
    return nb;
}
/* the label under a touch (-1: none) */
static int s3d_hit(const struct s3d_box *box, int nb, int x, int y)
{
    for (int b = 0; b < nb; b++) if (x >= box[b].x - 2 && x < box[b].x + box[b].w + 2 && y >= box[b].y - 2 && y < box[b].y + box[b].h + 2) return box[b].lab;
    return -1;
}
#endif
