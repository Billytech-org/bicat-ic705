/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of HOTSPOT.APP's protocol parts: apps/common/m17ip.h (CRC, addresses, reflector packets, the link state
 * machine) and apps/common/m17rx.h (stream reassembly, jitter buffer, loss concealment, stream end). Expected values
 * are the M17 specification's own examples (Part I 2.2.0: CRC test vectors, the AB1CD address example, the address
 * space table; Part II: packet sizes and magics) and our timing rules (m17ip.h).
 *   cc -O2 -Wall -Wextra -o t_m17ip t_m17ip.c && ./t_m17ip        (exit 0 = all pass) */
#include <stdio.h>
#include <string.h>
#include "../../common/m17ip.h"
#include "../../common/m17rx.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void t_crc(void)
{
    uint8_t all[256]; for (int i = 0; i < 256; i++) all[i] = (uint8_t)i;
    CHECK(m17_crc16((const uint8_t *)"", 0) == 0xFFFF, "empty %04x", m17_crc16((const uint8_t *)"", 0));
    CHECK(m17_crc16((const uint8_t *)"A", 1) == 0x206E, "A %04x", m17_crc16((const uint8_t *)"A", 1));
    CHECK(m17_crc16((const uint8_t *)"123456789", 9) == 0x772B, "123456789 %04x", m17_crc16((const uint8_t *)"123456789", 9));
    CHECK(m17_crc16(all, 256) == 0x1C31, "0..255 %04x", m17_crc16(all, 256));
    uint8_t m[11] = "123456789"; uint16_t c = m17_crc16(m, 9); m[9] = (uint8_t)(c >> 8); m[10] = (uint8_t)c;
    CHECK(m17_crc16(m, 11) == 0, "message + its CRC gives 0");
}

static void t_addr(void)
{
    uint8_t a[6]; char t[16];
    CHECK(m17_addr_encode("AB1CD", a) == 0 && m17_addr_get(a) == 0x9fdd51ull, "AB1CD = 0x9fdd51 (spec example): %llx", (unsigned long long)m17_addr_get(a));
    CHECK(a[0] == 0 && a[1] == 0 && a[2] == 0 && a[3] == 0x9f && a[4] == 0xdd && a[5] == 0x51, "big endian bytes");
    m17_addr_decode(a, t); CHECK(!strcmp(t, "AB1CD"), "decode AB1CD: %s", t);
    CHECK(m17_addr_encode("ab1cd", a) == 0 && m17_addr_get(a) == 0x9fdd51ull, "lowercase is uppercase");
    CHECK(m17_addr_encode("ABC   ", a) == 0 && m17_addr_get(a) == (1 + 2 * 40 + 3 * 1600), "trailing spaces do not change the address");
    CHECK(m17_addr_encode("A", a) == 0 && m17_addr_get(a) == 1, "A = 1");
    CHECK(m17_addr_encode(".........", a) == 0 && m17_addr_get(a) == 0xEE6B27FFFFFFull, "9 dots = last standard address");
    CHECK(m17_addr_encode("@ALL", a) == 0 && m17_addr_get(a) == M17_ADDR_BCAST, "@ALL = broadcast");
    CHECK(m17_addr_encode("@all", a) == 0 && m17_addr_get(a) == M17_ADDR_BCAST, "@all = broadcast");
    m17_addr_decode(a, t); CHECK(!strcmp(t, "@ALL"), "decode broadcast: %s", t);
    CHECK(m17_addr_encode("#A", a) == 0 && m17_addr_get(a) == 0xEE6B28000001ull, "#A = first hash address");
    m17_addr_decode(a, t); CHECK(!strcmp(t, "#A"), "decode #A: %s", t);
    CHECK(m17_addr_encode("#........", a) == 0 && m17_addr_get(a) == 0xF46108FFFFFFull, "#8 dots = last hash address");
    CHECK(m17_addr_encode("", a) == -1, "empty refused");
    CHECK(m17_addr_encode("   ", a) == -1, "blank refused");
    CHECK(m17_addr_encode("ABCDEFGHIJ", a) == -1, "10 characters refused");
    CHECK(m17_addr_encode("N0TEST*", a) == -1, "character outside the alphabet refused");
    CHECK(m17_addr_encode("#ABCDEFGHI", a) == -1, "hash with 9 characters refused");
    CHECK(m17_addr_encode("M17-TST C", a) == 0, "reflector module designation");
    m17_addr_decode(a, t); CHECK(!strcmp(t, "M17-TST C"), "inner space kept: '%s'", t);
    m17_addr_put(0, a); m17_addr_decode(a, t); CHECK(!t[0], "reserved 0 decodes empty");
    m17_addr_put(0xEE6B28000000ull, a); m17_addr_decode(a, t); CHECK(!t[0], "reserved 40^9 decodes empty");
    m17_addr_put(0xF46109000000ull, a); m17_addr_decode(a, t); CHECK(!t[0], "application address decodes empty");
    CHECK(m17_call_ok("N0TEST") == 0, "N0TEST is a call");
    CHECK(m17_call_ok("N0TEST/P") == 0, "N0TEST/P is a call");
    CHECK(m17_call_ok("N0CALL") == -1 && m17_call_ok("n0call") == -1, "N0CALL refused");
    CHECK(m17_call_ok("") == -1 && m17_call_ok("TEST") == -1 && m17_call_ok("12345") == -1, "no digit / letter refused");
    CHECK(m17_call_ok("@ALL") == -1 && m17_call_ok("#N0TEST") == -1, "special addresses refused");
}

static void t_packets(void)
{
    uint8_t me[6], o[64]; m17_addr_encode("N0TEST", me);
    int n = m17_pkt_conn(o, me, 'C', 0);
    CHECK(n == 11 && !memcmp(o, "CONN", 4) && !memcmp(o + 4, me, 6) && o[10] == 'C', "CONN 11 bytes");
    n = m17_pkt_conn(o, me, 'B', 1);
    CHECK(n == 11 && !memcmp(o, "LSTN", 4) && o[10] == 'B', "LSTN 11 bytes");
    n = m17_pkt_pong(o, me); CHECK(n == 10 && !memcmp(o, "PONG", 4) && !memcmp(o + 4, me, 6), "PONG 10 bytes");
    n = m17_pkt_disc(o, me); CHECK(n == 10 && !memcmp(o, "DISC", 4), "DISC 10 bytes");
    CHECK(m17_pkt_kind((const uint8_t *)"ACKN", 4) == M17K_ACKN, "ACKN");
    CHECK(m17_pkt_kind((const uint8_t *)"NACK", 4) == M17K_NACK, "NACK");
    CHECK(m17_pkt_kind((const uint8_t *)"DISC", 4) == M17K_DISCACK, "4-byte DISC = acknowledgement");
    CHECK(m17_pkt_kind((const uint8_t *)"DISC\0\0\0\0\0\1", 10) == M17K_DISC, "10-byte DISC = from the reflector");
    CHECK(m17_pkt_kind((const uint8_t *)"PING\0\0\0\0\0\1", 10) == M17K_PING, "PING");
    CHECK(m17_pkt_kind((const uint8_t *)"PING", 4) == M17K_BAD, "short PING bad");
    CHECK(m17_pkt_kind((const uint8_t *)"ACKNxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 37) == M17K_BAD, "37-byte ACKN (reflector link) not ours");
    CHECK(m17_pkt_kind((const uint8_t *)"M17X1234", 8) == M17K_OTHER, "unknown M17 magic ignored");
    CHECK(m17_pkt_kind((const uint8_t *)"HELLO", 5) == M17K_BAD, "garbage");
    CHECK(m17_pkt_kind((const uint8_t *)"AC", 2) == M17K_BAD, "too short");

    struct m17_stream_pkt p, q; memset(&p, 0, sizeof p);
    p.sid = 0xBEEF; m17_addr_encode("M17-TST C", p.lsd); m17_addr_encode("N0TEST", p.lsd + 6);
    uint16_t ty = m17_type_make(M17_DT_VOICE, 0, 0, 5); p.lsd[12] = (uint8_t)(ty >> 8); p.lsd[13] = (uint8_t)ty;
    p.fn = 0x8007; for (int i = 0; i < 16; i++) p.pay[i] = (uint8_t)(0xA0 + i);
    n = m17_stream_build(&p, o);
    CHECK(n == 54 && !memcmp(o, "M17 ", 4) && o[4] == 0xBE && o[5] == 0xEF, "stream: magic and SID at 0..5");
    CHECK(!memcmp(o + 6, p.lsd, 28) && o[34] == 0x80 && o[35] == 0x07 && o[36] == 0xA0 && o[51] == 0xAF, "LSD 6..33, FN 34..35, payload 36..51");
    CHECK(m17_crc16(o, 54) == 0 && ((o[52] << 8) | o[53]) == m17_crc16(o, 52), "CRC over bytes 0..51 at 52..53");
    CHECK(m17_pkt_kind(o, 54) == M17K_STREAM, "kind stream");
    CHECK(m17_stream_parse(o, 54, &q) == 0 && q.sid == 0xBEEF && q.fn == 0x8007 && !memcmp(q.pay, p.pay, 16) && !memcmp(q.lsd, p.lsd, 28), "parse round trip");
    CHECK(m17_type_stream(q.lsd) == 1 && m17_type_dt(q.lsd) == M17_DT_VOICE && m17_type_enc(q.lsd) == 0 && m17_type_can(q.lsd) == 5, "TYPE fields");
    CHECK(q.lsd[12] == 0x02 && q.lsd[13] == 0x85, "TYPE bytes voice CAN 5 = %02x %02x", q.lsd[12], q.lsd[13]);
    o[40] ^= 1; CHECK(m17_stream_parse(o, 54, &q) == -2, "bit error -> CRC");
    o[40] ^= 1; CHECK(m17_stream_parse(o, 53, &q) == -1, "53 bytes refused");
    CHECK(m17_pkt_kind(o, 55) == M17K_BAD, "55 bytes (reflector to reflector) not ours");
    /* TYPE examples: voice+data, AES 256, ECD META */
    ty = m17_type_make(M17_DT_VD, 2, 2, 15); p.lsd[12] = (uint8_t)(ty >> 8); p.lsd[13] = (uint8_t)ty;
    CHECK(m17_type_dt(p.lsd) == 3 && m17_type_enc(p.lsd) == 2 && m17_type_sub(p.lsd) == 2 && m17_type_can(p.lsd) == 15, "TYPE fields 2");
}

/* ---------------------------------------------------------------- the link */
static void t_link(void)
{
    struct m17_link L; uint8_t me[6], o[16]; int k, n; uint32_t t = 1000;
    uint8_t ping[10] = "PING"; m17_addr_encode("M17-TST", ping + 4);
    uint8_t rdisc[10] = "DISC"; m17_addr_encode("M17-TST", rdisc + 4);
    m17_addr_encode("N0TEST", me);
    ml_init(&L, me, 'C', 1);
    CHECK(L.st == ML_IDLE, "idle");
    n = ml_start(&L, t, o); CHECK(n == 11 && !memcmp(o, "LSTN", 4) && L.st == ML_CONNECTING && (L.flags & ML_F_REOPEN), "start sends LSTN, asks for a socket");
    L.flags = 0;
    CHECK(ml_tick(&L, t + 1999, o) == 0, "no resend before 2 s");
    CHECK(ml_tick(&L, t + 2000, o) == 11, "resend at 2 s");
    n = ml_rx(&L, t + 2100, (const uint8_t *)"ACKN", 4, o, &k);
    CHECK(n == 0 && k == M17K_ACKN && L.st == ML_LINKED && L.n_links == 1, "ACKN -> linked");
    /* keep-alive */
    n = ml_rx(&L, t + 5000, ping, 10, o, &k);
    CHECK(n == 10 && !memcmp(o, "PONG", 4) && !memcmp(o + 4, me, 6) && L.n_ping == 1, "PING answered with our PONG");
    { char d[11]; m17_addr_decode(L.refl6, d); CHECK(!strcmp(d, "M17-TST"), "reflector name from PING: %s", d); }
    CHECK(ml_tick(&L, t + 14999, o) == 0, "no own PONG within 10 s of the last");
    CHECK(ml_tick(&L, t + 15000, o) == 10 && !memcmp(o, "PONG", 4), "own PONG after 10 s");
    /* a stream keeps it alive */
    struct m17_stream_pkt sp; memset(&sp, 0, sizeof sp); uint8_t sb[54]; m17_stream_build(&sp, sb);
    ml_rx(&L, t + 40000, sb, 54, o, &k); CHECK(k == M17K_STREAM && L.st == ML_LINKED, "stream packet while linked");
    CHECK(ml_tick(&L, t + 69999, o) == 10 && L.st == ML_LINKED, "29.999 s after the last packet: still linked (PONG)");
    CHECK(ml_tick(&L, t + 70000, o) == 0 && L.st == ML_WAIT && L.why == ML_WHY_LOST && L.n_lost == 1, "30 s silence -> lost");
    CHECK(ml_tick(&L, t + 74999, o) == 0, "wait 5 s");
    n = ml_tick(&L, t + 75000, o);
    CHECK(n == 11 && L.st == ML_CONNECTING && (L.flags & ML_F_REOPEN), "reconnect after 5 s with a new socket");
    L.flags = 0;
    /* a PING before the ACKN counts as the link */
    n = ml_rx(&L, t + 75100, ping, 10, o, &k);
    CHECK(n == 10 && L.st == ML_LINKED && L.n_links == 2, "PING while connecting -> linked + PONG");
    /* reflector disconnects: wait 30 s, reconnect */
    ml_rx(&L, t + 80000, rdisc, 10, o, &k);
    CHECK(k == M17K_DISC && L.st == ML_WAIT && L.why == ML_WHY_REFLDISC, "DISC from the reflector -> wait");
    CHECK(ml_tick(&L, t + 109999, o) == 0 && L.st == ML_WAIT, "29.999 s still waiting");
    CHECK(ml_tick(&L, t + 110000, o) == 11 && L.st == ML_CONNECTING, "reconnect 30 s after a reflector DISC");
    /* no answer: 5 tries 2 s apart, then backoff 10 s, 20 s, 40 s, 60 s, 60 s */
    uint32_t now = t + 110000;
    for (int i = 1; i < ML_CONN_TRIES; i++) { now += 2000; CHECK(ml_tick(&L, now, o) == 11, "try %d", i + 1); }
    now += 2000; CHECK(ml_tick(&L, now, o) == 0 && L.st == ML_WAIT && L.why == ML_WHY_NOANSWER, "5 tries unanswered -> wait");
    uint32_t want[] = { 10000, 20000, 40000, 60000, 60000 };
    for (int r = 0; r < 5; r++) {
        CHECK(ml_tick(&L, now + want[r] - 1, o) == 0, "round %d: still waiting before %u ms", r, want[r]);
        now += want[r];
        CHECK(ml_tick(&L, now, o) == 11 && L.st == ML_CONNECTING, "round %d: retry after %u ms", r, want[r]);
        for (int i = 1; i <= ML_CONN_TRIES; i++) { now += 2000; ml_tick(&L, now, o); }
        CHECK(L.st == ML_WAIT, "round %d gives up again", r);
    }
    /* the answer comes at last; NACK on a new start */
    now += 60000; ml_tick(&L, now, o);
    ml_rx(&L, now + 50, (const uint8_t *)"ACKN", 4, o, &k); CHECK(L.st == ML_LINKED && L.backoff == ML_BACKOFF0_MS, "linked, backoff reset");
    ml_init(&L, me, 'Z', 0); ml_start(&L, 0, o); CHECK(!memcmp(o, "CONN", 4) && o[10] == 'Z', "CONN for listen=0");
    ml_rx(&L, 100, (const uint8_t *)"NACK", 4, o, &k);
    CHECK(L.st == ML_REFUSED && L.why == ML_WHY_NACK, "NACK -> refused");
    CHECK(ml_tick(&L, 1000000, o) == 0 && L.st == ML_REFUSED, "refused stays (no hammering)");
    CHECK(ml_rx(&L, 1000100, ping, 10, o, &k) == 0 && L.st == ML_REFUSED, "late PING ignored when refused");
    /* bad packets are counted, nothing else */
    ml_start(&L, 2000000, o); ml_rx(&L, 2000001, (const uint8_t *)"junk", 4, o, &k); CHECK(L.n_bad == 1 && L.st == ML_CONNECTING, "junk counted");
    ml_rx(&L, 2000002, (const uint8_t *)"ACKN", 4, o, &k);
    /* disconnect: DISC, resent each 1 s, until the 4-byte DISC */
    n = ml_stop(&L, 3000000, o); CHECK(n == 10 && !memcmp(o, "DISC", 4) && L.st == ML_CLOSING, "stop sends DISC");
    CHECK(ml_tick(&L, 3000999, o) == 0, "no resend within 1 s");
    CHECK(ml_tick(&L, 3001000, o) == 10, "DISC resent");
    ml_rx(&L, 3001100, ping, 10, o, &k); CHECK(L.st == ML_CLOSING, "PING while closing: still closing");
    ml_rx(&L, 3001200, (const uint8_t *)"DISC", 4, o, &k); CHECK(L.st == ML_CLOSED, "DISC ack -> closed");
    /* disconnect without an answer: 3 DISCs, then closed */
    ml_start(&L, 4000000, o); ml_rx(&L, 4000001, (const uint8_t *)"ACKN", 4, o, &k);
    int sent = ml_stop(&L, 4000002, o) > 0;
    for (uint32_t q = 4000002; q < 4010000; q += 100) sent += ml_tick(&L, q, o) > 0;
    CHECK(sent == ML_CLOSE_TRIES && L.st == ML_CLOSED, "3 DISCs without an answer, then closed (%d)", sent);
    /* stop while waiting: nothing sent */
    ml_start(&L, 5000000, o); ml_net_down(&L, 5000001); CHECK(L.st == ML_WAIT && L.why == ML_WHY_NET, "net down -> wait");
    CHECK(ml_stop(&L, 5000002, o) == 0 && L.st == ML_CLOSED, "stop while waiting: closed, no DISC");
    /* clock wrap */
    ml_init(&L, me, 'A', 1); ml_start(&L, 0xFFFFF000u, o); ml_rx(&L, 0xFFFFF100u, (const uint8_t *)"ACKN", 4, o, &k);
    CHECK(ml_tick(&L, 0x00004000u, o) == 10 && L.st == ML_LINKED, "PONG across the ms counter wrap");
    CHECK(ml_tick(&L, 0xFFFFF100u + 30000u, o) == 0 && L.st == ML_WAIT, "lost across the wrap");
}

/* ---------------------------------------------------------------- the stream receiver */
static struct m17_stream_pkt mk(uint16_t sid, uint16_t fn, int last, const char *src, int dt, int enc)
{
    struct m17_stream_pkt p; memset(&p, 0, sizeof p);
    p.sid = sid; m17_addr_encode("M17-TST C", p.lsd); m17_addr_encode(src, p.lsd + 6);
    uint16_t ty = m17_type_make(dt, enc, 0, 0); p.lsd[12] = (uint8_t)(ty >> 8); p.lsd[13] = (uint8_t)ty;
    p.fn = (uint16_t)((fn & 0x7FFF) | (last ? 0x8000 : 0)); for (int i = 0; i < 16; i++) p.pay[i] = (uint8_t)(fn + i);
    return p;
}
/* play out everything: the sequence of results and which frame each FRAME was */
static int drain(struct mrx *R, uint32_t *now, int *kinds, int *fns, int max)
{
    int n = 0; uint8_t pay[16];
    while (n < max) {
        int r = mrx_pop(R, *now, pay);
        if (r == MRX_P_WAIT) { *now += 40; if (*now > 100000000u) break; continue; }
        kinds[n] = r; fns[n] = r == MRX_P_FRAME || r == MRX_P_CONCEAL ? pay[0] : -1; n++;
        if (r == MRX_P_END) break;
        *now += 40;
    }
    return n;
}
static void t_rx(void)
{
    struct mrx R; struct m17_stream_pkt p; uint32_t now = 1000; uint8_t pay[16]; int K[200], F[200], n, played;
    /* in order, with the last-frame bit */
    mrx_init(&R, 4);
    p = mk(0x1111, 0, 0, "N0TEST", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now) == MRX_NEW && R.cur.play && !strcmp(R.cur.src, "N0TEST") && !strcmp(R.cur.dst, "M17-TST C"), "new stream: src, dst, playable");
    CHECK(mrx_pop(&R, now, pay) == MRX_P_WAIT, "prebuffering");
    for (int f = 1; f < 10; f++) { p = mk(0x1111, (uint16_t)f, f == 9, "N0TEST", M17_DT_VOICE, 0); CHECK(mrx_put(&R, &p, now) == MRX_FRAME, "frame %d", f); }
    n = drain(&R, &now, K, F, 200);
    int ok = n == 11; for (int i = 0; i < 10 && ok; i++) ok = K[i] == MRX_P_FRAME && F[i] == i;
    CHECK(ok && K[10] == MRX_P_END && R.last.ended == 1 && R.last.frames == 10 && R.last.lost == 0, "10 frames in order then END (n=%d)", n);
    CHECK(!R.active, "inactive after the end");
    /* reordered and duplicated */
    mrx_init(&R, 4); int order[] = { 0, 2, 1, 3, 3, 5, 4, 6, 7 };
    for (int i = 0; i < 9; i++) { p = mk(0x2222, (uint16_t)order[i], order[i] == 7, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    CHECK(R.cur.dup == 1, "one duplicate");
    n = drain(&R, &now, K, F, 200); ok = n == 9; for (int i = 0; i < 8 && ok; i++) ok = K[i] == MRX_P_FRAME && F[i] == i;
    CHECK(ok && R.last.lost == 0, "reordered frames played in order");
    /* lost frames: 3 lost alone, 6-8 lost together; concealment once then silence */
    mrx_init(&R, 2);
    for (int f = 0; f < 12; f++) { if (f == 3 || (f >= 6 && f <= 8)) continue; p = mk(0x3333, (uint16_t)f, f == 11, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    n = drain(&R, &now, K, F, 200);
    int exp_k[] = { MRX_P_FRAME, MRX_P_FRAME, MRX_P_FRAME, MRX_P_CONCEAL, MRX_P_FRAME, MRX_P_FRAME, MRX_P_CONCEAL, MRX_P_SILENCE, MRX_P_SILENCE, MRX_P_FRAME, MRX_P_FRAME, MRX_P_FRAME, MRX_P_END };
    int exp_f[] = { 0, 1, 2, 2, 4, 5, 5, -1, -1, 9, 10, 11, -1 };
    ok = n == 13; for (int i = 0; i < 13 && ok; i++) ok = K[i] == exp_k[i] && F[i] == exp_f[i];
    CHECK(ok, "lost frames concealed (repeat once, then silence)");
    CHECK(R.last.lost == 4 && R.last.conceal == 2 && R.last.frames == 8 && mrx_ms(&R.last) == 480, "lost 4, conceal 2, 480 ms");
    /* the last-frame packet lost: ends by silence */
    mrx_init(&R, 2);
    for (int f = 0; f < 5; f++) { p = mk(0x4444, (uint16_t)f, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    int ends = 0, frames = 0;
    for (int i = 0; i < 100 && !ends; i++) { int r = mrx_pop(&R, now, pay); frames += r == MRX_P_FRAME; ends = r == MRX_P_END; now += 40; }
    CHECK(ends && frames == 5 && R.last.ended == 2, "no last frame: ended by silence after the buffer (frames %d)", frames);
    /* a stall longer than MRX_END_MS ends the stream; the same SID within MRX_RESUME_MS resumes it (one stream) */
    mrx_init(&R, 2); now = 200000;
    for (int f = 0; f < 6; f++) { p = mk(0x4545, (uint16_t)f, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    for (int i = 0; i < 6; i++) { mrx_pop(&R, now, pay); now += 40; }
    ends = 0; for (int i = 0; i < 100 && !ends; i++) { ends = mrx_pop(&R, now, pay) == MRX_P_END; now += 40; }
    CHECK(ends && R.last.ended == 2 && R.last.sid == 0x4545, "stall: ended by silence");
    CHECK(now - R.last.t1 >= MRX_END_MS, "after MRX_END_MS");
    p = mk(0x4545, 60, 0, "N0TEST", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now) == MRX_RESUME && R.active && R.cur.frames == 7 && R.cur.lost == 54 && R.cur.sid == 0x4545, "same SID resumes: frames 7, lost 54 (%u %u)", R.cur.frames, R.cur.lost);
    for (int f = 61; f < 64; f++) { p = mk(0x4545, (uint16_t)f, f == 63, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    n = drain(&R, &now, K, F, 200);
    CHECK(K[n - 1] == MRX_P_END && R.last.ended == 1 && R.last.frames == 10 && R.last.lost == 54, "resumed stream ends once with its totals");
    p = mk(0x4545, 70, 0, "N0TEST", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now) == MRX_NEW, "after the last-frame end the same SID is a new stream");
    mrx_init(&R, 2); now = 300000;
    p = mk(0x4646, 0, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now);
    ends = 0; for (int i = 0; i < 200 && !ends; i++) { ends = mrx_pop(&R, now, pay) == MRX_P_END; now += 40; }
    now += MRX_RESUME_MS;
    p = mk(0x4646, 5, 0, "N0TEST", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now) == MRX_NEW, "same SID after MRX_RESUME_MS: a new stream");
    /* late joiner: the stream starts mid-way and wraps the 15-bit counter */
    mrx_init(&R, 3);
    for (int f = 0x7FFC; f < 0x7FFC + 8; f++) { p = mk(0x5555, (uint16_t)(f & 0x7FFF), f == 0x7FFC + 7, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    n = drain(&R, &now, K, F, 200); frames = 0; for (int i = 0; i < n; i++) frames += K[i] == MRX_P_FRAME;
    CHECK(frames == 8 && K[n - 1] == MRX_P_END && R.last.lost == 0, "frame counter wrap 0x7FFF -> 0 (%d frames)", frames);
    /* late packet after the player passed it */
    mrx_init(&R, 1);
    for (int f = 0; f < 4; f++) { if (f == 1) continue; p = mk(0x6666, (uint16_t)f, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    mrx_pop(&R, now, pay); mrx_pop(&R, now, pay);          /* frame 0, then 1 is lost (2 and 3 are there)              */
    p = mk(0x6666, 1, 0, "N0TEST", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now) == MRX_LATE && R.cur.late == 1, "late frame dropped, not played");
    /* a second stream while the first is on: busy; after 1.5 s of silence it takes over */
    mrx_init(&R, 2); now = 50000;
    p = mk(0x7777, 0, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now);
    p = mk(0x8888, 0, 0, "N0OTHER", M17_DT_VOICE, 0);
    CHECK(mrx_put(&R, &p, now + 100) == MRX_BUSY, "other SID busy while the first talks");
    CHECK(mrx_put(&R, &p, now + 1600) == MRX_NEW && !strcmp(R.cur.src, "N0OTHER") && R.last.ended == 2 && !strcmp(R.last.src, "N0TEST"), "other SID after 1.5 s silence");
    /* encrypted and voice+data: shown, not played */
    mrx_init(&R, 2); p = mk(0x9999, 0, 0, "N0TEST", M17_DT_VOICE, 2); mrx_put(&R, &p, now);
    CHECK(!R.cur.play && R.cur.enc == 2, "AES stream not played");
    mrx_init(&R, 2); p = mk(0x9998, 0, 0, "N0TEST", M17_DT_VD, 0); mrx_put(&R, &p, now);
    CHECK(!R.cur.play && R.cur.dt == 3, "voice+data (1600) not played by v1");
    mrx_init(&R, 2); p = mk(0x9997, 0, 0, "N0TEST", M17_DT_DATA, 0); mrx_put(&R, &p, now);
    CHECK(!R.cur.play, "data stream not played");
    /* Extended Callsign Data in META */
    mrx_init(&R, 2); p = mk(0x9996, 0, 0, "N0GATE", M17_DT_VOICE, 0);
    { uint16_t ty = m17_type_make(M17_DT_VOICE, 0, M17_META_ECD, 0); p.lsd[12] = (uint8_t)(ty >> 8); p.lsd[13] = (uint8_t)ty; }
    m17_addr_encode("N0ORIG", p.lsd + 14); m17_addr_encode("M17-TST", p.lsd + 20); mrx_put(&R, &p, now);
    CHECK(!strcmp(R.cur.orig, "N0ORIG") && !strcmp(R.cur.via, "M17-TST") && R.cur.play, "originator and reflector from META");
    /* a long gap skips the player forward */
    mrx_init(&R, 1); p = mk(0xAAAA, 0, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now);
    p = mk(0xAAAA, 200, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now + 40);
    CHECK(mrx_depth(&R) <= MRX_N && R.cur.lost >= 100, "far-ahead frame: player skipped (depth %d lost %u)", mrx_depth(&R), R.cur.lost);
    /* overflow: frames already buffered but skipped by a far-ahead frame are counted (skip), never silently gone */
    mrx_init(&R, 4); now = 400000;
    for (int f = 0; f < 200; f++) { p = mk(0xACAC, (uint16_t)f, 0, "N0TEST", M17_DT_VOICE, 0); mrx_put(&R, &p, now); }
    CHECK(R.cur.frames == 200 && R.cur.skip == 200 - MRX_N && R.cur.lost == 0, "200 frames into 64 slots: %u skipped (want %d), lost %u", R.cur.skip, 200 - MRX_N, R.cur.lost);
    played = 0; for (int i = 0; i < 300; i++) { int r = mrx_pop(&R, now, pay); played += r == MRX_P_FRAME; if (r == MRX_P_END) break; now += 40; }
    CHECK(played == MRX_N && R.last.skip == 200 - MRX_N, "the newest 64 played (%d), the skip kept in the summary", played);
    /* random loss + jitter: every frame either played or counted lost, never both, order kept */
    unsigned seed = 7; int first = -1; played = 0; int lost = 0, last = -1, order_ok = 1;
    mrx_init(&R, 12); now = 100000; uint32_t arr[400]; int nf = 375;           /* 15 s */
    for (int f = 0; f < nf; f++) { seed = seed * 1103515245u + 12345u; arr[f] = (uint32_t)(f * 40 + (seed >> 16) % 300); }
    uint32_t tt = now; int sent_i = 0;
    for (int step = 0; step < 2000 && (sent_i < nf || R.active); step++, tt += 20) {
        for (int f = 0; f < nf; f++) if (arr[f] + now >= tt - 20 && arr[f] + now < tt) {
            seed = seed * 1103515245u + 12345u;
            if ((seed >> 16) % 100 < 5 && f != nf - 1) { sent_i++; continue; }                 /* 5 % lost on the way               */
            p = mk(0xBBBB, (uint16_t)f, f == nf - 1, "N0TEST", M17_DT_VOICE, 0); p.pay[0] = (uint8_t)f; p.pay[1] = (uint8_t)(f >> 8);
            sent_i++; if (mrx_put(&R, &p, tt) == MRX_NEW) first = f;
        }
        if (step & 1) { int r = mrx_pop(&R, tt, pay);
            if (r == MRX_P_FRAME) { int f = pay[0] | pay[1] << 8; if (f <= last) order_ok = 0; last = f; played++; }
            if (r == MRX_P_END) break; }
    }
    lost = (int)R.last.lost;
    CHECK(order_ok && played + lost == nf - first && (int)R.last.late <= first, "jitter 0-300 ms + 5 %% loss: played %d + lost %d = %d - first %d, late %u", played, lost, nf, first, R.last.late);
}

int main(void)
{
    t_crc(); t_addr(); t_packets(); t_link(); t_rx();
    printf("t_m17ip: %d checks, %d failed: %s\n", checks, fails, fails ? "FAIL" : "ALL PASS");
    return fails != 0;
}
