/* SYSMON v0.3 full screen ("btop" style): CPU history graph, busiest tasks as bars, memory bars, SD / audio rates
 * with history, radio + GPS line, buttons LOG (SYSMON.CSV on / off) HALF EXIT. Drawn into B-ICAT's full screen
 * (bicat_screen_open, 480 x 252 under Icom's status bar). Everything comes from B-ICAT's statistics block. */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "../common/about.h"
#include "sysmon_ram.h"
#include "bicat_tasks.h"

#define HN 60                                           /* history: 60 s                                         */
static uint8_t h_busy[HN], h_sd[HN]; static int h_w;    /* busy %, SD KB/s (capped 255)                         */
static struct gfx_surf S;

#define BG    GFX_ARGB(0xff, 0x0c, 0x10, 0x14)
#define BOX   GFX_ARGB(0xff, 0x3a, 0x44, 0x50)
#define INK   GFX_ARGB(0xff, 0xe8, 0xe8, 0xe8)
#define DIM   GFX_ARGB(0xff, 0x8a, 0x94, 0x9e)
#define ACC   GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define GRN   GFX_ARGB(0xff, 0x40, 0xd0, 0x70)
#define YEL   GFX_ARGB(0xff, 0xe8, 0xc8, 0x30)
#define RED   GFX_ARGB(0xff, 0xf0, 0x48, 0x40)
#define CYN   GFX_ARGB(0xff, 0x40, 0xb8, 0xe8)

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[11]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }
static gfx_px heat(uint32_t pct) { return pct < 50 ? GRN : pct < 80 ? YEL : RED; }

static int bar_idle;                                    /* the idle task's bar: free CPU, drawn neutral          */
static void bar(int x, int y, int w, uint32_t pct, const char *label, const char *val)
{
    if (pct > 100) pct = 100;
    gfx_text(&S, x, y, label, GFX_FONT_S, DIM);
    int bx = x + 64, bw = w - 64 - 72;
    gfx_frame(&S, bx, y + 3, bw, 10, BOX);
    if (pct) gfx_fill(&S, bx + 1, y + 4, (int)((uint32_t)(bw - 2) * pct / 100u), 8, bar_idle ? DIM : heat(pct));
    gfx_text(&S, bx + bw + 6, y, val, GFX_FONT_S, INK);
}
static void graph(int x, int y, int w, int h, const uint8_t *hist, uint32_t full, gfx_px c)
{
    gfx_frame(&S, x, y, w, h, BOX);
    int step = (w - 2) / HN;
    for (int i = 0; i < HN; i++) {
        uint32_t v = hist[(h_w + i) % HN]; if (v > full) v = full;
        int bh = (int)(v * (uint32_t)(h - 2) / full);
        if (bh) gfx_fill(&S, x + 1 + i * step, y + h - 1 - bh, step - 1 > 0 ? step - 1 : 1, bh, c);
    }
}
static const char *tname(const struct bicat_stats *s, int i, char *b)
{
    if (s->app_id && i == (int)s->app_id) { int k = 0; for (; k < 8 && s->app_file[k] && s->app_file[k] != '.'; k++) b[k] = s->app_file[k]; b[k] = 0; return b; }
    const char *n = bicat_task_name((uint32_t)i, s->idle_id, s->bicat_id, 0);   /* Icom's tasks by role (E140) */
    if (n) return n;
    char *p = ps(b, "task "); p = pu(p, (uint32_t)i); *p = 0; return b;
}

/* buttons on the bottom row (screen coordinates relative to the surface) */
#define BY 226                                   /* buttons end at 250 (screen 252 high, API 28) */
#define BH 24
static void button(int i, const char *t, gfx_px c)
{
    int x = 4 + i * 160; gfx_fill(&S, x, BY, 152, BH, c); gfx_text(&S, x + (152 - gfx_text_w(t, GFX_FONT_S)) / 2, BY + 4, t, GFX_FONT_S, INK);
}
int sysmon_full_hit(int x, int y) { return y < 18 ? 4 : y >= BY && y < BY + BH ? 1 + x / 160 : 0; }   /* 1 LOG, 2 HALF, 3 EXIT, 4 ABOUT */
void sysmon_full_about(void)
{
    static const char *const L[] = { "What B-ICAT measures all the time:", "CPU per task, memory, audio, SD card,", "radio and GPS. LOG writes SYSMON.CSV;",
                                     "bicat_stats.py reads it on a PC.", "HALF: four small pages in the panel.", "Details: docs/SYSMON.md" };
    about_show(&S, "SYSMON", "0.3", "sysmon", L, 6);
}

void sysmon_full_init(const struct bicat_gfx *g) { S.px = g->px; S.w = g->w; S.h = g->h; S.stride = g->stride; }

void sysmon_full_draw(const struct bicat_stats *s, int log_s)
{
    char l[96], t[16], *p;
    uint32_t n = s->cpu_n ? s->cpu_n : 1u, busy = s->cpu_n ? 100u - s->cpu[s->idle_id] * 100u / n : 0u;
    h_busy[h_w] = (uint8_t)busy; { uint32_t kb = s->sd_bytes_s / 1024u; h_sd[h_w] = (uint8_t)(kb > 255 ? 255 : kb); } h_w = (h_w + 1) % HN;
    gfx_fill(&S, 0, 0, S.w, S.h, BG);
    /* title */
    p = ps(l, "SYSMON  up "); { uint32_t u = s->uptime_s; p = pu(p, u / 3600u); *p++ = ':'; *p++ = (char)('0' + u / 600u % 6u); *p++ = (char)('0' + u / 60u % 10u); *p++ = ':'; *p++ = (char)('0' + u % 60u / 10u); *p++ = (char)('0' + u % 10u); }
    p = ps(p, "   app "); { int k = 0; for (; k < 12 && s->app_file[k]; k++) *p++ = s->app_file[k]; } *p = 0;
    gfx_text(&S, 4, 0, l, GFX_FONT_S, ACC);
    gfx_text(&S, S.w - 12, 0, "?", GFX_FONT_S, DIM);
    /* CPU: big number, history, busiest tasks */
    p = ps(l, "CPU "); p = pu(p, busy); *p++ = '%'; *p = 0; gfx_text(&S, 4, 20, l, GFX_FONT_L, heat(busy));
    uint32_t r_use, r_tot; int ram = sysmon_ram(s, &r_use, &r_tot);       /* the status strip's RAM figure        */
    if (ram >= 0) { p = ps(l, "RAM "); p = pu(p, (uint32_t)ram); *p++ = '%'; *p = 0; } else { p = ps(l, "RAM --"); *p = 0; }
    gfx_text(&S, 128, 20, l, GFX_FONT_L, ram >= 0 ? heat((uint32_t)ram) : DIM);
    graph(4, 48, 244, 60, h_busy, 100u, CYN);
    gfx_text(&S, 172, 50, "last 60 s", GFX_FONT_S, DIM);                 /* after the graph: never painted over  */
    {   uint16_t c[BICAT_STATS_NTASK]; for (int i = 0; i < BICAT_STATS_NTASK; i++) c[i] = s->cpu[i];
        for (int k = 0; k < 6; k++) {
            int b = 0; for (int i = 1; i < BICAT_STATS_NTASK; i++) if (c[i] > c[b]) b = i;
            if (!c[b]) break;
            uint32_t pc = c[b] * 100u / n; p = pu(t, pc); *p++ = '%'; *p = 0;
            char nb[16]; bar_idle = b == (int)s->idle_id; bar(256, 20 + k * 15, 220, pc, tname(s, b, nb), t); bar_idle = 0; c[b] = 0;
        }
    }
    /* memory */
    gfx_hline(&S, 0, 112, S.w, BOX);
    gfx_text(&S, 4, 116, "MEMORY", GFX_FONT_S, ACC);
    if (ram >= 0) { p = ps(l, "RAM "); p = pu(p, (uint32_t)ram); p = ps(p, "%  "); p = pu(p, r_use / 1024u); *p++ = '/';
                    p = pu(p, r_tot / 1024u); p = ps(p, "K in use (app + stack + heap)"); *p = 0;
                    gfx_text(&S, 64, 116, l, GFX_FONT_S, INK); }
    p = pu(l, s->app_stack_used); *p++ = '/'; p = pu(p, s->app_stack_size / 1024u); p = ps(p, "K"); *p = 0;
    bar(4, 134, 236, s->app_stack_size ? s->app_stack_used * 100u / s->app_stack_size : 0u, "stack", l);
    p = pu(l, s->bicat_stack_used); p = ps(p, "/4K"); *p = 0;
    bar(4, 150, 236, s->bicat_stack_used * 100u / 4096u, "B-ICAT", l);
    p = pu(l, s->module_bytes / 1024u); p = ps(p, "/248K"); *p = 0;
    bar(244, 134, 232, s->module_bytes * 100u / (248u * 1024u), "module", l);
    {   struct icap_meminfo mi;
        if (icap_mem_info(&mi) == 0) { uint32_t w = mi.app_limit - mi.app_base, u = mi.bss_end - mi.app_base;
            p = pu(l, u / 1024u); *p++ = '/'; p = pu(p, w / 1024u); p = ps(p, "K"); *p = 0;
            bar(244, 150, 232, w ? u * 100u / w : 0u, "app win", l); } }
    /* I/O */
    gfx_hline(&S, 0, 168, S.w, BOX);
    p = ps(l, "SD "); p = pu(p, s->sd_writes_s); p = ps(p, " wr/s "); p = pu(p, s->sd_bytes_s / 1024u); p = ps(p, " KB/s  max ");
    p = pu(p, s->sd_max_ms_s); p = ps(p, " ms  err "); p = pu(p, s->sd_errors);
    int full = s->version >= 3 && s->sd_full;                 /* API 30: free space, FULL = B-ICAT's writing paused */
    if (s->version >= 3 && s->sd_total_mb) { p = ps(p, full ? "  FULL " : "  free "); p = pu(p, s->sd_free_mb); p = ps(p, "M"); }
    *p = 0;
    gfx_text(&S, 4, 172, l, GFX_FONT_S, s->sd_max_ms_s > 100 || full ? RED : INK);
    graph(356, 172, 120, 34, h_sd, 32u, ACC);
    p = ps(l, "RX ovr "); p = pu(p, s->rx_overruns_s); p = ps(p, "/s  TX und "); p = pu(p, s->tx_under_s); p = ps(p, "/s  spk und "); p = pu(p, s->spk_under_s); p = ps(p, "/s"); *p = 0;
    gfx_text(&S, 4, 190, l, GFX_FONT_S, (s->rx_overruns_s || s->tx_under_s) ? RED : INK);
    /* radio + GPS */
    gfx_hline(&S, 0, 208, S.w, BOX);
    static const char *const M[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "RTTY-R", "AM", "FM", "?", "DV" };
    p = pu(l, s->freq_hz / 1000u); *p++ = '.'; { uint32_t r = s->freq_hz % 1000u; *p++ = (char)('0' + r / 100); *p++ = (char)('0' + r / 10 % 10); *p++ = (char)('0' + r % 10); }
    p = ps(p, " kHz "); p = ps(p, M[(s->mode >> 4) < 10 ? s->mode >> 4 : 8]); p = ps(p, "  S "); p = pu(p, s->smeter);
    if (s->tx) p = ps(p, "  TX");
    p = ps(p, "   GPS "); p = ps(p, s->gps_fix ? s->locator : "no fix"); *p = 0;
    gfx_text(&S, 4, 211, l, GFX_FONT_S, INK);
    /* buttons */
    p = ps(l, "LOG "); if (log_s > 0) { p = pu(p, (uint32_t)log_s); p = ps(p, " s"); } else p = ps(p, "OFF"); *p = 0;
    button(0, l, log_s > 0 ? GFX_ARGB(0xff, 0x2c, 0x7a, 0x40) : GFX_ARGB(0xff, 0x2a, 0x2e, 0x34));
    button(1, "HALF", GFX_ARGB(0xff, 0x2a, 0x2e, 0x34));
    button(2, "EXIT", GFX_ARGB(0xff, 0x2a, 0x2e, 0x34));
    bicat_screen_present();
}
