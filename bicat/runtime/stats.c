/* B-ICAT system statistics (API 22; docs/SYSMON.md). Always running, whatever app is up (only one app runs at a time,
 * so a monitor app could not watch the others: the measuring lives here, SYSMON.APP and tools/bicat_stats.py show it).
 *
 * Stats block at a fixed address (Tier-0 carve 0x20830800, struct bicat_stats in bicat.h), refreshed once a second:
 *   CPU      per RTX task: at every interrupt B-ICAT notes which task was interrupted (hook.S bicat_irq_hook on the
 *            IRQ vector), counts per task id per second; id 0 = RTX kernel / other exception mode.
 *   memory   app image / stack (size, high water) / module / tier-2 heap; B-ICAT task stack high water
 *   audio    receive overruns, TX underruns, speaker underruns (per second and totals)
 *   SD card  every write through B-ICAT (apps' files, logs, recordings): calls, bytes, slowest and total time
 *   radio    frequency, mode, raw S-meter, TX; GPS fix and locator (gps.c)
 * Logging: BICAT.CFG sysmon=N writes one CSV line every N seconds to LOGS\SYSMON.CSV, batched (flushed every 30 s or
 * 1 KB) by B-ICAT's own task - the same single writer as the daily log - and never while transmitting.
 * PC: tools/bicat_stats.py reads the block over CI-V 12 2e (USB, Bluetooth bridge, or Icom's WLAN remote through a
 * virtual serial port) once a second - nothing is pushed, so CI-V is never flooded. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */
#include "bicat.h"
#include "bicat_tasks.h"                               /* E140 task names (SYSMON.CSV busiest_tasks) */

#define ST ((struct bicat_stats *)BICAT_STATS_ADDR)
_Static_assert(sizeof(struct bicat_stats) <= 0x240, "stats block must end before 0x20830a40 (bicat_ctl.h carve map)");
#define RTX_RUN (*(const uint8_t *const volatile *)ICOM_RAM_RTX_RUN)    /* running TCB, task id at +3 (crash.c)          */
#define FREQ_HZ (*(volatile const uint32_t *)0x203e20fcu)
#define SMETER  (*(volatile const uint16_t *)0x203e1ea6u)
uint32_t bicat_ms(void);
int bicat_logs_append(const char *file, uint32_t *fh, uint32_t *size);
int sd_write(uint32_t fh, const void *buf, uint32_t len);
void sd_close(uint32_t fh);
extern volatile uint32_t bicat_tx_active;
void bicat_gps_fill(struct bicat_stats *s);
void sd_space_tick(void);

volatile uint32_t bicat_irq_cnt[BICAT_STATS_NTASK + 1];             /* hook.S bicat_irq_hook: per task, [32] all */
/* sd.c: every write */
static uint32_t sd_calls, sd_bytes, sd_ms, sd_max;
void bicat_stats_sd(uint32_t bytes, uint32_t ms, int err)
{
    sd_calls++; sd_bytes += bytes; sd_ms += ms; if (ms > sd_max) sd_max = ms;
    if (err) ST->sd_errors++;
}

#define LBUF_N 512u                                    /* SYSMON.CSV lines: 512 B in the Tier-0 carve (bicat_ctl.h) */
#define lbuf ((char *)0x2082f200u)
static uint32_t llen, lflush, lnext;
static char *pu(char *p, uint32_t v) { char t[11]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static uint32_t pct(uint32_t a, uint32_t n) { return n ? a * 100u / n : 0u; }
static char *task_tag(char *p, const struct bicat_stats *s, uint32_t id)    /* "main", "dstar", the app's file, "t7" */
{
    if (s->app_id && id == s->app_id) { for (int i = 0; i < 8 && s->app_file[i] && s->app_file[i] != '.'; i++) *p++ = s->app_file[i]; return p; }
    const char *n = bicat_task_name(id, s->idle_id, s->bicat_id, 0);
    if (n) return ps(p, n);
    *p++ = 't'; return pu(p, id);
}

static void log_flush(struct bicat_ctl *c, int force);
static void log_line(struct bicat_ctl *c, struct bicat_stats *s)
{
    if (llen > LBUF_N - 240u) log_flush(c, 1);                          /* no room for a line: write first   */
    if (llen > LBUF_N - 240u) return;                                   /* TX / card busy: this line is lost */
    char *p = lbuf + llen;
    if (!s->log_lines) {                                                      /* header once per start            */
        p = ps(p, "uptime_s,app,cpu_app_pct,cpu_bicat_pct,cpu_busy_pct,rx_overruns,tx_under,sd_writes,sd_bytes,"
                  "sd_max_ms,app_stack_used,app_stack_size,module_bytes,freq_hz,mode,smeter,tx,locator,busiest_tasks,sd_free_mb\r\n");
    }
    uint32_t idle = s->cpu[s->idle_id];
    p = pu(p, s->uptime_s); *p++ = ',';
    for (int i = 0; i < 12 && s->app_file[i] && s->app_file[i] != '.'; i++) *p++ = s->app_file[i];
    *p++ = ','; p = pu(p, s->app_id ? pct(s->cpu[s->app_id], s->cpu_n) : 0u); *p++ = ',';
    p = pu(p, pct(s->cpu[s->bicat_id], s->cpu_n)); *p++ = ',';
    p = pu(p, s->cpu_n ? 100u - pct(idle, s->cpu_n) : 0u); *p++ = ',';
    p = pu(p, s->rx_overruns_s); *p++ = ','; p = pu(p, s->tx_under_s); *p++ = ',';
    p = pu(p, s->sd_writes_s); *p++ = ','; p = pu(p, s->sd_bytes_s); *p++ = ','; p = pu(p, s->sd_max_ms_s); *p++ = ',';
    p = pu(p, s->app_stack_used); *p++ = ','; p = pu(p, s->app_stack_size); *p++ = ','; p = pu(p, s->module_bytes); *p++ = ',';
    p = pu(p, s->freq_hz); *p++ = ','; p = pu(p, s->mode); *p++ = ','; p = pu(p, s->smeter); *p++ = ',';
    p = pu(p, s->tx); *p++ = ','; p = ps(p, s->locator); *p++ = ',';
    {   uint16_t c[BICAT_STATS_NTASK]; for (int i = 0; i < BICAT_STATS_NTASK; i++) c[i] = s->cpu[i];   /* top 3 tasks */
        c[s->idle_id < BICAT_STATS_NTASK ? s->idle_id : 0] = 0;
        for (int k = 0; k < 3; k++) {
            uint32_t b = 0; for (uint32_t i = 1; i < BICAT_STATS_NTASK; i++) if (c[i] > c[b]) b = i;
            uint32_t q = pct(c[b], s->cpu_n); if (!q) break;
            if (k) *p++ = ' ';
            p = task_tag(p, s, b); *p++ = ':'; p = pu(p, q); c[b] = 0;
        }
    }
    *p++ = ','; p = pu(p, s->sd_free_mb);
    *p++ = '\r'; *p++ = '\n';
    llen = (uint32_t)(p - lbuf); s->log_lines++;
}

static void log_flush(struct bicat_ctl *c, int force)
{
    if (!llen || bicat_tx_active) return;                                     /* never while transmitting         */
    if (!force && llen < LBUF_N - 200u && c->heartbeat - lflush < 600u) return;  /* 30 s or nearly full           */
    lflush = c->heartbeat;
    uint32_t fh, size;
    if (bicat_logs_append("SYSMON.CSV", &fh, &size)) { ST->log_dropped += llen; llen = 0; return; }
    sd_write(fh, lbuf, llen); sd_close(fh); llen = 0;
}

/* B-ICAT task, every tick (20 Hz) */
void bicat_stats_task(struct bicat_ctl *c)
{
    struct bicat_stats *s = ST;
    static uint32_t last, rx0, tx0, spk0;
    if (s->magic != BICAT_STATS_MAGIC) {                                      /* carve RAM is not zeroed at boot  */
        uint8_t *b = (uint8_t *)s; for (uint32_t i = 0; i < sizeof *s; i++) b[i] = 0;
        s->magic = BICAT_STATS_MAGIC; s->version = BICAT_STATS_VERSION; s->size = sizeof *s;
        rx0 = c->overruns; tx0 = c->tx_under; spk0 = c->spk_under; last = c->heartbeat;
    }
    if (c->heartbeat - last < 20u) { log_flush(c, 0); return; }               /* once a second                    */
    last = c->heartbeat;
    s->uptime_s++;
    static uint32_t prev[BICAT_STATS_NTASK + 1];
    uint32_t n = bicat_irq_cnt[BICAT_STATS_NTASK] - prev[BICAT_STATS_NTASK]; prev[BICAT_STATS_NTASK] += n;
    s->cpu_n = n; s->cpu_ctx = 0x12u;                                         /* sampled at IRQ entry             */
    uint32_t best = 0, bi = 0;
    for (int i = 0; i < BICAT_STATS_NTASK; i++) {
        uint32_t k = bicat_irq_cnt[i] - prev[i]; prev[i] += k;
        s->cpu[i] = (uint16_t)(k > 65535u ? 65535u : k); if (k > best) { best = k; bi = (uint32_t)i; }
    }
    if (!s->idle_id && s->uptime_s > 30u && c->app_state != 2) s->idle_id = bi;   /* busiest task when idle = idle  */
    s->app_id = c->app_state == 2 ? c->app_task : 0; s->bicat_id = c->task_id;
    s->app_state = c->app_state;
    for (int i = 0; i < 12; i++) s->app_file[i] = c->app_file[i];
    s->app_stack_size = c->app_stack_size; s->app_stack_used = c->app_stack_used;
    s->module_bytes = c->mod_state == 2 ? c->mod_size : 0; s->heap_t2 = c->heap_t2;
    {   const uint32_t *w = (const uint32_t *)0x2082f400u; uint32_t k = 4;     /* B-ICAT task stack (task.c paint);  */
        while (k < 1024u && w[k] == 0xA5A5A5A5u) k++;                       /* RTX check words at the bottom      */
        s->bicat_stack_used = 4096u - k * 4u; }
    {   extern volatile uint32_t bicat_audio_reads; static uint32_t r0;       /* only while the app reads audio */
        int reading = c->app_state == 2 && bicat_audio_reads != r0; r0 = bicat_audio_reads;
        s->rx_overruns_s = reading ? c->overruns - rx0 : 0u; }
    rx0 = c->overruns; s->rx_overruns += s->rx_overruns_s;
    s->tx_under_s = c->tx_under - tx0; tx0 = c->tx_under;
    s->spk_under_s = c->spk_under - spk0; spk0 = c->spk_under;
    s->sd_writes_s = sd_calls; s->sd_bytes_s = sd_bytes; s->sd_ms_s = sd_ms; s->sd_max_ms_s = sd_max;
    s->sd_writes += sd_calls; s->sd_bytes += sd_bytes; if (sd_max > s->sd_max_ms) s->sd_max_ms = sd_max;
    sd_calls = sd_bytes = sd_ms = sd_max = 0;
    s->freq_hz = FREQ_HZ; s->mode = *(volatile uint8_t *)0x203e212fu; s->smeter = SMETER;
    s->tx = bicat_tx_active ? 1u : (*(volatile uint8_t *)0x203806f4u & 0xa0u) ? 2u : 0u;
    bicat_gps_fill(s);
    {   volatile const uint8_t *r = (volatile const uint8_t *)0x203e1eceu;          /* A7: docs/BICAT.md, RAM diff  */
        s->pbt_in_hz = (int16_t)(r[0] | r[1] << 8); s->pbt_out_hz = (int16_t)(r[2] | r[3] << 8);
        s->pb_lo_hz = (uint16_t)(r[4] | r[5] << 8); s->pb_hi_hz = (uint16_t)(r[6] | r[7] << 8); s->bw_hz = (uint16_t)(r[8] | r[9] << 8);
        s->filter = (uint8_t)((*(volatile uint8_t *)0x203e212fu & 0x0fu) + 1u); s->data = *(volatile uint8_t *)0x203e2130u & 1u;
        s->utc_ok = (*(volatile uint8_t *)ICOM_RAM_GPS_FLAGS >> 3) & 1u;                  /* BI1BIF: UTC valid bit         */
        for (int i = 0; i < 6; i++) { s->utc_date[i] = *(volatile char *)(0x205dc8ecu + i); s->utc_time[i] = *(volatile char *)(0x205dc8f2u + i); }
        s->cw_pitch_hz = (uint16_t)(*(volatile uint8_t *)0x203eb127u | *(volatile uint8_t *)0x203eb128u << 8); }
    s->heap_used_kb = (uint16_t)(c->app_state == 2 ? (c->heap_used + 1023u) / 1024u : 0u);
    sd_space_tick();                                                          /* card-full protection (sd.c)     */
    {   uint32_t f = c->sd_free > c->sd_used ? c->sd_free - c->sd_used : 0u;   /* MiB; 0 = no figure            */
        s->sd_free_mb = c->sd_total ? f >> 11 : 0u; s->sd_total_mb = c->sd_total >> 11;
        s->sd_reserve_mb = c->sd_total ? c->sd_reserve >> 11 : 0u; s->sd_full = c->sd_full; s->sd_refused = c->sd_refused; }
    s->seq++;
    if (c->sysmon_s) {
        if (!lnext || s->uptime_s >= lnext) { log_line(c, s); lnext = s->uptime_s + c->sysmon_s; }
        log_flush(c, 0);
    } else if (llen) log_flush(c, 1);
}
