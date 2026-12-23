/* B-ICAT memory probes (read-only): which RAM regions may hold code, and is the tier-2 quiet region really unused.
 *  - MMU: read TTBR0/SCTLR (CP15, allowed in SYS mode) and walk the translation table for a list of addresses;
 *    record the descriptors and whether each is executable (XN clear). Short-descriptor format (ARMv7-A).
 *  - Tier 2 (0x20870000-0x208ae000, 248 KB, no code references, zero in the emulator): count non-zero words every
 *    few seconds without writing anything. Untouched over a long run = candidate for refillable buffers / modules.
 * These are the checks the owner runs on the real radio before any region is used (docs/BICAT.md RAM tiers). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* BICAT_ENTRY per variant */

static const uint32_t probe_va[8] = {
    BICAT_ENTRY,   /* B-ICAT code gap            */
    0x207f8000u,   /* app heap                   */
    0x20810000u,   /* overlay                    */
    0x20831000u,   /* app window                 */
    0x20870000u,   /* tier-2 start               */
    0x208a0000u,   /* tier-2 end part            */
    0x20005000u,   /* Icom code (reference)      */
    0x20400000u,   /* Icom data (reference)      */
};

void bicat_mem_probe(struct bicat_ctl *c)
{
    uint32_t ttbr0, sctlr;
    __asm__ volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(ttbr0));
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    c->mmu_ttbr0 = ttbr0; c->mmu_sctlr = sctlr; c->mmu_exec = 0;
    const volatile uint32_t *l1 = (const volatile uint32_t *)(ttbr0 & ~0x3fffu);
    for (int i = 0; i < 8; i++) {
        uint32_t va = probe_va[i], d1 = 0, d2 = 0; int exec = 0;
        c->mmu_va[i] = va;
        if (sctlr & 1u) {
            d1 = l1[va >> 20];
            if ((d1 & 3u) == 2u) exec = !(d1 & (1u << 4));                         /* section: XN = bit 4      */
            else if ((d1 & 3u) == 1u) {                                             /* page table               */
                const volatile uint32_t *l2 = (const volatile uint32_t *)(d1 & ~0x3ffu);
                d2 = l2[(va >> 12) & 0xffu];
                if (d2 & 2u) exec = !(d2 & 1u);                                     /* small page: XN = bit 0   */
                else if ((d2 & 3u) == 1u) exec = !(d2 & (1u << 15));               /* large page: XN = bit 15  */
            }
        } else exec = 1;                                                            /* MMU off: no XN           */
        c->mmu_l1[i] = d1; c->mmu_l2[i] = d2;
        if (exec) c->mmu_exec |= 1u << i;
    }
}

void bicat_t2_watch(struct bicat_ctl *c)
{
    const volatile uint32_t *p = (const volatile uint32_t *)0x20870000u, *e = (const volatile uint32_t *)0x208ae000u;
    uint32_t n = 0;
    for (; p < e; p++) if (*p) n++;
    c->t2_nonzero = n; c->t2_checks++;
    if (n > c->t2_max) c->t2_max = n;
}
