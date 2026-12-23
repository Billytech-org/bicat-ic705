/* SYSMON strip in Icom's status row (owner, 2026-11-30: "SYSMON should go in the status bar").
 * Two empty gaps of Icom's top row (E140, emu2 screenshots): "CPU37% RAM41%" between the GPS and SD icons (x 238..341)
 * and "SD LOG" right of TX (x 50..97).
 * GR3 (our plane) can only show one window at a time (panel, button or full screen), so the strip is drawn into
 * Icom's own GR2 frame (RGB565, double buffer 0x208ae000 / 0x208edc00) every B-ICAT tick (50 ms). Guard: an area of a
 * buffer is written only while every pixel of it is black or one of the strip's own colours; anything else means
 * Icom draws there (an icon we have not seen) and the strip steps aside (strip_steps counts). BICAT.CFG strip=0 = off.
 *   CPU nn%  all tasks but idle in the last second (statistics block, stats.c); orange > 80 %, red on an RX overrun
 *   RAM nn%  the running app's memory in use: image + bss + stack high water + heap high water (B-ICAT zeroes the
 *            heap at load; the highest non-zero word), of its window + stack + heap; "--" with no app. Orange > 80 %
 *   SD       white while B-ICAT wrote to the card in the last second, then the card's free space (840M, 31G;
 *            orange below twice the reserve) or SDFULL in red while B-ICAT's writing is paused (CARD_FULL.md)
 *   LOG      SYSMON.CSV logging on (BICAT.CFG sysmon=N, SYSMON's LOG button, CI-V 12 30), every other 2 s with the free space
 * SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"

#define GR2_FLM2 (*(volatile uint32_t *)0xFCFF770Cu)   /* VDC5 GR2 base 0xFCFF7700: FLM2 +0x0c, FLM3 +0x10 */
#define GR2_FLM3 (*(volatile uint32_t *)0xFCFF7710u)
#define FB_A 0x208ae000u
#define FB_B 0x208edc00u
#define ST ((const struct bicat_stats *)BICAT_STATS_ADDR)
const uint8_t *gfx_font8(int ch);
extern uint32_t bicat_app_limit;
extern struct bicat_svc bicat_svc_table;

static const uint16_t PAL[5] = { 0x0000, 0x9CF3, 0xFFFF, 0xFCC5, 0xF8A2 };   /* black, grey, white, orange, red */
struct area { int x, n; char t[13]; uint8_t c[13]; };
static struct area A[2] = { { 238, 13 }, { 50, 6 } };
static uint32_t seq = ~0u;

static int clean(const uint16_t *fb, const struct area *a)
{
    for (int y = 0; y < 16; y++)
        for (int x = a->x; x < a->x + a->n * 8; x++) {
            uint16_t p = fb[y * 480 + x];
            if (p && p != PAL[1] && p != PAL[2] && p != PAL[3] && p != PAL[4]) return 0;
        }
    return 1;
}
static void paint(uint16_t *fb, const struct area *a)
{
    for (int y = 0; y < 16; y++) {
        uint16_t *d = fb + y * 480 + a->x;
        for (int i = 0; i < a->n; i++) {
            uint8_t g = gfx_font8(a->t[i])[y]; uint16_t c = PAL[a->c[i]];
            for (int b = 0; b < 8; b++) *d++ = (g & (0x80u >> b)) ? c : 0;
        }
    }
}
static int pct(char *t, uint32_t v)                          /* "nn%" (1-3 digits); returns length               */
{
    int k = 0; if (v > 100u) v = 100u;
    if (v >= 100u) t[k++] = '1';
    if (v >= 10u) t[k++] = (char)('0' + v / 10u % 10u);
    t[k++] = (char)('0' + v % 10u); t[k++] = '%'; return k;
}
static void text(struct bicat_ctl *c, const struct bicat_stats *s)
{
    for (int a = 0; a < 2; a++) for (int i = 0; i < 13; i++) { A[a].t[i] = ' '; A[a].c[i] = 1; }
    char *t = A[0].t; uint8_t *cl = A[0].c;
    uint32_t busy = s->cpu_n ? 100u - s->cpu[s->idle_id] * 100u / s->cpu_n : 0u;   /* idle = RTX id 0 (emu2) */
    t[0] = 'C'; t[1] = 'P'; t[2] = 'U';
    int k = 3 + pct(t + 3, busy);
    for (int i = 0; i < k; i++) cl[i] = s->rx_overruns_s ? 4 : busy > 80u ? 3 : 1;
    k++; int r0 = k;
    t[k++] = 'R'; t[k++] = 'A'; t[k++] = 'M';
    if (c->app_state == 2) {
        uint32_t tot = bicat_app_limit - 0x20831000u + c->app_stack_size + bicat_svc_table.icap.heap_size,
                 use = c->app_size + c->app_stack_used + c->heap_used;
        uint32_t p = tot ? use * 100u / tot : 0u;
        k += pct(t + k, p);
        for (int i = r0; i < k; i++) cl[i] = p > 80u ? 3 : 1;
    } else { t[k++] = '-'; t[k++] = '-'; }
    t = A[1].t; cl = A[1].c;
    t[0] = 'S'; t[1] = 'D'; cl[0] = cl[1] = s->sd_writes_s ? 2 : 1;
    if (s->sd_full) { t[2] = 'F'; t[3] = 'U'; t[4] = 'L'; t[5] = 'L'; for (int i = 0; i < 6; i++) cl[i] = 4; }   /* paused */
    else if (c->sysmon_s && (!s->sd_total_mb || (s->uptime_s & 2u))) { t[3] = 'L'; t[4] = 'O'; t[5] = 'G'; cl[3] = cl[4] = cl[5] = 3; }
    else if (s->sd_total_mb) {                                   /* free space, 4 characters: " 12M" 840M  31G     */
        uint32_t m = s->sd_free_mb; char *q = t + 2;
        q[3] = 'M'; if (m >= 1000u) { m >>= 10; q[3] = 'G'; }
        for (int i = 2; i >= 0; i--, m /= 10u) q[i] = (char)('0' + m % 10u);
        for (int i = 0; i < 2 && q[i] == '0'; i++) q[i] = ' ';
        for (int i = 2; i < 6; i++) cl[i] = s->sd_free_mb < s->sd_reserve_mb * 2u ? 3 : 1;   /* orange: nearly full */
    }
}
void bicat_strip_tick(struct bicat_ctl *c)
{
    static uint8_t shown;
    uint32_t f = GR2_FLM2;
    if ((f != FB_A && f != FB_B) || (GR2_FLM3 >> 16 & 0x7fffu) != 960u) return;   /* not Icom's known frame   */
    uint16_t *fb[2] = { (uint16_t *)f, (uint16_t *)(f == FB_A ? FB_B : FB_A) };
    if (c->strip == 2u) {                                        /* BICAT.CFG strip=0: wipe what we drew      */
        if (shown) {
            for (int a = 0; a < 2; a++) { for (int i = 0; i < 13; i++) A[a].t[i] = ' ';
                for (int b = 0; b < 2; b++) if (clean(fb[b], &A[a])) paint(fb[b], &A[a]); }
            shown = 0; seq = ~0u;
        }
        return;
    }
    const struct bicat_stats *s = ST;
    if (s->magic != BICAT_STATS_MAGIC) return;
    if (s->seq != seq) { seq = s->seq; text(c, s); }             /* new statistics: once a second             */
    for (int a = 0; a < 2; a++) {
        if (!clean(fb[0], &A[a])) { c->strip_steps++; continue; }   /* Icom draws here: step aside            */
        paint(fb[0], &A[a]); shown = 1;
        if (clean(fb[1], &A[a])) paint(fb[1], &A[a]);
    }
}
