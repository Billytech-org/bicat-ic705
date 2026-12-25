/* beastovl.h - BillyBEAST's NAV overlay: the route planner (rt_plan_ovl, beastnav.h) and the place search (ns_query,
 * nav/navsearch.h) are in NAV.OVL on the card and run from the unused bottom of BEAST's 20 KB stack area (OVL_RUN,
 * OVL_MAX from build.sh). Spec docs/superpowers/specs/2026-12-20-beast-aprs-is-gaps-design.md 1.
 * build.sh links them in .ovl below the window (beast.ld); tools/mkapp_own.py --ovl writes NAV.OVL with every absolute
 * word at its run address and the build ID (CRC-32 of the file, ID word zero) in OVL_TAB.build and in ovl_want. The window calls them only through
 * OVL_TAB, read at OVL_RUN (a constant address: no relocation). Included by beast.c after beastnav.h.
 * SPDX-License-Identifier: MIT */
#define OVL_MAGIC 0x4c564f4eu                                        /* "NOVL" (tools/mkapp_own.py OVL_MAGIC) */
struct ovl_tab {
    uint32_t magic, build;                                           /* build: written by the packer */
    int (*plan)(int32_t, int32_t, int);
    int (*query)(struct nsearch *, const char *, int32_t, int32_t, struct ns_hit *, int);
};
__attribute__((section(".ovl.head"), used)) static const struct ovl_tab OVL_TAB = { OVL_MAGIC, 0, rt_plan_ovl, ns_query };
static volatile uint32_t ovl_want __attribute__((used)) = 0xffffffffu;   /* the packer writes NAV.OVL's build ID here */
static int ovl_ok;                                                   /* 1: NAV.OVL loaded and checked (until BEAST exits) */
static uint32_t ovl_crc(const uint8_t *p, int n)                     /* zlib.crc32 with bytes 4..7 (the build ID) as zero */
{
    uint32_t c = 0xffffffffu;
    for (int i = 0; i < n; i++) { c ^= i >= 4 && i < 8 ? 0u : p[i]; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xedb88320u & -(c & 1u)); }
    return ~c;
}
#ifdef BEAST_WEB                                                     /* web demo (web/): the overlay is linked in, no NAV.OVL file */
#define OVL_T (&OVL_TAB)
static const char *ovl_load(void) { if (!ovl_ok) { ovl_ok = 1; RT.msg[0] = 0; } return 0; }
#include "../../web/shim/hooks.h"                                   /* the page's tour: state + camera */
#else
#define OVL_T ((const struct ovl_tab *)OVL_RUN)
static const char *ovl_load(void)                                    /* 0: ready; else the text for the NAV page */
{
    if (ovl_ok) return 0;
    int fd = icap_open("NAV.OVL", ICAP_O_READ);
    if (fd == ICAP_E_NOFD && MP.fd >= 0) { icap_close(MP.fd); MP.fd = -1; pk_cur = -1; fd = icap_open("NAV.OVL", ICAP_O_READ); }   /* 4 handles: free the map's (as sym_open) */
    if (fd < 0) return fd == ICAP_E_IO ? "NAV.OVL missing" : fd == ICAP_E_NOFD ? "NAV.OVL busy: no free file handle" : "NAV.OVL open error";   /* not found = ICAP_E_IO (svc.c s_f_open) */
    uint8_t one; int n = icap_read(fd, (void *)OVL_RUN, OVL_MAX), more = n == (int)OVL_MAX && icap_read(fd, &one, 1) > 0;
    icap_close(fd);
    if (n < 0) return "NAV.OVL read error";
    const struct ovl_tab *t = (const struct ovl_tab *)OVL_RUN;
    if (n < (int)sizeof *t || more || t->magic != OVL_MAGIC || t->build != ovl_want) return "NAV.OVL wrong version";
    if (ovl_crc((const uint8_t *)OVL_RUN, n) != ovl_want) return "NAV.OVL damaged";   /* cut short or corrupted body */
    /* new code for instruction fetch: as loader.c bicat_sync_icache (apps run in SYS mode: CP15 maintenance allowed) */
    for (uint32_t a = OVL_RUN & ~31u; a < OVL_RUN + (uint32_t)n; a += 32) __asm__ volatile("mcr p15, 0, %0, c7, c11, 1" :: "r"(a));   /* DCCMVAU */
    __asm__ volatile("dsb" ::: "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0));        /* ICIALLU */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0));        /* BPIALL  */
    __asm__ volatile("dsb\n isb" ::: "memory");
    ovl_ok = 1; RT.msg[0] = 0; return 0;                             /* no stale "NAV.OVL missing" on the NAV page */
}
#endif
static int rt_plan(int32_t la, int32_t lo, int quiet)
{
    const char *e = ovl_load(); if (e) { scpy(RT.msg, e, sizeof RT.msg); return -1; }
    return OVL_T->plan(la, lo, quiet);
}
static int ovl_query(struct nsearch *s, const char *q, int32_t la, int32_t lo, struct ns_hit *h, int maxh)
{
    const char *e = ovl_load(); if (e) { scpy(RT.msg, e, sizeof RT.msg); return -1; }
    return OVL_T->query(s, q, la, lo, h, maxh);
}
