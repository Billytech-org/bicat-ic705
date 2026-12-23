/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: textbook DSP only: complex mixing and the triangular decimator of mdsp.h (Hogenauer, IEEE ASSP
 * 1981, for the sinc^2 response and its droop), the radix-2 decimation-in-time FFT (Cooley & Tukey, Math. Comp. 19,
 * 1965) with recursively generated twiddles, windowed short-time spectra (Harris, Proc. IEEE 66, 1978).
 *
 * Multi-tone front end for the MFSK keyboard modes (mfsk.h: MFSK16/32, DominoEX, THOR; olivia.h: Olivia, Contestia).
 * 8 kHz real audio -> complex baseband around hz -> decimate by d -> every hop (a fraction of a symbol, may be
 * fractional) a windowed FFT of the last nwin samples, zero-padded to nfft; the energies of bins b0 .. b0 + nb - 1
 * (bin k = k * fs2 / nfft Hz from hz, droop of the decimator taken out) land in e[]. Header-only, no malloc.
 *   mt_fe_init(&F, hz, d, nwin, nfft, hop, hann, b0, nb);   n = mt_fe_push(&F, sample) -> 1 when e[] is new
 */
#ifndef APP_MT_H
#define APP_MT_H
#include "mdsp.h"

#define MT_WMAX 256
#define MT_FMAX 512
#define MT_BMAX 320

/* in-place complex FFT, n a power of two <= MT_FMAX; twiddles by rotation per stage */
MD_HOT static void mt_fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1; while (j & b) { j ^= b; b >>= 1; } j |= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int h = len >> 1;
        float a = -MD_2PI / (float)len, cr = md_cos(a), ci = md_sin(a), wr = 1, wi = 0;
        for (int k = 0; k < h; k++) {
            for (int i = k; i < n; i += len) {
                float xr = re[i + h] * wr - im[i + h] * wi, xi = re[i + h] * wi + im[i + h] * wr;
                re[i + h] = re[i] - xr; im[i + h] = im[i] - xi; re[i] += xr; im[i] += xi;
            }
            float t = wr * cr - wi * ci; wi = wr * ci + wi * cr; wr = t;
        }
    }
}

struct mt_fe {
    struct md_nco nco; struct md_dec dec;
    int d, nwin, nfft, b0, nb, wp;
    float hop, cnt, fs2;
    float rr[MT_WMAX], ri[MT_WMAX], win[MT_WMAX];
    float fr[MT_FMAX], fi[MT_FMAX];
    float corr[MT_BMAX], e[MT_BMAX];
};
static void mt_fe_init(struct mt_fe *f, float hz, int d, int nwin, int nfft, float hop, int hann, int b0, int nb)
{
    char *c = (char *)f; for (unsigned i = 0; i < sizeof *f; i++) c[i] = 0;
    if (nwin > MT_WMAX) nwin = MT_WMAX;
    if (nfft > MT_FMAX) nfft = MT_FMAX;
    if (nb > MT_BMAX) nb = MT_BMAX;
    f->d = d; f->nwin = nwin; f->nfft = nfft; f->hop = hop; f->cnt = hop; f->b0 = b0; f->nb = nb;
    f->fs2 = 8000.f / (float)d;
    f->nco.c = 1; md_nco_set(&f->nco, -hz, 8000.f); md_dec_init(&f->dec, d);
    for (int i = 0; i < nwin; i++) f->win[i] = hann ? 0.5f - 0.5f * md_cos(MD_2PI * ((float)i + 0.5f) / (float)nwin) : 1.f;
    for (int k = 0; k < nb; k++) {                    /* the triangle's power response is sinc^4: divide it out    */
        float x = MD_PI * (float)(b0 + k) / (float)nfft, s = x == 0 ? 1.f : md_sin(x) / x;
        s *= s; s *= s; f->corr[k] = s > 0.05f ? 1.f / s : 20.f;
    }
}
static void mt_fe_set_hz(struct mt_fe *f, float hz) { md_nco_set(&f->nco, -hz, 8000.f); }
MD_HOT static int mt_fe_push(struct mt_fe *f, int16_t x)
{
    float yr, yi, v = (float)x * (1.f / 32768.f);
    md_nco_step(&f->nco);
    if (!md_dec_feed(&f->dec, v * f->nco.c, v * f->nco.s, &yr, &yi)) return 0;
    f->rr[f->wp] = yr; f->ri[f->wp] = yi; f->wp = (f->wp + 1) % f->nwin;
    if ((f->cnt -= 1.f) > 0) return 0;
    f->cnt += f->hop;
    int n = f->nfft;
    for (int i = 0; i < n; i++) { f->fr[i] = 0; f->fi[i] = 0; }
    for (int i = 0, p = f->wp; i < f->nwin; i++, p = p + 1 == f->nwin ? 0 : p + 1) { f->fr[i] = f->rr[p] * f->win[i]; f->fi[i] = f->ri[p] * f->win[i]; }
    mt_fft(f->fr, f->fi, n);
    for (int k = 0; k < f->nb; k++) {
        int b = (f->b0 + k) & (n - 1);
        f->e[k] = (f->fr[b] * f->fr[b] + f->fi[b] * f->fi[b]) * f->corr[k];
    }
    return 1;
}
#endif
