/* HF weather fax (WEFAX) receiver for B-ICAT apps, 8 kHz audio in, grey lines out. House style: no libc / libm,
 * no malloc, fixed buffers. Our code, after the WMO / ITU-R format (as fldigi and the coast stations use it):
 *   FM on the audio: 1500 Hz black .. 2300 Hz white (centre 1900; dial = station - 1.9 kHz in USB).
 *   APT start: black / white alternating at 300 Hz (IOC 576) or 675 Hz (IOC 288) for 5 s; stop: 450 Hz, 5 s.
 *   Phasing: ~30 s of lines with a short pulse at the line start; then the chart, 120 lines a minute (also 60 / 90 /
 *   240), IOC 576 = 1809 pixels a line (we keep 904: every pixel pair), IOC 288 = 904.
 * Demodulator: mix with 1900 Hz, 25-tap low-pass, phase difference (as sstv_rx.h). APT: the tone's power in the grey
 * signal (Goertzel at 300 / 450 / 675 Hz per 1/8 s, > 40 % of the variance, 2 s running). Phasing: line profiles are
 * summed for 60 / 90 / 120 / 240 lines a minute; the sharpest 5 %-wide pulse (either polarity) gives the speed and
 * the line start. Slant: the line length can be corrected in ppm (sender / receiver clocks).
 *   struct wefax_rx R; wefax_rx_init(&R, line_cb, ctx); R.lpm = 120; wefax_rx_feed(&R, s, n);
 *   line_cb(ctx, y, grey, WEFAX_W)   y >= 0 a line;  y = -1 chart started (R.ioc set);  y = -2 chart ended
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef WEFAX_RX_H
#define WEFAX_RX_H
#include <stdint.h>

#define WEFAX_W     904                       /* pixels kept per line                                             */
#define WEFAX_NTAP  25
#define WEFAX_PB    500                       /* phasing profile bins per line                                    */
#define WEFAX_NL    4                         /* speeds tried on the phasing: 60 90 120 240 lines a minute        */
enum { WF_IDLE, WF_PHASING, WF_IMAGE };
typedef void (*wefax_line_fn)(void *ctx, int y, const uint8_t *grey, int w);
struct wefax_rx {
    /* demodulator */
    float ci[WEFAX_NTAP], cq[WEFAX_NTAP], h[WEFAX_NTAP], pi, pq; int ti, nco;
    /* APT: mid-grey crossings over the last second (counted per 1/8 s) */
    float gs1[3], gs2[3], gsum, gsq; int gn; uint32_t n; int apt_run, apt_last;   /* APT Goertzel per 1/8 s */
    /* line timing */
    int state, lpm, ioc, y, maxlines, skip; int ppm; double L, t, t0;   /* line length (samples), position in the line   */
    float prof[WEFAX_NL][WEFAX_PB]; double tl[WEFAX_NL]; int pcount, plines; float pacc[WEFAX_W + 1]; int pn[WEFAX_W + 1];
    float pulse_d;                            /* phasing pulse: mean of the pulse minus the rest (grey 0..1)       */
    uint8_t line[WEFAX_W];
    wefax_line_fn cb; void *ctx;
};
static float wf__sin(float x)
{
    const float PI = 3.14159265f, TP = 6.28318531f;
    while (x > PI) x -= TP;
    while (x < -PI) x += TP;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x; return x * (1.f - x2 / 6.f * (1.f - x2 / 20.f * (1.f - x2 / 42.f)));
}
static float wf__atan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.f) return 0.f;
    float a = mn / mx, s = a * a, r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159265f - r;
    return y < 0 ? -r : r;
}
static float wf__c[80], wf__s[80];
static void wefax_rx_init(struct wefax_rx *r, wefax_line_fn cb, void *ctx)
{
    uint8_t *b = (uint8_t *)r; for (uint32_t i = 0; i < sizeof *r; i++) b[i] = 0;
    for (int i = 0; i < 80; i++) { float a = 6.28318531f * 19.f * (float)i / 80.f; wf__c[i] = wf__sin(a + 1.57079633f); wf__s[i] = wf__sin(a); }
    float fc = 1000.f / 8000.f, s = 0;
    for (int i = 0; i < WEFAX_NTAP; i++) {
        float m = (float)i - (WEFAX_NTAP - 1) / 2.f;
        float v = m == 0.f ? 2.f * fc : wf__sin(6.28318531f * fc * m) / (3.14159265f * m);
        v *= 0.54f - 0.46f * wf__sin(6.28318531f * (float)i / (WEFAX_NTAP - 1) + 1.57079633f);
        r->h[i] = v; s += v;
    }
    for (int i = 0; i < WEFAX_NTAP; i++) r->h[i] /= s;
    r->cb = cb; r->ctx = ctx; r->lpm = 120; r->ioc = 576; r->maxlines = 3000;
}
static void wefax__setL(struct wefax_rx *r) { r->L = 8000.0 * 60.0 / r->lpm * (1.0 + r->ppm * 1e-6); }
/* start a chart by hand (no APT heard): phasing first, as after a start tone */
static void wefax_rx_start(struct wefax_rx *r)
{
    wefax__setL(r); r->state = WF_PHASING; r->t = 0; r->pcount = 0; r->plines = 0; r->y = 0;
    for (int k = 0; k < WEFAX_NL; k++) { r->tl[k] = 0; for (int i = 0; i < WEFAX_PB; i++) r->prof[k][i] = 0; }
    if (r->cb) r->cb(r->ctx, -1, 0, WEFAX_W);
}
static void wefax_rx_stop(struct wefax_rx *r) { if (r->state != WF_IDLE && r->cb) r->cb(r->ctx, -2, 0, WEFAX_W); r->state = WF_IDLE; }
static const int WEFAX_LPMS[WEFAX_NL] = { 60, 90, 120, 240 };
static double wefax__len(const struct wefax_rx *r, int lpm) { return 8000.0 * 60.0 / lpm * (1.0 + r->ppm * 1e-6); }
static void wefax__image_start(struct wefax_rx *r)
{
    /* for each speed: the strongest 5 %-wide pulse (either polarity) against the profile's spread; the sharpest wins
     * and marks the line start */
    int bk = 2, bb = 0; float bscore = -1, bd = 0;
    for (int k = 0; k < WEFAX_NL; k++) {
        const float *pf = r->prof[k]; float mean = 0, sq = 0;
        for (int i = 0; i < WEFAX_PB; i++) { mean += pf[i]; sq += pf[i] * pf[i]; }
        mean /= WEFAX_PB; float sd = sq / WEFAX_PB - mean * mean; if (sd <= 0) continue;
        int w = WEFAX_PB / 20, best = 0; float bv = -1, run = 0, dd = 0;
        for (int i = 0; i < w; i++) run += pf[i];
        for (int i = 0; i < WEFAX_PB; i++) {
            float d = run / w - mean, a = d < 0 ? -d : d;
            if (a > bv) { bv = a; best = i; dd = d; }
            run += pf[(i + w) % WEFAX_PB] - pf[i];
        }
        float sc = bv * bv / sd;
        if (sc > bscore) { bscore = sc; bk = k; bb = best; bd = dd; }
    }
    r->lpm = WEFAX_LPMS[bk]; wefax__setL(r);
    r->pulse_d = bd / (20.f * 8000.f / WEFAX_PB);       /* grey units: each bin summed 20 s x 8000 / bins samples */
    r->t = r->tl[bk] - (double)bb * r->L / WEFAX_PB;  /* our position in a line of the chosen speed, re-origined */
    r->t = r->t - (double)(int)(r->t / r->L) * r->L; if (r->t < 0) r->t += r->L;
    r->state = WF_IMAGE; r->y = 0; r->skip = 1;           /* the first line is cut by the new line origin       */
    for (int i = 0; i <= WEFAX_W; i++) { r->pacc[i] = 0; r->pn[i] = 0; }
}
static void wefax__sample(struct wefax_rx *r, float g)
{
    if (r->state == WF_PHASING) {                    /* one profile per speed; 20 s of the ~30 s phasing       */
        for (int k = 0; k < WEFAX_NL; k++) {
            double Lk = wefax__len(r, WEFAX_LPMS[k]), pos = r->tl[k] - (double)(int)(r->tl[k] / Lk) * Lk;
            int bi = (int)(pos * WEFAX_PB / Lk); if (bi >= WEFAX_PB) bi = WEFAX_PB - 1;
            r->prof[k][bi] += g; r->tl[k] += 1.0;
        }
        if (++r->pcount >= 20 * 8000) {
            /* samples per bin summed: (20 s / line length) lines x (line length / bins) = 20 s x 8000 / bins */
            for (int k = 0; k < WEFAX_NL; k++) { double Lk = wefax__len(r, WEFAX_LPMS[k]); r->tl[k] = r->tl[k] - (double)(int)(r->tl[k] / Lk) * Lk; }
            wefax__image_start(r);
        }
        return;
    }
    if (r->state != WF_IMAGE) return;
    int px = (int)(r->t * WEFAX_W / r->L); if (px >= WEFAX_W) px = WEFAX_W - 1;
    r->pacc[px] += g; r->pn[px]++;
    r->t += 1.0;
    if (r->t >= r->L) {
        r->t -= r->L;
        for (int i = 0; i < WEFAX_W; i++) {
            float v = r->pn[i] ? r->pacc[i] / r->pn[i] : (i ? r->line[i - 1] / 255.f : 0);
            r->line[i] = (uint8_t)(v < 0 ? 0 : v > 1 ? 255 : (int)(v * 255.f + 0.5f));
            r->pacc[i] = 0; r->pn[i] = 0;
        }
        if (r->skip) { r->skip = 0; return; }
        if (r->y == 0) {                             /* still phasing? the line start's pulse as in phasing: skip */
            int pw = WEFAX_W / 20; float a = 0, b = 0;
            for (int i = 2; i < pw - 2; i++) a += r->line[i];
            for (int i = pw + 8; i < WEFAX_W - 8; i++) b += r->line[i];
            a /= (pw - 4); b /= (WEFAX_W - pw - 16); float d = (a - b) / 255.f;
            if (r->pulse_d != 0 && d * r->pulse_d > 0 && (d < 0 ? -d : d) > 0.5f * (r->pulse_d < 0 ? -r->pulse_d : r->pulse_d)) return;
        }
        if (r->cb) r->cb(r->ctx, r->y, r->line, WEFAX_W);
        if (++r->y >= r->maxlines) wefax_rx_stop(r);
    }
}
static const float WEFAX_APT[3] = { 300.f, 675.f, 450.f };
static void wefax__apt(struct wefax_rx *r, int k)        /* k: 1 start IOC 576, 2 start IOC 288, 3 stop, 0 none */
{
    if (k && k == r->apt_last) r->apt_run++; else r->apt_run = k ? 1 : 0;
    r->apt_last = k;
    if (r->apt_run == 16) {                          /* 2 s of the same tone (checked every 1/8 s)                */
        if (k == 3) wefax_rx_stop(r);
        else if (r->state == WF_IDLE) { r->ioc = k == 1 ? 576 : 288; r->state = -1; }   /* wait for the tone's end */
    }
    if (r->state == -1 && k == 0) wefax_rx_start(r);   /* start tone over: phasing                                 */
}
static void wefax_rx_feed(struct wefax_rx *r, const int16_t *x, int n)
{
    for (int i = 0; i < n; i++) {
        float s = (float)x[i] * (1.f / 32768.f);
        int k = r->nco; r->nco = k == 79 ? 0 : k + 1;
        r->ci[r->ti] = s * wf__c[k]; r->cq[r->ti] = -s * wf__s[k];
        float I = 0, Q = 0;
        for (int j = 0, t = r->ti; j < WEFAX_NTAP; j++) { I += r->h[j] * r->ci[t]; Q += r->h[j] * r->cq[t]; t = t ? t - 1 : WEFAX_NTAP - 1; }
        r->ti = r->ti == WEFAX_NTAP - 1 ? 0 : r->ti + 1;
        float re = I * r->pi + Q * r->pq, im = Q * r->pi - I * r->pq; r->pi = I; r->pq = Q;
        float f = 1900.f + wf__atan2(im, re) * (8000.f / 6.28318531f);
        float g = (f - 1500.f) / 800.f; if (g < 0) g = 0; if (g > 1) g = 1;
        /* APT: the alternation's power at 300 / 675 / 450 Hz against the grey variance, per 1/8 s (a square wave
         * has 81 % of its power in the fundamental; noise spreads it) */
        for (int j = 0; j < 3; j++) { float c = 2.f * wf__sin(6.28318531f * WEFAX_APT[j] / 8000.f + 1.57079633f), s0 = g + c * r->gs1[j] - r->gs2[j]; r->gs2[j] = r->gs1[j]; r->gs1[j] = s0; }
        r->gsum += g; r->gsq += g * g;
        if (++r->gn == 1000) {
            float var = r->gsq / 1000.f - (r->gsum / 1000.f) * (r->gsum / 1000.f), bestp = 0; int bk = 0;
            for (int j = 0; j < 3; j++) {
                float c = 2.f * wf__sin(6.28318531f * WEFAX_APT[j] / 8000.f + 1.57079633f);
                float p = (r->gs1[j] * r->gs1[j] + r->gs2[j] * r->gs2[j] - c * r->gs1[j] * r->gs2[j]) * 2.f / (1000.f * 1000.f);
                if (p > bestp) { bestp = p; bk = j + 1; }
                r->gs1[j] = r->gs2[j] = 0;
            }
            wefax__apt(r, var > 0.05f && bestp > 0.4f * var ? bk : 0);
            r->gn = 0; r->gsum = r->gsq = 0;
        }
        wefax__sample(r, g);
        r->n++;
    }
}
#endif
