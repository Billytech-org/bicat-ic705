/* SYSMON v0.3 -- Hellbilly ICAP / B-ICAT app: the radio's resources as B-ICAT measures them (API 22).
 * B-ICAT measures all the time, whatever app runs (only one app runs at a time, so the measuring cannot live in an
 * app); SYSMON shows it, and tools/bicat_stats.py shows the same on a PC. Pages (touch the panel: next page):
 *   CPU     busy %, B-ICAT %, the app %, the busiest RTX tasks (sampled every 0.75 ms in the audio interrupt)
 *   MEMORY  app window / stack (high water) / heap, module, B-ICAT stack
 *   I/O     receive overruns, TX underruns, SD writes / bytes / slowest write, log status
 *   RADIO   frequency, mode, S-meter, TX, GPS fix and locator
 * Logging to the card: BICAT.CFG sysmon=N (SETTINGS > SYSMON log) - B-ICAT writes LOGS\SYSMON.CSV, so it keeps
 * logging while other apps run. On an older B-ICAT (no statistics) SYSMON shows the memory window only. */
#include "app_api.h"
#include "bicat.h"
#include "sysmon_ram.h"
#include "bicat_tasks.h"

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[11]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static char *px(char *p, uint32_t v) { p = ps(p, "0x"); for (int s = 28; s >= 0; s -= 4) *p++ = "0123456789abcdef"[(v >> s) & 15]; return p; }
static char *pk(char *p, uint32_t b) { p = pu(p, b / 1024); return ps(p, " KiB"); }
static char *pp(char *p, uint32_t a, uint32_t n) { p = pu(p, n ? a * 100u / n : 0u); return ps(p, "%"); }
static void out(int i, char *l, char *p) { *p = 0; icap_set_line(i, l); }

static const char *const MODES[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "?", "DV" };

static void page(int pg, const struct bicat_stats *s)
{
    char l[72], *p;
    for (int i = 1; i < 8; i++) icap_set_line(i, "");
    if (pg == 0) {
        uint32_t n = s->cpu_n;
        p = ps(l, "CPU  busy "); p = pp(p, n - s->cpu[s->idle_id], n); p = ps(p, "   B-ICAT "); p = pp(p, s->cpu[s->bicat_id], n);
        if (s->app_id) { p = ps(p, "   app "); p = pp(p, s->cpu[s->app_id], n); }
        { uint32_t u, t; int r = sysmon_ram(s, &u, &t); if (r >= 0) { p = ps(p, "   RAM "); p = pu(p, (uint32_t)r); *p++ = '%'; } }
        out(1, l, p);
        p = ps(l, "busiest tasks: ");
        {   uint16_t c[BICAT_STATS_NTASK]; for (int i = 0; i < BICAT_STATS_NTASK; i++) c[i] = s->cpu[i];
            for (int k = 0; k < 5; k++) {
                int b = 0; for (int i = 1; i < BICAT_STATS_NTASK; i++) if (c[i] > c[b]) b = i;
                if (!c[b]) break;
                {   const char *tn = bicat_task_name((uint32_t)b, s->idle_id, s->bicat_id, s->app_id);   /* role names (E140) */
                    if (tn) p = ps(p, tn); else { *p++ = 't'; p = pu(p, (uint32_t)b); } }
                *p++ = ':'; p = pp(p, c[b], n); *p++ = ' '; c[b] = 0;
            }
        }
        out(2, l, p);
        p = ps(l, "samples/s "); p = pu(p, n); p = ps(p, s->cpu_ctx == 0x12 ? "  (sampled at each interrupt)" : "  (sampler not active)"); out(3, l, p);
    } else if (pg == 1) {
        struct icap_meminfo mi; uint32_t u, t; int r = sysmon_ram(s, &u, &t);
        if (r >= 0) { p = ps(l, "RAM "); p = pu(p, (uint32_t)r); p = ps(p, "% in use: "); p = pk(p, u); p = ps(p, " of "); p = pk(p, t);
                      p = ps(p, " (window + stack + heap)"); out(1, l, p); }
        if (icap_mem_info(&mi) == 0) {
            p = ps(l, "app window "); p = px(p, mi.app_base); *p++ = ' '; p = pk(p, mi.app_limit - mi.app_base);
            p = ps(p, "   image+bss "); p = pk(p, mi.bss_end - mi.app_base); out(2, l, p);
        }
        p = ps(l, "app stack "); p = pu(p, s->app_stack_used); *p++ = '/'; p = pu(p, s->app_stack_size); p = ps(p, " B"); out(3, l, p);
        p = ps(l, "heap "); p = pu(p, s->heap_used_kb); p = ps(p, " KiB used of "); p = pk(p, icap_heap_size()); p = ps(p, s->heap_t2 ? " (tier-2)" : ""); out(4, l, p);
        p = ps(l, "module "); p = pu(p, s->module_bytes); p = ps(p, " B   B-ICAT stack "); p = pu(p, s->bicat_stack_used); p = ps(p, "/4096 B"); out(5, l, p);
    } else if (pg == 2) {
        p = ps(l, "RX overruns "); p = pu(p, s->rx_overruns_s); p = ps(p, "/s  total "); p = pu(p, s->rx_overruns); out(1, l, p);
        p = ps(l, "TX underruns "); p = pu(p, s->tx_under_s); p = ps(p, "/s  speaker underruns "); p = pu(p, s->spk_under_s); p = ps(p, "/s"); out(2, l, p);
        p = ps(l, "SD "); p = pu(p, s->sd_writes_s); p = ps(p, " writes/s "); p = pu(p, s->sd_bytes_s); p = ps(p, " B/s  slowest "); p = pu(p, s->sd_max_ms_s); p = ps(p, " ms");
        if (s->version >= 3 && s->sd_total_mb) { p = ps(p, s->sd_full ? "  FULL " : "  free "); p = pu(p, s->sd_free_mb); p = ps(p, " MB"); }
        out(3, l, p);
        p = ps(l, "SD total "); p = pu(p, s->sd_writes); p = ps(p, " writes "); p = pk(p, s->sd_bytes); p = ps(p, "  max "); p = pu(p, s->sd_max_ms); p = ps(p, " ms  errors "); p = pu(p, s->sd_errors); out(4, l, p);
        p = ps(l, "SYSMON.CSV lines "); p = pu(p, s->log_lines); p = ps(p, "  dropped "); p = pu(p, s->log_dropped); p = ps(p, "  (SETTINGS: SYSMON log)"); out(5, l, p);
    } else {
        p = ps(l, "freq "); p = pu(p, s->freq_hz / 1000u); *p++ = '.'; { uint32_t r = s->freq_hz % 1000u; *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); }
        p = ps(p, " kHz  "); p = ps(p, MODES[(s->mode >> 4) < 10 ? s->mode >> 4 : 8]); p = ps(p, "  S-meter "); p = pu(p, s->smeter);
        p = ps(p, s->tx == 1 ? "  TX (app)" : s->tx ? "  TX" : ""); out(1, l, p);
        if (s->gps_fix) {
            p = ps(l, "GPS fix  "); int32_t a = s->lat_e5, o = s->lon_e5;
            if (a < 0) { *p++ = '-'; a = -a; } p = pu(p, (uint32_t)a / 100000u); *p++ = '.'; { uint32_t f = (uint32_t)a % 100000u; for (uint32_t d = 10000; d; d /= 10) *p++ = (char)('0' + f / d % 10); }
            p = ps(p, "  ");
            if (o < 0) { *p++ = '-'; o = -o; } p = pu(p, (uint32_t)o / 100000u); *p++ = '.'; { uint32_t f = (uint32_t)o % 100000u; for (uint32_t d = 10000; d; d /= 10) *p++ = (char)('0' + f / d % 10); }
            p = ps(p, "  locator "); p = ps(p, s->locator); out(2, l, p);
        } else { p = ps(l, "GPS: no fix"); out(2, l, p); }
    }
}

void sysmon_full_init(const struct bicat_gfx *g);
void sysmon_full_draw(const struct bicat_stats *s, int log_s);
int  sysmon_full_hit(int x, int y);
void sysmon_full_about(void);

int app_main(const struct icap_svc *svc)
{
    static const char *const TITLE[] = { "SYSMON  CPU", "SYSMON  MEMORY", "SYSMON  I/O + SD", "SYSMON  RADIO + GPS" };
    icap_use(svc);
    icap_clear();
    const struct bicat_stats *s = bicat_stats();
    if (!s) {
        char l[64], *p; struct icap_meminfo mi;
        icap_set_line(0, "SYSMON v0.3 (needs B-ICAT API 22 for statistics)");
        if (icap_mem_info(&mi) == 0) { p = ps(l, "window "); p = px(p, mi.app_base); *p++ = ' '; p = pk(p, mi.app_limit - mi.app_base); *p = 0; icap_set_line(1, l); }
        while (!icap_should_stop()) icap_sleep_ms(200);
        return 0;
    }
    /* full screen ("btop") when B-ICAT can give one (t2exec=1), else the half-screen pages */
    struct bicat_gfx g; int full = bicat_screen_open(&g) == 0, pg = 0, quit = 0;
    if (full) sysmon_full_init(&g);
    int last_on = bicat_sysmon_log(-1) > 0 ? bicat_sysmon_log(-1) : 10;   /* LOG turns this interval back on      */
    uint32_t seq = 0, t_page = icap_ticks();
    struct bicat_input e;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) quit = 1;
            else if (e.type != BICAT_IN_TOUCH_DOWN) continue;
            else if (full && (e.flags & BICAT_INF_GRAB)) {
                int b = sysmon_full_hit(e.x, e.y - g.y);
                if (b == 1) { int cur = bicat_sysmon_log(-1); if (cur > 0) { last_on = cur; bicat_sysmon_log(0); } else bicat_sysmon_log(last_on); seq = 0; }
                else if (b == 2) { bicat_screen_close(); full = 0; seq = 0; icap_clear(); pg = 0; t_page = icap_ticks(); }   /* HALF: CPU page, fresh 6 s */
                else if (b == 3) quit = 1;
                else if (b == 4) { sysmon_full_about(); seq = 0; }
            } else if (!full && (e.flags & BICAT_INF_PANEL)) {
                if (e.x >= 400 && bicat_screen_open(&g) == 0) { sysmon_full_init(&g); full = 1; seq = 0; }   /* FULL */
                else { pg = (pg + 1) % 4; seq = 0; t_page = icap_ticks(); }
            }
        }
        if (!full && icap_ticks() - t_page > 6000) { pg = (pg + 1) % 4; seq = 0; t_page = icap_ticks(); }   /* rotate 6 s */
        if (s->seq != seq) {
            seq = s->seq;
            if (full) sysmon_full_draw(s, bicat_sysmon_log(-1));
            else { icap_set_line(0, TITLE[pg]); page(pg, s); icap_set_line(7, "touch: next page   right edge: FULL"); }
        }
        icap_sleep_ms(50);
    }
    if (full) bicat_screen_close();
    return 0;
}
