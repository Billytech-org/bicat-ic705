/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: the radix-2 FFT (Cooley & Tukey, Math. Comp. 19, 1965; ftx_fft of apps/common/ftx_modem.h),
 * the Hann window (Harris, Proc. IEEE 66, 1978), a noise floor from a low percentile of the trace's own bins.
 *
 * SCOPE3D's audio sweeps: 8 kHz receive audio, a Hann-windowed 1,024-point FFT every 1,024 samples (128 ms), the
 * power of bins 0 .. S3D_NB - 1 (0 .. 3,500 Hz, 7.8125 Hz per bin) as levels 0..255: S3D_RANGE dB above the noise
 * floor fill the scale. The floor is the 30th percentile of the trace in dB, smoothed over about 10 traces.
 *   struct s3d_spec *P (heap); s3d_spec_init(P);  n = s3d_spec_feed(P, s16, n, out)  -> 1 when out[] is a new trace
 * (feed stops at the end of a trace: call again with the rest). */
#ifndef S3D_SPEC_H
#define S3D_SPEC_H
#include <stdint.h>
#include "../common/ftx_modem.h"

#define S3D_N      1024
#define S3D_NB     448                          /* 0 .. 3,500 Hz                                                     */
#define S3D_HZ_BIN (8000.f / S3D_N)
#define S3D_RANGE  40.f
#define S3D_HB     128                          /* dB histogram bins (0.5 dB each, relative to -20 dB below the floor) */

struct s3d_spec {
    float win[S3D_N], re[S3D_N], im[S3D_N];
    float db[S3D_NB];
    float floor_db; int have_floor, fill;
    uint32_t traces;
};

static void s3d_spec_init(struct s3d_spec *P)
{
    for (int i = 0; i < S3D_N; i++) { float s, c; ftx_sincos_turn((float)i / (float)S3D_N, &s, &c); P->win[i] = 0.5f - 0.5f * c; }
    P->fill = 0; P->have_floor = 0; P->floor_db = 0.f; P->traces = 0;
}

/* the finished buffer -> levels */
static void s3d_spec_trace(struct s3d_spec *P, uint8_t *out)
{
    for (int i = 0; i < S3D_N; i++) P->im[i] = 0.f;
    ftx_fft(P->re, P->im, S3D_N);
    float lo = 1e9f, hi = -1e9f;
    for (int b = 0; b < S3D_NB; b++) {
        float p = P->re[b] * P->re[b] + P->im[b] * P->im[b];
        float d = 10.f * ftx_log10f(p + 1e-12f);
        P->db[b] = d; if (d < lo) lo = d; if (d > hi) hi = d;
    }
    /* 30th percentile through a histogram between lo and hi */
    uint16_t hist[S3D_HB]; for (int i = 0; i < S3D_HB; i++) hist[i] = 0;
    float span = hi - lo; if (span < 1e-3f) span = 1e-3f;
    float k = (float)(S3D_HB - 1) / span;
    for (int b = 0; b < S3D_NB; b++) hist[(int)((P->db[b] - lo) * k)]++;
    int want = S3D_NB * 30 / 100, acc = 0, q = 0;
    for (; q < S3D_HB; q++) { acc += hist[q]; if (acc >= want) break; }
    float est = lo + (float)q / k;
    if (!P->have_floor) { P->floor_db = est; P->have_floor = 1; }
    else P->floor_db += (est - P->floor_db) * 0.1f;
    float g = 255.f / S3D_RANGE, f0 = P->floor_db + 4.f;           /* most of the noise stays under level 0          */
    for (int b = 0; b < S3D_NB; b++) {
        float v = (P->db[b] - f0) * g;
        out[b] = (uint8_t)(v < 0.f ? 0 : v > 255.f ? 255 : (int)v);
    }
    P->traces++;
}

/* feed samples; returns how many were taken. *done = 1 when out[] holds a new trace. */
static int s3d_spec_feed(struct s3d_spec *P, const int16_t *x, int n, uint8_t *out, int *done)
{
    *done = 0; int i = 0;
    while (i < n) {
        P->re[P->fill] = (float)x[i++] * (1.f / 32768.f) * P->win[P->fill];
        if (++P->fill == S3D_N) { P->fill = 0; s3d_spec_trace(P, out); *done = 1; break; }
    }
    return i;
}
static inline int s3d_bin_of_hz(float hz) { int b = (int)(hz / S3D_HZ_BIN + 0.5f); return b < 0 ? 0 : b >= S3D_NB ? S3D_NB - 1 : b; }
#endif
