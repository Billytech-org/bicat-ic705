/* B-ICAT log service (API 13): every decoded line an app reports (decode_out: ICAP decoders, FRANKEN, HELL, SSTV)
 * and every transmission (B-ICAT's task sees TX on / off, so forced stops are logged too), time-stamped, in one file
 * per day: \IC-705\Apps\LOGS\YYMMDD.TXT (Apps\YYMMDD.TXT if the folder cannot be used), lines "HH:MM:SS APP FREQ_kHz text". Apps never wait for the card: lines go
 * into RAM rings (decode ring: app task writes, TX ring: B-ICAT task writes), B-ICAT's task appends them every 2 s
 * or when 1 KB is waiting. BICAT.CFG log=0/1 (decodes), txlog=0/1 (transmissions), both on by default; a missing or
 * removed card only drops lines (counted). SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "sd.h"

#define FREQ_HZ (*(volatile const uint32_t *)0x203e20fcu)
int bicat_clock(struct icap_time *t);
uint32_t bicat_ms(void);
extern volatile uint32_t bicat_tx_active;

#define DL 2048u
#define TL 256u
#define dr BICAT_LOG_DR
#define tr BICAT_LOG_TR
static volatile uint32_t dw, drd, tw, trd;
static uint32_t last_flush; static uint8_t tx_was;

static char *pu2(char *p, unsigned v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }

/* append to a log file in \IC-705\Apps\LOGS\ (made if missing); if the folder cannot be used, the Apps folder.
 * ctl.logs_dir: 0 not tried, 1 LOGS works, 2 fallback (after 3 failures LOGS is not tried again until the card
 * is read anew). Used by every B-ICAT log writer (daily log, SPOTS.TXT, ICAPQSO.ADI). */
static uint8_t logs_fail;
int bicat_logs_append(const char *file, uint32_t *fh, uint32_t *size)
{
    char p[48]; int n = 0, k = 0;
    for (const char *s = SD_APPS_DIR; *s; ) p[n++] = *s++;
    k = n;
    if (logs_fail < 3) {
        for (const char *s = "LOGS\\"; *s; ) p[n++] = *s++;
        for (const char *s = file; *s && n < 46; ) p[n++] = *s++;
        p[n] = 0;
        int r = sd_append(p, fh, size);
        if (!r) { bicat_ctl.logs_dir = 1; logs_fail = 0; return 0; }
        if (r == SD_E_FULL) return r;                                    /* card full: paused, not a folder fault */
        if (++logs_fail >= 3) bicat_ctl.logs_dir = 2;
    }
    n = k;
    if (file[0] >= '0' && file[0] <= '9') p[n++] = 'L';               /* Apps\\LYYMMDD.TXT, not a bare date */
    for (const char *s = file; *s && n < 46; ) p[n++] = *s++;
    p[n] = 0;
    if (sd_append(p, fh, size)) return -1;
    if (bicat_ctl.logs_dir != 1) bicat_ctl.logs_dir = 2;
    return 0;
}

static int fmt(char *l, const char *text)
{
    struct icap_time tm; char *p = l;
    if (!bicat_clock(&tm)) { p = pu2(p, tm.hour); *p++ = ':'; p = pu2(p, tm.min); *p++ = ':'; p = pu2(p, tm.sec); }
    else { const char *q = "--:--:--"; while (*q) *p++ = *q++; }
    *p++ = ' ';
    const char *a = bicat_ctl.app_name; for (int i = 0; i < 8 && a[i]; i++) *p++ = a[i];
    *p++ = ' ';
    uint32_t f = FREQ_HZ; if (f > 470000000u) f = 0;
    p = pu(p, f / 1000u); *p++ = '.'; p = pu2(p, (f % 1000u) / 10u); *p++ = ' ';
    for (int i = 0; text[i] && i < 80; i++) *p++ = (text[i] == '\r' || text[i] == '\n') ? ' ' : text[i];
    *p++ = '\r'; *p++ = '\n';
    return (int)(p - l);
}
static void put(char *ring, uint32_t len, volatile uint32_t *w, volatile uint32_t *r, const char *l, int n)
{
    if (*w - *r + (uint32_t)n > len) { bicat_ctl.log_dropped++; return; }   /* whole lines only                  */
    uint32_t x = *w;
    for (int i = 0; i < n; i++) ring[(x + (uint32_t)i) & (len - 1)] = l[i];
    __asm__ volatile("dmb" ::: "memory");
    *w = x + (uint32_t)n;
}

void bicat_log_decode(const char *text)                  /* app task: decode_out                              */
{
    if (!bicat_ctl.log_dec || !text || !text[0]) return;
    char l[128]; int n = fmt(l, text);
    put(dr, DL, &dw, &drd, l, n);
}

static void flush_ring(uint32_t fh, char *ring, uint32_t len, volatile uint32_t *w, volatile uint32_t *r)
{
    uint32_t a = *r, b = *w;
    __asm__ volatile("dmb" ::: "memory");
    while (a != b) {
        uint32_t o = a & (len - 1), n = b - a;
        if (n > len - o) n = len - o;                                       /* up to the ring's end               */
        if (sd_write(fh, ring + o, n) != (int)n) { bicat_ctl.log_dropped += b - a; break; }
        a += n;
    }
    *r = b;
}

/* B-ICAT task, 20 Hz */
void bicat_log_task(struct bicat_ctl *c)
{
    uint8_t on = (uint8_t)(bicat_tx_active ? 1 : 0);
    if (on != tx_was && c->log_tx) {                                         /* TX on / off                        */
        char t[48], l[128], *p = t;
        if (on) { const char *s = "TX on"; while (*s) *p++ = *s++; }
        else { uint32_t d = c->tx_blocks * 3u / 4u;                       /* 36 samples at 48 kHz = 0.75 ms each  */ const char *s = "TX off "; while (*s) *p++ = *s++;
               p = pu(p, d / 1000u); *p++ = '.'; *p++ = (char)('0' + d / 100u % 10u); *p++ = ' '; *p++ = 's';
               if (c->tx_gate) { s = " gate "; while (*s) *p++ = *s++; p = pu(p, c->tx_gate); } }
        *p = 0;
        put(tr, TL, &tw, &trd, l, fmt(l, t));
    }
    tx_was = on;
    uint32_t fill = (dw - drd) + (tw - trd), now = c->heartbeat;            /* task ticks (50 ms): the audio clock */
    if (!fill || (fill < 1024u && now - last_flush < 40u)) return;          /* stops while transmitting            */
    last_flush = now;
    struct icap_time tm; char name[16], *p = name;
    if (bicat_clock(&tm)) tm.year = 2000, tm.mon = 1, tm.day = 1;
    p = pu2(p, tm.year % 100u); p = pu2(p, tm.mon); p = pu2(p, tm.day);    /* LOGS\YYMMDD.TXT                  */
    for (const char *s = ".TXT"; *s; ) *p++ = *s++;
    *p = 0;
    uint32_t fh, size;
    if (bicat_logs_append(name, &fh, &size)) { c->log_dropped += fill; drd = dw; trd = tw; return; }
    flush_ring(fh, tr, TL, &tw, &trd);
    flush_ring(fh, dr, DL, &dw, &drd);
    sd_close(fh);
    c->log_lines += fill;
}
