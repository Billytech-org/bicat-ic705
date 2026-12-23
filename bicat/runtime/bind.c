/* B-ICAT binding verification: every Icom function B-ICAT may call is listed in bind/bind_table.h with a hash of
 * its first bytes in the stock 705E140 image. Re-hash RAM once; a group (TASK, AUDIO, SD, DECODE, TX) is enabled
 * only if all its entries match, so a different firmware build disables features instead of crashing. */
#include <stdint.h>
#include <stddef.h>
#include "bicat_ctl.h"
_Static_assert(offsetof(struct bicat_ctl, net_bind) == 0x40c && sizeof(struct bicat_ctl) == 0x428,
               "the control block layout is shared with tools that peek it (radio_bench, emulator gates): append only");
struct bind_entry { const char *name; uint32_t addr; uint32_t group; uint32_t hash; };
#include "bind_table.h"

static uint32_t fnv(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811c9dc5u;
    while (n--) h = (h ^ *p++) * 0x01000193u;
    return h;
}

void bicat_bind_verify(struct bicat_ctl *c)
{
    uint32_t bad_groups = 0, all = 0, bad = 0;
    for (uint32_t i = 0; i < BIND_COUNT; i++) {
        const struct bind_entry *e = &bind_table[i];
        all |= e->group;
        if (fnv((const uint8_t *)(e->addr & ~1u), BIND_HASH_LEN) != e->hash) { bad |= 1u << i; bad_groups |= e->group; }
    }
    c->bind_bad = bad;
    c->bind_ok = all & ~bad_groups;
    uint32_t nb = 0;                                    /* NET group: own table, all or nothing */
    for (uint32_t i = 0; i < BIND_NET_COUNT; i++)
        if (fnv((const uint8_t *)(bind_net_table[i].addr & ~1u), BIND_HASH_LEN) != bind_net_table[i].hash) nb |= 1u << (8 + i);
    c->net_bind = BIND_NET_COUNT && !nb ? 1u : nb;
    c->bind_done = 1;
}

uint32_t bicat_bind_addr(uint32_t idx) { return bind_table[idx].addr; }
uint32_t bicat_bind_net_addr(uint32_t idx)
{
    return idx < BIND_NET_COUNT && (bicat_ctl.net_bind & 1u) ? bind_net_table[idx].addr : 0;
}
