/* B-ICAT code modules (.MOD, tools/mkmod.py): code + tables loaded from the SD card into RAM on demand, e.g. the
 * FRANKEN-Verter vocoders (apps/vocoder). Same container as an app (header, image, relocations, CRC32) with typed
 * relocations: ABS32 (word += base), Thumb/ARM MOVT (imm16 += base >> 16; MOVW halves stay because the base is
 * 64 KB-aligned). One module region; a new load replaces the module there.
 *
 * Region (2026-11-25): code needs cached, executable RAM, and Icom uses all of it except our carves. Production plan:
 * a trimmed module in the tier-0 carve once the overlay moves to uncached memory (docs/SIZE_AND_STORAGE.md). For
 * development, BICAT.CFG t2exec=1 (owner opt-in, emulator first): the tier-2 pages 0x20870000-0x208ae000 (Icom's
 * uncached BSS, never seen written) are remapped cached + executable like their neighbours, and modules load there. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "sd.h"

uint32_t bicat_crc32(uint32_t crc, const uint8_t *p, uint32_t n);
void bicat_sync_icache(uint32_t a, uint32_t end);

#define T2_BASE  0x20870000u
#define T2_END   0x208ae000u
#define L2_TABLE 0x2084a400u          /* second-level table of the 0x208xxxxx megabyte (from the MMU probe)   */
#define MODF_TYPED 0x80000000u

/* Remap tier-2 pages cached + executable: same attributes as the cached pages below (descriptor low 12 bits 0x176),
 * checked against what we expect to find first (0x133 = uncached, XN). Idempotent. */
static int t2_make_exec(struct bicat_ctl *c)
{
    if (c->mod_t2exec_done) return 0;
    if (!(c->mmu_sctlr & 1u) || (c->mmu_l1[4] & 0xfffffc03u) != (L2_TABLE | 1u)) return -1;   /* layout not as probed */
    volatile uint32_t *l2 = (volatile uint32_t *)L2_TABLE;
    for (uint32_t va = T2_BASE; va < T2_END; va += 0x1000u) {
        uint32_t i = (va >> 12) & 0xffu, d = l2[i];
        if ((d & 0xfffff000u) != va || (d & 0xfffu) != 0x133u) return -2;   /* not the mapping we probed: refuse */
    }
    for (uint32_t va = T2_BASE; va < T2_END; va += 0x1000u) l2[(va >> 12) & 0xffu] = va | 0x176u;
    for (uint32_t a = L2_TABLE + ((T2_BASE >> 12) & 0xffu) * 4u; a < L2_TABLE + ((T2_END >> 12) & 0xffu) * 4u; a += 32u)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a));           /* DCCMVAC: table walk sees it       */
    __asm__ volatile("dsb\n mcr p15, 0, %0, c8, c7, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb\n isb" :: "r"(0) : "memory");  /* TLBIALL, BPIALL */
    c->mod_t2exec_done = 1;
    return 0;
}

static inline uint32_t thm_movt_get(const uint16_t *h)
{ return (uint32_t)(h[0] & 0xfu) << 12 | (uint32_t)((h[0] >> 10) & 1u) << 11 | (uint32_t)((h[1] >> 12) & 7u) << 8 | (h[1] & 0xffu); }
static inline void thm_movt_put(uint16_t *h, uint32_t v)
{
    h[0] = (uint16_t)((h[0] & ~0x040fu) | ((v >> 12) & 0xfu) | (((v >> 11) & 1u) << 10));
    h[1] = (uint16_t)((h[1] & ~0x70ffu) | (((v >> 8) & 7u) << 12) | (v & 0xffu));
}

int bicat_t2_prepare(struct bicat_ctl *c) { return t2_make_exec(c); }

static int x_mod_load(const char *name, void **exports, void **mem, uint32_t *mem_size)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (c->heap_t2) return ICAP_E_BUSY;                           /* the region is this app's heap                */
    if (!c->mod_t2exec) return ICAP_E_PERM;                       /* owner has not enabled a module region        */
    if (c->scr_on) return ICAP_E_BUSY;                             /* the region is the full screen right now      */
    if (t2_make_exec(c)) return ICAP_E_NOSYS;
    char path[48]; int n = 0;
    for (const char *s = SD_APPS_DIR; *s; ) path[n++] = *s++;
    for (int i = 0; name && name[i] && i < 12; i++) path[n++] = name[i];
    path[n] = 0;
    uint32_t fh; struct icap_header h;
    if (sd_open(path, &fh)) return ICAP_E_IO;
    int err = 0;
    uint8_t *base = (uint8_t *)T2_BASE;
    uint32_t limit = T2_END - T2_BASE;
    if (sd_read_all(fh, &h, sizeof h)) { err = ICAP_E_IO; goto out; }
    if (h.magic != ICAP_MAGIC || h.hdr_size != ICAP_HDR_SIZE || !(h.flags & MODF_TYPED)) { err = ICAP_E_ARG; goto out; }
    uint32_t img = h.load_size, rel = h.reloc_count * 4u, bss_end = img + h.bss_size;
    if ((img & 3u) || h.entry_off >= img || bss_end > limit || img + rel > limit) { err = ICAP_E_ARG; goto out; }
    uint32_t *relocs = (uint32_t *)(T2_END - rel);
    c->mod_state = 1;                                              /* loading: the old module is gone              */
    if (sd_read_all(fh, base, img) || (rel && sd_read_all(fh, relocs, rel))) { err = ICAP_E_IO; goto out; }
    if (bicat_crc32(bicat_crc32(0, base, img), (const uint8_t *)relocs, rel) != h.crc32) { err = ICAP_E_IO; goto out; }
    for (uint32_t i = 0; i < h.reloc_count; i++) {
        uint32_t r = relocs[i], off = r & 0x3fffffffu, t = r >> 30;
        if (off + 4 > img) { err = ICAP_E_ARG; goto out; }
        if (t == 0) { uint32_t *w = (uint32_t *)(base + off); *w += T2_BASE; }
        else if (t == 1) { uint16_t *hw = (uint16_t *)(base + off); thm_movt_put(hw, thm_movt_get(hw) + (T2_BASE >> 16)); }
        else if (t == 2) { uint32_t *w = (uint32_t *)(base + off); uint32_t v = ((*w >> 4) & 0xf000u) | (*w & 0xfffu);
                           v = (v + (T2_BASE >> 16)) & 0xffffu; *w = (*w & 0xfff0f000u) | ((v & 0xf000u) << 4) | (v & 0xfffu); }
        else { err = ICAP_E_ARG; goto out; }
    }
    for (uint32_t i = img; i < bss_end; i++) base[i] = 0;
    bicat_sync_icache(T2_BASE, T2_BASE + bss_end);
    uint32_t free0 = (T2_BASE + bss_end + 63u) & ~63u;
    *exports = base + h.entry_off; *mem = (void *)free0; *mem_size = T2_END - free0;
    c->mod_state = 2; c->mod_size = bss_end;
    for (int i = 0; i < 15; i++) c->mod_name[i] = h.name[i];
    c->mod_name[15] = 0;
out:
    sd_close(fh);
    if (err) c->mod_state = 3;
    return err;
}

int (*const bicat_mod_load_fn)(const char *, void **, void **, uint32_t *) = x_mod_load;
