/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host harness for the B-BIT 2 modems (apps/common/psk.h, rtty.h, morse.h): no algorithm of its own.
 *   bb_host rx  < jobs.txt      one job per line: "ID MODE RX_HZ SHIFT REV WPM PATH.wav" -> one JSON line per job
 *                               {"id", "text", "final_hz"}; samples fed in blocks of 256 like the app
 *   bb_host tx MODE HZ SHIFT WPM "text"   -> JSON of the symbol stream (bits / qpsk_symbols / baudot / key)
 *   bb_host wav MODE HZ SHIFT WPM "text" out.wav   -> the transmitter's audio (8 kHz s16 mono)
 * MODE: PSK31 PSK63 PSK125 QPSK31 QPSK63 QPSK125 RTTY45 RTTY50 RTTY75 CW; wave 2: MFSK16 MFSK32, DOMEX<speed>,
 * THOR<speed> (4 5 8 11 16 22), OLIVIA-<tones>-<bw>, CONTESTIA-<tones>-<bw>. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/psk.h"
#include "../../common/rtty.h"
#include "../../common/morse.h"
#include "../../common/mfsk.h"
#include "../../common/olivia.h"

static char out[1 << 16]; static int on;
static void put(void *ctx, int c) { (void)ctx; if (on < (int)sizeof out - 1) out[on++] = (char)c; }

static int16_t *load_wav(const char *path, int *n)
{
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(len); if (fread(b, 1, len, f) != (size_t)len) { fclose(f); free(b); return 0; } fclose(f);
    long p = 12; int16_t *s = 0;
    while (p + 8 <= len) {
        uint32_t sz = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (uint32_t)b[p + 7] << 24;
        if (!memcmp(b + p, "data", 4)) { *n = (int)(sz / 2); s = malloc(sz); memcpy(s, b + p + 8, sz); break; }
        p += 8 + sz + (sz & 1);
    }
    free(b); return s;
}
static void jstr(const char *s, int n)
{
    putchar('"');
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') printf("\\%c", c);
        else if (c < 32 || c >= 127) printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}
static int psk_mode(const char *m, int *baud, int *q)
{
    *q = !strncmp(m, "QPSK", 4); const char *b = m + (*q ? 4 : 3);
    if (strncmp(m, "PSK", 3) && !*q) return 0;
    *baud = atoi(b); return 1;
}

static int mf_mode_of(const char *m, int *kind, int *speed)
{
    if (!strncmp(m, "MFSK", 4)) { *kind = MF_MFSK; *speed = atoi(m + 4); return 1; }
    if (!strncmp(m, "DOMEX", 5)) { *kind = MF_DEX; *speed = atoi(m + 5); return 1; }
    if (!strncmp(m, "THOR", 4)) { *kind = MF_THOR; *speed = atoi(m + 4); return 1; }
    return 0;
}
static int ol_mode_of(const char *m, int *cont, int *tones, int *bw)
{
    const char *p;
    if (!strncmp(m, "OLIVIA-", 7)) { *cont = 0; p = m + 7; } else if (!strncmp(m, "CONTESTIA-", 10)) { *cont = 1; p = m + 10; } else return 0;
    *tones = atoi(p); p = strchr(p, '-'); *bw = p ? atoi(p + 1) : 250; return 1;
}
static void rx_job(const char *id, const char *mode, float hz, int shift, int rev, int wpm, const char *path)
{
    int n = 0; int16_t *s = load_wav(path, &n);
    if (!s) { fprintf(stderr, "cannot read %s\n", path); return; }
    on = 0; float fin = hz;
    int baud, q, kind, speed, cont, tones, bw;
    if (mf_mode_of(mode, &kind, &speed)) {
        static struct mf_rx R; mf_rx_init(&R, kind, speed, hz);
        for (int i = 0; i < n; i += 256) mf_rx_feed(&R, s + i, n - i < 256 ? n - i : 256, put, 0);
        fin = R.hz;
    } else if (ol_mode_of(mode, &cont, &tones, &bw)) {
        static struct ol_rx R; ol_rx_init(&R, cont, tones, bw, hz);
        for (int i = 0; i < n; i += 256) ol_rx_feed(&R, s + i, n - i < 256 ? n - i : 256, put, 0);
        fin = R.hz;
    } else if (psk_mode(mode, &baud, &q)) {
        static struct psk_rx R; psk_rx_init(&R, baud, q, hz);
        if (getenv("BB_SQL")) R.sql = atoi(getenv("BB_SQL"));
        if (getenv("BB_AFC")) R.afc = atoi(getenv("BB_AFC"));
        for (int i = 0; i < n; i += 256) psk_rx_feed(&R, s + i, n - i < 256 ? n - i : 256, put, 0);
        fin = R.hz;
    } else if (!strncmp(mode, "RTTY", 4)) {
        static struct rtty_rx R; rtty_rx_init(&R, atoi(mode + 4), shift, hz); R.rev = rev;
        if (getenv("BB_SQL")) R.sql = atoi(getenv("BB_SQL"));
        if (getenv("BB_AFC")) R.afc = atoi(getenv("BB_AFC"));
        for (int i = 0; i < n; i += 256) {
#ifdef RTTY_TRACE
            g_n = i;
#endif
            rtty_rx_feed(&R, s + i, n - i < 256 ? n - i : 256, put, 0); }
        fin = R.hz;
    } else if (!strcmp(mode, "CW")) {
        static struct cw_rx R; cw_rx_init(&R, hz, wpm);
        for (int i = 0; i < n; i += 256) cw_rx_feed(&R, s + i, n - i < 256 ? n - i : 256, put, 0);
        cw_rx_flush(&R, put, 0);
        fin = R.hz;
    }
    printf("{\"id\": "); jstr(id, (int)strlen(id)); printf(", \"text\": "); jstr(out, on); printf(", \"final_hz\": %.2f}\n", fin);
    free(s);
}

static void unescape(char *s) { char *d = s; for (; *s; s++) { if (s[0] == '\\' && s[1] == 'n') { *d++ = '\n'; s++; } else *d++ = *s; } *d = 0; }

static int tx_audio(const char *mode, float hz, int shift, int wpm, const char *text, int16_t *buf, int max)
{
    int baud, q, n = 0, k, kind, speed, cont, tones, bw;
    if (mf_mode_of(mode, &kind, &speed)) {
        static struct mf_tx T; mf_tx_init(&T, kind, speed, hz);
        for (const char *p = text; *p; p++) mf_tx_put(&T, *p);
        mf_tx_finish(&T);
        while (n < max && (k = mf_tx_audio(&T, buf + n, max - n)) > 0) n += k;
    } else if (ol_mode_of(mode, &cont, &tones, &bw)) {
        static struct ol_tx T; ol_tx_init(&T, cont, tones, bw, hz);
        for (const char *p = text; *p; p++) ol_tx_put(&T, *p);
        ol_tx_finish(&T);
        while (n < max && (k = ol_tx_audio(&T, buf + n, max - n)) > 0) n += k;
    } else if (psk_mode(mode, &baud, &q)) {
        static struct psk_tx T; psk_tx_init(&T, baud, q, hz);
        for (const char *p = text; *p; p++) psk_tx_put(&T, *p);
        psk_tx_finish(&T);
        while (n < max && (k = psk_tx_audio(&T, buf + n, max - n)) > 0) n += k;
    } else if (!strncmp(mode, "RTTY", 4)) {
        static struct rtty_tx T; rtty_tx_init(&T, atoi(mode + 4), shift, hz, 0);
        for (const char *p = text; *p; p++) rtty_tx_put(&T, *p);
        rtty_tx_finish(&T);
        while (n < max && (k = rtty_tx_audio(&T, buf + n, max - n)) > 0) n += k;
    } else {
        static struct cw_tx T; cw_tx_init(&T, hz, wpm);
        for (const char *p = text; *p; p++) cw_tx_put(&T, *p);
        cw_tx_finish(&T);
        while (n < max && (k = cw_tx_audio(&T, buf + n, max - n)) > 0) n += k;
    }
    return n;
}

static void tx_stream(const char *mode, float hz, int shift, int wpm, const char *text)
{
    int baud, q, kind, speed, cont, tones, bw;
    printf("{\"mode\": \"%s\", \"hz\": %g, \"text\": ", mode, hz); jstr(text, (int)strlen(text));
    if (mf_mode_of(mode, &kind, &speed)) {
        static struct mf_tx T; mf_tx_init(&T, kind, speed, hz);
        for (const char *p = text; *p; p++) mf_tx_put(&T, *p);
        mf_tx_finish(&T);
        struct mf_mode m; mf_mode(kind, speed, &m);
        printf(", \"baud\": %.6f, \"tones\": [", (double)m.baud); int k = 0, t;
        while ((t = mf_tx_tone(&T)) >= 0) printf("%s%d", k++ ? ", " : "", t);
        printf("]");
    } else if (ol_mode_of(mode, &cont, &tones, &bw)) {
        static struct ol_tx T; ol_tx_init(&T, cont, tones, bw, hz);
        for (const char *p = text; *p; p++) ol_tx_put(&T, *p);
        ol_tx_finish(&T);
        printf(", \"first_bin\": %d, \"symbol_samples\": %d, \"tones\": [", ol_first_bin(&T), T.ns); int k = 0, t;
        while ((t = ol_tx_tone(&T)) >= 0) printf("%s%d", k++ ? ", " : "", t);
        printf("]");
    } else if (psk_mode(mode, &baud, &q)) {
        static struct psk_tx T, U; psk_tx_init(&T, baud, q, hz); psk_tx_init(&U, baud, q, hz);
        for (const char *p = text; *p; p++) psk_tx_put(&T, *p);
        psk_tx_finish(&T);
        static char bits[1 << 16], sym[1 << 16]; int n = 0, b;
        while ((b = psk_tx_bit(&T)) >= 0 && n < (int)sizeof bits - 1) { bits[n] = (char)('0' + b); sym[n] = (char)('0' + ((psk_tx_qsym(&U, b) + 2) & 3)); n++; }
        bits[n] = sym[n] = 0;
        printf(", \"bits\": \"%s\"", bits);
        if (q) printf(", \"qpsk_symbols\": \"%s\"", sym);
    } else if (!strncmp(mode, "RTTY", 4)) {
        static struct rtty_tx T; rtty_tx_init(&T, atoi(mode + 4), shift, hz, 0);
        for (const char *p = text; *p; p++) rtty_tx_put(&T, *p);
        rtty_tx_finish(&T);
        printf(", \"baudot\": ["); int c, k = 0;
        while ((c = rtty_tx_code(&T)) >= 0) printf("%s%d", k++ ? ", " : "", c);
        printf("]");
    } else {
        static struct cw_tx T; cw_tx_init(&T, hz, wpm);
        for (const char *p = text; *p; p++) cw_tx_put(&T, *p);
        cw_tx_finish(&T);
        printf(", \"wpm\": %d, \"dot_samples\": %d, \"key\": [", wpm, T.dot);
        int k = 0, on_, len;
        while (cw_tx_run(&T, &on_, &len)) printf("%s[%d, %d]", k++ ? ", " : "", on_, len);
        printf("]");
    }
    printf("}");
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "rx")) {
        char line[2048], id[512], mode[32], path[1024]; float hz; int sh, rev, wpm;
        while (fgets(line, sizeof line, stdin))
            if (sscanf(line, "%511s %31s %f %d %d %d %1023s", id, mode, &hz, &sh, &rev, &wpm, path) == 7) { rx_job(id, mode, hz, sh, rev, wpm, path); fflush(stdout); }
        return 0;
    }
    if (argc >= 7 && !strcmp(argv[1], "tx")) { char *t = strdup(argv[6]); unescape(t); tx_stream(argv[2], (float)atof(argv[3]), atoi(argv[4]), atoi(argv[5]), t); printf("\n"); return 0; }
    if (argc >= 8 && !strcmp(argv[1], "wav")) {
        char *t = strdup(argv[6]); unescape(t);
        static int16_t buf[8000 * 600]; int n = tx_audio(argv[2], (float)atof(argv[3]), atoi(argv[4]), atoi(argv[5]), t, buf, 8000 * 600);
        FILE *f = fopen(argv[7], "wb"); uint32_t d = (uint32_t)n * 2, r = 36 + d, fs = 8000, br = 16000; uint16_t one = 1, ba = 2, bps = 16; uint32_t sixteen = 16;
        fwrite("RIFF", 1, 4, f); fwrite(&r, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&sixteen, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f);
        fwrite(&fs, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bps, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f); fwrite(buf, 2, n, f); fclose(f);
        printf("%d samples\n", n); return 0;
    }
    fprintf(stderr, "usage: bb_host rx < jobs | tx MODE HZ SHIFT WPM TEXT | wav MODE HZ SHIFT WPM TEXT OUT\n");
    return 2;
}
