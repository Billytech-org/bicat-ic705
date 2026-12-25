/* BillyBEAST APRS Decoder v0.2 - full-screen APRS app for the IC-705 on B-ICAT: receive, beacon, messages, e-mail.
 *
 * Receive audio (8 kHz) -> afsk1200.h (9 slicers, soft-decision repair) -> aprs_parse.h -> station table, heard list,
 * messages. Every packet goes to B-ICAT's daily log (decode_out: "HH:MM:SS BEAST freq TNC2-line").
 * Screen (480 x 252 under Icom's status bar):
 *   title   BillyBEAST, packets / stations, own position (GPS) or "no fix", scroll arrows
 *   tabs    HEARD | STATIONS | MSG | BEACON | EXIT
 *   HEARD     newest first: time, call, heard via (DIR or the digipeater), type, text. Touch: station card
 *   STATIONS  last heard first: call, symbol, distance / bearing from the GPS position, speed, age, packets
 *   MSG       messages and bulletins heard (to me first); sending comes with TX (docs/BEAST_APRS.md phase 3)
 *   BEACON    own call / position / GPS state; beaconing comes with TX
 *   station card: everything known, device, path, comment, last positions; BACK
 * Keys: EXIT ends, UP / DOWN / wheel scroll, LEFT / RIGHT change tab, Enter opens, Esc back.
 * Files: \IC-705\Apps\BEASTDEV.TXT (device names, optional).
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "app_api.h"                                             /* B-ICAT app interface (own glue, ABI 3) */
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"                                           /* B-ICAT's gfx (API 26): not linked into BEAST */
#ifdef BEAST_UI                                                    /* the restyle (beastui.h): every text through the pack's fonts */
static int ui_gtext(struct gfx_surf *s, int x, int y, const char *t, int font, gfx_px c); static int ui_gtext_w(const char *t, int font);
#define gfx_text(s, x, y, t, f, c) ui_gtext(s, x, y, t, f, c)
#define gfx_text_w(t, f) ui_gtext_w(t, f)
static int ui_theme, ui_fsize = 1;                                 /* theme= 0 dark 1 day 2 night 3 auto; fontsize= 0 classic 1 normal 2 large */
#endif
#define BM_NSLICE 9
#include "afsk1200.h"
#include "aprs_parse.h"
#include "aprs_tx.h"
#include "igate.h"                                               /* after app_api.h: aprsis.h checks its codes against ICAP_E_* */
#include "aprsis.h"
#include "beastcfg.h"                                            /* BEAST.CFG rules: key reader, save, ssid= (host test) */

#define W 480
#define H BICAT_SCREEN_H                                           /* 252: Icom's whole status bar stays visible (API 28) */
#define SCR_Y BICAT_SCREEN_Y
#ifdef BEAST_UI                                                    /* restyle grid: 20 status, 22 px rows, 34 px buttons, 36 px tabs */
#define TAB_Y 216
#define ROW_H 22
#define ROWS 8
#define LIST_Y 20
#else
#define TAB_Y 220
#define ROW_H 16
#define ROWS 12
#define LIST_Y 19
#endif

/* ---------------------------------------------------------------- data (in the app heap) */
#define NST 56                                                      /* 128 -> 104 (2026-12-02: map buffers to the heap) -> 72 (2026-12-03: older stations live in the station file on the card, scratch to the heap) -> 56 (2026-12-20: window buffers + APRS-IS to the heap) */
#define NTRK 8
struct station {
    char call[10], via[10], sym[2], symtab;
    uint8_t type, mice; int16_t course; float kmh; int32_t alt;
    int32_t lat, lon; uint8_t has_pos, has_alt, has_spd;
    uint32_t last, first, count;
    char dev[20], text[48];                                         /* dev 28 -> 20: room for trail times */
    int32_t tlat[NTRK], tlon[NTRK]; uint8_t ntrk; uint16_t tmin[NTRK], pmin;   /* trail points + minute stamps (since start) */
    uint16_t rfm, ism, gpm; uint8_t rfh;                            /* minute + 1 (0 never) of the last RF packet (heard on both: RF via
                                                                       kept 30 min), of the last packet as an internet station (TCPIP /
                                                                       qAC path), of the position gated to RF; rfh: hops of the last RF packet */
    uint8_t has_wx; int16_t wt, wdir, wspd, wgust, whum, wrain; int32_t wbaro;   /* last weather report (-32768 = none) */
};
#define NHEARD 48
struct heard { uint32_t t; char hms[6]; char line[96]; char call[10]; };
#define NMSG 32
struct msg { uint32_t t, next; char hms[6]; char from[10], to[10], no[6]; char text[68]; uint8_t tome, bln, out, state, tries, is; };
/* out = sent by me; state: 1 sending / retrying, 2 acked, 3 no ack after 5 tries, 4 rejected; is = heard over APRS-IS (first copy) */
/* v2 map tiles (PackBits rows) use a 4 KB read window + the tile's row table; v3 tiles (deflate bands, tools/bmap3.py)
 * use the inflater (2 KB reads, 1 KB history, code + lookup tables): the same 5 KB, never at the same time (ROADS uses mbuf
 * after the tiles). In the heap since v3: the 96 KB app window had 2 KB left. */
#define INFL_IN 2048u
#define INFL_FN static
#include "../common/inflate.h"
union mapbuf { struct { uint8_t buf[4096]; uint32_t offs[256]; } a; struct infl z; };
#define NPK 40
struct pk { char id[3]; uint8_t layer, z0, z1, on, spare; uint32_t x0, y0, x1, y1; };   /* tile bounds at z1, x1 / y1 excl. */
/* types of the buffers that moved from the window into struct db (2026-12-20, docs/MEMORY_MOVES.md) */
#define NTXQ 6
struct txq { char info[110]; uint8_t used, pm; };                  /* pm: path 0 path=, 1 direct, 2 WIDE1-1 */
#define NAV_OVL __attribute__((section(".ovl"), noinline, noclone))  /* NAV.OVL (beastovl.h): route planner + place search */
#include "nav/navsearch.h"                                           /* struct ns_hit (SR) */
#define SR_N 8
struct srch { int on, n; char q[48]; struct ns_hit hit[SR_N]; uint32_t ms; };
struct ncache { uint32_t id, age; char s[40]; };                    /* beastnav.h road names */
#define NTL 3                                                       /* telemetry: the 3 most recent stations */
struct tl { char call[10]; uint16_t seq; int16_t a[5]; uint8_t bits, have; char nm[5][8], un[5][6]; float eq[15]; };
#define NOBJ 4
struct obj { char name[10], text[44]; int32_t lat, lon; uint8_t live; uint32_t next; };
struct cpst { int on, kind, sel, layer, key; char f[2][72]; int len[2]; };   /* the composer (CP) */
struct navt { int on, st; char name[24]; int32_t lat, lon; uint32_t since; int arrived; };   /* NAV target (NV) */
struct db {
    /* from the window (2026-12-20, docs/MEMORY_MOVES.md): used only once D is set; first, so their offsets stay below
     * 4 KB (one Thumb-2 load each: placed after the map buffers they cost 400 B more code) */
    struct cpst CP_; struct navt NV_; char al_text_[72], gpx_msg_[48]; uint8_t dg_f_[260]; uint32_t dg_seen_[8], dg_tm_[8];
    struct obj OB_[NOBJ]; struct tl TL_[NTL]; struct ncache NC_[8]; struct txq TQ_[NTXQ]; struct srch SR_; int order_[NST]; int16_t tbuf_[256]; char PL_[640];
    union mapbuf mu;
    struct pk pk_[NPK]; uint16_t mpal[256]; uint32_t mzt[24][5];   /* map packs: table, open pack's palette + zoom table */
    char scratch_[2624] __attribute__((aligned(4)));             /* file work that never overlaps: device lookup, BEAST.CFG, RPT.TXT, MAPS.TXT */
    struct bm_modem m;
    struct station st[NST]; int nst;
    struct heard hd[NHEARD]; int nhd;
    struct msg ms[NMSG]; int nms;
    uint32_t packets;
    struct { uint16_t n; uint8_t f[BM_MAXFRAME]; char call[10]; } devq[4]; int ndevq;   /* device lookups for later */
    struct ais is;                                   /* APRS-IS client (aprsis.h)        */
    struct igate ig;                                 /* RX iGate duplicate table         */
    struct ig_rf ir;                                 /* IS -> RF: duplicates, 10 s limit, counters */
};
static char isline[384];                                          /* one APRS-IS line: 256 B info + 8 vias x 10 + header + CRLF (window: heap room, 2026-12-21) */
static struct db *D;
#define TQ (D->TQ_)
#define SR (D->SR_)
#define PL (D->PL_)
#define tbuf (D->tbuf_)
#define TL (D->TL_)
#define NC (D->NC_)
#define order (D->order_)
#define OB (D->OB_)
#define CP (D->CP_)
#define NV (D->NV_)
#define al_text (D->al_text_)
#define gpx_msg (D->gpx_msg_)
#define dg_f (D->dg_f_)
#define dg_seen (D->dg_seen_)
#define dg_tm (D->dg_tm_)
static struct gfx_surf S;
static char mycall[10];
static int pdirty, tab = 4, scroll, card = -1, dirty = 1, losv = -1, sfilt, setv;
static const struct bicat_stats *ST;
/* NV (NAV target): D->NV_ */
static int nav_to_text(const char *t);
static int voice_on;                                               /* NAV voice prompts (voice= in BEAST.CFG) */
static int x_pos(int32_t *la, int32_t *lo); static int x_home(int32_t *la, int32_t *lo); static int parse_deg(const char *s, int32_t *v);
static char *put_deg(char *p, int32_t v); static int dg_n;                                    /* beastx.h (APRS extras); dg_f: D->dg_f_ */
static void draw(void); static void rt_sim_step(void); static int rt_sim_on(void); static void rt_map_draw(void); static int rt_road_on(void); static int rd_draw(void); static void osm_credit(void);
static void rt_cline(int x0, int y0, int x1, int y1, gfx_px c); static float nav_cos(float x);
static int mflt; static uint8_t mlist[ROWS];                         /* GPX export result; MSG filter: 1 = bulletins */

/* ---------------------------------------------------------------- small helpers */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pn(char *p, const char *s, int n) { for (int i = 0; i < n && s[i]; i++) *p++ = s[i]; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *pi(char *p, int32_t v) { if (v < 0) { *p++ = '-'; v = -v; } return pu(p, (uint32_t)v); }
static char *pu2(char *p, unsigned v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static char *pdeg(char *p, int32_t v, int lat)                     /* "34 07.930N" */
{
    char h = lat ? (v < 0 ? 'S' : 'N') : (v < 0 ? 'W' : 'E'); if (v < 0) v = -v;
    int d = v / 1000000; int32_t mm = (int32_t)((int64_t)(v - d * 1000000) * 60000 / 1000000);   /* 1/1000 minute */
    p = pu(p, (uint32_t)d); *p++ = ' '; p = pu2(p, (unsigned)(mm / 1000)); *p++ = '.';
    *p++ = (char)('0' + mm / 100 % 10); *p++ = (char)('0' + mm / 10 % 10); *p++ = (char)('0' + mm % 10); *p++ = h; *p = 0; return p;
}
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void scpy(char *d, const char *s, int n) { int i = 0; for (; i < n - 1 && s[i]; i++) d[i] = s[i]; d[i] = 0; }
static float fatan01(float x)                                  /* atan on [0, 1], minimax, error ~1e-5 rad */
{
    float x2 = x * x;
    return x * (0.99997726f + x2 * (-0.33262347f + x2 * (0.19354346f + x2 * (-0.11643287f + x2 * (0.05265332f + x2 * -0.01172120f)))));
}
static float fatan2(float y, float x)
{
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a;
    if (ax < 1e-12f && ay < 1e-12f) return 0;
    a = ax >= ay ? fatan01(ay / ax) : 1.5707963f - fatan01(ax / ay);
    if (x < 0) a = 3.1415927f - a; if (y < 0) a = -a; return a;
}
static float fasin(float x)                                    /* x in [0, 1] */
{
    if (x > 0.7f) return 1.5707963f - 2.0f * fasin(bm_sqrt((1.0f - x) * 0.5f));
    float x2 = x * x;
    return x * (1 + x2 * (1.0f / 6 + x2 * (3.0f / 40 + x2 * (15.0f / 336 + x2 * (105.0f / 3456 + x2 * (945.0f / 42240))))));
}
/* great-circle distance (km) and initial bearing (deg) from the GPS position */
static void gc(int32_t la1, int32_t lo1, int32_t lat, int32_t lon, float *km, int *brg)   /* micro-degrees */
{
    const float R = 0.01745329f;
    float p1 = la1 / 1e6f * R, p2 = lat / 1e6f * R, dl = (lon / 1e6f - lo1 / 1e6f) * R;
    float sdp = bm_sin((p2 - p1) * 0.5f), sdl = bm_sin(dl * 0.5f), c1 = bm_cos(p1), c2 = bm_cos(p2);
    float a = sdp * sdp + c1 * c2 * sdl * sdl; if (a > 1) a = 1;
    *km = 2.0f * 6371.0f * fasin(bm_sqrt(a));
    float y, x;
    if (*km < 100.0f) { y = dl * bm_cos((p1 + p2) * 0.5f); x = p2 - p1; }     /* short: local flat (no cancellation)  */
    else { y = bm_sin(dl) * c2; x = c1 * bm_sin(p2) - bm_sin(p1) * c2 * bm_cos(dl); }   /* great-circle initial bearing */
    *brg = (int)(fatan2(y, x) * 57.29578f + 360.5f) % 360;
}
static int dist_brg(int32_t lat, int32_t lon, float *km, int *brg)
{
    if (ST && ST->gps_fix) { gc(ST->lat_e5 * 10, ST->lon_e5 * 10, lat, lon, km, brg); return 1; }
    int32_t a, b; if (!x_home(&a, &b)) return 0;                     /* no fix: home= */
    gc(a, b, lat, lon, km, brg); return 1;
}
static void hms_now(char *o)
{
    struct icap_time t; if (icap_clock_now(&t) == 0) { char *p = pu2(o, t.hour); pu2(p, t.min); } else ps(o, "----");
}
static void age(char *p, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s < 60) { p = pu(p, s); ps(p, "s"); } else if (s < 3600) { p = pu(p, s / 60); ps(p, "m"); }
    else { p = pu(p, s / 3600); ps(p, "h"); }
}

/* ---------------------------------------------------------------- audio: keep B-ICAT's receive ring (8,192 samples = ~1.02 s
 * at 8 kHz: loader.c ring_len, audio.c RING_LEN) drained during anything slow (card reads, drawing); the emulator showed 132 overruns before this */
static uint32_t pumped; static int in_frame; static uint8_t rx_is;   /* rx_is: the frame came from APRS-IS (never causes a transmission) */
static void audio_pump(void)
{
    int n, got = 0;
    if (!D || !D->m.cb || in_frame) return;                      /* never inside the decoder's own callback */
    int16_t ab[256];                                              /* on the stack (was static: 512 B of the window; deepest chain ~6 of 20 KB) */
    bicat_input_get(0);                                           /* keeps the full-screen grab: B-ICAT ends it after 3 s without */
    while ((n = icap_audio_read(ab, 256)) > 0 && got < 8000) { got += n; for (int i = 0; i < n; i++) bm_sample(&D->m, ab[i] * (1.0f / 32768.0f)); }
    pumped += (uint32_t)got;
}
/* one scratch area for the file work that never overlaps: device lookup, BEAST.CFG load / save (saves 3 KB) */
#define scratch (D->scratch_)                                       /* in the heap since 2026-12-03 (struct db) */
/* ---------------------------------------------------------------- device names: BEASTDEV.TXT read in chunks (not kept in RAM) */
static void dev_lookup(const struct aprs_pkt *k, char *out, int on)
{
    char *buf = scratch; int fd = icap_open("BEASTDEV.TXT", ICAP_O_READ), keep = 0, score = -1, n;
    if (fd < 0) return;
    while ((n = icap_read(fd, buf + keep, 2048)) > 0) {
        n += keep; int end = n; while (end > 0 && buf[end - 1] != '\n') end--;      /* whole lines only     */
        if (!end) { keep = 0; continue; }
        struct aprs_devtab t = { buf, end }; int ol = 0;
        const char *d = aprs_dev_lookup_chunk(&t, k, &ol, &score);
        if (d) { int j = 0; for (; j < ol && j < on - 1; j++) out[j] = d[j]; out[j] = 0; }
        keep = n - end; if (keep > 128) keep = 0; for (int j = 0; j < keep; j++) buf[j] = buf[end + j];
        audio_pump();
    }
    icap_close(fd);
}

/* ---------------------------------------------------------------- settings: \IC-705\Apps\BEAST.CFG (key=value; all optional)
 *   symbol=/>  comment=text  path=WIDE1-1,WIDE2-1  beacon=0|1|2 (off / fixed / smart)  interval=600 (s, fixed)
 *   compressed=1  txdelay=300 (ms)  email=EMAIL (gateway addressee)  winlink=WLNK-1 */
static struct { char sym[3], comment[44], path[40], email[10], winlink[10]; int beacon, interval, compressed, txdelay, ant;
    char status[44], objsym[3]; int statint, home, alert, prox, query, digi, ppath, decay, range; int32_t hlat, hlon; char freqs[44]; int fidx, busy; } C =
    { "/>", "BillyBEAST", "WIDE1-1,WIDE2-1", "EMAIL", "WLNK-1", 0, 600, 1, 300, 2, "", "/E", 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, "144.390", 0, 0 };
static int atoi_(const char *s) { int v = 0, ng = 0; if (*s == '-') { ng = 1; s++; } while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return ng ? -v : v; }
static int cfg_ml = -1, cfg_rd = -1, cfg_ms, trail_h = 3, sym_set = 1;   /* sym_set: symbols= 0 dots, 1 BillyBEAST set, 2 aprs.fi set */   /* cfg_ms: mapms=1 shows the tile draw time */                 /* trail window 1 / 3 / 6 / 12 / 24 h (trail= in BEAST.CFG) */                              /* map layer / roads overlay (hidden BEAST.CFG keys) */
static char *cfg_extra(char *q);
static void cfg_load2(const char *b, int n);
static void cfg_load(void)
{
    char *b = scratch; char v[48]; int fd = icap_open("BEAST.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, 1023); icap_close(fd); if (n <= 0) return;
    if (bc_kv(b, n, "symbol", v, 4) && v[0] && v[1]) { C.sym[0] = v[0]; C.sym[1] = v[1]; }
    bc_kv(b, n, "comment", C.comment, sizeof C.comment); bc_kv(b, n, "path", C.path, sizeof C.path);
    bc_kv(b, n, "email", C.email, sizeof C.email); bc_kv(b, n, "winlink", C.winlink, sizeof C.winlink);
    if (bc_kv(b, n, "beacon", v, 8)) C.beacon = bc_beacon(atoi_(v)); if (bc_kv(b, n, "interval", v, 8)) C.interval = atoi_(v) < 60 ? 60 : atoi_(v);
    if (bc_kv(b, n, "compressed", v, 8)) C.compressed = atoi_(v) != 0; if (bc_kv(b, n, "txdelay", v, 8)) C.txdelay = atoi_(v);
    if (bc_kv(b, n, "ant", v, 8)) C.ant = atoi_(v);
    if (bc_kv(b, n, "voice", v, 8)) voice_on = atoi_(v) != 0;
    if (bc_kv(b, n, "maplayer", v, 8)) { int l = atoi_(v); if (l >= 0 && l < 5) cfg_ml = l; }
    if (bc_kv(b, n, "roads", v, 8)) cfg_rd = atoi_(v) & 3;                  /* 0 towers, 1 roads + towers, 2 none, 3 roads */
    if (bc_kv(b, n, "mapms", v, 8)) cfg_ms = atoi_(v) != 0;
    if (bc_kv(b, n, "symbols", v, 8)) { int k = atoi_(v); if (k >= 0 && k <= 2) sym_set = k; }
    if (bc_kv(b, n, "trail", v, 8)) { int h = atoi_(v); if (h == 1 || h == 3 || h == 6 || h == 12 || h == 24 || h == 120) trail_h = h; }
    cfg_load2(b, n);                                                /* page-2 keys (after the key table) */
#ifdef BEAST_UI
    if (bc_kv(b, n, "theme", v, 8)) { int k = atoi_(v); if (k >= 0 && k <= 3) ui_theme = k; }
    if (bc_kv(b, n, "fontsize", v, 8)) { int k = atoi_(v); if (k >= 0 && k <= 2) ui_fsize = k; }
#endif
}
/* SETTINGS screen: one row per key; editing uses the composer; saving keeps the file's other lines */
#define NSK 38                                                     /* pages of 11: 0-10, 11-21, 22-32, 33-37 */
static const char *const SKEY[NSK] = { "symbol", "comment", "path", "beacon", "interval", "compressed", "txdelay", "email", "winlink", "ant", "voice",
    "status", "statint", "home", "alert", "prox", "query", "digi", "objsym", "ppath", "decay", "range", "freq", "busy"
    , "is", "isserver", "passcode", "isrange", "igate", "sbfast", "sbslow", "sbfrate", "sbsrate", "sbturn", "sbslope", "sbttime", "igtx", "ssid" };
static const char *const SHELP[NSK] = { "/> car, /- house, /[ walk", "beacon comment, 43 chars", "e.g. WIDE1-1,WIDE2-1",
    "0 off 1 fixed 2 smart", "fixed beacon, s (60+)", "1 compressed, 0 plain", "TX delay ms 100-1000", "e-mail gateway (EMAIL)",
    "Winlink gateway (WLNK-1)", "antenna above ground, m", "NAV voice: 1 on, 0 off",
    "status text (> packet)", "status every N min, 0 off", "no-GPS position lat,lon", "beep on alerts 1/0", "alert within N km, 0 off",
    "answer ?APRS queries 1/0", "fill-in digi WIDE1-1 1/0", "object symbol, e.g. /E", "proportional path 1/0", "slow fixed beacon parked", "hide beyond N km, 0 all", "APRS MHz list, first at start", "auto beacon waits: S-meter >= N"
    , "APRS-IS feed 1 on, 0 off", "server host:port", "APRS-IS passcode, empty=RX",
    "IS filter radius km 5-500", "RF->IS gate 1/0 (passcode)", "SmartBeaconing fast km/h", "SmartBeaconing slow km/h",
    "beacon every N s when fast", "beacon every N s when slow", "corner: min turn deg", "corner: turn slope", "corner: min s between", "IS->RF to local stns 1/0", "APRS SSID 0-15, blank none" };
/* APRS-IS (settings 24-28, 36 igtx; the passcode is the owner's own, entered here, never computed) and SmartBeaconing (29-35) */
static struct { int on, range, igate, igtx; char server[40], pass[8]; } ISC = { 0, 50, 0, 0, "rotate.aprs2.net:14580", "" };
static int ssid_v = -1; static char mycall_raw[12];                 /* ssid= (key 37): -1 blank; @MYCALL as read */
static struct sb_cfg SBC;                                           /* sb_default() at start, then BEAST.CFG */
static int *const SBI[5] = { &SBC.fast_s, &SBC.slow_s, &SBC.turn_min_deg, &SBC.turn_slope, &SBC.turn_time_s };   /* keys 31-35 */
static const uint16_t SBR[7][2] = { { 20, 200 }, { 1, 30 }, { 30, 600 }, { 300, 3600 }, { 5, 90 }, { 1, 255 }, { 5, 300 } };   /* keys 29-35: min, max */
static char *cfg_get(int i, char *o)
{
    char *p = o; *p = 0;
    switch (i) { case 0: o[0] = C.sym[0]; o[1] = C.sym[1]; o[2] = 0; break; case 1: ps(o, C.comment); break; case 2: ps(o, C.path); break;
        case 3: pu(p, (uint32_t)C.beacon); break; case 4: pu(p, (uint32_t)C.interval); break; case 5: pu(p, (uint32_t)C.compressed); break;
        case 6: pu(p, (uint32_t)C.txdelay); break; case 7: ps(o, C.email); break; case 8: ps(o, C.winlink); break; case 9: pi(p, C.ant); break; case 10: pu(p, (uint32_t)voice_on); break;
        case 11: ps(o, C.status); break; case 12: pu(p, (uint32_t)C.statint); break;
        case 13: if (C.home) { p = put_deg(p, C.hlat); *p++ = ','; put_deg(p, C.hlon); } break;
        case 14: pu(p, (uint32_t)C.alert); break; case 15: pu(p, (uint32_t)C.prox); break; case 16: pu(p, (uint32_t)C.query); break;
        case 17: pu(p, (uint32_t)C.digi); break; case 18: ps(o, C.objsym); break; case 19: pu(p, (uint32_t)C.ppath); break;
        case 20: pu(p, (uint32_t)C.decay); break; case 21: pu(p, (uint32_t)C.range); break; case 22: ps(o, C.freqs); break; case 23: pu(p, (uint32_t)C.busy); break;
        case 24: pu(p, (uint32_t)ISC.on); break; case 25: ps(o, ISC.server); break; case 26: ps(o, ISC.pass); break;
        case 27: pu(p, (uint32_t)ISC.range); break; case 28: pu(p, (uint32_t)ISC.igate); break;
        case 29: pu(p, (uint32_t)SBC.fast_kmh); break; case 30: pu(p, (uint32_t)SBC.slow_kmh); break;
        case 31: case 32: case 33: case 34: case 35: pu(p, (uint32_t)*SBI[i - 31]); break; case 36: pu(p, (uint32_t)ISC.igtx); break; case 37: if (ssid_v >= 0) pu(p, (uint32_t)ssid_v); break; }
    return o;
}
static int cfg_set(int i, const char *v)                          /* 0 = accepted */
{
    int n = 0; while (v[n]) n++; int x = atoi_(v), num = n > 0;
    for (int k = 0; k < n; k++) if (!((v[k] >= '0' && v[k] <= '9') || (k == 0 && v[k] == '-'))) num = 0;
    switch (i) {
    case 0: if (n != 2) return -1; C.sym[0] = v[0]; C.sym[1] = v[1]; return 0;
    case 1: scpy(C.comment, v, sizeof C.comment); return 0;
    case 2: for (int k = 0; k < n; k++) { char c = v[k]; if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == ',')) return -1; }
            scpy(C.path, v, sizeof C.path); return 0;
    case 3: if (!num || x < 0 || x > 2) return -1; C.beacon = x; return 0;
    case 4: if (!num || x < 60) return -1; C.interval = x; return 0;
    case 5: if (!num || x < 0 || x > 1) return -1; C.compressed = x; return 0;
    case 6: if (!num || x < 100 || x > 1000) return -1; C.txdelay = x; return 0;
    case 7: if (!n) return -1; scpy(C.email, v, sizeof C.email); return 0;
    case 8: if (!n) return -1; scpy(C.winlink, v, sizeof C.winlink); return 0;
    case 9: if (!num || x < 0 || x > 300) return -1; C.ant = x; return 0;
    case 10: if (!num || x < 0 || x > 1) return -1; voice_on = x; return 0;
    case 11: scpy(C.status, v, sizeof C.status); return 0;
    case 12: if (!num || x < 0 || x > 1440) return -1; C.statint = x; return 0;
    case 13: { if (!n) { C.home = 0; return 0; } int32_t a, b; const char *c = v; while (*c && *c != ',') c++;
               if (!*c || !parse_deg(v, &a) || !parse_deg(c + 1, &b) || a < -90000000 || a > 90000000 || b < -180000000 || b > 180000000) return -1;
               C.hlat = a; C.hlon = b; C.home = 1; return 0; }
    case 14: case 16: case 17: case 19: case 20: if (!num || x < 0 || x > 1) return -1;
             if (i == 14) C.alert = x; else if (i == 16) C.query = x; else if (i == 17) C.digi = x; else if (i == 19) C.ppath = x; else C.decay = x; return 0;
    case 15: case 21: if (!num || x < 0 || x > 2000) return -1; if (i == 15) C.prox = x; else C.range = x; return 0;
    case 18: if (n != 2) return -1; C.objsym[0] = v[0]; C.objsym[1] = v[1]; return 0;
    case 22: for (int k = 0; k < n; k++) if (!((v[k] >= '0' && v[k] <= '9') || v[k] == '.' || v[k] == ',')) return -1;
             if (!n) return -1; scpy(C.freqs, v, sizeof C.freqs); C.fidx = 0; return 0;
    case 23: if (!num || x < 0 || x > 65535) return -1; C.busy = x; return 0;
    case 24: case 28: case 36: if (!num || x < 0 || x > 1) return -1; if (i == 24) ISC.on = x; else if (i == 28) ISC.igate = x; else ISC.igtx = x; return 0;
    case 25: { int c = 0; for (int k = 0; k < n; k++) if (v[k] == ':') c++; if (!n || c > 1 || n >= (int)sizeof ISC.server) return -1; scpy(ISC.server, v, sizeof ISC.server); return 0; }
    case 26: if (n > 5 || (n && (!num || v[0] == '-'))) return -1; scpy(ISC.pass, v, sizeof ISC.pass); return 0;
    case 27: if (!num || x < 5 || x > 500) return -1; ISC.range = x; return 0;
    case 29: case 30: case 31: case 32: case 33: case 34: case 35:                /* SmartBeaconing: SBR ranges */
        if (!num || x < SBR[i - 29][0] || x > SBR[i - 29][1]) return -1;
        if (i == 29) SBC.fast_kmh = (float)x; else if (i == 30) SBC.slow_kmh = (float)x; else *SBI[i - 31] = x; return 0;
    case 37: if (n && (!num || x < 0 || x > 15)) return -1; ssid_v = n ? x : -1; bc_call(mycall, sizeof mycall, mycall_raw, ssid_v); return 0;
    }
    return -1;
}
static void cfg_load2(const char *b, int n) { char v[48]; for (int i = 11; i < NSK; i++) if (bc_kv(b, n, SKEY[i], v, sizeof v)) cfg_set(i, v); }
static int fq_item(int i, char *o)                                   /* i-th entry of freq= ("144.390,144.800"); 0: none */
{
    const char *s = C.freqs; while (i-- > 0) { while (*s && *s != ',') s++; if (!*s) { o[0] = 0; return 0; } s++; }
    int n = 0; while (s[n] && s[n] != ',' && n < 11) { o[n] = s[n]; n++; } o[n] = 0; return n;
}
static char txstat[64]; static int hfm, g_rate;                     /* hfm: HF packet mode (freq below 30 MHz) */
static void on_frame(void *u, const uint8_t *f, int n, int slicer, int fixed);
static void fq_tune(void)                                         /* the radio to the selected APRS frequency, FM-D (API 27) */
{
    char f[12]; if (!fq_item(C.fidx, f)) return;
    uint32_t ip = 0, fr = 0, fm = 100000; int d = 0;               /* "144.390" -> 144 390 000 Hz */
    for (int k = 0; f[k]; k++) { if (f[k] == '.') { d = 1; continue; } if (!d) ip = ip * 10 + (uint32_t)(f[k] - '0'); else if (fm) { fr += (uint32_t)(f[k] - '0') * fm; fm /= 10; } }
    uint32_t hz = ip * 1000000u + fr; hfm = hz < 30000000u;       /* below 30 MHz: HF packet, 300 Bd 1600 / 1800 Hz, USB-D */
    tx_set_hf(hfm);
    if (g_rate) { struct bm_cfg c = hfm ? bm_cfg_hf300() : bm_cfg_default(); bm_init_cfg(&D->m, (float)g_rate, on_frame, 0, &c); }
    int r = bicat_tune(hz, hfm ? 2 : 1); char *p = ps(txstat, r < 0 ? "tune refused (" : "tuned ");
    if (r < 0) { p = pi(p, r); ps(p, ")"); } else { p = ps(p, f); ps(p, hfm ? " MHz USB-D, HF 300 Bd" : " MHz FM-D"); }
}
static int cfg_save(void)                                          /* 0; -1 card error; -2 BEAST.CFG full (not saved) */
{
    char *in = scratch, *out = scratch + 1024, ex[64]; int n = 0;
    int fd = icap_open("BEAST.CFG", ICAP_O_READ); if (fd >= 0) { n = icap_read(fd, in, BC_MAX); icap_close(fd); if (n < 0) n = 0; }
    int o = bc_save_text(in, n, out, SKEY, NSK, cfg_get, ex, (int)(cfg_extra(ex) - ex));
    if (o < 0) { scpy(txstat, "BEAST.CFG full: not saved", sizeof txstat); return -2; }
    fd = icap_open("BEAST.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, out, (uint32_t)o); icap_close(fd); return w == o ? 0 : -1;
}

/* ---------------------------------------------------------------- transmit: queue, channel check, B-ICAT's gated TX path */
static char txstat[64] = "no transmission yet"; static uint32_t tx_count, tx_hold;
static int tbn, tx_err;                                        /* tbuf: D->tbuf_ */
static void tx_flush(void)
{
    int off = 0;
    while (off < tbn && !tx_err) {
        int k = icap_tx_write(tbuf + off, tbn - off);
        if (k < 0) { tx_err = k; break; } off += k; if (!k) icap_sleep_ms(4);
        if (icap_should_stop()) { tx_err = -1; break; }
    }
    tbn = 0;
}
static void tx_out(void *u, int16_t v) { (void)u; tbuf[tbn++] = v; if (tbn == 256) tx_flush(); }
static int tx_pm, tx_now;                                          /* path (0 path=, 1 direct, 2 WIDE1-1) / "send at once" (BEACON NOW) of the next queued packet; queue_tx consumes both */
static int tx_ig, tx_tag;                                          /* tx_ig: the next queued packet is gated from APRS-IS; tx_tag: the one sending */
static int queue_tx(const char *info)
{
    int ig = tx_ig, pm = tx_pm, now = tx_now; tx_ig = 0; tx_pm = tx_now = 0;   /* one-shot: a refused packet must not leave them for the next */
    if (rx_is) return -1;                                           /* belt and braces: nothing goes out because of an IS packet */
    for (int i = 0; i < NTXQ; i++) if (!TQ[i].used) { scpy(TQ[i].info, info, sizeof TQ[i].info); TQ[i].used = 1; TQ[i].pm = (uint8_t)(pm | (now ? 16 : 0) | (ig ? 32 : 0)); return 0; }
    scpy(txstat, "TX queue full", sizeof txstat); return -1;
}
static int channel_busy(void) { return bm_dcd(&D->m) || (C.busy && ST && ST->smeter >= (uint32_t)C.busy); }   /* packets (DCD) or a signal (busy= S-meter raw, as SYSMON shows it) */
static void tx_raw(const uint8_t *f, int n, const char *path, const char *info);
static void transmit(const char *info, int pm)
{
    if (!mycall[0]) { scpy(txstat, "TX refused: set mycall= in BICAT.CFG", sizeof txstat); return; }
    const char *path = pm == 1 ? "" : pm == 2 ? "WIDE1-1" : C.path;
    uint8_t f[200]; int il = 0; while (info[il]) il++;
    int n = tx_frame(f, sizeof f, mycall, "APZBST", path, (const uint8_t *)info, il);
    if (n < 0) { scpy(txstat, "TX refused: packet too long", sizeof txstat); return; }
    tx_raw(f, n, path, info);
}
static void tx_raw(const uint8_t *f, int n, const char *path, const char *info)   /* info 0: a digipeated frame */
{
    char *p;
    bicat_tx_set_rate(8000);
    int r = icap_tx_begin();
    if (r < 0) { p = ps(txstat, "TX refused ("); p = pi(p, r); ps(p, "): tx=1, FM-D or USB-D, DATA MOD WLAN"); return; }
    struct tx_mod m; tx_mod_init(&m, 8000, 14000); tbn = 0; tx_err = 0;
    for (int i = 0; i < r * 8; i++) tx_out(0, 0);                 /* B-ICAT's key-up time (ms) */
    tx_packet(&m, f, n, C.txdelay, tx_out, 0);
    for (int i = 0; i < 400; i++) tx_out(0, 0);
    tx_flush(); icap_tx_end();
    tx_count++;
    char line[200]; p = ps(line, !info ? "DIGI " : tx_tag ? "IS->RF " : "TX "); if (info) { p = ps(p, mycall); p = ps(p, ">APZBST,"); p = ps(p, path); *p++ = ':'; ps(p, info); } else ps(p, path);
    icap_decode_out(line);
    p = ps(txstat, tx_err ? "TX stopped (" : info ? "sent: " : "digipeated "); if (tx_err) { p = pi(p, tx_err); p = ps(p, ") "); } pn(p, info ? info : path, 40);
    tx_hold = icap_ticks() + 1500;                               /* let digipeaters answer before the next one   */
}
static void tx_service(void)
{
    int now_q = 0; for (int i = 0; i < NTXQ; i++) now_q |= TQ[i].used && (TQ[i].pm & 16);   /* BEACON NOW: at once */
    if ((int32_t)(icap_ticks() - tx_hold) < 0 || (channel_busy() && !now_q)) return;
    if (dg_n) { char who[24]; int q = 0; for (int i = 7; i < 13 && dg_f[i] != 0x40; i++) who[q++] = (char)(dg_f[i] >> 1); who[q] = 0;
                tx_raw(dg_f, dg_n, who, 0); dg_n = 0; dirty = 1; return; }       /* fill-in digi first: it is late already */
    for (int i = 0; i < NTXQ; i++) if (TQ[i].used && (!now_q || (TQ[i].pm & 16))) { TQ[i].used = 0; tx_tag = TQ[i].pm & 32; transmit(TQ[i].info, TQ[i].pm & 15); tx_tag = 0; dirty = 1; return; }
}

/* ---------------------------------------------------------------- own position, motion (from successive GPS fixes), beacons */
static int32_t my_lat, my_lon, pv_lat, pv_lon; static uint8_t my_fix, pv_ok; static float my_kmh; static int my_crs = -1; static uint32_t pv_t;
static struct sb_state SBS = { 0, -1, 0 }; static uint32_t last_beacon, beacons; static int dec_n;   /* dec_n: decay doublings */
static void own_update(void)
{
    if (rt_sim_on()) { rt_sim_step(); return; }                    /* NAV SIM drive: position along the route */
    my_fix = ST && ST->gps_fix; if (!my_fix) return;
    my_lat = ST->lat_e5 * 10; my_lon = ST->lon_e5 * 10;
    uint32_t now = icap_ticks();
    if (!pv_ok) { pv_lat = my_lat; pv_lon = my_lon; pv_t = now; pv_ok = 1; return; }
    if (now - pv_t < 5000) return;
    float km; int b; gc(pv_lat, pv_lon, my_lat, my_lon, &km, &b);
    float h = (now - pv_t) / 3600000.0f; my_kmh = km / h;
    if (km > 0.02f) my_crs = b; else my_kmh = 0;
    pv_lat = my_lat; pv_lon = my_lon; pv_t = now;
}
#include "beastlog.h"
static void beacon_now(void)
{
    char info[110]; int32_t la, lo;
    if (!x_pos(&la, &lo)) { scpy(txstat, "beacon: no GPS fix and no home= (MENU > SET > GPS)", sizeof txstat); return; }
    if (rt_sim_on()) { scpy(txstat, "beacon: off while NAV SIM drives", sizeof txstat); return; }
    int kn = (int)(my_kmh / 1.852f + 0.5f), crs = my_kmh > 3 ? my_crs : -1;
    if (C.compressed) tx_pos_comp(info, la, lo, C.sym[0], C.sym[1], crs, my_kmh / 1.852f, -9999, C.comment[0] ? C.comment : 0, 1);
    else tx_pos_plain(info, la, lo, C.sym[0], C.sym[1], crs, kn, -9999, C.comment[0] ? C.comment : 0, 1);
    if (C.ppath) tx_pm = beacons % 4 == 3 ? 0 : beacons % 2 ? 2 : 1;   /* proportional: direct, WIDE1-1, direct, full path */
    if (C.decay && my_kmh < 3) { if (dec_n < 5) dec_n++; } else dec_n = 0;
    int qr = queue_tx(info); sb_sent(&SBS, icap_ticks(), crs); last_beacon = icap_ticks(); beacons++;
    /* the same beacon to APRS-IS when it was queued for RF (verified login = connected with a passcode; iGate on), with
     * mycall as ig_line writes it. info has no CR / LF: the comment comes from the composer (no control characters) or
     * BEAST.CFG (kv() ends at CR / LF) */
    char *q;
    if (!qr && D->is.verified && ISC.igate && (q = ig_mycall(isline, mycall))) {
        _Static_assert(sizeof info + 16 + 18 <= sizeof isline, "call + >APZBST,TCPIP*: + info + CRLF + NUL fit isline");
        q = ps(q, ">APZBST,TCPIP*:"); q = ps(q, info); q = ps(q, "\r\n"); ais_send(&D->is, isline, (int)(q - isline));
    }
}
static void beacon_service(void)
{
    int32_t la, lo; if (!C.beacon || !x_pos(&la, &lo) || !mycall[0]) return;
    uint32_t now = icap_ticks(), iv = (uint32_t)C.interval << dec_n; if (dec_n && iv > 1800) iv = 1800;
    if (C.beacon == 1) { if (!beacons || now - last_beacon >= iv * 1000u) beacon_now(); }
    else if (sb_check(&SBC, &SBS, now, my_kmh, my_kmh > 3 ? my_crs : -1)) beacon_now();
}

/* ---------------------------------------------------------------- messages: numbers, acks, retries (30 s doubling, 5 tries) */
static uint32_t msgseq;
static struct msg *msg_new(void) { struct msg *m = &D->ms[D->nms++ % NMSG]; uint8_t *z = (uint8_t *)m; for (unsigned i = 0; i < sizeof *m; i++) z[i] = 0; m->t = icap_ticks(); hms_now(m->hms); return m; }
static void msg_info(char *o, const char *to, const char *text, const char *no)
{
    char *p = o; *p++ = ':'; int i = 0; for (; to[i] && i < 9; i++) *p++ = to[i]; for (; i < 9; i++) *p++ = ' '; *p++ = ':';
    p = pn(p, text, 67); if (no && no[0]) { *p++ = '{'; p = ps(p, no); } *p = 0;
}
static void msg_send(const char *to, const char *text)
{
    struct msg *m = msg_new(); scpy(m->from, mycall, sizeof m->from); scpy(m->to, to, sizeof m->to); scpy(m->text, text, sizeof m->text);
    m->out = 1; m->state = 1; m->next = icap_ticks();
    msgseq = msgseq % 99999 + 1; char *p = m->no; pu(p, msgseq);
    dirty = 1;
}
static void msg_service(void)
{
    uint32_t now = icap_ticks();
    for (int i = 0; i < NMSG; i++) {
        struct msg *m = &D->ms[i];
        if (!m->out || m->state != 1 || (int32_t)(now - m->next) < 0) continue;
        if (m->tries >= 5) { m->state = 3; dirty = 1; continue; }
        char info[110]; msg_info(info, m->to, m->text, m->no); queue_tx(info);
        m->tries++; m->next = now + (30000u << (m->tries - 1));
    }
}
static void msg_acked(const char *from, const char *no, int rej)
{
    for (int i = 0; i < NMSG; i++) { struct msg *m = &D->ms[i];
        if (m->out && m->state == 1 && streq(m->to, from) && streq(m->no, no)) { m->state = rej ? 4 : 2; dirty = 1; } }
}

/* an incoming copy of a message already in the list (RF and APRS-IS both carry it; retries): same sender, addressee and
 * number, or without a number the same text (as stored: printable, 67 characters); an unnumbered non-bulletin only within
 * 60 s ("ok" twice in a QSO is two messages), bulletins (periodic re-sends) and numbered messages (retries) without a window */
static int msg_seen(const struct aprs_pkt *k)
{
    for (int i = 0; i < NMSG && i < D->nms; i++) {
        const struct msg *o = &D->ms[i];
        if (o->out || !streq(o->from, k->src.c) || !streq(o->to, k->name) || !streq(o->no, k->msgno)) continue;
        if (k->msgno[0]) return 1;
        if (!o->bln && icap_ticks() - o->t >= 60000u) continue;          /* t in ms */
        int j = 0;
        for (; j < k->textlen && j < (int)sizeof o->text - 1; j++) if (o->text[j] != ((k->text[j] >= 32 && k->text[j] < 127) ? (char)k->text[j] : '.')) break;
        if ((j == k->textlen || j == (int)sizeof o->text - 1) && !o->text[j]) return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- packets */
static int st_idx(const char *call) { for (int i = 0; i < D->nst; i++) if (streq(D->st[i].call, call)) return i; return -1; }
static int st_find(const char *call)
{
    int i = st_idx(call); if (i >= 0) return i;
    if (D->nst < NST) i = D->nst++;
    else IG_VICTIM(D->st, NST, i);                                  /* full: the oldest never heard on RF first (igate.h) */
    uint8_t *z = (uint8_t *)&D->st[i]; for (unsigned k = 0; k < sizeof D->st[i]; k++) z[k] = 0;
    scpy(D->st[i].call, call, sizeof D->st[i].call); D->st[i].first = icap_ticks(); D->st[i].course = -1;
    return i;
}
static void tnc2(const struct aprs_pkt *k, const uint8_t *info, int il, char *o, int on)
{
    char *p = o, *e = o + on - 1;
    p = ps(p, k->src.c); *p++ = '>'; p = ps(p, k->dst.c);
    for (int i = 0; i < k->nvia && p < e - 12; i++) { *p++ = ','; p = ps(p, k->via[i].c); if (k->via[i].h) *p++ = '*'; }
    *p++ = ':';
    for (int i = 0; i < il && p < e; i++) *p++ = (info[i] >= 32 && info[i] < 127) ? (char)info[i] : '.';
    *p = 0;
}
static void on_frame_(void *u, const uint8_t *f, int n, int slicer, int fixed);
/* partial MAP redraw (2026-12-03): a packet that moves a station marks its old and new place; the next packet redraw
 * decodes the map only there and draws the overlays again (they write, not blend: drawing twice changes nothing) */
static int clip_on, clx0, cly0, clx1, cly1, dr_n, dr_full, drx0, dry0, drx1, dry1;
/* a marker + label at (x, y) entirely outside the partial redraw: skip it (anti-aliased text drawn twice gets bolder) */
static int out_clip(int x, int y) { return clip_on && (x + 110 < clx0 || x - 14 > clx1 || y + 14 < cly0 || y - 14 > cly1); }
static void dr_add(const struct station *s);
static void x_rx(const struct aprs_pkt *k, const uint8_t *f, int n, int tome, int newmsg); static void x_prox(struct station *s, int first);
static void on_frame(void *u, const uint8_t *f, int n, int slicer, int fixed) { in_frame = 1; on_frame_(u, f, n, slicer, fixed); in_frame = 0; }
/* APRS-IS (aprsis.h): a line becomes a frame with via IS*, then the normal receive path with rx_is set */
static struct ais_io IS_IO;                                         /* the runtime's net_* entries (filled by is_start: no wrappers) */
/* IS -> RF (igate.h ir_*, spec 4): an APRS message from the internet to a station heard on RF lately goes out as a
 * third-party packet on our path=; before the first one from a sender in 30 min, the sender's position, rebuilt plain
 * from the station table. Runs after on_frame with rx_is clear (queue_tx refuses anything while rx_is is set). */
static int st_ieq(const char *call)                                 /* st_idx, but case-insensitive and "-0" = none (the line's calls are raw); never an object / item */
{ for (int i = 0; i < D->nst; i++) if (D->st[i].type != AT_OBJECT && D->st[i].type != AT_ITEM && ig_call_eq(call, D->st[i].call)) return i; return -1; }
static void is_to_rf(const struct ir_line *x)
{
    if (!x->to[0]) return;                                          /* not a message */
    uint32_t now = icap_ticks(); uint16_t m = (uint16_t)(now / 60000u);
    int a = st_ieq(x->to), s = st_ieq(x->src), local = a >= 0 && ir_local(D->st[a].rfm, D->st[a].rfh, D->st[a].ism, m)
        && !(s >= 0 && ir_local(D->st[s].rfm, 0, 0, m));            /* sender heard on RF lately: both are local, no gating */
    if (ir_check(&D->ir, x, mycall, ISC.igtx && ISC.igate && ISC.pass[0], D->is.st == AIS_UP && D->is.verified, local, now) != IR_OK) return;
    char info[sizeof TQ[0].info], pinfo[sizeof TQ[0].info];
    if (ir_third(info, sizeof info, x->src, x->dst, x->info, x->in, mycall) <= 0) { D->ir.dropped++; return; }   /* > 110 B: no position either */
    int room = 0; for (int i = 0; i < NTXQ; i++) room += !TQ[i].used;
    if (room >= 2 && s >= 0 && D->st[s].has_pos && ir_pos_due(D->st[s].gpm, m) && ir_sym_ok(D->st[s].symtab, D->st[s].sym[0])) {
        /* the message is sure to follow; sender not heard on RF lately (above); a stored symbol that is no symbol (NMEA:
         * 0, 0; the parser copies them unchecked) would cut the position at a NUL in queue_tx: no position, the message goes */
        struct station *p = &D->st[s]; char pos[40];
        int pl = tx_pos_plain(pos, p->lat, p->lon, p->symtab, p->sym[0], -1, 0, -9999, 0, 0);
        if (ir_printable(pos, pl) && ir_third(pinfo, sizeof pinfo, x->src, "APRS", pos, pl, mycall) > 0) { tx_ig = 1; if (queue_tx(pinfo) == 0) p->gpm = (uint16_t)(m + 1); }
    }
    tx_ig = 1;
    if (queue_tx(info) == 0) ir_mark(&D->ir, x, now); else D->ir.dropped++;
}
static void on_is_line(void *u, const char *l, int n)
{
    (void)u; uint8_t f[300]; int fl = ais_to_ax25(l, n, f, sizeof f); if (fl <= 0) return;
    struct ir_line x; int ok = ir_split(l, n, &x);
    rx_is = (uint8_t)(ok && ir_native(&x) ? 2 : 1);                 /* 2: an internet station (struct station ism) */
    on_frame(0, f, fl, 0, 0); rx_is = 0;
    if (ok && ISC.igtx) is_to_rf(&x);
}
static void is_start(void)                                          /* at start and after the IS settings change: closes first */
{
    uint32_t t = icap_ticks();
    IS_IO.status = icap__svc->net_status; IS_IO.open = icap__svc->net_open; IS_IO.send = icap__svc->net_send;
    IS_IO.recv = icap__svc->net_recv; IS_IO.close = icap__svc->net_close;
    ais_enable(&D->is, 0, t);
    ais_config(&D->is, &IS_IO, ISC.server, mycall, ISC.pass, ISC.range);
    ais_enable(&D->is, ISC.on && mycall[0], t);
}
static void is_service(void)
{
    int32_t la, lo; int have = x_pos(&la, &lo);
    audio_pump();                                                   /* the connect's 800 ms budget starts with an empty RX ring */
    ais_tick(&D->is, icap_ticks(), have, la, lo, on_is_line, 0);
}
static void dev_service(void)
{
    while (D->ndevq > 0) {
        int q = --D->ndevq; struct aprs_pkt k;
        if (!aprs_parse(D->devq[q].f, D->devq[q].n, &k)) continue;
        for (int i = 0; i < D->nst; i++) if (streq(D->st[i].call, D->devq[q].call)) { if (!D->st[i].dev[0]) { dev_lookup(&k, D->st[i].dev, sizeof D->st[i].dev); if (!D->st[i].dev[0]) scpy(D->st[i].dev, "-", 2); } break; }
    }
}
static void on_frame_(void *u, const uint8_t *f, int n, int slicer, int fixed)
{
    (void)u; (void)slicer;
    struct aprs_pkt k;
    if (!aprs_parse(f, n, &k)) return;
    D->packets++;
    uint32_t now = icap_ticks();
    char line[300]; int a = 14; while (a < n && !(f[a - 1] & 1)) a += 7;
    tnc2(&k, f + a + 2, n - a - 2, line, sizeof line);
    icap_decode_out(line);                                          /* B-ICAT's daily log (and its decode list)    */
    /* heard list */
    struct heard *h = &D->hd[D->nhd++ % NHEARD]; h->t = now; hms_now(h->hms);
    const char *who = (k.type == AT_OBJECT || k.type == AT_ITEM) && k.name[0] ? k.name : k.src.c;
    scpy(h->call, who, sizeof h->call);
    {   char *p = h->line; p = pn(p, k.src.c, 9); while (p < h->line + 10) *p++ = ' ';
        p = pn(p, rx_is ? "IS" : k.heard < 0 ? "DIR" : k.via[k.heard].c, 9); while (p < h->line + 20) *p++ = ' ';
        p = pn(p, aprs_type_name[k.type], 8); while (p < h->line + 29) *p++ = ' ';
        int tl = k.textlen; const uint8_t *t = k.text;
        if (k.type == AT_MSG || k.type == AT_BULLETIN || k.type == AT_ACK) { p = ps(p, ">"); p = pn(p, k.name, 9); *p++ = ' '; }
        for (int i = 0; i < tl && p < h->line + sizeof h->line - 1; i++) *p++ = (t[i] >= 32 && t[i] < 127) ? (char)t[i] : '.';
        *p = 0; }
    /* station (objects / items under their own name) */
    if (k.has_pos || k.type == AT_STATUS || k.type == AT_MSG || k.type == AT_WX) {
        struct station *s = &D->st[st_find(who)];
        if ((s->type == AT_OBJECT || s->type == AT_ITEM) != (k.type == AT_OBJECT || k.type == AT_ITEM))
            s->rfm = s->ism = s->gpm = 0, s->rfh = 0;                  /* object <-> station of the same name: the stamps were the
                                                                       other one's (an RF object must not make an internet station local) */
        s->last = now; s->count++; s->type = k.type;
        { uint16_t m = (uint16_t)(now / 60000u);                      /* heard on both: an RF via stays 30 min */
          if (!rx_is && !k.third) { s->rfm = (uint16_t)(m + 1); s->rfh = (uint8_t)ig_hops(&k); }   /* m + 1: 0 = never heard on RF;
                                                                       not the inner sender of a third-party packet */
          if (rx_is == 2) s->ism = (uint16_t)(m + 1);                   /* an internet station (on_is_line) */
          if ((!rx_is && !k.third) || !s->rfm || (uint16_t)(m + 1 - s->rfm) >= 30)   /* RF sets it; IS / third-party only without a recent RF via */
              scpy(s->via, rx_is ? "IS" : k.third ? "3rd" : k.heard < 0 ? "direct" : k.via[k.heard].c, sizeof s->via); }
        if (k.has_pos) {
            uint16_t nm = (uint16_t)(now / 60000u);
            if (s->has_pos && (s->lat != k.lat || s->lon != k.lon)) {
                /* trail of up to NTRK earlier points spread over the last 24 h: drop expired points, and when full the
                 * point whose neighbours are closest in time (the track keeps its shape over the whole day) */
                int j = 0; while (j < s->ntrk && (uint16_t)(nm - s->tmin[j]) > 1440) j++;
                if (j) { for (int q = j; q < s->ntrk; q++) { s->tlat[q - j] = s->tlat[q]; s->tlon[q - j] = s->tlon[q]; s->tmin[q - j] = s->tmin[q]; } s->ntrk = (uint8_t)(s->ntrk - j); }
                if (s->ntrk == NTRK) {
                    int bi = 1; uint16_t bg = 0xffff;
                    for (int q = 1; q < NTRK - 1; q++) { uint16_t g = (uint16_t)(s->tmin[q + 1] - s->tmin[q - 1]); if (g < bg) { bg = g; bi = q; } }
                    for (int q = bi; q < NTRK - 1; q++) { s->tlat[q] = s->tlat[q + 1]; s->tlon[q] = s->tlon[q + 1]; s->tmin[q] = s->tmin[q + 1]; }
                    s->ntrk--;
                }
                s->tlat[s->ntrk] = s->lat; s->tlon[s->ntrk] = s->lon; s->tmin[s->ntrk] = s->pmin; s->ntrk++;
            }
            s->pmin = nm;
            pl_add(s->call, k.lat, k.lon, k.has_alt ? k.alt_m : 0, k.has_speed ? (int)(k.speed_kmh + 0.5f) : -1, k.has_course ? k.course : -1, k.sym);
            if (tab == 4) dr_add(s);                                 /* old place */
            s->lat = k.lat; s->lon = k.lon; s->has_pos = 1; s->sym[0] = k.sym; s->symtab = k.symtab;
            s->has_spd = k.has_speed; s->kmh = k.speed_kmh; s->course = k.has_course ? k.course : -1;
            if (k.has_alt) { s->alt = k.alt_m; s->has_alt = 1; }
            if (tab == 4) dr_add(s);                                 /* new place */
            x_prox(s, s->count == 1);
        }
        if (k.has_wx) {
            s->has_wx = 1; s->wt = k.wx.temp_f; s->wdir = k.wx.wdir; s->wspd = k.wx.wspd_mph; s->wgust = k.wx.gust_mph;
            s->whum = k.wx.hum; s->wrain = k.wx.rain1h; s->wbaro = k.wx.baro;
        }
        if (k.has_pos) s->mice = (uint8_t)(k.mice_msg >= 0 ? k.mice_msg + 1 : 0);
        if (k.textlen > 0 && k.type != AT_MSG) { int j = 0; for (; j < k.textlen && j < (int)sizeof s->text - 1; j++) s->text[j] = (k.text[j] >= 32 && k.text[j] < 127) ? (char)k.text[j] : '.'; s->text[j] = 0; }
        if (!s->dev[0] && D->ndevq < 4) {                           /* once per station, from the card, later */
            int q = D->ndevq++; D->devq[q].n = (uint16_t)n; for (int j = 0; j < n; j++) D->devq[q].f[j] = f[j]; scpy(D->devq[q].call, s->call, sizeof D->devq[q].call);
        }
    }
    /* messages: acks for mine, ack and keep messages to me (once per number), keep the rest as monitor traffic */
    int tome = mycall[0] && streq(k.name, mycall), newmsg = 0;
    if ((k.type == AT_ACK || k.type == AT_REJ) && tome) msg_acked(k.src.c, k.msgno, k.type == AT_REJ);
    if (k.type == AT_MSG && tome && k.ackno[0]) msg_acked(k.src.c, k.ackno, 0);          /* reply-ack                 */
    if (k.type == AT_MSG || k.type == AT_BULLETIN) {
        if (tome && k.msgno[0]) {
            char info[40]; msg_info(info, k.src.c, "ack", 0); { char *p = info; while (*p) p++; ps(p, k.msgno); }
            /* "ackNN": msg_info wrote ":CALL     :ack", the number follows */
            queue_tx(info);
        }
        if (!msg_seen(&k)) {
            newmsg = 1; struct msg *m = msg_new();
            scpy(m->from, k.src.c, sizeof m->from); scpy(m->to, k.name, sizeof m->to); scpy(m->no, k.msgno, sizeof m->no);
            int j = 0; for (; j < k.textlen && j < (int)sizeof m->text - 1; j++) m->text[j] = (k.text[j] >= 32 && k.text[j] < 127) ? (char)k.text[j] : '.'; m->text[j] = 0;
            m->tome = (uint8_t)tome; m->bln = k.type == AT_BULLETIN; m->is = rx_is != 0;
        }
    }
    /* RX iGate (igate.h): RF only, never a frame the decoder repaired; marked as gated only once it was sent */
    if (!rx_is && !fixed && D->is.st == AIS_UP && ig_check(&D->ig, &k, mycall, ISC.igate && ISC.pass[0], D->is.verified, now) == IG_OK) {
        int ln = ig_line(isline, sizeof isline, &k, mycall);
        if (ln > 0 && ais_send(&D->is, isline, ln) == 0) ig_mark(&D->ig, &k, now);
    }
    x_rx(&k, f, n, tome, newmsg);
    pdirty = 1;                                                     /* a packet: redraw soon (the MAP: within 3 s) */
}

/* ---------------------------------------------------------------- drawing */
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x1c)
#define C_BAR  GFX_ARGB(0xff, 0x1c, 0x28, 0x3a)
#define C_KEY  GFX_ARGB(0xff, 0x26, 0x34, 0x48)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x90, 0x9a, 0xa8)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_GRN  GFX_ARGB(0xff, 0x40, 0xe0, 0x60)
#define C_RED  GFX_ARGB(0xff, 0xff, 0x50, 0x50)
#define C_SEL  GFX_ARGB(0xff, 0x2a, 0x4a, 0x7a)
#ifdef BEAST_UI
#undef C_BG
#undef C_BAR
#undef C_KEY
#undef C_TXT
#undef C_DIM
#undef C_ACC
#undef C_GRN
#undef C_RED
#undef C_SEL
#define C_BG TH[T_BG]
#define C_BAR TH[T_SURF]
#define C_KEY TH[T_KEY]
#define C_TXT TH[T_TXT]
#define C_DIM TH[T_DIM]
#define C_ACC TH[T_ACC]
#define C_GRN TH[T_GRN]
#define C_RED TH[T_RED]
#define C_SEL TH[T_SEL]
#include "beastui.h"
#endif
static const char *const TABS[] = { "MAP", "NAV", "HEARD", "STATIONS", "MSG", "BEACON", "EXIT" };
static const int TABID[] = { 4, 5, 0, 1, 2, 3, -1 };  /* tab ids: 0 heard 1 stations 2 msg 3 beacon 4 map 5 nav */
#define NTAB 7
#define TABW 68
static int norder;                                                 /* order: D->order_ */
static int btn_at(int x, int y, int n);
static char conv[10];                                             /* conversation view: the other station        */
#ifndef BEAST_UI
static void title(void)
{
    char t[96], *p = t;
    gfx_fill(&S, 0, 0, W, LIST_Y - 1, C_BAR);
    gfx_text(&S, 4, 1, "BillyBEAST", GFX_FONT_S, C_ACC);
    p = ps(p, "pk "); p = pu(p, D->packets); p = ps(p, " st "); p = pu(p, (uint32_t)D->nst); p = ps(p, " tx "); p = pu(p, tx_count); p = ps(p, "  ");
    if (my_fix) { p = pdeg(p, my_lat, 1); *p++ = ' '; p = pdeg(p, my_lon, 0); } else p = ps(p, "GPS: no fix");
    gfx_text(&S, 92, 1, t, GFX_FONT_S, C_DIM);
    gfx_text(&S, W - 44, 1, "UP DN", GFX_FONT_S, C_TXT);
}
static void tabs(void)
{
    for (int i = 0; i < NTAB; i++) {
        int x = i * TABW + (i == NTAB - 1 ? W - NTAB * TABW : 0), w0 = i == NTAB - 1 ? W - x : TABW;
        gfx_fill(&S, x + 1, TAB_Y, w0 - 2, H - TAB_Y, TABID[i] == tab && card < 0 && !conv[0] ? C_SEL : C_BAR);
        int w = gfx_text_w(TABS[i], GFX_FONT_S); gfx_text(&S, x + (w0 - w) / 2, TAB_Y + 10, TABS[i], GFX_FONT_S, C_TXT);
    }
}
static void button(int i, int n, const char *t, gfx_px c)          /* button i of n across the row above the tabs */
{
    int w = W / n, x = i * w, y = LIST_Y + 2 + (ROWS - 1) * ROW_H - 2;
    gfx_fill(&S, x + 2, y, w - 4, ROW_H + 2, C_KEY); int tw = gfx_text_w(t, GFX_FONT_S); gfx_text(&S, x + (w - tw) / 2, y + 1, t, GFX_FONT_S, c);
}
#endif
static int x_far(const struct station *s) { float km; int b; return C.range && s->has_pos && dist_brg(s->lat, s->lon, &km, &b) && km > C.range; }
static int st_pass(const struct station *s)
{
    if (x_far(s)) return 0;
    switch (sfilt) { case 1: return s->has_spd && s->kmh > 3; case 2: return s->has_wx; case 3: return s->type == AT_OBJECT || s->type == AT_ITEM; }
    return 1;
}
static void sort_stations(void)
{
    norder = 0; for (int i = 0; i < D->nst; i++) if (st_pass(&D->st[i])) order[norder++] = i;
    for (int i = 1; i < norder; i++) { int v = order[i], j = i; while (j > 0 && D->st[order[j - 1]].last < D->st[v].last) { order[j] = order[j - 1]; j--; } order[j] = v; }
}
static void row(int r, const char *s, gfx_px c) { gfx_text(&S, 4, LIST_Y + 2 + r * ROW_H, s, GFX_FONT_S, c); }
static const char *mstate(const struct msg *m) { return m->state == 1 ? (m->tries ? "retry" : "queued") : m->state == 2 ? "ACK" : m->state == 3 ? "no ack" : m->state == 4 ? "REJ" : ""; }

static void x_card(const struct station *s, int *r);
#ifndef BEAST_UI
static void draw_card(void)
{
    struct station *s = &D->st[card]; char t[100], *p; int r = 0; uint32_t now = icap_ticks();
    p = ps(t, s->call); p = ps(p, "   symbol "); *p++ = s->symtab ? s->symtab : ' '; *p++ = s->sym[0] ? s->sym[0] : ' '; *p = 0;
    p = ps(p, "   "); p = pu(p, s->count); p = ps(p, " packets, last "); age(p, now - s->last);
    row(r++, t, C_ACC);
    if (s->dev[0] && s->dev[0] != '-') { p = ps(t, "device  "); ps(p, s->dev); row(r++, t, C_TXT); }
    p = ps(t, "heard   "); ps(p, s->via); row(r++, t, C_TXT);
    if (s->has_pos) {
        p = ps(t, "pos     "); p = pdeg(p, s->lat, 1); p = ps(p, "  "); pdeg(p, s->lon, 0); row(r++, t, C_TXT);
        float km; int b;
        if (dist_brg(s->lat, s->lon, &km, &b)) { p = ps(t, "from me "); p = pu(p, (uint32_t)km); *p++ = '.'; p = pu(p, (uint32_t)(km * 10) % 10); p = ps(p, " km  bearing "); p = pu(p, (uint32_t)b); ps(p, " deg"); row(r++, t, C_TXT); }
        p = ps(t, "moving  ");
        if (s->has_spd) { p = pu(p, (uint32_t)(s->kmh + 0.5f)); p = ps(p, " km/h"); }
        if (s->course >= 0) { p = ps(p, "  course "); p = pu(p, (uint32_t)s->course); }
        if (s->has_alt) { p = ps(p, "  alt "); p = pi(p, s->alt); p = ps(p, " m"); }
        row(r++, t, C_TXT);
        if (s->mice) { p = ps(t, "Mic-E   "); ps(p, s->mice <= 8 ? aprs_mice_msg[s->mice - 1] : "Custom"); row(r++, t, s->mice == 1 ? C_RED : C_TXT); }
        if (s->ntrk) { p = ps(t, "track   "); p = pu(p, s->ntrk); ps(p, " earlier positions kept"); row(r++, t, C_DIM); }
    }
    if (s->text[0]) { p = ps(t, "text    "); ps(p, s->text); row(r++, t, C_TXT); }
    x_card(s, &r);
    if (gpx_msg[0]) row(ROWS - 2, gpx_msg, C_GRN);
    button(0, 6, "BACK", C_TXT); button(1, 6, "MESSAGE", C_ACC); button(2, 6, "ON MAP", s->has_pos ? C_ACC : C_DIM); button(3, 6, "NAV TO", s->has_pos ? C_GRN : C_DIM);
    button(4, 6, "LOS", s->has_pos ? C_ACC : C_DIM); button(5, 6, "GPX", s->has_pos ? C_ACC : C_DIM);
}
#endif
static void draw_conv(void)
{
    char t[100], *p; int r = 0;
    p = ps(t, "Conversation with "); p = ps(p, conv); row(r++, t, C_ACC);
    for (int k = 0; k < NMSG && r < ROWS - 1; k++) {                /* oldest first, the last ones that fit         */
        int idx = (D->nms - NMSG + k); if (idx < 0) continue;
        struct msg *m = &D->ms[idx % NMSG];
        int mine = m->out && streq(m->to, conv), theirs = !m->out && streq(m->from, conv) && (m->tome || streq(m->to, mycall));
        if (!mine && !theirs) continue;
        p = ps(t, m->hms); p = ps(p, mine ? " > " : " < "); p = pn(p, m->text, 44);
        if (mine) { p = ps(p, "  ["); p = ps(p, mstate(m)); ps(p, "]"); }
        row(r++, t, mine ? (m->state == 2 ? C_GRN : m->state >= 3 ? C_RED : C_DIM) : C_TXT);
    }
    button(0, 2, "BACK", C_TXT); button(1, 2, "REPLY", C_ACC);
}

/* ---------------------------------------------------------------- compose: own on-screen keyboard (+ PC keyboard over CI-V) */
/* CP (the composer): D->CP_ */
static const char *const KL[3][4] = {
    { "1234567890", "qwertyuiop", "asdfghjkl@", "zxcvbnm,.?" },
    { "1234567890", "QWERTYUIOP", "ASDFGHJKL@", "ZXCVBNM,.?" },
    { "1234567890", "!\"#$%&'()*", "+-/:;<=>_@", "[]^`\\,.?!-" } };   /* no { } | ~ (APRS message rules) */
#define KY 92
#define KH 30
static int cp_max(int f) { if (CP.kind == 5) return f ? 43 : 9; if (CP.kind == 3) return f ? 30 : 0; if (CP.kind == 4) return f ? 43 : 0; return f == 0 ? (CP.kind == 0 ? 9 : 43) : 67 - (CP.kind == 0 ? 0 : CP.kind == 1 ? CP.len[0] + 1 : CP.len[0] + 5); }
static void compose(int kind, const char *to)
{
    uint8_t *z = (uint8_t *)&CP; for (unsigned i = 0; i < sizeof CP; i++) z[i] = 0;
    CP.on = 1; CP.kind = kind; if (kind == 3 || kind == 4) CP.sel = 1;   /* one-field editors start on the text */ if (to) { scpy(CP.f[0], to, sizeof CP.f[0]); while (CP.f[0][CP.len[0]]) CP.len[0]++; CP.sel = 1; }
    dirty = 1;
}
static void cp_char(int c)
{
    int f = CP.sel;
    if (c == 8) { if (CP.len[f]) CP.f[f][--CP.len[f]] = 0; return; }
    if (c < 32 || c > 126 || c == '{' || c == '}' || c == '|' || c == '~') return;
    if (f == 0 && CP.kind == 0 && c >= 'a' && c <= 'z') c -= 32;     /* call signs in capitals */
    if (CP.len[f] < cp_max(f)) { CP.f[f][CP.len[f]++] = (char)c; CP.f[f][CP.len[f]] = 0; }
}
static void x_object(const char *name, const char *text);
static void cp_send(void)
{
    char text[80], *p = text;
    if (CP.kind == 3) { if (nav_to_text(CP.f[1])) { CP.on = 0; tab = 5; } return; }
    if (CP.kind == 5) { if (!CP.len[0]) return; x_object(CP.f[0], CP.f[1]); CP.on = 0; return; }
    if (CP.kind == 4) { if (cfg_set(CP.key, CP.f[1])) { char *q = ps(CP.f[0], "invalid - "); pn(q, SHELP[CP.key], 58); CP.len[0] = 0; return; }
        cfg_save(); CP.on = 0; if ((CP.key >= 24 && CP.key <= 27) || CP.key == 37) is_start(); return; }
    if (!CP.len[0] || !CP.len[1]) return;
    if (CP.kind == 0) { ps(text, CP.f[1]); msg_send(CP.f[0], text); scpy(conv, CP.f[0], sizeof conv); }
    else if (CP.kind == 1) { p = ps(p, CP.f[0]); *p++ = ' '; ps(p, CP.f[1]); msg_send(C.email, text); scpy(conv, C.email, sizeof conv); }
    else { p = ps(p, "SMS "); p = ps(p, CP.f[0]); *p++ = ' '; ps(p, CP.f[1]); msg_send(C.winlink, text); scpy(conv, C.winlink, sizeof conv); }
    CP.on = 0; tab = 2; card = -1;
}
static void draw_compose(void)
{
    static const char *const T[] = { "NEW MESSAGE", "E-MAIL via the EMAIL gateway", "WINLINK SMS via WLNK-1", "GO TO: address, town, place, fuel / hotel ..., grid, lat,lon", "SETTING",
                                     "OBJECT at the MAP centre (text DELETE removes it)" };
    static const char *const L0[] = { "To   ", "Addr ", "Addr ", "e.g. 123 Main St, Huntsville   fuel   EM63nm   ", "", "Name " };
    char t[100], *p;
    gfx_fill(&S, 0, 0, W, H, C_BG); gfx_fill(&S, 0, 0, W, 18, C_BAR); gfx_text(&S, 4, 1, T[CP.kind], GFX_FONT_S, C_ACC);
    if (CP.kind == 4) gfx_text(&S, 4 + 8 * 8, 1, SKEY[CP.key], GFX_FONT_S, C_TXT);
    for (int f = 0; f < 2; f++) {
        int y = 24 + f * 32; gfx_fill(&S, 2, y - 2, W - 4, 28, f == CP.sel ? C_SEL : C_KEY);
        p = ps(t, f ? "Text " : L0[CP.kind]); p = ps(p, CP.f[f]); if (f == CP.sel) ps(p, "_");
        int sk = (int)(p - t) > 58 ? (int)(p - t) - 58 : 0;
        gfx_text(&S, 6, y + 4, t + sk, GFX_FONT_S, C_TXT);
    }
    p = ps(t, "chars left "); p = pi(p, cp_max(1) - CP.len[1]); ps(p, "   (PC keyboard: Tab field, Enter send, Esc cancel)");
    gfx_text(&S, 4, 74, t, GFX_FONT_S, C_DIM);
    for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
        int x = c * 48, y = KY + r * KH; char k[2] = { KL[CP.layer][r][c], 0 };
        gfx_fill(&S, x + 2, y + 2, 44, KH - 4, C_KEY); gfx_text(&S, x + 20, y + 7, k, GFX_FONT_S, C_TXT);
    }
    static const char *const B[] = { "SHIFT", "#+=", "SPACE", "DEL", "SEND", "CANCEL" }; static const int BX[] = { 0, 64, 128, 256, 320, 400, 480 };
    for (int i = 0; i < 6; i++) { int y = KY + 4 * KH; gfx_fill(&S, BX[i] + 2, y + 2, BX[i + 1] - BX[i] - 4, KH + 2, i == 4 ? C_SEL : C_KEY);
        int tw = gfx_text_w(B[i], GFX_FONT_S); gfx_text(&S, BX[i] + (BX[i + 1] - BX[i] - tw) / 2, y + 9, B[i], GFX_FONT_S, i == 4 ? C_ACC : C_TXT); }
}
static void cp_touch(int x, int y)
{
    if (y >= 22 && y < 54) { if (CP.kind < 3 || CP.kind == 5) CP.sel = 0; return; } if (y >= 54 && y < 86) { CP.sel = 1; return; }
    if (y >= KY && y < KY + 4 * KH) { int r = (y - KY) / KH, c = x / 48; if (c > 9) c = 9; cp_char(KL[CP.layer][r][c]); if (CP.layer == 1) CP.layer = 0; return; }
    if (y >= KY + 4 * KH) {
        if (x < 64) CP.layer = CP.layer == 1 ? 0 : 1; else if (x < 128) CP.layer = CP.layer == 2 ? 0 : 2;
        else if (x < 256) cp_char(' '); else if (x < 320) cp_char(8); else if (x < 400) cp_send(); else CP.on = 0;
    }
}


/* ---------------------------------------------------------------- MAP: packs TOPO.MAP / SAT.MAP / RELIEF.MAP (tools/mkmaps.py),
 * Web-Mercator 256 px tiles, 8-bit palette, PackBits rows; drawn row by row into the screen (no tile buffer) */
#define MAP_Y LIST_Y
#ifdef BEAST_UI
#define MAP_H 160                                                  /* MAP_Y + MAP_H / 2 = 100, as the web tour's toScreen */
#else
#define MAP_H (TAB_Y - 2 * ROW_H - 4 - MAP_Y)                     /* the button row stays below the map          */
#endif
static const char *const MAPN[5] = { "TOPO", "SAT", "RELIEF", "HEIGHT", "ROADS" };
#define NLAYER 5
static struct { int layer, z, follow, fd, open_layer, z0, z1, ok, roads, ver; double cx, cy; } MP = { 0, 10, 1, -1, -1 };   /* palette + zoom table: D->mpal / D->mzt (heap) */
/* map tile buffers: D->mu in the heap (see struct db) */
#define mbuf (D->mu.a.buf)
#define moffs (D->mu.a.offs)
static float flog(float x)                                       /* natural log, x > 0, ~1e-6 relative */
{
    union { float f; uint32_t u; } v = { x }; int e = (int)((v.u >> 23) & 255) - 127; v.u = (v.u & 0x7fffff) | 0x3f800000;
    float m = v.f; if (m > 1.41421356f) { m *= 0.5f; e++; }
    float t = (m - 1) / (m + 1), t2 = t * t;
    return e * 0.69314718f + 2 * t * (1 + t2 * (1.0f / 3 + t2 * (1.0f / 5 + t2 * (1.0f / 7 + t2 / 9))));
}
static void merc(int32_t lat, int32_t lon, int z, double *x, double *y)   /* global pixel coordinates at zoom z */
{
    double n = 256.0 * (double)(1u << z), la = lat / 1e6 * 0.017453292519943;
    if (la > 1.484) la = 1.484; if (la < -1.484) la = -1.484;
    float sn = bm_sin((float)la);
    *x = (lon / 1e6 + 180.0) / 360.0 * n;
    *y = (0.5 - 0.5 * flog((1 + sn) / (1 - sn)) / (2 * 3.14159265358979)) * n;
}
/* ---- map packs (docs/BILLYBEAST_PROPOSAL.md 4 / 4a). A pack is one file per region and layer, flat in \IC-705\Apps
 * until the MAPS\ folders (API 14): <ID><LAYER>.MAP, e.g. ALTOPO.MAP, USSAT.MAP, HMSAT.MAP (home detail), ALELEV.MAP;
 * repeaters <ID>RPT.TXT. The old single files (TOPO.MAP ... ELEV.MAP, RPT.TXT) are region "--". The list lives in
 * MAPS.TXT (id, layer, zooms, on/off); CHECK MAPS (SETTINGS > MAPS) or a pack that no longer opens rebuilds it.
 * Tiles: the finest pack that holds the tile wins (sorted by top zoom, then by area); a pack without that tile falls
 * through to the next, so past a state's edge the US base shows. One map file is open at a time (apps get 4 handles). */
#define PK_ELEV 5
#define PK_RPT 6
static const char *const PKL[7] = { "TOPO", "SAT", "RELIEF", "HEIGHT", "ROADS", "ELEV", "RPT" };
static const char PKID[] = "--USNAHMALAKAZARCACOCTDEDCFLGAHIIAIDILINKSKYLAMEMDMAMIMNMSMOMTNENVNHNJNMNYNCNDOHOKORPARISCSDTNTXUTVTVAWAWVWIWY";
#define PK (D->pk_)                                                 /* pack table: in the heap (struct db) since 2026-12-03 */
static int npk, pk_cur = -1, pk_scan_ms;
static char *pk_name(char *o, const char *id, int layer, int fold)  /* fold: MAPS\\<ID>\\<LAYER> (API 25), else flat */
{
    if (fold) { o = ps(o, "MAPS\\"); *o++ = id[0]; *o++ = id[1]; *o++ = '\\'; }
    else if (id[0] != '-') { *o++ = id[0]; *o++ = id[1]; }
    o = ps(o, PKL[layer]); return ps(o, layer == PK_RPT ? ".TXT" : ".MAP");
}
#define PKN(o, k) pk_name(o, (k)->id, (k)->layer, (k)->spare)
static uint32_t rd32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static int pk_probe(const char *id, int layer, struct pk *k)        /* 1: the file opens and its header fits the layer */
{
    char nm[24]; int fold = id[0] != '-'; pk_name(nm, id, layer, fold); int fd = fold ? icap_open(nm, ICAP_O_READ) : -1;
    if (fd < 0) { fold = 0; pk_name(nm, id, layer, 0); fd = icap_open(nm, ICAP_O_READ); } if (fd < 0) return 0;
    uint8_t h[64]; int ok = 0; k->id[0] = id[0]; k->id[1] = id[1]; k->id[2] = 0; k->layer = (uint8_t)layer; k->spare = (uint8_t)fold;
    if (layer == PK_RPT) { k->z0 = 0; k->z1 = 30; k->x0 = k->y0 = 0; k->x1 = k->y1 = 0xffffffffu; ok = 1; }
    else if (icap_read(fd, h, 64) == 64) {
        if (layer == PK_ELEV && h[0] == 'B' && h[1] == 'E') { k->z0 = 3; k->z1 = h[8]; k->x0 = rd32(h + 12); k->y0 = rd32(h + 16);
            k->x1 = k->x0 + rd32(h + 20); k->y1 = k->y0 + rd32(h + 24); ok = 1; }
        else if (layer < 4 && h[0] == 'B' && h[1] == 'M' && (h[4] == 2 || h[4] == 3) && h[9] >= h[8]) {
            uint8_t e[20]; k->z0 = h[8]; k->z1 = h[9]; bicat_f_seek(fd, rd32(h + 32) + 20u * (uint32_t)(h[9] - h[8]));
            if (icap_read(fd, e, 20) == 20) { k->x0 = rd32(e); k->y0 = rd32(e + 4); k->x1 = k->x0 + rd32(e + 8); k->y1 = k->y0 + rd32(e + 12); ok = 1; } }
    }
    icap_close(fd); return ok;
}
static void pk_sort(void)                                          /* finest first: top zoom, then the smaller area */
{
    for (int i = 1; i < npk; i++) for (int j = i; j > 0; j--) {
        struct pk *a = &PK[j - 1], *b = &PK[j];
        float aa = (float)(a->x1 - a->x0) * (float)(a->y1 - a->y0) / (float)(1u << a->z1) / (float)(1u << a->z1);
        float ab = (float)(b->x1 - b->x0) * (float)(b->y1 - b->y0) / (float)(1u << b->z1) / (float)(1u << b->z1);
        if (a->z1 > b->z1 || (a->z1 == b->z1 && aa <= ab)) break;
        struct pk t = *a; *a = *b; *b = t;
    }
}
static void maps_save(void)                                        /* MAPS.TXT: what is on the card, and which packs are on */
{
    int fd = icap_open("MAPS.TXT", ICAP_O_WRITE); if (fd < 0) return;
    char t[64], *p = ps(t, "# BillyBEAST map packs (CHECK MAPS rebuilds this; on=0 hides a pack)\r\n"); icap_write(fd, t, (uint32_t)(p - t));
    for (int i = 0; i < npk; i++) { struct pk *k = &PK[i]; p = ps(t, k->id); *p++ = ' '; p = ps(p, PKL[k->layer]); p = ps(p, " z"); p = pu(p, k->z0);
        *p++ = '-'; p = pu(p, k->z1); p = ps(p, " on="); p = pu(p, k->on); p = ps(p, "\r\n"); icap_write(fd, t, (uint32_t)(p - t)); }
    icap_close(fd);
}
static int pk_ids(char *ids)                                       /* regions on the card from the folder listings (API 25): "--" + pairs; < 0: no listing */
{
    struct bicat_appent e[96]; int ni = 0, n = bicat_dir_list("", e, 96); if (n < 0) return -1;
    ids[ni++] = '-'; ids[ni++] = '-';
    for (int i = 0; i < n && ni < 118; i++) { const char *m = e[i].name; int k = 0; while (m[k]) k++;
        if (k >= 9 && m[k - 4] == '.' && !(e[i].rsv[0] & 0x10)) for (int l = 0; l < 7; l++) { const char *q = PKL[l]; int j = 0;
            while (q[j] && (m[2 + j] & ~32) == q[j]) j++; if (!q[j] && m[2 + j] == '.') { ids[ni++] = m[0] & ~32; ids[ni++] = m[1] & ~32; break; } } }
    int nf = bicat_dir_list("MAPS", e, 96);
    for (int i = 0; i < nf && ni < 118; i++) if ((e[i].rsv[0] & 0x10) && e[i].name[2] == 0) { ids[ni++] = e[i].name[0] & ~32; ids[ni++] = e[i].name[1] & ~32; }
    ids[ni] = 0; return ni;
}
static int pk_nids(const char *ids, int ni)                       /* distinct regions in a list */
{
    int c = 0; for (int i = 0; i < ni; i += 2) { int d = 0; for (int j = 0; j < i; j += 2) d |= ids[j] == ids[i] && ids[j + 1] == ids[i + 1]; c += !d; }
    return c;
}
static void maps_scan(void)                                        /* CHECK MAPS: try every region's file names */
{
    uint32_t t0 = icap_ticks(); struct pk old[NPK]; int nold = npk; for (int i = 0; i < npk; i++) old[i] = PK[i];
    if (MP.fd >= 0) { icap_close(MP.fd); MP.fd = -1; } pk_cur = -1; npk = 0;
    char ids[2 * 60 + 1]; int ni = pk_ids(ids); if (ni < 0) { for (ni = 0; PKID[ni] && ni < 118; ni++) ids[ni] = PKID[ni]; ids[ni] = 0; }   /* older firmware: every region's names */
    for (int r = 0; ids[r]; r += 2) for (int l = 0; l < 7 && npk < NPK; l++) {
        if (l == 4) continue;                                       /* ROADS: vectors, one file (rd_draw) */
        int dup = 0; for (int i = 0; i < npk; i++) dup |= PK[i].id[0] == ids[r] && PK[i].id[1] == ids[r + 1] && PK[i].layer == l;
        struct pk *k = &PK[npk]; if (dup || !pk_probe(ids + r, l, k)) continue;
        k->on = 1; for (int i = 0; i < nold; i++) if (old[i].id[0] == k->id[0] && old[i].id[1] == k->id[1] && old[i].layer == k->layer) k->on = old[i].on;
        npk++;
        if ((npk & 3) == 0) audio_pump();
    }
    pk_sort(); maps_save(); pk_scan_ms = (int)(icap_ticks() - t0);
}
static void maps_load(void)                                        /* start: MAPS.TXT, each pack checked; any change: scan */
{
    int fd = icap_open("MAPS.TXT", ICAP_O_READ); if (fd < 0) { maps_scan(); return; }
    char *b = scratch; int n = icap_read(fd, b, sizeof scratch - 1); icap_close(fd); if (n <= 0) { maps_scan(); return; }
    b[n] = 0; npk = 0; int bad = 0;
    for (char *L = b; *L && npk < NPK; ) {
        char *e = L; while (*e && *e != '\n') e++;
        if (L[0] != '#' && e - L > 6) {
            char id[3] = { L[0], L[1], 0 }; int l = -1; for (int k = 0; k < 7; k++) { const char *q = PKL[k]; int j = 0; while (q[j] && L[3 + j] == q[j]) j++; if (!q[j] && L[3 + j] == ' ') l = k; }
            const char *o = L; while (o < e - 3 && !(o[0] == 'o' && o[1] == 'n' && o[2] == '=')) o++;
            if (l < 0 || l == 4 || !pk_probe(id, l, &PK[npk])) bad = 1; else { PK[npk].on = o < e - 3 ? o[3] != '0' : 1; npk++; }
        }
        L = *e ? e + 1 : e;
    }
    if (!bad) { char ids[2 * 60 + 1], have[2 * NPK + 3]; int ni = pk_ids(ids), nh = 0;   /* new or removed regions on the card? */
        have[nh++] = '-'; have[nh++] = '-'; for (int i = 0; i < npk; i++) { have[nh++] = PK[i].id[0]; have[nh++] = PK[i].id[1]; }
        if (ni >= 0 && pk_nids(ids, ni) != pk_nids(have, nh)) bad = 1; }
    if (bad || !npk) maps_scan(); else pk_sort();
}
static int pk_open(int i)                                          /* MP.fd = pack i (palette + zoom table read) */
{
    if (pk_cur == i && MP.fd >= 0) return 1;
    if (MP.fd >= 0) icap_close(MP.fd); pk_cur = -1; MP.ok = 0;
    char nm[24]; PKN(nm, &PK[i]); MP.fd = icap_open(nm, ICAP_O_READ); if (MP.fd < 0) return 0;
    uint8_t h[64]; if (icap_read(MP.fd, h, 64) != 64 || h[0] != 'B' || h[1] != 'M' || (h[4] != 2 && h[4] != 3)) { icap_close(MP.fd); MP.fd = -1; return 0; }
    MP.ver = h[4]; MP.z0 = h[8]; MP.z1 = h[9]; if (MP.z1 - MP.z0 >= 24) MP.z1 = MP.z0 + 23;
    bicat_f_seek(MP.fd, rd32(h + 28)); icap_read(MP.fd, D->mpal, 512);
#ifdef BEAST_UI
    for (int k = 0; k < 256; k++) D->mpal[k] = ui_tint(D->mpal[k]);
#endif
    bicat_f_seek(MP.fd, rd32(h + 32)); icap_read(MP.fd, D->mzt, 20 * (MP.z1 - MP.z0 + 1));
    pk_cur = i; MP.ok = 1; return 1;
}
static int pk_has(int i, int layer, int z, int tx, int ty)        /* pack i is on, of this layer and zoom, and its box holds the tile */
{
    struct pk *k = &PK[i]; if (!k->on || k->layer != layer || z < k->z0 || z > k->z1) return 0;
    int s = k->z1 - z; return tx >= (int)(k->x0 >> s) && tx <= (int)((k->x1 - 1) >> s) && ty >= (int)(k->y0 >> s) && ty <= (int)((k->y1 - 1) >> s);
}
static int pk_zoom(int layer, int z)                               /* any pack of the layer at zoom z (-1: none) */
{
    for (int i = 0; i < npk; i++) if (PK[i].on && PK[i].layer == layer && z >= PK[i].z0 && z <= PK[i].z1) return i;
    return -1;
}
/* v3 tile: only the bands holding rows ra..rb are read and inflated; pixels go straight into the screen */
static struct { uint32_t left; int row, ra, ca, cb, sx0, sy0; } M3;
static int m3_fill(void *c, uint8_t *b, int n)
{
    (void)c; if ((uint32_t)n > M3.left) n = (int)M3.left; if (n <= 0) return 0;
    int g = icap_read(MP.fd, b, (uint32_t)n); if (g > 0) M3.left -= (uint32_t)g; return g;
}
static void m3_row(void *c, const uint8_t *q)                     /* one decoded row of 256 palette indices */
{
    (void)c; int r = M3.row++; if (r < M3.ra) return;
    gfx_px *d = S.px + (M3.sy0 + r) * S.stride + M3.sx0;
    for (int k = M3.ca; k <= M3.cb; k++) d[k] = D->mpal[q[k]];
}
static void map_tile3(uint32_t off, int ra, int rb, int ca, int cb, int sx0, int sy0)
{
    uint32_t bo[17]; bicat_f_seek(MP.fd, off); if (icap_read(MP.fd, bo, sizeof bo) != (int)sizeof bo) return;
    M3.ra = ra; M3.ca = ca; M3.cb = cb; M3.sx0 = sx0; M3.sy0 = sy0;
    for (int b = ra >> 4; b <= rb >> 4; b++) {
        if (bo[b + 1] <= bo[b]) return;
        bicat_f_seek(MP.fd, off + bo[b]); M3.left = bo[b + 1] - bo[b];
        M3.row = b * 16;
        int last = rb - b * 16 + 1; if (last > 16) last = 16;
        infl_init(&D->mu.z, m3_fill, 0);
        if (infl_run(&D->mu.z, m3_row, 0, last * 256) < 0) return;        /* damaged band: the rest of the tile stays dark */
    }
}
static int map_tiles_missing; static uint32_t map_ms;                                      /* tiles of this view the pack does not hold */
static void map_tile(int tx, int ty, int sx0, int sy0)            /* tile (tx, ty) with its top-left at screen (sx0, sy0) */
{
    uint32_t off = 0;
    if (clip_on && (sx0 > clx1 || sx0 + 255 < clx0 || sy0 > cly1 || sy0 + 255 < cly0)) return;   /* outside the partial redraw */
    for (int i = 0; i < npk && !off; i++) {                        /* the finest pack holding the tile; none: next pack */
        if (!pk_has(i, MP.layer, MP.z, tx, ty) || !pk_open(i)) continue;
        uint32_t *zt = D->mzt[MP.z - MP.z0];
        if (tx < (int)zt[0] || ty < (int)zt[1] || tx >= (int)(zt[0] + zt[2]) || ty >= (int)(zt[1] + zt[3])) continue;
        bicat_f_seek(MP.fd, zt[4] + 4u * ((uint32_t)(ty - zt[1]) * zt[2] + (uint32_t)(tx - zt[0])));
        if (icap_read(MP.fd, &off, 4) != 4) off = 0;
    }
    if (!off) { map_tiles_missing++; return; }
    int ra = sy0 < MAP_Y ? MAP_Y - sy0 : 0, rb = sy0 + 255 >= MAP_Y + MAP_H ? MAP_Y + MAP_H - 1 - sy0 : 255;
    int ca = sx0 < 0 ? -sx0 : 0, cb = sx0 + 255 >= W ? W - 1 - sx0 : 255;
    if (clip_on) { if (ra < cly0 - sy0) ra = cly0 - sy0; if (rb > cly1 - sy0) rb = cly1 - sy0; if (ca < clx0 - sx0) ca = clx0 - sx0; if (cb > clx1 - sx0) cb = clx1 - sx0; }
    if (ra > rb || ca > cb) return;
    if (MP.ver == 3) { map_tile3(off, ra, rb, ca, cb, sx0, sy0); return; }
    bicat_f_seek(MP.fd, off); if (icap_read(MP.fd, moffs, 1024) != 1024) return;
    uint32_t pos = off + moffs[ra]; int have = 0, at = 0; uint8_t mrow[264];   /* on the stack (was static: 264 B of the window) */
    bicat_f_seek(MP.fd, pos);
    for (int r = ra; r <= rb; r++) {
        int n = 0;
        while (n < 256) {                                          /* PackBits from the 4 KB stream window      */
            if (have - at < 130) { for (int k = 0; k < have - at; k++) mbuf[k] = mbuf[at + k]; have -= at; at = 0;
                int g = icap_read(MP.fd, mbuf + have, (int)sizeof mbuf - have); if (g > 0) have += g; if (have - at < 2) break; }
            int c = mbuf[at++];
            if (c < 128) { for (int k = 0; k <= c && n < 256; k++) mrow[n++] = mbuf[at + k]; at += c + 1; }
            else { int v = mbuf[at++]; for (int k = 0; k < 257 - c && n < 256; k++) mrow[n++] = (uint8_t)v; }
        }
        gfx_px *d = S.px + (sy0 + r) * S.stride + sx0;
        for (int c = ca; c <= cb; c++) d[c] = D->mpal[mrow[c]];
    }
}
static void map_center_default(void)
{
    if (my_fix) { merc(my_lat, my_lon, MP.z, &MP.cx, &MP.cy); return; }
    int i = -1;                                                    /* no GPS lock: the whole of the broadest map */
    for (int k = 0; k < npk; k++) if (PK[k].on && PK[k].layer == MP.layer && (i < 0 || PK[k].z1 < PK[i].z1)) i = k;
    if (i < 0) return;
    int z = PK[i].z1; uint32_t w = (PK[i].x1 - PK[i].x0) << 8;
    while (z > PK[i].z0 && z > 3 && w > W) { z--; w >>= 1; }
    MP.z = z; int sh = PK[i].z1 - z; MP.cx = ((PK[i].x0 + PK[i].x1) >> sh) * 128.0; MP.cy = ((PK[i].y0 + PK[i].y1) >> sh) * 128.0;
}

/* ---------------------------------------------------------------- ELEV.MAP (tools/mkelev.py): ground height, line of sight */
static struct { int fd, tried, n, z; uint32_t x0, y0, nx, ny, idx, ct, coff; } EV = { -1 };   /* ct / coff: last tile and its offset */
static float fexp(float x)                                       /* e^x, |x| < 80, ~1e-6 relative */
{
    float k = (float)(int)(x * 1.44269504f + (x < 0 ? -0.5f : 0.5f)), r = x - k * 0.69314718f;
    float e = 1 + r * (1 + r * (0.5f + r * (1.0f / 6 + r * (1.0f / 24 + r * (1.0f / 120 + r / 720)))));
    union { float f; uint32_t u; } v; int ki = (int)k; v.u = (uint32_t)((ki + 127) & 255) << 23; return e * v.f;
}
static int elev_at(int32_t lat, int32_t lon)                     /* metres, -32768 = no data; the finest ELEV pack first */
{
    for (int p = 0; p < npk; p++) {
        struct pk *k = &PK[p]; if (!k->on || k->layer != PK_ELEV) continue;
        double gx, gy; merc(lat, lon, k->z1, &gx, &gy); gx /= 256; gy /= 256; int tx = (int)gx, ty = (int)gy;
        if (tx < (int)k->x0 || ty < (int)k->y0 || tx >= (int)k->x1 || ty >= (int)k->y1) continue;
        if (EV.tried != p + 1 || EV.fd < 0) {                          /* EV.tried: the open pack + 1 */
            if (EV.fd >= 0) icap_close(EV.fd);
            char nm[24]; PKN(nm, k); EV.tried = p + 1; EV.fd = icap_open(nm, ICAP_O_READ); if (EV.fd < 0) continue;
            uint8_t h[64]; if (icap_read(EV.fd, h, 64) != 64 || h[0] != 'B' || h[1] != 'E') { icap_close(EV.fd); EV.fd = -1; continue; }
            EV.ct = ~0u; EV.n = h[6] | h[7] << 8; EV.z = h[8]; EV.x0 = rd32(h + 12); EV.y0 = rd32(h + 16); EV.nx = rd32(h + 20); EV.ny = rd32(h + 24); EV.idx = rd32(h + 28);
        }
        uint32_t ti = (uint32_t)(ty - EV.y0) * EV.nx + (uint32_t)(tx - EV.x0), off = EV.coff;   /* the index only on a new tile: */
        if (ti != EV.ct) { bicat_f_seek(EV.fd, EV.idx + 4u * ti); if (icap_read(EV.fd, &off, 4) != 4) off = 0; EV.ct = ti; EV.coff = off; }   /* each far seek walks the FAT */
        if (!off) continue;
        int i = (int)((gy - ty) * EV.n), j = (int)((gx - tx) * EV.n); int16_t v;
        bicat_f_seek(EV.fd, off + 2u * (uint32_t)(i * EV.n + j)); if (icap_read(EV.fd, &v, 2) == 2) return v;
    }
    return -32768;
}
/* line of sight to station i: terrain profile with earth bulge (k = 4/3), 2 m antennas (mine: BEAST.CFG ant=),
 * the radio path and the 60 % first-Fresnel-zone boundary at 144.39 MHz */
#ifndef BEAST_UI
#define NLOS 120
static void draw_los(int i)
{
    struct station *s = &D->st[i]; char t[100], *p;
    float te[NLOS];                                                 /* on the stack (was static: 480 B of the window) */
    p = ps(t, "LINE OF SIGHT to "); ps(p, s->call); row(0, t, C_ACC);
    button(0, 4, "BACK", C_TXT);
    if (!my_fix || !s->has_pos) { row(2, "needs your GPS position and the station's position", C_DIM); return; }
    float km; int b; gc(my_lat, my_lon, s->lat, s->lon, &km, &b);
    if (km > 400) { row(2, "too far for a terrain profile (over 400 km)", C_DIM); return; }
    int g0 = elev_at(my_lat, my_lon), g1 = elev_at(s->lat, s->lon);
    if (g0 == -32768 || g1 == -32768) { row(2, "no elevation data here: ELEV.MAP for this area (tools/mkelev.py)", C_DIM); return; }
    float D_ = km * 1000, h0 = (float)g0 + (float)C.ant, h1 = (float)g1 + 2;
    if (s->has_alt && s->alt > g1 + 2) h1 = (float)s->alt;          /* reported altitude (aircraft, balloon, tower) */
    float lo = 1e9f, hi = -1e9f, worst = 1e9f, wd = 0; int blocked = 0, fres = 0;
    for (int k = 0; k < NLOS; k++) {
        float f = (float)k / (NLOS - 1), d = f * D_;
        int32_t la = my_lat + (int32_t)((s->lat - my_lat) * f), lo_ = my_lon + (int32_t)((s->lon - my_lon) * f);
        int e = elev_at(la, lo_); if (e == -32768) e = 0;
        te[k] = (float)e + d * (D_ - d) / (2.0f * 1.3333f * 6371000.0f);
        float los = h0 + (h1 - h0) * f, r1 = bm_sqrt(2.0763f * d * (D_ - d) / (D_ > 1 ? D_ : 1));
        float c = los - te[k];
        if (k > 0 && k < NLOS - 1) { if (c < 0) blocked = 1; else if (c < 0.6f * r1) fres = 1; if (c < worst) { worst = c; wd = d; } }
        if (te[k] < lo) lo = te[k]; if (te[k] > hi) hi = te[k];
        if (k % 20 == 0) audio_pump();
    }
    if (h0 > hi) hi = h0; if (h1 > hi) hi = h1; if (h0 < lo) lo = h0; if (h1 < lo) lo = h1;
    lo -= 20; hi += 40;
    int X0 = 8, X1 = W - 8, Y0 = LIST_Y + 34, Y1 = LIST_Y + 34 + 100;     /* ends above row 9 (verdict) */
    #define PY(v) (Y1 - (int)(((v) - lo) * (Y1 - Y0) / (hi - lo)))
    gfx_fill(&S, X0, Y0, X1 - X0, Y1 - Y0, GFX_ARGB(0xff, 0x16, 0x1c, 0x26));
    for (int x = X0; x < X1; x++) { int k = (x - X0) * (NLOS - 1) / (X1 - X0 - 1); int y = PY(te[k]); if (y < Y1) gfx_vline(&S, x, y, Y1 - y, GFX_ARGB(0xff, 0x8a, 0x6a, 0x40)); }
    for (int k = 1; k < NLOS - 1; k += 2) {                       /* 60 % Fresnel boundary under the path (dots) */
        float f = (float)k / (NLOS - 1), d = f * D_, los = h0 + (h1 - h0) * f, r1 = bm_sqrt(2.0763f * d * (D_ - d) / D_);
        int x = X0 + k * (X1 - X0 - 1) / (NLOS - 1), y = PY(los - 0.6f * r1); if (y > Y0 && y < Y1) gfx_fill(&S, x, y, 2, 2, C_ACC);
    }
    gfx_line(&S, X0, PY(h0), X1 - 1, PY(h1), blocked ? C_RED : C_GRN); gfx_line(&S, X0, PY(h0) - 1, X1 - 1, PY(h1) - 1, blocked ? C_RED : C_GRN);
    float mi = km / 1.609344f;
    p = ps(t, "distance "); p = pu(p, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); p = ps(p, " mi ("); p = pu(p, (uint32_t)km); *p++ = '.';
    p = pu(p, (uint32_t)(km * 10) % 10); p = ps(p, " km)  bearing "); p = pu(p, (uint32_t)b); ps(p, " deg"); row(1, t, C_TXT);
    p = ps(t, "me "); p = pi(p, g0); p = ps(p, " m + "); p = pi(p, C.ant); p = ps(p, " m   them "); p = pi(p, g1); p = ps(p, " m, antenna "); pi(p, (int32_t)h1); row(10, t, C_DIM);
    p = ps(t, blocked ? "BLOCKED by terrain" : fres ? "Fresnel zone obstructed (weaker)" : "CLEAR line of sight");
    if (blocked || fres) { p = ps(p, ", worst "); p = pi(p, (int32_t)worst); p = ps(p, " m at "); p = pu(p, (uint32_t)(wd / 1609.344f)); ps(p, " mi"); }
    row(9, t, blocked ? C_RED : fres ? C_ACC : C_GRN);
    #undef PY
}
#endif
static void map_latlon(int x, int y, int32_t *la, int32_t *lo)    /* screen point on the MAP -> micro-degrees */
{
    double n = 256.0 * (double)(1u << MP.z), gx = MP.cx + (x - W / 2), gy = MP.cy + (y - (MAP_Y + MAP_H / 2));
    *lo = (int32_t)((gx / n * 360.0 - 180.0) * 1e6);
    float yy = (float)(3.14159265358979 * (1 - 2 * gy / n)), ex = fexp(yy);
    *la = (int32_t)((2.0f * fatan2(ex, 1.0f) - 1.5707963f) * 57.29578f * 1e6f);
}
static int tap_e = -32768; static uint32_t tap_t;
static void map_zoom(int dz)
{
    int z = MP.z + dz; if (z < 3) z = 3; if (z > 17) z = 17;      /* every layer zooms 3..17: outside a pack's zooms the vector roads draw */
    while (z > MP.z) { MP.cx *= 2; MP.cy *= 2; MP.z++; } while (z < MP.z) { MP.cx /= 2; MP.cy /= 2; MP.z--; }
}
static int map_sx(double gx) { return (int)(gx - MP.cx) + W / 2; }
static int fit_zoom;                                               /* 1: FOLLOW ALL was just selected: fit the zoom too */
static void map_fit_all(void)                                      /* FOLLOW ALL: the stations of the last 30 min */
{   /* robust: centre on the median position, fit only stations within 150 km of it (far DX / bogus positions ignored) */
    uint32_t now = icap_ticks(); int32_t la[NST], lo[NST]; int n = 0;   /* scratch on the stack (was static: 832 B of the window) */
    for (int i = 0; i < D->nst; i++) { struct station *s = &D->st[i]; if (!s->has_pos || now - s->last > 1800000) continue;
        if (s->lat > -100000 && s->lat < 100000 && s->lon > -100000 && s->lon < 100000) continue;   /* "Null Island" 0/0 */
        la[n] = s->lat; lo[n] = s->lon; n++; }
    if (!n) return;
    for (int a = 1; a < n; a++) { int32_t v = la[a]; int b = a; while (b > 0 && la[b - 1] > v) { la[b] = la[b - 1]; b--; } la[b] = v; }
    for (int a = 1; a < n; a++) { int32_t v = lo[a]; int b = a; while (b > 0 && lo[b - 1] > v) { lo[b] = lo[b - 1]; b--; } lo[b] = v; }
    int32_t mla = la[n / 2], mlo = lo[n / 2]; int k = 0;
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    for (int i = 0; i < D->nst; i++) { struct station *s = &D->st[i]; if (!s->has_pos || now - s->last > 1800000) continue;
        float km; int b; gc(mla, mlo, s->lat, s->lon, &km, &b); if (km > 150) continue;
        double x, y; merc(s->lat, s->lon, MP.z, &x, &y); if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; k++; }
    if (!k) { merc(mla, mlo, MP.z, &MP.cx, &MP.cy); return; }
    MP.cx = (x0 + x1) / 2; MP.cy = (y0 + y1) / 2;
    if (!fit_zoom) return;
    fit_zoom = 0;
    while ((x1 - x0 > W - 40 || y1 - y0 > MAP_H - 30) && MP.z > 3) { map_zoom(-1); x0 /= 2; x1 /= 2; y0 /= 2; y1 /= 2; }
    while (x1 - x0 < (W - 40) / 2 && y1 - y0 < (MAP_H - 30) / 2 && MP.z < 16 && k > 1) { map_zoom(1); x0 *= 2; x1 *= 2; y0 *= 2; y1 *= 2; }
}
static int map_sy(double gy) { return (int)(gy - MP.cy) + MAP_Y + MAP_H / 2; }
static void dr_add(const struct station *s)
{
    if (!s->has_pos) return;
    if (s->has_spd && s->kmh > 3) { dr_full = 1; return; }          /* course arrow / dead reckoning: whole map */
    double gx, gy; merc(s->lat, s->lon, MP.z, &gx, &gy); int x = map_sx(gx), y = map_sy(gy);
    if (!dr_n++) { drx0 = x - 14; drx1 = x + 110; dry0 = y - 14; dry1 = y + 14; }
    else { if (x - 14 < drx0) drx0 = x - 14; if (x + 110 > drx1) drx1 = x + 110; if (y - 14 < dry0) dry0 = y - 14; if (y + 14 > dry1) dry1 = y + 14; }
}

/* ---------------------------------------------------------------- repeaters (RPT.TXT, tools/mkrpt.py): towers on the map, a tap
 * makes them a station (card, LOS to the antenna: altitude = ground + antenna height, NAV TO).  Read at each draw. */
#define RPT_TAP 1
static int rpt_file(const char *name, int mode, int tx, int ty, char *line, int ln, int *bdp)
{
    int fd = icap_open(name, ICAP_O_READ), keep = 0, n, bd = *bdp, found = 0; if (fd < 0) return 0;
    char *b = scratch;
    while ((n = icap_read(fd, b + keep, 2048)) > 0) {
        n += keep; int a = 0;
        for (int e = 0; e < n; e++) {
            if (b[e] != '\n') continue;
            const char *L = b + a; int len = e - a; a = e + 1;
            if (len < 20 || L[0] == '#') continue;
            const char *f[10]; int nf = 0; f[nf++] = L;
            for (int i = 0; i < len && nf < 10; i++) if (L[i] == ',') f[nf++] = L + i + 1;
            if (nf < 9) continue;
            double la, lo; if (!ap_decd((const uint8_t *)f[4], 12, &la) || !ap_decd((const uint8_t *)f[5], 12, &lo)) continue;
            double gx, gy; merc((int32_t)(la * 1e6), (int32_t)(lo * 1e6), MP.z, &gx, &gy); int x = map_sx(gx), y = map_sy(gy);
            if (mode == RPT_TAP) { int d = (x - tx) * (x - tx) + (y - ty) * (y - ty); if (d < bd) { bd = d; found = 1; int k = len < ln - 1 ? len : ln - 1; for (int i = 0; i < k; i++) line[i] = L[i]; line[k] = 0; } continue; }
            if (x < 4 || x > W - 4 || y < MAP_Y + 4 || y > MAP_Y + MAP_H - 4 || out_clip(x, y)) continue;
            gfx_px c = GFX_ARGB(0xff, 0xe0, 0x40, 0xff);              /* tower: a magenta mast */
            for (int o = 0; o < 2; o++) { gfx_line(&S, x - 4 + o, y + 5, x + o, y - 6, c); gfx_line(&S, x + 4 + o, y + 5, x + o, y - 6, c); }
            gfx_hline(&S, x - 2, y, 5, c);
            if (MP.z >= 11) { char t[20]; int k = 0, d = -1;           /* "146.940", from zoom 13 "146.940 W4XYZ" if it fits */
                while (k < 8 && f[0][k] != ',' && (d < 0 || k - d <= 3)) { if (f[0][k] == '.') d = k; t[k] = f[0][k]; k++; }
                int kf = k; if (MP.z >= 13) { t[k++] = ' '; for (int q = 0; q < 7 && f[3][q] && f[3][q] != ','; q++) t[k++] = f[3][q]; }
                t[k] = 0; if (x + 8 + gfx_text_w(t, GFX_FONT_S) > W) t[kf] = 0;   /* no room at the right edge: frequency only */
#ifdef BEAST_UI
                ui_map_label(x + 7, y, t, c); }
#else
                int w = gfx_text_w(t, GFX_FONT_S); gfx_fill(&S, x + 6, y - 8, w + 2, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, x + 7, y - 8, t, GFX_FONT_S, c); }
#endif
        }
        keep = n - a; if (keep > 200) keep = 0; for (int i = 0; i < keep; i++) b[i] = b[a + i];
    }
    icap_close(fd); *bdp = bd; return found;
}
static int rpt_scan(int mode, int tx, int ty, char *line, int ln)  /* mode 0 draw; RPT_TAP: line of the marker under (tx, ty) */
{
    int bd = 14 * 14, found = 0;
    for (int i = 0; i < npk; i++) if (PK[i].layer == PK_RPT && PK[i].on) { char nm[24]; PKN(nm, &PK[i]); found |= rpt_file(nm, mode, tx, ty, line, ln, &bd); }
    return found;
}
static int rpt_tap(int x, int y)                                    /* 1: a repeater's card is open */
{
    char L[128]; if (!rpt_scan(RPT_TAP, x, y, L, sizeof L)) return 0;
    const char *f[10]; int nf = 0, len = 0; f[nf++] = L; while (L[len]) { if (L[len] == ',' && nf < 10) { L[len] = 0; f[nf++] = L + len + 1; } len++; }
    double la = 0, lo = 0; ap_decd((const uint8_t *)f[4], 12, &la); ap_decd((const uint8_t *)f[5], 12, &lo);
    char nm[10]; scpy(nm, f[0], 8);                                 /* the station's name: the frequency */
    int i = st_find(nm); struct station *s = &D->st[i];
    s->lat = (int32_t)(la * 1e6); s->lon = (int32_t)(lo * 1e6); s->has_pos = 1; s->symtab = '/'; s->sym[0] = 'r';
    s->alt = atoi_(f[6]) + atoi_(f[7]); s->has_alt = 1; s->last = icap_ticks(); s->type = AT_OBJECT; scpy(s->via, "tower", sizeof s->via);   /* a Towers-layer copy: the layer draws it */
    char *p = s->text; p = pn(p, f[3], 7); *p++ = ' '; p = pn(p, f[1], 7); if (f[2][0]) { p = ps(p, " T"); p = pn(p, f[2], 6); }
    p = ps(p, " ant "); p = pn(p, f[7], 4); p = ps(p, "m "); p = pn(p, f[8], 9); if (nf > 9) { *p++ = ' '; pn(p, f[9], (int)(s->text + sizeof s->text - 1 - p)); }
    card = i; return 1;
}
/* ---- APRS symbols (tools/mksym.py): SYMBILLY.PAK (BillyBEAST set) or SYMAPRS.PAK (aprs.fi set, OH7LZB), symbols= in
 * BEAST.CFG / the SYM button in SETTINGS. 16 px below zoom 13, 24 px from 13. Index: 3 tables x 94 codes; an overlay
 * character (table byte 0-9 / A-Z, compressed a-j) draws the alternate symbol with the character on top. */
static int sym_fd = -1;
static void sym_open(void)
{
    if (!sym_set || sym_fd >= 0) return;
    const char *n = sym_set == 1 ? "SYMBILLY.PAK" : "SYMAPRS.PAK";
    sym_fd = icap_open(n, ICAP_O_READ);
    if (sym_fd < 0 && MP.fd >= 0) { icap_close(MP.fd); MP.fd = -1; pk_cur = -1; sym_fd = icap_open(n, ICAP_O_READ); }   /* 4 handles: free the map's */
}
static int sym_blit(int t, int code, int x, int y, int n)
{
    uint32_t off; uint16_t px[24 * 24];
    if (code < 33 || code > 126) return 0;
    bicat_f_seek(sym_fd, 16u + 4u * (uint32_t)(t * 94 + code - 33)); if (icap_read(sym_fd, &off, 4) != 4 || !off) return 0;
    bicat_f_seek(sym_fd, off + (n == 16 ? 0u : 512u)); if (icap_read(sym_fd, px, (uint32_t)(2 * n * n)) != 2 * n * n) return 0;
    x -= n / 2; y -= n / 2;
    for (int r = 0; r < n; r++) { int yy = y + r; if (yy < MAP_Y || yy >= MAP_Y + MAP_H) continue;
        gfx_px *d = S.px + yy * S.stride; for (int k = 0; k < n; k++) { int xx = x + k; if (px[r * n + k] && xx >= 0 && xx < W) d[xx] =
#ifdef BEAST_UI
            ui_tint(px[r * n + k]);
#else
            px[r * n + k];
#endif
        } }
    return 1;
}
static int sym_draw(char tab, char code, int x, int y, int n)    /* 1: drawn */
{
    if (sym_fd < 0) return 0;
    if (tab == '/') return sym_blit(0, code, x, y, n);
    if (!sym_blit(1, code, x, y, n)) return 0;
    if (tab != '\\') sym_blit(2, tab >= 'a' && tab <= 'j' ? tab - 'a' + '0' : tab, x, y, n);
    return 1;
}
#include "beasthist.h"
static void draw_map(void)
{
    char t[80], *p;
    int pack = 0, have = pk_zoom(MP.layer, MP.z) >= 0, vec = 0; for (int i = 0; i < npk; i++) pack |= PK[i].on && PK[i].layer == MP.layer;
    static uint8_t had_fix;                                         /* first fix after a start without one: zoom in on me */
    if (MP.follow == 1 && my_fix && !had_fix) while (MP.z < 10) map_zoom(1);
    had_fix = my_fix;
    if (MP.follow == 1 && my_fix) merc(my_lat, my_lon, MP.z, &MP.cx, &MP.cy);
    if (MP.follow == 2) map_fit_all();
    if (MP.cx == 0 && MP.cy == 0) map_center_default();
#ifdef BEAST_UI
    if (ui_repal) { if (MP.fd >= 0) icap_close(MP.fd); MP.fd = -1; pk_cur = -1; ui_repal = 0; }
#endif
    if (clip_on) gfx_fill(&S, clx0, cly0, clx1 - clx0 + 1, cly1 - cly0 + 1, GFX_ARGB(0xff, 0x20, 0x24, 0x2c));
    else gfx_fill(&S, 0, MAP_Y, W, MAP_H, GFX_ARGB(0xff, 0x20, 0x24, 0x2c));
    if (have) {
        int gx0 = (int)MP.cx - W / 2, gy0 = (int)MP.cy - MAP_H / 2; map_tiles_missing = 0; map_ms = icap_ticks();
        for (int ty = gy0 >> 8; ty <= (gy0 + MAP_H - 1) >> 8; ty++)
            for (int tx = gx0 >> 8; tx <= (gx0 + W - 1) >> 8; tx++) { map_tile(tx, ty, tx * 256 - gx0, MAP_Y + ty * 256 - gy0); audio_pump(); }
        map_ms = icap_ticks() - map_ms;
        if (((MP.roads & 1) || map_tiles_missing) && MP.layer != 4) vec = rd_draw();   /* ROADS overlay, or where the pack has no tiles */
    } else {
        for (int x = (int)(-(MP.cx - W / 2)) & 63; x < W; x += 64) gfx_vline(&S, x, MAP_Y, MAP_H, C_KEY);
        for (int y = (int)(-(MP.cy - MAP_H / 2)) & 63; y < MAP_H; y += 64) gfx_hline(&S, 0, MAP_Y + y, W, C_KEY);
        vec = rd_draw();
        if (!vec) gfx_text(&S, 8, MAP_Y + 4, pack ? "no tiles of this layer at this zoom" : "no map pack for this layer on the card (tools/mkmaps.py)", GFX_FONT_S, C_DIM);
    }
    /* stations: trails, markers (APRS symbols from SYMBILLY.PAK / SYMAPRS.PAK, else a coloured square), labels */
    sym_open();
    uint32_t now = icap_ticks();
    for (int i = 0; i < D->nst; i++) {
        struct station *s = &D->st[i]; if (!s->has_pos || x_far(s) || streq(s->via, "tower") || now - s->last > (uint32_t)trail_h * 3600000u) continue;   /* towers: their layer; SHOW window */
        if (s->lat > -100000 && s->lat < 100000 && s->lon > -100000 && s->lon < 100000) continue;
        double x, y, px = 0, py = 0; merc(s->lat, s->lon, MP.z, &x, &y); int drawn = 0;
        uint16_t nm = (uint16_t)(now / 60000u);
        for (int k = 0; k < s->ntrk; k++) {                         /* trail: the points of the chosen window */
            if ((uint16_t)(nm - s->tmin[k]) > (uint16_t)(trail_h * 60)) continue;
            double tx, ty; merc(s->tlat[k], s->tlon[k], MP.z, &tx, &ty);
            if (drawn) rt_cline(map_sx(px), map_sy(py), map_sx(tx), map_sy(ty), GFX_ARGB(0xc0, 0xff, 0x40, 0xa0)); px = tx; py = ty; drawn = 1; }
        if (drawn) rt_cline(map_sx(px), map_sy(py), map_sx(x), map_sy(y), GFX_ARGB(0xc0, 0xff, 0x40, 0xa0));
        int sx = map_sx(x), sy = map_sy(y);
        if (s->has_spd && s->kmh > 3 && s->course >= 0 && now - s->last < 1800000) {
            /* course / speed vector (5 min of travel) and dead reckoning: where it should be now */
            float a = s->course * 0.01745329f, sn = bm_sin(a), cs = bm_cos(a), mpp = 156543.0f * nav_cos((float)s->lat * 1.745329e-8f) / (float)(1 << MP.z);
            float len = s->kmh / 3.6f * 300.0f / mpp; if (len < 8) len = 8; if (len > 60) len = 60;
            rt_cline(sx, sy, sx + (int)(sn * len), sy - (int)(cs * len), C_GRN);
            float dr = s->kmh / 3.6f * (float)(now - s->last) / 1000.0f / mpp;
            if (dr > 6 && dr < 2000) { int dx = sx + (int)(sn * dr), dy = sy - (int)(cs * dr);
                for (float f = 0; f < 1; f += 0.08f) { int qx = sx + (int)(sn * dr * f), qy = sy - (int)(cs * dr * f); if (qx > 0 && qx < W && qy > MAP_Y && qy < MAP_Y + MAP_H) gfx_fill(&S, qx, qy, 2, 2, C_GRN); }
                if (dx > 4 && dx < W - 4 && dy > MAP_Y + 4 && dy < MAP_Y + MAP_H - 4) { gfx_frame(&S, dx - 4, dy - 4, 9, 9, C_GRN); gfx_frame(&S, dx - 3, dy - 3, 7, 7, GFX_ARGB(0xff, 0, 0, 0)); } }
        }
        if (sx < 2 || sx > W - 3 || sy < MAP_Y + 2 || sy > MAP_Y + MAP_H - 3 || out_clip(sx, sy)) continue;
        gfx_px c = s->has_spd && s->kmh > 3 ? C_GRN : s->sym[0] == '_' ? GFX_ARGB(0xff, 0x40, 0xa0, 0xff) : C_ACC;
        if (now - s->last > 1800000) c = C_DIM;
        int lx = 6, zn = MP.z >= 13 ? 24 : 16;                       /* label right of the marker or the symbol */
        if (sym_draw(s->symtab, s->sym[0], sx, sy, zn)) lx = zn / 2 + 2; else { gfx_fill(&S, sx - 3, sy - 3, 7, 7, GFX_ARGB(0xff, 0, 0, 0)); gfx_fill(&S, sx - 2, sy - 2, 5, 5, c); }
#ifdef BEAST_UI
        if (MP.z >= 9 && sx + lx + 8 * 9 < W) ui_map_label(sx + lx, sy, s->call, now - s->last > 1800000 ? C_DIM : C_TXT);
#else
        if (MP.z >= 9 && sx + lx + 8 * 9 < W) { int w = gfx_text_w(s->call, GFX_FONT_S); gfx_fill(&S, sx + lx - 1, sy - 8, w + 2, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, sx + lx, sy - 8, s->call, GFX_FONT_S, C_TXT); }
#endif
    }
    hist_scan(0, 0, 0, 0);                                       /* stations from the card's history in the SHOW window */
    if (sym_fd >= 0) { icap_close(sym_fd); sym_fd = -1; }       /* only while the stations are drawn (4 handles) */
    if (!(MP.roads & 2)) rpt_scan(0, 0, 0, 0, 0);               /* Towers layer: repeaters (RPT.TXT), never expire */
    rt_map_draw();
    if (NV.on && my_fix && !rt_sim_on() && !rt_road_on()) { double ax, ay, bx, by; merc(my_lat, my_lon, MP.z, &ax, &ay); merc(NV.lat, NV.lon, MP.z, &bx, &by);
        if (ax - bx < 30000 && bx - ax < 30000 && ay - by < 30000 && by - ay < 30000) { gfx_line(&S, map_sx(ax), map_sy(ay), map_sx(bx), map_sy(by), C_GRN); gfx_line(&S, map_sx(ax) + 1, map_sy(ay), map_sx(bx) + 1, map_sy(by), C_GRN); } }
#ifdef BEAST_UI
    if (my_fix) { double x, y; merc(my_lat, my_lon, MP.z, &x, &y); ui_me(map_sx(x), map_sy(y)); }
#else
    if (my_fix) { double x, y; merc(my_lat, my_lon, MP.z, &x, &y); int sx = map_sx(x), sy = map_sy(y);
        gfx_line(&S, sx - 8, sy, sx + 8, sy, C_RED); gfx_line(&S, sx, sy - 8, sx, sy + 8, C_RED); gfx_frame(&S, sx - 4, sy - 4, 9, 9, C_RED); }
#endif
    if (tap_e != -32768 && icap_ticks() - tap_t < 15000) { char g[40], *q = ps(g, "ground "); q = pi(q, tap_e); q = ps(q, " m  "); q = pi(q, (int32_t)(tap_e * 3.28084f)); ps(q, " ft");
        int w = gfx_text_w(g, GFX_FONT_S); gfx_fill(&S, 0, MAP_Y, w + 8, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, 4, MAP_Y, g, GFX_FONT_S, C_TXT); }
#ifdef BEAST_UI
    if (!my_fix) { ui_chip(W / 2 - 50, MAP_Y + MAP_H - 24, "NO GPS LOCK", UF_SMALL, TH[T_ONACC], TH[T_ACC]); }
#else
    if (!my_fix) { gfx_fill(&S, 0, MAP_Y + MAP_H - 16, 8 * 11 + 8, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, 4, MAP_Y + MAP_H - 16, "no GPS lock", GFX_FONT_S, C_ACC); }
#endif
    if (vec || rt_road_on()) osm_credit();                         /* ODbL: road data from the card is on the map */
    p = ps(t, MAPN[MP.layer]); p = ps(p, " z"); p = pu(p, (uint32_t)MP.z); if (!have && MP.layer != 4) ps(p, vec ? " roads" : " (none)"); else if (vec && MP.layer != 4) p = ps(p, (MP.roads & 1) ? "+roads" : " roads");
    if (cfg_ms && have) { while (*p) p++; p = ps(p, " "); p = pu(p, map_ms); ps(p, "ms"); }
#ifdef BEAST_UI
    { int w = ui_w(t, UF_SMALL) + 30; ui_rrect(W - w - 4, MAP_Y + 3, w, 20, 10, TH[T_HALO]); ui_icon(UI_LAYERS, W - w + 2, MAP_Y + 5, 15, TH[T_TXT], TH[T_ACC], 0);
      ui_text(W - w + 22, MAP_Y + 3 + (20 - ui_cell(UF_SMALL)) / 2, t, UF_SMALL, TH[T_TXT]); }
    ui_map_chrome();
#else
    gfx_fill(&S, W - 8 * 16 - 4, MAP_Y, 8 * 16 + 4, 16, GFX_ARGB(0xa0, 0, 0, 0)); gfx_text(&S, W - 8 * 16, MAP_Y, t, GFX_FONT_S, C_TXT);
    /* zoom on the map itself as well (always there, also under the guidance strip) */
    for (int k = 0; k < 2; k++) { int zx = 4, zy = MAP_Y + 22 + 34 * k; gfx_fill(&S, zx, zy, 30, 30, GFX_ARGB(0xff, 0x26, 0x34, 0x48)); gfx_frame(&S, zx, zy, 30, 30, C_DIM);
        gfx_text(&S, zx + 9, zy + 3, k ? "-" : "+", GFX_FONT_L, C_TXT); }
#endif
    button(0, 6, "ZOOM +", C_TXT); button(1, 6, "ZOOM -", C_TXT); button(2, 6, MAPN[MP.layer], C_ACC);
    { static const char *const OV[4] = { "TOWERS", "RD+TWR", "NO OVLY", "ROADS" };     /* MP.roads: bit 0 roads, bit 1 towers hidden */
      button(3, 6, OV[MP.roads & 3], (MP.roads & 3) == 2 ? C_DIM : C_GRN); }
    button(4, 6, MP.follow == 1 ? "FOLLOW ME" : MP.follow == 2 ? "FOLLW ALL" : "FOLLW OFF", MP.follow ? C_GRN : C_DIM);
    p = ps(t, "SHOW "); if (trail_h == 120) ps(p, "5d"); else { p = pu(p, (uint32_t)trail_h); ps(p, "h"); } button(5, 6, t, C_TXT);   /* stations + trails window */
}
static char *cfg_extra(char *q) { q = ps(q, "maplayer="); q = pu(q, (uint32_t)MP.layer); q = ps(q, "\r\nroads="); q = pu(q, (uint32_t)MP.roads); q = ps(q, "\r\ntrail="); q = pu(q, (uint32_t)trail_h); q = ps(q, "\r\nsymbols="); q = pu(q, (uint32_t)sym_set);
#ifdef BEAST_UI
    q = ps(q, "\r\ntheme="); q = pu(q, (uint32_t)ui_theme); q = ps(q, "\r\nfontsize="); q = pu(q, (uint32_t)ui_fsize);
#endif
    *q++ = '\r'; *q++ = '\n'; *q = 0; return q; }
static void map_touch(int x, int y)
{
#ifdef BEAST_UI
    int b = btn_at(x, y, 6);
    if (b >= 0) ;
#else
    int b = -1, by = LIST_Y + 2 + (ROWS - 1) * ROW_H - 2;
    if (y >= by && y < by + ROW_H + 2) b = x / (W / 6);
#endif
    else if (x >= 4 && x < 34 && y >= MAP_Y + 22 && y < MAP_Y + 22 + 64) b = y < MAP_Y + 52 ? 0 : 1;   /* + / - on the map */
    if (b == 0) map_zoom(1); else if (b == 1) map_zoom(-1);
    else if (b == 2) { MP.layer = (MP.layer + 1) % NLAYER; cfg_save(); }
    else if (b == 3) { static const uint8_t NX[4] = { 1, 3, 0, 2 }; MP.roads = NX[MP.roads & 3]; cfg_save(); }   /* TOWERS > RD+TWR > ROADS > NO OVLY */
    else if (b == 4) { MP.follow = (MP.follow + 1) % 3; fit_zoom = MP.follow == 2; }
    else if (b == 5) { trail_h = trail_h == 1 ? 3 : trail_h == 3 ? 6 : trail_h == 6 ? 12 : trail_h == 12 ? 24 : trail_h == 24 ? 120 : 1; cfg_save(); }
    else if (y >= MAP_Y && y < MAP_Y + MAP_H) {
        int best = -1, bd = 14 * 14;                                /* a station under the finger: its card       */
        for (int i = 0; i < D->nst; i++) { if (!D->st[i].has_pos) continue; double gx, gy; merc(D->st[i].lat, D->st[i].lon, MP.z, &gx, &gy);
            int dx = map_sx(gx) - x, dy = map_sy(gy) - y; if (dx * dx + dy * dy < bd) { bd = dx * dx + dy * dy; best = i; } }
        if (best >= 0) card = best;
        else if (!(MP.roads & 2) && rpt_tap(x, y)) ;
        else if (hist_tap(x, y)) ;
        else { int32_t la, lo; map_latlon(x, y, &la, &lo); tap_e = elev_at(la, lo); tap_t = icap_ticks();
               MP.cx += x - W / 2; MP.cy += y - (MAP_Y + MAP_H / 2); MP.follow = 0; }   /* recentre there; ground height */
    }
}

static void arrow(int cx, int cy, int deg, int len, gfx_px c);
#include "beastnav.h"
/* the heap (96 KB - BEAST's 20 KB stack at its top, build.sh) must keep NAV's full route edge list after struct db */
_Static_assert(((sizeof(struct db) + 7u) & ~7u) + 4u * RT_EDGES <= 0x18000u - BEAST_STACK, "struct db leaves NAV less than RT_EDGES route edges");
/* NAV.OVL runs from the stack area's bottom (above RTX's check words); at least 12 KB of stack stay above it */
_Static_assert(OVL_RUN >= 0x20810000u - BEAST_STACK + 64u && OVL_RUN + OVL_MAX + 12288u <= 0x20810000u, "NAV.OVL's area in the stack area (build.sh)");
#include "beastovl.h"
#ifdef BEAST_UI
#include "beastui_scr.h"
#endif
static int rt_sim_on(void) { return RT.active && RT.sim; }
static int rt_road_on(void) { return RT.active; }

/* ---------------------------------------------------------------- NAV: go to a station / object (followed live) or a typed
 * grid locator / position. Straight-line guidance: distance, bearing, ETA, arrow relative to the direction of travel.
 * Road routing (vector roads + routing graph + address index) is a later data product: docs/BEAST_NAV.md */
static void nav_to_station(int i)
{
    NV.on = 1; NV.st = i; scpy(NV.name, D->st[i].call, sizeof NV.name); NV.lat = D->st[i].lat; NV.lon = D->st[i].lon;
    NV.since = icap_ticks(); NV.arrived = 0; dirty = 1;
    rt_start(NV.lat, NV.lon);
}
static int nav_to_text(const char *t)                              /* "EM74ab" / "EM74" or "lat,lon" (decimal degrees) */
{
    int n = 0; while (t[n]) n++;
    while (n && t[n - 1] == ' ') n--;
    char u[8]; int g = (n == 4 || n == 6);
    for (int i = 0; i < n && i < 6 && g; i++) {
        char c = t[i]; if (c >= 'a' && c <= 'z') c -= 32; u[i] = c;
        if ((i < 2 && (c < 'A' || c > 'R')) || ((i == 2 || i == 3) && (c < '0' || c > '9')) || (i >= 4 && (c < 'A' || c > 'X'))) g = 0;
    }
    if (g) {
        double lon = (u[0] - 'A') * 20.0 - 180 + (u[2] - '0') * 2.0, lat = (u[1] - 'A') * 10.0 - 90 + (u[3] - '0') * 1.0;
        if (n == 6) { lon += (u[4] - 'A') * 5.0 / 60 + 2.5 / 60; lat += (u[5] - 'A') * 2.5 / 60 + 1.25 / 60; } else { lon += 1; lat += 0.5; }
        NV.lat = (int32_t)(lat * 1e6); NV.lon = (int32_t)(lon * 1e6);
    } else {
        double la, lo; int k = ap_decd((const uint8_t *)t, n, &la); if (!k) return nav_find_text(t);
        int k0 = k; while (k < n && (t[k] == ',' || t[k] == ' ')) k++;
        int k2 = ap_decd((const uint8_t *)t + k, n - k, &lo);
        if (!k2 || k0 == 0 || k + k2 < n || la < -90 || la > 90 || lo < -180 || lo > 180) return nav_find_text(t);   /* "123 Main St": a search */
        NV.lat = (int32_t)(la * 1e6); NV.lon = (int32_t)(lo * 1e6);
    }
    NV.on = 1; NV.st = -1; scpy(NV.name, t, sizeof NV.name); NV.since = icap_ticks(); NV.arrived = 0; dirty = 1;
    rt_start(NV.lat, NV.lon);
    return 1;
}
static void arrow(int cx, int cy, int deg, int len, gfx_px c)      /* thick arrow pointing deg (0 = up) */
{
    float a = deg * 0.01745329f, sx = bm_sin(a), cy_ = -bm_cos(a);
    int tx = cx + (int)(sx * len), ty = cy + (int)(cy_ * len), bx = cx - (int)(sx * len * 0.6f), by = cy - (int)(cy_ * len * 0.6f);
    for (int o = -3; o <= 3; o++) { int ox = (int)(-cy_ * o), oy = (int)(sx * o); gfx_line(&S, bx + ox, by + oy, tx + ox, ty + oy, c); }
    for (int side = -1; side <= 1; side += 2) {
        float b = a + side * 2.62f; int hx = tx + (int)(bm_sin(b) * len * 0.45f), hy = ty - (int)(bm_cos(b) * len * 0.45f);
        for (int o = -2; o <= 2; o++) gfx_line(&S, tx + o, ty, hx + o, hy, c);
    }
}
static void draw_nav(void)
{
    char t[100], *p; int r = 0;
    if (SR.on) { draw_search(); return; }
    if (RT.active) { draw_route_nav(); return; }
    if (!NV.on) {
        row(r++, "NAVIGATE", C_ACC);
        row(r++, "To a station or object: open its card -> NAV TO", C_TXT);
        row(r++, "(MAP / STATIONS / HEARD). Moving stations are followed.", C_DIM);
        row(r++, "To a place: GO TO -> a grid (EM63nm) or a position", C_TXT);
        row(r++, "such as 33.7490,-84.3880.", C_DIM);
        r++;
        row(r++, "By road: ROUTE.NAV on the card (AL, MS, TN, GA) gives", C_DIM);
        row(r++, "turn-by-turn directions and voice prompts; elsewhere,", C_DIM);
        row(r++, "or off-road, a straight line with distance and bearing.", C_DIM);
        if (RT.msg[0]) row(ROWS - 2, RT.msg, C_DIM);                 /* e.g. NAV.OVL missing, no SEARCH.NAV */
        button(0, 2, "GO TO GRID / POSITION", C_ACC); button(1, 2, "PICK A STATION", C_TXT);
        return;
    }
    if (NV.st >= 0 && NV.st < D->nst && D->st[NV.st].has_pos) { NV.lat = D->st[NV.st].lat; NV.lon = D->st[NV.st].lon; }
    p = ps(t, "TARGET  "); p = ps(p, NV.name);
    if (NV.st >= 0) { struct station *s = &D->st[NV.st]; p = ps(p, s->has_spd && s->kmh > 3 ? "  (moving, followed)" : "  (station)");
        p = ps(p, "  heard "); age(p, icap_ticks() - s->last); }
    row(r++, t, C_ACC);
    p = ps(t, "        "); p = pdeg(p, NV.lat, 1); p = ps(p, "  "); pdeg(p, NV.lon, 0); row(r++, t, C_DIM);
    if (RT.msg[0]) row(ROWS - 2, RT.msg, C_DIM);
    float km; int b;
    if (!my_fix) { row(r + 1, "no GPS fix: MENU > SET > GPS", C_RED); button(0, 2, "GO TO ...", C_TXT); button(1, 2, "STOP NAV", C_RED); return; }
    gc(my_lat, my_lon, NV.lat, NV.lon, &km, &b);
    float mi = km / 1.609344f;
    if (km < 0.05f) NV.arrived = 1;
    p = ps(t, "DIST    "); p = pu(p, (uint32_t)mi); *p++ = '.'; p = pu(p, (uint32_t)(mi * 10) % 10); p = ps(p, " mi   ");
    p = pu(p, (uint32_t)km); *p++ = '.'; p = pu(p, (uint32_t)(km * 10) % 10); ps(p, " km"); row(r++, t, C_TXT);
    int moving = my_kmh > 3 && my_crs >= 0;
    p = ps(t, "BEARING "); p = pu(p, (uint32_t)b); p = ps(p, " deg true");
    if (moving) { int rel = (b - my_crs + 540) % 360 - 180; p = ps(p, rel > 10 ? "   turn right " : rel < -10 ? "   turn left " : "   ahead"); if (rel > 10 || rel < -10) { p = pu(p, (uint32_t)(rel < 0 ? -rel : rel)); ps(p, " deg"); } }
    row(r++, t, C_TXT);
    p = ps(t, "ETA     ");
    if (moving) { float h = km / my_kmh; uint32_t mins = (uint32_t)(h * 60 + 0.5f); if (mins >= 60) { p = pu(p, mins / 60); p = ps(p, " h "); } p = pu(p, mins % 60); p = ps(p, " min at ");
        p = pu(p, (uint32_t)(my_kmh / 1.609344f + 0.5f)); ps(p, " mph"); }
    else ps(p, "- (not moving)");
    row(r++, t, C_TXT);
    if (NV.arrived) row(r++, "ARRIVED (within 50 m)", C_GRN);
    int cx = W - 110, cy = LIST_Y + 92;                            /* arrow: relative when moving, north-up when not */
    gfx_frame(&S, cx - 80, cy - 80, 161, 161, C_KEY);
    arrow(cx, cy, moving ? (b - my_crs + 360) % 360 : b, 66, NV.arrived ? C_GRN : C_ACC);
    gfx_text(&S, cx - 4, cy - 79, moving ? "^" : "N", GFX_FONT_S, C_DIM);
    gfx_text(&S, cx - 76, cy + 62, moving ? "ahead = up" : "north = up", GFX_FONT_S, C_DIM);
    button(0, 3, "GO TO ...", C_TXT); button(1, 3, "SHOW ON MAP", C_ACC); button(2, 3, "STOP NAV", C_RED);
}
static void nav_touch(int x, int y)
{
    int b;
    if (SR.on) { search_touch(x, y); return; }
    if (RT.active) { nav_route_touch(x, y); return; }
    if (!NV.on) { if ((b = btn_at(x, y, 2)) == 0) compose(3, 0); else if (b == 1) tab = 1; return; }
    if (!my_fix) { if ((b = btn_at(x, y, 2)) == 0) compose(3, 0); else if (b == 1) { NV.on = 0; rt_stop(); } return; }
    if ((b = btn_at(x, y, 3)) == 0) compose(3, 0);
    else if (b == 1) { merc(NV.lat, NV.lon, MP.z, &MP.cx, &MP.cy); MP.follow = 0; tab = 4; }
    else if (b == 2) { NV.on = 0; rt_stop(); }
}
#include "beastx.h"
static void draw(void)
{
    if (CP.on) { draw_compose(); x_draw(); bicat_screen_present(); return; }
    gfx_fill(&S, 0, 0, W, H, C_BG);
    title(); tabs();
    char t[100], *p; uint32_t now = icap_ticks();
    audio_pump();
    if (losv >= 0) { draw_los(losv); audio_pump(); x_draw(); bicat_screen_present(); return; }
    if (card >= 0) { draw_card(); audio_pump(); x_draw(); bicat_screen_present(); return; }
    if (conv[0]) { draw_conv(); audio_pump(); x_draw(); bicat_screen_present(); return; }
#ifdef BEAST_UI
    if (ui_body()) ;
    else
#endif
    if (tab == 4) draw_map();
    else if (tab == 5) draw_nav();
    else if (tab == 0) {                                            /* HEARD */
        int n = D->nhd < NHEARD ? D->nhd : NHEARD, hr = D->is.st != AIS_OFF ? ROWS - 1 : ROWS;   /* APRS-IS on: its status in the last row */
        if (!n) row(0, "listening... (FM, squelch open or just above the noise, 144.390 / 144.800)", C_DIM);
        if (hr < ROWS) { char s[80]; ais_status(&D->is, now, D->ig.gated, s);
            if (ISC.igtx) { char *q = s; while (*q) q++; q = ps(q, " rf "); pu(q, D->ir.sent); }      /* gated IS -> RF */
            row(ROWS - 1, s, D->is.st == AIS_UP ? C_GRN : C_DIM); }
        for (int r = 0; r < hr && r + scroll < n; r++) {
            struct heard *h = &D->hd[(D->nhd - 1 - r - scroll) % NHEARD];
            p = ps(t, h->hms); *p++ = ' '; pn(p, h->line, 52); row(r, t, r == 0 && !scroll ? C_TXT : C_DIM);
        }
    } else if (tab == 1) {                                          /* STATIONS */
        sort_stations();
        row(0, sfilt == 2 ? "CALL      TEMP  WIND     GUST  HUM  PRESS   RAIN1H  AGE" : "CALL      SYM   DIST  BRG  KM/H  AGE   PK", C_ACC);
        static const char *const FL[] = { "ALL", "MOVING", "WEATHER", "OBJECTS" };
        for (int i = 0; i < 4; i++) button(i, 4, FL[i], i == sfilt ? C_ACC : C_DIM);
        if (!norder) row(2, sfilt == 2 ? "no weather stations heard yet" : "none yet", C_DIM);
        for (int r = 1; r < ROWS - 1 && r - 1 + scroll < norder; r++) {
            struct station *s = &D->st[order[r - 1 + scroll]]; float km; int b;
            if (sfilt == 2) {                                      /* weather table */
                char *q;
                p = ps(t, s->call); while (p < t + 10) *p++ = ' ';
                q = p; if (s->wt != -32768) { p = pi(p, s->wt); *p++ = 'F'; } while (p < q + 6) *p++ = ' ';
                q = p; if (s->wdir != -32768) { p = pu(p, (uint32_t)s->wdir); *p++ = '/'; } if (s->wspd != -32768) { p = pu(p, (uint32_t)s->wspd); p = ps(p, "mph"); } while (p < q + 9) *p++ = ' ';
                q = p; if (s->wgust != -32768) p = pu(p, (uint32_t)s->wgust); while (p < q + 6) *p++ = ' ';
                q = p; if (s->whum != -32768) { p = pu(p, (uint32_t)s->whum); *p++ = '%'; } while (p < q + 5) *p++ = ' ';
                q = p; if (s->wbaro > 0) { p = pu(p, (uint32_t)(s->wbaro / 10)); *p++ = '.'; p = pu(p, (uint32_t)(s->wbaro % 10)); } while (p < q + 8) *p++ = ' ';
                q = p; if (s->wrain != -32768) { p = pu(p, (uint32_t)(s->wrain / 100)); *p++ = '.'; p = pu2(p, (unsigned)(s->wrain % 100)); p = ps(p, "in"); } while (p < q + 8) *p++ = ' ';
                age(p, now - s->last);
                row(r, t, now - s->last < 1800000 ? C_TXT : C_DIM); continue;
            }
            p = ps(t, s->call); while (p < t + 10) *p++ = ' ';
            *p++ = s->symtab ? s->symtab : ' '; *p++ = s->sym[0] ? s->sym[0] : ' '; p = ps(p, "  ");
            if (s->has_pos && dist_brg(s->lat, s->lon, &km, &b)) { char *q = p; p = pu(p, (uint32_t)km); while (p < q + 6) *p++ = ' '; q = p; p = pu(p, (uint32_t)b); while (p < q + 5) *p++ = ' '; }
            else { p = ps(p, s->has_pos ? "  ?     ?  " : "  -     -  "); }
            char *q = p; if (s->has_spd) p = pu(p, (uint32_t)(s->kmh + 0.5f)); while (p < q + 6) *p++ = ' ';
            q = p; age(p, now - s->last); while (*p) p++; while (p < q + 6) *p++ = ' ';
            pu(p, s->count);
            row(r, t, now - s->last < 600000 ? C_TXT : C_DIM);
        }
    } else if (tab == 2) {                                          /* MSG */
        int n = D->nms < NMSG ? D->nms : NMSG, shown = 0, skip = scroll;
        for (int i = 0, r = 0; i < n && r < ROWS - 1; i++) {
            struct msg *m = &D->ms[(D->nms - 1 - i) % NMSG];
            if (mflt && !m->bln) continue;
            if (skip) { skip--; continue; }
            shown++; mlist[r] = (uint8_t)i;
            p = ps(t, m->hms); p = ps(p, m->is ? " IS " : " "); p = ps(p, m->from); p = ps(p, ">"); p = ps(p, m->to); *p++ = ' ';
            p = pn(p, m->text, m->out ? 36 : 59 - (int)(p - t) < 0 ? 0 : 59 - (int)(p - t) > 36 ? 36 : 59 - (int)(p - t)); if (m->out) { p = ps(p, " ["); p = ps(p, mstate(m)); ps(p, "]"); }
            row(r, t, m->out ? (m->state == 2 ? C_GRN : m->state >= 3 ? C_RED : C_DIM) : m->tome ? C_ACC : m->bln ? C_GRN : C_TXT); r++;
        }
        if (!shown) row(0, mflt ? "no bulletins heard yet (BLN0-9, BLNx groups, NWS)" : "no messages yet", C_DIM);
        button(0, 4, "NEW MESSAGE", C_ACC); button(1, 4, "E-MAIL", C_ACC); button(2, 4, "WINLINK SMS", C_ACC); button(3, 4, mflt ? "ALL MSGS" : "BULLETINS", C_GRN);
    } else if (tab == 3 && setv == 2) {                             /* SETTINGS > MAPS: the packs on the card */
        p = ps(t, "map packs "); p = pu(p, (uint32_t)npk); if (pk_scan_ms) { p = ps(p, " (checked in "); p = pu(p, (uint32_t)pk_scan_ms); p = ps(p, " ms)"); }
        ps(p, "   touch a pack: on / off"); row(0, t, C_DIM);
        if (!npk) row(1, "no packs: XXTOPO.MAP ... (tools/build_state.sh) or TOPO.MAP ... in \\IC-705\\Apps", C_DIM);
        for (int r = 1; r < ROWS - 1 && r - 1 + scroll < npk; r++) { struct pk *k = &PK[r - 1 + scroll];
            p = ps(t, k->id[0] == '-' ? "old" : k->id); while (p < t + 5) *p++ = ' '; p = ps(p, PKL[k->layer]); while (p < t + 13) *p++ = ' ';
            if (k->layer != PK_RPT) { p = ps(p, "z"); p = pu(p, k->z0); *p++ = '-'; p = pu(p, k->z1); } while (p < t + 22) *p++ = ' ';
            p = ps(p, k->on ? "on " : "off"); p = ps(p, "  "); PKN(p, k); row(r, t, k->on ? C_TXT : C_DIM); }
        button(0, 2, "BACK", C_TXT); button(1, 2, "CHECK MAPS", C_ACC);
    } else if (tab == 3 && setv) {                                  /* SETTINGS (BEAST.CFG), page 1 or MORE */
        int pb = setv == 3 ? 11 : setv == 4 ? 22 : setv == 5 ? 33 : 0;
        for (int i = pb; i < pb + 11 && i < NSK; i++) { char v[48]; int rr = i % 11; p = ps(t, SKEY[i]); while (p < t + 11) *p++ = ' '; p = pn(p, cfg_get(i, v), 20); while (p < t + 33) *p++ = ' '; *p = 0;
            gfx_text(&S, 4, LIST_Y + 2 + rr * ROW_H, t, GFX_FONT_S, C_TXT); gfx_text(&S, 4 + 8 * 33, LIST_Y + 2 + rr * ROW_H, SHELP[i], GFX_FONT_S, C_DIM); }
        button(0, 4, "BACK", C_TXT); button(1, 4, "MAPS", C_ACC); button(2, 4, sym_set == 1 ? "SYM: BILLY" : sym_set == 2 ? "SYM: APRS.FI" : "SYM: DOTS", C_ACC);
        button(3, 4, setv == 5 ? "< PAGE 1" : "MORE >", C_ACC);
    } else if (tab == 3) {                                          /* BEACON */
        static const char *const MODE[] = { "OFF", "FIXED", "SMART" };
        p = ps(t, "my call   "); ps(p, mycall[0] ? mycall : "(set mycall= in BICAT.CFG)"); row(0, t, C_TXT);
        if (my_fix) { p = ps(t, "position  "); p = pdeg(p, my_lat, 1); p = ps(p, "  "); p = pdeg(p, my_lon, 0); row(1, t, C_TXT);
                      p = ps(t, "moving    "); p = pu(p, (uint32_t)(my_kmh + 0.5f)); p = ps(p, " km/h"); if (my_crs >= 0 && my_kmh > 3) { p = ps(p, "  course "); pu(p, (uint32_t)my_crs); } row(2, t, C_TXT); }
        else row(1, "position  no GPS fix (MENU > SET > GPS)", C_DIM);
        p = ps(t, "beacon    "); p = ps(p, MODE[C.beacon]); if (C.beacon == 1) { p = ps(p, " every "); p = pu(p, (uint32_t)C.interval); p = ps(p, " s"); }
        if (C.beacon == 2) { p = ps(p, " (smart "); p = pu(p, (uint32_t)SBC.fast_s); p = ps(p, " s at "); p = pu(p, (uint32_t)SBC.fast_kmh);
                             p = ps(p, " km/h .. "); p = pu(p, (uint32_t)SBC.slow_s / 60u); p = ps(p, " min parked, corners)"); }
        row(3, t, C_TXT);
        p = ps(t, "format    "); p = ps(p, C.compressed ? "compressed" : "plain"); p = ps(p, "  symbol "); *p++ = C.sym[0]; *p++ = C.sym[1]; p = ps(p, "  path "); ps(p, C.path); row(4, t, C_TXT);
        p = ps(t, "comment   "); ps(p, C.comment); row(5, t, C_TXT);
        p = ps(t, "last TX   "); ps(p, txstat); row(6, t, txstat[0] == 's' ? C_GRN : C_ACC);
        p = ps(t, "channel   "); p = ps(p, channel_busy() ? "busy" : "clear"); p = ps(p, "   beacons "); pu(p, beacons); row(7, t, C_DIM);
        p = ps(t, "decoder   8 kHz, "); p = pu(p, (uint32_t)D->m.nslice); p = ps(p, " slicers, "); p = pu(p, D->m.frames); p = ps(p, " frames, ");
        p = pu(p, D->m.fixed); ps(p, " repaired"); row(8, t, C_DIM);
        button(0, 6, "BEACON NOW", C_ACC); p = ps(t, "BCN "); ps(p, MODE[C.beacon]);   /* 6 buttons: 9 characters fit */ button(1, 6, t, C_TXT); button(2, 6, C.compressed ? "FMT: COMP" : "FMT: PLAIN", C_TXT);
        button(3, 6, "OBJECT", C_ACC); button(5, 6, "MY GPX", mycall[0] ? C_ACC : C_DIM);
        { char f[12]; fq_item(C.fidx, f); p = ps(t, "APRS freq "); p = ps(p, f); ps(p, hfm ? " MHz USB-D, HF 300 Bd  (touch: next)" : " MHz FM-D   (touch: next of freq=)"); row(9, t, C_TXT); }
        if (gpx_msg[0]) row(ROWS - 2, gpx_msg, C_GRN);
        button(4, 6, "SETTINGS", C_ACC);
    }
    audio_pump();
    x_draw(); bicat_screen_present();
}

/* ---------------------------------------------------------------- input */
static int quit, drag, dgx, dgy; static uint32_t bn_t;     /* bn_t: BEACON NOW pressed at (long press = SMART on / off) */                                   /* drag: a map touch waiting for its release */
#ifndef BEAST_UI
static int btn_at(int x, int y, int n) { int by = LIST_Y + 2 + (ROWS - 1) * ROW_H - 2; return (y >= by && y < by + ROW_H + 2) ? x / (W / n) : -1; }
#endif
static void touch(int x, int y)
{
    dirty = 1;
#ifdef BEAST_UI
    ui_tx = x; ui_ty = y; ui_tt = icap_ticks(); ui_kick = 1;      /* pressed state: drawn at once */
    if (!CP.on && y < LIST_Y && x >= W - 64) { ui_theme = (ui_theme + 1) % 4; ui_set_theme(); cfg_save(); return; }   /* the theme chip */
#endif
    if (CP.on) { cp_touch(x, y); return; }
    if (y >= TAB_Y) { int i = x / TABW; if (i > NTAB - 1) i = NTAB - 1; if (TABID[i] < 0) quit = 1; else { tab = TABID[i]; scroll = 0; card = -1; conv[0] = 0; setv = 0; losv = -1; } return; }
    if (tab == 5 && card < 0 && !conv[0]) { nav_touch(x, y); return; }
    if (tab == 4 && card < 0 && !conv[0] && y >= MAP_Y) { map_touch(x, y); return; }
#ifdef BEAST_UI
    if (y < LIST_Y) return;
#endif
    if (y < LIST_Y) { if (x >= W - 44 && x < W - 22) scroll = scroll > 0 ? scroll - ROWS / 2 : 0; else if (x >= W - 22) scroll += ROWS / 2; if (scroll < 0) scroll = 0; return; }
    int r = (y - LIST_Y - 2) / ROW_H, b;
    if (losv >= 0) { if (btn_at(x, y, 4) == 0) losv = -1; return; }
    if (card >= 0) { if ((b = btn_at(x, y, 6)) == 0) { card = -1; gpx_msg[0] = 0; } else if (b == 1) compose(0, D->st[card].call);
        else if (b == 5 && D->st[card].has_pos) pl_gpx(D->st[card].call, gpx_msg, sizeof gpx_msg);
        else if (b == 4 && D->st[card].has_pos) losv = card;
        else if (b == 3 && D->st[card].has_pos) { nav_to_station(card); tab = 5; card = -1; }
        else if (b == 2 && D->st[card].has_pos) { merc(D->st[card].lat, D->st[card].lon, MP.z, &MP.cx, &MP.cy); MP.follow = 0; tab = 4; card = -1; } return; }
    if (conv[0]) { if ((b = btn_at(x, y, 2)) == 0) conv[0] = 0; else if (b == 1) compose(0, conv); return; }
    if (tab == 0) { int n = D->nhd < NHEARD ? D->nhd : NHEARD; if (r < (D->is.st != AIS_OFF ? ROWS - 1 : ROWS) && r + scroll < n) { struct heard *h = &D->hd[(D->nhd - 1 - r - scroll) % NHEARD];
        for (int i = 0; i < D->nst; i++) if (streq(D->st[i].call, h->call)) { card = i; break; } } }
    else if (tab == 1) { if ((b = btn_at(x, y, 4)) >= 0) { sfilt = b; scroll = 0; } else if (r >= 1 && r < ROWS - 1 && r - 1 + scroll < norder) card = order[r - 1 + scroll]; }
    else if (tab == 2) {
        if ((b = btn_at(x, y, 4)) >= 0) { if (b == 3) { mflt ^= 1; scroll = 0; } else compose(b, 0); return; }
        int n = D->nms < NMSG ? D->nms : NMSG, shown = 0, skip = scroll;
        for (int i = 0; i < n && shown < ROWS - 1; i++) { struct msg *m = &D->ms[(D->nms - 1 - i) % NMSG]; if (mflt && !m->bln) continue; if (skip) { skip--; continue; } mlist[shown++] = (uint8_t)i; }
        if (r >= 0 && r < shown) { struct msg *m = &D->ms[(D->nms - 1 - mlist[r]) % NMSG]; if (!m->bln) scpy(conv, m->out ? m->to : m->from, sizeof conv); }
    } else if (tab == 3) {
        if (setv == 2) { if ((b = btn_at(x, y, 2)) == 0) { setv = 1; scroll = 0; } else if (b == 1) maps_scan();
            else if (r >= 1 && r - 1 + scroll < npk) { PK[r - 1 + scroll].on ^= 1; maps_save(); if (MP.fd >= 0) icap_close(MP.fd); MP.fd = -1; pk_cur = -1;
                if (EV.fd >= 0) icap_close(EV.fd); EV.fd = -1; EV.tried = 0; } return; }
#ifdef BEAST_UI
        if (setv) { ui_set_touch(x, y, r); return; }
#endif
        if (setv) { int kr = r + (setv == 3 ? 11 : setv == 4 ? 22 : setv == 5 ? 33 : 0);
            if ((b = btn_at(x, y, 4)) == 0) setv = 0; else if (b == 1) { setv = 2; scroll = 0; } else if (b == 2) { sym_set = (sym_set + 1) % 3; if (sym_fd >= 0) icap_close(sym_fd); sym_fd = -1; cfg_save(); }
            else if (b == 3) setv = setv == 1 ? 3 : setv == 3 ? 4 : setv == 4 ? 5 : 1;
            else if (r >= 0 && r < 11 && kr < NSK) { char v[48]; compose(4, 0); CP.key = kr; scpy(CP.f[0], SHELP[kr], sizeof CP.f[0]);
            cfg_get(kr, v); scpy(CP.f[1], v, sizeof CP.f[1]); while (CP.f[1][CP.len[1]]) CP.len[1]++; } return; }
        if ((b = btn_at(x, y, 6)) == 0) beacon_now(); else if (b == 1) { C.beacon = (C.beacon + 1) % 3; beacons = 0; SBS.sent = 0; } else if (b == 2) C.compressed ^= 1;
        else if (b == 5 && mycall[0]) pl_gpx(mycall, gpx_msg, sizeof gpx_msg);
        else if (b == 3) compose(5, 0);
        else if (b == 4) setv = 1;
#ifdef BEAST_UI
        else if (y >= LIST_Y + 4 && y < LIST_Y + 40 && x >= 240 && x < 360) { char f[12]; C.fidx++; if (!fq_item(C.fidx, f)) C.fidx = 0; fq_tune(); }
#else
        else if (r == 9) { char f[12]; C.fidx++; if (!fq_item(C.fidx, f)) C.fidx = 0; fq_tune(); }
#endif
    }
}

/* app_main is ARM, not Thumb: app_start.S (apps/common) branches here with an ARM 'b'; an interworking veneer would hold an
 * absolute address that the app loader does not relocate (linker veneers are not in --emit-relocs).  Its BL to the
 * Thumb beast_main becomes a PC-relative BLX. */
__attribute__((noinline)) static int beast_main(const struct icap_svc *svc);
__attribute__((target("arm"), optimize("no-optimize-sibling-calls"))) int app_main(const struct icap_svc *svc) { return beast_main(svc); }
__attribute__((noinline)) static int beast_main(const struct icap_svc *svc)
{
    icap_use(svc);
    struct bicat_gfx g;
    uint8_t *h = icap_heap(); uint32_t hs = icap_heap_size();
    if (!bicat_present() || !h || hs < sizeof(struct db)) {
        char t[64], *p = ps(t, "BEAST: heap "); p = pu(p, hs / 1024); p = ps(p, " KB, needs "); p = pu(p, (uint32_t)(sizeof(struct db) / 1024 + 1)); ps(p, " KB");
        icap_set_line(0, t); while (!icap_should_stop()) icap_sleep_ms(200); return 1;
    }
    D = (struct db *)h; { uint8_t *z = h; for (unsigned i = 0; i < sizeof *D; i++) z[i] = 0; }
    if (!BICAT_HAS(gfx_tab)) { icap_set_line(0, "BEAST needs B-ICAT API 26: install this release's firmware"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    if (bicat_screen_open(&g) != 0) { icap_set_line(0, "BEAST: full screen not available"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S.px = g.px; S.w = g.w; S.h = g.h; S.stride = g.stride;
    if (BICAT_HAS(stats)) ST = BICAT__S->stats();
    { int fd = icap_open("@MYCALL", ICAP_O_READ); if (fd >= 0) { int k = icap_read(fd, mycall_raw, sizeof mycall_raw - 1); icap_close(fd); mycall_raw[k > 0 ? k : 0] = 0;
        for (int i = 0; mycall_raw[i]; i++) if (mycall_raw[i] == '\r' || mycall_raw[i] == '\n' || mycall_raw[i] == ' ') mycall_raw[i] = 0; } }
    bc_call(mycall, sizeof mycall, mycall_raw, -1);                  /* ssid= of BEAST.CFG (cfg_load) may add "-N" */
    SBC = sb_default(); cfg_load();
#ifdef BEAST_UI
    ui_init();                                                      /* BFONT.PAK into the module region's tail (beastui.h) */
#endif
    maps_load(); fq_tune(); if (cfg_ml >= 0) MP.layer = cfg_ml; if (cfg_rd >= 0) MP.roads = cfg_rd;
    is_start();                                                     /* mycall (@MYCALL) and BEAST.CFG are read */
    msgseq = icap_ticks() % 900;                                    /* do not reuse numbers right after a restart   */
    int rate = bicat_audio_set_rate(8000); if (rate <= 0) rate = icap_audio_rate(); if (rate <= 0) rate = 8000;
    g_rate = rate; { struct bm_cfg c = hfm ? bm_cfg_hf300() : bm_cfg_default(); bm_init_cfg(&D->m, (float)rate, on_frame, 0, &c); }
    draw();
    struct bicat_input e; uint32_t last_draw = icap_ticks(), last_svc = last_draw;
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&e)) {
            if (CP.on && e.type == BICAT_IN_CHAR) {
                if (e.code == 0x1b) CP.on = 0; else if (e.code == 0x0d) cp_send(); else if (e.code == 0x09) { if (CP.kind < 3 || CP.kind == 5) CP.sel ^= 1; } else cp_char(e.code);
                dirty = 1; continue;
            }
            if (e.type == BICAT_IN_KEY && !(e.flags & BICAT_INF_HOLD)) {
                if (e.code == BICAT_KEYC_EXIT) { if (CP.on) CP.on = 0; else if (losv >= 0) losv = -1; else if (setv) setv = 0; else if (card >= 0) card = -1; else if (conv[0]) conv[0] = 0; else quit = 1; }
                else if (tab == 4 && card < 0 && (e.code == BICAT_KEYC_UP || e.code == BICAT_KEYC_DOWN)) { MP.cy += e.code == BICAT_KEYC_UP ? -64 : 64; MP.follow = 0; }
                else if (e.code == BICAT_KEYC_UP || e.code == BICAT_KEYC_PGUP) { scroll -= e.code == BICAT_KEYC_UP ? 1 : ROWS; if (scroll < 0) scroll = 0; }
                else if (e.code == BICAT_KEYC_DOWN || e.code == BICAT_KEYC_PGDN) scroll += e.code == BICAT_KEYC_DOWN ? 1 : ROWS;
                else if (tab == 4 && card < 0 && (e.code == BICAT_KEYC_LEFT || e.code == BICAT_KEYC_RIGHT)) { MP.cx += e.code == BICAT_KEYC_LEFT ? -64 : 64; MP.follow = 0; }
                else if (e.code == BICAT_KEYC_LEFT && !CP.on) { int v = 0; while (TABID[v] != tab) v++; tab = TABID[(v + NTAB - 2) % (NTAB - 1)]; scroll = 0; card = -1; conv[0] = 0; }
                else if (e.code == BICAT_KEYC_RIGHT && !CP.on) { int v = 0; while (TABID[v] != tab) v++; tab = TABID[(v + 1) % (NTAB - 1)]; scroll = 0; card = -1; conv[0] = 0; }
                dirty = 1;
            } else if (e.type == BICAT_IN_CHAR) {
                if (e.code == 0x1b) { if (card >= 0) card = -1; else if (conv[0]) conv[0] = 0; else quit = 1; }
                else if (e.code >= '1' && e.code <= '6') { tab = TABID[e.code - '1']; scroll = 0; card = -1; conv[0] = 0; }
                else if (tab == 4 && (e.code == '+' || e.code == '=')) map_zoom(1); else if (tab == 4 && e.code == '-') map_zoom(-1);
                else if (tab == 4 && (e.code == 'l' || e.code == 'L')) MP.layer = (MP.layer + 1) % NLAYER;
                else if (tab == 4 && (e.code == 'r' || e.code == 'R')) { static const uint8_t NX[4] = { 1, 3, 0, 2 }; MP.roads = NX[MP.roads & 3]; }
                else if (e.code == 'm' || e.code == 'M') compose(0, card >= 0 ? D->st[card].call : conv[0] ? conv : 0);
                else if (e.code == 'b' || e.code == 'B') beacon_now();
                dirty = 1;
            } else if (e.type == BICAT_IN_WHEEL) { if (tab == 4 && card < 0) map_zoom((int16_t)e.code > 0 ? 1 : -1); else { scroll -= (int16_t)e.code; if (scroll < 0) scroll = 0; } dirty = 1; }
            else if (e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_GRAB)) {
                int y = e.y - SCR_Y;                                   /* on the map: wait for the release (drag = pan) */
                if (tab == 4 && card < 0 && !conv[0] && !CP.on && y >= MAP_Y && y < MAP_Y + MAP_H) { drag = 1; dgx = e.x; dgy = y; }
                else if (tab == 3 && !setv && card < 0 && !CP.on && btn_at(e.x, y, 6) == 0) bn_t = icap_ticks() | 1;   /* on release */
#ifdef BEAST_UI
                else if ((tab <= 2 || (tab == 3 && setv)) && card < 0 && !conv[0] && !CP.on && losv < 0 && y >= LIST_Y && y < BTN_Y) { drag = 2; dgx = e.x; dgy = y; }   /* a list: drag scrolls */
#endif
                else touch(e.x, y); }
            else if (e.type == BICAT_IN_TOUCH_UP && bn_t) {
                if (icap_ticks() - bn_t >= 800) { C.beacon = C.beacon == 2 ? 0 : 2; beacons = 0; SBS.sent = 0; cfg_save(); }
                else { tx_now = 1; beacon_now(); tx_now = 0; } bn_t = 0; dirty = 1; }
            else if (e.type == BICAT_IN_TOUCH_UP && drag) {
                int dx = e.x - dgx, dy = e.y - SCR_Y - dgy;
#ifdef BEAST_UI
                if (drag == 2) { drag = 0; if (dy > 12 || dy < -12) { scroll -= dy / (ROW_H / 2) ; if (scroll < 0) scroll = 0; dirty = 1; } else touch(dgx, dgy); continue; }
#endif
                drag = 0;
                if (dx * dx + dy * dy > 100) { MP.cx -= dx; MP.cy -= dy; MP.follow = 0; dirty = 1; } else touch(dgx, dgy); }
        }
        uint32_t before = pumped; audio_pump(); int got = (int)(pumped - before);
        uint32_t now = icap_ticks();
        if (now - last_svc >= 500) { int32_t ola = my_lat, olo = my_lon; own_update(); if (tab == 4 && (ola != my_lat || olo != my_lon)) dirty = 1; rt_service(); pl_service(); beacon_service(); msg_service(); dev_service(); x_service(); hist_service(); is_service(); last_svc = now; }
        voice_pump();
        tx_service();
        if (pdirty && !dirty && tab == 4 && card < 0 && !CP.on && MP.follow != 2 && !dr_full && now - last_draw >= 500) {
            if (dr_n) { clx0 = drx0 < 0 ? 0 : drx0; clx1 = drx1 >= W ? W - 1 : drx1; cly0 = dry0 < MAP_Y ? MAP_Y : dry0; cly1 = dry1 >= MAP_Y + MAP_H ? MAP_Y + MAP_H - 1 : dry1;
                if (clx0 <= clx1 && cly0 <= cly1) { clip_on = 1; draw_map(); clip_on = 0; x_draw(); bicat_screen_present(); } }
            pdirty = dr_n = 0; last_draw = now;                   /* packets: only the changed places (no change: nothing) */
        }
#ifdef BEAST_UI
        if (ui_kick) { ui_kick = 0; dirty = 1; last_draw = now - 500; }        /* a touch: the pressed button at once */
        if (ui_tx >= 0 && now - ui_tt >= 350u && now - ui_tt < 900u && !dirty && now - last_draw >= 300) { ui_tx = -1; dirty = 1; last_draw = now - 500; }   /* and released */
        if (ui_theme == 3 && now - last_draw >= 4000) ui_set_theme();
#endif
        if ((dirty && now - last_draw >= 500) || (pdirty && now - last_draw >= (tab == 4 ? 3000u : 500u)) || now - last_draw >= 5000) { draw(); dirty = pdirty = dr_n = dr_full = 0; last_draw = now; }   /* full redraws */
        if (!got) icap_sleep_ms(10);
    }
    ais_enable(&D->is, 0, icap_ticks());                            /* the app closes its own APRS-IS socket */
    hist_merge();                                                    /* the session's stations into the card's history */
    bicat_screen_close();
    return 0;
}
