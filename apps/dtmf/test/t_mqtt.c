/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of DTMF.APP v1.1's MQTT pieces: apps/common/mqtt311.h byte by byte against the structure of OASIS MQTT
 * 3.1.1 (the Remaining Length table 2.4, CONNECT 3.1, CONNACK 3.2, PUBLISH 3.3, PINGREQ 3.12, DISCONNECT 3.14), the
 * refusals, the one-shot session against a scripted in-memory broker (CONNACK refusals, a missing PINGRESP, a closed
 * connection, a broker that answers HTTP), and dtmf.h's mqtt= / retain= action lines, the DTMF.CFG text keys
 * (dt_cfg_str), dt_hostport and secret.h's sc_line (line 2 of DTMF.KEY).
 *   cc -O1 -Wall -o t_mqtt t_mqtt.c && ./t_mqtt          (exit 1 on a failure) */
#include <stdio.h>
#include <string.h>
#include "../../common/dtmf.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int same(const uint8_t *a, int n, const char *hex)
{
    uint8_t w[512]; int m = 0;
    for (const char *p = hex; *p; ) { if (*p == ' ') { p++; continue; } unsigned v; sscanf(p, "%2x", &v); w[m++] = (uint8_t)v; p += 2; }
    if (m != n || memcmp(a, w, (size_t)n)) { printf("  got  "); for (int i = 0; i < n; i++) printf("%02x ", a[i]); printf("\n  want %s\n", hex); return 0; }
    return 1;
}

static void t_rl(void)
{
    static const struct { uint32_t v; const char *hex; } T[8] = {      /* the standard's Table 2.4 limits         */
        { 0, "00" }, { 127, "7f" }, { 128, "80 01" }, { 16383, "ff 7f" }, { 16384, "80 80 01" },
        { 2097151, "ff ff 7f" }, { 2097152, "80 80 80 01" }, { 268435455, "ff ff ff 7f" } };
    for (int i = 0; i < 8; i++) { uint8_t o[5]; int n = mq__rl(o, T[i].v); CHECK(n > 0 && same(o, n, T[i].hex), "Remaining Length %u", T[i].v); }
    uint8_t o[5]; CHECK(mq__rl(o, 268435456u) < 0, "268,435,456 does not fit 4 bytes");
}
static void t_connect(void)
{
    uint8_t o[256]; int n;
    /* id "BICATDTMFN0TEST", user "radio", password "pw", keep alive 60: flags 0xC2 (user, password, clean) */
    n = mq_connect(o, sizeof o, "BICATDTMFN0TEST", "radio", "pw", 60);
    CHECK(same(o, n, "10 26  00 04 4d 51 54 54  04  c2  00 3c  00 0f 42 49 43 41 54 44 54 4d 46 4e 30 54 45 53 54  00 05 72 61 64 69 6f  00 02 70 77"),
          "CONNECT with user and password");
    n = mq_connect(o, sizeof o, "BICATDTMF", 0, 0, 255);
    CHECK(same(o, n, "10 15 00 04 4d 51 54 54 04 02 00 ff 00 09 42 49 43 41 54 44 54 4d 46"), "CONNECT, no user: flags 0x02 (clean session only)");
    n = mq_connect(o, sizeof o, "BICATDTMF", "radio", 0, 10);
    CHECK(n > 0 && o[9] == 0x82, "user without a password: flags 0x82");
    CHECK(mq_connect(o, sizeof o, "BICATDTMF", 0, "pw", 60) == MQ_E_ARG, "password without a user name refused (3.1.2.9)");
    CHECK(mq_connect(o, sizeof o, "", 0, 0, 60) == MQ_E_ARG, "empty client id refused (we always send one)");
    CHECK(mq_connect(o, sizeof o, "BICAT-DTMF", 0, 0, 60) == MQ_E_ARG, "'-' in the client id refused (3.1.3.1 set)");
    CHECK(mq_connect(o, sizeof o, "A23456789012345678901234", 0, 0, 60) == MQ_E_ARG, "24-character client id refused");
    CHECK(mq_connect(o, 20, "BICATDTMFN0TEST", "radio", "pw", 60) == MQ_E_ARG, "no room: refused, nothing past the buffer");
    char id[24]; mq_client_id(id, "n0test/p"); CHECK(!strcmp(id, "BICATDTMFN0TESTP"), "client id from the call: %s", id);
    mq_client_id(id, "N0TESTLONGCALL123456"); CHECK(strlen(id) == 23, "client id at most 23");
    mq_client_id(id, ""); CHECK(!strcmp(id, "BICATDTMF"), "no call: BICATDTMF");
}
static void t_publish(void)
{
    uint8_t o[512]; int n;
    n = mq_publish(o, sizeof o, "home/porch/set", (const uint8_t *)"OFF", 3, 0);
    CHECK(same(o, n, "30 13 00 0e 68 6f 6d 65 2f 70 6f 72 63 68 2f 73 65 74 4f 46 46"), "PUBLISH QoS 0, no packet id");
    n = mq_publish(o, sizeof o, "a", (const uint8_t *)"", 0, 1);
    CHECK(same(o, n, "31 03 00 01 61"), "PUBLISH retain, empty payload");
    static uint8_t big[300]; memset(big, 'x', sizeof big);
    n = mq_publish(o, sizeof o, "t", big, 200, 0);
    CHECK(n == 206 && o[0] == 0x30 && o[1] == 0xcb && o[2] == 0x01 && o[3] == 0 && o[4] == 1 && o[5] == 't', "203-byte body: 2-byte Remaining Length (cb 01)");
    CHECK(mq_publish(o, sizeof o, "home/+/set", big, 1, 0) == MQ_E_ARG, "+ refused");
    CHECK(mq_publish(o, sizeof o, "home/#", big, 1, 0) == MQ_E_ARG, "# refused");
    CHECK(mq_publish(o, sizeof o, "", big, 1, 0) == MQ_E_ARG, "empty topic refused");
    CHECK(mq_publish(o, 50, "t", big, 300, 0) == MQ_E_ARG, "no room refused");
    uint8_t ca[4] = { 0x20, 0x02, 0x00, 0x00 };
    CHECK(mq_connack(ca, 4) == 0, "CONNACK accepted"); ca[3] = 5; CHECK(mq_connack(ca, 4) == 5, "CONNACK 5 not authorised");
    ca[3] = 6; CHECK(mq_connack(ca, 4) == MQ_E_PROTO, "return code 6 is not 3.1.1");
    ca[2] = 1; ca[3] = 0; CHECK(mq_connack(ca, 4) == 0, "session present flag allowed"); ca[2] = 2; CHECK(mq_connack(ca, 4) == MQ_E_PROTO, "other ack flags refused");
    CHECK(mq_connack(ca, 2) == MQ_E_MORE, "short: more"); ca[0] = 'H'; CHECK(mq_connack(ca, 4) == MQ_E_PROTO, "HTTP is not CONNACK");
}
/* ---------------------------------------------------------------- the session against a scripted broker */
static uint8_t sent[1024]; static int nsent, closed, opened; static const uint8_t *answer; static int nans, apos; static uint32_t clk;
static int f_open(const char *h, uint32_t p, uint32_t f, uint32_t t) { (void)h; (void)f; (void)t; opened = (int)p; return p == 1 ? -4 : 0; }
static int f_send(int h, const void *b, uint32_t n, uint32_t t) { (void)h; (void)t; memcpy(sent + nsent, b, n); nsent += (int)n; return (int)n; }
static int f_recv(int h, void *b, uint32_t n, uint32_t t) { (void)h; if (apos >= nans) { clk += t; return nans < 0 ? 0 : -5; } uint32_t k = 1; (void)n; ((uint8_t *)b)[0] = answer[apos++]; return (int)k; }
static int f_close(int h) { (void)h; closed++; return 0; }
static uint32_t f_ticks(void) { return clk; }
static const struct mq_net FN = { f_open, f_send, f_recv, f_close, f_ticks, 0, -5 };
static int session(const uint8_t *ans, int n, struct mq_job *j)
{
    static uint8_t buf[256]; nsent = closed = 0; answer = ans; nans = n; apos = 0; clk = 0;
    return mq_publish_once(&FN, j, buf, sizeof buf);
}
static void t_session(void)
{
    struct mq_job j = { "broker", 1883, "BICATDTMFN0TEST", "radio", "pw", 60, "home/porch/set", (const uint8_t *)"OFF", 3, 0, 5000, 0, 0 };
    static const uint8_t ok[6] = { 0x20, 2, 0, 0, 0xd0, 0 };
    int r = session(ok, 6, &j);
    CHECK(r == MQ_OK && closed == 1 && opened == 1883, "accepted: MQ_OK, closed once (r %d)", r);
    CHECK(nsent == 40 + 21 + 2 + 2 && sent[0] == 0x10 && sent[40] == 0x30 && sent[61] == 0xc0 && sent[62] == 0 && sent[63] == 0xe0 && sent[64] == 0,
          "CONNECT, PUBLISH, PINGREQ, DISCONNECT in that order (%d bytes)", nsent);
    static const uint8_t no[4] = { 0x20, 2, 0, 4 };
    r = session(no, 4, &j); CHECK(r == MQ_R_REFUSED && j.refused == 4 && nsent == 40 && closed == 1, "CONNACK 4: refused, nothing published (%d)", r);
    CHECK(!strcmp(MQ_REFUSED[j.refused], "MQTT: bad user or password"), "refusal text");
    r = session(ok, 4, &j); CHECK(r == MQ_R_TIMEOUT && closed == 1 && nsent == 63, "no PINGRESP: timeout after the PUBLISH (r %d, %d bytes)", r, nsent);
    static const uint8_t http[8] = { 'H', 'T', 'T', 'P', '/', '1', '.', '1' };
    r = session(http, 8, &j); CHECK(r == MQ_R_PROTO && nsent == 40, "an HTTP server: not MQTT, nothing published");
    r = session(ok, -1, &j); CHECK(r == MQ_R_CLOSED, "broker closes at once: closed");
    j.port = 1; r = session(ok, 6, &j); CHECK(r == MQ_R_NET && j.neterr == -4 && closed == 0, "connect fails: the network's error, no close");
    j.port = 1883; j.topic = "home/#"; r = session(ok, 6, &j); CHECK(r == MQ_R_ARG && nsent == 0, "a wildcard topic: nothing sent at all");
    j.topic = "t"; j.user = 0; r = session(ok, 6, &j); CHECK(r == MQ_R_ARG && nsent == 0, "password without user: nothing sent");
}
/* ---------------------------------------------------------------- dtmf.h, secret.h */
static void t_dtmf_lines(void)
{
    struct dt_act a;
    CHECK(dt_parse_act("code=20 name=Porch light off mqtt=home/porch/set OFF", &a) == 0 && a.post == DT_MQTT && !strcmp(a.url, "home/porch/set") && !strcmp(a.body, "OFF") && !a.retain && !strcmp(a.name, "Porch light off"), "mqtt= line");
    CHECK(dt_parse_act("code=21 mqtt=home/porch/set {\"on\": true} retain=1 name=Porch on", &a) == 0 && !strcmp(a.body, "{\"on\": true}") && a.retain == 1 && !strcmp(a.name, "Porch on"), "payload with blanks, retain=1, name after");
    CHECK(dt_parse_act("code=22 mqtt=status/ping", &a) == 0 && !strcmp(a.url, "status/ping") && !a.body[0] && !strcmp(a.name, "22"), "empty payload; name = code");
    CHECK(dt_parse_act("code=23 mqtt=home/+/set ON", &a) == DT_E_TOPIC, "+ in the topic refused");
    CHECK(dt_parse_act("code=24 mqtt=a/b ON http=http://x/y", &a) == -1, "mqtt= and http= together refused");
    CHECK(dt_parse_act("code=25 mqtt=a/b ON body=x", &a) == -1, "body= with mqtt= refused");
    CHECK(dt_parse_act("code=26 mqtt=a/b ON retain=2", &a) == -1, "retain=2 refused");
    CHECK(dt_parse_act("code=27 http=http://x/y retain=1", &a) == -1, "retain= with http= refused");
    CHECK(dt_parse_act("code=28 http=POST http://x:8123/api/webhook/a", &a) == 0 && a.post == 1, "an http= line still works");
    struct dt_rules r; char t[40];
    dt_rules_init(&r, "# DTMF\r\nmqtt=broker.lan:1884\r\nmqttuser=radio  \r\nmqttka=90\r\nmqtt=second:1\r\n");
    CHECK(!strcmp(r.mq_host, "broker.lan:1884") && !strcmp(r.mq_user, "radio") && r.c.ka_s == 90, "text keys (first line counts, blanks dropped): %s %s %u", r.mq_host, r.mq_user, r.c.ka_s);
    dt_rules_init(&r, "mqttka=5\nmqttuser=abcdefghijklmnopqrstuvwxyz\n");
    CHECK(r.c.ka_s == 60 && !r.mq_user[0] && !r.mq_host[0], "keep alive below 10 -> 60; a user name over 23 dropped");
    dt_rules_init(&r, 0); CHECK(r.c.ka_s == 60 && !r.mq_host[0], "no file: defaults, no broker");
    uint16_t pt; CHECK(dt_hostport("broker.lan", t, sizeof t, &pt) == 0 && pt == 1883, "host alone: port 1883");
    CHECK(dt_hostport("192.0.2.5:1884", t, sizeof t, &pt) == 0 && pt == 1884 && !strcmp(t, "192.0.2.5"), "host:port");
    CHECK(dt_hostport("x:0", t, sizeof t, &pt) < 0 && dt_hostport("x:65536", t, sizeof t, &pt) < 0 && dt_hostport(":1", t, sizeof t, &pt) < 0 && dt_hostport("a b:1", t, sizeof t, &pt) < 0, "bad host:port refused");
    char pw[64];
    CHECK(sc_line("1234\r\nsecret pass\r\n", 2, pw, sizeof pw) == 11 && !strcmp(pw, "secret pass"), "DTMF.KEY line 2");
    CHECK(sc_line("1234\n", 2, pw, sizeof pw) < 0 && !pw[0], "no line 2");
    CHECK(sc_line("1234\r\n\r\n", 2, pw, sizeof pw) < 0, "empty line 2");
    CHECK(sc_line("1234\nabcdefgh\n", 2, pw, 5) < 0 && !pw[0], "too long: refused, not cut");
    CHECK(sc_line("1234", 1, pw, sizeof pw) == 4, "line 1 without an end");
}
int main(void)
{
    t_rl(); t_connect(); t_publish(); t_session(); t_dtmf_lines();
    printf("t_mqtt: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
