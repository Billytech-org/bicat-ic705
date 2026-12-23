/* BillyBEAST APRS decoder: host test, the counterpart of Dire Wolf's atest.
 *   beast_atest [-r RATE] [-s NSLICE] [-F0] [-q] file.wav ...
 *     -r RATE   resample to RATE first (default 12000 = the radio's 48 kHz / 4; 0 = the file's own rate)
 *     -s N      slicers (1..9, default 9)        -F0  no single-bit repair        -q  only the totals
 * Prints one TNC2 line per frame ("CALL>DEST,PATH:info") and the totals. SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
static int g_nslice = 9;
#define BM_NSLICE 9
#include "../afsk1200.h"

static int quiet, hexout; static long nfix;
static char truth[2000][700]; static int ntruth, tgot[2000], tfalse, tfalse_fixed;
static void tnc2(const uint8_t *f, int n, char *o)
{
    int a = 0, k = 0, nad = 0; char call[10][12];
    for (;;) {
        int j = 0; for (int i = 0; i < 6; i++) { char c = (char)(f[a + i] >> 1); if (c != ' ') call[nad][j++] = c; }
        int ssid = (f[a + 6] >> 1) & 15; if (ssid) j += sprintf(call[nad] + j, "-%d", ssid);
        if (nad >= 2 && (f[a + 6] & 0x80)) call[nad][j++] = '*';
        call[nad][j] = 0; nad++;
        int end = f[a + 6] & 1; a += 7; if (end || nad >= 10) break;
    }
    k = sprintf(o, "%s>%s", call[1], call[0]);
    for (int i = 2; i < nad; i++) k += sprintf(o + k, ",%s", call[i]);
    o[k++] = ':'; a += 2;
    for (; a < n; a++) { unsigned char c = f[a]; o[k++] = (c >= 32 && c < 127) ? (char)c : '.'; }
    o[k] = 0;
}
static void on_frame(void *u, const uint8_t *f, int n, int s, int fixed)
{
    (void)u; char line[1024];
    nfix += fixed > 0;
    if (ntruth) {                                   /* score against the generator's frames (hex, with FCS) */
        char hx[700]; for (int i = 0; i < n; i++) sprintf(hx + 2 * i, "%02x", f[i]); hx[2 * n] = 0;
        int hit = 0; for (int t = 0; t < ntruth; t++) if (!strncmp(truth[t], hx, 2 * n) && strlen(truth[t]) == (size_t)(2 * n + 4)) { tgot[t]++; hit = 1; break; }
        if (!hit) { tfalse++; tfalse_fixed += fixed > 0; if (!quiet) { char l[1024]; tnc2(f, n, l); printf("FALSE%s %s\n", fixed ? "(repaired)" : "", l); } }
    }
    if (hexout) { for (int i = 0; i < n; i++) printf("%02x%c", f[i], i + 1 < n ? ' ' : '\n'); return; }
    if (quiet) return;
    tnc2(f, n, line); printf("[%d%s] %s\n", s, fixed ? "F" : "", line);
}

static float *readwav(const char *fn, int *n, int *rate)
{
    FILE *fp = fopen(fn, "rb"); if (!fp) { perror(fn); exit(1); }
    unsigned char h[12]; fread(h, 1, 12, fp);
    int ch = 1, bits = 16; *rate = 0;
    for (;;) {
        unsigned char c[8]; if (fread(c, 1, 8, fp) != 8) { fprintf(stderr, "%s: no data chunk\n", fn); exit(1); }
        unsigned len = c[4] | c[5] << 8 | c[6] << 16 | (unsigned)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            unsigned char b[64]; fread(b, 1, len < 64 ? len : 64, fp); if (len > 64) fseek(fp, len - 64, SEEK_CUR);
            ch = b[2] | b[3] << 8; *rate = b[4] | b[5] << 8 | b[6] << 16; bits = b[14] | b[15] << 8;
        } else if (!memcmp(c, "data", 4)) {
            int ns = (int)(len / (bits / 8) / ch); short *s = malloc((size_t)len); ns = (int)(fread(s, 2 * ch, ns, fp));
            float *x = malloc(sizeof(float) * ns);
            for (int i = 0; i < ns; i++) x[i] = s[i * ch] / 32768.0f;
            free(s); fclose(fp); *n = ns; return x;
        } else fseek(fp, len + (len & 1), SEEK_CUR);
    }
}
/* windowed-sinc low-pass + linear interpolation (the signal is below 2.6 kHz; any rate >= 8 kHz is fine) */
static float *resample(const float *x, int n, int fi, int fo, int *no)
{
    if (fo == fi) { *no = n; float *y = malloc(sizeof(float) * n); memcpy(y, x, sizeof(float) * n); return y; }
    int L = 63; float fc = 0.45f * (fo < fi ? fo : fi) / fi, h[63], sum = 0;
    for (int i = 0; i < L; i++) { float k = i - 31; float w = 0.5f - 0.5f * cosf(2 * M_PI * (i + 0.5f) / L);
        h[i] = (k == 0 ? 2 * fc : sinf(2 * M_PI * fc * k) / (M_PI * k)) * w; sum += h[i]; }
    float *lp = malloc(sizeof(float) * n);
    for (int i = 0; i < n; i++) { float a = 0; for (int j = 0; j < L; j++) { int t = i - j + 31; if (t >= 0 && t < n) a += h[j] * x[t]; } lp[i] = a / sum; }
    *no = (int)((double)n * fo / fi); float *y = malloc(sizeof(float) * *no);
    for (int i = 0; i < *no; i++) { double p = (double)i * fi / fo; int k = (int)p; float f = (float)(p - k);
        y[i] = k + 1 < n ? lp[k] * (1 - f) + lp[k + 1] * f : lp[n - 1]; }
    free(lp); return y;
}

static const char *wout;
static void writewav(const char *fn, const float *y, int n, int fs)
{
    FILE *f = fopen(fn, "wb"); unsigned d = (unsigned)n * 2, r = 36 + d, b = (unsigned)fs * 2;
    fwrite("RIFF", 1, 4, f); fwrite(&r, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    unsigned short fmt[] = { 1, 1 }; unsigned l = 16, fsu = (unsigned)fs; unsigned short ba[] = { 2, 16 };
    fwrite(&l, 4, 1, f); fwrite(fmt, 2, 2, f); fwrite(&fsu, 4, 1, f); fwrite(&b, 4, 1, f); fwrite(ba, 2, 2, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
    for (int i = 0; i < n; i++) { float v = y[i] * 32767; short s = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); fwrite(&s, 2, 1, f); }
    fclose(f);
}
int main(int argc, char **argv)
{
    int rate = 12000, fix = 1, total = 0;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-r")) rate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-s")) g_nslice = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-F0")) fix = 0;
        else if (!strcmp(argv[i], "-Fb")) fix = 2;   /* blind single / pair repair */
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-x")) hexout = 1;   /* frames as hex (decode_aprs input) */
        else if (!strcmp(argv[i], "-w")) wout = argv[++i];
        else if (!strcmp(argv[i], "-t")) { FILE *tf = fopen(argv[++i], "r"); while (ntruth < 2000 && fscanf(tf, "%699s", truth[ntruth]) == 1) ntruth++; fclose(tf); }
    }
    for (; i < argc; i++) {
        int n, fr; float *x = readwav(argv[i], &n, &fr);
        int fs = rate ? rate : fr, m; float *y = resample(x, n, fr, fs, &m); free(x);
        if (wout) { writewav(wout, y, m, fs); printf("wrote %s\n", wout); free(y); continue; }
        static struct bm_modem M; struct bm_cfg C = bm_cfg_default(); const char *e;
        if ((e = getenv("BM_CFG"))) sscanf(e, "%f %f %f %f %f %f %f %f %f %f", &C.pre_sym, &C.f_lo, &C.f_hi, &C.cor_sym,
                                           &C.att, &C.dec_s, &C.g_lo, &C.g_hi, &C.in_lock, &C.in_search);
        bm_init_cfg(&M, (float)fs, on_frame, 0, &C); M.fix = fix;
        if (g_nslice >= 1 && g_nslice <= 9) {            /* fewer slicers: keep the middle ones (0 dB first) */
            if (g_nslice < 9) { for (int k = 0; k < g_nslice; k++) { float db = g_nslice > 1 ? C.g_lo + (C.g_hi - C.g_lo) * k / (g_nslice - 1) : 0; M.sl[k].gain = powf(10, db / 20); } }
            M.nslice = g_nslice;
        }
        clock_t c0 = clock();
        for (int k = 0; k < m; k++) bm_sample(&M, y[k]);
        double sec = (double)(clock() - c0) / CLOCKS_PER_SEC;
        if (hexout) { free(y); continue; }
        printf("%u from %s  (fs %d, %d slicers, fix %s: %u repaired; %u CRC failures)  %.1f x realtime\n",
               M.frames, argv[i], fs, M.nslice, fix ? "on" : "off", M.fixed, M.crcfail, (double)m / fs / sec);
        if (ntruth) { int c = 0, d = 0; for (int t = 0; t < ntruth; t++) { c += tgot[t] > 0; d += tgot[t] > 1; }
            printf("truth: %d of %d correct, %d duplicates, %d false (%d of them repaired)\n", c, ntruth, d, tfalse, tfalse_fixed); }
        total += (int)M.frames; free(y);
    }
    (void)total; (void)nfix;
    return 0;
}
