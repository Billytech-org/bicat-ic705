/* B-ICAT transmit (M4). App audio (mono s16 at 8, 24 or 48 kHz) goes into a TX ring; Icom's audio-out path asks for
 * 36 samples at 48 kHz every 0.75 ms through the WLAN-audio function we hook (0x2010026c -> bicat_tx_fill), and
 * gets them interpolated to 48 kHz (polyphase, the same Blackman-sinc designs as the RX decimators). While B-ICAT
 * transmits, the modulation-source lookup answers "WLAN" (hook.S). Keying with Icom's own tx_set(on, 2).
 *
 * Safety (owner rules): TX only when BICAT.CFG has tx=1 (owner arms it), radio in USB-D or FM-D, DATA MOD = WLAN
 * (setting 0x203eaac9 = 3, as ICAP requires), Icom's tx_permitted() = 1, TX bindings verified. Hard limit
 * ctl.tx_max_s (default 120 s), unkey on should_stop / app exit / tx_end; tx_end drains the ring first. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "bicat.h"
#include "bind_table_idx.h"
#include "icom_addr.h"
#include "fir_tables.h"

/* TX ring in the Tier-0 carve, next to the RX ring (2026-11-28: moved out of the code gap for crash isolation):
 * normal 0x207f4000, 8192 samples (1 s at 8 kHz, 0.17 s at 48 kHz); hfview=A decoders 0x207f2000, 4096 samples
 * (their heap starts at 0x207f4000). Chosen at key-up; the memory mode only changes when an app is loaded. */
static int16_t *txr;
static uint32_t TXR_LEN;
static volatile uint32_t txr_wr, txr_rd;
volatile uint32_t bicat_tx_active;             /* read by the modulation-source hook                            */
static int16_t hist[32];                       /* interpolator history (input samples)                          */
static uint32_t hpos, phase;
static uint32_t tx_t0;                         /* key-up time (ms, audio clock)                                 */
static volatile uint32_t empty_since;          /* ms when the ring last ran dry (0 = has data)                  */
static volatile uint32_t draining;             /* API 35: rt_tx_end is draining the ring (heartbeat paused)     */
static volatile uint32_t beat_blk;             /* API 35: ctl.tx_blocks at the last beat (the fill's own clock) */

#define MODE_CODE() ((uint32_t)((*(volatile uint8_t *)0x203e212fu & 0xf0u) | (*(volatile uint8_t *)0x203e2130u & 1u) << 8))
#define DATA_MOD    (*(volatile uint8_t *)0x203eaac9u)
/* Cold control paths (key-up, gate, end, watchdog, API 35 services) are Thumb-2 -Os (RB room, docs/RUNTIME_RB.md 1);
 * the 0.75 ms audio fill and the write path stay ARM -O2. */
#define COLD __attribute__((target("thumb"), optimize("Os")))
static uint32_t now_ms(void) { return (uint32_t)(((uint64_t)bicat_ctl.in_samples) / 48u); }

/* Icom's TX request (0x203806f4 bit 0x20) is shared with CI-V 1C 00 (USB, Bluetooth serial, WLAN remote). tx_set
 * records the requester in 0x20380703 (written only; nothing in the firmware reads it): B-ICAT uses its own value,
 * so it can tell a remote CI-V client from itself and never unkeys a transmission someone else is making. */
#define BICAT_TX_SRC 0x42
#define TX_SRC (*(volatile uint8_t *)0x20380703u)
static int tx_set(int on)
{
    return ((int (*)(int, int))bicat_bind_addr(BIND_IDX_TX_SET))(on, on ? BICAT_TX_SRC : 0xff);
}
static int request_set(void) { return (*(volatile uint8_t *)0x203806f4u & 0x20u) != 0; }
static int request_ours(void) { return request_set() && TX_SRC == BICAT_TX_SRC; }
static int we_keyed;                                    /* B-ICAT raised the request in this session             */
static int tx_permitted(void)
{
    return ((int (*)(void))bicat_bind_addr(BIND_IDX_TX_PERMITTED))();
}

static int key_external;                                /* BICAT_KEY_EXTERNAL selected by the app             */
/* API 35: Icom's RF POWER setting of the band in use, as its CI-V 14 0A read handler finds it (E 0x20025218: band class
 * of the selected VFO's band index 0x2038070e[vfo], then byte 0x203eaa49 + 0x6d3 + class; the same RAM in all four
 * variants, the class function bound and hash-checked: BIND_RB). Raw 0..255 (Icom's 0 % .. 100 %), or -1. */
COLD int rt_tx_power_raw(void)
{
    uint32_t f = bicat_bind_rb_addr(BIND_RB_IDX_RF_BAND);
    if (!f) return -1;
    uint32_t vfo = (*(volatile uint8_t *)0x203e84c0u >> 1) & 1u;
    uint32_t cls = ((uint32_t (*)(uint32_t))f)(*(volatile uint8_t *)(0x2038070eu + vfo));
    if (cls > 7u) return -1;
    return *(volatile uint8_t *)(0x203eb11cu + cls);
}
/* 1 = the ceiling is set (txpwr= 1..99) and Icom's setting, in whole per cent as the radio shows it (rounded), is above
 * it; an unreadable setting counts as above */
COLD int rt_tx_power_over(void)
{
    uint32_t cap = bicat_ctl.tx_pwr;
    if (!cap || cap >= 100u) return 0;
    int r = rt_tx_power_raw();
    return r < 0 || ((uint32_t)r * 100u + 127u) / 255u > cap;
}
/* reason the radio cannot transmit now, 0 = ready (also reported in ctl.tx_gate) */
COLD int rt_tx_gate(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!(c->bind_ok & BIND_G_TX)) return 1;            /* TX functions did not verify (other firmware)         */
    if (!c->tx_armed) return 2;                         /* owner has not armed TX (BICAT.CFG tx=1)              */
    uint32_t m = MODE_CODE() & 0x1f0u;
    if (m != 0x110u && m != 0x170u) return 3;           /* not USB-D / FM-D                                     */
    if (DATA_MOD != 3) return 4;                        /* DATA MOD is not WLAN                                 */
    if (!tx_permitted()) return 5;                      /* Icom says no (TX inhibit, band, PTT lock ...)        */
    if (rt_tx_power_over()) return 18;                  /* API 35: Icom's RF POWER above the txpwr= ceiling     */
    if (c->tx_idle_min && !key_external &&              /* API 35: program keying, nobody touched the radio     */
        now_ms() - c->op_ms > (uint32_t)c->tx_idle_min * 60000u) return 19;
    return 0;
}

/* called from Icom's audio-out path (hook), 36 samples at 48 kHz per call */
int bicat_tx_fill(int16_t *dst, int enable)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (bicat_tx_active != 1) return 0;                   /* only B-ICAT's own value (hook.S also gates on ready)  */
    if (c->stream_sel == BICAT_STREAM_NET_ && enable) {   /* NETMIC: take the WLAN client's audio as Icom would in */
        int16_t s[36];                                    /* this TX (mode 2), hand it to the app, send ours instead */
        ((void (*)(int16_t *, int))ICOM_TX_WLAN_AUDIO)(s, 1);
        bicat_stream_feed(s);
    }
    uint32_t L = c->tx_rate == 48000 ? 1 : c->tx_rate == 24000 ? 2 : 6;
    const int16_t *h = L == 6 ? FIR_D6 : FIR_D2;
    uint32_t taps = L == 6 ? FIR_D6_N / 6 : FIR_D2_N / 2;
    int32_t pk = 0;
    for (int i = 0; i < 36; i++) {
        if (phase == 0) {                                 /* need the next input sample                         */
            int16_t x = 0;
            if (txr_rd != txr_wr) { x = txr[txr_rd & (TXR_LEN - 1)]; txr_rd++; empty_since = 0; }
            else { c->tx_under++; if (!empty_since) empty_since = now_ms() | 1u; }
            hist[hpos & 31] = x; hpos++;
        }
        int32_t y;
        if (L == 1) y = hist[(hpos - 1) & 31];
        else {
            int32_t acc = 0;
            for (uint32_t k = 0; k < taps; k++) acc += (int32_t)h[phase + k * L] * hist[(hpos - 1 - k) & 31];
            y = (acc * (int32_t)L) >> 15;
        }
        y = (y * (int32_t)c->tx_gain) >> 15;
        if (y > 32767) y = 32767; else if (y < -32768) y = -32768;
        dst[i] = (int16_t)y;
        if (y < 0) y = -y;
        if (y > pk) pk = y;
        if (++phase >= L) phase = 0;
    }
    c->tx_peak = (uint32_t)pk;
    c->tx_blocks++;
    return 1;
}

static int ext_session;                                 /* this transmission did not key: never unkey          */
COLD int rt_tx_set_keying(uint32_t m)
{
    if (m == BICAT_KEY_IMMEDIATE_) { key_external = 0; return 0; }
    if (m == BICAT_KEY_EXTERNAL_) { key_external = 1; return 0; }
    return ICAP_E_NOSYS;
}
static int icom_keyed(void) { return (*(volatile uint8_t *)0x203806f4u & 0xa0u) != 0; }   /* see svc.c radio_state */
/* the microphone PTT line itself: MICPTT = RZ/A1H P5_5 (service manual: IC701 ball C10), copied by Icom's
 * FUN_2011df28 ((PPR5 & 0x20) >> 5) to radio state 0x203e1b30 + 0x33b; 1 = pressed (emulator: keys the radio) */
int bicat_mic_ptt(void) { return *(volatile uint8_t *)0x203e1e6bu != 0; }
/* Icom's TX arbiter (FUN_201095f8) ORs every reason to transmit into 0x203809ac: 0x400 mic PTT (debounced P5_5),
 * 0x200 Bluetooth headset PTT (P5_6 while BT is connected), 0x20 USB SEND (virtual COM DTR/RTS, setting +0x86),
 * 0x8000 TX request (tx_set: CI-V 1C 00 over USB/Bluetooth, B-ICAT), 0x4000 VOX (read from the code). */
uint32_t bicat_tx_reasons(void) { return *(volatile uint32_t *)ICOM_RAM_TX_REASONS; }
int bicat_operator_ptt(void) { return (bicat_tx_reasons() & 0x600u) != 0 || bicat_mic_ptt(); }
static int ext_hold;                                    /* B-ICAT holds the radio keyed (Icom request bit)       */
static uint32_t ptt_up_since;

COLD int rt_tx_begin(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (bicat_tx_active || c->mic_state) return ICAP_E_BUSY;   /* API 35: never while mic listen is on        */
    int g = rt_tx_gate();
    if (!g && key_external && !icom_keyed()) g = 9;     /* external keying, but the radio is not keyed         */
    if (!g && !key_external && (request_set() || (bicat_tx_reasons() & 0x7fffu)))
        g = 13;                                         /* someone else is transmitting (CI-V client, PTT, USB
                                                           SEND, VOX ...): never take over their transmission  */
    c->tx_gate = (uint32_t)g;
    if (g) return ICAP_E_PERM;
    txr = (int16_t *)(c->hf_mode ? 0x207f2000u : 0x207f4000u); TXR_LEN = c->hf_mode ? 4096u : 8192u;
    txr_rd = txr_wr = 0; hpos = 0; phase = 0;
    for (int i = 0; i < 32; i++) hist[i] = 0;
    c->tx_under = 0; c->tx_blocks = 0; empty_since = 0; draining = 0; beat_blk = 0;
    bicat_tx_active = 1;                                  /* audio + modulation source first, then key            */
    ext_session = key_external;
    if (ext_session) {
        /* the operator keyed; B-ICAT adds Icom's own TX request so that releasing PTT does not drop the carrier
         * before the app's terminator is out (TX tail). Emulator-verified: request accepted while PTT is held,
         * radio stays keyed after release, tx_set(0) unkeys. */
        ext_hold = (!request_set() && tx_set(1)) ? 1 : 0;   /* a remote CI-V client already holds it: leave it */
        we_keyed = ext_hold;
        ptt_up_since = 0;
        tx_t0 = now_ms(); c->tx_beat = tx_t0; c->tx_keyed = (uint32_t)ext_hold; c->tx_count++; return 0;
    }
    int r = tx_set(1);
    if (!r) { bicat_tx_active = 0; c->tx_gate = 6; return ICAP_E_PERM; }
    we_keyed = 1;
    tx_t0 = now_ms(); c->tx_beat = tx_t0;
    c->tx_keyed = 1; c->tx_count++;
    return 0;
}
/* the limit in force: BICAT.CFG txmax, or the app's own (its .APP header) when that is shorter */
static uint32_t limit_ms(void)
{
    uint32_t s = bicat_ctl.tx_max_s, a = bicat_ctl.app_txmax;
    return (a && a < s ? a : s) * 1000u;
}

int rt_tx_write(const int16_t *buf, int n)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!bicat_tx_active) return ICAP_E_PERM;
    if (now_ms() - tx_t0 > limit_ms()) { rt_tx_stop(); c->tx_gate = 7; return ICAP_E_PERM; }   /* hard limit (API 35: says why) */
    int k = 0;
    while (k < n && txr_wr - txr_rd < TXR_LEN) { txr[txr_wr & (TXR_LEN - 1)] = buf[k++]; txr_wr++; }
    if (k) { c->tx_beat = now_ms(); beat_blk = c->tx_blocks; }   /* API 35: a write that queued is a heartbeat   */
    return k;                                             /* 0 = ring full: the app retries                       */
}

void rt_tx_stop(void)                                  /* immediate: unkey, then release the audio path        */
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!bicat_tx_active) return;
    /* unkey only what B-ICAT keyed and still owns: if a CI-V client re-keyed meanwhile (requester changed), the
     * radio stays keyed for it; if it already unkeyed us, there is nothing to undo */
    if (we_keyed && request_ours()) tx_set(0);
    else if (we_keyed && request_set()) c->tx_gate = 14;   /* handed over to another requester                   */
    bicat_tx_active = 0; ext_session = 0; ext_hold = 0; we_keyed = 0;
    c->tx_keyed = 0;
}

COLD void rt_tx_end(void)                                   /* drain what is queued (max 2 s), then unkey           */
{
    draining = 1;                                         /* the app's last word: the heartbeat no longer counts  */
    for (int i = 0; i < 400 && bicat_tx_active && txr_rd != txr_wr; i++) bicat_os_delay(5);
    bicat_os_delay(20);                                   /* last interpolated block out                          */
    rt_tx_stop();
}

/* B-ICAT task, every 50 ms: the limits hold even if the app stops calling us */
COLD void rt_tx_watchdog(void)
{
    struct bicat_ctl *c = &bicat_ctl;
    if (!bicat_tx_active) return;
    uint32_t now = now_ms(), es = empty_since;
    if (now - tx_t0 > limit_ms()) { rt_tx_stop(); c->tx_gate = 7; return; }                 /* hard limit     */
    /* API 35 heartbeat, in two clocks: the audio clock (in_samples, Icom's receive task) and the TX fill's blocks (0.75 ms
     * each, Icom's audio-out at the hardware rate), so it holds even if the receive audio path stalls */
    if (c->tx_hb_ms && !draining && ((int32_t)(now - c->tx_beat) > (int32_t)c->tx_hb_ms ||
                                     (c->tx_blocks - beat_blk) * 3u > c->tx_hb_ms * 4u)) { rt_tx_stop(); c->tx_gate = 15; return; }
    if (rt_tx_power_over()) { rt_tx_stop(); c->tx_gate = 18; return; }                     /* RF POWER raised */
    if (es && (int32_t)(now - es) > 3000) { rt_tx_stop(); c->tx_gate = 8; }  /* app stalled (signed: es = now | 1 may be 1 ms ahead) */
    if (ext_session && !ext_hold && !icom_keyed()) { rt_tx_stop(); c->tx_gate = 10; }       /* PTT released   */
    if (we_keyed && !request_set() && !(ext_session && bicat_operator_ptt())) {
        rt_tx_stop(); c->tx_gate = 12; return;          /* another client unkeyed (CI-V 1C 00 00): end cleanly */
    }
    if (ext_session && ext_hold) {                      /* tail: at most 2 s after PTT release, then unkey      */
        if (bicat_operator_ptt()) ptt_up_since = 0;    /* hand mic or Bluetooth headset PTT still held           */
        else if (!ptt_up_since) ptt_up_since = now | 1u;
        else if (now - ptt_up_since > 2000u) { rt_tx_stop(); c->tx_gate = 11; }
    }
}

/* API 35: HALT. Unkey now; what is still in the ring is dropped (rt_tx_stop releases the audio path at once). */
COLD void rt_tx_abort(void)
{
    if (!bicat_tx_active) return;
    rt_tx_stop(); bicat_ctl.tx_gate = 17;
}
/* API 35: the app's transmit heartbeat (0 off, 100..2000 ms); every call is also a beat */
COLD int rt_tx_heartbeat(uint32_t ms)
{
    if (ms && (ms < 100u || ms > 2000u)) return ICAP_E_ARG;
    bicat_ctl.tx_beat = now_ms(); beat_blk = bicat_ctl.tx_blocks; bicat_ctl.tx_hb_ms = ms;
    return 0;
}
COLD int rt_tx_set_rate(uint32_t hz)
{
    if (hz != 8000 && hz != 24000 && hz != 48000) return ICAP_E_ARG;
    if (bicat_tx_active) return ICAP_E_BUSY;
    bicat_ctl.tx_rate = hz;
    return (int)hz;
}
