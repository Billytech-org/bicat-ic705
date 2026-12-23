/* Wider receive coverage, opt-in (BICAT.CFG rxwide=1 or 2; docs/GENERAL_COVERAGE.md). RECEIVE ONLY.
 *
 * Icom's FUN_200984dc builds the active receive-range list at 0x203dabd8 ({start, end} pairs in Hz, ended by
 * 0xffffffff; count at 0x203804c0) from the per-version table 0x203008f4. The VFO, memories and CI-V 05 accept a
 * frequency only inside it. Verified in the emulator (2026-11-27): with the VHF end at 225 MHz and the UHF end at
 * 510 MHz, CI-V 05 to 222.1 / 224.94 / 500.0 MHz answers OK and the radio tunes and displays it; without, NG.
 *
 * The transmit-permitted list at 0x203dac4c (FUN_20098714, intersected with the receive list by FUN_20098aec) is
 * never touched: nothing here can widen what the radio may transmit on. Icom rebuilds the receive list at times,
 * so the change is re-applied once a second. Only an exact stock end value is changed, and only when the list
 * looks right (first start 30 kHz or our 10 kHz, ascending pairs, terminator within 16 pairs); otherwise nothing is written.
 *   rxwide=1   VHF 74.8-199.999999 -> 224.999999 MHz, UHF 400-470 -> 510 MHz
 *   rxwide=2   as 1, and 0.03 MHz -> 0.01 MHz (VLF)
 * rxwide=0 (default) restores the stock values. Hardware expectations: GENERAL_COVERAGE.md (220 MHz: the VHF mixer
 * path and LO filter are designed to 225 MHz; above 470 MHz the LO filter cuts in). */
#include <stdint.h>
#include "bicat_ctl.h"

#define RXLIST ((volatile uint32_t *)0x203dabd8u)
#define VHF_END_STOCK 199999999u
#define VHF_END_WIDE  224999999u
#define UHF_END_STOCK 470000000u
#define UHF_END_WIDE  510000000u
#define LOW_STOCK 30000u
#define LOW_WIDE  10000u

void bicat_rxwide_task(struct bicat_ctl *c)
{
    volatile uint32_t *l = RXLIST;
    uint32_t want = c->rx_wide;
    if (l[0] != LOW_STOCK && l[0] != LOW_WIDE) return;          /* not the list we know: leave it alone       */
    int n = 0; while (n < 16 && l[2 * n] != 0xffffffffu) n++;
    if (n == 0 || n == 16) return;
    uint32_t prev = 0;
    for (int i = 0; i < n; i++) {
        uint32_t s = l[2 * i], e = l[2 * i + 1];
        if (s >= e || (i && s <= prev)) return;                  /* malformed / not ascending: touch nothing  */
        prev = e;
    }
    uint32_t done = 0;
    for (int i = 0; i < n; i++) {
        volatile uint32_t *e = &l[2 * i + 1];
        if (want && *e == VHF_END_STOCK) { *e = VHF_END_WIDE; done++; }
        else if (!want && *e == VHF_END_WIDE) { *e = VHF_END_STOCK; done++; }
        else if (want && *e == UHF_END_STOCK) { *e = UHF_END_WIDE; done++; }
        else if (!want && *e == UHF_END_WIDE) { *e = UHF_END_STOCK; done++; }
    }
    if (want == 2 && l[0] == LOW_STOCK) { l[0] = LOW_WIDE; done++; }
    else if (want != 2 && l[0] == LOW_WIDE) { l[0] = LOW_STOCK; done++; }
    if (done) c->rx_wide_applied++;
}
