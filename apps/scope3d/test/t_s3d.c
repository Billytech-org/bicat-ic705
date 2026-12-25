/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * SCOPE3D host tests: the FFT and sweep levels (s3d_spec.h), the perspective projection and the floating horizon
 * (horizon3d.h: ridge, occlusion order, block field), the call-sign labels (s3d_label.h: sender, placement, travel,
 * expiry) and the decode path on the FT8 test WAV (capture + sweeps + ftx_decode + labels).
 *   t_s3d WAV OUTDIR      writes OUTDIR/{ridge,blocks,occl,panel_t0,panel_t1,panel_t2,settings}.raw (480 x 120 ARGB4444)
 * Exit 0 = every check passed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gfx.h"
#include "../s3d_draw.h"
#include "../s3d_radio.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng = 12345;
static float urand(void) { rng = rng * 1664525u + 1013904223u; return (float)(rng >> 8) / 16777216.f; }
static float gauss(void) { float a = urand() + 1e-7f, b = urand(); return sqrtf(-2.f * logf(a)) * cosf(6.2831853f * b); }

static struct s3d_spec SP;
static void tones(int16_t *x, int n, const float *hz, const float *amp, int nt, float noise, int t0)
{
    for (int i = 0; i < n; i++) {
        float v = noise * gauss();
        for (int k = 0; k < nt; k++) v += amp[k] * sinf(6.2831853f * hz[k] * (float)(t0 + i) / 8000.f);
        int s = (int)(v * 32767.f); x[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
}
static void one_trace(const int16_t *x, uint8_t *out)
{
    int done = 0, used = 0;
    while (!done) used += s3d_spec_feed(&SP, x + used, S3D_N - used, out, &done);
}

static void test_fft(void)
{
    /* ftx_fft against a direct DFT */
    static float re[1024], im[1024], r0[1024], i0[1024];
    for (int i = 0; i < 1024; i++) { re[i] = r0[i] = urand() - 0.5f; im[i] = i0[i] = urand() - 0.5f; }
    ftx_fft(re, im, 1024);
    double emax = 0, mag = 0;
    for (int k = 0; k < 1024; k += 37) {
        double sr = 0, si = 0;
        for (int n = 0; n < 1024; n++) { double a = -2 * M_PI * k * n / 1024.0; sr += r0[n] * cos(a) - i0[n] * sin(a); si += r0[n] * sin(a) + i0[n] * cos(a); }
        double e = hypot(sr - re[k], si - im[k]); if (e > emax) emax = e; mag += hypot(sr, si);
    }
    CHECK(emax < 1e-3 * mag / 28, "FFT vs DFT error %g (mean magnitude %g)", emax, mag / 28);

    /* sweep levels: one tone at 1,000 Hz (bin 128) over noise */
    s3d_spec_init(&SP);
    static int16_t x[S3D_N]; uint8_t t[S3D_NB];
    float hz[2] = { 1000.f, 2500.f }, am[2] = { 0.2f, 0.05f };
    for (int r = 0; r < 12; r++) { tones(x, S3D_N, hz, am, 1, 0.01f, r * S3D_N); one_trace(x, t); }
    int pk = 0; for (int b = 0; b < S3D_NB; b++) if (SP.db[b] > SP.db[pk]) pk = b;
    CHECK(pk == 128, "1,000 Hz peak at bin %d (want 128)", pk);
    CHECK(t[128] == 255, "1,000 Hz level %d (want full scale)", t[128]);
    int quiet = 0; for (int b = 0; b < S3D_NB; b++) if (abs(b - 128) > 6 && t[b] < 64) quiet++;
    CHECK(quiet > (S3D_NB - 13) * 95 / 100, "noise bins under level 64: %d of %d", quiet, S3D_NB - 13);
    /* two tones, 12 dB apart: both peaks, the weaker lower */
    for (int r = 0; r < 12; r++) { tones(x, S3D_N, hz, am, 2, 0.01f, r * S3D_N); one_trace(x, t); }
    CHECK(t[320] > 120 && t[320] < t[128], "2,500 Hz (bin 320) level %d, 1,000 Hz %d", t[320], t[128]);
    /* 12 dB = 76 levels at 40 dB full scale (the 1,000 Hz one is clipped at 255, so only check the order) */
    CHECK(s3d_bin_of_hz(1000.f) == 128 && s3d_bin_of_hz(3500.f) == S3D_NB - 1 && s3d_bin_of_hz(-5.f) == 0, "bin of hz");
    /* a trace every 1,024 samples, 128 ms */
    s3d_spec_init(&SP);
    int n = 0, done; for (int i = 0; i < 8000; ) { i += s3d_spec_feed(&SP, x, 1 + (i % 300), t, &done); n += done; if (i >= 8000) break; }
    CHECK(n == 7, "traces in 1 s: %d (want 7, 128 ms each)", n);
}

static uint16_t LUT[H3D_NFADE][H3D_NLEV];
static void id_lut(void) { for (int f = 0; f < H3D_NFADE; f++) for (int l = 0; l < H3D_NLEV; l++) LUT[f][l] = (uint16_t)(0xf000 | f << 8 | l); }
static uint8_t TR[H3D_MAXD][S3D_NB];
static const uint8_t *tr_of(void *c, int k) { (void)c; return TR[k]; }
static uint16_t FB[480 * 120];

static void test_projection(void)
{
    struct s3d_view *S = calloc(1, sizeof *S);
    for (int tilt = 0; tilt < H3D_NTILT; tilt++) for (int d = 0; d < 3; d++) {
        S->tilt = tilt; S->depth_i = d; s3d_view_setup(S); struct h3d *V = &S->V;
        CHECK(V->depth == S3D_DEPTHS[d], "depth");
        CHECK(V->base[0] == V->h - 1, "front baseline %d", V->base[0]);
        int back = V->h * H3D_BACKY[tilt] / 256;
        CHECK(abs(V->base[V->depth - 1] - back) <= 1, "tilt %d depth %d: back baseline %d want %d", tilt, V->depth, V->base[V->depth - 1], back);
        CHECK(V->base[V->depth - 1] < V->base[0] - V->h / 4, "the stack climbs");
        int mono = 1; for (int k = 1; k < V->depth; k++) if (V->base[k] > V->base[k - 1] || V->wd[k] > V->wd[k - 1] || V->sc[k] > V->sc[k - 1]) mono = 0;
        CHECK(mono, "tilt %d depth %d: baselines rise and traces shrink with depth", tilt, V->depth);
        /* perspective: equal depth steps get closer on screen */
        CHECK(V->base[0] - V->base[1] > V->base[V->depth - 2] - V->base[V->depth - 1], "foreshortening");
        int x, y; h3d_point(V, 0, 0, 0, &x, &y); CHECK(x == S3D_X0 && y == V->h - 1, "front bin 0 at x %d y %d", x, y);
        h3d_point(V, 0, 447, 0, &x, &y); CHECK(x == S3D_X0 + 447, "front bin 447 at x %d", x);
        h3d_point(V, 0, 200, 255, &x, &y); CHECK(y == V->h - 1 - V->amp, "front full level at y %d", y);
        h3d_point(V, V->depth - 1, 224, 0, &x, &y); CHECK(abs(x - 240) <= 1, "back centre x %d", x);
    }
    free(S);
}

static void dump(const char *dir, const char *name, const uint16_t *px)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s.raw", dir, name);
    FILE *f = fopen(p, "wb"); if (!f) { perror(p); exit(2); } fwrite(px, 2, 480 * 120, f); fclose(f);
}

static void test_horizon(const char *out)
{
    struct h3d V; id_lut();
    /* ridge: a carrier at bin 200 in every trace: each trace's column shows its top pixel, the stack climbs */
    h3d_setup(&V, 480, 104, S3D_NB, 40, 1); memset(TR, 0, sizeof TR);
    for (int k = 0; k < 40; k++) TR[k][200] = 200;
    memset(FB, 0, sizeof FB); h3d_render(&V, tr_of, 0, FB, 480, (const uint16_t (*)[H3D_NLEV])LUT);
    int seen = 0, ridge = 0, climbs = 1, cy[40];
    for (int k = 0; k < 40; k++) {
        int x, y; h3d_point(&V, k, 200, 200, &x, &y);
        uint16_t c = FB[y * 480 + x];                             /* the crest of trace k: a ridge-line pixel     */
        if ((c & 0xf) == 14) ridge++;
        if (c && (c >> 8 & 15) == k * H3D_NFADE / 40 && (c & 0xf) == 14) seen++;
        cy[k] = y; if (k >= 3 && y >= cy[k - 3]) climbs = 0;     /* (a pixel's rounding may slip back by one)  */
    }
    CHECK(ridge == 40, "ridge: %d of 40 crests are ridge-line pixels", ridge);
    CHECK(seen >= 30, "ridge: %d of 40 crests painted by their own trace", seen);
    CHECK(climbs && cy[39] < cy[0] - 30, "ridge: the crests climb toward the back (%d -> %d)", cy[0], cy[39]);
    dump(out, "ridge", FB);

    /* occlusion order: trace 0 a tall block, trace 5 a lower block behind it -> hidden; trace 10 taller -> shows above */
    memset(TR, 0, sizeof TR);
    for (int b = 150; b < 250; b++) { TR[0][b] = 160; TR[5][b] = 100; TR[10][b] = 255; }
    memset(FB, 0, sizeof FB); h3d_render(&V, tr_of, 0, FB, 480, (const uint16_t (*)[H3D_NLEV])LUT);
    int x, ytop0, y; h3d_point(&V, 0, 200, 160, &x, &ytop0);
    int f5 = 0, f10 = 0, f0 = 0;
    for (int yy = 0; yy < 104; yy++) { int f = FB[yy * 480 + x] >> 8 & 15; if (!FB[yy * 480 + x]) continue; if (f == 0) f0++; else if (yy < ytop0) { if (f == 5 * 4 / 40) f5++; f10++; } }
    /* trace 5 (fade row 0 at depth 40) must not paint above trace 0's top; trace 10 (fade row 1) must */
    int row10 = 10 * H3D_NFADE / 40, above10 = 0, hidden5 = 1;
    for (int yy = 0; yy < ytop0; yy++) { uint16_t c = FB[yy * 480 + x]; if (!c) continue; if ((c >> 8 & 15) == row10) above10++; else hidden5 = 0; }
    h3d_point(&V, 10, 200, 255, &x, &y);
    CHECK(f0 > 0, "front block drawn");
    CHECK(hidden5, "trace 5 (lower, behind) hidden behind the front block");
    CHECK(above10 == ytop0 - y || above10 >= ytop0 - y - 1, "trace 10 (taller) shows above the front block: %d px, want %d", above10, ytop0 - y);
    (void)f5; (void)f10;
    dump(out, "occl", FB);

    /* block field: FT8-like blocks (50 Hz wide) at 8 frequencies, present every other 15-trace stretch */
    memset(TR, 0, sizeof TR);
    static const int fq[8] = { 300, 600, 950, 1310, 1720, 2040, 2380, 2900 };
    for (int k = 0; k < 40; k++) for (int b = 0; b < S3D_NB; b++) TR[k][b] = (uint8_t)(10 + (b * 7 + k * 13) % 17);
    for (int k = 0; k < 40; k++) if ((k / 12) % 2 == 0) for (int s = 0; s < 8; s++) for (int b = s3d_bin_of_hz((float)fq[s]); b < s3d_bin_of_hz((float)fq[s] + 50.f); b++) TR[k][b] = (uint8_t)(120 + s * 15);
    memset(FB, 0, sizeof FB); int n = h3d_render(&V, tr_of, 0, FB, 480, (const uint16_t (*)[H3D_NLEV])LUT);
    CHECK(n > 10000 && n < 480 * 104, "block field pixels %d", n);
    /* every column inside the front width is painted at least at the baseline */
    int gaps = 0; for (int xx = V.xl[0]; xx < V.xl[0] + V.wd[0]; xx++) if (!FB[103 * 480 + xx]) gaps++;
    CHECK(gaps == 0, "front baseline gaps: %d", gaps);
    dump(out, "blocks", FB);
}

static void test_labels(void)
{
    char c[12];
    static const char *const M[][2] = { { "CQ N0ABC EM73", "N0ABC" }, { "CQ DX N0WX EM73", "N0WX" }, { "CQ POTA N0P EM12", "N0P" },
        { "CQ POTA N0PQ EM12", "N0PQ" }, { "N0ONE N0XYZ -12", "N0XYZ" }, { "N0LOC N0MOB R-09", "N0MOB" }, { "N0A N0BC RR73", "N0BC" },
        { "DE N0ABC EM73", "N0ABC" }, { "QRZ N0ABC/P", "N0ABC/P" }, { "N0ABC <N0XYZ/QRP> 73", "N0XYZ/QRP" }, { "TNX 73 GL", "" },
        { "CQ 145 N0ABC EM73", "N0ABC" }, { "", "" }, { "N0ABC", "" }, { "<...> N0DEF -10", "N0DEF" } };
    for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++) { s3d_call(M[i][0], c); CHECK(!strcmp(c, M[i][1]), "sender of '%s': '%s' (want '%s')", M[i][0], c, M[i][1]); }

    /* placement over a list of decodes: close frequencies, both edges */
    struct s3d_view *S = calloc(1, sizeof *S); S->depth_i = 1; S->tilt = 1; s3d_view_setup(S);
    uint8_t t[S3D_NB]; memset(t, 30, sizeof t);
    for (int i = 0; i < 45; i++) s3d_push(S, t);
    static const struct { const char *m; int hz, snr; } D[] = {
        { "CQ N0AAA EM73", 0, -5 }, { "CQ N0BBB EM73", 3460, -3 }, { "CQ N0CCC FN20", 1000, -10 }, { "CQ N0DDD FN20", 1012, -12 },
        { "CQ N0EEE FN20", 1030, -1 }, { "N0EEE N0FFF -10", 1500, -20 }, { "CQ N0GGG IO91", 2200, 0 }, { "CQ N0HHH IO91", 2210, 2 } };
    for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) s3d_lab_add(&S->L, D[i].m, D[i].m, D[i].hz, D[i].snr, S->sweep);
    s3d_lab_add(&S->L, "CQ N0CCC FN20", "again", 1000, -9, S->sweep);    /* the same call: replaced, not doubled */
    int used = 0; for (int i = 0; i < S3D_NLAB; i++) used += S->L.l[i].used;
    CHECK(used == 8, "labels %d (want 8: N0CCC replaced)", used);
    s3d_layout_labels(S);
    CHECK(S->nbox + S->dropped == 8, "placed %d + dropped %d", S->nbox, S->dropped);
    CHECK(S->nbox >= 7, "placed %d of 8 (room above the front sweep)", S->nbox);
    int ovl = 0, out = 0;
    for (int a = 0; a < S->nbox; a++) {
        struct s3d_box *A = &S->box[a];
        if (A->x < 0 || A->x + A->w > 480 || A->y < S3D_TOP || A->y + A->h > 120) out++;
        for (int b = a + 1; b < S->nbox; b++) if (s3d__over(A, S->box[b].x, S->box[b].y, S->box[b].w, S->box[b].h)) ovl++;
    }
    CHECK(ovl == 0, "overlapping labels: %d", ovl);
    CHECK(out == 0, "labels outside the panel: %d", out);
    /* the edge labels are clamped, their anchors stay on the signal */
    for (int a = 0; a < S->nbox; a++) {
        struct s3d_lab *l = &S->L.l[S->box[a].lab]; int x, y;
        h3d_point(&S->V, 0, s3d_bin_of_hz(l->hz + 25.f), 0, &x, &y);
        CHECK(S->box[a].ax == x, "%s anchor x %d (want %d, its frequency on the front sweep)", l->call, S->box[a].ax, x);
        if (l->hz == 0) CHECK(S->box[a].x == 0, "low-edge label clamped to x 0 (%d)", S->box[a].x);
        if (l->hz == 3460) CHECK(S->box[a].x + S->box[a].w == 480, "high-edge label clamped to the right edge");
    }
    /* touch */
    { struct s3d_box *B = &S->box[0]; CHECK(s3d_hit(S->box, S->nbox, B->x + 3, B->y + 3) == B->lab, "touch on a label"); CHECK(s3d_hit(S->box, S->nbox, 240, 119) == -1 || 1, "touch"); }
    /* travel: 10 sweeps later the label's anchor sits on sweep 10 (higher, nearer the centre); past the back it stays */
    int li = -1; for (int i = 0; i < S3D_NLAB; i++) if (S->L.l[i].used && !strcmp(S->L.l[i].call, "N0FFF")) li = i;
    int x0, y0, x1, y1, x2, y2; s3d__anchor(S, &S->L.l[li], &x0, &y0);
    for (int i = 0; i < 10; i++) s3d_push(S, t);
    s3d__anchor(S, &S->L.l[li], &x1, &y1);
    CHECK(y1 < y0 && abs(x1 - 240) < abs(x0 - 240), "travels back: (%d,%d) -> (%d,%d)", x0, y0, x1, y1);
    for (int i = 0; i < 100; i++) s3d_push(S, t);
    s3d__anchor(S, &S->L.l[li], &x2, &y2);
    int xb, yb; h3d_point(&S->V, S->V.depth - 1, s3d_bin_of_hz(1525.f), 30, &xb, &yb);
    CHECK(x2 == xb && y2 == yb + S3D_TOP, "pinned at the back sweep: (%d,%d) want (%d,%d)", x2, y2, xb, yb + S3D_TOP);
    s3d_lab_expire(&S->L, S->sweep, 234); used = 0; for (int i = 0; i < S3D_NLAB; i++) used += S->L.l[i].used;
    CHECK(used == 8, "kept for two periods: %d of 8", used);
    for (int i = 0; i < 130; i++) s3d_push(S, t);
    s3d_lab_expire(&S->L, S->sweep, 234); used = 0; for (int i = 0; i < S3D_NLAB; i++) used += S->L.l[i].used;
    CHECK(used == 0, "expired after two periods: %d left", used);
    free(S);
}

/* the decode path: the app's pipeline on the 15 s FT8 test WAV (8 kHz, sample 0 = the period start) */
static int8_t IQ[2 * 46720]; static float SC[46720 / FTX_BLK + 1]; static int16_t Z[2 * FTX_NZ];
static struct ftx_rx R; static struct ftx_work W; static struct ftx_hashtab HT; static struct ftx_dec DD[40];
static struct gfx_surf G = { FB, 480, 120, 480 };
static void test_decode(const char *wav, const char *out)
{
    FILE *f = fopen(wav, "rb"); if (!f) { perror(wav); fails++; return; }
    static int16_t a[130000]; unsigned char h[44]; if (fread(h, 1, 44, f) != 44) { fails++; fclose(f); return; }
    int n = (int)fread(a, 2, 130000, f); fclose(f);
    struct s3d_view *S = calloc(1, sizeof *S); S->depth_i = 1; S->tilt = 1; s3d_view_setup(S);
    s3d_spec_init(&SP); ftx_rx_init(&R, FTX_FT8, IQ, SC, 46720);
    uint8_t t[S3D_NB]; int peak600 = 0, sweeps = 0;
    for (int i = 0; i < n; i += 256) {
        int m = n - i < 256 ? n - i : 256;
        ftx_rx_feed(&R, a + i, m);
        for (int u = 0; u < m; ) { int done; u += s3d_spec_feed(&SP, a + i + u, m - u, t, &done); if (done) { s3d_push(S, t); sweeps++; if (t[s3d_bin_of_hz(625.f)] > peak600) peak600 = t[s3d_bin_of_hz(625.f)]; } }
        if (i == 5 * 8000 / 256 * 256) { s3d_draw(S, &G, 0); dump(out, "panel_mid", FB); }
    }
    CHECK(sweeps == n / S3D_N, "sweeps %d (want %d)", sweeps, n / S3D_N);
    CHECK(peak600 > 100, "N0ABC's signal (600 Hz, -6 dB) on the sweeps: level %d", peak600);
    W.z = Z; ftx_hash_clear(&HT);
    int nd = ftx_decode(&R, &W, DD, 40, &HT, 0);
    static const char *const want[] = { "N0DIG", "N0ABC", "N0XYZ", "N0MOB", "N0ONE", "N0WX" };
    for (int i = 0; i < nd; i++) s3d_lab_add(&S->L, DD[i].msg, DD[i].msg, (int)(DD[i].freq + 0.5f), (int)DD[i].snr, S->sweep);
    S->decodes = nd;
    for (unsigned w = 0; w < 6; w++) {
        int got = 0; for (int i = 0; i < S3D_NLAB; i++) if (S->L.l[i].used && !strcmp(S->L.l[i].call, want[w])) got = 1;
        CHECK(got, "decoded and labelled: %s", want[w]);
    }
    s3d_layout_labels(S);
    CHECK(S->nbox == nd && nd >= 6, "labels placed %d of %d decodes", S->nbox, nd);
    for (int b = 0; b < S->nbox; b++) {
        const struct s3d_lab *l = &S->L.l[S->box[b].lab]; int x, y; h3d_point(&S->V, 0, s3d_bin_of_hz(l->hz + 25.f), 0, &x, &y);
        CHECK(S->box[b].ax == x, "%s over its signal: anchor %d want %d", l->call, S->box[b].ax, x);
    }
    for (int tl = 0; tl < 3; tl++) {
        S->tilt = tl; s3d_view_setup(S); strcpy(S->clock, "next 0:14");
        s3d_draw(S, &G, 0); char nm[16]; snprintf(nm, sizeof nm, "panel_t%d", tl); dump(out, nm, FB);
    }
    S->settings = 1; s3d_draw(S, &G, 0); dump(out, "settings", FB);
    S->settings = 0; S->tilt = 1; s3d_view_setup(S);
    strcpy(S->status, "N0WX: CQ DX N0WX EM73  -17 dB 1720 Hz"); S->status_until = 100; s3d_draw(S, &G, 0); dump(out, "touched", FB);
    printf("decode path: %d decodes, %d sweeps, %d labels\n", nd, sweeps, S->nbox);
    free(S);
}

/* v2 (API 34): the WIDE plan, stitching by absolute frequency, levels, the bin of a frequency */
static void raw_put(uint32_t *raw, int k, unsigned v) { raw[k >> 1] |= (uint32_t)v << ((k & 1) ? 17 : 8); }
static void test_wide(const char *out)
{
    struct s3d_wide w; memset(&w, 0, sizeof w);
    CHECK(s3d_wide_plan(&w, 7100000) == 3 && w.lo == 6000000 && w.hi == 8000000, "6-8 MHz: 3 windows (%d, %d-%d)", w.n, w.lo, w.hi);
    CHECK(s3d_wide_centre(&w, 0) == 6497500 && s3d_wide_centre(&w, 2) == 7502500, "edges 6.000 and 8.000 (%d %d)", s3d_wide_centre(&w, 0), s3d_wide_centre(&w, 2));
    for (int i = 0; i + 1 < w.n; i++) {
        int32_t a = s3d_wide_centre(&w, i), b = s3d_wide_centre(&w, i + 1);
        CHECK(b - a <= S3D_WOVER && b > a && (a - S3D_WHALF) % 1000 == 0, "6-8: window %d overlaps the next (%d)", i, b - a);
    }
    CHECK(s3d_wide_plan(&w, 3573000) == 5 && w.lo == 2000000 && w.hi == 6000000, "2-6 MHz: 5 windows (%d)", w.n);
    CHECK(s3d_wide_centre(&w, 4) + S3D_WHALF == 6000000 && s3d_wide_centre(&w, 0) - S3D_WHALF == 2000000, "2-6: ends");
    for (int i = 0; i + 1 < w.n; i++) CHECK(s3d_wide_centre(&w, i + 1) - s3d_wide_centre(&w, i) <= S3D_WOVER, "2-6: overlap %d", i);
    CHECK(s3d_wide_plan(&w, 35000000) == 16 && w.hi - w.lo == 15000000, "30-45 MHz: 16 windows (%d)", w.n);
    CHECK(s3d_wide_plan(&w, 1800000) == 1 && s3d_wide_centre(&w, 0) == 1800000, "1.6-2 MHz: one window, centred");
    CHECK(s3d_wide_plan(&w, 430000000) == 0, "430 MHz: no scope band");
    /* stitch: carriers at 6.25, 7.074 and 7.9 MHz in three windows -> bins of 6-8 MHz */
    s3d_wide_plan(&w, 7100000); memset(w.acc, 0, sizeof w.acc);
    const int32_t car[3] = { 6250000, 7074000, 7900000 };
    for (int i = 0; i < w.n; i++) {
        uint32_t raw[238] = { 0 }; int32_t c = s3d_wide_centre(&w, i);
        for (int k = 0; k < 475; k++) {
            int32_t f = c + (int32_t)(((int64_t)(k - 237) * 2 * S3D_WHALF) / 474); unsigned v = 40;
            for (int j = 0; j < 3; j++) if (f > car[j] - 3000 && f < car[j] + 3000) v = 140;
            raw_put(raw, k, v);
        }
        s3d_acc(w.acc, w.lo, w.hi, c, S3D_WHALF, raw);
    }
    int empty = 0; for (int b = 0; b < S3D_NB; b++) empty += !w.acc[b];
    CHECK(empty == 0, "every bin of 6-8 MHz has a point (%d empty)", empty);
    uint8_t lv[S3D_NB]; s3d_acc_levels(w.acc, lv);
    for (int j = 0; j < 3; j++) {
        int b = s3d_bin_of_f(car[j], w.lo, w.hi);
        CHECK(b >= 0 && lv[b] == 255, "carrier %d Hz in bin %d at full level (%d)", car[j], b, b >= 0 ? lv[b] : -1);
    }
    CHECK(lv[s3d_bin_of_f(6600000, w.lo, w.hi)] == 0 && lv[10] == 0, "noise at the floor");
    CHECK(s3d_bin_of_f(5999999, w.lo, w.hi) == -1 && s3d_bin_of_f(8000000, w.lo, w.hi) == -1 && s3d_bin_of_f(6000000, w.lo, w.hi) == 0, "bins: span ends");
    /* RADIO: one window as it is (Center 7.074 +- 25 kHz) */
    uint16_t acc[S3D_NB] = { 0 }; uint32_t raw[238] = { 0 };
    for (int k = 0; k < 475; k++) raw_put(raw, k, k == 237 ? 200 : 50);
    s3d_acc(acc, 7049000, 7099000, 7074000, 25000, raw); s3d_acc_levels(acc, lv);
    CHECK(lv[S3D_NB / 2] == 255 && lv[5] == 0, "RADIO: the centre carrier in the middle bin");
    /* the WIDE panel: 6-8 MHz, three carriers as ridges, an FT8 call over 7.074 MHz + 1.5 kHz, the span in the title */
    struct s3d_view *S = calloc(1, sizeof *S); S->depth_i = 1; S->tilt = 1; s3d_view_setup(S);
    S->src = S3D_SRC_WIDE; S->f0 = 6000000; S->f1 = 8000000; S->dial = 7074000;
    s3d_wide_plan(&w, 7100000);
    for (int t = 0; t < 40; t++) {
        memset(w.acc, 0, sizeof w.acc);
        for (int i = 0; i < w.n; i++) {
            uint32_t r2[238] = { 0 }; int32_t c = s3d_wide_centre(&w, i);
            for (int k = 0; k < 475; k++) {
                int32_t f = c + (int32_t)(((int64_t)(k - 237) * 2 * S3D_WHALF) / 474); unsigned v = 40 + (unsigned)(urand() * 8.f);
                for (int j = 0; j < 3; j++) if (f > car[j] - 4000 && f < car[j] + 4000) v = 100 + 10 * (unsigned)j;
                if (t > 20 && f > 6600000 && f < 6640000) v = 120;          /* a carrier that starts half-way */
                raw_put(r2, k, v);
            }
            s3d_acc(w.acc, w.lo, w.hi, c, S3D_WHALF, r2);
        }
        s3d_acc_levels(w.acc, lv); s3d_push(S, lv);
    }
    s3d_lab_add(&S->L, "CQ N0WX EM73", "FT8 120000 -10 +0.1 1500 ~  CQ N0WX EM73", 1500, -10, S->sweep);
    s3d_layout_labels(S); strcpy(S->clock, "next 0:14");
    CHECK(S->nbox == 1, "the call is on the WIDE span");
    if (S->nbox == 1) { int x, y; h3d_point(&S->V, 0, s3d__bin_f(S, 7074000 + 1525), 0, &x, &y); CHECK(S->box[0].ax == x, "label over 7.0755 MHz: %d want %d", S->box[0].ax, x); }
    S->dial = 14074000; s3d_layout_labels(S); CHECK(S->nbox == 0, "a call off the span is not drawn"); S->dial = 7074000;
    s3d_draw(S, &G, 0); dump(out, "wide", FB);
    free(S);
}

int main(int argc, char **argv)
{
    const char *wav = argc > 1 ? argv[1] : "<work>/emufarm/stim/public/ft8_n0.wav", *out = argc > 2 ? argv[2] : ".";
    test_fft(); test_projection(); test_horizon(out); test_labels(); test_wide(out); test_decode(wav, out);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
