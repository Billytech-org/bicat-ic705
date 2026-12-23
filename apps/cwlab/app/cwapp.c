/* CW lab app for the IC-705 (ICAP / B-ICAT): one CW decoder engine, chosen at build time (build.sh -> CWMF.APP,
 * CWFIT.APP, CWSKIM.APP, CWBAYES.APP, CWNN.APP).
 *
 * Screen (console lines 0-6): title, status (tone, speed, signal, engine), five lines of decoded text.
 * Settings: \IC-705\Apps\CWLAB.CFG (optional, shared by all five):  tone=0 (search) or Hz, tmin= tmax= (search
 * range), wpm= (start speed), lm= (BAYES letter model weight, 0 = off), matched= (1 speed-matched filter, 0 fixed).
 * Decoded text also goes into a RAM transcript with a magic header ("CWLABTX1") that the emulator test bench reads
 * to score the app. (Not decode_out: on B-ICAT it prints into the console and scrolls the title away.)
 * Audio: ICAP RX audio at 8 kHz. The engine state lives in the app heap (icap_heap).
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <stdint.h>
#include "icap.h"
#include "../cwlab.h"

#ifndef ENGINE
#error "build with -DENGINE=cwl_eng_xx -DAPPNAME=\"CWxx\""
#endif
extern const cwl_engine_t ENGINE;
#ifdef CWL_NN_BLOB
int cwl_nn_set_blob(const uint8_t *p, uint32_t n);
#endif

/* transcript for the test bench: magic, engine id, bytes written (wraps), text ring */
struct cwlab_tx { char magic[8]; char eng[8]; uint32_t n; uint32_t cap; char txt[4096]; };
static volatile struct cwlab_tx TX = { {'C','W','L','A','B','T','X','1'}, {0}, 0, 4096, {0} };

#define COLS 58
#define TL 5
static char lines[TL][COLS + 1]; static int col;           /* decoded text, newest on the last line */

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, unsigned v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static char *pi(char *p, int v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (unsigned)v); }

static void show_text(void) { for (int i = 0; i < TL; i++) icap_set_line(2 + i, lines[i]); }

static void add_text(const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (col >= COLS) {                                    /* scroll */
            for (int k = 0; k < TL - 1; k++) for (int j = 0; j <= COLS; j++) lines[k][j] = lines[k + 1][j];
            lines[TL - 1][0] = 0; col = 0;
        }
        if (!(c == ' ' && col == 0)) { lines[TL - 1][col++] = c; lines[TL - 1][col] = 0; }
        TX.txt[TX.n % TX.cap] = c; TX.n++;
    }
}

static int cfg_num(const char *buf, const char *key, float *v)
{
    for (const char *p = buf; *p; p++) {
        if (p != buf && p[-1] != '\n') continue;
        const char *k = key, *q = p;
        while (*k && *q == *k) { k++; q++; }
        if (*k || *q != '=') continue;
        q++;
        float x = 0, sc = 0; int neg = 0;
        if (*q == '-') { neg = 1; q++; }
        for (; (*q >= '0' && *q <= '9') || *q == '.'; q++) {
            if (*q == '.') { sc = 1; continue; }
            x = x * 10 + (float)(*q - '0'); if (sc) sc *= 10;
        }
        *v = (neg ? -x : x) / (sc ? sc : 1);
        return 1;
    }
    return 0;
}

int app_main(const struct icap_svc *svc)
{
    char l[COLS + 8], *p;
    icap_use(svc);
    icap_clear();
    for (int i = 0; i < 8 && ENGINE.id[i]; i++) TX.eng[i] = ENGINE.id[i];
    p = ps(l, "HELLBILLY " APPNAME " v0.1 - "); p = ps(p, ENGINE.name); *p = 0;
    icap_set_line(0, l);

    cwl_cfg_t cfg; cwl_cfg_default(&cfg);
    static char cb[512];
    int fd = icap_open("CWLAB.CFG", ICAP_O_READ);
    if (fd >= 0) {
        int k = icap_read(fd, cb, sizeof cb - 1); icap_close(fd);
        cb[k > 0 ? k : 0] = 0;
        float v;
        if (cfg_num(cb, "tone", &v)) cfg.tone_hz = v;
        if (cfg_num(cb, "tmin", &v)) cfg.tone_min = v;
        if (cfg_num(cb, "tmax", &v)) cfg.tone_max = v;
        if (cfg_num(cb, "wpm", &v)) cfg.wpm = v;
        if (cfg_num(cb, "lm", &v)) cfg.lm = v;
        if (cfg_num(cb, "matched", &v)) cfg.matched = v != 0;
    }

    void *st = icap_heap();
    uint32_t need = (ENGINE.state_bytes + 7) & ~7u;
    if (!st || icap_heap_size() < need) {
        p = ps(l, "need "); p = pu(p, need / 1024); p = ps(p, " KB heap, have "); p = pu(p, icap_heap_size() / 1024);
        p = ps(p, " KB (B-ICAT: t2exec=1)"); *p = 0;
        icap_set_line(1, l);
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 1;
    }
#ifdef CWL_NN_BLOB
    {   /* the network's weights: CWNN.BIN from the app folder into the heap, after the engine state */
        uint8_t *wb = (uint8_t *)st + need;
        uint32_t room = icap_heap_size() - need, got = 0;
        int wf = icap_open("CWNN.BIN", ICAP_O_READ);
        if (wf >= 0) {
            int k;
            while (got < room && (k = icap_read(wf, wb + got, room - got > 4096 ? 4096 : (int)(room - got))) > 0) got += (uint32_t)k;
            icap_close(wf);
        }
        if (wf < 0 || cwl_nn_set_blob(wb, got) != 0) {
            icap_set_line(1, wf < 0 ? "CWNN.BIN not found in \\IC-705\\Apps" : "CWNN.BIN does not match this app");
            while (!icap_should_stop()) icap_sleep_ms(200);
            return 1;
        }
    }
#endif
    ENGINE.init(st, &cfg);
    if (icap_audio_rate() != CWL_FS) { icap_set_line(1, "RX audio is not 8 kHz"); }

    static int16_t buf[256];
    static char out[256];
    uint32_t t_stat = 0, samples = 0;
    while (!icap_should_stop()) {
        int k = icap_audio_read(buf, 256);
        if (k > 0) {
            samples += (uint32_t)k;
            int n = ENGINE.run(st, buf, k, out, sizeof out);
            if (n > 0) { add_text(out, n); show_text(); }
        } else icap_sleep_ms(10);
        if (icap_ticks() - t_stat > 500) {
            t_stat = icap_ticks();
            cwl_stat_t s; ENGINE.stat(st, &s);
            p = l;
            if (s.locked) { p = ps(p, "tone "); p = pu(p, (unsigned)(s.tone_hz + 0.5f)); p = ps(p, " Hz  "); }
            else p = ps(p, "searching...  ");
            if (s.wpm > 0) { p = pu(p, (unsigned)(s.wpm + 0.5f)); p = ps(p, " WPM  "); }
            p = ps(p, "sig "); p = pi(p, (int)s.snr_db); p = ps(p, " dB  ");
            p = ps(p, s.mark ? "#" : "-"); p = ps(p, "  "); p = pu(p, samples / CWL_FS); p = ps(p, " s");
            *p = 0; icap_set_line(1, l);
        }
    }
    int n = ENGINE.flush(st, out, sizeof out);
    if (n > 0) add_text(out, n);
    return 0;
}
