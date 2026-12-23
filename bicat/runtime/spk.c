/* B-ICAT speaker playback (API 4): apps write 8 kHz speech; B-ICAT feeds it to the DSP the way Icom's own WAV
 * player does. Icom's CPU -> DSP stream (DR_AF, SSIF0 TX, DMA ch4) carries in its first slot 6 samples per 36-frame
 * block popped from "queue A" (0x20401100: 13 items of 6 int16, write index +0x9c, read index +0x9d), zero-stuffed
 * to 48 kHz; Icom's player (FUN_201102b0) fills that queue when a recording plays (docs/VOCODER_PLAN.md 3a).
 * Our pump runs from the microphone hook on the 250 us DMA tick right before the consumer (FUN_200ffe2c), one
 * call per block (single producer / single consumer, data before index); it pushes only while Icom's player has
 * nothing queued. Original code, GPL-free. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */

#define QA_BASE   ((volatile uint8_t *)0x20401100u)
#define QA_N      13u
#define QA_WR     0x9c
#define QA_RD     0x9d
#define PLAYER_RD (*(volatile uint16_t *)0x20428900u)      /* Icom player's record ring: rd +0xc0, wr +0xc2 of 0x20428840 */
#define PLAYER_WR (*(volatile uint16_t *)0x20428902u)

#define SPK_LEN   4096u                                   /* 0.5 s at 8 kHz                                       */
#define PREFILL   480u                                    /* 60 ms before the first push (app task jitter)        */
#define KEEP      3u                                      /* queue items kept ahead of the DSP (2.25 ms)          */
#define IDLE_STOP 1333u                                   /* blocks (~1 s) of empty ring -> playback ends         */

#define ring ((int16_t *)0x2082c400u)                    /* 8 KB in the Tier-0 carve (former task stack half),   */
                                                         /* not in the 87 KB code gap (2026-11-27)               */
static volatile uint32_t r_wr, r_rd;
static uint32_t empty_blocks, primed;

int rt_spk_write(const int16_t *b, int n)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!b || n < 0) return -2;
    uint32_t room = SPK_LEN - (r_wr - r_rd), k = (uint32_t)n < room ? (uint32_t)n : room;
    for (uint32_t i = 0; i < k; i++) ring[(r_wr + i) & (SPK_LEN - 1)] = b[i];
    r_wr += k;
    if (!c->spk_active) { primed = 0; empty_blocks = 0; c->spk_active = 1; }
    return (int)k;
}

int rt_spk_room(void) { return (int)(SPK_LEN - (r_wr - r_rd)); }

void rt_spk_stop(void) { bicat_ctl.spk_active = 0; r_rd = r_wr; primed = 0; }

static void mute_update(struct bicat_ctl *c)
{
    uint32_t m = c->spk_mute_mode == 1 || (c->spk_mute_mode == 2 && c->spk_active);
    if (m != c->spk_mute) {
        c->spk_mute = m;
        /* make Icom recompute the gate now: the same "settings changed" flags its own setters raise
         * (FUN_2011ac1c / FUN_2011acec: 0x20380b91..0x20380b94, consumed by FUN_2011e22c's DSP updates) */
        *(volatile uint8_t *)ICOM_RAM_SPK_UPD0 = 1; *(volatile uint8_t *)ICOM_RAM_SPK_UPD1 = 1;
        *(volatile uint8_t *)ICOM_RAM_SPK_UPD2 = 1; *(volatile uint8_t *)ICOM_RAM_SPK_UPD3 = 1;
    }
}

int rt_spk_set_mute(uint32_t mode)
{
    if (mode > 2) return -2;
    bicat_ctl.spk_mute_mode = mode;
    mute_update(&bicat_ctl);
    return 0;
}

/* one call per 36-sample block (48 kHz) from bicat_audio_block() */
void bicat_spk_pump(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    mute_update(c);
    if (!c->spk_active) return;
    if (PLAYER_RD != PLAYER_WR) { c->spk_busy++; return; }          /* Icom's player owns the queue now  */
    uint32_t avail = r_wr - r_rd;
    if (!primed) { if (avail < PREFILL) return; primed = 1; }
    for (;;) {
        uint32_t wr = QA_BASE[QA_WR], rd = QA_BASE[QA_RD];
        if (wr >= QA_N || rd >= QA_N) { c->spk_errors++; rt_spk_stop(); return; }  /* not the layout we know */
        uint32_t queued = (wr + QA_N - rd) % QA_N;
        if (queued >= KEEP) break;
        avail = r_wr - r_rd;
        if (avail < 6) {
            if (queued == 0) c->spk_under++;
            if (++empty_blocks >= IDLE_STOP) { c->spk_active = 0; primed = 0; }
            return;
        }
        volatile int16_t *item = (volatile int16_t *)(QA_BASE + wr * 12u);
        for (int i = 0; i < 6; i++) item[i] = ring[(r_rd + (uint32_t)i) & (SPK_LEN - 1)];
        r_rd += 6;
        QA_BASE[QA_WR] = (uint8_t)(wr + 1 >= QA_N ? 0 : wr + 1);
        c->spk_samples += 6;
        empty_blocks = 0;
    }
}
