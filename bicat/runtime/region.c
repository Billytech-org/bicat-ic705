/* Band plan for the Japanese firmware (705J140): BICAT.CFG region=jp (default) | us | eu.
 * docs/rewrite/regionscope/DESIGN.md has the addresses (our own disassembly of Icom's stock 1.40 images) and the why.
 *
 * Icom's J140 region function (0x200984a0) always answers 0 (Japan); E140's reads it from factory option bits. hook.S
 * makes J's answer ctl.region. J's per-region transmit table has empty lists for regions 1..4, so before region goes
 * to 1 / 2 its entries 1 and 2 are pointed at our lists (region_tab.h: what E140 ships, USA without 68-74.8 MHz), then
 * Icom's own list builder runs again (0x20098b50: receive and transmit lists in RAM, intersected). The built TX list
 * is then checked against the plan: every pair is clipped to the plan's pairs, so nothing outside the plan can ever
 * transmit (an option bit for "expanded TX" or extra ranges in RAM would widen it in Icom's builder). Repeated
 * once a second because Icom rebuilds the lists at times. Then, RAM only:
 *   - the auto-repeater table (RAM 0x203870c8, 120 B): if it still holds J's Japan factory table, J's own factory
 *     table for the other regions is copied in (Icom reloads the Japan table at every start: nothing persists);
 *   - the default duplex offsets in the VFO settings (4 copies of {6 m, 2 m, 70 cm} at 0x203ebae2 + 0xe8 / 0xf4 /
 *     0x1e7 / 0x1f3): if they still hold Japan's defaults (100 kHz, 0, 5 MHz), the plan's row of J's own per-region
 *     table is copied in (USA 500 kHz / 600 kHz / 5 MHz, Europe 500 kHz / 600 kHz / 7.6 MHz). Icom keeps its VFO
 *     settings in its EEPROM, so these stay; with region=jp again and all four copies still exactly one plan's
 *     values, Japan's defaults are put back (REGION_ST_JPBACK).
 * Never called: anything that writes Icom's EEPROM (reset, the start-up repeater check, the option-word write-back,
 * the user band-edge rebuild). Applied once per start, after BICAT.CFG is read and while not transmitting; a change
 * of region= needs a power cycle. 705E140: not compiled in (E140 ignores region=; its own option bits decide). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"

#ifdef ICOM_FW_JAPAN
#include "region_tab.h"

#ifndef TXLIST                                         /* tests/regionscope compiles this file on the host        */
#define TXLIST    ((volatile uint32_t *)0x203dac4cu)    /* Icom's built TX list ({start, end} Hz, 0xffffffff end)  */
#endif
#define TX_REQ    (*(volatile uint8_t *)0x203806f4u)    /* Icom's TX request / keyed bits (0xa0), as freq.c        */
#define RPT_RAM   ((volatile uint8_t *)ICOM_RAM_RPT_RAM)     /* auto-repeater table, 4 bands x 3 x 10 B                  */
#define RPT_LEN   120u
#define VFO       0x203ebae2u                           /* Icom's VFO settings block                               */
#define OFS_LEN   12u                                   /* 3 x u32, unaligned                                      */
extern volatile uint32_t bicat_tx_active;

static const uint16_t vfo_ofs[4] = { 0xe8, 0xf4, 0x14c + 0x9b, 0x14c + 0xa7 };
static const uint32_t *const plan[3] = { 0, region_tx_us, region_tx_eu };

static int same(const volatile uint8_t *a, const volatile uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}
static void copy(volatile uint8_t *d, const volatile uint8_t *s, uint32_t n) { for (uint32_t i = 0; i < n; i++) d[i] = s[i]; }
static const volatile uint8_t *ofs_row(uint32_t r) { return (const volatile uint8_t *)(ICOM_DUP_OFS_TAB + r * OFS_LEN); }

/* Clip Icom's TX list to the plan's pairs. 0 = already inside, 1 = clipped, -1 = not a list we know (no terminator
 * within REGION_TX_MAX pairs, not ascending) or the result would not fit. */
static int tx_clip(const uint32_t *p)
{
    volatile uint32_t *l = TXLIST;
    uint32_t out[2 * REGION_TX_MAX];
    int n = 0, i, changed = 0;
    uint32_t prev = 0;
    for (i = 0; i < REGION_TX_MAX && l[2 * i] != REGION_TX_END; i++) {
        uint32_t s = l[2 * i], e = l[2 * i + 1], inside = 0;
        if (s > e || (i && s <= prev)) return -1;
        prev = e;
        for (const uint32_t *q = p; q[0] != REGION_TX_END; q += 2) {
            uint32_t a = s > q[0] ? s : q[0], b = e < q[1] ? e : q[1];
            if (a > b) continue;
            if (a == s && b == e) inside = 1;
            if (n == REGION_TX_MAX) return -1;
            out[2 * n] = a; out[2 * n + 1] = b; n++;
        }
        if (!inside) changed = 1;
    }
    if (i == REGION_TX_MAX && l[2 * i] != REGION_TX_END) return -1;
    if (!changed) return 0;
    l[2 * n] = REGION_TX_END;                     /* shorter or equal first: the list is never open-ended   */
    for (int k = 2 * n - 1; k >= 0; k--) l[k] = out[k];
    return 1;
}

static void build(void) { ((void (*)(void))ICOM_BAND_BUILD)(); }

/* B-ICAT task, ~1 s (task.c) */
void bicat_region_task(struct bicat_ctl *c)
{
    uint32_t want = c->region_st & 3u, st = c->region_st & 0xf0u;
    if (c->region) {                                       /* active: keep Icom's rebuilt list inside the plan   */
        int r = tx_clip(plan[c->region]);
        if (r < 0) { c->region = 0; build(); c->region_st = (uint8_t)(want | REGION_ST_REFUSED); }
        else if (r) c->region_st = (uint8_t)(want | REGION_ST_TRIM);
        return;
    }
    if (st != REGION_ST_WAIT || c->cfg_state == 0) return;  /* once per start, after BICAT.CFG (or none) was read  */
    if (want == 0 || want > 2) {
        uint32_t back = 0;
        for (uint32_t r = 1; r <= 2 && !back; r++) {
            uint32_t k = 0;
            while (k < 4 && same((const volatile uint8_t *)(VFO + vfo_ofs[k]), ofs_row(r), OFS_LEN)) k++;
            if (k == 4) back = r;
        }
        if (back) for (uint32_t k = 0; k < 4; k++) copy((volatile uint8_t *)(VFO + vfo_ofs[k]), ofs_row(0), OFS_LEN);
        c->region_st = (uint8_t)(want & 3u) | (back ? REGION_ST_JPBACK : REGION_ST_JP);
        return;
    }
    if (bicat_tx_active || (TX_REQ & 0xa0u)) return;       /* not while transmitting: next second               */
    volatile uint32_t *tab = (volatile uint32_t *)ICOM_TX_PTR_TAB;
    tab[1] = (uint32_t)region_tx_us;                       /* entries 1, 2 (stock: empty lists) -> our lists      */
    tab[2] = (uint32_t)region_tx_eu;
    c->region = (uint8_t)want;                             /* the region function answers it from now on          */
    build();
    if (tx_clip(plan[want]) < 0) {                          /* not the list we expect: back to Japan              */
        c->region = 0; build();
        c->region_st = (uint8_t)(want | REGION_ST_REFUSED);
        return;
    }
    if (same(RPT_RAM, (const volatile uint8_t *)ICOM_RPT_TAB_JP, RPT_LEN))
        copy(RPT_RAM, (const volatile uint8_t *)ICOM_RPT_TAB_OTHER, RPT_LEN);
    for (uint32_t k = 0; k < 4; k++) {
        volatile uint8_t *o = (volatile uint8_t *)(VFO + vfo_ofs[k]);
        if (same(o, ofs_row(0), OFS_LEN)) copy(o, ofs_row(want), OFS_LEN);
    }
    c->region_st = (uint8_t)(want | REGION_ST_ON);
}
#endif
