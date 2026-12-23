/* RAM in use by the running app: the same figure as B-ICAT's status strip (bicat/runtime/strip.c), so SYSMON and
 * the top row always agree: image + bss + stack high water + heap high water, of app window + stack + heap.
 * Returns the percentage (or -1 with no app), use / tot in bytes. SPDX-License-Identifier: MIT */
#ifndef SYSMON_RAM_H
#define SYSMON_RAM_H
static inline int sysmon_ram(const struct bicat_stats *s, uint32_t *use, uint32_t *tot)
{
    struct icap_meminfo mi;
    *use = *tot = 0;
    if (s->app_state != 2 || icap_mem_info(&mi) != 0) return -1;
    *tot = (mi.app_limit - mi.app_base) + s->app_stack_size + icap_heap_size();
    *use = (mi.bss_end - mi.app_base) + s->app_stack_used + (uint32_t)s->heap_used_kb * 1024u;
    return *tot ? (int)(*use * 100u / *tot) : 0;
}
#endif
