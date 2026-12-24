/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Host test of DTMF.APP's parts: the detector (apps/common/dtmf.h), the *PIN CODE # rules with lockout, the action
 * lines of DTMF.TXT, the HTTP request builder and status parser (apps/common/httpmsg.h), the PIN compare
 * (apps/common/secret.h). Own code. Test signals follow ITU-T Q.23 (frequencies, +-1.8 % tolerance) and Q.24
 * (timing, twist); the detector's limits are its own (8 dB twist both ways, research/feat8/dtmf_goertzel.c).
 *   cc -O2 -Wall -o t_dtmf t_dtmf.c -lm && ./t_dtmf        (exit 0 = all pass) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/dtmf.h"
#include "../../common/httpmsg.h"
#include "../../common/secret.h"

#define FS 8000
static const float FR[8] = { 697, 770, 852, 941, 1209, 1336, 1477, 1633 };
static const char KEYS[4][4] = { { '1', '2', '3', 'A' }, { '4', '5', '6', 'B' }, { '7', '8', '9', 'C' }, { '*', '0', '#', 'D' } };
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static float gauss(void) { float u = (rand() + 1.f) / (RAND_MAX + 2.f), v = (rand() + 1.f) / (RAND_MAX + 2.f); return sqrtf(-2.f * logf(u)) * cosf(2.f * (float)M_PI * v); }
static int16_t clip(float v) { v *= 32767.f; return (int16_t)(v > 32767.f ? 32767 : v < -32768.f ? -32768 : v); }

/* a key sequence as 16-bit audio: tone and gap ms, amplitude of the row tone (full scale 1.0), twist = column / row
 * in dB, noise sigma, relative frequency offset; 200 ms of silence (+ noise) before and after */
static int render(int16_t *y, const char *s, int ton, int gap, float a, float twist_db, float sig, float fo)
{
    int n = 0; float ac = a * powf(10.f, twist_db / 20.f);
    for (int i = 0; i < FS / 5; i++) y[n++] = clip(sig * gauss());
    for (; *s; s++) {
        int r = -1, c = -1;
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) if (KEYS[i][j] == *s) { r = i; c = j; }
        for (int i = 0; i < ton * FS / 1000; i++, n++)
            y[n] = clip(a * sinf(2.f * (float)M_PI * FR[r] * (1 + fo) * n / FS) + ac * sinf(2.f * (float)M_PI * FR[4 + c] * (1 + fo) * n / FS) + sig * gauss());
        for (int i = 0; i < gap * FS / 1000; i++) y[n++] = clip(sig * gauss());
    }
    for (int i = 0; i < FS / 5; i++) y[n++] = clip(sig * gauss());
    return n;
}
/* the detector over a signal fed in uneven pieces (as the audio ring delivers them) */
static void decode(const int16_t *y, int n, char *got, int max)
{
    struct dt_det d; dt_init(&d); int g = 0, i = 0, step = 37;
    while (i < n) { int k = n - i < step ? n - i : step; char o[8]; int m = dt_feed(&d, y + i, k, o, 8);
                    for (int j = 0; j < m && g < max - 1; j++) got[g++] = o[j];
                    i += k; step = step == 37 ? 512 : step == 512 ? 160 : 37; }
    got[g] = 0;
}
static int16_t Y[FS * 40];

static void test_detector(void)
{
    char got[64]; const char *seq = "*1234567#";
    struct { const char *name; int ton, gap; float a, tw, sig, fo; int ok; } T[] = {
        { "clean 70/70 ms", 70, 70, 0.3f, 0, 0.0f, 0, 1 },
        { "SNR 20 dB per tone", 70, 70, 0.3f, 0, 0.3f / 1.414f / 10.f, 0, 1 },
        { "SNR 10 dB", 70, 70, 0.3f, 0, 0.3f / 1.414f / 3.16f, 0, 1 },
        { "SNR 6 dB", 70, 70, 0.3f, 0, 0.3f / 1.414f / 2.0f, 0, 1 },
        { "twist +4 dB (columns high)", 70, 70, 0.2f, 4, 0.01f, 0, 1 },
        { "twist +7 dB", 70, 70, 0.15f, 7, 0.01f, 0, 1 },
        { "twist -3 dB (rows high)", 70, 70, 0.3f, -3, 0.01f, 0, 1 },
        { "twist -7 dB", 70, 70, 0.3f, -7, 0.01f, 0, 1 },
        { "twist -11 dB refused", 70, 70, 0.3f, -11, 0.01f, 0, 0 },
        { "twist +11 dB refused", 70, 70, 0.08f, 11, 0.01f, 0, 0 },
        { "45/45 ms (Q.24 minimum)", 45, 45, 0.3f, 0, 0.01f, 0, 1 },
        { "20 ms tones refused", 20, 60, 0.3f, 0, 0.01f, 0, 0 },
        { "offset +1.5 %", 70, 70, 0.3f, 0, 0.01f, 0.015f, 1 },
        { "offset -1.5 %", 70, 70, 0.3f, 0, 0.01f, -0.015f, 1 },
        { "offset +3.5 % refused", 70, 70, 0.3f, 0, 0.01f, 0.035f, 0 },
        { "offset -3.5 % refused", 70, 70, 0.3f, 0, 0.01f, -0.035f, 0 },
        { "level -40 dBFS", 70, 70, 0.007f, 0, 0.0005f, 0, 1 },
        { "level -3 dBFS (near clipping)", 70, 70, 0.35f, 0, 0.002f, 0, 1 },
    };
    for (unsigned t = 0; t < sizeof T / sizeof T[0]; t++) {
        srand(100 + t);
        int n = render(Y, seq, T[t].ton, T[t].gap, T[t].a, T[t].tw, T[t].sig, T[t].fo);
        decode(Y, n, got, sizeof got);
        int ok = strcmp(got, seq) == 0;
        CHECK(ok == T[t].ok, "%s: decoded '%s'", T[t].name, got);
        printf("  %-30s '%s'\n", T[t].name, got);
    }
    /* all 16 keys, two of them twice in a row (the release between equal keys) */
    const char *all = "0123456789ABCD*#11"; srand(7);
    int n = render(Y, all, 60, 60, 0.3f, 0, 0.02f, 0); decode(Y, n, got, sizeof got);
    CHECK(strcmp(got, all) == 0, "all 16 keys: '%s'", got);
    printf("  %-30s '%s'\n", "all 16 keys + 11", got);
    /* each key alone in the corners: -1.5 % with 4 dB reverse twist (rows high, Q.24's reverse limit) and +1.5 % with
     * 4 dB columns high. Offset and twist add up in the bins: -1.5 % with -6 dB is past the 8 dB limit (refused). */
    for (int i = 0; all[i] && i < 16; i++) {
        char one[2] = { all[i], 0 }; srand(30 + i);
        n = render(Y, one, 60, 60, 0.3f, -4, 0.01f, -0.015f); decode(Y, n, got, sizeof got);
        CHECK(strcmp(got, one) == 0, "key %c at -1.5 %% / -4 dB: '%s'", all[i], got);
        n = render(Y, one, 60, 60, 0.2f, 4, 0.01f, 0.015f); decode(Y, n, got, sizeof got);
        CHECK(strcmp(got, one) == 0, "key %c at +1.5 %% / +4 dB: '%s'", all[i], got);
    }
    /* FM receive with 750 us de-emphasis and no pre-emphasis at the sender (a handheld that sends flat): the columns
     * drop up to 7.4 dB against the rows (1633 / 697 Hz), inside the 8 dB twist */
    srand(9); n = render(Y, all, 70, 70, 0.3f, 0, 0.005f, 0);
    { float a = expf(-1.f / (750e-6f * FS)), s = 0, g = 0; for (int i = 0; i < n; i++) { s = a * s + (1 - a) * Y[i]; }
      s = 0; float mx = 0; static float tmp[FS * 40];
      for (int i = 0; i < n; i++) { s = a * s + (1 - a) * Y[i]; tmp[i] = s; if (fabsf(s) > mx) mx = fabsf(s); }
      g = 0.6f * 32767.f / mx; for (int i = 0; i < n; i++) Y[i] = (int16_t)(tmp[i] * g); }
    decode(Y, n, got, sizeof got);
    CHECK(strcmp(got, all) == 0, "750 us de-emphasis: '%s'", got);
    printf("  %-30s '%s'\n", "750 us de-emphasis", got);
}

/* no digit in 30 s of noise + a 300-3000 Hz sweep, in 30 s of a voiced-speech model (glottal pulses through three
 * moving formants, pitch 90-220 Hz) and in 30 s of two-note chords (music-like: harmonics, the same as the tones'
 * ratios are not) */
static void test_false(void)
{
    struct dt_det d; char o[8]; int falses = 0, n;
    srand(11); float ph = 0; n = 0;
    for (int i = 0; i < FS * 30; i++) { float f = 300.f + 2700.f * (float)(i % (FS * 3)) / (FS * 3); ph += 2.f * (float)M_PI * f / FS; Y[n++] = clip(0.3f * sinf(ph) + 0.05f * gauss()); }
    dt_init(&d); falses = dt_feed(&d, Y, n, o, 8);
    CHECK(falses == 0, "sweep + noise: %d false digits", falses);
    /* voiced speech model */
    srand(12); n = 0; float y1[3] = { 0 }, y2[3] = { 0 }; float t0 = 0;
    for (int i = 0; i < FS * 30; i++) {
        float tt = (float)i / FS, f0 = 155.f + 65.f * sinf(2.f * (float)M_PI * 0.7f * tt) * sinf(2.f * (float)M_PI * 0.13f * tt);
        float x = 0; t0 += f0 / FS; if (t0 >= 1.f) { t0 -= 1.f; x = 1.f; }
        x += 0.02f * gauss();
        static const float F1[3] = { 500, 1500, 2500 }, DF[3] = { 250, 600, 500 };
        float out = 0;
        for (int k = 0; k < 3; k++) {
            float fc = F1[k] + DF[k] * sinf(2.f * (float)M_PI * (0.9f + 0.4f * k) * tt + k), r = 0.97f;
            float c = 2.f * r * cosf(2.f * (float)M_PI * fc / FS), yy = x + c * y1[k] - r * r * y2[k];
            y2[k] = y1[k]; y1[k] = yy; out += yy / (k + 1);
        }
        float env = (i / (FS / 4)) % 3 == 2 ? 0.1f : 1.f;        /* syllables: 250 ms on / quieter */
        Y[n++] = clip(0.02f * env * out);
    }
    dt_init(&d); falses = dt_feed(&d, Y, n, o, 8);
    CHECK(falses == 0, "voiced speech model: %d false digits", falses);
    /* chords of two harmonic notes (A3..A5 equal temperament, 300 ms each, 4 harmonics at 1/h). A chord in which one
     * partial falls within 1.8 % (Q.23) of a row and another within 1.8 % of a column IS a DTMF pair (698.5 Hz with
     * 659.3 x 2 = 1318.5 Hz is a '2' at -1.3 %): no frequency test can refuse it without refusing legal tones, so those
     * chords are counted apart (talk-off, reported) and every other chord must give no digit at all */
    srand(13); n = 0; int like = 0, nlike_falses = 0;
    for (int c = 0; c < 120; c++) {             /* 36 s: inside Y */
        float f1 = 220.f * powf(2.f, (float)(rand() % 25) / 12.f), f2 = 220.f * powf(2.f, (float)(rand() % 25) / 12.f);
        int rw = 0, cl = 0;
        for (int h = 1; h <= 4; h++) for (int k = 0; k < 8; k++) for (int q = 0; q < 2; q++) {
            float f = (q ? f2 : f1) * h; if (fabsf(f - FR[k]) <= 0.018f * FR[k]) { if (k < 4) rw = 1; else cl = 1; } }
        int nn = 0;
        for (int i = 0; i < FS * 3 / 10; i++, nn++) { float t = (float)nn / FS, v = 0;
            for (int h = 1; h <= 4; h++) v += (sinf(2.f * (float)M_PI * f1 * h * t) + sinf(2.f * (float)M_PI * f2 * h * t)) / (float)h;
            Y[n + nn] = clip(0.12f * v + 0.01f * gauss()); }
        if (rw && cl) { like++; dt_init(&d); nlike_falses += dt_feed(&d, Y + n, nn, o, 8) > 0; continue; }   /* apart */
        n += nn;
    }
    dt_init(&d); falses = dt_feed(&d, Y, n, o, 8);
    printf("  chords: %d false digits in %d s of non-DTMF chords; %d of %d DTMF-like chords gave a digit (talk-off)\n",
           falses, n / FS, nlike_falses, like);
    CHECK(falses == 0, "chords: %d false digits", falses);
}

/* the *PIN CODE # rules: format, the PIN, 3 wrong = 10 min lock, a repeat within 5 s, the gap between digits */
static int feed(struct dt_rules *r, const char *keys, uint32_t *t, uint32_t step, const char *pin, char *code)
{
    int res = DT_NONE;
    for (; *keys; keys++) { *t += step; int v = dt_timeout(r, *t); if (v != DT_NONE) res = v; v = dt_key(r, *keys, *t, pin, code); if (v != DT_NONE) res = v; }
    return res;
}
static void test_rules(void)
{
    struct dt_rules r; char code[8]; uint32_t t = 1000;
    dt_rules_init(&r, 0);
    CHECK(r.c.tries == 3 && r.c.lockmin == 10 && r.c.gap_s == 3 && r.c.again_s == 5 && r.c.tmo_s == 5, "defaults");
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_CMD && strcmp(code, "21") == 0, "good command: %s", code);
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_E_REPEAT, "the same command within 5 s refused");
    t += 6000;
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_CMD, "the same command after 5 s");
    CHECK(feed(&r, "*471122#", &t, 200, "4711", code) == DT_CMD && strcmp(code, "22") == 0, "another code at once");
    CHECK(feed(&r, "*4711#", &t, 200, "4711", code) == DT_E_FORMAT, "no code");
    CHECK(feed(&r, "*47111234567#", &t, 200, "4711", code) == DT_E_FORMAT, "code of 7 digits");
    CHECK(feed(&r, "*4711123456#", &t, 200, "4711", code) == DT_CMD && strcmp(code, "123456") == 0, "code of 6 digits");
    CHECK(feed(&r, "*47A121#", &t, 200, "4711", code) == DT_E_FORMAT, "a letter ends the entry");
    CHECK(feed(&r, "21#", &t, 200, "4711", code) == DT_NONE, "# without * does nothing");
    CHECK(feed(&r, "*4711", &t, 200, "4711", code) == DT_DIGIT, "digits so far");
    t += 3100; CHECK(dt_timeout(&r, t) == DT_E_GAP, "more than 3 s between digits abandons");
    CHECK(feed(&r, "21#", &t, 200, "4711", code) == DT_NONE, "the rest is ignored");
    CHECK(feed(&r, "*1*471131#", &t, 200, "4711", code) == DT_CMD && strcmp(code, "31") == 0, "* again restarts the entry");
    /* lockout */
    t += 10000;
    CHECK(feed(&r, "*000021#", &t, 200, "4711", code) == DT_E_PIN && r.fails == 1, "wrong PIN 1");
    CHECK(feed(&r, "*471021#", &t, 200, "4711", code) == DT_E_PIN && r.fails == 2, "wrong PIN 2");
    CHECK(feed(&r, "*471221#", &t, 200, "4711", code) == DT_E_LOCKED, "wrong PIN 3 locks");
    CHECK(dt_locked_s(&r, t) > 590 && dt_locked_s(&r, t) <= 600, "lock 10 min: %d s left", dt_locked_s(&r, t));
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_E_LOCKOUT, "right PIN while locked: refused");
    t += 9 * 60000; CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_E_LOCKOUT, "still locked after 9 min");
    t += 61000; CHECK(dt_locked_s(&r, t) == 0, "lock over");
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_CMD && r.fails == 0, "after the lock");
    CHECK(feed(&r, "*000021#", &t, 200, "4711", code) == DT_E_PIN && r.fails == 1, "count starts again");
    CHECK(feed(&r, "*471121#", &t, 200, "4711", code) == DT_E_REPEAT || r.fails == 0, "a good PIN clears the count");
    CHECK(r.fails == 0, "fails cleared by a right PIN: %d", r.fails);
    /* no PIN file */
    CHECK(feed(&r, "*471121#", &t, 200, 0, code) == DT_E_NOPIN, "no PIN: disabled");
    /* tick counter wrap (49.7 days) */
    dt_rules_init(&r, 0); t = 0xfffff000u;
    CHECK(feed(&r, "*000021#*000021#*000021#", &t, 200, "4711", code) == DT_E_LOCKED, "lock across the wrap");
    t += 5000; CHECK(dt_locked_s(&r, t) > 590, "lock holds across the tick wrap");
    /* settings from DTMF.CFG text (first line of a key counts, out of range keeps the default) */
    dt_rules_init(&r, "# DTMF\r\ntries=5\r\nlockmin=30\r\ntries=2\r\ngap=9\r\nagain=99\r\ntmo=12\r\n");
    CHECK(r.c.tries == 5 && r.c.lockmin == 30 && r.c.gap_s == 9 && r.c.again_s == 5 && r.c.tmo_s == 12, "cfg: %d %d %d %d %d", r.c.tries, r.c.lockmin, r.c.gap_s, r.c.again_s, r.c.tmo_s);
    dt_rules_init(&r, "again=0\ntries=0\n");
    CHECK(r.c.again_s == 0 && r.c.tries == 3, "again=0 allowed, tries=0 refused");
    /* the masked display: PIN digits as *, code in clear */
    char show[24]; dt_rules_init(&r, 0); t = 1000;
    feed(&r, "*47112", &t, 100, "4711", code); dt_show(&r, show, sizeof show);
    CHECK(strcmp(show, "*****2") == 0, "masked entry: %s", show);
}

static void test_hours_and_actions(void)
{
    CHECK(dt_hours_ok(255, 255, 3), "no hours: any hour");
    CHECK(dt_hours_ok(7, 23, 7) && dt_hours_ok(7, 23, 23) && !dt_hours_ok(7, 23, 6) && !dt_hours_ok(7, 23, 0), "7-23");
    CHECK(dt_hours_ok(22, 6, 23) && dt_hours_ok(22, 6, 0) && dt_hours_ok(22, 6, 6) && !dt_hours_ok(22, 6, 12), "22-6 wraps");
    struct dt_act a;
    CHECK(dt_parse_act("code=21 name=Porch light on http=POST http://203.0.113.20:8123/api/webhook/porch_on", &a) == 0, "action 1");
    CHECK(strcmp(a.code, "21") == 0 && strcmp(a.name, "Porch light on") == 0 && a.post == 1 &&
          strcmp(a.url, "http://203.0.113.20:8123/api/webhook/porch_on") == 0 && a.h1 == 255 && !a.body[0], "action 1 fields: '%s' '%s' '%s'", a.code, a.name, a.url);
    CHECK(dt_parse_act("code=7 http=GET http://nodered.lan/ping hours=7-23 name=Ping", &a) == 0 && a.post == 0 && a.h1 == 7 && a.h2 == 23 &&
          strcmp(a.name, "Ping") == 0 && strcmp(a.url, "http://nodered.lan/ping") == 0, "action 2: '%s' '%s' %d-%d", a.name, a.url, a.h1, a.h2);
    CHECK(dt_parse_act("code=30 name=Status http=POST http://192.0.2.5:1880/x body={\"state\":\"on\"}", &a) == 0 &&
          strcmp(a.body, "{\"state\":\"on\"}") == 0, "body: '%s'", a.body);
    CHECK(dt_parse_act("code=31 http=http://192.0.2.5/y", &a) == 0 && a.post == 1 && strcmp(a.name, "31") == 0, "no method: POST, name = code");
    CHECK(dt_parse_act("# code=21 http=POST http://x/", &a) < 0, "comment line");
    CHECK(dt_parse_act("code=2a http=POST http://x/", &a) < 0, "code not digits");
    CHECK(dt_parse_act("code=1234567 http=POST http://x/", &a) < 0, "code too long");
    CHECK(dt_parse_act("code=21 name=x", &a) < 0, "no http");
    CHECK(dt_parse_act("code=21 http=POST https://x/", &a) == DT_E_HTTPS, "https refused (no TLS)");
    CHECK(dt_parse_act("code=21 http=POST http://x/ hours=25-3", &a) < 0, "bad hours");
    CHECK(dt_parse_act("code=21 http=PUT http://x/", &a) < 0, "only GET / POST");
    CHECK(dt_parse_act("mqtt_host=203.0.113.20:1883", &a) < 0, "other lines ignored");
}

static void test_http(void)
{
    char host[40], path[96]; uint16_t port;
    CHECK(hm_url("http://203.0.113.20:8123/api/webhook/porch_on", host, sizeof host, &port, path, sizeof path) == 0 &&
          strcmp(host, "203.0.113.20") == 0 && port == 8123 && strcmp(path, "/api/webhook/porch_on") == 0, "url 1");
    CHECK(hm_url("http://nodered.lan", host, sizeof host, &port, path, sizeof path) == 0 && port == 80 && strcmp(path, "/") == 0, "url 2");
    CHECK(hm_url("HTTP://Box:80/a?b=c", host, sizeof host, &port, path, sizeof path) == 0 && strcmp(host, "Box") == 0 && strcmp(path, "/a?b=c") == 0, "url 3");
    CHECK(hm_url("https://x/", host, sizeof host, &port, path, sizeof path) == HM_E_TLS, "https");
    CHECK(hm_url("http://x:0/", host, sizeof host, &port, path, sizeof path) < 0, "port 0");
    CHECK(hm_url("http://x:65536/", host, sizeof host, &port, path, sizeof path) < 0, "port too big");
    CHECK(hm_url("http://user@x/", host, sizeof host, &port, path, sizeof path) < 0, "userinfo refused");
    CHECK(hm_url("http:///p", host, sizeof host, &port, path, sizeof path) < 0, "no host");
    CHECK(hm_url("http://a b/", host, sizeof host, &port, path, sizeof path) < 0, "space in host");
    char rq[512];
    int n = hm_request(rq, sizeof rq, 1, "203.0.113.20", 8123, "/api/webhook/porch_on", "{\"a\":1}", "B-ICAT-DTMF/1.0");
    const char *want = "POST /api/webhook/porch_on HTTP/1.1\r\nHost: 203.0.113.20:8123\r\nUser-Agent: B-ICAT-DTMF/1.0\r\n"
                       "Connection: close\r\nContent-Type: application/json\r\nContent-Length: 7\r\n\r\n{\"a\":1}";
    CHECK(n == (int)strlen(want) && memcmp(rq, want, (size_t)n) == 0, "POST request:\n%.*s", n > 0 ? n : 0, rq);
    n = hm_request(rq, sizeof rq, 1, "h", 80, "/", "", "B");
    want = "POST / HTTP/1.1\r\nHost: h\r\nUser-Agent: B\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
    CHECK(n == (int)strlen(want) && memcmp(rq, want, (size_t)n) == 0, "POST without body:\n%.*s", n > 0 ? n : 0, rq);
    n = hm_request(rq, sizeof rq, 0, "h", 80, "/ping", 0, "B");
    want = "GET /ping HTTP/1.1\r\nHost: h\r\nUser-Agent: B\r\nConnection: close\r\n\r\n";
    CHECK(n == (int)strlen(want) && memcmp(rq, want, (size_t)n) == 0, "GET:\n%.*s", n > 0 ? n : 0, rq);
    CHECK(hm_request(rq, 40, 1, "203.0.113.20", 8123, "/api/webhook/porch_on", "{}", "B") < 0, "buffer too small");
    CHECK(hm_request(rq, sizeof rq, 0, "h", 80, "/a\r\nX: y", 0, "B") < 0, "CR LF in the path refused");
    int code; char rs[24];
    CHECK(hm_status("HTTP/1.1 200 OK\r\nX: y\r\n", (int)strlen("HTTP/1.1 200 OK\r\nX: y\r\n"), &code, rs, sizeof rs) == 1 && code == 200 && strcmp(rs, "OK") == 0, "200 OK");
    CHECK(hm_status("HTTP/1.0 404 Not Found\r\n", (int)strlen("HTTP/1.0 404 Not Found\r\n"), &code, rs, sizeof rs) == 1 && code == 404 && strcmp(rs, "Not Found") == 0, "404");
    CHECK(hm_status("HTTP/1.1 204\r\n", (int)strlen("HTTP/1.1 204\r\n"), &code, rs, sizeof rs) == 1 && code == 204 && rs[0] == 0, "no reason phrase");
    CHECK(hm_status("HTTP/1.1 20", (int)strlen("HTTP/1.1 20"), &code, rs, sizeof rs) == 0, "not complete yet");
    CHECK(hm_status("SSH-2.0-x\r\n", (int)strlen("SSH-2.0-x\r\n"), &code, rs, sizeof rs) < 0, "not HTTP");
    CHECK(hm_status("HTTP/1.1 2x0 OK\r\n", (int)strlen("HTTP/1.1 2x0 OK\r\n"), &code, rs, sizeof rs) < 0, "bad code");
    CHECK(hm_status("HTTP/1.1 200 A very long reason phrase indeed\r\n", (int)strlen("HTTP/1.1 200 A very long reason phrase indeed\r\n"), &code, rs, sizeof rs) == 1 && strlen(rs) == sizeof rs - 1, "reason cut: %s", rs);
}

static void test_secret(void)
{
    char pin[8];
    CHECK(sc_pin("4711\r\nradio\r\n", pin) == 0 && strcmp(pin, "4711") == 0, "PIN line 1");
    CHECK(sc_pin(" 4711 \n", pin) == 0 && strcmp(pin, "4711") == 0, "blanks around");
    CHECK(sc_pin("471\n", pin) < 0 && pin[0] == 0, "3 digits");
    CHECK(sc_pin("47111\n", pin) < 0, "5 digits");
    CHECK(sc_pin("47a1\n", pin) < 0, "a letter");
    CHECK(sc_pin("", pin) < 0, "empty");
    CHECK(sc_eq("4711", "4711", 4) && !sc_eq("4711", "4712", 4) && !sc_eq("4711", "0711", 4), "compare");
    char w[8] = "4711"; sc_wipe(w, sizeof w); CHECK(w[0] == 0 && w[3] == 0, "wipe");
}

int main(void)
{
    printf("detector:\n"); test_detector();
    printf("false digits:\n"); test_false();
    test_rules(); test_hours_and_actions(); test_http(); test_secret();
    printf("t_dtmf: %d checks, %s\n", checks, fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
