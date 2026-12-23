/* Band-plan transmit lists for the Japanese firmware's region=us / region=eu (region.c; docs/rewrite/regionscope/
 * DESIGN.md). {start, end} pairs in Hz, inclusive, ended by 0xffffffff, in the format of Icom's per-region TX tables.
 * Values = what Icom's 705E140 ships for the same regions (E140 TX table entries 1 and 2), checked pair by pair
 * against the official E140 image by tests/regionscope; the USA list leaves out Icom's 68-74.8 MHz entry (not an
 * amateur band in the USA). No extended / out-of-band transmit: region.c also clips the built list to these pairs.
 * Shared by the runtime and the host test: data only. */
#ifndef BICAT_REGION_TAB_H
#define BICAT_REGION_TAB_H
#include <stdint.h>

#define REGION_TX_END 0xffffffffu

/* region 1 (USA): 13 pairs */
static const uint32_t region_tx_us[] = {
    1800000u, 1999999u,       3500000u, 3999999u,       5255000u, 5405000u,       7000000u, 7300000u,
    10100000u, 10150000u,     14000000u, 14350000u,     18068000u, 18168000u,     21000000u, 21450000u,
    24890000u, 24990000u,     28000000u, 29700000u,     50000000u, 54000000u,     144000000u, 148000000u,
    430000000u, 450000000u,   REGION_TX_END
};

/* region 2 (Europe): 14 pairs */
static const uint32_t region_tx_eu[] = {
    1810000u, 1999999u,       3500000u, 3800000u,       5255000u, 5405000u,       7000000u, 7200000u,
    10100000u, 10150000u,     14000000u, 14350000u,     18068000u, 18168000u,     21000000u, 21450000u,
    24890000u, 24990000u,     28000000u, 29700000u,     50000000u, 52000000u,     70000000u, 70500000u,
    144000000u, 146000000u,   430000000u, 440000000u,   REGION_TX_END
};

#define REGION_TX_MAX 14          /* pairs Icom's TX list at 0x203dac4c holds (0x74 B copied by the list builder) */

#endif
