/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * as_read.c - the QSO automation's own <APP>.CFG reader (apps/common/autoseq.h, unchanged) on the PC.
 *   as_read FILE        prints what as_cfg_load() keeps (the apps' 768 B buffer), one "key=value" line each, then the
 *                       slots and the Q65 / JS8 own keys as as_cfg_get() returns them (blank: the key is missing).
 * The values are AUTOSET's view (as_cfg_parse_raw keep=1): classic=1 does not overwrite the other keys. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
struct icap_time { uint16_t year; uint8_t mon, day, hour, min, sec, wday; };
struct icap_radio { uint32_t freq_hz, sub_freq_hz; uint8_t mode, is_tx, reserved[2]; };
static int icap_radio_state(struct icap_radio *r) { memset(r, 0, sizeof *r); return 1; }
static FILE *FD; static const char *PATHNAME;
static int f_open(const char *n, int m) { (void)n; if (m) return -1; FD = fopen(PATHNAME, "rb"); return FD ? 0 : -2; }
static int f_read(int fd, void *b, uint32_t n) { (void)fd; return (int)fread(b, 1, n, FD); }
static int f_close(int fd) { (void)fd; fclose(FD); return 0; }
static int f_write(int fd, const void *b, uint32_t n) { (void)fd; (void)b; return (int)n; }
static int clock_now(struct icap_time *t) { memset(t, 0, sizeof *t); return 1; }
#define AS_OPEN(n, m)     f_open(n, m)
#define AS_READ(f, b, n)  f_read(f, b, n)
#define AS_WRITE(f, b, n) f_write(f, b, n)
#define AS_CLOSE(f)       f_close(f)
#define AS_CLOCK(t)       clock_now(t)
#define AS_FREQ()         14074000u
#define AS_OUT(s)         ((void)(s))
#include "../../../apps/common/autoseq.h"

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: as_read FILE\n"); return 2; }
    PATHNAME = argv[1];
    static char cb[768]; struct as_cfg c;
    as_cfg_load(&c, "X.CFG", cb, sizeof cb);                /* the apps' own call: FT8 / FT4 / Q65 / JT4 cb[768] */
    as_cfg_parse_raw(&c, cb, 1);
    for (int i = 0; i < AS_NKEYS; i++) {
        const uint8_t *d = (const uint8_t *)&c + AS_KEYS[i].off;
        printf("%s=%u\n", AS_KEYS[i].k, AS_KEYS[i].w == 1 ? (unsigned)*d : (unsigned)*(const uint16_t *)d);
    }
    printf("inc=%s\nexc=%s\nwatch=%s\ncqw=%s\n", c.inc, c.exc, c.watch, c.cqword);
    static const char *const RAW[] = { "slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7", "slot8",
                                       "q65mode", "wide", "marker", "dec", "speed", "txhz" };
    for (unsigned i = 0; i < sizeof RAW / sizeof RAW[0]; i++) {
        char v[40]; if (!as_cfg_get(cb, RAW[i], v, sizeof v)) v[0] = 0;   /* v[40]: as__slots' buffer */
        printf("%s=%s\n", RAW[i], v);
    }
    return 0;
}
