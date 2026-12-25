/* mqtt311.h - the MQTT 3.1.1 packets of a small publish-only client (DTMF.APP v1.1) and the one-shot session that
 * sends one message: CONNECT, CONNACK, PUBLISH (QoS 0), PINGREQ / PINGRESP, DISCONNECT. Header-only, freestanding.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code, written from "MQTT Version 3.1.1", OASIS Standard, 29 October 2014 (plus Errata 01, 2015): fixed header
 * and Remaining Length (2.2, 2.2.3), UTF-8 strings with a 2-byte length (1.5.3), CONNECT (3.1: protocol name "MQTT",
 * level 4, connect flags, keep alive, client identifier, user name, password), CONNACK (3.2, return codes 0-5),
 * PUBLISH (3.3: QoS 0 has no packet identifier, topic names carry no wildcards, 4.7), PINGREQ / PINGRESP (3.12, 3.13),
 * DISCONNECT (3.14). No other client's code was read.
 * No TLS: B-ICAT's network service has none (bicat/runtime/net.c), so user name and password cross the LAN in the
 * clear. Use a broker on the home LAN (port 1883), never one on the internet.
 *
 * The session (mq_publish_once): one TCP connection per command, no session kept (clean session 1):
 *   CONNECT -> CONNACK 0 -> PUBLISH -> PINGREQ -> PINGRESP -> DISCONNECT -> close.
 * QoS 0 has no acknowledgement; the PINGRESP after the PUBLISH says the broker has read the PUBLISH (it handles a
 * connection's packets in order), not that any subscriber got it. The keep alive goes in CONNECT (seconds; the broker
 * may drop us after 1.5 x that without a packet), and the session never lasts that long.
 *   mq_connect(o, max, id, user, pass, keepalive)   bytes or MQ_E_ARG (an identifier the spec does not promise, a password
 *                                                  without a user name, a string over 65535 bytes, no room)
 *   mq_publish(o, max, topic, payload, plen, retain)  bytes or MQ_E_ARG (empty topic, + or #, NUL, no room)
 *   mq_connack(b, n)                               0 accepted, 1-5 the broker's refusal, MQ_E_MORE, MQ_E_PROTO
 *   mq_client_id(o, call)                          "BICATDTMF" + the call's letters and digits (at most 23 characters) */
#ifndef APP_MQTT311_H
#define APP_MQTT311_H
#include <stdint.h>
#define MQ_FN static __attribute__((unused))

#define MQ_E_ARG   (-1)
#define MQ_E_MORE  (-2)
#define MQ_E_PROTO (-3)
#define MQ_CONNECT    0x10
#define MQ_CONNACK    0x20
#define MQ_PUBLISH    0x30
#define MQ_PINGREQ    0xc0
#define MQ_PINGRESP   0xd0
#define MQ_DISCONNECT 0xe0

MQ_FN int mq__len(const char *s) { int n = 0; if (s) while (s[n]) n++; return n; }
/* Remaining Length (2.2.3): 7 bits per byte, low first, bit 7 = more; at most 4 bytes (268,435,455) */
MQ_FN int mq__rl(uint8_t *o, uint32_t v)
{
    int n = 0;
    do { uint8_t b = (uint8_t)(v & 127u); v >>= 7; if (v) b |= 128u; o[n++] = b; } while (v && n < 4);
    return v ? -1 : n;
}
MQ_FN int mq__str(uint8_t *o, int at, int max, const char *s, int n)      /* 2-byte length + bytes (1.5.3)         */
{
    if (n > 65535 || at + 2 + n > max) return -1;
    o[at] = (uint8_t)(n >> 8); o[at + 1] = (uint8_t)n;
    for (int i = 0; i < n; i++) o[at + 2 + i] = (uint8_t)s[i];
    return at + 2 + n;
}
/* fixed header + Remaining Length in front of a body built at o + 5: moves the body down; total bytes */
MQ_FN int mq__frame(uint8_t *o, uint8_t type, int body)
{
    uint8_t h[5]; h[0] = type; int k = mq__rl(h + 1, (uint32_t)body); if (k < 0) return -1;
    int hl = 1 + k;
    for (int i = 0; i < body; i++) o[hl + i] = o[5 + i];
    for (int i = 0; i < hl; i++) o[i] = h[i];
    return hl + body;
}
MQ_FN void mq_client_id(char *o, const char *call)
{
    const char *p = "BICATDTMF"; int n = 0; while (*p) o[n++] = *p++;
    for (; call && *call && n < 23; call++) { char c = *call; if (c >= 'a' && c <= 'z') c = (char)(c - 32); if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) o[n++] = c; }
    o[n] = 0;
}
MQ_FN int mq_connect(uint8_t *o, int max, const char *id, const char *user, const char *pass, uint16_t keepalive)
{
    int il = mq__len(id), ul = mq__len(user), pl = mq__len(pass);
    if (il < 1 || il > 23) return MQ_E_ARG;                   /* 3.1.3.1: 1-23 of 0-9 a-z A-Z, the servers must take */
    for (int i = 0; i < il; i++) { char c = id[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return MQ_E_ARG; }
    if (pl && !ul) return MQ_E_ARG;                           /* 3.1.2.9: no password without a user name          */
    if (max < 16) return MQ_E_ARG;
    int a = 5;
    a = mq__str(o, a, max, "MQTT", 4); if (a < 0) return MQ_E_ARG;   /* protocol name (3.1.2.1)                     */
    if (a + 4 > max) return MQ_E_ARG;
    o[a++] = 4;                                               /* protocol level 4 = 3.1.1 (3.1.2.2)                */
    o[a++] = (uint8_t)((ul ? 0x80 : 0) | (pl ? 0x40 : 0) | 0x02);   /* user, password, clean session; no will; bit 0 0 */
    o[a++] = (uint8_t)(keepalive >> 8); o[a++] = (uint8_t)keepalive;
    a = mq__str(o, a, max, id, il); if (a < 0) return MQ_E_ARG;
    if (ul) { a = mq__str(o, a, max, user, ul); if (a < 0) return MQ_E_ARG; }
    if (pl) { a = mq__str(o, a, max, pass, pl); if (a < 0) return MQ_E_ARG; }
    int n = mq__frame(o, MQ_CONNECT, a - 5); return n < 0 ? MQ_E_ARG : n;
}
/* a topic name a client may publish to (1.5.3, 4.7.1, 4.7.3): not empty, no wildcards, no NUL, no control bytes */
MQ_FN int mq_topic_ok(const char *t)
{
    int n = mq__len(t); if (n < 1 || n > 65535) return 0;
    for (int i = 0; i < n; i++) { uint8_t c = (uint8_t)t[i]; if (c == '+' || c == '#' || c < 0x20 || c == 0x7f) return 0; }
    return 1;
}
MQ_FN int mq_publish(uint8_t *o, int max, const char *topic, const uint8_t *pay, int plen, int retain)
{
    if (!mq_topic_ok(topic) || plen < 0) return MQ_E_ARG;
    int a = mq__str(o, 5, max, topic, mq__len(topic)); if (a < 0 || a + plen > max) return MQ_E_ARG;
    for (int i = 0; i < plen; i++) o[a + i] = pay[i];         /* QoS 0: no packet identifier (3.3.2.2)             */
    int n = mq__frame(o, (uint8_t)(MQ_PUBLISH | (retain ? 1 : 0)), a + plen - 5); return n < 0 ? MQ_E_ARG : n;
}
MQ_FN int mq_connack(const uint8_t *b, int n)
{
    if (n < 1) return MQ_E_MORE;
    if (b[0] != MQ_CONNACK) return MQ_E_PROTO;
    if (n < 4) return MQ_E_MORE;
    if (b[1] != 2 || (b[2] & 0xfe)) return MQ_E_PROTO;       /* length 2; acknowledge flags: only session present  */
    if (b[3] > 5) return MQ_E_PROTO;
    return b[3];
}
static const char *const MQ_REFUSED[6] = { "accepted", "MQTT: refused, protocol version", "MQTT: refused, client id",
                                           "MQTT: broker unavailable", "MQTT: bad user or password", "MQTT: not authorised" };

/* ---------------------------------------------------------------- the one-shot session over a TCP client */
struct mq_net {
    int (*open)(const char *host, uint32_t port, uint32_t flags, uint32_t tmo);
    int (*send)(int h, const void *b, uint32_t n, uint32_t tmo);
    int (*recv)(int h, void *b, uint32_t n, uint32_t tmo);   /* bytes, 0 closed, < 0 error; MQ_NET_TIMEOUT = nothing yet */
    int (*close)(int h);
    uint32_t (*ticks)(void);
    int (*stop)(void);
    int timeout_code;                                         /* the recv code for "nothing yet" (ICAP_E_TIMEOUT)    */
};
enum { MQ_OK = 0, MQ_R_NET = -10, MQ_R_REFUSED = -11, MQ_R_PROTO = -12, MQ_R_TIMEOUT = -13, MQ_R_ARG = -14, MQ_R_CLOSED = -15 };
struct mq_job {
    const char *host; uint16_t port; const char *id, *user, *pass; uint16_t keepalive;
    const char *topic; const uint8_t *pay; int plen, retain; uint32_t tmo_ms;
    int refused, neterr;                                      /* out: CONNACK code, the network error             */
};
/* read exactly n bytes of a packet (or time out) */
MQ_FN int mq__read(const struct mq_net *x, int h, uint8_t *b, int n, uint32_t t0, uint32_t tmo, int *err)
{
    int got = 0;
    while (got < n) {
        if (x->stop && x->stop()) return MQ_R_TIMEOUT;
        if (x->ticks() - t0 >= tmo) return MQ_R_TIMEOUT;
        int r = x->recv(h, b + got, (uint32_t)(n - got), 300);
        if (r == x->timeout_code) continue;
        if (r == 0) return MQ_R_CLOSED;
        if (r < 0) { *err = r; return MQ_R_NET; }
        got += r;
    }
    return 0;
}
MQ_FN int mq_publish_once(const struct mq_net *x, struct mq_job *j, uint8_t *buf, int max)
{
    j->refused = 0; j->neterr = 0;
    int cn = mq_connect(buf, max, j->id, j->user, j->pass, j->keepalive);
    if (cn < 0 || !mq_topic_ok(j->topic)) return MQ_R_ARG;
    uint32_t t0 = x->ticks();
    int h = x->open(j->host, j->port, 0, j->tmo_ms);
    if (h < 0) { j->neterr = h; return MQ_R_NET; }
    int r = x->send(h, buf, (uint32_t)cn, j->tmo_ms), res = MQ_OK;
    if (r < 0) { j->neterr = r; res = MQ_R_NET; goto out; }
    uint8_t a[4];
    if ((r = mq__read(x, h, a, 4, t0, j->tmo_ms, &j->neterr)) != 0) { res = r; goto out; }
    r = mq_connack(a, 4);
    if (r < 0) { res = MQ_R_PROTO; goto out; }
    if (r > 0) { j->refused = r; res = MQ_R_REFUSED; goto out; }   /* the broker closes the connection after it      */
    int pn = mq_publish(buf, max, j->topic, j->pay, j->plen, j->retain);
    if (pn < 0) { res = MQ_R_ARG; goto out; }
    if (pn + 2 > max) { res = MQ_R_ARG; goto out; }
    buf[pn] = MQ_PINGREQ; buf[pn + 1] = 0;                        /* one send: PUBLISH then PINGREQ               */
    if ((r = x->send(h, buf, (uint32_t)pn + 2u, j->tmo_ms)) < 0) { j->neterr = r; res = MQ_R_NET; goto out; }
    if ((r = mq__read(x, h, a, 2, t0, j->tmo_ms, &j->neterr)) != 0) { res = r; goto out; }
    if (a[0] != MQ_PINGRESP || a[1] != 0) { res = MQ_R_PROTO; goto out; }
    a[0] = MQ_DISCONNECT; a[1] = 0; x->send(h, a, 2, j->tmo_ms);  /* 3.14: then the client closes                     */
out:
    x->close(h);
    return res;
}
#endif
