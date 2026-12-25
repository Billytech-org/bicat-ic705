/* B-ICAT binding verification: every Icom function B-ICAT may call is listed in bind/bind_table.h with a hash of
 * its first bytes in the stock 705E140 image. Re-hash RAM once; a group (TASK, AUDIO, SD, DECODE, TX) is enabled
 * only if all its entries match, so a different firmware build disables features instead of crashing. */
#include <stdint.h>
#include <stddef.h>
#include "bicat_ctl.h"
_Static_assert(offsetof(struct bicat_ctl, net_bind) == 0x40c && offsetof(struct bicat_ctl, rb_bind) == 0x428 &&
               offsetof(struct bicat_ctl, dv_app) == 0x44c && sizeof(struct bicat_ctl) == 0x45c,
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
    uint32_t sb = 0;                                    /* NETSRV (API 34): own table, all or nothing, needs NET */
    for (uint32_t i = 0; i < BIND_NETSRV_COUNT; i++)
        if (fnv((const uint8_t *)(bind_netsrv_table[i].addr & ~1u), BIND_HASH_LEN) != bind_netsrv_table[i].hash) sb |= 1u << (16 + i);
    c->net_bind = (BIND_NET_COUNT && !nb ? 1u : nb) | (BIND_NET_COUNT && !nb && BIND_NETSRV_COUNT && !sb ? 2u : sb);
    uint32_t rb = 0;                                    /* RB (API 35): own table, all or nothing */
    for (uint32_t i = 0; i < BIND_RB_COUNT; i++)
        if (fnv((const uint8_t *)(bind_rb_table[i].addr & ~1u), BIND_HASH_LEN) != bind_rb_table[i].hash) rb |= 1u << (8 + i);
    c->rb_bind = BIND_RB_COUNT && !rb ? 1u : rb;
    c->bind_done = 1;
}

uint32_t bicat_bind_addr(uint32_t idx) { return bind_table[idx].addr; }
/* idx 0..6: NET (bind_net_table); 7..11: NETSRV (bind_netsrv_table, net.c SL_BIND..). 0 = not verified / bad index */
uint32_t bicat_bind_net_addr(uint32_t idx)
{
    if (idx < BIND_NET_COUNT) return (bicat_ctl.net_bind & 1u) ? bind_net_table[idx].addr : 0;
    idx -= 7;
    return idx < BIND_NETSRV_COUNT && (bicat_ctl.net_bind & 2u) ? bind_netsrv_table[idx].addr : 0;
}
/* RB group entry (BIND_RB_IDX_*), 0 = not verified */
uint32_t bicat_bind_rb_addr(uint32_t idx) { return idx < BIND_RB_COUNT && (bicat_ctl.rb_bind & 1u) ? bind_rb_table[idx].addr : 0; }
