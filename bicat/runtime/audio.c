/* B-ICAT audio core: Icom hands every 48 kHz receive-audio block (36 mono s16 samples, DX_REC L) to
 * bicat_audio_block() (hook at 0x2010ff8c). We decimate to the selected rate (8, 24 or 48 kHz) with a
 * Blackman-sinc anti-alias filter and write into a ring in the Tier-0 RAM carve (taken from the end of
 * Icom's malloc pool, the same 0x207f0000 cut ICAP has used on real radios). GPL-free, original code. */
#include <stdint.h>
#include "fir_tables.h"

#define RING_BASE   ((int16_t *)0x207f0000)   /* Tier-0 carve start                       */
#define RING_LEN    8192u                     /* samples (16 KB): 0.17 s at 48 kHz, 1 s at 8 kHz; the TX ring (tx.c) is the next 16 KB, the rest of
                                                 the old 128 KB ring is the app heap (svc.c)            */

#include "bicat_ctl.h"
#include "bicat_ready.h"

__attribute__((section(".bicat_ctl"))) struct bicat_ctl bicat_ctl = { 0x54414342u, 8000, 8000, 0, 0, 0, 0, 0, 0, 0, 0x207f0000u, RING_LEN,
                               0, 0, 150, 2, 0 };

static int16_t  hist[128];               /* input history (power of two, >= longest filter)        */
static uint32_t hpos;                    /* history write position                                 */
static uint32_t phase;                   /* input samples since the last output                    */

static inline void ring_put(int16_t v)
{
    struct bicat_ctl *c = &bicat_ctl;
    uint32_t n = c->ring_len;                     /* 16384, or 4096 for hfview=A decoder apps (loader.c)      */
    if (c->wr - c->rd >= n) { c->overruns++; c->rd = c->wr - n + 1; }   /* drop oldest */
    RING_BASE[c->wr & (n - 1)] = v;
    c->wr++;
}

static inline int16_t fir(const int16_t *h, uint32_t n)
{
    int32_t acc = 0;
    for (uint32_t k = 0; k < n; k++) acc += (int32_t)h[k] * hist[(hpos - 1 - k) & 127];
    acc >>= 15;
    return (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
}

static void process_block(struct bicat_ctl *c, const int16_t *blk)
{
    if (c->rate_req != c->rate &&
        (c->rate_req == 8000 || c->rate_req == 24000 || c->rate_req == 48000)) { c->rate = c->rate_req; phase = 0; }
    uint32_t d = c->rate == 48000 ? 1 : c->rate == 24000 ? 2 : 6;
    int16_t pk = 0;
    for (int i = 0; i < 36; i++) {
        int16_t s = blk[i];
        int16_t a = s < 0 ? (int16_t)-s : s; if (a > pk) pk = a;
        hist[hpos & 127] = s; hpos++;
        if (++phase >= d) {
            phase = 0;
            ring_put(d == 1 ? s : d == 2 ? fir(FIR_D2, FIR_D2_N) : fir(FIR_D6, FIR_D6_N));
        }
    }
    c->peak = pk;
}

/* Ready word (bicat_ready.h, docs/incident/HARDENING.md). In .bss: zero in the image and cleared by Icom's start-up
 * table, so it reads 0 at every boot until the init below has finished. Every hook checks it. */
volatile uint32_t bicat_ready;
extern uint32_t __bss_start__[], __bss_end__[];

/* B-ICAT's init, once, from the first receive-audio block (Icom's audio task: the RTOS and the DSP are up). The
 * .bss is cleared a third time (nothing of B-ICAT has run yet: every hook was gated), the Icom bindings are hashed,
 * and the ready word is written LAST. If the word is ever lost later (ctl.blocks != 0), B-ICAT stays off. */
static void bicat_runtime_init(struct bicat_ctl *c)
{
    for (volatile uint32_t *w = __bss_start__; w < __bss_end__; w++) *w = 0;
    bicat_bind_verify(c);                                     /* hash every Icom binding                   */
    c->scope_al = 1; c->scope_ev = 0; c->scope_floor = -1; c->scope_sweeps = 0;   /* API 33 defaults (cfg.c may say 0) */
    __asm__ volatile("dmb" ::: "memory");
    bicat_ready = BICAT_READY_MAGIC;
}

/* DSP -> CPU second word (Icom's receive audio), from Icom's audio task via its 8-block queue */
void bicat_audio_block(const int16_t *blk)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (bicat_ready != BICAT_READY_MAGIC) { if (!c->blocks) bicat_runtime_init(c); return; }
    if (c->stream_sel <= BICAT_STREAM_RX_) process_block(c, blk);
    c->blocks++;
    c->in_samples += 36;
    if ((c->blocks & 63) == 0 && !c->task_id) bicat_task_try_start(c);    /* ~48 ms, until the task runs    */
    if (!c->task_id && c->blocks % 133 == 0) bicat_overlay_tick(c);       /* fallback: no task -> hook-driven */
}

/* DSP -> CPU DX_REC block on the 250 us DMA tick (FUN_200ffd54, hook slot 0x1c), just before Icom fills the
 * CPU -> DSP half (FUN_200ffe2c): also the exact place to pace the speaker queue, one item per block. blk = the
 * first word's array (ring A, the same audio as RX_AF); Icom's split loop has already written the second word's
 * array right after it (blk + 36, ring B: "direct" TX audio / the mic in receive; docs/MIC_PATH.md). */
void bicat_mic_block(const int16_t *blk)
{
    struct bicat_ctl *c = &bicat_ctl;
    uint32_t s = c->stream_sel;
    c->mic_blocks++;
    if (s == BICAT_STREAM_MIC_ || s == BICAT_STREAM_MICD_) process_block(c, s == BICAT_STREAM_MIC_ ? blk : blk + 36);
    bicat_spk_pump();                                         /* app speech -> Icom's playback queue        */
}
/* WLAN remote TX audio (tx.c, while B-ICAT transmits) */
void bicat_stream_feed(const int16_t *blk) { process_block(&bicat_ctl, blk); }
