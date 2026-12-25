/* B-ICAT built-in screens (API 17; docs/BOOT_AND_MODES_SPEC.md): available with or without an SD card.
 *   menu    B-ICAT / STATUS / ABOUT (+ APPS when LAUNCH.APP is on the card)
 *   B-ICAT  the always-running B-ICAT screen: console lines, card state, running app, FRNK needs-card text
 *   STATUS  system state (what SYSMON shows, plus TX arming, rxwide, dev link)
 *   ABOUT   about box, scrolled with the up / down arrows
 * A 400 x 144 pop-up on GR3 drawn in B-ICAT's overlay buffer (480 x 120 x 2 bytes = 400 x 144 x 2 bytes), so it
 * needs no memory of its own and never touches what an app uses. While it is open it takes every touch and key
 * (input.c); EXIT key, the EXIT button or a right click closes it. Drawn from B-ICAT's task (overlay.c). */
#include <stdint.h>
#include "frank_ui.h"
#include "bicat_ctl.h"
#include "icom_addr.h"                       /* Icom addresses of this firmware variant */
#include "bicat.h"
#include "sd.h"

#define VDC5      0xFCFF7400u
#define R(off)    (*(volatile uint32_t *)(VDC5 + (off)))
#define GR2       0x300u
#define GR3       0x380u
#define UPDATE    0x00u
#define FLM_RD    0x04u
#define FLM1      0x08u
#define FLM2      0x0cu
#define FLM3      0x10u
#define FLM4      0x14u
#define FLM5      0x18u
#define FLM6      0x1cu
#define AB1       0x20u
#define AB2       0x24u
#define AB3       0x28u
#define FMT_ARGB4444 3u
#define BUF   ((gfx_px *)0x20810000)               /* the overlay buffer (panel off while the pop-up is open) */
#define PW 400
#define PH 144
#define PX 40
#define PY 64
#define LINES 6                                    /* text lines visible                                  */

#define C_BG   GFX_ARGB(0xff, 0x14, 0x18, 0x1e)
#define C_BAR  GFX_ARGB(0xff, 0x24, 0x2c, 0x36)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_EDGE GFX_ARGB(0xff, 0x70, 0x78, 0x84)

/* The card list and the credits differ per release line (build.sh BICAT_LINE): the own-code line (prj, built by
 * tools/mkrelease_prj.py) carries only own apps, so it names no third-party code; the original line keeps the
 * credits for the third-party apps and libraries on its card. */
#ifdef BICAT_LINE_PRJ
#define ABOUT_CARD \
" FRANKEN-Verter  FRNK: DMR NXDN P25 YSF M17\n" \
" B-Bit 2 CWDX    keyboard modes, CW skimmer\n" \
" FT8 FT4 Q65 JT4 PI4 WSPR JS8  weak signal\n" \
" HELL SSTV WEFAX FreeDV  pictures, voice\n" \
" NAVTEX POCSAG ACARS  receive; SYSMON NIXIE\n"
#define ABOUT_CREDITS \
"CREDITS\n" \
" B-ICAT, FRANKEN-Verter, B-Bit: Hellbilly\n" \
" Apps of this release: own code. Data and\n" \
" third-party terms: the files on the card.\n" \
" App format compatible with ICAP (SQ6EMM)\n" \
" Icom and IC-705 are trademarks of Icom Inc.\n" \
" Not affiliated with or endorsed by Icom.\n"
#else
#define ABOUT_CARD \
" FRANKEN-Verter  FRNK: DMR NXDN P25 YSF\n" \
" B-Bit           PSK31 RTTY CW terminal\n" \
" FT8 JT4 PI4 WSPR  weak-signal decoders\n" \
" HELL SSTV       transmit apps\n" \
" NIXIE AUDMON SYSMON  tools\n"
#define ABOUT_CREDITS \
"CREDITS\n" \
" B-ICAT, FRANKEN-Verter, B-Bit: Hellbilly\n" \
" ICAP SDK, decoder apps: sq6emm (MIT/GPL-3)\n" \
" MMDVM, MMDVMHost: G4KLX et al. (GPL-2)\n" \
" Vocoders: mbelib-neo authors (GPL-2+)\n" \
" ft8_lib: Karlis Goba (MIT)\n" \
" Icom and IC-705 are trademarks of Icom Inc.\n" \
" Not affiliated with or endorsed by Icom.\n"
#endif

static const char ABOUT[] =
"B-ICAT for the IC-705                     API 34\n"
"Application runtime added to Icom firmware\n"
ICOM_FW_NAME ". Icom's own functions are unchanged;\n"
"B-ICAT adds apps, modes and tools on top.\n"
"\n"
"BUILT IN (in the radio's firmware)\n"
" B-ICAT screen, STATUS, ABOUT, the HOMEBREW\n"
" button, keyboard / mouse, logging,\n"
" extended receive, developer link.\n"
"\n"
"ON THE SD CARD (\\IC-705\\Apps)\n"
ABOUT_CARD
"\n"
"CONTROLS\n"
" MENU > HOMEBREW  apps and these screens\n"
" QUICK > B-ICAT   app list (UI style)\n"
" Hold mode box    digital-mode apps\n"
" MODE > FRNK      FRANKEN-Verter\n"
" EXIT             closes an app or this box\n"
"\n"
"TRANSMIT\n"
" Apps transmit only when the owner allows it\n"
" (SETTINGS or tx=1). Icom's band limits apply.\n"
"\n"
ABOUT_CREDITS;

static volatile int16_t tx_, ty_; static volatile uint8_t tap;     /* touch from input.c (panel coordinates) */
static int top, dirty = 1;

void bicat_builtin_touch(int x, int y) { tx_ = (int16_t)x; ty_ = (int16_t)y; tap = 1; }
void rt_builtin_open(uint32_t id) { bicat_ctl.bi_screen = id; top = 0; dirty = 1; }
void bicat_builtin_close(void) { bicat_ctl.bi_screen = 0; }

static void gr3_window(void)
{
    uint32_t vs = R(GR2 + AB2) >> 16 & 0x7ff, hs = R(GR2 + AB3) >> 16 & 0x7ff;
    R(GR3 + FLM_RD) = 0;
    R(GR3 + FLM1) = R(GR2 + FLM1);
    R(GR3 + FLM2) = (uint32_t)BUF;
    R(GR3 + FLM3) = (uint32_t)(PW * 2) << 16;
    R(GR3 + FLM4) = 0;
    R(GR3 + FLM5) = (uint32_t)(PH - 1) << 16 | (PH - 1);
    R(GR3 + FLM6) = FMT_ARGB4444 << 28 | (uint32_t)(PW - 1) << 16 | (R(GR2 + FLM6) & 0xffffu);
    R(GR3 + AB2)  = (vs + PY) << 16 | PH;
    R(GR3 + AB3)  = (hs + PX) << 16 | PW;
    R(GR3 + AB1)  = (R(GR3 + AB1) & ~3u) | 3u;
    R(GR3 + FLM_RD) = 1;
    R(GR3 + UPDATE) = 0x111;
}
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; return p; }

/* text body as lines (separated by '\n'), drawn from line `top` */
static int body(struct gfx_surf *s, const char *t)
{
    int ln = 0, y = 22;
    char l[52];
    while (*t) {
        int k = 0; while (*t && *t != '\n') { if (k < 50) l[k++] = *t; t++; }
        if (*t) t++;
        l[k] = 0;
        if (ln >= top && ln < top + LINES) { gfx_text(s, 8, y, l, GFX_FONT_S, ln == 0 && top == 0 ? C_ACC : C_TXT); y += 16; }
        ln++;
    }
    return ln;
}
static void button(struct gfx_surf *s, int i, int n, const char *t, gfx_px bg)
{
    int w = PW / n, x = i * w;
    gfx_fill(s, x + 2, PH - 24, w - 4, 22, bg); gfx_frame(s, x + 2, PH - 24, w - 4, 22, C_EDGE);
    gfx_text(s, x + w / 2 - gfx_text_w(t, GFX_FONT_S) / 2, PH - 21, t, GFX_FONT_S, C_TXT);
}
/* RX pop-up (id 5, API 24; owner's A7): FIL1-3 through CI-V 26 (mode, data and filter kept together), PBT inner /
 * outer through CI-V 14 07 / 14 08 (0-255, 128 = centre), run inside the radio by freq.c bicat_civ_set. */
int bicat_civ_set(uint8_t cmd, int sub, const uint8_t *d, int n);
void bicat_screen_reshow(void);
static uint8_t pbt[2] = { 128, 128 };
static const uint8_t CIVMODE[10] = { 0, 1, 3, 7, 4, 8, 2, 5, 6, 0x17 };   /* mode nibble -> CI-V mode code  */
static void rx_do(int b)                                   /* 0-2 FIL, 3/4 IN -/+, 5/6 OUT -/+, 7 CLR             */
{
    uint8_t m = *(volatile uint8_t *)0x203e212fu, d[4];
    if (b < 3) { d[0] = 0; d[1] = CIVMODE[(m >> 4) < 10 ? m >> 4 : 1]; d[2] = *(volatile uint8_t *)0x203e2130u & 1u; d[3] = (uint8_t)(b + 1);
                 bicat_civ_set(0x26, -1, d, 4); return; }
    if (b == 7) pbt[0] = pbt[1] = 128;
    else { int k = (b - 3) / 2, v = pbt[k] + ((b - 3) & 1 ? 16 : -16); pbt[k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
    for (int k = 0; k < 2; k++) { if (b != 7 && k != (b - 3) / 2) continue;
        d[0] = (uint8_t)(pbt[k] / 100); d[1] = (uint8_t)((pbt[k] / 10 % 10) << 4 | pbt[k] % 10); bicat_civ_set(0x14, 7 + k, d, 2); }
}
static const char *const RXB[8] = { "FIL1", "FIL2", "FIL3", "IN -", "IN +", "OUT -", "OUT +", "PBT CLR" };
static const char *const MENU[] = { "B-ICAT", "STATUS", "ABOUT", "APPS" };

static void draw(struct bicat_ctl *c)
{
    struct gfx_surf s = { BUF, PW, PH, PW };
    static char txt[680];                                  /* 6 console lines + state, or STATUS          */
    gfx_fill(&s, 0, 0, PW, PH, C_BG); gfx_frame(&s, 0, 0, PW, PH, C_ACC);
    gfx_fill(&s, 1, 1, PW - 2, 18, C_BAR);
    uint32_t id = c->bi_screen;
    const char *title = id == 1 ? "B-ICAT  HOMEBREW" : id == 2 ? "B-ICAT" : id == 3 ? "B-ICAT STATUS" : id == 5 ? "B-ICAT  RX" :
                        id == 6 ? "B-ICAT  SD CARD FULL" : "ABOUT B-ICAT";
    gfx_text(&s, 6, 2, title, GFX_FONT_S, C_ACC);
    int card = sd_ready();
    gfx_text(&s, PW - 8 - gfx_text_w(card ? "SD card" : "no SD card", GFX_FONT_S), 2, card ? "SD card" : "no SD card", GFX_FONT_S, card ? C_DIM : C_ACC);
    if (id == 1) {                                         /* the built-in menu                                */
        int n = c->launch_ok ? 4 : 3;
        for (int i = 0; i < n; i++) {
            int y = 26 + (i / 2) * 44, x = (i & 1) ? PW / 2 + 4 : 8;
            gfx_fill(&s, x, y, PW / 2 - 12, 38, C_BTN); gfx_frame(&s, x, y, PW / 2 - 12, 38, C_EDGE);
            gfx_text(&s, x + 12, y + 11, MENU[i], GFX_FONT_S, C_TXT);
        }
        button(&s, 0, 1, "EXIT", C_BTN);
    } else if (id == 5) {                                  /* RX: filter, PBT                                   */
        const struct bicat_stats *st = (const struct bicat_stats *)BICAT_STATS_ADDR;
        char *p = txt; p = ps(p, "FIL"); p = pu(p, st->filter); p = ps(p, "  BW "); p = pu(p, st->bw_hz);
        p = ps(p, " Hz  PBT "); p = pu(p, (uint32_t)(st->pbt_in_hz < 0 ? -st->pbt_in_hz : st->pbt_in_hz)); p = ps(p, st->pbt_in_hz < 0 ? "- / " : " / ");
        p = pu(p, (uint32_t)(st->pbt_out_hz < 0 ? -st->pbt_out_hz : st->pbt_out_hz)); p = ps(p, st->pbt_out_hz < 0 ? "-" : ""); *p = 0;
        gfx_text(&s, 8, 24, txt, GFX_FONT_S, C_TXT);
        for (int i = 0; i < 8; i++) {                      /* row 1: FIL1 FIL2 FIL3 CLR; row 2: IN- IN+ OUT- OUT+ */
            int x = (i < 3 ? i : i == 7 ? 3 : i - 3) * 98 + 6, y = i < 3 || i == 7 ? 46 : 82;
            gfx_fill(&s, x, y, 92, 30, (i < 3 && st->filter == i + 1) ? C_ACC : C_BTN); gfx_frame(&s, x, y, 92, 30, C_EDGE);
            gfx_text(&s, x + 46 - gfx_text_w(RXB[i], GFX_FONT_S) / 2, y + 7, RXB[i], GFX_FONT_S, C_TXT);
        }
        button(&s, 0, 1, "EXIT", C_BTN);
    } else {
        char *p = txt;
        if (id == 2) {                                     /* B-ICAT screen: console + state                    */
            p = ps(p, card ? "SD card: mounted\n" : "SD card: none - built-in screens only\n");
            p = ps(p, "App: "); p = ps(p, c->app_state == 2 ? c->app_file : "none"); *p++ = '\n';
            for (int i = 0, k = 0; i < CON_LINES && k < 6; i++) if (bicat_con[i][0]) {      /* first 6 console lines */
                for (int j = 0; bicat_con[i][j] && j < 50; j++) *p++ = bicat_con[i][j];
                *p++ = '\n'; k++;
            }
            if (!c->frnk_ok)
                p = ps(p, "FRNK mode needs the SD card (\\IC-705\\Apps):\n FRANKEN.APP  required\n"
                          " VOCDEC.MOD   voice (optional)\n DMRID.BIN    names (optional)\n FRNK.CFG     IDs (optional)\n");
        } else if (id == 6) {                              /* card full (sd.c sd_room, once per full spell)      */
            p = ps(p, "SD card full: logging paused.\nB-ICAT keeps "); p = pu(p, c->sd_reserve >> 11);
            p = ps(p, " MB free for the radio's own\nrecorders and logs. Free now: "); p = pu(p, c->sd_free >> 11);
            p = ps(p, " MB.\nFree some space (PC); logging resumes\nby itself. Apps report CARD FULL.\n");
        } else if (id == 3) {                              /* STATUS                                            */
            p = ps(p, "API "); p = pu(p, BICAT_API_VERSION); p = ps(p, "   audio "); p = pu(p, c->rate); p = ps(p, " Hz\n");
            p = ps(p, "App: "); p = ps(p, c->app_state == 2 ? c->app_file : "none");
            if (c->app_state == 2) { p = ps(p, "  stack used "); p = pu(p, c->app_stack_used); }
            p = ps(p, "\nTransmit for apps: "); p = ps(p, c->tx_armed ? "armed (tx=1)\n" : c->tx_boot_off ?
                   "off (txboot=off)\n" : "off (tx=0)\n");   /* API 35 */
            p = ps(p, "Module region (t2exec): "); p = ps(p, c->mod_t2exec ? "on\n" : "off\n");
            p = ps(p, "Extended receive (rxwide): "); p = pu(p, c->rx_wide); *p++ = '\n';
#ifdef ICOM_FW_JAPAN
            {   uint32_t st = c->region_st >> 4;                  /* region.c: J140 band plan, REGION_ST_* */
                p = ps(p, "Band plan (region): "); p = ps(p, c->region == 1 ? "USA" : c->region == 2 ? "Europe" : "Japan");
                p = ps(p, st == 3 ? " (TX list clipped)\n" : st == 4 ? " (REFUSED)\n" : st == 5 ? " (offsets reset)\n" : "\n");
            }
#endif
            p = ps(p, "Scope auto level (scopeal): "); p = ps(p, c->scope_al ? "on\n" : "off\n");
            p = ps(p, "Developer writes (dev): "); p = ps(p, c->dev_armed ? "on\n" : "off\n");
            p = ps(p, "Log: "); p = pu(p, c->log_lines); p = ps(p, c->sd_full ? " bytes, PAUSED (card full)\n" : " bytes written\n");
            if (c->sd_total) { p = ps(p, "SD free "); p = pu(p, c->sd_free >> 11); p = ps(p, " of "); p = pu(p, c->sd_total >> 11);
                               p = ps(p, " MB, kept "); p = pu(p, c->sd_reserve >> 11); p = ps(p, " MB\n"); }
            p = ps(p, "CI-V commands: "); p = pu(p, c->civ_cmds); *p++ = '\n';
            {   const struct bicat_stats *st = (const struct bicat_stats *)BICAT_STATS_ADDR;   /* API 22 (stats.c) */
                if (st->magic == BICAT_STATS_MAGIC && st->cpu_n) {
                    p = ps(p, "CPU busy "); p = pu(p, 100u - st->cpu[st->idle_id] * 100u / st->cpu_n);
                    p = ps(p, "%   SD max write "); p = pu(p, st->sd_max_ms); p = ps(p, " ms\n");
                }
                p = ps(p, "GPS: ");
                if (st->magic == BICAT_STATS_MAGIC && st->gps_fix) { p = ps(p, "fix "); p = ps(p, st->locator); }
                else p = ps(p, "no fix");
                p = ps(p, c->gpsloc ? "  (locator from GPS)\n" : "\n");
                p = ps(p, "SYSMON log: "); if (c->sysmon_s) { p = ps(p, "every "); p = pu(p, c->sysmon_s); p = ps(p, " s\n"); } else p = ps(p, "off\n");
            }
        }
        *p = 0;
        int n = body(&s, id == 4 ? ABOUT : txt);
        if (top > 0 && top > n - LINES) top = n > LINES ? n - LINES : 0;
        button(&s, 0, 3, "UP", top > 0 ? C_BTN : C_BG);
        button(&s, 1, 3, "DOWN", top + LINES < n ? C_BTN : C_BG);
        button(&s, 2, 3, "EXIT", C_BTN);
        c->bi_lines = (uint32_t)n;
    }
    __asm__ volatile("dsb" ::: "memory");
}

/* B-ICAT task, every tick while a built-in screen is open (overlay.c skips the panel) */
void bicat_builtin_tick(struct bicat_ctl *c)
{
    static uint32_t shown;
    if (!c->bi_screen && !shown) return;
    if (c->bi_screen && (!shown || (c->heartbeat % 10) == 0)) { if (!shown) dirty = 1; gr3_window(); shown = 1; }
    if (tap) {
        int x = tx_ - PX, y = ty_ - PY; tap = 0;
        if (x >= 0 && x < PW && y >= 0 && y < PH) {
            if (c->bi_screen == 5) {
                if (y >= PH - 24) bicat_builtin_close();
                else if (y >= 46 && y < 76) { int i = (x - 6) / 98; rx_do(i < 3 ? i : 7); }
                else if (y >= 82 && y < 112) { int i = (x - 6) / 98; if (i < 4) rx_do(3 + i); }
            } else if (c->bi_screen == 1) {
                if (y >= PH - 24) { bicat_builtin_close(); }
                else {
                    int i = (y - 26) / 44 * 2 + (x >= PW / 2);
                    if (y >= 26 && i >= 0 && i < (c->launch_ok ? 4 : 3)) {
                        if (i == 3) { const char *l = "LAUNCH.APP"; for (int k = 0; k < 11; k++) c->app_req[k] = l[k]; c->app_stop = 1; bicat_builtin_close(); }
                        else rt_builtin_open((uint32_t)i + 2);
                    }
                }
            } else if (y >= PH - 24) {
                int b = x / (PW / 3);
                if (b == 0 && top > 0) top -= LINES - 1;
                else if (b == 1 && top + LINES < (int)c->bi_lines) top += LINES - 1;
                else if (b == 2) bicat_builtin_close();
                if (top < 0) top = 0;
            }
            dirty = 1;
        }
    }
    if (!c->bi_screen) { shown = 0; R(GR3 + AB1) = (R(GR3 + AB1) & ~3u) | 1u; R(GR3 + FLM_RD) = 0; R(GR3 + UPDATE) = 0x111;
                         c->ov_on = 0; c->menu_btn = 0; bicat_screen_reshow(); return; }   /* a full screen under it: back */
    if (dirty || ((c->bi_screen == 2 || c->bi_screen == 5) && (c->heartbeat & 15) == 0)) { draw(c); dirty = 0; }
}
