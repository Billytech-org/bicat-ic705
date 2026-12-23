/* Audio waterfall strip for B-ICAT full-screen apps (shared; from B-BIT's, apps/bbit/bbit.c).
 * 512-point FFT of the 8 kHz receive audio, Hann window, 0..3000 Hz across the strip's width, newest line on top,
 * colour ~3 dB per step over the running noise floor. Header-only, no libc.
 *   wf_init(&W, surf, x, y, w, h);  feed with wf_feed(&W, samples, n) (from icap_audio_read);  wf_scale(&W, y, marker_hz)
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef APP_WF_H
#define APP_WF_H
#include <stdint.h>
#include "gfx.h"

#define WF_NFFT 512
#define WF_NBIN 192                                  /* 0..3000 Hz at 15.625 Hz per bin                           */
#define WF_HZ_PER_BIN 15.625f
struct wf {
    struct gfx_surf *s; int x, y, w, h;
#ifndef WF_STACK_FFT
    float re[WF_NFFT], im[WF_NFFT];                  /* FFT scratch (WF_STACK_FFT: 4 KB on the caller's stack)       */
#endif
    float win[WF_NFFT], tc[WF_NFFT / 2], ts[WF_NFFT / 2];
    int16_t buf[WF_NFFT]; int pos;
    float floor_db; gfx_px pal[64]; int dirty;
};

static inline float wf__sin(float x)                 /* any x, 7th order after reduction to [-pi/2, pi/2]          */
{
    const float PI = 3.14159265f;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x; return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42)));
}
static inline float wf__log2(float v)
{
    union { float f; uint32_t u; } q = { v };
    return (float)((int)(q.u >> 23) - 127) + (float)(q.u & 0x7fffff) * (1.0f / 8388608.0f);
}
static void wf_init(struct wf *f, struct gfx_surf *s, int x, int y, int w, int h)
{
    f->s = s; f->x = x; f->y = y; f->w = w; f->h = h; f->pos = 0; f->floor_db = 0; f->dirty = 0;
    for (int i = 0; i < WF_NFFT; i++) f->win[i] = 0.5f - 0.5f * wf__sin(6.2831853f * i / WF_NFFT + 1.5707963f);
    for (int i = 0; i < WF_NFFT / 2; i++) { f->tc[i] = wf__sin(6.2831853f * i / WF_NFFT + 1.5707963f); f->ts[i] = -wf__sin(6.2831853f * i / WF_NFFT); }
    for (int i = 0; i < 64; i++) {                   /* black - blue - cyan - yellow - white                       */
        int r, g, b, t = i * 4;
        if (t < 64) { r = 0; g = 0; b = t * 3; }
        else if (t < 128) { r = 0; g = (t - 64) * 4; b = 192 + (t - 64); }
        else if (t < 192) { r = (t - 128) * 4; g = 255; b = 255 - (t - 128) * 4; }
        else { r = 255; g = 255; b = (t - 192) * 4; }
        f->pal[i] = GFX_ARGB(0xff, r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
    }
    gfx_fill(s, x, y, w, h, f->pal[0]);
}
static void wf__line(struct wf *f)
{
#ifdef WF_STACK_FFT
    float re[WF_NFFT], im[WF_NFFT];
#else
    float *re = f->re, *im = f->im;
#endif
    for (int i = 0; i < WF_NFFT; i++) { re[i] = f->buf[i] * f->win[i] * (1.0f / 32768); im[i] = 0; }
    for (int i = 1, j = 0; i < WF_NFFT; i++) {
        int b = WF_NFFT >> 1; while (j & b) { j ^= b; b >>= 1; } j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= WF_NFFT; len <<= 1) {
        int hl = len >> 1, st = WF_NFFT / len;
        for (int i = 0; i < WF_NFFT; i += len)
            for (int k = 0; k < hl; k++) {
                float wr = f->tc[k * st], wi = f->ts[k * st];
                float xr = re[i + k + hl] * wr - im[i + k + hl] * wi, xi = re[i + k + hl] * wi + im[i + k + hl] * wr;
                re[i + k + hl] = re[i + k] - xr; im[i + k + hl] = im[i + k] - xi; re[i + k] += xr; im[i + k] += xi;
            }
    }
    float lp[WF_NBIN], sum = 0;
    for (int b = 0; b < WF_NBIN; b++) { lp[b] = wf__log2(re[b] * re[b] + im[b] * im[b] + 1e-12f); sum += lp[b]; }
    float mean = sum / WF_NBIN;
    f->floor_db = f->floor_db == 0 ? mean : 0.95f * f->floor_db + 0.05f * mean;
#ifdef WF_LINE_HOOK
    WF_LINE_HOOK(lp, f->floor_db);                   /* the app sees every line (B-BIT 2: FREE's band history)      */
#endif
    struct gfx_surf *s = f->s;
    for (int y = f->y + f->h - 1; y > f->y; y--) {   /* scroll down one row                                         */
        gfx_px *d = s->px + y * s->stride + f->x, *p = d - s->stride;
        for (int x = 0; x < f->w; x++) d[x] = p[x];
    }
    gfx_px *d = s->px + f->y * s->stride + f->x;
    for (int x = 0; x < f->w; x++) {
        int b = x * WF_NBIN / f->w, ci = (int)((lp[b] - f->floor_db + 1.0f) * 9.0f);
        d[x] = f->pal[ci < 0 ? 0 : ci > 63 ? 63 : ci];
    }
    f->dirty = 1;
}
static void wf_feed(struct wf *f, const int16_t *a, int n)
{
    for (int i = 0; i < n; i++) { f->buf[f->pos++] = a[i]; if (f->pos == WF_NFFT) { f->pos = 0; wf__line(f); } }
}
static inline int wf_x(const struct wf *f, float hz) { return f->x + (int)(hz / (WF_NBIN * WF_HZ_PER_BIN) * f->w); }
/* 8-pixel scale above the strip: ticks every 500 Hz, a marker at marker_hz (0 = none) */
static void wf_scale(struct wf *f, int y, float marker_hz, gfx_px bg, gfx_px tick, gfx_px mark)
{
    gfx_fill(f->s, f->x, y, f->w, 8, bg);
    for (int hz = 0; hz <= 3000; hz += 500) { int x = wf_x(f, (float)hz); if (x >= f->x + f->w) x = f->x + f->w - 1; gfx_vline(f->s, x, y + (hz % 1000 ? 5 : 2), hz % 1000 ? 3 : 6, tick); }
    if (marker_hz > 0) { int x = wf_x(f, marker_hz); gfx_fill(f->s, x - 1, y, 3, 8, mark); }
}
#endif
