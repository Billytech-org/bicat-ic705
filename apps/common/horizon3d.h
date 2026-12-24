/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm source: T. J. Wright, "A Two-Space Solution to the Hidden Line Problem for Plotting Functions of Two
 * Variables", IEEE Trans. Computers C-22 (1973): the floating horizon. Traces are drawn from the front to the back; a
 * column of a trace shows only where it rises above everything drawn in front of it (the upper horizon), and the
 * horizon is then raised to it. The viewer is above the surface, so the lower horizon never shows and is not kept.
 * Perspective: a ground plane seen from above, trace k at depth z = 1 + k g; screen scale s = 1 / z (pinhole camera),
 * so a trace's baseline, width and height all scale by s about the vanishing point.
 *
 * A stack of traces in perspective (SCOPE3D's 3D spectrum). Header-only, no libc, no float in the pixel loops.
 *   struct h3d V; h3d_setup(&V, area_w, area_h, npt, depth, tilt);   tilt 0 low .. 2 high (H3D_NTILT)
 *   h3d_render(&V, trace_of, ctx, px, stride, lut);                  trace_of(ctx, k): levels of trace k (0 = newest)
 *   h3d_point(&V, k, i, level, &x, &y);                              screen point of point i of trace k at a level
 * lut: H3D_NFADE rows (front .. back) x H3D_NLEV colours (low .. high level); the top pixel of a column takes the
 * next brighter level (the ridge line). Levels are 0..255. Area coordinates: (0, 0) top left of the area. */
#ifndef HORIZON3D_H
#define HORIZON3D_H
#include <stdint.h>

#define H3D_MAXW   480
#define H3D_MAXD   64
#define H3D_NTILT  3
#define H3D_NFADE  4
#define H3D_NLEV   16

struct h3d {
    int w, h, npt, depth, tilt;
    int amp;                                   /* front height in pixels of level 255                                */
    /* per trace: baseline y, left x, width in pixels (Q0), point step per pixel (Q16), height scale (Q8) */
    int16_t base[H3D_MAXD], xl[H3D_MAXD], wd[H3D_MAXD];
    int32_t step[H3D_MAXD];
    uint16_t sc[H3D_MAXD];
    int16_t hor[H3D_MAXW];                     /* the upper horizon while rendering                                  */
};

/* tilt presets: baseline of the furthest trace (fraction of the area height, Q8) and its scale (Q8). Higher tilt =
 * the camera higher above the plane: the stack climbs further up the screen. */
static const uint8_t H3D_BACKY[H3D_NTILT] = { 176, 112, 44 };
static const uint8_t H3D_BACKS[H3D_NTILT] = { 180, 150, 120 };

static void h3d_setup(struct h3d *V, int w, int h, int npt, int depth, int tilt)
{
    if (w > H3D_MAXW) w = H3D_MAXW;
    if (depth > H3D_MAXD) depth = H3D_MAXD;
    if (depth < 1) depth = 1;
    if (tilt < 0 || tilt >= H3D_NTILT) tilt = 1;
    V->w = w; V->h = h; V->npt = npt; V->depth = depth; V->tilt = tilt;
    V->amp = h * 9 / 16;
    int front = h - 1, back = h * H3D_BACKY[tilt] / 256;
    int sb = H3D_BACKS[tilt];                                     /* scale of the last trace, Q8                       */
    /* s(k) = 1 / (1 + k g), s(depth - 1) = sb / 256  ->  g = (256 / sb - 1) / (depth - 1); work in Q16 */
    int32_t g16 = depth > 1 ? (int32_t)(((256 << 16) / sb - (1 << 16)) / (depth - 1)) : 0;
    /* vanishing point: baseline(k) = yh + (front - yh) s(k), with baseline(depth-1) = back */
    int32_t yh = depth > 1 ? (back * 256 - front * sb) * 256 / (256 - sb) : 0;   /* Q8 */
    int cx = w / 2;
    for (int k = 0; k < depth; k++) {
        int32_t z16 = (1 << 16) + k * g16;
        uint32_t s8 = (uint32_t)((((int64_t)1 << 24) + z16 / 2) / z16);          /* Q8 scale                          */
        if (k == 0) s8 = 256;
        V->sc[k] = (uint16_t)s8;
        V->base[k] = (int16_t)(k == 0 ? front : (int)((yh + ((int32_t)front * 256 - yh) * (int32_t)s8 / 256 + 128) / 256));
        int wd = (int)((uint32_t)w * s8 / 256u); if (wd < 2) wd = 2;
        V->wd[k] = (int16_t)wd; V->xl[k] = (int16_t)(cx - wd / 2);
        V->step[k] = (int32_t)(((int64_t)npt << 16) / wd);
    }
}

/* screen point (area coordinates) of point i of trace k at a level */
static void h3d_point(const struct h3d *V, int k, int i, int level, int *x, int *y)
{
    if (k < 0) k = 0;
    if (k >= V->depth) k = V->depth - 1;
    /* the column h3d_render shows point i in: column c covers points [c st, (c + 1) st) >> 16, at least one */
    int32_t st = V->step[k]; int c = (int)(((int64_t)i << 16) / st);
    while (c > 0 && (int)(((int64_t)c * st) >> 16) > i) c--;
    for (;;) { int i0 = (int)(((int64_t)c * st) >> 16), i1 = (int)(((int64_t)(c + 1) * st) >> 16); if (i1 <= i0) i1 = i0 + 1; if (i < i1) break; c++; }
    *x = V->xl[k] + c;
    *y = V->base[k] - level * V->amp * V->sc[k] / (256 * 255);
}

typedef const uint8_t *(*h3d_trace_fn)(void *ctx, int k);

/* draw the stack into px (area origin, stride in pixels), front to back. Traces with no data (trace_of returns 0)
 * are skipped. Returns the number of pixels written. */
static int h3d_render(struct h3d *V, h3d_trace_fn trace_of, void *ctx, uint16_t *px, int stride,
                      const uint16_t lut[H3D_NFADE][H3D_NLEV])
{
    int n = 0;
    for (int x = 0; x < V->w; x++) V->hor[x] = (int16_t)V->h;
    for (int k = 0; k < V->depth; k++) {
        const uint8_t *t = trace_of(ctx, k);
        if (!t) continue;
        const uint16_t *row = lut[k * H3D_NFADE / V->depth];
        int base = V->base[k], hs = V->amp * V->sc[k];           /* height = level * hs / (256 * 255)                  */
        int x0 = V->xl[k], x1 = x0 + V->wd[k]; if (x0 < 0) x0 = 0; if (x1 > V->w) x1 = V->w;
        int32_t st = V->step[k], acc = (x0 - V->xl[k]) * st;
        for (int x = x0; x < x1; x++, acc += st) {
            int i0 = acc >> 16, i1 = (acc + st) >> 16;
            if (i1 <= i0) i1 = i0 + 1;
            if (i1 > V->npt) i1 = V->npt;
            int lv = 0; for (int i = i0; i < i1; i++) if (t[i] > lv) lv = t[i];   /* peak hold: narrow lines stay */
            int y = base - lv * hs / (256 * 255);
            if (y < 0) y = 0;
            int bot = V->hor[x] - 1; if (bot > base) bot = base;
            if (y > bot) continue;                                  /* hidden behind the horizon                       */
            int li = lv >> 4, top = li + 2 < H3D_NLEV ? li + 2 : H3D_NLEV - 1;
            uint16_t *p = px + y * stride + x;
            *p = row[top]; n++;
            uint16_t c = row[li];
            for (int yy = y + 1; yy <= bot; yy++) { p += stride; *p = c; n++; }
            V->hor[x] = (int16_t)y;
        }
    }
    return n;
}
#endif
