/* BillyBEAST APRS-IS client (spec 2.2-2.3). Talks only through struct ais_io (icap_net_* in beast.c, a fake in
 * test/t_aprsis.c); freestanding, no libc. Error codes are ICAP's (bicat/sdk/icap.h), repeated here as AIS_E_*. */
#ifndef BEAST_APRSIS_H
#define BEAST_APRSIS_H
#include <stdint.h>

/* one AX.25 address from "CALL-SS" (s, n chars): 1 ok, 0 not representable (1-6 of A-Z 0-9, SSID 1-15 without a
 * leading zero as in igate.h; "-0" is tolerated as no SSID) */
static int ais_addr(uint8_t *a, const char *s, int n, int last, int h)
{
    int i = 0; while (i < n && s[i] != '-') i++;
    if (i < 1 || i > 6) return 0;
    for (int k = 0; k < 6; k++) {
        char c = k < i ? s[k] : ' ';
        if (k < i && !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        a[k] = (uint8_t)(c << 1);
    }
    int ss = 0;
    if (i < n) {
        int d = n - i - 1; if (d < 1 || d > 2) return 0;
        for (int k = i + 1; k < n; k++) { if (s[k] < '0' || s[k] > '9') return 0; ss = ss * 10 + (s[k] - '0'); }
        if (d == 2 && s[i + 1] == '0') return 0;                 /* leading zero */
        if (ss > 15) return 0;
    }
    a[6] = (uint8_t)(0x60 | (ss << 1) | (last ? 1 : 0) | (h ? 0x80 : 0));
    return 1;
}
/* "SRC>DST[,PATH]:info" -> AX.25 frame (no FCS) with one via "IS*", so aprs_parse sets heard = 0 and the heard list
 * shows "IS". The APRS-IS path is dropped. The line arrives without the trailing CR/LF. Returns the frame length, 0 if the line cannot be a frame
 * (bad address, empty info, info over 256 bytes, buffer too small). */
static int ais_to_ax25(const char *l, int n, uint8_t *f, int fn)
{
    int gt = -1, co = -1, cm = -1;
    for (int i = 0; i < n; i++) { if (l[i] == '>' && gt < 0) gt = i; if (l[i] == ':') { co = i; break; } }
    if (gt < 1 || co < 0) return 0;
    for (int i = gt + 1; i < co; i++) if (l[i] == ',') { cm = i; break; }
    int de = cm > 0 ? cm : co, il = n - co - 1;
    if (il < 1 || il > 256 || 23 + il > fn) return 0;
    if (!ais_addr(f, l + gt + 1, de - gt - 1, 0, 0)) return 0;       /* destination */
    if (!ais_addr(f + 7, l, gt, 0, 0)) return 0;                    /* source      */
    ais_addr(f + 14, "IS", 2, 1, 1);                                  /* via IS*     */
    f[21] = 0x03; f[22] = 0xf0;
    for (int i = 0; i < il; i++) f[23 + i] = (uint8_t)l[co + 1 + i];
    return 23 + il;
}
#define AIS_VERS "BillyBEAST 1.0"
#define AIS_RXMAX 512                    /* APRS-IS lines are at most 512 bytes */
#define AIS_OPEN_MS 800u                 /* the RX ring holds 8,192 samples (~1.02 s at 8 kHz, loader.c ring_len). Our own waits
                                            are the connect poll (<= 800 ms) and the login send (<= 200 ms); DNS and the driver's
                                            own waits (connect reply / command response up to 10 s) are not bounded by us
                                            (FIRMWARE_API.md 3.7.1) and can overrun the ring */
#define AIS_WATCHDOG_MS 90000u           /* servers send a # line about every 20 s */
#define AIS_UPRESET_MS 600000u           /* 10 min connected: backoff starts again at 30 s */
#define AIS_E_NOSYS (-6)
#define AIS_E_NONET (-9)
#define AIS_E_DNS (-10)
#define AIS_E_CONN (-11)
#define AIS_E_TIMEOUT (-12)
#ifdef ICAP_E_TIMEOUT                    /* after app_api.h (beast.c) or icap.h (test/t_aprsis.c): the codes are ICAP's */
_Static_assert(AIS_E_NOSYS == ICAP_E_NOSYS && AIS_E_NONET == ICAP_E_NONET && AIS_E_DNS == ICAP_E_DNS
               && AIS_E_CONN == ICAP_E_CONN && AIS_E_TIMEOUT == ICAP_E_TIMEOUT, "AIS_E_* must equal ICAP_E_*");
#endif
enum { AIS_OFF, AIS_WAIT, AIS_UP };
enum { AIS_R_NONE, AIS_R_NOPOS, AIS_R_NONET, AIS_R_DNS, AIS_R_CONN, AIS_R_TIMEOUT, AIS_R_SILENT, AIS_R_CLOSED, AIS_R_NOSYS };
struct ais_io {
    int (*status)(void);
    int (*open)(const char *host, uint32_t port, uint32_t flags, uint32_t timeout_ms);
    int (*send)(int h, const void *b, uint32_t n, uint32_t timeout_ms);
    int (*recv)(int h, void *b, uint32_t n, uint32_t timeout_ms);
    int (*close)(int h);
};
typedef void (*ais_line_fn)(void *u, const char *line, int n);
struct ais {
    const struct ais_io *io;
    char host[40]; uint32_t port; char call[10]; char pass[8]; int range_km;
    int h; uint8_t st, verified, why, bi;                /* bi: index into AIS_BACKOFF */
    uint32_t t_next, t_rx, t_up, t_now;
    int32_t flat, flon;                                  /* position the filter was sent for (micro-degrees) */
    char rx[AIS_RXMAX]; int rxn, skip;                   /* skip: dropping the rest of an over-long line */
    uint32_t n_lines;
};
static const uint16_t AIS_BACKOFF[4] = { 30, 60, 120, 300 };

static char *ais_ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *ais_pu(char *p, uint32_t v) { char t[11]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *ais_deg(char *p, int32_t u)             /* micro-degrees -> "-86.586" (3 decimals, rounded) */
{
    if (u < 0) { *p++ = '-'; u = -u; }
    uint32_t m = ((uint32_t)u + 500u) / 1000u;           /* milli-degrees */
    p = ais_pu(p, m / 1000u); *p++ = '.';
    uint32_t f = m % 1000u; *p++ = (char)('0' + f / 100); *p++ = (char)('0' + f / 10 % 10); *p++ = (char)('0' + f % 10); *p = 0;
    return p;
}
static float ais_km(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)   /* equirectangular, no libm */
{
    float x = (float)la1 * 1.745329e-8f, c = 1.0f - x * x / 2.0f + x * x * x * x / 24.0f;   /* cos(lat) */
    float dy = (float)(la2 - la1) * 1.112e-4f, dx = (float)(lo2 - lo1) * 1.112e-4f * c;    /* km per micro-degree */
    float d2 = dx * dx + dy * dy, r = d2 > 1.0f ? d2 : 1.0f;
    for (int i = 0; i < 12; i++) r = 0.5f * (r + d2 / r);                                   /* sqrt */
    return d2 > 0 ? r : 0;
}
static void ais_config(struct ais *a, const struct ais_io *io, const char *server, const char *call, const char *pass, int range_km)
{
    uint8_t *z = (uint8_t *)a; for (unsigned i = 0; i < sizeof *a; i++) z[i] = 0;
    a->io = io; a->h = -1; a->port = 14580; a->range_km = range_km < 5 ? 5 : range_km > 500 ? 500 : range_km;
    int i = 0; for (; (unsigned char)server[i] > ' ' && server[i] != ':' && i < (int)sizeof a->host - 1; i++) a->host[i] = server[i];
    a->host[i] = 0;
    if (server[i] == ':') { uint32_t p = 0; for (i++; server[i] >= '0' && server[i] <= '9'; i++) p = p * 10 + (uint32_t)(server[i] - '0'); if (p) a->port = p; }
    for (i = 0; (unsigned char)call[i] > ' ' && call[i] != ':' && i < (int)sizeof a->call - 1; i++) a->call[i] = call[i];
    for (i = 0; (unsigned char)pass[i] > ' ' && pass[i] != ':' && i < (int)sizeof a->pass - 1; i++) a->pass[i] = pass[i];
}
static void ais_fail(struct ais *a, uint32_t now, int code)
{
    a->why = code == AIS_E_NONET ? AIS_R_NONET : code == AIS_E_DNS ? AIS_R_DNS : code == AIS_E_TIMEOUT ? AIS_R_TIMEOUT
           : code == AIS_E_NOSYS ? AIS_R_NOSYS : code > 0 ? (uint8_t)code : AIS_R_CONN;   /* code > 0: an AIS_R_* */
    a->st = AIS_WAIT; a->t_next = now + (uint32_t)AIS_BACKOFF[a->bi] * 1000u;
    if (a->bi < 3) a->bi++;
}
static void ais_drop(struct ais *a, uint32_t now, int why)
{
    if (a->h >= 0) a->io->close(a->h);
    a->h = -1; a->verified = 0; a->rxn = 0; a->skip = 0;
    ais_fail(a, now, why);
}
static void ais_enable(struct ais *a, int on, uint32_t now)
{
    if (on && a->st == AIS_OFF) { a->st = AIS_WAIT; a->t_next = now; a->why = AIS_R_NONE; a->bi = 0; }
    else if (!on && a->st != AIS_OFF) { if (a->h >= 0) a->io->close(a->h); a->h = -1; a->verified = 0; a->st = AIS_OFF; }
}
static int ais_send(struct ais *a, const char *l, int n)
{
    if (a->st != AIS_UP) return -1;
    if (a->io->send(a->h, l, (uint32_t)n, 500) < 0) { ais_drop(a, a->t_now, AIS_R_CLOSED); return -1; }
    return 0;
}
static int ais_has(const char *l, int n, const char *w)          /* w occurs in l[0..n) */
{
    for (int i = 0; i < n; i++) { int j = 0; while (w[j] && i + j < n && l[i + j] == w[j]) j++; if (!w[j]) return 1; }
    return 0;
}
static void ais_split(struct ais *a, ais_line_fn fn, void *u)
{
    int s = 0;
    for (int i = 0; i < a->rxn; i++) {
        if (a->rx[i] != '\n') continue;
        int e = i; if (e > s && a->rx[e - 1] == '\r') e--;
        if (a->skip) a->skip = 0;
        else if (e > s && a->rx[s] == '#') {
            if (ais_has(a->rx + s, e - s, "logresp")) a->verified = !ais_has(a->rx + s, e - s, "unverified") && ais_has(a->rx + s, e - s, "verified");
        } else if (e > s) { a->n_lines++; fn(u, a->rx + s, e - s); if (a->st != AIS_UP) return; }
        s = i + 1;
    }
    int k = a->rxn - s;
    if (k >= AIS_RXMAX - 1) { a->skip = 1; k = 0; }                 /* no newline in a full buffer: drop to the next one */
    for (int i = 0; i < k; i++) a->rx[i] = a->rx[s + i];
    a->rxn = k;
}
/* call often (every main-loop pass is fine): connects when due, reads what arrived, re-sends the filter, watchdog */
static void ais_tick(struct ais *a, uint32_t now, int have_pos, int32_t lat, int32_t lon, ais_line_fn fn, void *u)
{
    a->t_now = now;
    if (a->st == AIS_OFF) return;
    if (a->st == AIS_WAIT) {
        if ((int32_t)(now - a->t_next) < 0) return;
        if (!have_pos) { a->why = AIS_R_NOPOS; a->t_next = now + 30000u; return; }
        int s = a->io->status(); if (s < 0) { ais_fail(a, now, s); return; }
        int h = a->io->open(a->host, a->port, 0, AIS_OPEN_MS); if (h < 0) { ais_fail(a, now, h); return; }
        char l[128], *p = ais_ps(l, "user "); p = ais_ps(p, a->call); p = ais_ps(p, " pass "); p = ais_ps(p, a->pass[0] ? a->pass : "-1");
        p = ais_ps(p, " vers " AIS_VERS " filter r/"); p = ais_deg(p, lat); *p++ = '/'; p = ais_deg(p, lon); *p++ = '/';
        p = ais_pu(p, (uint32_t)a->range_km); p = ais_ps(p, "\r\n");
        if (a->io->send(h, l, (uint32_t)(p - l), 200) < 0) { a->io->close(h); ais_fail(a, now, AIS_E_CONN); return; }
        a->h = h; a->st = AIS_UP; a->verified = 0; a->rxn = 0; a->skip = 0; a->t_rx = a->t_up = now; a->why = AIS_R_NONE;
        a->flat = lat; a->flon = lon;
        return;
    }
    for (int k = 0; k < 4; k++) {                                /* up to 4 reads a pass */
        int r = a->io->recv(a->h, a->rx + a->rxn, (uint32_t)(AIS_RXMAX - 1 - a->rxn), 0);
        if (r == AIS_E_TIMEOUT) break;                           /* nothing yet (icap.h: recv) */
        if (r <= 0) { ais_drop(a, now, AIS_R_CLOSED); return; }  /* 0 closed by the server, < 0 an error */
        a->t_rx = now; a->rxn += r; ais_split(a, fn, u); if (a->st != AIS_UP) return;
    }
    if (now - a->t_rx >= AIS_WATCHDOG_MS) { ais_drop(a, now, AIS_R_SILENT); a->t_next = now + 30000u; return; }
    if (a->bi && now - a->t_up >= AIS_UPRESET_MS) a->bi = 0;
    if (have_pos && ais_km(a->flat, a->flon, lat, lon) > (float)a->range_km / 4.0f) {
        char l[64], *p = ais_ps(l, "#filter r/"); p = ais_deg(p, lat); *p++ = '/'; p = ais_deg(p, lon); *p++ = '/';
        p = ais_pu(p, (uint32_t)a->range_km); p = ais_ps(p, "\r\n");
        if (ais_send(a, l, (int)(p - l)) == 0) { a->flat = lat; a->flon = lon; }
    }
}
/* the HEARD tab's status line (o >= 56 bytes); gated: the iGate's count */
static void ais_status(const struct ais *a, uint32_t now, uint32_t gated, char *o)
{
    char *p = o;
    if (a->st == AIS_OFF) { ais_ps(o, "IS off"); return; }
    if (a->st == AIS_UP) {
        p = ais_ps(p, "IS up "); p = ais_pu(p, (now - a->t_up) / 60000u); p = ais_ps(p, "m rx "); p = ais_pu(p, a->n_lines);
        p = ais_ps(p, " gated "); p = ais_pu(p, gated);
        if (!a->pass[0]) ais_ps(p, " read-only"); else if (!a->verified && now - a->t_up > 10000u) ais_ps(p, " unverified");
        return;
    }
    static const char *const W[] = { "IS connecting", "IS no position", "IS no WLAN", "IS DNS fail", "IS connect fail",
                                      "IS timeout", "IS silent", "IS closed", "IS not on this firmware" };
    p = ais_ps(p, W[a->why]);
    if (a->why >= AIS_R_DNS && a->why <= AIS_R_CLOSED) {
        uint32_t s = (int32_t)(a->t_next - now) > 0 ? (a->t_next - now + 999u) / 1000u : 0;
        p = ais_ps(p, ", retry "); p = ais_pu(p, s); ais_ps(p, "s");
    }
}
#endif
