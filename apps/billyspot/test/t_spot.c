/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * BillySpot engine tests (apps/common/spot_core.h) on a simulated clock, radio, transmitter and network:
 *   - the RF side choice, all four combinations (705 only, bridge, handheld TX only, handheld RX only): what keys, what
 *     is forwarded; in "705 only" not even B-ICAT's gate is asked
 *   - every gate alone refuses (tx=1 via B-ICAT's gate, rftx_on, call, ID, frequency, band guard, power cap at each
 *     choice, attended presence and unattended time-out at each choice, budgets, PTT, floor, encryption, NXDN)
 *   - the time-out at each choice, the CW ID at each interval and off, the jitter buffer, an underrun
 *   - relay per mode through the air: the transmitted audio decoded by FRANKEN's own receiver gives back the bits the
 *     network sent (DMR, P25, YSF, M17); RF -> network: a handheld call (dv_tx test call) through dv_rx to the network
 *     packets, every field checked
 *   cc -O1 -fsanitize=address,undefined -I../../common t_spot.c -o t_spot -lm && ./t_spot */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/spot_core.h"

static int n_ok, n_bad;
#define CHECK(c, ...) do { if (c) n_ok++; else { n_bad++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the simulated world */
static uint32_t T;                                /* ms                                                         */
static int g_gate, g_gate_calls, g_begin, g_end, g_keyed, g_hb = 0;
static uint32_t g_t0, g_written;                  /* the ring drains 24 samples a ms; 1 s holds                  */
static int16_t *AUD; static uint32_t naud, aud_cap = 24000u * 400u;
static uint32_t g_underrun;
static struct spot_radio RADIO;
static int net_sent; static uint8_t sent[4096][SPOT_PKT_MAX]; static int sent_len[4096];
static uint8_t inq[512][SPOT_PKT_MAX]; static int inq_len[512], inq_h, inq_n;
static int air_n; static struct { uint8_t mode, type; uint16_t nbits; uint32_t t; } AIR[4096];
static int voice_n[3]; static int fec_ok = 0;
static uint32_t ring_q(void) { uint32_t c = (T - g_t0) * 24u; return g_written > c ? g_written - c : 0; }
static int o_gate(void) { g_gate_calls++; return g_gate; }
static int o_rate(uint32_t hz) { return (int)hz; }
static int o_begin(void) { g_begin++; g_keyed = 1; g_t0 = T; g_written = 0; return 10; }
static int o_write(const int16_t *b, int n)
{
    if (!g_keyed) return -1;
    uint32_t q = ring_q(); if (!q && g_written && naud) g_underrun++;
    if (q >= 24000u) return 0;
    if ((uint32_t)n > 24000u - q) n = (int)(24000u - q);
    if (g_written < (T - g_t0) * 24u) g_written = (T - g_t0) * 24u;       /* the ring ran dry meanwhile             */
    for (int i = 0; i < n && naud < aud_cap; i++) AUD[naud++] = b[i];
    g_written += (uint32_t)n; return n;
}
static void o_end(void) { g_end++; g_keyed = 0; }
static uint32_t o_ticks(void) { return T; }
static void o_sleep(uint32_t ms) { T += ms; }
static int o_stop(void) { return 0; }
static const struct tg_ops OPS = { o_gate, o_rate, o_begin, o_write, o_end, o_ticks, o_sleep, o_stop, 0, 0 };
static int p_reopen(void) { return 0; }
static int p_send(const uint8_t *b, int n) { if (net_sent < 4096) { memcpy(sent[net_sent], b, (size_t)n); sent_len[net_sent] = n; net_sent++; } return n; }
static int p_recv(uint8_t *b, int max) { if (!inq_n) return 0; int n = inq_len[inq_h]; memcpy(b, inq[inq_h], (size_t)(n < max ? n : max)); inq_h = (inq_h + 1) % 512; inq_n--; return n; }
static int p_radio(struct spot_radio *r) { *r = RADIO; return 0; }
static int p_hb(void) { return g_hb; }
static int quiet = 1, air_dbg;
static int S_floor(void); static int S_qn(void);
static void p_log(const char *l) { if (!quiet) printf("  log: %s\n", l); }
static uint32_t p_ms(void) { return T; }
static void p_voice(void *c, int dir, int mode, int codec, const uint8_t *b, int n) { (void)c; (void)mode; (void)codec; (void)b; (void)n; voice_n[dir == HD_NET ? 0 : 1]++; }
static int p_fec72(void *c, const uint8_t *a, uint8_t *b) { (void)c; for (int i = 0; i < 49; i++) b[i] = a[i]; fec_ok++; return 0; }
static void p_air(void *c, const struct dv_txframe *f) { (void)c; if (air_dbg) printf("  air T=%u type=%d seq=%d floor=%d qn=%d\n", T, f->type, f->seq, S_floor(), S_qn()); if (air_n < 4096) { AIR[air_n].mode = f->mode; AIR[air_n].type = f->type; AIR[air_n].nbits = f->nbits; AIR[air_n].t = T; air_n++; } }
static struct spot_plat PL = { p_reopen, p_send, p_recv, &OPS, p_radio, p_hb, p_log, p_ms, p_voice, 0, p_air, 0 };

static void inject(const uint8_t *b, int n) { if (inq_n < 512) { int i = (inq_h + inq_n) % 512; memcpy(inq[i], b, (size_t)n); inq_len[i] = n; inq_n++; } }
static void reset_world(void)
{
    T = 100000; g_gate = 0; g_gate_calls = g_begin = g_end = g_keyed = 0; g_hb = 0; naud = 0; g_underrun = 0;
    net_sent = 0; inq_h = inq_n = 0; air_n = 0; voice_n[0] = voice_n[1] = 0; fec_ok = 0;
    RADIO.freq_hz = 446550000u; RADIO.fmd = 1; RADIO.ptt = 0; RADIO.other_tx = 0; RADIO.power_pct = 10;
}
static void base_set(struct spot_set *c, int mode)
{
    memset(c, 0, sizeof *c);
    c->mode = mode; c->rfmode = SP_RF_BRIDGE; c->rftx_on = 1; c->rfshow = 1; c->rf_hz = 446550000u;
    strcpy(c->call, "N0TEST"); c->dmrid = 3123456; c->nxdnid = 12345; c->p25id = 1234567;
    c->cc = 1; c->slot = 2; c->nac = 0x293; c->ran = 1; c->dgid = 0; c->can = 0; c->tg = 3100; c->selfonly = 1;
    c->pwrcap = 10; c->satguard = 1; c->cwid_min = 0;   /* (the product's default is 10: t_cwid tests it)   */ c->cwid_wpm = 20; c->attended = 1; c->presmin = 15; c->idlemin = 60;
    c->tot_s = 180; c->txmax_s = 600; c->callsph = 60; c->netrun = 10;
    c->netjit_ms = 360; c->txhang_ms = 1000; c->rfhang_ms = 10000; c->nethang_ms = 3000; c->hear = 1;
}
static struct spot S; static struct spot_set C;
static int S_floor(void) { return S.floor; }
static int S_qn(void) { return S.qn; }
static struct hbp_cfg HC;
static void step(uint32_t ms) { for (uint32_t i = 0; i < ms; i += 5) { spot_poll(&S); T += 5; } }

/* the server side: answer the client's login / poll until it is linked */
static void serve(void)
{
    for (int i = 0; i < net_sent; i++) {
        uint8_t *b = sent[i]; int n = sent_len[i]; uint8_t r[64];
        if (n == 8 && !memcmp(b, "RPTL", 4)) { memcpy(r, "RPTACK", 6); memset(r + 6, 9, 4); inject(r, 10); }
        else if (n == 40 && !memcmp(b, "RPTK", 4)) { memcpy(r, "RPTACK", 6); memcpy(r + 6, b + 4, 4); inject(r, 10); }
        else if (n == 302) { memcpy(r, "RPTACK", 6); memcpy(r + 6, b + 4, 4); inject(r, 10); }
        else if (n == 14 && !memcmp(b, "YSFP", 4)) { memcpy(r, "YSFP", 4); memcpy(r + 4, "FAKE      ", 10); inject(r, 14); }
        else if (n == 11 && b[0] == 0xF0) { r[0] = 0xF0; memcpy(r + 1, "P25 10200 ", 10); inject(r, 11); }
        else if (n == 17 && !memcmp(b, "NXDNP", 5)) { memcpy(r, b, 17); inject(r, 17); }
        else if (n == 11 && !memcmp(b, "CONN", 4)) { memcpy(r, "ACKN", 4); inject(r, 4); }
    }
    net_sent = 0;
}
static void start(int mode)
{
    memset(&HC, 0, sizeof HC);
    HC.id = 312345601u; HC.call = "N0TEST"; HC.rx_hz = HC.tx_hz = 446550000u; HC.cc = 1; HC.lat = HC.lon = HC.loc = HC.desc = HC.url = HC.sw = HC.pkg = "";
    HC.options = ""; HC.password = "pw";
    int r = spot_init(&S, &PL, &C, &HC, 'A', 0); (void)mode;
    CHECK(r == 0, "spot_init %d", mode);
    spot_start(&S);
    for (int k = 0; k < 6 && spot_state(&S) != SL_LINKED; k++) { serve(); spot_poll(&S); T += 5; }
    CHECK(spot_state(&S) == SL_LINKED, "linked (mode %d)", mode);
    net_sent = 0;
}

/* ---------------------------------------------------------------- network calls made from real air frames */
struct netcall { int n; struct spot_unit u[200]; };
static struct netcall NC;
static struct dv_txframe TXF[300]; static int ntxf;
static void collect(void *ctx, const struct dv_txframe *f) { (void)ctx; if (ntxf < 300) TXF[ntxf++] = *f; }
/* a network call of nvoice voice units in this mode, made as the far network would send it */
static void make_netcall(int mode, int nvoice, uint32_t src, uint32_t dst, const char *scall, int enc)
{
    struct dv_txparam p = { 1, 0x293, 1, 0, src, dst, scall, "ALL", 0, 0 };
    ntxf = 0; dv_tx_test_call(mode, &p, nvoice, &TXF[0], collect, 0);
    NC.n = 0; uint32_t sid = 0x5000 + (uint32_t)mode;
    for (int i = 0; i < ntxf; i++) {
        struct spot_unit *u = &NC.u[NC.n]; memset(u, 0, sizeof *u);
        u->mode = (uint8_t)mode; u->src = src; u->dst = dst; u->sid = sid; strcpy(u->scall, scall ? scall : ""); strcpy(u->dcall, "ALL");
        const struct dv_txframe *f = &TXF[i];
        if (mode == DV_MODE_DMR) {
            dv_bits_to_bytes(u->d, f->bits, 264); u->n = 33; u->slot = 2;
            if (f->type == DV_TXF_VOICE) { u->type = SU_VOICE; u->seq = f->seq; } else { u->flags |= SUF_DATA; u->dt = f->type == DV_TXF_TERM ? 2 : 1; u->type = f->type == DV_TXF_TERM ? SU_TERM : SU_HDR; }
        } else if (mode == DV_MODE_YSF) {
            dv_bits_to_bytes(u->d, f->bits, 960); u->n = 120; u->type = f->type == DV_TXF_TERM ? SU_TERM : f->type == DV_TXF_HEADER ? SU_HDR : SU_VOICE;
        } else if (mode == DV_MODE_P25) {
            if (f->type != DV_TXF_VOICE && f->type != DV_TXF_TERM) continue;
            if (f->type == DV_TXF_TERM) { u->type = SU_TERM; }
            else {
                uint8_t d[1680]; p25_strip_status(f->bits, P25_LDU_BITS * 70 / 72, d);
                for (int k = 0; k < 9; k++) { uint16_t w[8]; int e[7]; uint8_t b88[88]; vimbe_decode_air(d + p25_vc_pos[k], w, e); vimbe_u_to_bits(w, b88); dv_bits_to_bytes(u->d + 11 * k, b88, 88); }
                u->n = 99; u->type = SU_VOICE; u->seq = f->seq; if (!u->seq) u->flags |= SUF_LC;
                if (enc) u->flags |= SUF_ENC;
            }
        } else if (mode == DV_MODE_M17) {
            if (f->type != DV_TXF_VOICE && f->type != DV_TXF_TERM) continue;
            if (f->type == DV_TXF_TERM && f->nbits == M17_FRAME_BITS && (f->bits[0] | f->bits[1]) && NC.n && NC.u[NC.n - 1].type == SU_TERM) continue;   /* EOT */
            uint8_t a6[6]; m17_call_encode("ALL", a6); memcpy(u->d, a6, 6); m17_call_encode(scall, a6); memcpy(u->d + 6, a6, 6);
            u->d[13] = enc ? 0x0D : 0x05; u->dt = 2; if (enc) u->flags |= SUF_ENC;
            for (int k = 0; k < 16; k++) u->d[28 + k] = dv_m17_c2_silence[k & 7] ^ (uint8_t)(NC.n * 3 + k);
            u->n = 44; u->type = f->type == DV_TXF_TERM ? SU_TERM : SU_VOICE;
        } else if (mode == DV_MODE_NXDN) {
            if (f->type != DV_TXF_VOICE) continue;
            u->n = 33; u->type = SU_VOICE;
        }
        NC.n++;
    }
}
/* send the network call's units as datagrams of the active gateway, paced at the mode's frame time (or burst) */
static int net_pkt(const struct spot_unit *u, int idx, uint8_t *o)
{
    static struct hbp ph; static struct ysfg py; static struct p25g pp; static struct nxdng px; static struct m17g pm;
    static int init;
    if (!init) {
        static struct hbp_cfg c = { 1u, "PEER", 0, 0, 0, 0, "", "", "", "", "", "", "", 0, "", "" };
        hbp_init(&ph, &c); ph.L.st = SL_LINKED; ysfg_init(&py, "PEER"); py.L.st = SL_LINKED; p25g_init(&pp, "PEER"); pp.L.st = SL_LINKED;
        nxdng_init(&px, "PEER", 3100); px.L.st = SL_LINKED; m17g_init(&pm, "PEER", 'A', 0); pm.M.st = ML_LINKED; init = 1;
    }
    switch (u->mode) {
    case DV_MODE_DMR: return hbp_send(&ph, u, idx, o);
    case DV_MODE_YSF: { int n = ysfg_send(&py, u, idx, o); if (n) { memcpy(o + 14, u->scall[0] ? "K1ABC     " : "          ", 10); } return n; }
    case DV_MODE_P25: { int n = p25g_send(&pp, u, idx, o); if (n && (u->flags & SUF_ENC) && o[0] == 0x70) o[1] = 0xAA; return n; }
    case DV_MODE_NXDN: return nxdng_send(&px, u, idx, o);
    default: return m17g_send(&pm, u, idx, o);
    }
}
static void play_netcall(int drop_from, int drop_n, int stop_at)
{
    uint32_t fm = sp__frame_ms(C.mode);
    for (int i = 0; i < NC.n && (stop_at < 0 || i < stop_at); i++) {
        if (!(i >= drop_from && i < drop_from + drop_n)) {
            uint8_t o[SPOT_PKT_MAX];
            for (int k = 0;; k++) { int n = net_pkt(&NC.u[i], k, o); if (n <= 0) break; inject(o, n); }
        }
        step(fm);
    }
}

/* ---------------------------------------------------------------- the TX audio back through FRANKEN's receiver */
static struct dv_rx RX; static int lb_frames, lb_voice; static uint8_t lb_bits[400][1296]; static int lb_nb[400];
static int lb_types[400];
static void lb_frame(void *ctx, const struct dv_frame *f) { (void)ctx; if (!f->bad && lb_frames < 400) lb_types[lb_frames++] = f->ftype; }
static void lb_vframe(void *ctx, int mode, const uint8_t *b, int n) { (void)ctx; if (lb_voice < 400) { memcpy(lb_bits[lb_voice], b, (size_t)((mode & 15) == DV_MODE_M17 ? 8 : n)); lb_nb[lb_voice++] = n; } }
static struct dv_voice_sink LBV = { 0, lb_vframe };
static void loopback(int mode)
{
    static struct dv_rx R; dv_rx_init(&R, 24000); R.enabled = 1 << (mode - 1); R.sink.frame = lb_frame; R.voice = &LBV;
    lb_frames = lb_voice = 0;
    int16_t z[2400]; memset(z, 0, sizeof z);
    dv_rx_process(&R, z, 2400); dv_rx_process(&R, AUD, (int)naud); dv_rx_process(&R, z, 2400); dv_rx_flush(&R);
    (void)RX;
}

/* ---------------------------------------------------------------- tests */
static void t_combos(void)
{
    static const char *const name[4] = { "705 only", "bridge", "handheld TX only", "handheld RX only" };
    for (int combo = 0; combo < 4; combo++) {
        reset_world(); base_set(&C, DV_MODE_DMR);
        C.rfmode = combo == 0 ? SP_RF_705 : combo == 1 ? SP_RF_BRIDGE : SP_RF_CUSTOM;
        C.hhtx = combo == 2; C.hhrx = combo == 3; C.rfshow = 1; C.cwid_min = 10;
        start(DV_MODE_DMR);
        /* network call */
        make_netcall(DV_MODE_DMR, 30, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(6000);
        int want_tx = combo == 1 || combo == 2, want_rx = combo == 1 || combo == 3;
        CHECK((g_begin > 0) == want_tx, "%s: network -> RF keys: %d (begin %d)", name[combo], want_tx, g_begin);
        CHECK(want_tx || (air_n == 0 && naud == 0), "%s: no frame and no sample on the air", name[combo]);
        if (combo == 0) CHECK(g_gate_calls == 0, "705 only: B-ICAT's transmit gate is never even asked (%d)", g_gate_calls);
        CHECK(voice_n[0] > 0, "%s: the network call is heard on the 705 (%d)", name[combo], voice_n[0]);
        CHECK(S.n_heard >= 1 && S.heard[0].src == 3109999, "%s: the caller shown in the heard list", name[combo]);
        /* RF call from the handheld (FRANKEN's receiver frames) */
        net_sent = 0;
        struct dv_frame f; memset(&f, 0, sizeof f); uint8_t air[264]; memset(air, 0, sizeof air);
        f.mode = DV_MODE_DMR; f.air = air; f.nbits = 264; f.has = DV_F_LC | DV_F_DT; f.ftype = DV_FT_DMR_DATA; f.dt = DMR_DT_VOICE_LC; f.src = 3123456; f.dst = 3100;
        spot_rf_frame(&S, &f); T += 60;
        f.has = 0; f.ftype = DV_FT_DMR_VOICE;
        for (int i = 0; i < 12; i++) { f.seq = i % 6; spot_rf_frame(&S, &f); T += 60; spot_poll(&S); }
        f.ftype = DV_FT_DMR_DATA; f.dt = DMR_DT_TERM_LC; f.has = DV_F_DT; spot_rf_frame(&S, &f); step(100);
        int dmrd = 0; for (int i = 0; i < net_sent; i++) if (sent_len[i] == 53 && !memcmp(sent[i], "DMRD", 4)) dmrd++;
        CHECK((dmrd > 0) == want_rx, "%s: RF -> network forwarding: %d (DMRD %d)", name[combo], want_rx, dmrd);
        if (want_rx) CHECK(dmrd == 14, "%s: header + 12 voice + terminator = 14 DMRD (%d)", name[combo], dmrd);
        CHECK(S.heard[0].src == 3123456 && S.heard[0].dir == (want_rx ? HD_RFNET : HD_RF), "%s: the RF call shown locally (rfshow)", name[combo]);
        /* in 705 only, nothing keys even with every other gate open and many calls */
        if (combo == 0) {
            for (int k = 0; k < 5; k++) { make_netcall(DV_MODE_DMR, 10, 3100000 + (uint32_t)k, 3100, 0, 0); play_netcall(-1, 0, -1); step(5000); }
            CHECK(g_begin == 0 && g_gate_calls == 0 && S.n_keyups == 0 && S.n_cwid == 0, "705 only: five more calls, still nothing keyed, no CW ID");
        }
    }
}
/* a net call is offered to the transmitter with one setting changed; returns 1 if it keyed */
static int keyed_with(void (*tweak)(void), int *why)
{
    reset_world(); base_set(&C, DV_MODE_DMR); if (tweak) tweak();
    start(DV_MODE_DMR);
    make_netcall(DV_MODE_DMR, 12, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
    if (why) *why = S.n_heard ? S.heard[0].why : -1;
    return g_begin > 0;
}
static int tw_i;
static void tw_bicat(void) { g_gate = 2; }
static void tw_rftx(void) { C.rftx_on = 0; }
static void tw_call(void) { strcpy(C.call, "N0CALL"); }
static void tw_id(void) { C.dmrid = 1234567; }
static void tw_nofreq(void) { C.rf_hz = 0; }
static void tw_sat2(void) { C.rf_hz = 145900000u; RADIO.freq_hz = 145900000u; }
static void tw_sat70(void) { C.rf_hz = 436500000u; RADIO.freq_hz = 436500000u; }
static void tw_satoff(void) { C.rf_hz = 436500000u; RADIO.freq_hz = 436500000u; C.satguard = 0; }
static void tw_extra(void) { C.nband = 1; C.band_lo[0] = 446000; C.band_hi[0] = 446600; }
static void tw_off(void) { RADIO.freq_hz = 446551000u; }
static void tw_fmd(void) { RADIO.fmd = 0; }
static void tw_trim(void) { C.txtrim = 1000; RADIO.freq_hz = 446551000u; }
static void tw_pwr_unknown(void) { RADIO.power_pct = -1; }
static void tw_ptt(void) { RADIO.ptt = 1; }
static void tw_other(void) { RADIO.other_tx = 1; }
static void tw_unatt(void) { C.attended = 0; }
static void tw_unatt_rb(void) { C.attended = 0; g_hb = 1; }
static const int caps[5] = { 5, 10, 25, 50, 100 };
static void tw_cap_at(void) { C.pwrcap = caps[tw_i]; RADIO.power_pct = caps[tw_i]; }
static void tw_cap_above(void) { C.pwrcap = caps[tw_i]; RADIO.power_pct = caps[tw_i] + 1; }
static void tw_cap_off(void) { C.pwrcap = 0; RADIO.power_pct = 100; }
static void t_gates(void)
{
    int why;
    CHECK(keyed_with(0, &why) && why == 0, "every gate open: it keys");
    struct { void (*f)(void); int want; const char *what; } G[] = {
        { tw_bicat, SG_BICAT, "B-ICAT refuses (tx=0 in BICAT.CFG)" }, { tw_rftx, SG_RFTXON, "rftx_on=0" },
        { tw_call, SG_CALL, "N0CALL" }, { tw_id, SG_ID, "DMR ID 1234567" }, { tw_nofreq, SG_NOFREQ, "no hotspot frequency" },
        { tw_sat2, SG_BAND, "145.900 (2 m satellites) with the guard on" }, { tw_sat70, SG_BAND, "436.500 (70 cm satellites)" },
        { tw_extra, SG_BAND, "the user's own refused range" }, { tw_off, SG_OFFFREQ, "radio 1 kHz off the hotspot frequency" },
        { tw_fmd, SG_OFFFREQ, "radio not in FM-D" }, { tw_pwr_unknown, SG_PWR_UNKNOWN, "RF POWER unknown, cap not confirmed" },
        { tw_ptt, SG_PTT, "PTT held" }, { tw_other, SG_PTT, "another transmitter" }, { tw_unatt, SG_NEEDRB, "unattended without the heartbeat" },
    };
    for (unsigned i = 0; i < sizeof G / sizeof G[0]; i++) {
        int k = keyed_with(G[i].f, &why);
        CHECK(!k && why == G[i].want, "%s: refused with '%s' (keyed %d, why %d '%s')", G[i].what, sg_why(G[i].want), k, why, sg_why(why));
        CHECK(air_n == 0 && naud == 0, "%s: not one sample on the air", G[i].what);
    }
    CHECK(keyed_with(tw_satoff, &why), "satellite guard off: 436.500 keys (the user's choice)");
    CHECK(keyed_with(tw_trim, &why), "TX trim: the radio on rf + txtrim keys");
    CHECK(keyed_with(tw_unatt_rb, &why), "unattended with the heartbeat (RB) keys");
    CHECK(keyed_with(tw_cap_off, &why), "power cap off: 100 %% keys");
    for (tw_i = 0; tw_i < 5; tw_i++) {
        CHECK(keyed_with(tw_cap_at, &why), "power cap %d %%: at the cap keys", caps[tw_i]);
        if (caps[tw_i] < 100) CHECK(!keyed_with(tw_cap_above, &why) && why == SG_POWER, "power cap %d %%: 1 %% above refuses", caps[tw_i]);
    }
    /* the power cap with an unknown reading: confirmed on screen -> keys */
    reset_world(); base_set(&C, DV_MODE_DMR); RADIO.power_pct = -1; start(DV_MODE_DMR); spot_power_ack(&S, 1);
    make_netcall(DV_MODE_DMR, 12, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
    CHECK(g_begin == 1, "RF POWER unknown, the cap confirmed by the user: keys");
}
static void t_presence(void)
{
    static const int pm[4] = { 5, 10, 15, 30 }, im[5] = { 15, 30, 60, 120, 240 };
    for (int i = 0; i < 4; i++) {
        reset_world(); base_set(&C, DV_MODE_DMR); C.presmin = pm[i]; start(DV_MODE_DMR);
        T += (uint32_t)pm[i] * 60000u - 5000u;
        make_netcall(DV_MODE_DMR, 8, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 1, "attended %d min: a call just inside the window keys", pm[i]);
        T += (uint32_t)pm[i] * 60000u;
        make_netcall(DV_MODE_DMR, 8, 3109998, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 1 && S.heard[0].why == SG_PRESENCE, "attended %d min: after it, PAUSED (no one present)", pm[i]);
        /* a handheld kerchunk resumes */
        struct dv_frame f; memset(&f, 0, sizeof f); uint8_t air[264] = { 0 };
        f.mode = DV_MODE_DMR; f.air = air; f.has = DV_F_LC; f.ftype = DV_FT_DMR_DATA; f.dt = DMR_DT_VOICE_LC; f.src = 3123456; f.dst = 3100;
        spot_rf_frame(&S, &f); f.dt = DMR_DT_TERM_LC; f.has = 0; spot_rf_frame(&S, &f); step(11000);
        make_netcall(DV_MODE_DMR, 8, 3109997, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 2, "attended %d min: the handheld keying up counts as present", pm[i]);
        T += (uint32_t)pm[i] * 60000u + 1000u; spot_touch(&S);
        make_netcall(DV_MODE_DMR, 8, 3109996, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 3, "attended %d min: a touch on the 705 counts as present (%d, why %d)", pm[i], g_begin, S.heard[0].why);
    }
    for (int i = 0; i < 5; i++) {
        reset_world(); base_set(&C, DV_MODE_DMR); C.attended = 0; C.idlemin = im[i]; g_hb = 1; start(DV_MODE_DMR);
        T += (uint32_t)im[i] * 60000u - 5000u;
        make_netcall(DV_MODE_DMR, 8, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 1, "unattended, time-out %d min: inside it keys", im[i]);
        T += (uint32_t)im[i] * 60000u; spot_touch(&S);
        make_netcall(DV_MODE_DMR, 8, 3109998, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
        CHECK(g_begin == 1 && S.heard[0].why == SG_IDLE, "unattended, time-out %d min: no handheld heard, stops (a touch does not count)", im[i]);
    }
}
static void t_budgets(void)
{
    reset_world(); base_set(&C, DV_MODE_DMR); C.callsph = 3; C.netrun = 0; start(DV_MODE_DMR);
    for (int k = 0; k < 5; k++) { make_netcall(DV_MODE_DMR, 6, 3109000 + (uint32_t)k, 3100, 0, 0); play_netcall(-1, 0, -1); step(6000); }
    CHECK(g_begin == 3 && S.heard[0].why == SG_BUDGET_H, "hourly budget 3: the 4th and 5th calls refused (%d)", g_begin);
    T += 3600000u; spot_touch(&S); make_netcall(DV_MODE_DMR, 6, 3109100, 3100, 0, 0); play_netcall(-1, 0, -1); step(6000);
    CHECK(g_begin == 4, "an hour later the budget is back (%d, why %d)", g_begin, S.heard[0].why);
    reset_world(); base_set(&C, DV_MODE_DMR); C.callsph = 0; C.netrun = 2; start(DV_MODE_DMR);
    for (int k = 0; k < 4; k++) { make_netcall(DV_MODE_DMR, 6, 3109000 + (uint32_t)k, 3100, 0, 0); play_netcall(-1, 0, -1); step(6000); }
    CHECK(g_begin == 2 && S.heard[0].why == SG_BUDGET_RUN, "run limit 2: the 3rd network call in a row refused");
    reset_world(); base_set(&C, DV_MODE_DMR); C.callsph = 0; C.netrun = 0; start(DV_MODE_DMR);
    for (int k = 0; k < 15; k++) { make_netcall(DV_MODE_DMR, 4, 3109000 + (uint32_t)k, 3100, 0, 0); play_netcall(-1, 0, -1); step(5000); }
    CHECK(g_begin == 15, "both budgets off: every call keys (%d)", g_begin);
}
static void t_tot(void)
{
    static const int tots[3] = { 30, 60, 180 };
    for (int i = 0; i < 3; i++) {
        reset_world(); base_set(&C, DV_MODE_DMR); C.tot_s = tots[i]; C.cwid_min = 0; start(DV_MODE_DMR);
        make_netcall(DV_MODE_DMR, 180, 3109999, 3100, 0, 0);       /* 180 x 60 ms = 10.8 s: repeat it to last longer */
        uint32_t tk = 0;
        for (int rep = 0; rep < tots[i] / 10 + 3; rep++) {
            for (int j = rep ? 3 : 0; j < NC.n - 2; j++) { uint8_t o[SPOT_PKT_MAX]; int n = net_pkt(&NC.u[j], 0, o); inject(o, n); step(60); if (!tk && g_keyed) tk = T; }
        }
        step(3000);
        int rel = 0; for (int k = 0; k < air_n; k++) if (AIR[k].type == DV_TXF_TERM) rel++;
        CHECK(S.n_tot == 1 && g_begin == 1 && rel == 2, "time-out %d s: cut once, with the release twice (tot %u, releases %d)", tots[i], S.n_tot, rel);
        uint32_t last = 0; for (int k = 0; k < air_n; k++) last = AIR[k].t;
        CHECK(last >= tk + (uint32_t)tots[i] * 1000u - 100u && last <= tk + (uint32_t)tots[i] * 1000u + 500u, "time-out %d s: the last frame at %u ms after key-up", tots[i], last - tk);
        CHECK(!g_keyed, "time-out %d s: unkeyed; the rest of the call dropped", tots[i]);
    }
}
static void t_cwid(void)
{
    static const int iv[4] = { 0, 5, 10, 15 };
    for (int i = 0; i < 4; i++) {
        reset_world(); base_set(&C, DV_MODE_DMR); C.cwid_min = iv[i]; C.callsph = 0; C.netrun = 0; start(DV_MODE_DMR);
        make_netcall(DV_MODE_DMR, 10, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1); step(4000);
        CHECK(S.n_cwid == (iv[i] ? 1u : 0u), "CW ID %s: after the first transmission %u", iv[i] ? "on" : "off", S.n_cwid);
        if (!iv[i]) continue;
        for (int m = 1; m < iv[i]; m++) { T += 55000u; spot_touch(&S); make_netcall(DV_MODE_DMR, 6, 3109000 + (uint32_t)m, 3100, 0, 0); play_netcall(-1, 0, -1); step(4000); }
        CHECK(S.n_cwid == 1, "CW ID every %d min: none before the interval (%u)", iv[i], S.n_cwid);
        T += (uint32_t)iv[i] * 5000u + 60000u; spot_touch(&S); make_netcall(DV_MODE_DMR, 6, 3108888, 3100, 0, 0); play_netcall(-1, 0, -1); step(5000);
        CHECK(S.n_cwid == 2, "CW ID every %d min: the next one at the end of a transmission after it (%u)", iv[i], S.n_cwid);
        T += (uint32_t)iv[i] * 60000u * 3u; step(2000);
        CHECK(S.n_cwid == 2, "CW ID every %d min: no ID when the hotspot has not transmitted since", iv[i]);
    }
    /* the ID speed and text: 20 wpm "N0TEST" against 10 wpm */
    for (int w = 10; w <= 20; w += 10) {
        reset_world(); base_set(&C, DV_MODE_DMR); C.cwid_wpm = w; C.cwid_min = 10; start(DV_MODE_DMR);
        make_netcall(DV_MODE_DMR, 4, 3109999, 3100, 0, 0); play_netcall(-1, 0, -1);
        uint32_t before = naud; step(30000); (void)before;
        /* N0TEST: N -. 0 ----- T - E . S ... T -: units = dots/dashes/gaps; the tone time at w wpm */
        uint32_t on = 0; for (uint32_t k = 0; k < naud; k++) if (AUD[k] > 3000 || AUD[k] < -3000) on++;
        CHECK(S.n_cwid == 1 && on > 0, "CW ID at %d wpm sent", w);
        static uint32_t on10; if (w == 10) on10 = on; else CHECK(on10 > on * 17 / 10 && on10 < on * 23 / 10, "10 wpm takes twice the tone time of 20 wpm (%u vs %u)", on10, on);
    }
}
static void t_jitter_underrun(void)
{
    reset_world(); base_set(&C, DV_MODE_DMR); C.netjit_ms = 600; start(DV_MODE_DMR); air_dbg = getenv("DBG") != 0; quiet = !air_dbg;
    make_netcall(DV_MODE_DMR, 40, 3109999, 3100, 0, 0);
    uint32_t t_first = T, t_key = 0;
    for (int i = 0; i < NC.n; i++) { uint8_t o[SPOT_PKT_MAX]; int n = net_pkt(&NC.u[i], 0, o); inject(o, n); step(60); if (!t_key && g_keyed) t_key = T; }
    step(3000);
    CHECK(t_key >= t_first + 600 && t_key <= t_first + 600 + 200, "keys once 600 ms of frames are buffered (%u ms)", t_key - t_first);
    CHECK(g_underrun == 0, "no gap on the air between key-up and the release (ring underruns %u)", g_underrun);
    int voice = 0, hdr = 0, rel = 0; for (int k = 0; k < air_n; k++) { voice += AIR[k].type == DV_TXF_VOICE; hdr += AIR[k].type == DV_TXF_HEADER; rel += AIR[k].type == DV_TXF_TERM; }
    air_dbg = 0; quiet = 1;
    CHECK(hdr == 3 && voice == 40 && rel == 2, "3 headers, every one of the 40 voice bursts, the release twice (%d %d %d)", hdr, voice, rel);
    /* a 1 s network hole: the last burst repeated at most 3 times, then a proper end, a new call later */
    reset_world(); base_set(&C, DV_MODE_DMR); start(DV_MODE_DMR);
    make_netcall(DV_MODE_DMR, 60, 3109999, 3100, 0, 0); play_netcall(20, 17, -1); step(3000);
    CHECK(S.underruns == 3, "underrun: the last burst repeated 3 times (%u)", S.underruns);
    rel = 0; for (int k = 0; k < air_n; k++) rel += AIR[k].type == DV_TXF_TERM;
    CHECK(g_begin >= 1 && rel >= 2, "underrun in an AMBE+2 mode: ended with a proper terminator (%d)", rel);
    /* M17 fills with Codec 2 silence instead */
    reset_world(); base_set(&C, DV_MODE_M17); start(DV_MODE_M17);
    make_netcall(DV_MODE_M17, 80, 0, 0, "K1ABC", 0); play_netcall(30, 30, -1); step(3000);
    CHECK(g_begin == 1 && S.underruns >= 8, "M17: a 1.2 s hole (more than the jitter buffer) filled with silence, one transmission (%u, keyups %d, why %d)", S.underruns, g_begin, S.n_heard ? S.heard[0].why : -1);
}
static void t_relay_modes(void)
{
    static const int modes[4] = { DV_MODE_DMR, DV_MODE_P25, DV_MODE_YSF, DV_MODE_M17 };
    static const char *const nm[4] = { "DMR", "P25", "YSF", "M17" };
    for (int m = 0; m < 4; m++) {
        int mode = modes[m];
        reset_world(); base_set(&C, mode); start(mode);
        make_netcall(mode, mode == DV_MODE_P25 ? 8 : 24, 1234567, 10200, "K1ABC", 0); play_netcall(-1, 0, -1); step(4000);
        CHECK(g_begin == 1 && naud > 24000, "%s: network -> RF keyed (%u samples)", nm[m], naud);
        loopback(mode);
        int want = mode == DV_MODE_P25 ? 8 * 9 : mode == DV_MODE_DMR ? 24 : mode == DV_MODE_YSF ? 24 * 5 : 24 * 2;
        CHECK(lb_voice >= want, "%s: FRANKEN's receiver decodes every voice frame of the relay (%d of %d)", nm[m], lb_voice, want);
        int same = 0;
        if (mode == DV_MODE_DMR) {
            for (int i = 0; i < lb_voice && i < 24; i++) { uint8_t a[216]; int vi = 0; for (int k = 0; k < NC.n; k++) if (NC.u[k].type == SU_VOICE && vi++ == i) sp__dmr_ambe(NC.u[k].d, a); same += !memcmp(a, lb_bits[i], 216); }
            CHECK(same == 24, "DMR: the 3 x 72 AMBE+2 bits of every burst arrive unchanged (%d of 24): moved, not decoded", same);
        } else if (mode == DV_MODE_P25) {
            int vi = 0;
            for (int k = 0; k < NC.n; k++) if (NC.u[k].type == SU_VOICE) for (int j = 0; j < 9; j++, vi++) {
                if (vi >= lb_voice) break; uint16_t w[8]; int e[7]; uint8_t b88[88], by[11]; vimbe_decode_air(lb_bits[vi], w, e); vimbe_u_to_bits(w, b88); dv_bits_to_bytes(by, b88, 88);
                same += !memcmp(by, NC.u[k].d + 11 * j, 11); }
            CHECK(same == 72, "P25: every IMBE frame's 88 information bits arrive unchanged (%d of 72)", same);
        } else if (mode == DV_MODE_M17) {
            int vi = 0; for (int k = 0; k < NC.n; k++) if (NC.u[k].type == SU_VOICE) { if (vi + 1 >= lb_voice) break;
                same += !memcmp(NC.u[k].d + 28, lb_bits[vi], 8) && !memcmp(NC.u[k].d + 36, lb_bits[vi + 1], 8); vi += 2; }
            CHECK(same == 24, "M17: every stream payload arrives unchanged (%d of 24)", same);
        } else {
            CHECK(lb_frames >= 24 + 2, "YSF: header + every voice frame + terminator on the air (%d)", lb_frames);
        }
    }
    /* NXDN: network -> RF is refused with its reason, never keyed */
    reset_world(); base_set(&C, DV_MODE_NXDN); start(DV_MODE_NXDN);
    make_netcall(DV_MODE_NXDN, 12, 12346, 3100, 0, 0); play_netcall(-1, 0, -1); step(3000);
    CHECK(g_begin == 0 && S.heard[0].why == SG_NOFEC, "NXDN: network -> RF refused (no 49 -> 72 FEC encoder), nothing keyed");
    CHECK(voice_n[0] >= 12 * 4, "NXDN: the network call goes to the AMBE2RX.MOD slot for local hear (%d frames)", voice_n[0]);
    /* encrypted calls are shown, never relayed */
    reset_world(); base_set(&C, DV_MODE_M17); start(DV_MODE_M17);
    make_netcall(DV_MODE_M17, 30, 0, 0, "K1ABC", 1); play_netcall(-1, 0, -1); step(3000);
    CHECK(g_begin == 0 && S.heard[0].why == SG_ENC && S.heard[0].enc, "M17 encrypted: shown, not transmitted");
    CHECK(voice_n[0] == 0, "encrypted: not played either");
    reset_world(); base_set(&C, DV_MODE_P25); start(DV_MODE_P25);
    make_netcall(DV_MODE_P25, 6, 1234567, 10200, 0, 1); play_netcall(-1, 0, -1); step(3000);
    CHECK(g_begin == 0 && S.heard[0].why == SG_ENC, "P25 encrypted: not transmitted");
}
/* a handheld call through FRANKEN's receiver into the network */
static struct spot *RS;
static void rs_frame(void *c, const struct dv_frame *f) { (void)c; spot_rf_frame(RS, f); }
static void rs_voice(void *c, int mode, const uint8_t *b, int n) { (void)c; spot_rf_voice(RS, mode & 15, b, n); }
static void rs_end(void *c, const struct dv_callrec *r) { (void)c; (void)r; spot_rf_call_end(RS); }
static struct dv_voice_sink RSV = { 0, rs_voice };
static int16_t ab[24000 * 30]; static int nab;
static void ab_out(void *c, int16_t v) { (void)c; if (nab < 24000 * 30) ab[nab++] = v; }
static void rf_call(int mode, uint32_t src, uint32_t dst, const char *call, int nvoice)
{
    struct dv_txparam p = { 1, 0x293, 1, 0, src, dst, call, "ALL", 0, 0 };
    ntxf = 0; dv_tx_test_call(mode, &p, nvoice, &TXF[0], collect, 0);
    static struct dv_mod M; dv_mod_init(&M, mode, ab_out, 0); nab = 0;
    for (int i = 0; i < 2400; i++) ab_out(0, 0);
    for (int i = 0; i < ntxf; i++) dv_mod_txframe(&M, &TXF[i]);
    dv_mod_flush(&M); for (int i = 0; i < 4800; i++) ab_out(0, 0);
    static struct dv_rx R; dv_rx_init(&R, 24000); R.enabled = 1 << (mode - 1);
    R.sink.frame = rs_frame; R.sink.call_end = rs_end; R.voice = &RSV; RS = &S;
    for (int i = 0; i < nab; i += 240) { dv_rx_process(&R, ab + i, nab - i < 240 ? nab - i : 240); T += 10; spot_poll(&S); }
    dv_rx_flush(&R); step(2000);
}
static void t_rf_to_net(void)
{
    /* DMR: header, voice, terminator as DMRD with our repeater ID, the handheld's IDs, TS2 */
    reset_world(); base_set(&C, DV_MODE_DMR); start(DV_MODE_DMR);
    rf_call(DV_MODE_DMR, 3123456, 9990, 0, 18);
    int h = 0, v = 0, t = 0, ids = 1; uint32_t sid = 0;
    for (int i = 0; i < net_sent; i++) if (sent_len[i] == 53 && !memcmp(sent[i], "DMRD", 4)) {
        uint8_t f = sent[i][15]; int ft = (f >> 4) & 3;
        if (ft == 2 && (f & 15) == 1) h++; else if (ft == 2 && (f & 15) == 2) t++; else v++;
        ids &= sn_get24(sent[i] + 5) == 3123456 && sn_get24(sent[i] + 8) == 9990 && sn_get32(sent[i] + 11) == 312345601u && (f & 0x80);
        if (!sid) sid = sn_get32(sent[i] + 16); ids &= sn_get32(sent[i] + 16) == sid;
    }
    CHECK(h >= 2 && v == 18 && t >= 1 && ids, "DMR RF -> network: headers %d, voice %d of 18, terminator %d, IDs / TS2 / one stream (%d)", h, v, t, ids);
    /* the same handheld with SelfOnly and another ID: not forwarded, said */
    reset_world(); base_set(&C, DV_MODE_DMR); start(DV_MODE_DMR);
    rf_call(DV_MODE_DMR, 3129999, 9990, 0, 12);
    int any = 0; for (int i = 0; i < net_sent; i++) any += sent_len[i] == 53;
    CHECK(!any && S.n_sel_refused == 1, "SelfOnly: another station's ID is not forwarded (refusal counted)");
    /* YSF: the whole air frames, the calls */
    reset_world(); base_set(&C, DV_MODE_YSF); start(DV_MODE_YSF);
    rf_call(DV_MODE_YSF, 0, 0, "N0TEST", 12);
    int y = 0, ye = 0; for (int i = 0; i < net_sent; i++) if (sent_len[i] == 155) { y++; ye += sent[i][34] & 1; CHECK(!memcmp(sent[i] + 14, "N0TEST    ", 10), "YSFD source N0TEST"); }
    CHECK(y >= 13 && ye == 1, "YSF RF -> network: %d YSFD (header, 12 voice, terminator with the end bit %d)", y, ye);
    /* P25: nine records per LDU, the IDs, the end record */
    reset_world(); base_set(&C, DV_MODE_P25); start(DV_MODE_P25);
    rf_call(DV_MODE_P25, 1234567, 10200, 0, 6);
    int recs = 0, ends = 0, idok = 0; for (int i = 0; i < net_sent; i++) {
        uint8_t id = sent[i][0];
        if ((id >= 0x62 && id <= 0x73)) recs++;
        if (id == 0x80) ends++;
        if (id == 0x65) idok += sn_get24(sent[i] + 1) == 10200; if (id == 0x66) idok += sn_get24(sent[i] + 1) == 1234567; }
    CHECK(recs == 6 * 9 && ends == 1 && idok >= 6, "P25 RF -> network: %d records (54), end %d, talk group and source in every LDU1 (%d)", recs, ends, idok);
    /* M17: stream packets with the handheld's LSF, the last with FN bit 15 */
    reset_world(); base_set(&C, DV_MODE_M17); start(DV_MODE_M17);
    rf_call(DV_MODE_M17, 0, 0, "N0TEST", 20);
    int ms = 0, last = 0; for (int i = 0; i < net_sent; i++) if (sent_len[i] == 54 && !memcmp(sent[i], "M17 ", 4)) { ms++; last += (sent[i][34] & 0x80) != 0; char c[12]; m17_addr_decode(sent[i] + 12, c); CHECK(!strcmp(c, "N0TEST"), "M17 source N0TEST in the LSD"); }
    CHECK(ms >= 20 && last == 1, "M17 RF -> network: %d stream packets, one last frame (%d)", ms, last);
    /* NXDN without AMBE2RX.MOD: not forwarded; with its fec72: forwarded */
    reset_world(); base_set(&C, DV_MODE_NXDN); start(DV_MODE_NXDN);
    rf_call(DV_MODE_NXDN, 12345, 3100, 0, 8);
    int nx = 0; for (int i = 0; i < net_sent; i++) nx += sent_len[i] == 43;
    CHECK(nx == 0 && S.heard[0].why == SG_NOFEC, "NXDN RF -> network without AMBE2RX.MOD: not forwarded, said why");
    reset_world(); base_set(&C, DV_MODE_NXDN); PL.fec72 = p_fec72; start(DV_MODE_NXDN);
    rf_call(DV_MODE_NXDN, 12345, 3100, 0, 8);
    nx = 0; for (int i = 0; i < net_sent; i++) if (sent_len[i] == 43) { nx++; CHECK(sent[i][5] == 0x30 && sent[i][6] == 0x39, "NXDND source 12345"); }
    CHECK(nx >= 8 && fec_ok >= 32, "NXDN RF -> network with the module's fec72: %d NXDND (%d frames)", nx, fec_ok);
    PL.fec72 = 0;
    /* RF has priority: a network call while the handheld talks is shown, not transmitted */
    reset_world(); base_set(&C, DV_MODE_DMR); start(DV_MODE_DMR);
    struct dv_frame f; memset(&f, 0, sizeof f); uint8_t air[264] = { 0 };
    f.mode = DV_MODE_DMR; f.air = air; f.has = DV_F_LC; f.ftype = DV_FT_DMR_DATA; f.dt = DMR_DT_VOICE_LC; f.src = 3123456; f.dst = 3100;
    spot_rf_frame(&S, &f); f.has = 0; f.ftype = DV_FT_DMR_VOICE;
    make_netcall(DV_MODE_DMR, 10, 3109999, 3100, 0, 0);
    for (int i = 0; i < NC.n; i++) { uint8_t o[SPOT_PKT_MAX]; int n = net_pkt(&NC.u[i], 0, o); inject(o, n); spot_rf_frame(&S, &f); step(60); }
    CHECK(g_begin == 0, "the handheld talking: a network call is not transmitted (floor)");
    /* the time-out RF -> network */
    reset_world(); base_set(&C, DV_MODE_DMR); C.tot_s = 30; start(DV_MODE_DMR);
    spot_rf_frame(&S, &(struct dv_frame){ .mode = DV_MODE_DMR, .air = air, .has = DV_F_LC, .ftype = DV_FT_DMR_DATA, .dt = DMR_DT_VOICE_LC, .src = 3123456, .dst = 3100 });
    net_sent = 0; int cnt_after = 0;
    for (int i = 0; i < 700; i++) { f.seq = i % 6; spot_rf_frame(&S, &f); step(60); if (T - 100000 > 31000) cnt_after = net_sent; }
    int voice_after = 0; for (int i = cnt_after; i < net_sent; i++) voice_after += sent_len[i] == 53;
    CHECK(S.n_tot == 1 && voice_after == 0, "RF -> network time-out 30 s: the rest of the over not forwarded");
}
static void t_exit(void)
{
    reset_world(); base_set(&C, DV_MODE_DMR); start(DV_MODE_DMR);
    make_netcall(DV_MODE_DMR, 60, 3109999, 3100, 0, 0); play_netcall(-1, 0, 20);
    CHECK(g_keyed, "transmitting");
    spot_halt(&S, 1); CHECK(!g_keyed && g_end == 1, "HALT: unkeyed at once");
    play_netcall(20, 0, -1); step(2000); CHECK(g_begin == 1, "HALT: the rest of that call is not transmitted");
    spot_stop(&S);
    int cl = 0; for (int i = 0; i < net_sent; i++) cl += sent_len[i] == 9 && !memcmp(sent[i], "RPTCL", 5);
    CHECK(cl == 1, "EXIT: RPTCL sent");
}
int main(void)
{
    AUD = malloc(sizeof(int16_t) * aud_cap);
    t_combos(); t_gates(); t_presence(); t_budgets(); t_tot(); t_cwid(); t_jitter_underrun(); t_relay_modes(); t_rf_to_net(); t_exit();
    printf("t_spot: %d ok, %d failed\n", n_ok, n_bad);
    return n_bad != 0;
}
