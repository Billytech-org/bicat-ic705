/* B-ICAT network service: icap_net_* on Icom's TI SimpleLink host driver (bind group NET, bind_net_table; research:
 * bicat/research/FIRMWARE_API.md 3.7; spec docs/superpowers/specs/2026-12-19-beast-aprs-is-igate-design.md part 1).
 * TCP clients, and since API 34 (runtime release RA, group NETSRV: docs/RUNTIME_RA.md) UDP datagram sockets
 * (net_open ICAP_NET_UDP: sl_SendTo to the peer, sl_RecvFrom dropping datagrams from any other address) and one
 * listening TCP socket (net_listen / net_accept, handle 2). At most 2 connection sockets per app (net_sd[]), non-blocking
 * sockets polled with osDelay so no call waits past its timeout. The driver serialises every call with one RTX mutex (FIRMWARE_API.md R2): task context only (app task).
 * Thumb-2 (app task, cold). NET_HOST_TEST: tests/net/test_net.c supplies the driver functions.
 * Header: bicat.h = our own glue (app_api.h, -DBICAT_OWN_API) in the runtime, the SDK header in the host test. */
#include <stdint.h>
#include "bicat.h"
#include "bicat_ctl.h"
extern struct bicat_ctl bicat_ctl;
uint32_t bicat_ms(void);
#ifdef NET_HOST_TEST
extern void *net_test_fn[12];
#define SLF(i) (net_test_fn[i])
#else
#define SLF(i) ((void *)bicat_bind_net_addr(i))   /* 0 = NET group not verified / bad index (bicat_ctl.h)          */
#endif
/* indices = gen_bind.py BIND_NET order */
#define SL_SOCKET 0
#define SL_CLOSE 1
#define SL_CONNECT 2
#define SL_SEND 3
#define SL_RECV 4
#define SL_SSO 5
#define SL_DNS 6
#define SL_BIND 7                /* 7..11: NETSRV group (API 34; bind.c bicat_bind_net_addr)                          */
#define SL_LISTEN 8
#define SL_ACCEPT 9
#define SL_SENDTO 10
#define SL_RECVFROM 11
#define SL_EADDRINUSE (-98)      /* TI value (bind on a port already bound); unproven in Icom's code: radio check      */
/* device not started: -2018 (the API-allowed check) or -2017 (status flag 0x400) */
static int nonet(int r) { return (unsigned)(r + 2018) <= 1u; }
#define SL_EAGAIN (-11)          /* FIRMWARE_API.md R3: recv no data; send NWP out of buffers (retry)               */
#define SL_EALREADY (-114)       /* non-blocking connect in progress                                                 */
#define SL_EISCONN (-106)        /* unproven (TI): treated like 0                                                     */
#define NET_KILLED_IN_DRV (-9999) /* net_last: the app ended inside a driver call, its sockets were not closed        */
#define NET_MAX_MS 15000u

/* 1 while the app task is inside a SimpleLink call. If the app is terminated (watchdog) or faults there, the driver
 * mutex may still belong to the dead task: bicat_net_app_ended must then not call the driver (it could block the
 * B-ICAT task forever). .bss: zero in the blob and cleared again by bicat_runtime_init (audio.c). */
static volatile uint8_t net_in_drv;
#ifdef NET_HOST_TEST
volatile uint8_t *net_test_in_drv(void) { return &net_in_drv; }
#endif

/* every driver call: never through address 0, flagged while inside. Up to 6 word arguments; a function that takes
 * fewer ignores the rest (AAPCS: r0-r3 + stack, caller cleans up). */
static int drv(int i, intptr_t a, intptr_t b, intptr_t c, intptr_t d, intptr_t e, intptr_t g)
{
    void *f = SLF(i);
    if (!f) return ICAP_E_NOSYS;
    net_in_drv = 1;
    int r = ((int (*)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t))f)(a, b, c, d, e, g);
    net_in_drv = 0;
    return r;
}
static uint32_t dns_h[2], dns_ip[2];               /* last two names: FNV-1a hash -> IP (host order); .bss = zero */
static uint32_t peer[2][2];                         /* UDP slot h: sockaddr bytes 0..7 (AF_INET, port, IP; network order) */

static int ret(int raw, int icap) { bicat_ctl.net_last = raw; return icap; }
int net_close(int h);
static int fail(int h, int raw, int icap)           /* net_open failed: close slot h (if any), forget the DNS cache */
{                                                   /* (a dead server behind a cached name is asked again)          */
    net_close(h); dns_ip[0] = dns_ip[1] = 0;
    bicat_ctl.net_fails++;
    return ret(raw, icap);
}
int net_status(void) { return (bicat_ctl.net_bind & 1u) ? 0 : ICAP_E_NOSYS; }
int net_error(void) { return bicat_ctl.net_last; }

static int dotted(const char *s, uint32_t *ip)    /* "a.b.c.d" -> host-order IP; 0 if not one */
{
    uint32_t v = 0; int parts = 0;
    for (;;) {
        uint32_t o = 0; int d = 0; while (*s >= '0' && *s <= '9' && d < 4) { o = o * 10 + (uint32_t)(*s++ - '0'); d++; }
        if (!d || o > 255) return 0;
        v = v << 8 | o; parts++;
        if (*s == '.' && parts < 4) { s++; continue; }
        break;
    }
    if (*s || parts != 4) return 0;
    *ip = v; return 1;
}
static int resolve(const char *host, uint32_t *ip)
{
    if (dotted(host, ip)) return 0;
    uint32_t h = 0x811c9dc5u; int n = 0; for (const char *p = host; *p; p++, n++) h = (h ^ (uint8_t)*p) * 0x01000193u;
    for (int i = 0; i < 2; i++) if (dns_ip[i] && dns_h[i] == h) { *ip = dns_ip[i]; return 0; }
    uint32_t v = 0; int r = drv(SL_DNS, (intptr_t)host, n, (intptr_t)&v, 2, 0, 0);   /* AF_INET */
    if (r < 0 || !v) return r < 0 ? r : -1;
    dns_h[1] = dns_h[0]; dns_ip[1] = dns_ip[0]; dns_h[0] = h; dns_ip[0] = v;
    *ip = v; return 0;
}
/* every poll loop: give up at once when the app is asked to stop. RTX does not release a mutex owned by a deleted
 * task (FIRMWARE_API.md 3.7.1), so a watchdog kill must not find the app inside a driver call. */
static int waited(uint32_t t0, uint32_t to)
{
    if (bicat_ctl.app_stop || bicat_ms() - t0 >= to) return 1;
    bicat_os_delay(5); return 0;
}
/* p..p+n-1 (n <= 1400) inside the region apps live in: 0x207f4000 (lowest heap, the HF carve) .. 0x208ae000 (end of
 * tier 2), which holds every app window, stack and heap (loader.c). Coarse on purpose (the exact image / stack / heap
 * test costs about 90 B): it stops NULL and garbage pointers, which would fault inside the driver with its lock held
 * (never released: see waited). */
#ifdef NET_HOST_TEST
#define app_mem(p, n) ((p) != 0)
#else
#define app_mem(p, n) ((uint32_t)(p) - 0x207f4000u <= 0xba000u - (n))
#endif
static int sd_of(int h) { return (h == 0 || h == 1) && bicat_ctl.net_sd[h] ? bicat_ctl.net_sd[h] - 1 : -1; }
static int nonblock(int sd) { uint32_t one = 1; return drv(SL_SSO, sd, 1, 0x18, (intptr_t)&one, 4, 0); }   /* SOL_SOCKET, SL_SO_NONBLOCKING */
static int free_slot(void) { return !bicat_ctl.net_sd[0] ? 0 : !bicat_ctl.net_sd[1] ? 1 : -1; }

int net_open(const char *host, uint32_t port, uint32_t flags, uint32_t timeout_ms)
{
    if (!(bicat_ctl.net_bind & 1u)) return ICAP_E_NOSYS;
    int udp = flags == ICAP_NET_UDP;                                 /* API 34, NETSRV group; TLS: not offered */
    if (flags && !(udp && (bicat_ctl.net_bind & 2u))) return ICAP_E_NOSYS;
    if (!host || !host[0] || !port || port > 65535u) return ICAP_E_ARG;   /* host: read whole by resolve before DNS */
    int h = free_slot();
    if (h < 0) return ICAP_E_BUSY;
    if (timeout_ms > NET_MAX_MS) timeout_ms = NET_MAX_MS;
    uint32_t ip; int r = resolve(host, &ip);
    if (r < 0) return fail(-1, r, nonet(r) ? ICAP_E_NONET : ICAP_E_DNS);
    int sd = drv(SL_SOCKET, 2, udp ? 2 : 1, udp ? 17 : 6, 0, 0, 0);  /* AF_INET, SOCK_STREAM / TCP, SOCK_DGRAM / UDP */
    if (sd < 0) return fail(-1, sd, nonet(sd) ? ICAP_E_NONET : ICAP_E_CONN);
    bicat_ctl.net_sd[h] = (uint8_t)(sd + 1);                         /* now: an app ended while connecting closes it */
    r = nonblock(sd);
    if (r < 0) return fail(h, r, ICAP_E_CONN);                       /* a blocking connect could wait forever */
    uint32_t a[4] = { 2u | (port >> 8 & 0xffu) << 16 | (port & 0xffu) << 24, __builtin_bswap32(ip), 0, 0 };   /* sockaddr_in */
    if (udp) {                                                       /* bound to an ephemeral port (INADDR_ANY:0)    */
        uint32_t any[4] = { 2, 0, 0, 0 };
        r = drv(SL_BIND, sd, (intptr_t)any, 16, 0, 0, 0);
        if (r < 0) return fail(h, r, ICAP_E_CONN);
        peer[h][0] = a[0]; peer[h][1] = a[1]; bicat_ctl.net_udp |= (uint8_t)(1u << h);
        bicat_ctl.net_opens++;
        return ret(0, h);
    }
    uint32_t t0 = bicat_ms();
    for (;;) {
        r = drv(SL_CONNECT, sd, (intptr_t)a, 16, 0, 0, 0);
        if (r == 0 || r == SL_EISCONN) break;
        if (r != SL_EALREADY) return fail(h, r, ICAP_E_CONN);
        if (waited(t0, timeout_ms)) return fail(h, r, ICAP_E_TIMEOUT);
    }
    bicat_ctl.net_opens++;
    return ret(0, h);
}
int net_send(int h, const void *buf, uint32_t len, uint32_t timeout_ms)
{
    int sd = sd_of(h); if (sd < 0) return ICAP_E_ARG;               /* buf: app_mem per chunk */
    int udp = bicat_ctl.net_udp >> h & 1;                            /* UDP: one send = one datagram (<= 1400 B)     */
    if (udp && len > 1400u) return ICAP_E_ARG;
    if (timeout_ms > NET_MAX_MS) timeout_ms = NET_MAX_MS;
    const uint8_t *p = (const uint8_t *)buf; uint32_t done = 0, t0 = bicat_ms();
    while (done < len) {
        uint32_t n = len - done > 1400u ? 1400u : len - done;
        if (!app_mem(p + done, n)) return ICAP_E_ARG;
        int r = udp ? drv(SL_SENDTO, sd, (intptr_t)(p + done), (intptr_t)n, 0, (intptr_t)peer[h], 16)
                    : drv(SL_SEND, sd, (intptr_t)(p + done), (intptr_t)n, 0, 0, 0);
        if (r > 0) { done += (uint32_t)r; bicat_ctl.net_tx += (uint32_t)r; continue; }
        if (r != SL_EAGAIN && r != SL_EALREADY) return ret(r, ICAP_E_CONN);   /* -114: Icom retries it too */
        if (waited(t0, timeout_ms)) return ret(r, ICAP_E_TIMEOUT);
    }
    return (int)done;
}
int net_recv(int h, void *buf, uint32_t len, uint32_t timeout_ms)
{
    if (len > 1400u) len = 1400u;
    int sd = sd_of(h); if (sd < 0 || !len || !app_mem(buf, len)) return ICAP_E_ARG;
    if (timeout_ms > NET_MAX_MS) timeout_ms = NET_MAX_MS;
    int udp = bicat_ctl.net_udp >> h & 1;
    uint32_t t0 = bicat_ms();
    for (;;) {
        int r;
        if (udp) {                                                    /* only the peer's datagrams; others dropped    */
            uint32_t f[4]; uint16_t fl = 16;
            r = drv(SL_RECVFROM, sd, (intptr_t)buf, (intptr_t)len, 0, (intptr_t)f, (intptr_t)&fl);
            if (r >= 0 && (r == 0 || (f[0] ^ peer[h][0]) >> 16 || f[1] != peer[h][1])) r = SL_EAGAIN;   /* empty: none */
        } else r = drv(SL_RECV, sd, (intptr_t)buf, (intptr_t)len, 0, 0, 0);
        if (r > 0) { bicat_ctl.net_rx += (uint32_t)r; return r; }
        if (r == 0) return 0;                                         /* TCP: closed by the peer (icap.h) */
        if (r != SL_EAGAIN) return ret(r, ICAP_E_CONN);
        if (waited(t0, timeout_ms)) return ICAP_E_TIMEOUT;            /* nothing arrived (timeout 0: one poll) */
    }
}
int net_close(int h)                                                  /* 0, 1: connection slots; 2: the listen slot */
{
    volatile uint8_t *s = h == 2 ? &bicat_ctl.net_lsd : (h == 0 || h == 1) ? &bicat_ctl.net_sd[h] : 0;
    if (!s || !*s) return 0;                                          /* a second close is harmless */
    int sd = *s - 1; *s = 0;
    if (h < 2) bicat_ctl.net_udp &= (uint8_t)~(1u << h);
    return drv(SL_CLOSE, sd, 0, 0, 0, 0, 0) < 0 ? ICAP_E_CONN : 0;
}
/* API 34: one listening TCP socket per app (handle 2): non-blocking, INADDR_ANY:port, backlog 1 */
int net_listen(uint32_t port, uint32_t flags)
{
    if ((bicat_ctl.net_bind & 3u) != 3u || flags) return ICAP_E_NOSYS;   /* UDP server: not offered */
    if (!port || port > 65535u) return ICAP_E_ARG;
    if (bicat_ctl.net_lsd) return ICAP_E_BUSY;
    int sd = drv(SL_SOCKET, 2, 1, 6, 0, 0, 0);
    if (sd < 0) return ret(sd, nonet(sd) ? ICAP_E_NONET : ICAP_E_CONN);
    bicat_ctl.net_lsd = (uint8_t)(sd + 1);
    uint32_t a[4] = { 2u | (port >> 8 & 0xffu) << 16 | (port & 0xffu) << 24, 0, 0, 0 };
    int r = nonblock(sd);
    if (r >= 0) r = drv(SL_BIND, sd, (intptr_t)a, 16, 0, 0, 0);
    if (r >= 0) r = drv(SL_LISTEN, sd, 1, 0, 0, 0, 0);
    if (r < 0) { net_close(2); return ret(r, r == SL_EADDRINUSE ? ICAP_E_INUSE : ICAP_E_CONN); }
    return ret(0, 2);
}
/* API 34: wait for a connection on the listen handle; it gets a free connection slot (then net_send / recv / close) */
int net_accept(int lh, uint32_t timeout_ms)
{
    if ((bicat_ctl.net_bind & 3u) != 3u) return ICAP_E_NOSYS;
    if (lh != 2 || !bicat_ctl.net_lsd) return ICAP_E_ARG;
    int h = free_slot();
    if (h < 0) return ICAP_E_BUSY;
    if (timeout_ms > NET_MAX_MS) timeout_ms = NET_MAX_MS;
    uint32_t t0 = bicat_ms();
    for (;;) {
        uint32_t a[4]; uint16_t al = 16;
        int sd = drv(SL_ACCEPT, bicat_ctl.net_lsd - 1, (intptr_t)a, (intptr_t)&al, 0, 0, 0);
        if (sd >= 0) {
            bicat_ctl.net_sd[h] = (uint8_t)(sd + 1);
            int r = nonblock(sd);
            if (r < 0) { net_close(h); return ret(r, ICAP_E_CONN); }
            bicat_ctl.net_opens++;
            return ret(0, h);
        }
        if (sd != SL_EAGAIN) return ret(sd, ICAP_E_CONN);
        if (waited(t0, timeout_ms)) return ICAP_E_TIMEOUT;           /* nobody yet (timeout 0: one poll) */
    }
}
/* loader.c bicat_app_finish: in the app's task after a fault, or in the B-ICAT task after osThreadTerminate */
void bicat_net_app_ended(void)
{
    if (net_in_drv) {
        /* Ended inside a driver call: the driver mutex may be held by the dead task, so no sl_Close. The NWP sockets
         * leak until the next WLAN restart (rare, acceptable); the slots are freed so the next app starts clean. */
        net_in_drv = 0; bicat_ctl.net_sd[0] = 0; bicat_ctl.net_sd[1] = 0; bicat_ctl.net_lsd = 0; bicat_ctl.net_udp = 0;
        bicat_ctl.net_fails++; bicat_ctl.net_last = NET_KILLED_IN_DRV;
        return;
    }
    net_close(0); net_close(1); net_close(2);
}
