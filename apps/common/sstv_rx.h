/* SSTV receiver for B-ICAT apps (house style: no libc / libm, no malloc, fixed buffers). 8 kHz audio in, RGB lines out.
 *   FM demodulator: mix with 1900 Hz (80-sample table, exact at 8 kHz), 25-tap low-pass, phase difference (own atan2).
 *   VIS: 5 ms power-weighted means of the frequency; leader 1900 / start 1200 / 8 bits 1100 (1) 1300 (0) / stop 1200, even parity;
 *        the leader also gives the tuning offset (up to +-150 Hz), which is taken off everything after it.
 *   Lines: each line's sync is searched near where it is expected; a least-squares line through the syncs found gives
 *        the line period and start (slant from a sender's clock error is corrected), and lines whose sync is lost in
 *        a fade are drawn at the predicted place (BI1BIF's sync-recovery idea); the line's phase follows the syncs found
 *        (1/4 of each residual), so small jumps in the audio's timing are absorbed in a few lines. 60 lines in a row
 *        without a sync end a picture (20 for a manual start that has not yet fitted 8 syncs): after a valid VIS the
 *        picture keeps its line count through fades, on the predicted timing (BI1BIF's Robot 36 idea, for every mode). AVT 90 has no line sync: its lines run from the VIS stop bit's trailing edge.
 *   Manual start (sstv_rx_start): a picture in a chosen mode from now, the first sync searched over a whole line.
 *   Modes (28, sstv24, 2026-12-08): Martin M1-M4, Scottie S1-S4 / DX, Robot 12 / 24 / 36 / 72 colour, Robot B/W 8 / 12 / 24,
 *        PD 50 / 90 / 120 / 160 / 180 / 240 / 290, Wraase SC2-180, Pasokon P3 / P5 / P7, AVT 90. Lines come out at the
 *        mode's own resolution (up to 800 x 616); 120 / 128-line modes are shown with each line twice, 160-pixel modes
 *        with each pixel twice (docs/rewrite/sstv24.md).
 * Timings: JL Barber N7CXI, "Proposal for SSTV mode specifications", Dayton SSTV forum, 20 May 2000 (Martin M1/M2,
 * Scottie S1/S2/DX, Robot 36/72, Wraase SC2-180, Pasokon P3/P5/P7, PD 50-290, VIS codes, BT.601 colour of Appendix B);
 * M. Bruchanov OK2MNM, "Image Communication on Short Waves" (sstv-handbook.com, 2025), tables 4.3-4.6 and chapter 5
 * (Martin M3/M4, Scottie S3/S4, Robot 12/24 colour, Robot B/W, AVT 90, their VIS codes). The code is ours.
 * Host tests: apps/sstv/test (mksstv.py, sstvhost.c, sstvtx.c, golden.sh).
 *   struct sstv_rx R;  sstv_rx_init(&R, line_cb, ctx);  sstv_rx_feed(&R, samples, n);   (line_cb(ctx, y, rgb, w, h))
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#ifndef SSTV_RX_H
#define SSTV_RX_H
#include <stdint.h>

#define SRX_FS     8000
#define SRX_RING   16384                     /* 2 s of demodulated frequency (one Scottie DX line + margin)        */
#define SRX_WMAX   800                       /* widest mode (PD 290)                                               */
#define SRX_NTAP   25

/* kinds: MARTIN = sync, porch, three colour scans each followed by sep (Martin G B R; Wraase SC2 and Pasokon R G B);
 * SCOTTIE = sep G sep B sync porch R; ROBOT36 = Y + one colour difference per line (R-Y even, B-Y odd);
 * ROBOT72 = Y, R-Y, B-Y every line; PD = Y0 R-Y B-Y Y1 per sync; BW = Y only; AVT = R G B with no line sync */
enum { SRX_MARTIN, SRX_SCOTTIE, SRX_ROBOT36, SRX_PD, SRX_ROBOT72, SRX_BW, SRX_AVT };
enum { SRX_GBR, SRX_RGB };
/* w: pixels per scan, h: picture lines sent (PD: rows, two per sync); xd / yd: each pixel / line shown that often.
 * sync / porch / scan / sep / p2 in ms; Robot colour scans are scan / 2; p2 = the Robot porch after the separator */
struct sstv_mode { const char *name; uint8_t vis, kind, ord, xd, yd; uint16_t w, h; float sync, porch, scan, sep, p2; };
static const struct sstv_mode SSTV_MODES[] = {
    /* 0-8: the nine modes of SSTV 0.4, same order (bit-compatible TX, apps/sstv/test/compat.sh)                     */
    { "Martin M1",  44, SRX_MARTIN,  SRX_GBR, 1, 1, 320, 256, 4.862f, 0.572f, 146.432f, 0.572f, 0 },
    { "Martin M2",  40, SRX_MARTIN,  SRX_GBR, 1, 1, 320, 256, 4.862f, 0.572f, 73.216f,  0.572f, 0 },
    { "Scottie S1", 60, SRX_SCOTTIE, SRX_GBR, 1, 1, 320, 256, 9.0f,   1.5f,   138.240f, 1.5f, 0 },
    { "Scottie S2", 56, SRX_SCOTTIE, SRX_GBR, 1, 1, 320, 256, 9.0f,   1.5f,   88.064f,  1.5f, 0 },
    { "Scottie DX", 76, SRX_SCOTTIE, SRX_GBR, 1, 1, 320, 256, 9.0f,   1.5f,   345.6f,   1.5f, 0 },
    { "Robot 36",    8, SRX_ROBOT36, 0,       1, 1, 320, 240, 9.0f,   3.0f,   88.0f,    4.5f, 1.5f },
    { "PD 90",      99, SRX_PD,      0,       1, 1, 320, 256, 20.0f,  2.08f,  170.240f, 0.0f, 0 },
    { "PD 120",     95, SRX_PD,      0,       1, 1, 640, 496, 20.0f,  2.08f,  121.6f,   0.0f, 0 },
    { "PD 180",     96, SRX_PD,      0,       1, 1, 640, 496, 20.0f,  2.08f,  183.04f,  0.0f, 0 },
    /* 9-: sstv24 (2026-12-08)                                                                                        */
    { "Martin M3",  36, SRX_MARTIN,  SRX_GBR, 1, 2, 320, 128, 4.862f, 0.572f, 146.432f, 0.572f, 0 },   /* OK2MNM t4.4 */
    { "Martin M4",  32, SRX_MARTIN,  SRX_GBR, 1, 2, 320, 128, 4.862f, 0.572f, 73.216f,  0.572f, 0 },
    { "Scottie S3", 52, SRX_SCOTTIE, SRX_GBR, 1, 2, 320, 128, 9.0f,   1.5f,   138.240f, 1.5f, 0 },     /* OK2MNM t4.5 */
    { "Scottie S4", 48, SRX_SCOTTIE, SRX_GBR, 1, 2, 320, 128, 9.0f,   1.5f,   88.064f,  1.5f, 0 },
    { "Robot 12",    0, SRX_ROBOT36, 0,       2, 2, 160, 120, 7.0f,   0.0f,   60.0f,    3.0f, 0 },     /* OK2MNM t4.3 */
    { "Robot 24",    4, SRX_ROBOT72, 0,       1, 2, 320, 120, 9.0f,   3.0f,   88.0f,    4.5f, 1.5f },
    { "Robot 72",   12, SRX_ROBOT72, 0,       1, 1, 320, 240, 9.0f,   3.0f,   138.0f,   4.5f, 1.5f },  /* Barber     */
    { "PD 50",      93, SRX_PD,      0,       1, 1, 320, 256, 20.0f,  2.08f,  91.52f,   0.0f, 0 },
    { "PD 160",     98, SRX_PD,      0,       1, 1, 512, 400, 20.0f,  2.08f,  195.584f, 0.0f, 0 },
    { "PD 240",     97, SRX_PD,      0,       1, 1, 640, 496, 20.0f,  2.08f,  244.48f,  0.0f, 0 },
    { "PD 290",     94, SRX_PD,      0,       1, 1, 800, 616, 20.0f,  2.08f,  228.8f,   0.0f, 0 },
    { "Wraase SC2-180", 55, SRX_MARTIN, SRX_RGB, 1, 1, 320, 256, 5.5225f, 0.5f, 235.0f, 0.0f, 0 },
    /* Pasokon: Langner's 4800 Hz clock: sync 25, porch 5, pixel 1 (P3), x1.5 (P5), x2 (P7) ticks; Barber rounds them */
    { "Pasokon P3", 113, SRX_MARTIN, SRX_RGB, 1, 1, 640, 496, 5.2083333f,  1.0416667f, 133.33333f, 1.0416667f, 0 },
    { "Pasokon P5", 114, SRX_MARTIN, SRX_RGB, 1, 1, 640, 496, 7.8125f,     1.5625f,    200.0f,     1.5625f, 0 },
    { "Pasokon P7", 115, SRX_MARTIN, SRX_RGB, 1, 1, 640, 496, 10.416667f,  2.0833333f, 266.66667f, 2.0833333f, 0 },
    { "Robot BW 8",   2, SRX_BW,     0,       2, 2, 160, 120, 7.0f,   0.0f,   60.0f,    0.0f, 0 },     /* OK2MNM ch5 */
    { "Robot BW 12",  6, SRX_BW,     0,       1, 2, 320, 120, 7.0f,   0.0f,   93.0f,    0.0f, 0 },
    { "Robot BW 24", 10, SRX_BW,     0,       1, 1, 320, 240, 7.0f,   0.0f,   93.0f,    0.0f, 0 },
    { "AVT 90",      68, SRX_AVT,    SRX_RGB, 1, 1, 256, 240, 0.0f,   0.0f,   125.0f,   0.0f, 0 },     /* OK2MNM t4.6 */
};
#define SRX_NMODES (int)(sizeof SSTV_MODES / sizeof SSTV_MODES[0])
/* AVT digital header after the VIS (OK2MNM 4.2.5): 32 frames, each a 1900 Hz mark and 16 bits (mode + count, then
 * inverted) at 102.4 Bd, 1600 Hz = 0, 2200 Hz = 1 */
#define SRX_AVT_BIT   (1000.0f / 102.4f)
#define SRX_AVT_HDR   (32.0f * 17.0f * SRX_AVT_BIT)

typedef void (*srx_line_fn)(void *ctx, int y, const uint8_t *rgb, int w, int h);
struct sstv_rx {
    /* demodulator */
    float ci[SRX_NTAP], cq[SRX_NTAP], h[SRX_NTAP]; int ti; float pi, pq; uint32_t nco;
    float off;                               /* tuning offset from the VIS leader, Hz                               */
    /* frequency ring, quantised: q = (f - 1000) / 1400 * 255 */
    uint8_t q[SRX_RING]; uint32_t n;         /* n = samples demodulated so far                                       */
    /* VIS: 10 ms means */
    float are, aim; int accn; float vh[128]; int vn, vlast;
    /* VIS bits: a narrow path at 1200 Hz (20-sample boxcar, ~400 Hz noise bandwidth); the noise pulls 1100 and 1300 to
     * 1200 alike, so the bits split at exactly 1200 Hz */
    float bi[20], bq[20], bsi, bsq, bpi, bpq, bre, bim, vb[128]; int bk;
    float bpw, vbp[128];                     /* narrow-path power per 5 ms: a 1200 / 1100 / 1300 Hz tone must be there */
    float vbs, vbo; uint32_t vbn; int vbc, vnp;   /* the best-scoring alignment of a run of passing checks        */
    /* leader coherence: a tone matches itself 5 ms later, 1.9 kHz-wide noise does not (noise alone sits at 1900 Hz) */
    float di[40], dq[40], cr, cc, cp, vcr[128], vcc[128], vcp[128]; int dk;
    /* picture */
    int state, mode, line, lines_out, miss, sync_n, acq, man;   /* man: started by hand (no VIS)              */
    float t0, T, Tn;                          /* first sync (samples), line period measured / nominal (samples)     */
    int nsync;                                /* syncs per picture (PD: one per two lines)                           */
    float after;                              /* samples of picture after a line's sync (Scottie: only R)           */
    double sk, sp, skk, skp; int nfit;        /* least squares p = a + b k over the syncs found                      */
    float ek[12], ep[12]; int ne;             /* the first syncs, kept for a robust first fit                        */
    float ph;                                 /* phase correction on top of the fit (follows small jumps in time)    */
    srx_line_fn cb; void *ctx;
    uint8_t rgb[SRX_WMAX * 3], ry[SRX_WMAX], by[SRX_WMAX], y0[SRX_WMAX], y1[SRX_WMAX];
};

static float srx__sin(float x)               /* any x: reduce to [-pi, pi], 7th order                               */
{
    const float PI = 3.14159265f, TP = 6.28318531f;
    while (x > PI) x -= TP;
    while (x < -PI) x += TP;
    if (x > PI / 2) x = PI - x; else if (x < -PI / 2) x = -PI - x;
    float x2 = x * x; return x * (1.f - x2 / 6.f * (1.f - x2 / 20.f * (1.f - x2 / 42.f)));
}
static float srx__atan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.f) return 0.f;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159265f - r;
    return y < 0 ? -r : r;
}
static float srx__cosn[80], srx__sinn[80], srx__cos12[20], srx__sin12[20];

static void sstv_rx_init(struct sstv_rx *r, srx_line_fn cb, void *ctx)
{
    uint8_t *b = (uint8_t *)r; for (uint32_t i = 0; i < sizeof *r; i++) b[i] = 0;
    r->cb = cb; r->ctx = ctx; r->vlast = -1;
    for (int i = 0; i < 80; i++) { float a = 6.28318531f * 19.f * (float)i / 80.f; srx__cosn[i] = srx__sin(a + 1.57079633f); srx__sinn[i] = srx__sin(a); }
    for (int i = 0; i < 20; i++) { float a = 6.28318531f * 3.f * (float)i / 20.f; srx__cos12[i] = srx__sin(a + 1.57079633f); srx__sin12[i] = srx__sin(a); }
    float fc = 950.f / SRX_FS, s = 0;        /* windowed sinc, Hamming                                              */
    for (int i = 0; i < SRX_NTAP; i++) {
        float m = (float)i - (SRX_NTAP - 1) / 2.f;
        float v = m == 0.f ? 2.f * fc : srx__sin(6.28318531f * fc * m) / (3.14159265f * m);
        v *= 0.54f - 0.46f * srx__sin(6.28318531f * (float)i / (SRX_NTAP - 1) + 1.57079633f);
        r->h[i] = v; s += v;
    }
    for (int i = 0; i < SRX_NTAP; i++) r->h[i] /= s;
}
static inline int srx__q(uint32_t n, const struct sstv_rx *r) { return r->q[n & (SRX_RING - 1)]; }
/* pixel value 0..255 from quantised frequency (1500 Hz black, 2300 Hz white) */
static inline int srx__v(float qmean)
{
    float f = 1000.f + qmean * (1400.f / 255.f);
    float v = (f - 1500.f) * (255.f / 800.f);
    return v < 0 ? 0 : v > 255 ? 255 : (int)(v + 0.5f);
}
/* one channel: w pixels from start sample p (float) over d samples. Each pixel is the mean of the demodulated
 * frequency over its own time span, partial samples at both ends weighted by their share (box integration): with
 * 640 / 800-pixel modes a pixel is only 1.5 - 2.3 samples long at 8 kHz */
static void srx__scan(const struct sstv_rx *r, float p, float d, int w, uint8_t *out, int stride)
{
    float step = d / (float)w;
    if (step < 1.f) step = 1.f;                                      /* never narrower than one sample            */
    for (int x = 0; x < w; x++) {
        float a = p + d * (float)x / (float)w, b = a + step;
        int ia = (int)a, ib = (int)b;
        float s;
        if (ia == ib) s = (float)srx__q((uint32_t)ia, r) * (b - a);
        else {
            s = (float)srx__q((uint32_t)ia, r) * ((float)(ia + 1) - a) + (float)srx__q((uint32_t)ib, r) * (b - (float)ib);
            for (int i = ia + 1; i < ib; i++) s += (float)srx__q((uint32_t)i, r);
        }
        out[x * stride] = (uint8_t)srx__v(s / (b - a));
    }
}
static uint8_t srx__clip(float v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)(v + 0.5f); }
static void srx__yuv(struct sstv_rx *r, const uint8_t *Y, int w)
{
    for (int x = 0; x < w; x++) {
        float y = Y[x], u = r->by[x], v = r->ry[x];
        float l = 1.164f * (y - 16.f); u -= 128.f; v -= 128.f;          /* BT.601 studio range, as MMSSTV sends */
        r->rgb[x * 3]     = srx__clip(l + 1.596f * v);
        r->rgb[x * 3 + 1] = srx__clip(l - 0.813f * v - 0.391f * u);
        r->rgb[x * 3 + 2] = srx__clip(l + 2.018f * u);
    }
}
static float srx__ms(float ms) { return ms * (SRX_FS / 1000.f); }
/* nominal sync period in ms */
static float srx__period(const struct sstv_mode *m)
{
    switch (m->kind) {
    case SRX_MARTIN: case SRX_AVT: return m->sync + m->porch + 3.f * (m->scan + m->sep);
    case SRX_SCOTTIE: return 2.f * m->sep + m->porch + m->sync + 3.f * m->scan;
    case SRX_ROBOT36: return m->sync + m->porch + m->scan + m->sep + m->p2 + m->scan / 2.f;
    case SRX_ROBOT72: return m->sync + m->porch + 2.f * m->scan + 2.f * (m->sep + m->p2);
    case SRX_BW:      return m->sync + m->porch + m->scan;
    default:          return m->sync + m->porch + 4.f * m->scan;
    }
}
static int srx__nsync(const struct sstv_mode *m) { return m->kind == SRX_PD ? m->h / 2 : m->h; }
static int sstv_out_w(int mode) { return SSTV_MODES[mode].w * SSTV_MODES[mode].xd; }
static int sstv_out_h(int mode) { return SSTV_MODES[mode].h * SSTV_MODES[mode].yd; }
/* the best sync start within +-win of e: the mean frequency over L samples is low (1200 Hz) and over the L/2 after it
 * at least porch level (clamped there: the picture's brightness must not move it). Means, not per-sample tests, so noise averages out; the trailing edge also separates
 * Martin's first sync from the VIS stop bit, which is the same 1200 Hz. found: the step is at least half the ideal */
static float srx__find_sync(const struct sstv_rx *r, float e, float len, float win, int *found)
{
    int a = (int)(e - win), b = (int)(e + win), L = (int)len, L2 = L / 2, bp = (int)e;
    if (a < 0) a = 0;
    int s1 = 0, s2 = 0; float best = -1e9f; const float q15 = (1500.f - 1000.f) * (255.f / 1400.f);
    for (int i = a; i < a + L; i++) s1 += srx__q((uint32_t)i, r);
    for (int i = a + L; i < a + L + L2; i++) s2 += srx__q((uint32_t)i, r);
    for (int p = a; p <= b; p++) {
        float af = (float)s2 / (float)L2; if (af > q15) af = q15;          /* bright picture must not pull it later */
        float sc = af - (float)s1 / (float)L;
        if (sc > best) { best = sc; bp = p; }
        int m = srx__q((uint32_t)(p + L), r);
        s1 += m - srx__q((uint32_t)p, r); s2 += srx__q((uint32_t)(p + L + L2), r) - m;
    }
    *found = best > 0.3f * (1500.f - 1200.f) * (255.f / 1400.f);         /* 0.3 of the 1200 -> 1500 Hz step (noise pulls the sync tone up) */
    return (float)bp;
}
/* a picture line out: pixels doubled (xd 2), the line given yd times */
static void srx__out(struct sstv_rx *r, int y, int h)
{
    const struct sstv_mode *m = &SSTV_MODES[r->mode];
    int w = m->w;
    if (m->xd == 2) for (int x = w - 1; x >= 0; x--) for (int c = 0; c < 3; c++) r->rgb[(2 * x + 1) * 3 + c] = r->rgb[2 * x * 3 + c] = r->rgb[x * 3 + c];
    int ow = w * m->xd, oh = h * m->yd;
    for (int i = 0; i < m->yd; i++) { int oy = y * m->yd + i; if (r->cb && y >= 0 && oy < oh) r->cb(r->ctx, oy, r->rgb, ow, oh); }
    r->lines_out++;
}
static void srx__grey(struct sstv_rx *r, const uint8_t *Y, int w) { for (int x = 0; x < w; x++) r->rgb[x * 3] = r->rgb[x * 3 + 1] = r->rgb[x * 3 + 2] = Y[x]; }
static void srx__end(struct sstv_rx *r)
{
    r->state = 0; r->vn = 0; r->off = 0; r->vlast = -1; r->acq = 0;
    if (r->cb) r->cb(r->ctx, -2, 0, sstv_out_w(r->mode), sstv_out_h(r->mode));
}
static void srx__decode_line(struct sstv_rx *r)
{
    const struct sstv_mode *m = &SSTV_MODES[r->mode];
    int k = r->line, found;
    float e = r->t0 + r->T * (float)k + r->ph, p;
    if (m->kind == SRX_AVT) p = e;                                   /* no line sync: the VIS edge and the clock     */
    else {
    float win = r->acq ? r->Tn * 0.5f : srx__ms(r->nfit >= 8 ? 3.f : 20.f);
    p = srx__find_sync(r, e, srx__ms(m->sync), win, &found);
    if (r->acq) { if (!found) { r->t0 += r->Tn; r->miss++; if (r->miss >= 20) srx__end(r); return; }   /* manual start: next line */
                  r->acq = 0; r->t0 = p - r->T * (float)k; e = p; }
    if (found && r->nfit >= 8 && (p - e > srx__ms(1.5f) || e - p > srx__ms(1.5f))) found = 0;   /* outlier: predict */
    if (found && r->nfit < 8) {                                      /* acquiring: collect, then a robust first fit */
        r->miss = 0; r->sync_n++;
        if (r->ne < 12) { r->ek[r->ne] = (float)k; r->ep[r->ne] = p; r->ne++; }
        r->t0 = p - r->T * (float)k;                                 /* follow the sync found meanwhile           */
        if (r->ne >= 8) {
            uint16_t in = (uint16_t)((1u << r->ne) - 1u); int nin = r->ne;
            for (;;) {                                               /* fit the inliers, drop the worst > 1.5 ms  */
                double n = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0;
                for (int i = 0; i < r->ne; i++) if (in >> i & 1) { n++; a1 += r->ek[i]; a2 += r->ep[i]; a3 += (double)r->ek[i] * r->ek[i]; a4 += (double)r->ek[i] * r->ep[i]; }
                double d = n * a3 - a1 * a1; if (d == 0) break;
                double b = (n * a4 - a1 * a2) / d, a = (a2 * a3 - a1 * a4) / d;
                int wi = -1; float wr = srx__ms(1.5f);
                for (int i = 0; i < r->ne; i++) if (in >> i & 1) { float rr = r->ep[i] - (float)(a + b * r->ek[i]); if (rr < 0) rr = -rr; if (rr > wr) { wr = rr; wi = i; } }
                if (wi < 0) {
                    if (b > r->Tn * 0.99f && b < r->Tn * 1.01f) {
                        r->T = (float)b; r->t0 = (float)a; r->ph = 0; r->nfit = (int)n; r->sk = a1; r->sp = a2; r->skk = a3; r->skp = a4;
                    } else r->ne = 0;                                /* inconsistent: start collecting again     */
                    break;
                }
                in &= (uint16_t)~(1u << wi);
                if (--nin < 5) { r->ne = 0; break; }
            }
        }
        if (r->nfit >= 8) p = r->t0 + r->T * (float)k + r->ph;
    } else if (found) {
        r->miss = 0; r->sync_n++;
        r->nfit++; r->sk += k; r->sp += p; r->skk += (double)k * k; r->skp += (double)k * p;
        double d = r->nfit * r->skk - r->sk * r->sk, b = (r->nfit * r->skp - r->sk * r->sp) / d, a = (r->sp * r->skk - r->sk * r->skp) / d;
        if (b > r->Tn * 0.99f && b < r->Tn * 1.01f) { r->T = (float)b; r->t0 = (float)a; }
        float fit = r->t0 + r->T * (float)k;                         /* the slope from all syncs (slant) ...      */
        r->ph += 0.25f * (p - (fit + r->ph));                        /* ... the phase follows the recent ones     */
        p = fit + r->ph;
    } else {
        r->miss++; p = e;
        if (r->nfit >= 8 && r->miss >= 8) { r->t0 += r->ph; r->ph = 0; r->nfit = 0; r->ne = 0; r->sk = r->sp = r->skk = r->skp = 0; }   /* lost: search wide again */
    }
    }
    float s = r->T / r->Tn;                                          /* sender clock: stretch every duration      */
    float sc = srx__ms(m->scan) * s;
    int h = m->h, w = m->w;
    uint8_t *o = r->rgb;
    switch (m->kind) {
    case SRX_MARTIN: case SRX_AVT: {                                 /* three colour scans after the sync        */
        float g = p + srx__ms(m->sync + m->porch) * s, st = sc + srx__ms(m->sep) * s;
        int c0 = m->ord == SRX_GBR ? 1 : 0, c1 = m->ord == SRX_GBR ? 2 : 1, c2 = m->ord == SRX_GBR ? 0 : 2;
        srx__scan(r, g, sc, w, o + c0, 3); srx__scan(r, g + st, sc, w, o + c1, 3); srx__scan(r, g + 2.f * st, sc, w, o + c2, 3);
        srx__out(r, k, h); break; }
    case SRX_SCOTTIE: {
        srx__scan(r, p - 2.f * sc - srx__ms(m->sep) * s, sc, w, o + 1, 3);
        srx__scan(r, p - sc, sc, w, o + 2, 3);
        srx__scan(r, p + srx__ms(m->sync + m->porch) * s, sc, w, o, 3);
        srx__out(r, k, h); break; }
    case SRX_ROBOT36: {                                              /* R-Y on even lines, B-Y on odd: a pair    */
        float yp = p + srx__ms(m->sync + m->porch) * s, cp = yp + sc + srx__ms(m->sep + m->p2) * s;
        if (k & 1) {
            srx__scan(r, cp, srx__ms(m->scan / 2.f) * s, w, r->by, 1);
            srx__scan(r, yp, sc, w, r->y1, 1);
            srx__yuv(r, r->y0, w); srx__out(r, k - 1, h);
            srx__yuv(r, r->y1, w); srx__out(r, k, h);
        } else { srx__scan(r, cp, srx__ms(m->scan / 2.f) * s, w, r->ry, 1); srx__scan(r, yp, sc, w, r->y0, 1); }
        break; }
    case SRX_ROBOT72: {                                              /* Y, R-Y, B-Y on every line                */
        float yp = p + srx__ms(m->sync + m->porch) * s, cs = srx__ms(m->scan / 2.f) * s, gap = srx__ms(m->sep + m->p2) * s;
        float rp = yp + sc + gap, bp = rp + cs + gap;
        srx__scan(r, yp, sc, w, r->y0, 1); srx__scan(r, rp, cs, w, r->ry, 1); srx__scan(r, bp, cs, w, r->by, 1);
        srx__yuv(r, r->y0, w); srx__out(r, k, h); break; }
    case SRX_BW: {
        srx__scan(r, p + srx__ms(m->sync + m->porch) * s, sc, w, r->y0, 1); srx__grey(r, r->y0, w); srx__out(r, k, h); break; }
    default: {                                                       /* PD: Y0, R-Y, B-Y, Y1 after one sync       */
        float yp = p + srx__ms(m->sync + m->porch) * s;
        srx__scan(r, yp + sc, sc, w, r->ry, 1); srx__scan(r, yp + 2.f * sc, sc, w, r->by, 1);
        srx__scan(r, yp, sc, w, r->y0, 1); srx__yuv(r, r->y0, w); srx__out(r, 2 * k, h);
        srx__scan(r, yp + 3.f * sc, sc, w, r->y0, 1); srx__yuv(r, r->y0, w); srx__out(r, 2 * k + 1, h);
        break; }
    }
    r->line++;
    if (r->line >= r->nsync || r->miss >= (r->sync_n >= 8 || !r->man ? 60 : 20)) srx__end(r);   /* after a VIS: through 60 lines of fade */
}
/* a picture in mode i starts at sample t (the end of the VIS, or now for a manual start) */
static void srx__begin(struct sstv_rx *r, int i, float t, int manual)
{
    const struct sstv_mode *m = &SSTV_MODES[i];
    r->mode = i; r->state = 1; r->line = 0; r->lines_out = 0; r->miss = 0; r->sync_n = 0; r->acq = manual && m->kind != SRX_AVT; r->man = manual;
    r->nfit = 0; r->ne = 0; r->ph = 0; r->sk = r->sp = r->skk = r->skp = 0;
    r->Tn = r->T = srx__ms(srx__period(m));
    r->nsync = srx__nsync(m);
    r->after = m->kind == SRX_SCOTTIE ? srx__ms(m->sync + m->porch + m->scan) : r->Tn;
    if (manual) r->t0 = t + (m->kind == SRX_AVT ? 0.f : 0.5f * r->Tn);   /* the first sync: anywhere in the next line */
    else if (m->kind == SRX_AVT) { r->t0 = t; r->acq = 2; }          /* the stop bit's edge: once 60 ms more are in */
    else r->t0 = t + (m->kind == SRX_SCOTTIE ? srx__ms(m->sync + 2.f * m->sep + 2.f * m->scan) : 0.f);
    if (r->cb) r->cb(r->ctx, -1, 0, sstv_out_w(i), sstv_out_h(i));
}
/* manual start (no VIS heard): a picture in mode i from now; mode < 0 stops a picture being received */
static void sstv_rx_start(struct sstv_rx *r, int i)
{
    if (r->state) srx__end(r);
    if (i >= 0 && i < SRX_NMODES) { r->off = 0; srx__begin(r, i, (float)r->n, 1); }
}
/* VIS over the last 123 5-ms means: break 1..2, leader2 3..62, start 63..68, bit b at 69 + 6b .. 74 + 6b, stop
 * 117..122. Each bit is the mean of its middle 20 ms (checked every 5 ms, so one or two alignments have that inside
 * the bit). The wide path's tones are pulled toward 1900 Hz by noise, so break / start / stop / bits come from the
 * narrow 1200 Hz path; the 10 ms break between the leaders must be there too (noise alone does not make one), the
 * narrow path must carry power in the start / stop / data bits, and a code counts when checks pass at two or more
 * alignments in a row; of those the one with the clearest bits is taken */
static float srx__m4(const float *v) { return (v[1] + v[2] + v[3] + v[4]) * 0.25f; }
static void srx__vis_fail(struct sstv_rx *r);
static void srx__vis(struct sstv_rx *r)
{
    const float *v = r->vh + r->vn - 123, *w = r->vb + r->vn - 123;
    float L = 0; for (int i = 13; i < 55; i++) L += v[i];
    L /= 42.f;
    for (int i = 13; i < 55; i++) if (v[i] < L - 250.f || v[i] > L + 250.f) { srx__vis_fail(r); return; }
    float off = L - 1900.f;
    if (off < -150.f || off > 150.f) { srx__vis_fail(r); return; }
    {   const float *a = r->vcr + r->vn - 123, *b = r->vcc + r->vn - 123, *c = r->vcp + r->vn - 123;
        float x = 0, y = 0, pw = 0; for (int i = 13; i < 55; i++) { x += a[i]; y += b[i]; pw += c[i]; }
        if (pw <= 0.f || x * x + y * y < 0.0625f * pw * pw) { srx__vis_fail(r); return; } }   /* coherence < 0.25   */
    int brk = 0; for (int i = 0; i < 4; i++) if (w[i] - off > 1100.f && w[i] - off < 1300.f) brk = 1;
    if (!brk) { srx__vis_fail(r); return; }
    float st = srx__m4(w + 63) - off, sp = srx__m4(w + 117) - off;
    if (st < 1120.f || st > 1280.f || sp < 1120.f || sp > 1280.f) { srx__vis_fail(r); return; }
    {   /* the narrow path also reads ~1200 Hz when there is no tone in it at all (noise alone is centred there): the
         * start / stop bits and every data bit must carry clearly more power in it than the leader (1900 Hz, outside
         * it) did. Without this a window that lies partly on the leader passed in noise (+80 Hz, 10 dB: "PD 120") */
        const float *pw = r->vbp + r->vn - 123; float pl = 0; for (int i = 13; i < 55; i++) pl += pw[i];
        pl *= 2.f / 42.f;                                            /* twice the leader's level                 */
        if (srx__m4(pw + 63) < 1.5f * pl || srx__m4(pw + 117) < 1.5f * pl) { srx__vis_fail(r); return; }
        for (int b = 0; b < 8; b++) if (srx__m4(pw + 69 + 6 * b) < pl) { srx__vis_fail(r); return; } }
    int code = 0, par = 0; float score = 0;
    for (int b = 0; b < 8; b++) {
        float f = srx__m4(w + 69 + 6 * b) - off; int bit = f < 1200.f;
        score += f < 1200.f ? 1200.f - f : f - 1200.f;             /* how clearly each bit is 1100 or 1300     */
        if (b < 7) { code |= bit << b; par ^= bit; } else if (bit != par) { srx__vis_fail(r); return; }
    }
    score -= (st < 1200.f ? 1200.f - st : st - 1200.f) + (sp < 1200.f ? 1200.f - sp : sp - 1200.f);
    /* a code passes at several 5 ms alignments in a row; the one where the bits are clearest wins (a window 20 ms
     * early still passed with means over 4 blocks: Scottie S4 read as PD 180 at +80 Hz, 10 dB) */
    if (score > r->vbs || r->vnp == 0) { r->vbs = score; r->vbc = code; r->vbn = r->n; r->vbo = off; }
    if (++r->vnp >= 6) srx__vis_fail(r);
}
static void srx__vis_fail(struct sstv_rx *r)             /* the check failed (or six passed): take the best of the run */
{
    int n = r->vnp, code = r->vbc; r->vnp = 0; r->vlast = -1;
    if (n < 2) return;                                   /* a code counts when it passed at two alignments at least */
    for (int i = 0; i < SRX_NMODES; i++) if (SSTV_MODES[i].vis == code) { r->off = r->vbo; srx__begin(r, i, (float)r->vbn, 0); return; }
}
static void sstv_rx_feed(struct sstv_rx *r, const int16_t *x, int n)
{
    for (int i = 0; i < n; i++) {
        float s = (float)x[i] * (1.f / 32768.f);
        int k = (int)r->nco; r->nco = (uint32_t)(k == 79 ? 0 : k + 1);
        r->ci[r->ti] = s * srx__cosn[k]; r->cq[r->ti] = -s * srx__sinn[k];
        float I = 0, Q = 0;
        for (int j = 0, t = r->ti; j < SRX_NTAP; j++) { I += r->h[j] * r->ci[t]; Q += r->h[j] * r->cq[t]; t = t ? t - 1 : SRX_NTAP - 1; }
        r->ti = r->ti == SRX_NTAP - 1 ? 0 : r->ti + 1;
        float re = I * r->pi + Q * r->pq, im = Q * r->pi - I * r->pq; r->pi = I; r->pq = Q;
        float f = 1900.f + srx__atan2(im, re) * (SRX_FS / 6.28318531f) - r->off;
        float qv = (f - 1000.f) * (255.f / 1400.f);
        r->q[r->n & (SRX_RING - 1)] = (uint8_t)(qv < 0 ? 0 : qv > 255 ? 255 : (int)qv);
        r->n++;
        if (r->state == 0) {
            {   int j = r->bk; float a = s * srx__cos12[j], b = -s * srx__sin12[j];     /* the narrow 1200 Hz path */
                r->bsi += a - r->bi[j]; r->bsq += b - r->bq[j]; r->bi[j] = a; r->bq[j] = b; r->bk = j == 19 ? 0 : j + 1;
                r->bre += r->bsi * r->bpi + r->bsq * r->bpq; r->bim += r->bsq * r->bpi - r->bsi * r->bpq;
                r->bpi = r->bsi; r->bpq = r->bsq; r->bpw += r->bsi * r->bsi + r->bsq * r->bsq; }
            r->are += re; r->aim += im;                                  /* power-weighted mean frequency per 5 ms  */
            {   int j = r->dk; float oi = r->di[j], oq = r->dq[j];       /* z * conj(z 40 samples ago), |z|^2       */
                r->cr += I * oi + Q * oq; r->cc += Q * oi - I * oq; r->cp += I * I + Q * Q;
                r->di[j] = I; r->dq[j] = Q; r->dk = j == 39 ? 0 : j + 1; }
            if (++r->accn == 40) {
                if (r->vn == 128) { for (int j = 0; j < 127; j++) { r->vh[j] = r->vh[j + 1]; r->vb[j] = r->vb[j + 1]; r->vbp[j] = r->vbp[j + 1];
                                    r->vcr[j] = r->vcr[j + 1]; r->vcc[j] = r->vcc[j + 1]; r->vcp[j] = r->vcp[j + 1]; } r->vn = 127; }
                r->vcr[r->vn] = r->cr; r->vcc[r->vn] = r->cc; r->vcp[r->vn] = r->cp; r->cr = r->cc = r->cp = 0;
                r->vbp[r->vn] = r->bpw; r->bpw = 0;
                r->vb[r->vn] = 1200.f + srx__atan2(r->bim, r->bre) * (SRX_FS / 6.28318531f); r->bre = r->bim = 0;
                r->vh[r->vn++] = 1900.f + srx__atan2(r->aim, r->are) * (SRX_FS / 6.28318531f); r->are = r->aim = 0; r->accn = 0;
                if (r->vn >= 123) srx__vis(r);
            }
        } else if (r->acq == 2) {                                        /* AVT: the VIS stop bit's trailing edge    */
            if ((float)r->n > r->t0 + srx__ms(60.f)) {                   /* (the 1900 Hz header mark follows it)     */
                int f; float e = srx__find_sync(r, r->t0 - srx__ms(30.f), srx__ms(30.f), srx__ms(20.f), &f);
                r->t0 = e + srx__ms(30.f + SRX_AVT_HDR); r->acq = 0;
            }
        } else {
            const struct sstv_mode *m = &SSTV_MODES[r->mode];
            float need = r->t0 + r->T * (float)r->line + r->after * (r->T / r->Tn) + srx__ms(25.f + 1.5f * m->sync) + (r->acq ? 0.5f * r->Tn : 0.f);
            if ((float)r->n > need) srx__decode_line(r);
        }
    }
}
#endif
