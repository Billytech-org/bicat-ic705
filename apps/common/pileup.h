/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: split-frequency pile-up practice (the DX transmits on one frequency and works callers "UP"; the
 * caller he works answers with a report on the frequency he listened on); arithmetic of the last steps. Own code
 * (docs/research/CWKEY_PRO_COMPARISON.md: CWK PRO's manual describes a "599 arrows / next" panel in words; nothing of
 * theirs was read but their user manual and web page).
 *
 * Pile-up tracker: where the DX listens. A caller that sends a report (5NN, 599) is the one the DX has just worked,
 * so his tone is where the DX listened. From the last reports: the pattern (fixed, going up, going down, back and
 * forth) and the probable next listening frequency. Header-only, no libc, tones in Hz (the app converts to the dial).
 *   struct pu P; pu_init(&P);
 *   pu_dx(&P, hz, t_ms)            the DX's own tone (his reports are not callers'; those already taken are dropped)
 *   pu_report(&P, hz, t_ms)        a station sent a report at tone hz -> 1 when taken as a new listening frequency
 *   pu_is_report(word)             5NN 599 5NNTU TU5NN R5NN ...
 *   pu_predict(&P, &r)             r.n reports used, r.prev, r.last, r.next (Hz), r.step (Hz), r.pattern PU_*
 */
#ifndef APP_PILEUP_H
#define APP_PILEUP_H
#ifndef PU_FN
#define PU_FN static        /* an app may make these Thumb-2 and out of line (window room) */
#endif
#include <stdint.h>

#define PU_N      8
#define PU_SAME   25.0f                    /* Hz: the same caller again                                         */
#define PU_DXSEP  40.0f                    /* Hz: a report this close to the DX is the DX's own                  */
#define PU_FIXED  60.0f                    /* Hz: steps below this are "fixed"                                   */
#define PU_AGE    300000u                  /* ms: reports older than this are forgotten                          */
enum { PU_NONE, PU_FIX, PU_UP, PU_DOWN, PU_BACK };

struct pu { float hz[PU_N]; uint32_t t[PU_N]; int n; float dx; };
struct pu_res { int n, pattern; float prev, last, next, step; };

PU_FN void pu_init(struct pu *p) { p->n = 0; p->dx = 0; }
PU_FN float pu__abs(float x) { return x < 0 ? -x : x; }
PU_FN void pu_dx(struct pu *p, float hz, uint32_t t)      /* also drops reports taken before: they were his own */
{
    (void)t; p->dx = hz; int j = 0;
    for (int i = 0; i < p->n; i++) if (pu__abs(p->hz[i] - hz) >= PU_DXSEP) { p->hz[j] = p->hz[i]; p->t[j] = p->t[i]; j++; }
    p->n = j;
}

PU_FN int pu_is_report(const char *w)
{
    static const char *const R[] = { "5NN", "599", "5NNTU", "TU5NN", "R5NN", "R599", "TU599", "5NN5NN", "ENN", 0 };
    for (int i = 0; R[i]; i++) { const char *a = R[i], *b = w; while (*a && *a == *b) { a++; b++; } if (!*a && !*b) return 1; }
    return 0;
}

PU_FN int pu_report(struct pu *p, float hz, uint32_t t)
{
    if (p->dx > 0 && pu__abs(hz - p->dx) < PU_DXSEP) return 0;
    while (p->n && t - p->t[0] > PU_AGE) { for (int i = 1; i < p->n; i++) { p->hz[i - 1] = p->hz[i]; p->t[i - 1] = p->t[i]; } p->n--; }
    if (p->n && pu__abs(hz - p->hz[p->n - 1]) < PU_SAME && t - p->t[p->n - 1] < 20000u) { p->t[p->n - 1] = t; return 0; }
    if (p->n == PU_N) { for (int i = 1; i < PU_N; i++) { p->hz[i - 1] = p->hz[i]; p->t[i - 1] = p->t[i]; } p->n--; }
    p->hz[p->n] = hz; p->t[p->n] = t; p->n++;
    return 1;
}

PU_FN void pu_predict(const struct pu *p, struct pu_res *r)
{
    r->n = p->n; r->pattern = PU_NONE; r->prev = r->last = r->next = r->step = 0;
    if (!p->n) return;
    r->last = p->hz[p->n - 1]; r->next = r->last;
    if (p->n < 2) return;
    r->prev = p->hz[p->n - 2];
    int a = p->n > 5 ? p->n - 5 : 0, up = 0, dn = 0, fx = 0, m = 0;
    float sum = 0, asum = 0, lo = p->hz[a], hi = p->hz[a];
    for (int i = a + 1; i < p->n; i++) {
        float d = p->hz[i] - p->hz[i - 1]; m++; sum += d; asum += pu__abs(d);
        if (pu__abs(d) < PU_FIXED) fx++; else if (d > 0) up++; else dn++;
        if (p->hz[i] < lo) lo = p->hz[i];
        if (p->hz[i] > hi) hi = p->hz[i];
    }
    float dl = r->last - r->prev;
    if (fx == m) { r->pattern = PU_FIX; r->step = 0; r->next = r->last; return; }
    if (!dn) { r->pattern = PU_UP; r->step = sum / m; r->next = r->last + r->step; return; }
    if (!up) { r->pattern = PU_DOWN; r->step = sum / m; r->next = r->last + r->step; return; }
    /* back and forth: keep going the way of the last step, turn at the edge of what he has used */
    r->pattern = PU_BACK; r->step = asum / m;
    float dir = dl >= 0 ? 1.0f : -1.0f, nx = r->last + dir * r->step;
    if (nx > hi + PU_FIXED || nx < lo - PU_FIXED) nx = r->last - dir * r->step;
    r->next = nx;
}
#endif
