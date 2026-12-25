/* API 35 (runtime release RB, docs/RUNTIME_RB.md 2, docs/MIC_PATH.md 7.1): mic listen. The operator's hand mic on ring B
 * (BICAT_STREAM_MIC_DIRECT) while the radio RECEIVES, for apps that send the voice to a network (BillySpot TALK).
 *
 * How: Icom's routing (E 0x20060b84, DSP source mask and mic switch) has, in its receive branch only (0x203806f4 bit 0x80
 * clear), one question that turns the mic on: "is a Voice TX screen open?" (bl 0x200f125c at 0x20060f10: screen ids 0x98 /
 * 0xd7). Hook slot 0x4c answers "yes" while mic listen is on, as if the Voice TX record screen were open; Icom then
 * clears DSP word 0 bit 2 itself and ring B carries the mic. Nothing else of Icom's changes.
 *
 * It never keys the radio:
 *   - the hook sits in the receive branch; Icom's transmit branch never asks it (a transmission is routed as stock);
 *   - it answers "yes" only while the radio is not keyed (0x203806f4 & 0xa0) and Icom's VOX is off (vox_on, bound and
 *     hash-checked: with VOX on, the operator's voice in receive could trip VOX and key the radio);
 *   - the service refuses while transmitting or with VOX on, tx_begin is ICAP_E_BUSY while it is on, and a VOX keying
 *     reason (0x4000 in Icom's TX arbiter) ends it;
 *   - it needs BICAT.CFG miclisten=1 (off by default) until the radio check MC1 (RADIO_TODO) has shown ring B carries the
 *     mic in receive (MICPROBE stage 2) and the air stays clean.
 * Icom runs its routing on events, so after each change B-ICAT's task has it run again through Icom's own CI-V handler
 * of a setting the routing reads (DATA OFF MOD, 1A 05 01 18, set to its current value: nothing changes but the routing;
 * one try per change: whether Icom also writes its settings EEPROM for an unchanged value is radio check MC2). */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "bind_table_idx.h"
#include "icom_addr.h"

int bicat_civ_set1a05(const uint8_t *d, int n);          /* freq.c */
extern volatile uint32_t bicat_tx_active;
#define KEYED()     (bicat_tx_active || (*(volatile uint8_t *)0x203806f4u & 0xa0u))
#define DATA_OFF_MOD (*(volatile uint8_t *)0x203eaac8u)          /* 1A 05 01 18 (docs/MIC_PATH.md 10, emu_txsetup.py) */

static int vox_on(void)
{
    uint32_t f = bicat_bind_rb_addr(BIND_RB_IDX_VOX_ON);
    return !f || ((int (*)(void))f)() != 0;                       /* not verified: count as on (never listen)        */
}
/* hook slot 0x4c (hook.S), Icom's routing task: 1 = answer "Voice TX screen open" (mic on in receive) */
int bicat_mic_hook_on(void)
{
    uint32_t s = bicat_ctl.mic_state;
    if (s != BICAT_ML_PENDING && s != BICAT_ML_ON) return 0;
    if (*(volatile uint8_t *)0x203806f4u & 0xa0u) return 0;
    return !vox_on();
}
/* app task (audio_set_stream): on = MIC_DIRECT | BICAT_MICF_LISTEN, off = any other stream */
int rt_mic_listen(int on)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!on) { if (c->mic_state) c->mic_state = BICAT_ML_LEAVING; return 0; }
    if (!c->mic_cfg) return ICAP_E_PERM;                          /* BICAT.CFG miclisten=1 (radio check first)       */
    if (!(c->rb_bind & 1u)) return ICAP_E_NOSYS;
    if (KEYED() || vox_on()) return ICAP_E_BUSY;
    if (c->mic_state != BICAT_ML_ON) c->mic_state = BICAT_ML_PENDING;
    return 0;
}
static int rerun(struct bicat_ctl *c)                             /* Icom's routing runs again; 0 = done             */
{
    uint8_t d[3] = { 0x01, 0x18, DATA_OFF_MOD };
    if (d[2] > 3u) return -1;
    c->mic_reruns++;
    return bicat_civ_set1a05(d, 3) ? -1 : 0;                      /* 0 = FB (Icom took it)                           */
}
void bicat_mic_app_ended(void) { rt_mic_listen(0); }
/* B-ICAT task, 20 Hz */
void bicat_mic_tick(struct bicat_ctl *c)
{
    switch (c->mic_state) {
    case BICAT_ML_PENDING:
        if (!c->mic_cfg) { c->mic_state = BICAT_ML_LEAVING; break; }
        rerun(c); c->mic_state = BICAT_ML_ON;      /* one try per change (each goes through Icom's setter); if Icom
                                                      refused it (keyed), its own unkey re-runs the routing anyway */
        break;
    case BICAT_ML_LEAVING:
        rerun(c); c->mic_state = BICAT_ML_OFF;
        break;
    case BICAT_ML_ON:
        if (!c->mic_cfg || (bicat_tx_reasons() & 0x4000u)) c->mic_state = BICAT_ML_LEAVING;   /* VOX keyed: end it */
        else if (vox_on()) c->mic_state = BICAT_ML_VOX;                     /* the hook already says no        */
        break;
    case BICAT_ML_VOX:
        if (!c->mic_cfg) c->mic_state = BICAT_ML_LEAVING;
        else if (!vox_on() && !KEYED()) c->mic_state = BICAT_ML_PENDING;
        break;
    }
}
