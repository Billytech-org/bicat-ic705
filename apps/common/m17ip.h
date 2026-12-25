/* m17ip.h - M17 over IP for a reflector client: CRC-16, callsign (address) coding, the reflector control packets
 * (CONN / LSTN / ACKN / NACK / PING / PONG / DISC), the 54-byte stream packet, and the client's link state machine
 * (connect, keep-alive, lost link, reconnect, disconnect). Header-only, freestanding: no libc, no malloc, no float.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (published specifications only; clean room: no reflector or client code read):
 *   M17 Protocol Specification Part II - Internet Interface (Draft), M17 Project, github.com/M17-Project/M17_inet
 *     "M17 Internet Interface.md" at commit 133299a (2026-10-14): stream packet table (MAGIC "M17 ", SID 2, LSD 28,
 *     FN 2, payload 16, CRC16 over the whole packet), "Packets used for Reflectors" (11-byte CONN / LSTN from a client,
 *     4-byte ACKN / NACK, 10-byte PING from the reflector every 3 s, 10-byte PONG from the client, at least every
 *     10 s on its own timer, a link dead after 30 s without anything received, 10-byte DISC and its 4-byte DISC
 *     acknowledgement, resent until acknowledged), UDP port 17000 by default, big endian.
 *   M17 Protocol Specification Part I - Air Interface 2.2.0 (github.com/M17-Project/M17_spec, M17_spec.tex, 2026-12-09):
 *     2.5.1 Link Setup Data (DST 6, SRC 6, TYPE 2, META 14), 2.6 CRC (polynomial 0x5935, initial value 0xFFFF, not
 *     reflected; test vectors table), LSF TYPE layout and reserved-value rules, META types (Extended Callsign Data:
 *     field 1 originator, field 2 reflector name), appendix A alphabet and address encoding (base 40, first character
 *     in the least significant digit, 6 bytes big endian, @ALL = BROADCAST 0xFFFFFFFFFFFF, '#' hash addresses
 *     + 40^9, reserved 0 and 0xEE6B28000000).
 * Written from those texts for HOTSPOT.APP (docs/superpowers/specs/2026-12-24-eight-features-design.md feature 5).
 *
 *   m17_crc16(buf, n)                 CRC of n bytes (0xFFFF for none; a packet with its CRC appended gives 0)
 *   m17_addr_encode(text, a6)         0, or -1 when the text cannot be encoded (empty, too long, a character outside
 *                                     the alphabet); "@ALL" = BROADCAST, "#ABC" = a hash address
 *   m17_addr_decode(a6, out)          text (>= 11 bytes): a callsign, "@ALL", "#..." or "" for an address with no text
 *   m17_pkt_conn / _pong / _disc      build the client's packets (returns the length)
 *   m17_pkt_kind(buf, n)              what a received datagram is (M17K_*)
 *   m17_stream_parse(buf, n, &sp)     a 54-byte stream packet: 0, or -1 (length / magic) / -2 (CRC)
 *   m17_stream_build(&sp, buf)        the other way (the host tests and the fake reflector's twin)
 *   struct m17_link                   the client link: ml_init, ml_start, ml_rx, ml_tick, ml_stop (below)
 */
#ifndef M17IP_H
#define M17IP_H
#include <stdint.h>

#define M17_PORT        17000u
#define M17_STREAM_LEN  54
#define M17_LSD_LEN     28

/* ---------------------------------------------------------------- CRC (Part I 2.6) */
static inline uint16_t m17_crc16(const uint8_t *b, int n)
{
    uint16_t c = 0xFFFFu;
    for (int i = 0; i < n; i++) {
        c ^= (uint16_t)((uint16_t)b[i] << 8);
        for (int k = 0; k < 8; k++) c = (uint16_t)(c & 0x8000u ? ((unsigned)c << 1) ^ 0x5935u : (unsigned)c << 1);
    }
    return c;
}

/* ---------------------------------------------------------------- addresses (Part I appendix A) */
#define M17_ADDR_BCAST  0xFFFFFFFFFFFFull
#define M17_ADDR_HASH0  0xEE6B28000000ull            /* 40^9: the first address past the standard ones          */
#define M17_ADDR_HASHN  0xF46108FFFFFFull            /* the last hash address                                     */

static inline int m17__val(char c)                   /* the base-40 value of a character, -1 outside the alphabet */
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    if (c >= '0' && c <= '9') return c - '0' + 27;
    return c == ' ' ? 0 : c == '-' ? 37 : c == '/' ? 38 : c == '.' ? 39 : -1;
}
/* base-40 value of up to max characters; 0 if they cannot be encoded (too long, outside the alphabet, all blank) */
static inline uint64_t m17__b40(const char *s, int max)
{
    int n = 0; while (s[n]) n++;
    if (n > max) return 0;
    uint64_t v = 0;
    for (int i = n - 1; i >= 0; i--) { int k = m17__val(s[i]); if (k < 0) return 0; v = v * 40u + (uint64_t)k; }
    return v;
}
static inline void m17_addr_put(uint64_t v, uint8_t *a6) { for (int i = 5; i >= 0; i--) { a6[i] = (uint8_t)v; v >>= 8; } }
static inline uint64_t m17_addr_get(const uint8_t *a6) { uint64_t v = 0; for (int i = 0; i < 6; i++) v = v << 8 | a6[i]; return v; }
static inline int m17_addr_encode(const char *s, uint8_t *a6)
{
    uint64_t v;
    if ((s[0] == '@') && (s[1] | 32) == 'a' && (s[2] | 32) == 'l' && (s[3] | 32) == 'l' && !s[4]) v = M17_ADDR_BCAST;
    else if (s[0] == '#') { v = m17__b40(s + 1, 8); if (v) v += M17_ADDR_HASH0; }
    else v = m17__b40(s, 9);
    if (!v) return -1;
    m17_addr_put(v, a6);
    return 0;
}
/* the text of an address: out >= 11 bytes. A reserved or application address gives "" (shown as "?") */
static inline void m17_addr_decode(const uint8_t *a6, char *out)
{
    static const char al[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
    uint64_t v = m17_addr_get(a6); int n = 0;
    if (v == M17_ADDR_BCAST) { out[0] = '@'; out[1] = 'A'; out[2] = 'L'; out[3] = 'L'; out[4] = 0; return; }
    if (v > M17_ADDR_HASH0 && v <= M17_ADDR_HASHN) { out[n++] = '#'; v -= M17_ADDR_HASH0; }
    else if (v >= M17_ADDR_HASH0) v = 0;
    while (v) { out[n++] = al[v % 40u]; v /= 40u; }
    while (n && out[n - 1] == ' ') n--;               /* inner blanks stay ("M17-TST C"), trailing ones never come */
    out[n] = 0;
}
/* a station call for CONN / LSTN / PONG / DISC: encodable, not blank, not a placeholder, at least one digit and one
 * letter (a licensed call), not @ALL or a hash. 0 ok, -1 no */
static inline int m17_call_ok(const char *c)
{
    uint8_t a[6]; int dig = 0, let = 0, n = 0;
    if (!c[0] || c[0] == '@' || c[0] == '#' || m17_addr_encode(c, a)) return -1;
    for (; c[n]; n++) { if (c[n] >= '0' && c[n] <= '9') dig = 1; if ((c[n] | 32) >= 'a' && (c[n] | 32) <= 'z') let = 1; }
    static const char ph[] = "N0CALL";
    int same = n == 6; for (int i = 0; same && i < 6; i++) if ((c[i] >= 'a' ? c[i] - 32 : c[i]) != ph[i]) same = 0;
    return dig && let && !same ? 0 : -1;
}

/* ---------------------------------------------------------------- control packets */
#define M17K_NONE     0
#define M17K_ACKN     1      /* 4 bytes                                                                         */
#define M17K_NACK     2      /* 4 bytes                                                                         */
#define M17K_PING     3      /* 10 bytes: magic + the reflector's encoded designation                           */
#define M17K_DISC     4      /* 10 bytes: the reflector disconnects us                                          */
#define M17K_DISCACK  5      /* 4 bytes: our DISC is acknowledged                                               */
#define M17K_STREAM   6      /* 54 bytes, "M17 "                                                                */
#define M17K_PACKET   7      /* "M17P" packet mode (not used by HOTSPOT v1)                                     */
#define M17K_OTHER    8      /* another "M17x" magic (experiments: ignored)                                     */
#define M17K_BAD      9      /* a known magic with the wrong length, or nothing we know                         */

static inline int m17__is(const uint8_t *b, const char *m) { return b[0] == m[0] && b[1] == m[1] && b[2] == m[2] && b[3] == m[3]; }
static inline int m17_pkt_kind(const uint8_t *b, int n)
{
    if (n < 4) return M17K_BAD;
    if (m17__is(b, "ACKN")) return n == 4 ? M17K_ACKN : M17K_BAD;      /* the 37-byte form is reflector-to-reflector */
    if (m17__is(b, "NACK")) return n == 4 ? M17K_NACK : M17K_BAD;
    if (m17__is(b, "PING")) return n == 10 ? M17K_PING : M17K_BAD;
    if (m17__is(b, "DISC")) return n == 4 ? M17K_DISCACK : n == 10 ? M17K_DISC : M17K_BAD;
    if (m17__is(b, "M17 ")) return n == M17_STREAM_LEN ? M17K_STREAM : M17K_BAD;
    if (m17__is(b, "M17P")) return n >= 38 ? M17K_PACKET : M17K_BAD;
    if (b[0] == 'M' && b[1] == '1' && b[2] == '7') return M17K_OTHER;
    return M17K_BAD;
}
static inline int m17__ctl(uint8_t *o, const char *m, const uint8_t *call6)
{ for (int i = 0; i < 4; i++) o[i] = (uint8_t)m[i]; for (int i = 0; i < 6; i++) o[4 + i] = call6[i]; return 10; }
/* CONN (a regular client) or LSTN (listen-only): 11 bytes */
static inline int m17_pkt_conn(uint8_t *o, const uint8_t *call6, char module, int listen)
{ m17__ctl(o, listen ? "LSTN" : "CONN", call6); o[10] = (uint8_t)module; return 11; }
static inline int m17_pkt_pong(uint8_t *o, const uint8_t *call6) { return m17__ctl(o, "PONG", call6); }
static inline int m17_pkt_disc(uint8_t *o, const uint8_t *call6) { return m17__ctl(o, "DISC", call6); }

/* ---------------------------------------------------------------- the stream packet */
/* TYPE (Part I, LSF TYPE layout): byte 1 bit 0 packet / stream, bits 1-2 data type, 3-4 encryption type, 5-6
 * encryption subtype (or META type when not encrypted), bit 7 + byte 0 bits 0-2 the CAN, byte 0 bit 3 signed stream */
#define M17_DT_DATA   1
#define M17_DT_VOICE  2      /* Codec 2 3200, 16 bytes = two 20 ms frames                                       */
#define M17_DT_VD     3      /* voice + data: the first 8 bytes are Codec 2 1600                                */
#define M17_META_TEXT 0
#define M17_META_GNSS 1
#define M17_META_ECD  2      /* Extended Callsign Data: originator, reflector name                              */
struct m17_stream_pkt {
    uint16_t sid;
    uint8_t  lsd[M17_LSD_LEN];   /* DST 0-5, SRC 6-11, TYPE 12-13, META 14-27                                    */
    uint16_t fn;                 /* frame number; bit 15 = the last frame                                        */
    uint8_t  pay[16];
};
static inline int m17_type_stream(const uint8_t *lsd) { return lsd[13] & 1; }
static inline int m17_type_dt(const uint8_t *lsd)     { return (lsd[13] >> 1) & 3; }
static inline int m17_type_enc(const uint8_t *lsd)    { return (lsd[13] >> 3) & 3; }
static inline int m17_type_sub(const uint8_t *lsd)    { return (lsd[13] >> 5) & 3; }
static inline int m17_type_can(const uint8_t *lsd)    { return ((lsd[12] & 7) << 1) | (lsd[13] >> 7); }
static inline int m17_type_signed(const uint8_t *lsd) { return (lsd[12] >> 3) & 1; }
static inline uint16_t m17_type_make(int dt, int enc, int sub, int can)
{ return (uint16_t)(1u | (unsigned)(dt & 3) << 1 | (unsigned)(enc & 3) << 3 | (unsigned)(sub & 3) << 5 | (unsigned)(can & 15) << 7); }
/* 0 ok; -1 not a stream packet (length / magic); -2 CRC */
static inline int m17_stream_parse(const uint8_t *b, int n, struct m17_stream_pkt *p)
{
    if (n != M17_STREAM_LEN || !m17__is(b, "M17 ")) return -1;
    if (m17_crc16(b, M17_STREAM_LEN) != 0) return -2;
    p->sid = (uint16_t)(b[4] << 8 | b[5]);
    for (int i = 0; i < M17_LSD_LEN; i++) p->lsd[i] = b[6 + i];
    p->fn = (uint16_t)(b[34] << 8 | b[35]);
    for (int i = 0; i < 16; i++) p->pay[i] = b[36 + i];
    return 0;
}
static inline int m17_stream_build(const struct m17_stream_pkt *p, uint8_t *b)
{
    b[0] = 'M'; b[1] = '1'; b[2] = '7'; b[3] = ' '; b[4] = (uint8_t)(p->sid >> 8); b[5] = (uint8_t)p->sid;
    for (int i = 0; i < M17_LSD_LEN; i++) b[6 + i] = p->lsd[i];
    b[34] = (uint8_t)(p->fn >> 8); b[35] = (uint8_t)p->fn;
    for (int i = 0; i < 16; i++) b[36 + i] = p->pay[i];
    uint16_t c = m17_crc16(b, 52); b[52] = (uint8_t)(c >> 8); b[53] = (uint8_t)c;
    return M17_STREAM_LEN;
}

/* ---------------------------------------------------------------- the client link
 * Times in ms from the caller's clock (wraps fine: only differences are used). Every call may hand back one packet
 * to send (its length, 0 = nothing) in out (>= 11 bytes). The caller owns the socket: when ML_F_REOPEN is set in
 * flags after a call, it closes the socket and opens a new one before sending (a lost link may mean a new address).
 *
 *   IDLE --ml_start--> CONNECTING --ACKN--> LINKED --(30 s nothing)--> WAIT --(5 s)--> CONNECTING (reopen)
 *   CONNECTING: CONN / LSTN again every 2 s; 5 tries unanswered -> WAIT (10 s, 20, 40, 60 s ...) -> CONNECTING
 *   CONNECTING --NACK--> REFUSED (stays: the user asks again with ml_start)
 *   LINKED --DISC from the reflector--> WAIT 30 s (reflector maintenance) -> CONNECTING
 *   any --ml_stop--> CLOSING: DISC every 1 s until the 4-byte DISC comes back, at most 3 -> CLOSED
 * While LINKED: every PING is answered with a PONG, and a PONG goes out on our own timer when 10 s passed without
 * one. Stream packets count as traffic (the reflector's timer is reset by anything we send, ours by anything heard). */
enum { ML_IDLE, ML_CONNECTING, ML_LINKED, ML_WAIT, ML_REFUSED, ML_CLOSING, ML_CLOSED };
enum { ML_WHY_NONE, ML_WHY_NOANSWER, ML_WHY_NACK, ML_WHY_LOST, ML_WHY_REFLDISC, ML_WHY_USER, ML_WHY_NET };
#define ML_CONN_RETRY_MS  2000u
#define ML_CONN_TRIES     5
#define ML_DEAD_MS        30000u
#define ML_PONG_MS        10000u
#define ML_LOST_WAIT_MS   5000u
#define ML_DISC_WAIT_MS   30000u
#define ML_BACKOFF0_MS    10000u
#define ML_BACKOFF_MAX_MS 60000u
#define ML_CLOSE_RETRY_MS 1000u
#define ML_CLOSE_TRIES    3
#define ML_F_REOPEN       0x1u
struct m17_link {
    uint8_t  call6[6]; char module; uint8_t listen;
    uint8_t  st, why, tries, flags;
    uint32_t t_state, t_sent, t_rx, t_pong, backoff;
    uint32_t n_ping, n_links, n_lost, n_bad;
    uint8_t  refl6[6];                     /* the designation in the last PING (shown as the reflector's name)       */
};
static inline void ml__to(struct m17_link *l, int st, uint32_t now) { l->st = (uint8_t)st; l->t_state = now; l->tries = 0; }
static inline void ml_init(struct m17_link *l, const uint8_t *call6, char module, int listen)
{
    uint8_t *p = (uint8_t *)l; for (unsigned i = 0; i < sizeof *l; i++) p[i] = 0;
    for (int i = 0; i < 6; i++) l->call6[i] = call6[i];
    l->module = module; l->listen = (uint8_t)(listen != 0); l->backoff = ML_BACKOFF0_MS;
}
static inline int ml__conn(struct m17_link *l, uint32_t now, uint8_t *out)
{ l->tries++; l->t_sent = now; return m17_pkt_conn(out, l->call6, l->module, l->listen); }
/* start (or start again after REFUSED / CLOSED / IDLE) */
static inline int ml_start(struct m17_link *l, uint32_t now, uint8_t *out)
{ ml__to(l, ML_CONNECTING, now); l->why = ML_WHY_NONE; l->backoff = ML_BACKOFF0_MS; l->flags |= ML_F_REOPEN; return ml__conn(l, now, out); }
/* a datagram from the reflector (the runtime has already dropped any other address). *kind = M17K_* */
static inline int ml_rx(struct m17_link *l, uint32_t now, const uint8_t *b, int n, uint8_t *out, int *kind)
{
    int k = m17_pkt_kind(b, n); *kind = k;
    if (k == M17K_BAD) { l->n_bad++; return 0; }
    switch (l->st) {
    case ML_CONNECTING:
        if (k == M17K_ACKN) { ml__to(l, ML_LINKED, now); l->t_rx = l->t_pong = now; l->n_links++; l->backoff = ML_BACKOFF0_MS; return 0; }
        if (k == M17K_NACK) { ml__to(l, ML_REFUSED, now); l->why = ML_WHY_NACK; return 0; }
        if (k == M17K_PING) {                 /* a PING before the ACKN (lost ACKN): the reflector has us: linked   */
            ml__to(l, ML_LINKED, now); l->t_rx = now; l->n_links++; l->n_ping++;
            for (int i = 0; i < 6; i++) l->refl6[i] = b[4 + i];
            l->t_pong = now; return m17_pkt_pong(out, l->call6);
        }
        return 0;
    case ML_LINKED:
        l->t_rx = now;
        if (k == M17K_PING) { l->n_ping++; for (int i = 0; i < 6; i++) l->refl6[i] = b[4 + i]; l->t_pong = now; return m17_pkt_pong(out, l->call6); }
        if (k == M17K_DISC) { ml__to(l, ML_WAIT, now); l->why = ML_WHY_REFLDISC; l->backoff = ML_DISC_WAIT_MS; l->n_lost++; return 0; }
        if (k == M17K_NACK) { ml__to(l, ML_REFUSED, now); l->why = ML_WHY_NACK; return 0; }
        return 0;
    case ML_CLOSING:
        if (k == M17K_DISCACK || k == M17K_DISC) ml__to(l, ML_CLOSED, now);
        return 0;
    default:
        return 0;                             /* WAIT, REFUSED, IDLE, CLOSED: late packets of the old link            */
    }
}
static inline int ml_tick(struct m17_link *l, uint32_t now, uint8_t *out)
{
    uint32_t in_st = now - l->t_state;
    switch (l->st) {
    case ML_CONNECTING:
        if (now - l->t_sent < ML_CONN_RETRY_MS) return 0;
        if (l->tries < ML_CONN_TRIES) return ml__conn(l, now, out);
        ml__to(l, ML_WAIT, now); l->why = ML_WHY_NOANSWER;
        return 0;
    case ML_LINKED:
        if (now - l->t_rx >= ML_DEAD_MS) { ml__to(l, ML_WAIT, now); l->why = ML_WHY_LOST; l->backoff = ML_LOST_WAIT_MS; l->n_lost++; return 0; }
        if (now - l->t_pong >= ML_PONG_MS) { l->t_pong = now; return m17_pkt_pong(out, l->call6); }
        return 0;
    case ML_WAIT:
        if (in_st < l->backoff) return 0;
        {   uint32_t next = l->why == ML_WHY_NOANSWER ? l->backoff * 2u : ML_BACKOFF0_MS;
            if (l->why == ML_WHY_NOANSWER && next > ML_BACKOFF_MAX_MS) next = ML_BACKOFF_MAX_MS;
            ml__to(l, ML_CONNECTING, now); l->flags |= ML_F_REOPEN;
            int r = ml__conn(l, now, out);
            l->backoff = l->why == ML_WHY_NOANSWER ? next : ML_BACKOFF0_MS;   /* next wait if this round fails too   */
            return r; }
    case ML_CLOSING:
        if (now - l->t_sent < ML_CLOSE_RETRY_MS) return 0;
        if (l->tries >= ML_CLOSE_TRIES) { ml__to(l, ML_CLOSED, now); return 0; }
        l->tries++; l->t_sent = now; return m17_pkt_disc(out, l->call6);
    default:
        return 0;
    }
}
/* disconnect (app end): a DISC now when a link is up or being made; then ml_tick resends until acknowledged */
static inline int ml_stop(struct m17_link *l, uint32_t now, uint8_t *out)
{
    if (l->st != ML_LINKED && l->st != ML_CONNECTING) { ml__to(l, ML_CLOSED, now); l->why = ML_WHY_USER; return 0; }
    ml__to(l, ML_CLOSING, now); l->why = ML_WHY_USER; l->tries = 1; l->t_sent = now;
    return m17_pkt_disc(out, l->call6);
}
/* the socket failed (no WLAN, DNS, send error): wait and try again like a lost link */
static inline void ml_net_down(struct m17_link *l, uint32_t now)
{
    if (l->st == ML_CLOSING) { ml__to(l, ML_CLOSED, now); return; }
    if (l->st == ML_REFUSED || l->st == ML_CLOSED || l->st == ML_IDLE) return;
    ml__to(l, ML_WAIT, now); l->why = ML_WHY_NET; l->backoff = ML_BACKOFF0_MS;
}
static inline const char *ml_state_name(int st)
{
    static const char *const N[] = { "IDLE", "CONNECTING", "LINKED", "WAITING", "REFUSED", "CLOSING", "CLOSED" };
    return st >= 0 && st <= ML_CLOSED ? N[st] : "?";
}
#endif
