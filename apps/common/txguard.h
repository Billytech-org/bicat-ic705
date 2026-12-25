/* txguard.h - the app side of B-ICAT's transmit guard (docs/TX_GUARD.md). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code, no outside source: it wraps the runtime's tx_begin / tx_audio_write / tx_end (bicat/runtime/tx.c) and adds
 * what an app can add without a runtime change:
 *   - the gate before keying: tg_begin asks B-ICAT's own gate first (probe BICAT_F_TX_MODES: cur = rt_tx_gate(), the
 *     same check tx_begin makes: bindings, tx=1, USB-D / FM-D, DATA MOD = WLAN, Icom's TX permit) and keys only when it
 *     says 0, so an app can tell "the gates are closed" without a single bit on the air;
 *   - a maximum transmit time per app (max_ms, below BICAT.CFG txmax): tg_write ends the transmission when it is over;
 *   - a bounded lead (lead_ms): the app never queues more than lead_ms of audio ahead of what the radio has sent.
 *     B-ICAT's TX ring holds 1 s at 8 kHz; with lead 400 ms, the audio (and so the RF of USB-D, where silence sends no
 *     carrier) stops at most 0.4 s after the app's task stops, and HALT / tx_end drain at most 0.4 s;
 *   - HALT: tg_write calls the app's poll() between blocks (a touch, the EXIT key), and should_stop.
 * With runtime release RB (B-ICAT API 35, docs/RUNTIME_RB.md) and the two optional ops below filled in:
 *   - heartbeat: tg_begin asks B-ICAT for its transmit heartbeat at lead_ms (100..2000), so when the app's task stops,
 *     B-ICAT's own task drops the carrier within lead_ms + 50 ms (gate 15) instead of 3 s after the ring runs dry;
 *   - abort: the per-app maximum, HALT and should_stop end with tx_abort (unkey at once, nothing more sent) instead of
 *     tx_end's drain; the normal end still drains.
 * On older runtimes both ops return ICAP_E_NOSYS (bicat_tx_heartbeat / bicat_tx_abort) and the guard works as before.
 *
 *   tg_begin(g, ops, rate, max_ms, lead_ms)   key-up ms (>= 0, as tx_begin), or TG_E_GATE (g->gate = B-ICAT's reason,
 *                                             nothing keyed) / TG_E_BEGIN (tx_begin refused) / TG_E_ARG
 *   tg_write(g, buf, n)                       0 = every sample queued; < 0 = the transmission was ended (TG_E_MAX,
 *                                             TG_E_HALT, TG_E_STOP, TG_E_RT) and tg_end has been done
 *   tg_silence(g, ms)                         ms of zeros (key-up time, tails)
 *   tg_end(g)                                 the normal end (B-ICAT drains the ring: at most lead_ms)
 *   tg_why(gate)                              text of B-ICAT's tx_gate codes (bicat/runtime/bicat_ctl.h)        */
#ifndef APP_TXGUARD_H
#define APP_TXGUARD_H
#include <stdint.h>

#if defined(__arm__)
#define TG_FN static __attribute__((target("thumb"), noinline, unused))
#else
#define TG_FN static __attribute__((unused))
#endif

struct tg_ops {
    int (*gate)(void);                       /* 0 ready, > 0 B-ICAT's refusal code, < 0 unknown (no probe: try begin)  */
    int (*set_rate)(uint32_t hz);
    int (*begin)(void);                      /* >= 0 key-up ms, < 0 refused                                           */
    int (*write)(const int16_t *b, int n);   /* samples taken, 0 = ring full, < 0 = B-ICAT ended the transmission      */
    void (*end)(void);
    uint32_t (*ticks)(void);
    void (*sleep)(uint32_t ms);
    int (*stop)(void);                       /* should_stop                                                           */
    int (*poll)(void *u);                    /* optional: 1 = the operator asked to stop (HALT)                        */
    void *u;
    int (*heartbeat)(uint32_t ms);           /* optional (API 35): bicat_tx_heartbeat; < 0 = not offered               */
    int (*abort)(void);                      /* optional (API 35): bicat_tx_abort; < 0 = not offered (then end)        */
};
enum { TG_E_GATE = -1, TG_E_BEGIN = -2, TG_E_MAX = -3, TG_E_HALT = -4, TG_E_STOP = -5, TG_E_RT = -6, TG_E_ARG = -7 };
struct tg {
    const struct tg_ops *o;
    uint32_t t0, max_ms, lead, spms, written;  /* lead in samples; spms samples per ms                                  */
    uint32_t peak_lead;                      /* the most queued ahead (samples): the host test checks it              */
    int on, why, gate;
    uint32_t hb;                             /* the heartbeat B-ICAT holds us to (ms), 0 = none                        */
};

TG_FN const char *tg_why(int gate)
{
    static const char *const W[20] = { "ready", "TX functions not verified", "tx=0 (Apps may transmit: Off)",
        "mode not USB-D / FM-D", "DATA MOD is not WLAN", "the radio refuses (band, TX inhibit)", "keying refused",
        "TX time limit (txmax)", "the app stopped sending", "not keyed", "PTT released", "TX tail too long",
        "unkeyed by another client", "another source transmits", "handed to another requester",
        "heartbeat missed", "SWR", "HALT", "RF POWER above txpwr", "no operator (txidle)" };   /* 15-19: API 35 */
    return gate >= 0 && gate < 20 ? W[gate] : "gate unknown";
}
TG_FN void tg__off(struct tg *g, int why)
{
    if (g->on) {                                     /* HALT, the maximum, should_stop: at once where B-ICAT can (API 35) */
        g->on = 0;
        int hard = why == TG_E_MAX || why == TG_E_HALT || why == TG_E_STOP;
        if (!(hard && g->o->abort && g->o->abort() >= 0)) g->o->end();
    }
    g->why = why;
}
TG_FN int tg_begin(struct tg *g, const struct tg_ops *o, uint32_t rate, uint32_t max_ms, uint32_t lead_ms)
{
    g->o = o; g->on = 0; g->why = 0; g->gate = 0; g->written = 0; g->peak_lead = 0; g->hb = 0;
    if (rate != 8000 && rate != 24000 && rate != 48000) return TG_E_ARG;
    g->spms = rate == 8000 ? 8u : rate == 24000 ? 24u : 48u;
    g->max_ms = max_ms; g->lead = lead_ms * g->spms;
    int gt = o->gate ? o->gate() : -1;
    if (gt > 0) { g->gate = gt; g->why = TG_E_GATE; return TG_E_GATE; }   /* closed: nothing keyed                  */
    if (o->set_rate) o->set_rate(rate);
    int r = o->begin();
    if (r < 0) { g->gate = -r; g->why = TG_E_BEGIN; return TG_E_BEGIN; }
    g->t0 = o->ticks(); g->on = 1;
    if (lead_ms && o->heartbeat) {                   /* API 35: B-ICAT unkeys when we stop writing for lead_ms        */
        uint32_t hb = lead_ms < 100u ? 100u : lead_ms > 2000u ? 2000u : lead_ms;
        if (o->heartbeat(hb) >= 0) g->hb = hb;
    }
    return r;
}
TG_FN int tg_write(struct tg *g, const int16_t *b, int n)
{
    const struct tg_ops *o = g->o;
    while (g->on && n > 0) {
        uint32_t el = o->ticks() - g->t0;
        if (g->max_ms && el > g->max_ms) { tg__off(g, TG_E_MAX); break; }
        if (o->stop()) { tg__off(g, TG_E_STOP); break; }
        if (o->poll && o->poll(o->u)) { tg__off(g, TG_E_HALT); break; }
        int m = n;
        if (g->lead) {                                   /* queued ahead = written - sent (the ring runs at the rate) */
            uint32_t sent = el * g->spms, ahead = g->written > sent ? g->written - sent : 0;
            if (ahead >= g->lead) { o->sleep(2); continue; }
            if ((uint32_t)m > g->lead - ahead) m = (int)(g->lead - ahead);
        }
        int k = o->write(b, m);
        if (k < 0) { tg__off(g, TG_E_RT); break; }
        if (!k) { o->sleep(2); continue; }
        b += k; n -= k; g->written += (uint32_t)k;
        { uint32_t sent = (o->ticks() - g->t0) * g->spms, ahead = g->written > sent ? g->written - sent : 0;
          if (ahead > g->peak_lead) g->peak_lead = ahead; }
    }
    return g->on ? 0 : g->why;
}
TG_FN int tg_silence(struct tg *g, uint32_t ms)
{
    static const int16_t z[64] = { 0 };
    uint32_t left = ms * g->spms;
    while (left && g->on) { int k = left > 64 ? 64 : (int)left; int r = tg_write(g, z, k); if (r < 0) return r; left -= (uint32_t)k; }
    return g->on ? 0 : g->why;
}
TG_FN void tg_end(struct tg *g) { tg__off(g, g->why); }
#endif
