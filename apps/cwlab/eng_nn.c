/* CW lab engine 5 "NN": small causal neural decoder (conv + GRU, CTC) on the shared front end.
 *   features (4 ms ticks): ln(p / noise + 0.01) / 4 for the tone and the bands 60 Hz below and above it
 *   (front end with a fixed 20 Hz low-pass: the network does its own timing; side bands show neighbours / QRM)
 *   network (nn/train.py): conv k7 3->C1, conv k5 stride 2 C1->C2, conv k5 stride 2 C2->C3, GRU(C3 -> H), linear H->K
 *   all causal (left padding), 16 ms output frames; greedy CTC: a character when the best class changes and is not
 *   the blank. Weights int8 with one float scale per output row (nn/export.py -> cwl_nn_w.h).
 * cwl_nn_features() is the same feature code exported for Python training (host/libcwfront.so).
 * SPDX-License-Identifier: MIT */
#include "cwl_front.h"
#include "cwl_nn_w.h"            /* NN_C1 NN_C2 NN_C3 NN_H NN_K, NN_ALPHA, weights */

#define TK 4
#define NN_FC 20.0f

/* weights: compiled in (host) or from CWNN.BIN in the heap (radio, -DCWL_NN_BLOB: cwl_nn_set_blob before init) */
typedef struct { const int8_t *w; const float *s, *b; } layer_t;
static layer_t L1, L2, L3, LIH, LHH, LO;
#ifndef CWL_NN_BLOB
static void weights_builtin(void)
{
    L1 = (layer_t){ NN_W1, NN_S1, NN_B1 }; L2 = (layer_t){ NN_W2, NN_S2, NN_B2 }; L3 = (layer_t){ NN_W3, NN_S3, NN_B3 };
    LIH = (layer_t){ NN_WIH, NN_SIH, NN_BIH }; LHH = (layer_t){ NN_WHH, NN_SHH, NN_BHH }; LO = (layer_t){ NN_WO, NN_SO, NN_BO };
}
#else
static void weights_builtin(void) {}
#endif
/* parse CWNN.BIN (export.py blob()); returns 0, or -1 if the file does not match this build's network shape */
int cwl_nn_set_blob(const uint8_t *p, uint32_t n)
{
    static const int rows[6] = { NN_C1, NN_C2, NN_C3, 3 * NN_H, 3 * NN_H, NN_K };
    static const int cols[6] = { 3 * 7, NN_C1 * 5, NN_C2 * 5, NN_C3, NN_H, NN_H };
    layer_t *L[6] = { &L1, &L2, &L3, &LIH, &LHH, &LO };
    if (n < 24 || p[0] != 'C' || p[1] != 'W' || p[2] != 'N' || p[3] != 'N') return -1;
    const uint32_t *d = (const uint32_t *)(p + 4);
    if (d[0] != NN_C1 || d[1] != NN_C2 || d[2] != NN_C3 || d[3] != NN_H || d[4] != NN_K) return -1;
    uint32_t o = 24;
    for (int k = 0; k < 6; k++) {
        uint32_t nw = (uint32_t)(rows[k] * cols[k]), pad = (4 - nw % 4) % 4;
        if (o + nw + pad + 8u * (uint32_t)rows[k] > n) return -1;
        L[k]->w = (const int8_t *)(p + o); o += nw + pad;
        L[k]->s = (const float *)(p + o); o += 4u * (uint32_t)rows[k];
        L[k]->b = (const float *)(p + o); o += 4u * (uint32_t)rows[k];
    }
    return 0;
}

/* ---------------------------------------------------------------- features */
typedef struct { float acc[3]; int n; } feat_t;

static int feat_push(cwl_front_t *f, feat_t *ft, const cwl_samp_t *s, float out[3])
{
    ft->acc[0] += s->p; ft->acc[1] += s->pl; ft->acc[2] += s->pr;
    if (++ft->n < TK) return 0;
    float nz = f->noise * TK;
    for (int k = 0; k < 3; k++) { out[k] = 0.25f * cwl_logf(ft->acc[k] / nz + 0.01f); ft->acc[k] = 0; }
    ft->n = 0;
    return 1;
}

#ifdef CWL_NNFEAT_EXPORT
/* Python (ctypes): features of a whole signal with the tone known. Returns ticks written (3 floats each). */
static cwl_front_t g_fe;
int cwl_nn_features(const int16_t *x, int n, float tone, float *out, int maxticks)
{
    (void)weights_builtin;
    cwl_cfg_t c; cwl_cfg_default(&c); c.tone_hz = tone;
    cwl_front_init(&g_fe, &c, 1);
    cwl_front_set_fc(&g_fe, NN_FC);
    feat_t ft = {{0}, 0};
    cwl_samp_t s; int nt = 0;
    for (int i = 0; i < n && nt < maxticks; i++) {
        if (cwl_front_push(&g_fe, x[i], &s) && feat_push(&g_fe, &ft, &s, out + 3 * nt)) nt++;
        g_fe.replay = 0;                        /* the whole signal runs straight through: nothing to replay */
    }
    return nt;
}
#endif

/* ---------------------------------------------------------------- network */
typedef struct {
    float h1[7][3];            /* input history for conv1 (k7)             */
    float h2[5][NN_C1]; uint32_t s2;  /* conv1 outputs for conv2 (k5, stride 2); count so far */
    float h3[5][NN_C2]; uint32_t s3;  /* conv2 outputs for conv3 (k5, stride 2)                */
    float gh[NN_H];            /* GRU state                                */
    int   prev;                /* previous best class                      */
} net_t;

static float sigm(float x) { return 1.0f / (1.0f + cwl_expf(-x)); }
static float tanhf_(float x) { float e = cwl_expf(-2.0f * cwl_clampf(x, -15, 15)); return (1 - e) / (1 + e); }

/* y[o] = b[o] + s[o] * sum_i W[o][i] x[i]   (int8 rows, float scale) */
static void mv(const int8_t *W, const float *s, const float *b, const float *x, int no, int ni, float *y)
{
    for (int o = 0; o < no; o++) {
        const int8_t *w = W + o * ni; float a = 0;
        for (int i = 0; i < ni; i++) a += (float)w[i] * x[i];
        y[o] = b[o] + s[o] * a;
    }
}

/* conv over a history ring: hist[k][ci] oldest..newest in time order starting at 'start' */
static void conv(const layer_t *l, const float *hist, int start, int K, int ci, int co, float *y)
{
    float x[7 * 64];
    for (int k = 0; k < K; k++) for (int i = 0; i < ci; i++) x[i * K + k] = hist[((start + k) % K) * ci + i];
    mv(l->w, l->s, l->b, x, co, ci * K, y);
    for (int o = 0; o < co; o++) if (y[o] < 0) y[o] = 0;    /* ReLU */
}

static int net_step(net_t *n, const float in[3])            /* returns a character or 0 */
{
    /* conv1: shift history */
    for (int k = 0; k < 6; k++) for (int i = 0; i < 3; i++) n->h1[k][i] = n->h1[k + 1][i];
    for (int i = 0; i < 3; i++) n->h1[6][i] = in[i];
    float y1[NN_C1];
    conv(&L1, &n->h1[0][0], 0, 7, 3, NN_C1, y1);
    for (int k = 0; k < 4; k++) for (int i = 0; i < NN_C1; i++) n->h2[k][i] = n->h2[k + 1][i];
    for (int i = 0; i < NN_C1; i++) n->h2[4][i] = y1[i];
    if ((n->s2++ & 1) != 0) return 0;                   /* PyTorch stride 2 with left padding: outputs at 0, 2, 4 ... */
    float y2[NN_C2];
    conv(&L2, &n->h2[0][0], 0, 5, NN_C1, NN_C2, y2);
    for (int k = 0; k < 4; k++) for (int i = 0; i < NN_C2; i++) n->h3[k][i] = n->h3[k + 1][i];
    for (int i = 0; i < NN_C2; i++) n->h3[4][i] = y2[i];
    if ((n->s3++ & 1) != 0) return 0;
    float y3[NN_C3];
    conv(&L3, &n->h3[0][0], 0, 5, NN_C2, NN_C3, y3);
    /* GRU (PyTorch gate order r, z, n) */
    float gi[3 * NN_H], gh[3 * NN_H];
    mv(LIH.w, LIH.s, LIH.b, y3, 3 * NN_H, NN_C3, gi);
    mv(LHH.w, LHH.s, LHH.b, n->gh, 3 * NN_H, NN_H, gh);
    for (int j = 0; j < NN_H; j++) {
        float r = sigm(gi[j] + gh[j]), z = sigm(gi[NN_H + j] + gh[NN_H + j]);
        float c = tanhf_(gi[2 * NN_H + j] + r * gh[2 * NN_H + j]);
        n->gh[j] = (1 - z) * c + z * n->gh[j];
    }
    float lg[NN_K];
    mv(LO.w, LO.s, LO.b, n->gh, NN_K, NN_H, lg);
    int best = 0;
    for (int k = 1; k < NN_K; k++) if (lg[k] > lg[best]) best = k;
    int ch = 0;
    if (best != n->prev && best != 0) ch = NN_ALPHA[best];
    n->prev = best;
    return ch;
}

/* ---------------------------------------------------------------- engine */
typedef struct {
    cwl_front_t fe;
    feat_t ft;
    net_t net;
    char last;
    float wpm_est;
} nn_t;

static void nn_init(void *st, const cwl_cfg_t *c)
{
    nn_t *m = st;
    char *p = st; for (unsigned i = 0; i < sizeof *m; i++) p[i] = 0;
    if (!L1.w) weights_builtin();
    cwl_front_init(&m->fe, c, 1);
    cwl_front_set_fc(&m->fe, NN_FC);
    m->wpm_est = c->wpm;
}

static void nn_samp(nn_t *m, const cwl_samp_t *s, cwl_out_t *o)
{
    if (m->fe.retuned) {
        m->fe.retuned = 0;
        char *p = (char *)&m->net; for (unsigned i = 0; i < sizeof m->net; i++) p[i] = 0;
        m->ft.n = 0; m->ft.acc[0] = m->ft.acc[1] = m->ft.acc[2] = 0;
    }
    if (!m->fe.locked) return;
    float f[3];
    if (!feat_push(&m->fe, &m->ft, s, f)) return;
    if (!L1.w) return;                                  /* no weights loaded */
    int ch = net_step(&m->net, f);
    if (ch) cwl_put(o, (char)ch);
}

typedef struct { nn_t *m; cwl_out_t *o; } nn_ctx;
static void nn_cb(void *u, const cwl_samp_t *s) { nn_ctx *c = u; nn_samp(c->m, s, c->o); }

static int nn_run(void *st, const int16_t *x, int n, char *out, int max)
{
    nn_t *m = st;
    cwl_out_t o = { out, 0, max, m->last };
    cwl_samp_t s;
    nn_ctx c = { m, &o };
    for (int i = 0; i < n; i++) {
        if (cwl_front_push(&m->fe, x[i], &s)) nn_samp(m, &s, &o);
        if (m->fe.replay) cwl_front_replay(&m->fe, nn_cb, &c);
    }
    m->last = o.last;
    return o.n;
}

static int nn_flush(void *st, char *out, int max)
{
    nn_t *m = st;
    static const int16_t z[256] = {0};
    int n = 0;
    for (int k = 0; k < 4; k++) n += nn_run(st, z, 256, out + n, max - n);   /* let the last frames out */
    (void)m;
    return n;
}

static void nn_stat(void *st, cwl_stat_t *s)
{
    nn_t *m = st;
    s->tone_hz = m->fe.tone; s->wpm = 0; s->locked = m->fe.locked; s->mark = 0; s->snr_db = 0;
}

const cwl_engine_t cwl_eng_nn = { "NN", "Conv + GRU, CTC", sizeof(nn_t), nn_init, nn_run, nn_flush, nn_stat };
