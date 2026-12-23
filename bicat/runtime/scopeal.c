/* Spectrum scope auto level (API 33, BICAT.CFG scopeal=1 default; docs/rewrite/regionscope/DESIGN.md part B).
 *
 * Icom's sweep converter (E 0x201203b4 / J 0x201202d0, called once per sweep from the DSP comms handler, task
 * context) turns the 475 raw 9-bit levels at 0x20498f04 (238 words, bits 8..16 and 17..25, 0.5 dB per unit) into
 * display heights 0..160 at 0x204992bc: height = level + REF/5 - 80, REF = u16 at 0x203e1bb6 (0..400 = -20..+20 dB).
 * hook.S slot 0x48 replaces its one call. With scopeal=1 this file writes the same 475 bytes with its own offset:
 * the noise floor (scopeal.h: mode of a time-averaged level histogram) sits SAL_BASE units above the bottom at REF
 * 0 dB, and REF still moves the whole trace (2 units per dB). Frozen while transmitting, restarted when the scope's
 * window changes span or moves by more than half a span (band change, span change, Center / Fixed switch). With
 * scopeal=0 Icom's converter runs untouched. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"
#include "scopeal.h"

#define RAW      ((volatile const uint32_t *)0x20498f04u)  /* Icom's raw sweep (238 words)                     */
#define OUT      ((volatile uint8_t *)0x204992bcu)         /* Icom's display heights (475 bytes, raw + 0x3b8)  */
#define REF      (*(volatile const uint16_t *)0x203e1bb6u) /* 0x203e1b30 + 0x86: REF level 0..400            */
#define TX_REQ   (*(volatile const uint8_t *)0x203806f4u)  /* Icom's TX request / keyed bits (0xa0)            */
#define DISP     ((volatile const uint8_t *)0x203e84bfu)   /* display / scope state (digi.c rt_scope_x)        */
#define FREQ_HZ  (*(volatile const uint32_t *)0x203e20fcu)
extern volatile uint32_t bicat_tx_active;

static struct sal S;                                       /* .bss: cleared by bicat_runtime_init              */

int bicat_scope_conv(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!c->scope_al) return 0;                            /* off: Icom's converter, exactly as stock          */
    int32_t cen = *(volatile const int32_t *)0x203feff4u, half = *(volatile const int32_t *)0x203feffcu;
    if (!DISP[0x46] && !DISP[0x90a]) {                     /* Center: dial +- span (window struct stays 0)     */
        uint8_t k = DISP[0x47];
        cen = (int32_t)FREQ_HZ; half = k <= 7 ? (int32_t)((const uint32_t *)ICOM_SCOPE_SPAN_TABLE)[k] : 0;
    }
    int ev = 0;
    if (bicat_tx_active || (TX_REQ & 0xa0u)) ev = 1;
    else if (half != S.half || cen - S.cen > half || S.cen - cen > half) { ev = 2; S.cen = cen; S.half = half; }
    sal_step(&S, RAW, ev);
    int off = S.seen ? sal_off(&S, REF) : (int)(REF / 5u) - 80;     /* after a restart the old line is kept  */
                                                           /* until the new band's snaps; none yet: Icom's offset */
    for (int i = 0; i < SAL_N; i++) {
        int v = (int)sal_lvl(RAW, i) + off;
        OUT[i] = (uint8_t)(v < 0 ? 0 : v > 160 ? 160 : v);
    }
    c->scope_ev = (uint8_t)ev;
    c->scope_floor = S.valid ? (int16_t)((S.f + 8) >> 4) : -1;
    c->scope_sweeps++;
    return 1;
}
