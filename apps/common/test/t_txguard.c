/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of apps/common/txguard.h against a model of B-ICAT's transmit path (bicat/runtime/tx.c):
 *   the TX ring (8192 samples), Icom's audio-out pulling it at the rate (1 ms steps), the B-ICAT task's watchdog every
 *   50 ms (txmax, "ring dry for 3 s" = gate 8), tx_end draining the ring (at most 2 s), and - for docs/TX_GUARD.md
 *   section 4 - the proposed runtime heartbeat (unkey when the app has not written for hb_ms).
 * Cases: gate closed (nothing keyed), tx_begin refused, a normal transmission (no underrun, lead bounded), the per-app
 * maximum, HALT, should_stop, B-ICAT ending it (txmax), and "the app's task stops mid-transmission" with and without
 * the guard's lead and with the proposed heartbeat: when does the audio stop, when does the carrier drop.
 *   cc -O1 -Wall -o t_txguard t_txguard.c && ./t_txguard        (exit 1 on a failure; prints the stop-time table) */
#include <stdio.h>
#include <string.h>
#include "../txguard.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the runtime model */
#define RING 8192u
static uint32_t T;                          /* ms                                                               */
static struct { int keyed, gate, refuse, txmax_s, hb_ms; uint32_t spms, ring, empty_since, t_key, t_unkey, t_audio_end,
                last_write, under, begins, wd; int why, draining; } R;
static void rt_reset(int gate, uint32_t rate)
{
    memset(&R, 0, sizeof R); T = 1000; R.gate = gate; R.txmax_s = 120; R.spms = rate / 1000u;
}
static void rt_unkey(int why) { if (R.keyed) { R.keyed = 0; R.t_unkey = T; R.why = why; } }
static void rt_ms(void)                     /* one millisecond of the radio                                     */
{
    T++;
    if (R.keyed) {
        if (R.ring >= R.spms) { R.ring -= R.spms; R.empty_since = 0; }
        else { if (R.ring || !R.empty_since) { if (!R.t_audio_end || R.ring) R.t_audio_end = T; } R.ring = 0; R.under++;
               if (!R.empty_since) R.empty_since = T; }
    }
    if (T % 50 == 0 && R.keyed) {           /* rt_tx_watchdog, B-ICAT's task                                     */
        R.wd++;
        if (T - R.t_key > (uint32_t)R.txmax_s * 1000u) rt_unkey(7);
        else if (R.empty_since && T - R.empty_since > 3000u) rt_unkey(8);
        else if (R.hb_ms && !R.draining && T - R.last_write > (uint32_t)R.hb_ms) rt_unkey(15);   /* proposed (TX_GUARD.md 4)      */
    }
}
static void run_ms(uint32_t ms) { while (ms--) rt_ms(); }
static int o_gate(void) { return R.gate; }
static int o_rate(uint32_t hz) { (void)hz; return 0; }
static int o_begin(void) { R.begins++; if (R.refuse) return -6; R.keyed = 1; R.t_key = T; R.last_write = T; R.ring = 0; R.t_audio_end = 0; return 50; }
static int o_write(const int16_t *b, int n)
{
    (void)b; if (!R.keyed) return -6;
    if (T - R.t_key > (uint32_t)R.txmax_s * 1000u) { rt_unkey(7); return -6; }
    uint32_t room = RING - R.ring, k = (uint32_t)n < room ? (uint32_t)n : room;
    R.ring += k; if (k) R.last_write = T;
    return (int)k;
}
static void o_end(void) { R.draining = 1; /* tx_end: the app's last word, the beat stops counting */ for (int i = 0; i < 400 && R.keyed && R.ring; i++) run_ms(5); run_ms(20); rt_unkey(0); R.draining = 0; }
static uint32_t o_ticks(void) { return T; }
static void o_sleep(uint32_t ms) { run_ms(ms ? ms : 1); }
static int stop_at, halt_at, die_at;        /* ms after key-up (0 = never)                                       */
static int o_stop(void) { return stop_at && R.keyed && T - R.t_key >= (uint32_t)stop_at; }
static int o_poll(void *u) { (void)u; return halt_at && R.keyed && T - R.t_key >= (uint32_t)halt_at; }
static const struct tg_ops OPS = { o_gate, o_rate, o_begin, o_write, o_end, o_ticks, o_sleep, o_stop, o_poll, 0 };
/* runtime release RB (API 35): the heartbeat and tx_abort as tx.c does them (rt_tx_heartbeat, rt_tx_abort) */
static int o_hb(uint32_t ms) { if (ms && (ms < 100 || ms > 2000)) return -1; R.hb_ms = (int)ms; R.last_write = T; return 0; }
static int o_abort(void) { if (R.keyed) { R.ring = 0; rt_unkey(17); } return 0; }
static const struct tg_ops OPS35 = { o_gate, o_rate, o_begin, o_write, o_end, o_ticks, o_sleep, o_stop, o_poll, 0, o_hb, o_abort };
static const struct tg_ops *ops = &OPS;

/* the app: key, then audio in 256-sample blocks (as MAIL), for len_ms; returns tg_write's last result */
static int16_t blk[256];
static int app(struct tg *g, uint32_t rate, uint32_t max_ms, uint32_t lead_ms, uint32_t len_ms)
{
    int r = tg_begin(g, ops, rate, max_ms, lead_ms); if (r < 0) return r;
    r = tg_silence(g, (uint32_t)r); if (r < 0) return r;
    uint32_t total = len_ms * (rate / 1000u), done = 0;
    while (done < total) {
        if (die_at && T - R.t_key >= (uint32_t)die_at) return 1;        /* the task stops: nothing more, ever       */
        int n = total - done > 256 ? 256 : (int)(total - done);
        r = tg_write(g, blk, n); if (r < 0) return r;
        done += (uint32_t)n;
        run_ms(1);                                                     /* the app's own work between blocks        */
    }
    tg_end(g); return 0;
}

static void test_gate(void)
{
    struct tg g;
    rt_reset(2, 8000); int r = app(&g, 8000, 20000, 400, 1000);
    CHECK(r == TG_E_GATE && g.gate == 2 && R.begins == 0 && !R.t_key, "tx=0: refused before tx_begin, never keyed (r %d)", r);
    CHECK(!strcmp(tg_why(g.gate), "tx=0 (Apps may transmit: Off)"), "reason text");
    rt_reset(4, 8000); r = app(&g, 8000, 20000, 400, 1000);
    CHECK(r == TG_E_GATE && g.gate == 4 && R.begins == 0, "DATA MOD not WLAN: refused, never keyed");
    rt_reset(0, 8000); R.refuse = 1; r = app(&g, 8000, 20000, 400, 1000);
    CHECK(r == TG_E_BEGIN && g.gate == 6 && !R.t_key, "tx_begin refused after a clean gate: nothing keyed");
    rt_reset(-1, 8000); r = app(&g, 8000, 20000, 400, 300);
    CHECK(r == 0 && R.begins == 1, "no probe (old runtime): tx_begin decides");
    CHECK(tg_begin(&g, &OPS, 11025, 0, 0) == TG_E_ARG, "rate 11025 refused");
}
static void test_normal(void)
{
    static const uint32_t rates[3] = { 8000, 24000, 48000 };
    for (int i = 0; i < 3; i++) {
        struct tg g; rt_reset(0, rates[i]); uint32_t t0 = T;
        int r = app(&g, rates[i], 20000, 400, 3000);
        uint32_t len = R.t_unkey - t0;
        CHECK(r == 0 && R.why == 0, "%u Hz: normal end (r %d why %d)", rates[i], r, R.why);
        CHECK(g.peak_lead <= 400u * (rates[i] / 1000u) + 256u, "%u Hz: lead bounded (%u samples)", rates[i], g.peak_lead);
        CHECK(R.under <= 30, "%u Hz: no underrun once audio flows (%u ms dry, the key-up silence included)", rates[i], R.under);
        CHECK(len >= 3050 && len < 3600, "%u Hz: keyed %u ms for 3 s of audio + 50 ms key-up", rates[i], len);
    }
    struct tg g; rt_reset(0, 8000); int r = app(&g, 8000, 20000, 0, 3000);   /* lead 0: no pacing (today's apps) */
    CHECK(r == 0 && g.peak_lead >= RING - 256, "lead 0: the ring fills (%u samples ahead)", g.peak_lead);
}
static void test_max_halt_stop(void)
{
    struct tg g; rt_reset(0, 8000); uint32_t t0 = T;
    int r = app(&g, 8000, 2000, 400, 60000);
    CHECK(r == TG_E_MAX && !R.keyed && R.t_unkey - t0 <= 2000 + 400 + 60, "per-app maximum 2 s: unkeyed after %u ms", R.t_unkey - t0);
    rt_reset(0, 8000); halt_at = 1500; t0 = T; r = app(&g, 8000, 20000, 400, 60000); halt_at = 0;
    CHECK(r == TG_E_HALT && R.t_unkey - t0 <= 1500 + 400 + 60, "HALT at 1.5 s: unkeyed after %u ms", R.t_unkey - t0);
    rt_reset(0, 8000); halt_at = 1500; t0 = T; r = app(&g, 8000, 20000, 0, 60000); halt_at = 0;
    CHECK(r == TG_E_HALT && R.t_unkey - t0 > 2200, "HALT without the lead: tx_end drains the full ring (%u ms)", R.t_unkey - t0);
    rt_reset(0, 8000); stop_at = 700; t0 = T; r = app(&g, 8000, 20000, 400, 60000); stop_at = 0;
    CHECK(r == TG_E_STOP && R.t_unkey - t0 <= 700 + 400 + 60, "should_stop: unkeyed after %u ms", R.t_unkey - t0);
    rt_reset(0, 8000); R.txmax_s = 5; t0 = T; r = app(&g, 8000, 0, 400, 60000);
    CHECK(r == TG_E_RT && R.why == 7 && R.t_unkey - t0 <= 5100, "B-ICAT's txmax ends it: the guard reports TG_E_RT (%u ms)", R.t_unkey - t0);
    r = tg_write(&g, blk, 10); CHECK(r == TG_E_RT, "writes after the end are refused, nothing re-keys");
}
/* the app's task stops dead 2 s into a transmission: audio end and carrier drop, measured from the stop */
static void stall(uint32_t lead, int hb, uint32_t rate, uint32_t *audio, uint32_t *carrier, int *why)
{
    struct tg g; rt_reset(0, rate); R.hb_ms = hb; die_at = 2000;
    app(&g, rate, 60000, lead, 60000); die_at = 0;
    uint32_t t_dead = T; run_ms(8000);
    *audio = (R.t_audio_end > t_dead ? R.t_audio_end : t_dead) - t_dead; *carrier = R.t_unkey - t_dead; *why = R.why;
}
static void test_stall(void)
{
    uint32_t a, c; int w;
    printf("the app's task stops 2 s into a transmission (audio end / carrier drop after the stop, ms):\n");
    stall(0, 0, 8000, &a, &c, &w);
    printf("  today, no lead (ring full, 8 kHz)      audio %5u  carrier %5u  (gate %d)\n", a, c, w);
    CHECK(w == 8 && a > 900 && c > 3900 && c < 4200, "today: ring 1 s + 3 s stall (%u / %u)", a, c);
    stall(0, 0, 48000, &a, &c, &w);
    printf("  today, no lead (ring full, 48 kHz)     audio %5u  carrier %5u  (gate %d)\n", a, c, w);
    CHECK(w == 8 && a < 250 && c < 3300, "48 kHz: the ring is 0.17 s (%u / %u)", a, c);
    stall(400, 0, 8000, &a, &c, &w);
    printf("  txguard lead 400 ms (app side, now)    audio %5u  carrier %5u  (gate %d)\n", a, c, w);
    CHECK(w == 8 && a <= 420 && c > 3300 && c < 3600, "lead 400: audio stops within 0.42 s; the FM carrier still waits for the 3 s stall (%u / %u)", a, c);
    stall(400, 400, 8000, &a, &c, &w);
    printf("  lead 400 + runtime heartbeat 400 ms    audio %5u  carrier %5u  (gate %d)  <- TX_GUARD.md 4\n", a, c, w);
    CHECK(w == 15 && c <= 500, "proposed heartbeat: the carrier drops within 0.5 s (%u)", c);
    stall(0, 400, 8000, &a, &c, &w);
    printf("  no lead + runtime heartbeat 400 ms     audio %5u  carrier %5u  (gate %d)\n", a, c, w);
    CHECK(w == 15 && c <= 500, "heartbeat alone also drops the carrier within 0.5 s (%u); the queued audio is cut", c);
    /* the heartbeat must not cut a healthy transmission: the guard writes at least every lead / 2 */
    struct tg g; rt_reset(0, 8000); R.hb_ms = 400; int r = app(&g, 8000, 20000, 400, 5000);
    CHECK(r == 0 && R.why == 0, "heartbeat 400 ms + lead 400 ms: a 5 s transmission ends normally (why %d)", R.why);
}
/* API 35: the same app with the two new ops filled in (MAIL, BillySpot, TXGUARD on runtime RB) */
static void test_rb(void)
{
    uint32_t a, c; int w; struct tg g; uint32_t t0; int r;
    ops = &OPS35;
    printf("runtime RB (API 35 ops: heartbeat = lead, tx_abort):\n");
    stall(400, 0, 8000, &a, &c, &w);
    printf("  lead 400, the guard asks the heartbeat  audio %5u  carrier %5u  (gate %d)\n", a, c, w);
    CHECK(w == 15 && c <= 450, "API 35: tg_begin sets the heartbeat itself: carrier within lead + 50 ms (%u, gate %d)", c, w);
    rt_reset(0, 8000); r = app(&g, 8000, 20000, 400, 5000);
    CHECK(r == 0 && R.why == 0 && g.hb == 400, "API 35: a 5 s transmission ends normally under the guard's own heartbeat (why %d, hb %u)", R.why, g.hb);
    rt_reset(0, 8000); halt_at = 1500; t0 = T; r = app(&g, 8000, 20000, 400, 60000); halt_at = 0;
    CHECK(r == TG_E_HALT && R.why == 17 && R.t_unkey - t0 <= 1500 + 60, "API 35 HALT: tx_abort, unkeyed at %u ms (no drain)", R.t_unkey - t0);
    rt_reset(0, 8000); t0 = T; r = app(&g, 8000, 2000, 400, 60000);
    CHECK(r == TG_E_MAX && R.why == 17 && R.t_unkey - t0 <= 2000 + 60, "API 35 maximum: unkeyed at %u ms (no drain)", R.t_unkey - t0);
    rt_reset(0, 8000); r = app(&g, 8000, 20000, 400, 2000);
    CHECK(r == 0 && R.why == 0, "API 35: the normal end still drains (why %d)", R.why);
    rt_reset(0, 8000); r = app(&g, 8000, 20000, 0, 1000);
    CHECK(r == 0 && g.hb == 0, "API 35: lead 0 asks no heartbeat");
    CHECK(!strcmp(tg_why(15), "heartbeat missed") && !strcmp(tg_why(17), "HALT") && !strcmp(tg_why(19), "no operator (txidle)"), "reason texts 15 / 17 / 19");
    ops = &OPS;
}
int main(void)
{
    test_gate(); test_normal(); test_max_halt_stop(); test_stall(); test_rb();
    printf("t_txguard: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
