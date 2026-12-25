/* API 35 (runtime release RB, docs/RUNTIME_RB.md 5): the tune service's modes and the restore at app end.
 *
 * Every mode change goes through Icom's own CI-V 26 set handler (freq.c bicat_civ_set: 26 00 <mode> <data> <filter> on the
 * selected VFO), so Icom's own checks stay (a mode the band does not allow is refused by Icom, not by us), and never while
 * the radio transmits. The modes: Icom's CI-V codes 00 LSB, 01 USB, 02 AM, 03 CW, 04 RTTY, 05 FM, 06 WFM, 07 CW-R,
 * 08 RTTY-R, 17 DV; data 0 / 1; filter 1..3.
 *
 * BICAT_TUNE_SAVE: before the app's first change B-ICAT keeps the frequency, the mode, the data flag and the filter of
 * the selected VFO (mode byte 0x203e212f + 7 * vfo: high nibble Icom's mode index, low nibble the filter; data flag
 * 0x203e2130 + 7 * vfo bit 0; the selected VFO is bit 1 of 0x203e84c0: Icom's routing FUN_20060b84 reads them so).
 * At the app's end (EXIT, fault, forced stop) B-ICAT's task puts them back (bicat_tune_tick), so an app can leave a
 * plain USB, FM or CW receiver as it found it (SAT, SCOUT, BillySpot asked for this). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"

int bicat_set_freq(uint32_t hz); int bicat_civ_set(uint8_t cmd, int sub, const uint8_t *d, int n);
extern volatile uint32_t bicat_tx_active;
#define VFO()      ((*(volatile uint8_t *)0x203e84c0u >> 1) & 1u)
#define MODEB(v)   (*(volatile uint8_t *)(0x203e212fu + 7u * (v)))
#define DATAB(v)   (*(volatile uint8_t *)(0x203e2130u + 7u * (v)))
#define FREQ       (*(volatile uint32_t *)0x203e20fcu)            /* the operating frequency, Hz (svc.c radio_state) */
#define KEYED()    (bicat_tx_active || (*(volatile uint8_t *)0x203806f4u & 0xa0u))
/* Icom's mode index (mode byte high nibble) -> CI-V mode: LSB USB CW CW-R RTTY RTTY-R AM FM WFM DV (scope_x, scout.c) */
static const uint8_t NIB2CIV[10] = { 0x00, 0x01, 0x03, 0x07, 0x04, 0x08, 0x02, 0x05, 0x06, 0x17 };

int rt_tune_mode(uint32_t civ_mode, uint32_t data, uint32_t fil)
{
    uint8_t d[4] = { 0, (uint8_t)civ_mode, (uint8_t)data, (uint8_t)fil };
    return bicat_civ_set(0x26, -1, d, 4) < 0 ? -1 : 0;
}
int rt_tune_save(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (c->tune_st == 1) return 0;                                   /* already saved in this app run            */
    if (c->tune_st == 2 || KEYED()) return -1;                       /* the last app's restore is still pending  */
    uint32_t v = VFO(), m = MODEB(v);
    c->tune_hz = FREQ; c->tune_mode = (uint8_t)(m >> 4); c->tune_fil = (uint8_t)(m & 0xfu); c->tune_data = (uint8_t)(DATAB(v) & 1u);
    c->tune_st = 1;
    return 0;
}
static int restore(struct bicat_ctl *c)
{
    if (KEYED()) return -1;
    if (c->tune_hz && bicat_set_freq(c->tune_hz) < 0) return -1;
    if (c->tune_mode < 10u) {
        uint32_t f = c->tune_fil <= 2u ? c->tune_fil + 1u : 1u, dv = c->tune_mode == 9u;
        if (rt_tune_mode(NIB2CIV[c->tune_mode], dv ? 0 : c->tune_data, f) < 0) return -1;
    }
    return 0;
}
int rt_tune_restore(void)                                            /* the app task: tune(0, BICAT_TUNE_RESTORE)  */
{
    struct bicat_ctl *c = &bicat_ctl;
    if (c->tune_st != 1) return ICAP_E_ARG;
    if (restore(c)) return ICAP_E_BUSY;
    c->tune_st = 0;
    return 0;
}
void bicat_tune_app_ended(void) { if (bicat_ctl.tune_st == 1) bicat_ctl.tune_st = 2; }   /* any task: queued      */
/* B-ICAT task, before the loader: the restore after an app ended; while keyed it waits (at most 30 s) */
void bicat_tune_tick(struct bicat_ctl *c)
{
    static uint32_t tries;
    if (c->tune_st != 2) { tries = 0; return; }
    if (!restore(c)) { c->tune_st = 0; tries = 0; }
    else if (++tries > 600u) { c->tune_st = 3; tries = 0; }      /* 30 s at 20 Hz: give up, the user's radio as it is */
}
