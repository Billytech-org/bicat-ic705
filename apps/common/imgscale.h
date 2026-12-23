/* Streaming picture scaler for SSTV pictures (house style: no libc, no malloc, no division per source pixel).
 * Fits a source picture of any size to a target (an SSTV mode's own size) without ever holding a full frame:
 *   crop: the source is cut to the target's aspect ratio around its centre ("fill"), or not cut ("fit": then
 *         stretched; the SSTV modes are all close to 4:3 / 5:4);
 *   horizontal: each target pixel is the mean of the source pixels it covers (area mean when shrinking, the nearest
 *         pixel repeated when enlarging), done while the producer hands over a band of source rows;
 *   vertical: the same over rows, pulled by isc_row() one target row at a time; it asks the producer for the next
 *         band (a JPEG MCU row, or one BMP row) only when it needs it.
 * Work memory (caller's, e.g. the app heap): isc_need(tw, bandrows) bytes.
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef IMGSCALE_H
#define IMGSCALE_H
#include <stdint.h>

struct isc_hs { uint32_t s[3]; uint16_t n, tx; int32_t b; };      /* one band row's horizontal state           */
struct isc {
    int sw, sh, cx, cy, cw, ch, tw, th;       /* source, crop rectangle, target                                 */
    int bandrows, by0, bn;                    /* the band holds source rows by0 .. by0 + bn - 1                 */
    uint8_t *band; struct isc_hs *hs; uint32_t *vacc; int vn;
    int ty, sy, va, vb;                       /* next target row, next source row to add, its row range [va, vb) */
    int (*fill)(void *ctx, struct isc *s);    /* make the band hold row s->sy (decode / read): 1, 0 at the end, < 0 error */
    void *ctx;
};
static uint32_t isc_need(int tw, int bandrows) { return (uint32_t)bandrows * (uint32_t)tw * 3u + (uint32_t)bandrows * sizeof(struct isc_hs) + (uint32_t)tw * 12u + 16u; }
static int isc__a(const struct isc *s, int t) { return s->cx + (int)((int64_t)t * s->cw / s->tw); }
static int isc__b(const struct isc *s, int t) { int a = isc__a(s, t), b = s->cx + (int)((int64_t)(t + 1) * s->cw / s->tw); return b > a ? b : a + 1; }
static int isc__va(const struct isc *s, int t) { return s->cy + (int)((int64_t)t * s->ch / s->th); }
static int isc__vb(const struct isc *s, int t) { int a = isc__va(s, t), b = s->cy + (int)((int64_t)(t + 1) * s->ch / s->th); return b > a ? b : a + 1; }
/* set up; fill: 1 crop to the target's aspect ratio, 0 stretch the whole picture. work: isc_need() bytes, 4-aligned */
static int isc_init(struct isc *s, int sw, int sh, int tw, int th, int fill, int bandrows, uint8_t *work, uint32_t size)
{
    if (sw <= 0 || sh <= 0 || tw <= 0 || th <= 0 || size < isc_need(tw, bandrows)) return -1;
    s->sw = sw; s->sh = sh; s->tw = tw; s->th = th; s->bandrows = bandrows;
    s->cx = 0; s->cy = 0; s->cw = sw; s->ch = sh;
    if (fill) {
        if ((int64_t)sw * th > (int64_t)sh * tw) { s->cw = (int)((int64_t)sh * tw / th); s->cx = (sw - s->cw) / 2; }   /* wider: cut the sides */
        else { s->ch = (int)((int64_t)sw * th / tw); s->cy = (sh - s->ch) / 2; }                                       /* taller: top / bottom */
        if (s->cw < 1) s->cw = 1;
        if (s->ch < 1) s->ch = 1;
    }
    s->vacc = (uint32_t *)work; work += (uint32_t)tw * 12u;
    s->hs = (struct isc_hs *)work; work += (uint32_t)bandrows * sizeof(struct isc_hs);
    s->band = work;
    for (int i = 0; i < tw * 3; i++) s->vacc[i] = 0;
    s->vn = 0; s->ty = 0; s->sy = s->cy; s->by0 = 0; s->bn = 0;
    s->va = isc__va(s, 0); s->vb = isc__vb(s, 0);
    return 0;
}
/* the producer starts a band of n source rows from row y0 */
static void isc_band(struct isc *s, int y0, int n)
{
    s->by0 = y0; s->bn = n;
    int32_t b0 = isc__b(s, 0);
    for (int r = 0; r < n; r++) { struct isc_hs *h = &s->hs[r]; h->s[0] = h->s[1] = h->s[2] = 0; h->n = 0; h->tx = 0; h->b = b0; }
}
/* does the band need band row r (source row by0 + r) at all? (outside the crop: the producer may skip the pixel work) */
static int isc_row_used(const struct isc *s, int r) { int y = s->by0 + r; return y >= s->cy && y < s->cy + s->ch; }
/* one source pixel of band row r; per row, pixels must come in increasing x (any x: outside the crop is ignored) */
static inline void isc_px(struct isc *s, int r, int x, int R, int G, int B)
{
    if (x < s->cx || x >= s->cx + s->cw) return;
    struct isc_hs *h = &s->hs[r];
    if (h->tx >= s->tw) return;
    h->s[0] += (uint32_t)R; h->s[1] += (uint32_t)G; h->s[2] += (uint32_t)B; h->n++;
    while (h->b == x + 1) {                                        /* target pixel tx is complete               */
        uint8_t *o = s->band + ((uint32_t)r * (uint32_t)s->tw + h->tx) * 3u; uint32_t n = h->n;
        o[0] = (uint8_t)((h->s[0] + n / 2) / n); o[1] = (uint8_t)((h->s[1] + n / 2) / n); o[2] = (uint8_t)((h->s[2] + n / 2) / n);
        if (++h->tx >= s->tw) return;
        h->b = isc__b(s, h->tx);
        if (isc__a(s, h->tx) > x) { h->s[0] = h->s[1] = h->s[2] = 0; h->n = 0; return; }   /* else enlarging: same pixel again */
    }
}
/* the next target row (tw x RGB) into out: 1, 0 after the last row, < 0 the producer's error */
static int isc_row(struct isc *s, uint8_t *out)
{
    if (s->ty >= s->th) return 0;
    while (s->sy < s->vb) {
        if (s->sy < s->by0 || s->sy >= s->by0 + s->bn) {
            int r = s->fill(s->ctx, s);
            if (r < 0) return r;
            if (r == 0) break;                                    /* source ended early: use what there is     */
            continue;
        }
        if (s->sy >= s->va) {
            const uint8_t *b = s->band + (uint32_t)(s->sy - s->by0) * (uint32_t)s->tw * 3u;
            for (int i = 0; i < s->tw * 3; i++) s->vacc[i] += b[i];
            s->vn++;
        }
        s->sy++;
    }
    uint32_t n = (uint32_t)s->vn;
    for (int i = 0; i < s->tw * 3; i++) out[i] = n ? (uint8_t)((s->vacc[i] + n / 2) / n) : 0;
    s->ty++;
    if (s->ty < s->th) {
        int a = isc__va(s, s->ty);
        if (a != s->va) { for (int i = 0; i < s->tw * 3; i++) s->vacc[i] = 0; s->vn = 0; }   /* else enlarging: same rows again */
        s->va = a; s->vb = isc__vb(s, s->ty);
    }
    return 1;
}
#endif
