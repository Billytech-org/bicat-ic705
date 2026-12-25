/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (our own design, docs/research/WIDE_SCOPE_10MHZ.md 3.2 W1: window stitching inside Icom's
 * scope band; max-hold decimation; a low-percentile noise floor as s3d_spec.h).
 *
 * SCOPE3D v2 sources (B-ICAT API 34, docs/RUNTIME_RA.md): RADIO = Icom's own sweep of the window the scope shows
 * (scope_read, 475 points of 0.5 dB), WIDE = the whole scope band that holds the dial, stitched from 995 kHz windows
 * that the runtime's window service puts on Icom's scope one after another (scope_win), 5 % overlap. Both become the
 * same 448-bin traces as the audio source: every sweep point goes to the bin of its absolute frequency (maximum in a
 * bin), then levels 0..255 over S3D_RANGE dB above a floor (30th percentile of the filled bins). Pure functions: the
 * app and the host test (test/t_s3d.c) share them. */
#ifndef S3D_RADIO_H
#define S3D_RADIO_H
#include <stdint.h>
#include "s3d_spec.h"

#define S3D_SRC_AUDIO 0
#define S3D_SRC_RADIO 1
#define S3D_SRC_WIDE  2
#define S3D_WHALF     497500                    /* every WIDE window: 995 kHz, Icom's widest Fixed window           */
#define S3D_WOVER     945000                    /* step between windows at most (50 kHz overlap)                    */
#ifndef BICAT_SCOPE_BANDS
#define BICAT_SCOPE_BANDS { 3, 160, 200, 600, 800, 1100, 1500, 2000, 2200, 2600, 3000, 4500, 6000, 7480, 10800, 13700, 20000 }
#define BICAT_SCOPE_NBAND 16
#endif

struct s3d_wide {
    int32_t lo, hi;                             /* the scope band (Hz)                                               */
    int n, i;                                   /* windows, the one being taken                                     */
    int32_t step;                               /* lower-edge step between windows, whole kHz                       */
    uint16_t acc[S3D_NB];                       /* max-hold per bin, raw level + 1 (0 = no point yet)              */
    uint32_t raw[238];                          /* the app's stable copy of the last sweep (scope3d.c)              */
};
/* the band of the dial and its windows; 0 = the dial is in no scope band */
static int s3d_wide_plan(struct s3d_wide *w, uint32_t dial)
{
    static const uint16_t B[BICAT_SCOPE_NBAND + 1] = BICAT_SCOPE_BANDS;
    w->n = 0; w->i = 0; w->lo = w->hi = 0;
    for (int b = 0; b < BICAT_SCOPE_NBAND; b++)
        if (dial >= B[b] * 10000u && dial < B[b + 1] * 10000u) { w->lo = (int32_t)B[b] * 10000; w->hi = (int32_t)B[b + 1] * 10000; }
    if (!w->lo) return 0;
    int32_t W = w->hi - w->lo;
    w->n = W <= 2 * S3D_WHALF ? 1 : (W - 2 * S3D_WHALF + S3D_WOVER - 1) / S3D_WOVER + 1;
    w->step = w->n > 1 ? (W - 2 * S3D_WHALF) / (w->n - 1) / 1000 * 1000 : 0;
    return w->n;
}
/* centre of window i (edges on whole kHz; the last one ends at the band's top) */
static int32_t s3d_wide_centre(const struct s3d_wide *w, int i)
{
    if (w->hi - w->lo <= 2 * S3D_WHALF) return (w->lo + w->hi) / 2;
    int32_t e = i == w->n - 1 ? w->hi - 2 * S3D_WHALF : w->lo + i * w->step;
    return e + S3D_WHALF;
}
/* one sweep (475 raw levels, window cen +- half) into the bins of f0 .. f1 */
static void s3d_acc(uint16_t *acc, int32_t f0, int32_t f1, int32_t cen, int32_t half, const uint32_t *raw)
{
    if (f1 <= f0 || half <= 0) return;
    for (int k = 0; k < 475; k++) {
        int32_t f = cen + (int32_t)(((int64_t)(k - 237) * 2 * half) / 474);
        if (f < f0 || f >= f1) continue;
        int b = (int)(((int64_t)(f - f0) * S3D_NB) / (f1 - f0));
        uint16_t v = (uint16_t)((raw[k >> 1] >> ((k & 1) ? 17 : 8) & 0x1ffu) + 1u);
        if (v > acc[b]) acc[b] = v;
    }
}
/* bins -> levels 0..255 (the audio source's scale); a bin no point reached takes its left neighbour */
static void s3d_acc_levels(const uint16_t *acc, uint8_t *out)
{
    uint16_t h[128] = { 0 }; int n = 0;
    for (int b = 0; b < S3D_NB; b++) if (acc[b]) { h[(acc[b] - 1) >> 2]++; n++; }
    int fl = 0;
    for (int c = 0, k = 0; k < 128; k++) { c += h[k]; if (c * 10 >= n * 3) { fl = k * 4 + 2; break; } }
    int last = 0;
    for (int b = 0; b < S3D_NB; b++) {
        int v = acc[b] ? ((int)acc[b] - 1 - fl) * 255 / (int)(2.f * S3D_RANGE) : last;
        last = v = v < 0 ? 0 : v > 255 ? 255 : v; out[b] = (uint8_t)v;
    }
}
/* the bin of an absolute frequency, -1 off the span */
static int s3d_bin_of_f(int32_t f, int32_t f0, int32_t f1)
{
    if (f1 <= f0 || f < f0 || f >= f1) return -1;
    return (int)(((int64_t)(f - f0) * S3D_NB) / (f1 - f0));
}
#endif
