/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * BillySpot - a multi-mode Wi-Fi digital-voice hotspot and bridge on the IC-705, v1.0 (runtime RA, B-ICAT API 34).
 * Design: docs/superpowers/specs/2026-12-25-billyspot-design.md, with the owner's decisions of 2026-12-25 (every RF
 * limit a user setting; "705 only" or "bridge to handheld"; AMBE+2 modes relayed, never decoded here; local AMBE+2
 * listening only through the bring-your-own AMBE2RX.MOD slot).
 *
 * One network per profile: DMR Homebrew (BrandMeister, TGIF, FreeDMR, DMR+, XLX), YSF, P25, NXDN and M17 reflectors
 * (apps/common/net_*.h); the RF side is FRANKEN's own engine (dv_rx.h / dv_tx.h) in FM-D; the floor, the gates and the
 * limits are apps/common/spot_core.h (host-tested: test/run_tests.py). D-STAR: the radio's own DV gateway (the app shows
 * the steps). TALK from the 705's mic needs runtime release RB: the button is there, greyed.
 *
 * RF side (rfside=): 0 "705 only" (the default: BillySpot never keys and never tunes, network audio on the 705's
 * speaker, the caller on its screen), 1 "bridge to handheld", 2 custom (hhtx = network -> RF, hhrx = RF -> network).
 * Every key-up also needs BICAT.CFG tx=1 and rftx_on=1 and goes through apps/common/txguard.h.
 * Files (\IC-705\Apps): BILLYSPT.CFG (tools/cfgschema.py; the setup wizard and SETUP write it), BILLYSPT.KEY
 * (passwords: name=secret lines, read into RAM, never shown or logged, wiped at exit), BILLYSPT.ACK (first-start notice). */
#include <stdint.h>
#include <stddef.h>
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"
#include "view.h"
#include "about.h"
#include "kvstr.h"
#include "secret.h"
#include "spot_core.h"
#include "voxown_mod.h"
#include "a2rx_abi.h"

void *memset(void *d, int c, size_t n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
#define VERSION "1.0"
#define W 480
#define C_BG   GFX_ARGB(0xff, 0x10, 0x14, 0x18)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x9a, 0x2e)
#define C_TXT  GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0)
#define C_DIM  GFX_ARGB(0xff, 0x98, 0xa0, 0xa8)
#define C_GRY  GFX_ARGB(0xff, 0x58, 0x60, 0x68)
#define C_BTN  GFX_ARGB(0xff, 0x2c, 0x34, 0x40)
#define C_OK   GFX_ARGB(0xff, 0x44, 0xdd, 0x88)
#define C_GRN  GFX_ARGB(0xff, 0x1e, 0x9a, 0x4c)
#define C_RED  GFX_ARGB(0xff, 0xd0, 0x30, 0x28)
#define C_BAD  GFX_ARGB(0xff, 0xff, 0x50, 0x40)
#define C_BLU  GFX_ARGB(0xff, 0x00, 0xbb, 0xff)

static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static uint32_t num(const char *s) { uint32_t v = 0; while (*s >= '0' && *s <= '9') v = v * 10u + (uint32_t)(*s++ - '0'); return v; }
static int snum(const char *s) { int neg = *s == '-'; return neg ? -(int)num(s + 1) : (int)num(s); }
static int alldig(const char *s) { if (!*s) return 0; for (; *s; s++) if (*s < '0' || *s > '9') return 0; return 1; }
static void scpy(char *d, const char *s, int n) { int i = 0; while (i < n - 1 && s[i]) { d[i] = s[i]; i++; } d[i] = 0; }

/* ---------------------------------------------------------------- BILLYSPT.CFG (kvstr.h table; tools/cfgschema.py) */
enum { K_CALL, K_DMRID, K_ESSID, K_NXDNID, K_P25ID, K_MODE, K_AUTOLINK, K_NETJIT,
       K_DMRNET, K_DMRHOST, K_DMRPORT, K_DMRKEY, K_DMRTG, K_DMRCC, K_DMRSLOT, K_DMRTS1, K_DMRTS2, K_DMRREF, K_DMRBS, K_DMRLOC,
       K_YSFHOST, K_YSFPORT, K_YSFDGID, K_P25HOST, K_P25PORT, K_P25TG, K_P25NAC,
       K_NXHOST, K_NXPORT, K_NXTG, K_NXRAN, K_M17HOST, K_M17PORT, K_M17MOD, K_M17CAN, K_M17LISTEN,
       K_RFSIDE, K_HHTX, K_HHRX, K_RFSHOW, K_RFTXON, K_RFMHZ, K_TXTRIM,
       K_PWRCAP, K_SATGUARD, K_NOBAND, K_CWID, K_CWIDWPM, K_ATTEND, K_PRESMIN, K_IDLEMIN, K_TOT, K_CALLSPH, K_NETRUN,
       K_SELFONLY, K_ALLOW, K_TXHANG, K_RFHANG, K_NETHANG, K_HEAR, K_MUTE, K_N };
static const struct kvs_ck BS_CK[] = {
    { "call", 't', "", 0, 10, "" }, { "dmrid", 't', "", 0, 7, "" }, { "essid", 't', "", 0, 2, "" },
    { "nxdnid", 'i', "0", 0, 65519, "" }, { "p25id", 't', "", 0, 8, "" },
    { "mode", 'c', "DMR", 0, 0, "DMR YSF P25 NXDN M17 DSTAR" }, { "autolink", 'c', "1", 0, 0, "0 1" },
    { "netjit", 'i', "360", 120, 1000, "" },
    { "dmr_net", 'c', "BM", 0, 0, "BM TGIF FDMR DMRPLUS XLX HBP" }, { "dmr_host", 't', "", 0, 47, "" },
    { "dmr_port", 'i', "62031", 1, 65535, "" }, { "dmr_key", 't', "", 0, 16, "" }, { "dmr_tg", 't', "", 0, 8, "" },
    { "dmr_cc", 'i', "1", 0, 15, "" }, { "dmr_slot", 'c', "2", 0, 0, "1 2" }, { "dmr_ts1", 't', "", 0, 40, "" },
    { "dmr_ts2", 't', "", 0, 40, "" }, { "dmr_ref", 'i', "4000", 4000, 4999, "" }, { "dmr_bs", 'c', "0", 0, 0, "0 1" },
    { "dmr_loc", 't', "", 0, 20, "" },
    { "ysf_host", 't', "", 0, 47, "" }, { "ysf_port", 'i', "42000", 1, 65535, "" }, { "ysf_dgid", 'i', "0", 0, 99, "" },
    { "p25_host", 't', "", 0, 47, "" }, { "p25_port", 'i', "41000", 1, 65535, "" }, { "p25_tg", 'i', "0", 0, 65535, "" },
    { "p25_nac", 't', "293", 0, 3, "" },
    { "nxdn_host", 't', "", 0, 47, "" }, { "nxdn_port", 'i', "41400", 1, 65535, "" }, { "nxdn_tg", 'i', "0", 0, 65535, "" },
    { "nxdn_ran", 'i', "1", 0, 63, "" },
    { "m17_host", 't', "", 0, 47, "" }, { "m17_port", 'i', "17000", 1, 65535, "" },
    { "m17_mod", 'c', "A", 0, 0, "A B C D E F G H I J K L M N O P Q R S T U V W X Y Z" }, { "m17_can", 'i', "0", 0, 15, "" },
    { "m17_listen", 'c', "0", 0, 0, "0 1" },
    { "rfside", 'c', "0", 0, 0, "0 1 2" }, { "hhtx", 'c', "0", 0, 0, "0 1" }, { "hhrx", 'c', "0", 0, 0, "0 1" },
    { "rfshow", 'c', "1", 0, 0, "0 1" }, { "rftx_on", 'c', "0", 0, 0, "0 1" }, { "rfmhz", 't', "", 0, 10, "" },
    { "txtrim", 'i', "0", -3000, 3000, "" },
    { "pwrcap", 'c', "10", 0, 0, "0 5 10 25 50 100" }, { "satguard", 'c', "1", 0, 0, "0 1" }, { "noband", 't', "", 0, 47, "" },
    { "cwid", 'c', "10", 0, 0, "0 5 10 15" }, { "cwidwpm", 'c', "20", 0, 0, "15 20 25" }, { "attend", 'c', "1", 0, 0, "1 0" },
    { "presmin", 'c', "15", 0, 0, "5 10 15 30" }, { "idlemin", 'c', "60", 0, 0, "15 30 60 120 240" },
    { "tot", 'c', "180", 0, 0, "30 60 90 120 180 300 600" }, { "callsph", 'c', "60", 0, 0, "0 30 60 120" },
    { "netrun", 'c', "10", 0, 0, "0 5 10 20" }, { "selfonly", 'c', "1", 0, 0, "0 1" }, { "allow", 't', "", 0, 47, "" },
    { "txhang", 'i', "1000", 0, 4000, "" }, { "rfhang", 'i', "10", 0, 60, "" }, { "nethang", 'i', "3", 0, 30, "" },
    { "hear", 'c', "1", 0, 0, "0 1" }, { "mute", 'c', "2", 0, 0, "0 1 2" },
};
static char V[K_N][KVS_VMAX];
static char cfgb[2560];
static void cfg_load(void) { kvs_load("BILLYSPT.CFG", BS_CK, K_N, V, cfgb, sizeof cfgb); }
static int cfg_save(void) { return kvs_save("BILLYSPT.CFG", "# BillySpot settings (the setup wizard's and SETUP's; the manual has every key)\r\n", BS_CK, K_N, V, cfgb, sizeof cfgb); }

/* BICAT.CFG: mycall (the call when ours is empty) and txmax (the time-out is clamped under it) */
static char mycall[11]; static int txmax_s = 120;
static void bicat_cfg_read(void)
{
    static const struct kvs_ck BK[2] = { { "mycall", 't', "", 0, 10, "" }, { "txmax", 'i', "120", 5, 600, "" } };
    char v[2][KVS_VMAX]; kvs_load("BICAT.CFG", BK, 2, v, cfgb, sizeof cfgb);
    scpy(mycall, v[0], sizeof mycall); txmax_s = (int)num(v[1]);
}

/* ---------------------------------------------------------------- BILLYSPT.KEY: name=password lines (never shown) */
static char pw[65];
static void key_load(const char *name)
{
    char b[512]; sc_wipe(pw, sizeof pw);
    int fd = icap_open("BILLYSPT.KEY", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) { sc_wipe(b, sizeof b); return; } b[n] = 0;
    const char *v; int k = kvs_find(b, name, &v);
    if (k > 0 && k < (int)sizeof pw) { for (int i = 0; i < k; i++) pw[i] = v[i]; pw[k] = 0; }
    sc_wipe(b, sizeof b);
}

/* ---------------------------------------------------------------- settings -> the engine's */
static struct spot_set C; static struct hbp_cfg HC; static char opts[128], latb[12], lonb[12], descb[20] = "BillySpot IC-705";
static const char *const MNAME[6] = { "DMR", "YSF", "P25", "NXDN", "M17", "DSTAR" };
static const int MDV[6] = { DV_MODE_DMR, DV_MODE_YSF, DV_MODE_P25, DV_MODE_NXDN, DV_MODE_M17, DV_MODE_DSTAR };
static int mode_i(void) { for (int i = 0; i < 6; i++) if (seq(V[K_MODE], MNAME[i])) return i; return 0; }
static uint32_t mhz_hz(const char *s)          /* "446.55" -> 446550000; 0 when not a frequency            */
{
    uint32_t m = 0, f = 0, d = 0; int i = 0;
    for (; s[i] >= '0' && s[i] <= '9'; i++) m = m * 10u + (uint32_t)(s[i] - '0');
    if (s[i] == '.') for (i++; s[i] >= '0' && s[i] <= '9'; i++) if (d < 6) { f = f * 10u + (uint32_t)(s[i] - '0'); d++; }
    if (s[i] || m < 144 || m > 450) return 0;
    while (d < 6) { f *= 10u; d++; }
    return m * 1000000u + f;
}
/* "430.0-431.5 440-441" -> refused ranges in kHz */
static void parse_bands(void)
{
    const char *s = V[K_NOBAND]; C.nband = 0;
    while (*s && C.nband < SP_NBAND) {
        while (*s == ' ') s++;
        char a[16]; int n = 0; while (*s && *s != '-' && *s != ' ' && n < 15) a[n++] = *s++; a[n] = 0;
        if (*s != '-') break;
        s++;
        char b[16]; n = 0; while (*s && *s != ' ' && n < 15) b[n++] = *s++; b[n] = 0;
        uint32_t lo = mhz_hz(a) / 1000u, hi = mhz_hz(b) / 1000u;
        if (lo && hi >= lo) { C.band_lo[C.nband] = lo; C.band_hi[C.nband] = hi; C.nband++; }
    }
}
static void parse_allow(void)
{
    const char *s = V[K_ALLOW]; C.nallow = 0;
    while (*s && C.nallow < 8) { while (*s == ' ') s++; uint32_t v = 0; int d = 0; while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s++ - '0'); d++; }
        if (d) C.allow[C.nallow++] = v;
        while (*s && *s != ' ') s++; }
}
/* the options packet a network wants, from the static talk groups (dmr_ts1 / dmr_ts2: "91 3100") */
static char *tglist(char *p, const char *pre, const char *list, int numbered)
{
    int k = 1;
    for (const char *s = list; *s; ) {
        while (*s == ' ') s++;
        if (!*s) break;
        p = ps(p, pre); if (numbered) { *p++ = '_'; p = pu(p, (uint32_t)k++); } *p++ = '=';
        while (*s && *s != ' ') *p++ = *s++;
        *p++ = ';'; *p = 0;
        if (!numbered) { while (*s && *s != ' ') s++; }
    }
    return p;
}
static void make_options(void)
{
    char *p = opts; opts[0] = 0;
    if (seq(V[K_DMRNET], "DMRPLUS")) {
        p = ps(p, "StartRef="); p = ps(p, V[K_DMRREF]); p = ps(p, ";RelinkTime=60;UserLink=1;");
        p = tglist(p, "TS1", V[K_DMRTS1], 1); p = tglist(p, "TS2", V[K_DMRTS2], 1);
    } else if (seq(V[K_DMRNET], "FDMR") || seq(V[K_DMRNET], "TGIF")) {
        if (V[K_DMRTS1][0]) { p = ps(p, "TS1="); for (const char *s = V[K_DMRTS1]; *s; s++) *p++ = *s == ' ' ? ',' : *s; *p++ = ';'; *p = 0; }
        if (V[K_DMRTS2][0]) { p = ps(p, "TS2="); for (const char *s = V[K_DMRTS2]; *s; s++) *p++ = *s == ' ' ? ',' : *s; *p++ = ';'; *p = 0; }
        if (seq(V[K_DMRNET], "FDMR")) p = ps(p, "VOICE=0;");
    }
}
static const char *host_of(int m) { static const int k[6] = { K_DMRHOST, K_YSFHOST, K_P25HOST, K_NXHOST, K_M17HOST, -1 }; return k[m] < 0 ? "" : V[k[m]]; }
static uint32_t port_of(int m) { static const int k[6] = { K_DMRPORT, K_YSFPORT, K_P25PORT, K_NXPORT, K_M17PORT, -1 }; return k[m] < 0 ? 0 : num(V[k[m]]); }
static uint32_t hexv(const char *s) { uint32_t v = 0; for (; *s; s++) v = v * 16u + (uint32_t)(*s >= 'a' ? *s - 'a' + 10 : *s >= 'A' ? *s - 'A' + 10 : *s - '0'); return v; }
static void settings_apply(void)
{
    int m = mode_i(); uint8_t *z = (uint8_t *)&C; for (unsigned i = 0; i < sizeof C; i++) z[i] = 0;
    C.mode = MDV[m];
    scpy(C.call, V[K_CALL][0] ? V[K_CALL] : mycall, sizeof C.call);
    for (int i = 0; C.call[i]; i++) if (C.call[i] >= 'a' && C.call[i] <= 'z') C.call[i] = (char)(C.call[i] - 32);
    C.dmrid = alldig(V[K_DMRID]) ? num(V[K_DMRID]) : 0; C.nxdnid = num(V[K_NXDNID]);
    C.p25id = alldig(V[K_P25ID]) ? num(V[K_P25ID]) : C.dmrid;
    C.rfmode = (int)num(V[K_RFSIDE]); C.hhtx = V[K_HHTX][0] == '1'; C.hhrx = V[K_HHRX][0] == '1'; C.rfshow = V[K_RFSHOW][0] == '1';
    C.rftx_on = V[K_RFTXON][0] == '1'; C.rf_hz = mhz_hz(V[K_RFMHZ]); C.txtrim = snum(V[K_TXTRIM]);
    C.cc = (int)num(V[K_DMRCC]); C.slot = (int)num(V[K_DMRSLOT]); C.dmrbs = V[K_DMRBS][0] == '1';
    C.tg = m == 0 ? num(V[K_DMRTG]) : m == 2 ? num(V[K_P25TG]) : m == 3 ? num(V[K_NXTG]) : 0;
    C.nac = (int)hexv(V[K_P25NAC]); C.ran = (int)num(V[K_NXRAN]); C.dgid = (int)num(V[K_YSFDGID]); C.can = (int)num(V[K_M17CAN]);
    C.selfonly = V[K_SELFONLY][0] == '1'; parse_allow();
    C.pwrcap = (int)num(V[K_PWRCAP]); C.satguard = V[K_SATGUARD][0] == '1'; parse_bands();
    C.cwid_min = (int)num(V[K_CWID]); C.cwid_wpm = (int)num(V[K_CWIDWPM]);
    C.attended = V[K_ATTEND][0] == '1'; C.presmin = (int)num(V[K_PRESMIN]); C.idlemin = (int)num(V[K_IDLEMIN]);
    C.txmax_s = txmax_s; C.tot_s = (int)num(V[K_TOT]);
    if (C.tot_s > txmax_s - 2) C.tot_s = txmax_s - 2;               /* under B-ICAT's txmax (design 8.2)             */
    C.callsph = (int)num(V[K_CALLSPH]); C.netrun = (int)num(V[K_NETRUN]);
    C.netjit_ms = (int)num(V[K_NETJIT]); C.txhang_ms = (int)num(V[K_TXHANG]); C.rfhang_ms = (int)num(V[K_RFHANG]) * 1000;
    C.nethang_ms = (int)num(V[K_NETHANG]) * 1000; C.hear = V[K_HEAR][0] == '1';
    /* the DMR login */
    uint8_t *h = (uint8_t *)&HC; for (unsigned i = 0; i < sizeof HC; i++) h[i] = 0;
    int es = alldig(V[K_ESSID]) && num(V[K_ESSID]) >= 1 && num(V[K_ESSID]) <= 99;    /* the hotspot suffix 01-99   */
    HC.id = C.dmrid ? (es ? C.dmrid * 100u + num(V[K_ESSID]) : C.dmrid) : 0;
    HC.call = C.call; HC.rx_hz = HC.tx_hz = C.rf_hz; HC.power = 1; HC.cc = C.cc; HC.height = 0;
    const struct bicat_stats *st = bicat_stats(); latb[0] = lonb[0] = 0;
    if (st && st->gps_fix) {                                           /* the config packet's position, from the GPS */
        int32_t la = st->lat_e5 / 100, lo = st->lon_e5 / 100; char *p = latb;   /* 4 decimals */
        if (la < 0) { *p++ = '-'; la = -la; } p = pu(p, (uint32_t)la / 1000u); *p++ = '.'; { uint32_t f = (uint32_t)la % 1000u; *p++ = (char)('0' + f / 100); *p++ = (char)('0' + f / 10 % 10); *p++ = (char)('0' + f % 10); *p = 0; }
        p = lonb; if (lo < 0) { *p++ = '-'; lo = -lo; } p = pu(p, (uint32_t)lo / 1000u); *p++ = '.'; { uint32_t f = (uint32_t)lo % 1000u; *p++ = (char)('0' + f / 100); *p++ = (char)('0' + f / 10 % 10); *p++ = (char)('0' + f % 10); *p = 0; }
    }
    HC.lat = latb; HC.lon = lonb; HC.loc = V[K_DMRLOC]; HC.desc = descb; HC.url = ""; HC.sw = "BillySpot " VERSION; HC.pkg = "B-ICAT";
    make_options(); HC.options = opts;
    static const char *const kdef[6] = { "bm", "tgif", "fdmr", "dmrplus", "xlx", "hbp" };
    static const char *const nets[6] = { "BM", "TGIF", "FDMR", "DMRPLUS", "XLX", "HBP" };
    const char *kn = V[K_DMRKEY]; if (!kn[0]) for (int i = 0; i < 6; i++) if (seq(V[K_DMRNET], nets[i])) kn = kdef[i];
    if (m == 0) key_load(kn); else sc_wipe(pw, sizeof pw);
    HC.password = pw;
}

/* ---------------------------------------------------------------- the platform for spot_core.h */
static int sock = -1, last_net_err;
static int p_reopen(void)
{
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    int m = mode_i(); int h = icap_net_open(host_of(m), port_of(m), ICAP_NET_UDP, 5000);
    if (h < 0) { last_net_err = h; return h; }
    sock = h; last_net_err = 0; return 0;
}
static int p_send(const uint8_t *b, int n) { if (sock < 0) return -1; int r = icap_net_send(sock, b, (uint32_t)n, 1000); if (r < 0) last_net_err = r; return r; }
static int p_recv(uint8_t *b, int max)
{
    if (sock < 0) return 0;
    int r = icap_net_recv(sock, b, (uint32_t)max, 0);
    if (r == ICAP_E_TIMEOUT || r == 0) return 0;
    if (r < 0) last_net_err = r;
    return r;
}
static int t_gate(void) { struct bicat_cap c; return bicat_probe(BICAT_F_TX_MODES, &c) == 0 ? (int)c.cur : -1; }
static int t_rate(uint32_t hz) { return bicat_tx_set_rate(hz); }
static int t_begin(void) { bicat_tx_set_keying(BICAT_KEY_IMMEDIATE); return icap_tx_begin(); }
static int t_write(const int16_t *b, int n) { return icap_tx_write(b, n); }
static uint32_t t_ticks(void) { return icap_ticks(); }
static void t_sleep(uint32_t ms) { icap_sleep_ms(ms); }
static const struct tg_ops TXO = { t_gate, t_rate, t_begin, t_write, icap_tx_end, t_ticks, t_sleep, icap_should_stop, 0, 0 };
static int p_radio(struct spot_radio *r)
{
    struct icap_radio rs; if (icap_radio_state(&rs) != 0) return -1;
    r->freq_hz = rs.freq_hz; r->fmd = (rs.mode & 0xF0) == 0x70;       /* FM; B-ICAT's gate asks for its DATA flag   */
    r->ptt = (rs.reserved[0] & BICAT_RS_PTT_VALID) && (rs.reserved[0] & BICAT_RS_OPERATOR);
    r->other_tx = 0; r->power_pct = -1;                                /* Icom's RF POWER byte: not located yet (R6) */
    return 0;
}
static int p_hb(void) { return 0; }                                    /* the transmit heartbeat arrives with RB      */
static int log_on = 1;
static void p_log(const char *s) { if (log_on) icap_decode_out(s); }
static uint32_t p_ms(void) { return icap_ticks(); }

/* ---------------------------------------------------------------- local hear: one card module at a time
 * VOXIMBE.MOD (own IMBE for P25, own Codec 2 3200 for M17) or AMBE2RX.MOD (bring your own, receive only:
 * docs/AMBE2_BYO_MODULE.md) for DMR / NXDN / YSF DN. Absent: the caller and ID only. */
static struct dv_vocoder VOC; static const struct a2rx_exports *A2; static void *a2_st;
static int mod_cur, mod_want, a2_fail, mod_fail[3];    /* 0 none, 1 VOXIMBE, 2 AMBE2RX; mod_fail: tried, not there
                                                        * (said once; tried again only at the next link: the emulator
                                                        * showed a retry per voice frame starving the UI loop)       */
static int16_t PCM[160];
static void mod_load(int which)
{
    void *ex = 0, *mem = 0; uint32_t memsz = 0; mod_cur = 0; A2 = 0;
    if (V[K_HEAR][0] != '1') return;
    if (which == 1) {
        if (bicat_mod_load("VOXIMBE.MOD", &ex, &mem, &memsz) != 0 || !ex) { mod_fail[1] = 1; icap_decode_out("no VOXIMBE.MOD (or t2exec=0): caller and ID only"); return; }
        const struct voxown_exports *x = (const struct voxown_exports *)ex;
        if (x->magic != VOXOWN_MAGIC || x->abi != VOXOWN_ABI || x->init(mem, memsz) != 0) { mod_fail[1] = 1; return; }
        VOC.state = mem; VOC.codecs = x->codecs; VOC.decode = x->decode; VOC.reset = x->reset; VOC.encode = 0;   /* no TX use */
        mod_cur = 1; icap_decode_out("voice: VOXIMBE.MOD");
    } else {
        if (bicat_mod_load(A2RX_NAME, &ex, &mem, &memsz) != 0 || !ex) { mod_fail[2] = 1; icap_decode_out("AMBE+2 voice: no decoder module (bring your own AMBE2RX.MOD): caller and ID only"); return; }
        const struct a2rx_exports *x = (const struct a2rx_exports *)ex;
        int k = a2rx_check(x, memsz); if (!k && x->init(mem, memsz) != 0) k = 9;
        if (k) { mod_fail[2] = 1; char t[40], *p = ps(t, A2RX_NAME " refused "); pu(p, (uint32_t)k); icap_decode_out(t); return; }
        A2 = x; a2_st = mem; mod_cur = 2; a2_fail = 0;
        char t[48], *p = ps(t, "voice: "); ps(p, x->id); icap_decode_out(t);
    }
}
static int mod_for(int mode) { return mode == DV_MODE_P25 || mode == DV_MODE_M17 ? 1 : 2; }
static void spk(int n) { int off = 0, tries = 0; while (off < n && tries < 3) { int k = bicat_spk_write(PCM + off, n - off); if (k < 0) break; if (k == 0) tries++; off += k > 0 ? k : 0; } }
static struct spot S;
static void p_voice(void *ctx, int dir, int mode, int codec, const uint8_t *bits, int nbits)
{
    (void)ctx; (void)dir;
    if (S.keyed) return;                                  /* while transmitting: not played (radio check R5)          */
    int want = mod_for(mode);
    if (mod_cur != want) { if (!mod_fail[want]) mod_want = want; return; }   /* swapped in the main loop (half view only) */
    if (mod_cur == 1) {
        if (!((VOC.codecs() >> codec) & 1)) return;
        int fb = codec == DV_VC_IMBE_144 ? 144 : nbits;
        for (int o = 0; o + fb <= nbits; o += fb) { int n = VOC.decode(VOC.state, codec, bits + (codec == DV_VC_C2_3200 ? o / 8 : o), fb, PCM, 160); if (n > 0) spk(n); }
        return;
    }
    if (mod_cur == 2 && A2) {                              /* AMBE2RX: fec72 then decode49 (49-bit frames: decode only) */
        int fb = codec == DV_VC_AMBE2_49 ? 49 : 72;
        for (int o = 0; o + fb <= nbits; o += fb) {
            struct a2rx_err e; uint8_t b49[49]; const uint8_t *b = bits + o; e.c0 = e.c1 = e.total = 0; e.flags = 0;
            int n = -1;
            if (fb == 49 || (A2->fec72(a2_st, b, b49, &e) >= 0 && (b = b49))) n = A2->decode49(a2_st, b, &e, PCM);
            if (n != 160) { if (++a2_fail >= A2RX_MAXFAIL) { A2 = 0; mod_cur = 0; mod_fail[2] = 1; icap_decode_out(A2RX_NAME " failed: voice off"); } return; }
            a2_fail = 0; spk(160);
        }
    }
}
static int p_fec72(void *ctx, const uint8_t *a72, uint8_t *b49)   /* NXDN RF -> network: only with the module   */
{ (void)ctx; if (mod_cur != 2 || !A2) return -1; struct a2rx_err e; return A2->fec72(a2_st, a72, b49, &e); }
static struct spot_plat PL = { p_reopen, p_send, p_recv, &TXO, p_radio, p_hb, p_log, p_ms, p_voice, 0, 0, 0 };

/* ---------------------------------------------------------------- the app heap (icap_heap: 96 KB minus the 20 KB stack).
 * Not bicat_alloc: that is B-ICAT's own small heap (the emulator showed 41.8 KB refused there). FRANKEN's receiver is
 * carved once and kept; SETUP's form takes the space after it while it is open. */
static uint8_t *hp; static uint32_t hleft;
static void *carve(uint32_t n, int keep)
{
    if (!hp) { hp = (uint8_t *)icap_heap(); hleft = icap_heap_size(); }
    uint32_t pad = (uint32_t)(-(uintptr_t)hp & 7u);
    if (!hp || n + pad > hleft) return 0;
    void *r = hp + pad;
    if (keep) { hp += n + pad; hleft -= n + pad; }
    return r;
}
/* ---------------------------------------------------------------- FRANKEN's receiver (in the app heap: 41.8 KB) */
static struct dv_rx *RX;
static void r_frame(void *c, const struct dv_frame *f) { (void)c; spot_rf_frame(&S, f); }
static void r_end(void *c, const struct dv_callrec *k) { (void)c; (void)k; spot_rf_call_end(&S); }
static void r_voice(void *c, int mode, const uint8_t *b, int n)
{
    (void)c; spot_rf_voice(&S, mode & 15, b, n);
    if (C.hear) p_voice(0, HD_RF, mode & 15, dv_voice_codec(mode, n), b, n);
}
static struct dv_voice_sink RVS = { 0, r_voice };

/* ---------------------------------------------------------------- state */
static struct view VW; static struct gfx_surf SF; static int dirty = 1, notice, ready, linked_mode, tuned; static uint32_t tuned_from;
static const char *why_not = "";
static void link_start(void)
{
    ready = 0; settings_apply();
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    int m = mode_i(); linked_mode = m;
    if (m == 5) { why_not = "D-STAR: the radio's own DV gateway (HANDHELD shows the steps)"; return; }
    if (!host_of(m)[0]) { why_not = "no server: set the host in SETUP (no host lists ship)"; return; }
    PL.fec72 = C.mode == DV_MODE_NXDN ? p_fec72 : 0;
    if (spot_init(&S, &PL, &C, &HC, V[K_M17MOD][0], V[K_M17LISTEN][0] == '1') != 0) { why_not = "settings refused (the log says why)"; return; }
    /* the RF side: the receiver only when it is used; tune only for the bridge (BICAT_CAP_TUNE) */
    if (spot_rf_listen(&C)) {
        if (!RX) RX = (struct dv_rx *)carve(sizeof(struct dv_rx), 1);
        if (RX) { dv_rx_init(RX, 24000); RX->enabled = 1 << (C.mode - 1); RX->sink.frame = r_frame; RX->sink.call_end = r_end; RX->voice = &RVS; }
        else icap_decode_out("no heap for the RF receiver: RF side off");
    }
    if ((spot_rf_tx(&C) || spot_rf_rx(&C)) && C.rf_hz) {
        struct icap_radio rs; if (!tuned && icap_radio_state(&rs) == 0) tuned_from = rs.freq_hz;
        if (bicat_tune((uint32_t)((int32_t)C.rf_hz + C.txtrim), BICAT_TUNE_FMD) == 0) tuned = 1;
        else icap_decode_out("tune refused: set the hotspot frequency in FM-D by hand");
    }
    bicat_spk_set_mute(num(V[K_MUTE]));
    char t[96], *p = ps(t, "BillySpot v" VERSION " "); p = ps(p, MNAME[m]); *p++ = ' '; p = ps(p, host_of(m)); *p++ = ':'; p = pu(p, port_of(m));
    p = ps(p, spot_rf_tx(&C) ? (spot_rf_rx(&C) ? ", bridge" : ", handheld TX only") : spot_rf_rx(&C) ? ", handheld RX only" : ", 705 only");
    icap_decode_out(t);
    mod_fail[1] = mod_fail[2] = 0; if (VW.half) mod_load(mod_for(C.mode));
    ready = 1; spot_start(&S);
}
static void link_end(int wait)
{
    if (!ready) return;
    spot_stop(&S);
    for (uint32_t t0 = icap_ticks(); wait && S.L->st == SL_CLOSING && icap_ticks() - t0 < 2500u; ) { spot_poll(&S); icap_sleep_ms(20); }
    if (sock >= 0) { icap_net_close(sock); sock = -1; }
    icap_decode_out("link closed");
    bicat_spk_stop(); ready = 0;
}

/* ---------------------------------------------------------------- screen */
static const char *floor_name(void)
{
    if (!ready) return "OFF";
    if (S.keyed) return "NET>RF";
    switch (S.floor) { case FL_RFNET: return "RF>NET"; case FL_RFHANG: case FL_NETHANG: case FL_TXHANG: return "HANG"; default: break; }
    if (S.net.active) return S.net.why && S.net.why != SG_705ONLY ? (S.net.why >= SG_PRESENCE && S.net.why <= SG_BUDGET_RUN ? "PAUSED" : "NO TX") : "NET";
    if (S.rf.active) return "RF";
    return "IDLE";
}
static char *call_txt(char *p, uint32_t id, const char *call)
{
    if (call && call[0]) return ps(p, call);
    if (!id) return ps(p, "?");
    return pu(p, id);
}
static char *mhz(char *p, uint32_t hz) { p = pu(p, hz / 1000000u); *p++ = '.'; uint32_t k = hz / 1000u % 1000u; *p++ = (char)('0' + k / 100); *p++ = (char)('0' + k / 10 % 10); *p++ = (char)('0' + k % 10); *p = 0; return p; }
static char *ago(char *p, uint32_t ms) { uint32_t s = ms / 1000u; if (s < 60) { p = pu(p, s); return ps(p, "s"); } if (s < 3600) { p = pu(p, s / 60); return ps(p, "m"); } p = pu(p, s / 3600); return ps(p, "h"); }
static const char *rf_side_txt(void)
{ return spot_rf_tx(&C) ? (spot_rf_rx(&C) ? "BRIDGE" : "HH TX ONLY") : spot_rf_rx(&C) ? "HH RX ONLY" : "705 ONLY"; }
static void title(void)
{
    char t[96], *p;
    gfx_fill(&SF, 0, 0, W, 20, C_BAR); gfx_hline(&SF, 0, 19, W, C_ACC);
    gfx_text(&SF, 6, 2, "BillySpot", GFX_FONT_S, C_ACC);
    p = ps(t, MNAME[mode_i()]); *p++ = ' ';
    if (mode_i() == 0) { p = ps(p, V[K_DMRNET]); if (C.tg) { p = ps(p, " TG "); p = pu(p, C.tg); } }
    else if (mode_i() == 4) { p = ps(p, "mod "); p = ps(p, V[K_M17MOD]); }
    else if (C.tg) { p = ps(p, "TG "); p = pu(p, C.tg); }
    gfx_text(&SF, 84, 2, t, GFX_FONT_S, C_TXT);
    const char *st = !ready ? "NOT SET" : sl_state_name(S.L->st);
    gfx_text(&SF, 230, 2, st, GFX_FONT_S, !ready || S.L->st == SL_REFUSED ? C_BAD : S.L->st == SL_LINKED ? C_OK : C_ACC);
    p = t; if (C.rf_hz && spot_rf_listen(&C)) { p = mhz(p, C.rf_hz); *p++ = ' '; } ps(p, rf_side_txt());
    gfx_text(&SF, 316, 2, t, GFX_FONT_S, spot_rf_tx(&C) && C.rftx_on ? C_BAD : C_DIM);
    gfx_text(&SF, 466, 2, "?", GFX_FONT_S, C_DIM);
}
static void caller(int y)
{
    char t[96], *p; const struct spot_call *k = S.rf.active ? &S.rf : &S.net;
    if (!ready || !k->active) {
        p = t;
        if (!ready) ps(p, why_not);
        else if (S.L->st != SL_LINKED) { p = ps(p, sl_state_name(S.L->st)); if (S.L->why) { p = ps(p, ": "); ps(p, sl_why_name(S.L->why)); } if (last_net_err == ICAP_E_NONET) ps(p, " (NO WI-FI: join it in Icom's WLAN menu)"); }
        else { p = ps(p, "linked, "); p = pu(p, S.L->n_ka); ps(p, " keep-alives"); }
        gfx_text(&SF, 80, y, t, GFX_FONT_S, ready && S.L->st == SL_LINKED ? C_TXT : C_ACC);
        return;
    }
    p = call_txt(t, k->src, k->scall); gfx_text(&SF, 80, y - 2, t, GFX_FONT_L, C_TXT);
    p = ps(t, "-> "); p = call_txt(p, k->dst, k->dcall);
    p = ps(p, "  "); p = pu(p, (icap_ticks() - k->t0) / 1000u); p = ps(p, " s");
    if (k->why && k->why != SG_705ONLY) { p = ps(p, "  "); ps(p, sg_why(k->why)); }
    gfx_text(&SF, 80, y + 22, t, GFX_FONT_S, k->why && k->why != SG_705ONLY ? C_ACC : C_DIM);
}
static void heard(int y0, int nl)
{
    char t[96], *p;
    for (int i = 0; ready && i < nl && i < S.n_heard; i++) {
        const struct spot_heard *e = &S.heard[i];
        static const char *const D[5] = { "", "RF>NET", "NET>RF", "NET", "RF" };
        p = ps(t, D[e->dir < 5 ? e->dir : 0]); while (p - t < 7) *p++ = ' '; *p = 0;
        p = call_txt(p, e->src, e->scall); while (p - t < 18) *p++ = ' '; *p = 0;
        p = call_txt(p, e->dst, e->dcall); while (p - t < 30) *p++ = ' '; *p = 0;
        p = pu(p, e->ms / 1000u); p = ps(p, " s  "); p = ago(p, icap_ticks() - e->t_end);
        if (e->why && e->why != SG_705ONLY) { p = ps(p, "  "); ps(p, sg_why(e->why)); } else if (e->enc) ps(p, "  encrypted");
        gfx_text(&SF, 8, y0 + i * 16, t, GFX_FONT_S, i == 0 ? C_TXT : C_DIM);
    }
}
static const char *const NOTE[6] = {                     /* 56 characters at most a line (the panel's width) */
    "BillySpot links the 705 to DMR, YSF, P25, NXDN or M17.",
    "705 ONLY (default): never transmits; hear the network here",
    "BRIDGE: transmits network calls to your handheld when tx=1",
    "and RF transmit are on. Keep RF POWER low (power cap).",
    "You are the control operator. PTT never talks to the net.",
    "Touch here: I understand.",
};
static int need_pwr_ack(void) { return ready && spot_rf_tx(&C) && C.pwrcap && !S.pwr_ack; }
static void draw(void)
{
    title();
    char t[96], *p; int h = SF.h;
    gfx_fill(&SF, 0, 20, W, h - 20, C_BG);
    if (notice) {
        for (int i = 0; i < 6; i++) gfx_text(&SF, 8, 24 + i * 15, NOTE[i], GFX_FONT_S, i == 2 || i == 4 ? C_BAD : i == 5 ? C_ACC : C_TXT);
        view_present(&VW); dirty = 0; return;
    }
    const char *fl = floor_name(); int tx = ready && S.keyed;
    gfx_px bx = tx ? C_RED : seq(fl, "RF>NET") ? C_GRN : seq(fl, "NO TX") || seq(fl, "PAUSED") ? C_BTN : C_BTN;
    gfx_fill(&SF, 6, 24, 68, 40, bx); gfx_frame(&SF, 6, 24, 68, 40, tx ? C_BAD : C_DIM);
    gfx_text(&SF, 40 - gfx_text_w(fl, GFX_FONT_S) / 2, 37, fl, GFX_FONT_S, C_TXT);
    caller(26);
    int nl = VW.half ? 2 : 6, y0 = VW.half ? 70 : 72;
    heard(y0, nl);
    if (!VW.half) {
        p = ps(t, "in "); p = pu(p, ready ? S.L->n_rx : 0); p = ps(p, " out "); p = pu(p, ready ? S.L->n_tx : 0);
        p = ps(p, "  links "); p = pu(p, ready ? S.L->n_links : 0); p = ps(p, " lost "); p = pu(p, ready ? S.L->n_lost : 0);
        p = ps(p, "  keyups "); p = pu(p, ready ? S.n_keyups : 0); p = ps(p, "  CW ID "); p = pu(p, ready ? S.n_cwid : 0);
        p = ps(p, "  TOT "); pu(p, ready ? S.n_tot : 0);
        gfx_text(&SF, 8, 182, t, GFX_FONT_S, C_DIM);
        static const char *const B[5] = { "SETUP", "PROFILE", "HANDHELD", "TALK", "EXIT" };
        for (int i = 0; i < 5; i++) {
            const char *b = i == 3 && need_pwr_ack() ? "POWER OK" : B[i]; int x = i * 96;
            int grey = i == 3 && !need_pwr_ack();
            gfx_fill(&SF, x + 1, 217, 94, 22, grey ? C_BG : C_BTN); gfx_frame(&SF, x + 1, 217, 94, 22, grey ? C_GRY : C_BTN);
            gfx_text(&SF, x + 48 - gfx_text_w(b, GFX_FONT_S) / 2, 220, b, GFX_FONT_S, grey ? C_GRY : C_TXT);
        }
        gfx_text(&SF, 8, 199, need_pwr_ack() ? "set RF POWER at or below the cap, then touch POWER OK" : "TALK (705 mic to the network): needs runtime RB", GFX_FONT_S, need_pwr_ack() ? C_ACC : C_GRY);
    }
    if (VW.half) {
        p = t;
        if (!spot_rf_tx(&C)) ps(p, "705 ONLY: never transmits. Network audio plays here.");
        else if (!C.rftx_on) ps(p, "BRIDGE chosen, RF transmit off (rftx_on=0): no key-up");
        else { p = ps(p, "BRIDGE: transmits on "); p = mhz(p, C.rf_hz); ps(p, " FM-D. Touch: full view"); }
        gfx_fill(&SF, 0, h - 16, W, 16, tx ? C_RED : C_BAR);
        gfx_text(&SF, 6, h - 15, t, GFX_FONT_S, tx ? C_TXT : spot_rf_tx(&C) && C.rftx_on ? C_BAD : C_ACC);
    }
    view_present(&VW); dirty = 0;
}
static void view_to(int half) { if (view_open(&VW, half) == 0) { SF = VW.s; dirty = 1; } if (!VW.half) mod_cur = 0; else if (!mod_fail[mod_for(C.mode)]) mod_want = mod_for(C.mode); }
static void ack(void)
{
    notice = 0; dirty = 1;
    int fd = icap_open("BILLYSPT.ACK", ICAP_O_WRITE); if (fd >= 0) { icap_write(fd, "notice read\r\n", 13); icap_close(fd); }
}
/* HANDHELD: what to program into the handheld (design 1.5), and D-STAR's steps */
static void handheld(void)
{
    static const char *const L[6][6] = {
        { "DMR: RX = TX = the hotspot frequency (simplex)", "colour code and time slot as BillySpot's (CC, TS)", "TX contact: the talk group; RX group list with it",
          "BrandMeister: private call 4000 unlinks, 9990 parrot", "XLX: TG 4001-4026 = module A-Z, talk on TG 9", "" },
        { "YSF: the hotspot frequency; DN (digital narrow)", "DG-ID 0, or the profile's", "Wires-X commands pass through to the reflector", "VW calls relay; DN plays only with AMBE2RX.MOD", "", "" },
        { "P25: the hotspot frequency", "NAC as the profile's (293 by default)", "talk group = the reflector number", "heard on the 705 with VOXIMBE.MOD (own IMBE)", "", "" },
        { "NXDN: the hotspot frequency, RAN as the profile's", "talk group = the reflector number", "network -> RF: not possible (no FEC encoder)",
          "RF -> network and hearing: with AMBE2RX.MOD", "an NXDN ID (nxdnid) is required", "" },
        { "M17: the hotspot frequency; CAN as the profile's", "destination ALL (or a call); the module is BillySpot's", "heard on the 705 with VOXIMBE.MOD (own Codec 2)", "", "", "" },
        { "D-STAR: the 705's own DV gateway (Icom), no BillySpot", "MENU > SET > WLAN Set: join Wi-Fi (station mode)",
          "DV GW > Internal Gateway: Terminal / Access Point", "register your call on an RS-RP3C gateway server", "forward UDP 40000 to the radio, or UDP hole punch",
          "Advanced Manual section 15 has every step" } };
    view_to(0); if (VW.half) return;
    char t[96], *p; int m = mode_i();
    for (;;) {
        gfx_fill(&SF, 0, 0, W, SF.h, C_BG); gfx_fill(&SF, 0, 0, W, 20, C_BAR); gfx_hline(&SF, 0, 19, W, C_ACC);
        gfx_text(&SF, 6, 2, "BillySpot HANDHELD", GFX_FONT_S, C_ACC);
        for (int i = 0; i < 6; i++) gfx_text(&SF, 8, 28 + i * 18, L[m][i], GFX_FONT_S, C_TXT);
        p = ps(t, "frequency "); p = C.rf_hz ? mhz(p, C.rf_hz) : ps(p, "(not set)");
        p = ps(p, "  CC "); p = pu(p, (uint32_t)C.cc); p = ps(p, "  TS "); p = pu(p, (uint32_t)C.slot); p = ps(p, "  NAC "); p = ps(p, V[K_P25NAC]);
        p = ps(p, "  RAN "); p = pu(p, (uint32_t)C.ran); p = ps(p, "  DG-ID "); p = pu(p, (uint32_t)C.dgid); p = ps(p, "  CAN "); pu(p, (uint32_t)C.can);
        gfx_text(&SF, 8, 150, t, GFX_FONT_S, C_BLU);
        p = ps(t, "your IDs: DMR "); p = ps(p, V[K_DMRID][0] ? V[K_DMRID] : "-"); p = ps(p, "  NXDN "); pu(p, C.nxdnid);
        gfx_text(&SF, 8, 170, t, GFX_FONT_S, C_DIM);
        gfx_text(&SF, 8, 230, "touch to go back", GFX_FONT_S, C_ACC);
        view_present(&VW);
        struct bicat_input e; int done = 0;
        while (bicat_input_get(&e)) if (e.type == BICAT_IN_TOUCH_DOWN || (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT)) done = 1;   /* not
                                                       the touch-up of the tap that opened it (the emulator showed that) */
        if (done || icap_should_stop()) break;
        if (ready) spot_poll(&S);
        icap_sleep_ms(30);
    }
    dirty = 1;
}

/* ---------------------------------------------------------------- SETUP (full screen form; relay keeps running) */
/* OPT fields hold the index of the value among the key's choices; text / number fields hold the value itself */
struct fd { const char *label; int key; uint8_t kind; const char *opts; };
static const struct fd FD[] = {
    { "STATION", -1, BICAT_FK_HEAD, 0 }, { "Call (empty: mycall)", K_CALL, BICAT_FK_TEXT, 0 }, { "DMR ID (7 digits)", K_DMRID, BICAT_FK_NUM, 0 },
    { "Hotspot suffix 01-99", K_ESSID, BICAT_FK_NUM, 0 }, { "NXDN ID (0 none)", K_NXDNID, BICAT_FK_NUM, 0 }, { "P25 ID (empty: DMR)", K_P25ID, BICAT_FK_NUM, 0 },
    { "NETWORK", -1, BICAT_FK_HEAD, 0 }, { "Active profile", K_MODE, BICAT_FK_OPT, "DMR|YSF|P25|NXDN|M17|D-STAR (Icom)" },
    { "Link at start", K_AUTOLINK, BICAT_FK_OPT, "No|Yes" }, { "Jitter buffer ms", K_NETJIT, BICAT_FK_NUM, 0 },
    { "RF SIDE (705 ONLY never transmits)", -1, BICAT_FK_HEAD, 0 },
    { "RF side", K_RFSIDE, BICAT_FK_OPT, "705 only|Bridge to handheld|Custom" },
    { "Custom: HH TX net>RF", K_HHTX, BICAT_FK_OPT, "Off|On" }, { "Custom: HH RX RF>net", K_HHRX, BICAT_FK_OPT, "Off|On" },
    { "Show RF calls", K_RFSHOW, BICAT_FK_OPT, "No|Yes" }, { "RF TX armed (rftx_on)", K_RFTXON, BICAT_FK_OPT, "Off|On" },
    { "Hotspot MHz", K_RFMHZ, BICAT_FK_TEXT, 0 }, { "TX trim Hz", K_TXTRIM, BICAT_FK_TEXT, 0 },
    { "LIMITS (each one your choice)", -1, BICAT_FK_HEAD, 0 },
    { "Power cap", K_PWRCAP, BICAT_FK_OPT, "Off|5 %|10 %|25 %|50 %|100 %" },
    { "Refuse satellites", K_SATGUARD, BICAT_FK_OPT, "Off|On" }, { "Also refuse MHz-MHz", K_NOBAND, BICAT_FK_TEXT, 0 },
    { "CW ID", K_CWID, BICAT_FK_OPT, "Off|Every 5 min|Every 10 min|Every 15 min" }, { "CW ID speed", K_CWIDWPM, BICAT_FK_OPT, "15 wpm|20 wpm|25 wpm" },
    { "Operation", K_ATTEND, BICAT_FK_OPT, "Attended|Unattended (needs RB)" }, { "Presence (min)", K_PRESMIN, BICAT_FK_OPT, "5|10|15|30" },
    { "Unattended t-out min", K_IDLEMIN, BICAT_FK_OPT, "15|30|60|120|240" },
    { "Time-out per over", K_TOT, BICAT_FK_OPT, "30|60|90|120|180|300|600" },
    { "Net calls an hour", K_CALLSPH, BICAT_FK_OPT, "No limit|30|60|120" }, { "Net calls in a row", K_NETRUN, BICAT_FK_OPT, "No limit|5|10|20" },
    { "Only my IDs to net", K_SELFONLY, BICAT_FK_OPT, "Off|On" }, { "Also allow (IDs)", K_ALLOW, BICAT_FK_TEXT, 0 },
    { "TX hang ms", K_TXHANG, BICAT_FK_NUM, 0 }, { "RF hang s", K_RFHANG, BICAT_FK_NUM, 0 }, { "Net hang s", K_NETHANG, BICAT_FK_NUM, 0 },
    { "DMR PROFILE", -1, BICAT_FK_HEAD, 0 },
    { "Network", K_DMRNET, BICAT_FK_OPT, "BrandMeister|TGIF|FreeDMR|DMR+|XLX|Other Homebrew" }, { "Master host", K_DMRHOST, BICAT_FK_TEXT, 0 },
    { "UDP port", K_DMRPORT, BICAT_FK_NUM, 0 }, { "Password line (KEY)", K_DMRKEY, BICAT_FK_TEXT, 0 }, { "Talk group", K_DMRTG, BICAT_FK_NUM, 0 },
    { "Colour code", K_DMRCC, BICAT_FK_NUM, 0 }, { "Time slot", K_DMRSLOT, BICAT_FK_OPT, "TS1|TS2" }, { "Static TGs TS1", K_DMRTS1, BICAT_FK_TEXT, 0 },
    { "Static TGs TS2", K_DMRTS2, BICAT_FK_TEXT, 0 }, { "DMR+ start ref", K_DMRREF, BICAT_FK_NUM, 0 },
    { "BS framing (R3)", K_DMRBS, BICAT_FK_OPT, "Off (DMO)|On (BS)" }, { "Location", K_DMRLOC, BICAT_FK_TEXT, 0 },
    { "YSF PROFILE", -1, BICAT_FK_HEAD, 0 }, { "Reflector host", K_YSFHOST, BICAT_FK_TEXT, 0 }, { "UDP port", K_YSFPORT, BICAT_FK_NUM, 0 },
    { "DG-ID", K_YSFDGID, BICAT_FK_NUM, 0 },
    { "P25 PROFILE", -1, BICAT_FK_HEAD, 0 }, { "Reflector host", K_P25HOST, BICAT_FK_TEXT, 0 }, { "UDP port", K_P25PORT, BICAT_FK_NUM, 0 },
    { "Talk group", K_P25TG, BICAT_FK_NUM, 0 }, { "NAC (hex)", K_P25NAC, BICAT_FK_TEXT, 0 },
    { "NXDN PROFILE", -1, BICAT_FK_HEAD, 0 }, { "Reflector host", K_NXHOST, BICAT_FK_TEXT, 0 }, { "UDP port", K_NXPORT, BICAT_FK_NUM, 0 },
    { "Talk group", K_NXTG, BICAT_FK_NUM, 0 }, { "RAN", K_NXRAN, BICAT_FK_NUM, 0 },
    { "M17 PROFILE", -1, BICAT_FK_HEAD, 0 }, { "Reflector host", K_M17HOST, BICAT_FK_TEXT, 0 }, { "UDP port", K_M17PORT, BICAT_FK_NUM, 0 },
    { "Module", K_M17MOD, BICAT_FK_OPT, "A|B|C|D|E|F|G|H|I|J|K|L|M|N|O|P|Q|R|S|T|U|V|W|X|Y|Z" }, { "CAN", K_M17CAN, BICAT_FK_NUM, 0 },
    { "Connect as", K_M17LISTEN, BICAT_FK_OPT, "Client (relay)|Listen only" },
    { "AUDIO", -1, BICAT_FK_HEAD, 0 }, { "Hear on the 705", K_HEAR, BICAT_FK_OPT, "Off|On" }, { "Mute receiver", K_MUTE, BICAT_FK_OPT, "Never|Always|While playing" },
    { "Passwords: BILLYSPT.KEY only (never shown)", -1, BICAT_FK_HEAD, 0 },
};
#define NFD (int)(sizeof FD / sizeof FD[0])
static struct bicat_field *FF; static char (*FV)[KVS_VMAX];   /* in the heap while SETUP is open (4.6 KB)  */
static int choice_idx(const char *list, const char *v)
{
    int i = 0; for (const char *w = list; *w; i++) { int k = 0; while (w[k] && w[k] != ' ') k++; int j = 0; while (j < k && w[j] == v[j]) j++; if (j == k && !v[k]) return i; w += k; while (*w == ' ') w++; }
    return 0;
}
static void choice_word(const char *list, int idx, char *out)
{
    const char *w = list; for (int i = 0; i < idx && *w; i++) { while (*w && *w != ' ') w++; while (*w == ' ') w++; }
    int k = 0; while (w[k] && w[k] != ' ' && k < KVS_VMAX - 1) { out[k] = w[k]; k++; } out[k] = 0;
}
static void form_fill(void)
{
    for (int i = 0; i < NFD; i++) {
        FF[i].label = FD[i].label; FF[i].kind = FD[i].kind; FF[i].opts = FD[i].opts; FF[i].val = 0; FF[i].max = 0;
        if (FD[i].key < 0) continue;
        const struct kvs_ck *k = &BS_CK[FD[i].key];
        FF[i].val = FV[i];
        if (FD[i].kind == BICAT_FK_OPT) { pu(FV[i], (uint32_t)choice_idx(k->choices, V[FD[i].key])); FF[i].max = 2; }
        else { scpy(FV[i], V[FD[i].key], KVS_VMAX); FF[i].max = (uint8_t)(k->kind == 'i' ? 6 : k->max); }
    }
}
static int form_take(void)
{
    char old[KVS_VMAX]; int bad = 0;
    for (int i = 0; i < NFD; i++) {
        if (FD[i].key < 0) continue;
        const struct kvs_ck *k = &BS_CK[FD[i].key]; char *v = V[FD[i].key];
        scpy(old, v, KVS_VMAX);
        if (FD[i].kind == BICAT_FK_OPT) choice_word(k->choices, (int)num(FV[i]), v);
        else scpy(v, FV[i], KVS_VMAX);
        if (k->kind == 'i') { int x = snum(v); if (!v[0] || x < k->min || x > k->max) { scpy(v, old, KVS_VMAX); bad++; } }
    }
    return bad;
}
static int settings(void)
{
    view_to(0); if (VW.half) { icap_popup("SETUP needs the full screen (t2exec=1)"); return 0; }
    FF = (struct bicat_field *)carve(sizeof(struct bicat_field) * NFD + KVS_VMAX * NFD, 0);   /* after the receiver */
    if (!FF) { icap_popup("SETUP: no heap"); return 0; }
    FV = (char (*)[KVS_VMAX])(void *)(FF + NFD);
    static struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    form_fill(); f.title = "BillySpot SETUP"; f.fld = FF; f.n = (uint8_t)NFD; f.sel = 1;
    int stop = 0, saved = 0;
    for (;;) {
        int r = bicat_form_poll(&f);
        if (r == BICAT_FORM_SAVE) { int bad = form_take(); f.status = cfg_save() != 0 ? "SD card: not saved" : bad ? "saved; a number out of range kept its old value" : "Saved to BILLYSPT.CFG"; f.dirty = 0; f.redraw = 1; saved = 1; }
        if (r == BICAT_FORM_EXIT) break;
        if (icap_should_stop()) { stop = 1; break; }
        if (ready) spot_poll(&S);                         /* the relay keeps running while the form is open           */
        icap_sleep_ms(10);
    }
    FF = 0; FV = 0;                                       /* the space after the receiver is free again           */
    if (saved && !stop) { log_on = 1; icap_decode_out("settings changed (SETUP)"); link_end(1); link_start(); }
    return stop;
}
static void next_profile(void)
{
    int m = (mode_i() + 1) % 6; scpy(V[K_MODE], MNAME[m], KVS_VMAX); cfg_save();
    link_end(1); link_start(); dirty = 1;
}

/* ---------------------------------------------------------------- the main loop */
static int bs_main(const struct icap_svc *svc)
{
    icap_use(svc);
    if (!bicat_present() || !BICAT_HAS(gfx_tab)) { icap_set_line(0, "BillySpot: needs B-ICAT"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    if (view_open(&VW, 1) != 0) { icap_set_line(0, "BillySpot: no panel"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    SF = VW.s;
    bicat_cfg_read(); cfg_load(); settings_apply();
    { char t[4]; int fd = icap_open("BILLYSPT.ACK", ICAP_O_READ); notice = fd < 0 || icap_read(fd, t, sizeof t) <= 0; if (fd >= 0) icap_close(fd); }
    struct bicat_cap cap;
    if (spot_rf_listen(&C) && !(bicat_probe(BICAT_F_AUDIO_RATES, &cap) == 0 && (cap.value & BICAT_RATE_24K) && bicat_audio_set_rate(24000) == 24000))
        icap_decode_out("no 24 kHz receive audio: the RF side needs it");
    if (!BICAT_HAS(net_accept)) why_not = "needs B-ICAT API 34 (runtime RA: UDP)";
    else if (V[K_AUTOLINK][0] == '1') link_start();
    else why_not = "not linked: touch PROFILE or SETUP";
    struct bicat_input ev; uint32_t last = 0; int quit = 0; int16_t ab[512];
    while (!quit && !icap_should_stop()) {
        int n, got = 0;
        while ((n = icap_audio_read(ab, 512)) > 0) { got = 1; if (ready && RX && !S.keyed && spot_rf_listen(&C)) dv_rx_process(RX, ab, n); }
        if (ready) spot_poll(&S);
        if (mod_want && mod_want != mod_cur && !S.keyed && VW.half && !mod_fail[mod_want]) mod_load(mod_want);   /* the full view owns the region */
        mod_want = 0;
        while (bicat_input_get(&ev)) {
            if (ev.type == BICAT_IN_KEY && ev.code == BICAT_KEYC_EXIT) { if (ready) spot_halt(&S, 0); quit = 1; }
            if (ready && (ev.type == BICAT_IN_TOUCH_DOWN || ev.type == BICAT_IN_KEY)) spot_touch(&S);   /* presence        */
            if (ev.type == BICAT_IN_CHAR && (ev.code == 0x0d || ev.code == ' ') && notice) ack();
            if (ev.type != BICAT_IN_TOUCH_DOWN) continue;
            int y = view_y(&VW, &ev); if (y < 0) continue;
            int x = ev.x;
            if (notice) { if (y >= 20) ack(); continue; }
            if (ready && S.keyed && y >= 20 && y < 66 && x < 80) { spot_halt(&S, 1); dirty = 1; continue; }   /* HALT        */
            if (VW.half) { view_to(0); continue; }
            if (y < 20 && x >= 450) {
                static const char *const AB[] = { "DMR, YSF, P25, NXDN, M17 hotspot / bridge.", "705 ONLY by default: never transmits.",
                                                  "AMBE+2 relayed, never decoded here.", "Every limit is a setting (SETUP).", "TALK needs runtime RB." };
                about_show(&SF, "BillySpot", VERSION, "billyspot", AB, 5); dirty = 1; continue; }
            if (y < 20) { view_to(1); continue; }
            if (y >= 215 && y < 241) {
                if (x < 96) { if (settings()) quit = 1; view_to(0); }
                else if (x < 192) next_profile();
                else if (x < 288) { handheld(); view_to(0); }
                else if (x < 384) { if (need_pwr_ack()) { spot_power_ack(&S, 1); icap_decode_out("power cap confirmed by the operator (RF POWER reading unknown)"); } }
                else { if (ready) spot_halt(&S, 0); quit = 1; }
                dirty = 1;
            }
        }
        if (dirty || icap_ticks() - last >= (ready && (S.net.active || S.rf.active || S.keyed) ? 250u : 1000u)) { last = icap_ticks(); draw(); }
        if (!got) icap_sleep_ms(5);
    }
    link_end(icap_should_stop() ? 0 : 1);
    if (tuned && tuned_from) bicat_tune(tuned_from, 0);    /* the user's frequency back (the mode stays FM-D: tune cannot set others) */
    sc_wipe(pw, sizeof pw);
    view_close(&VW);
    return 0;
}
__attribute__((target("arm"), optimize("no-optimize-sibling-calls"))) int app_main(const struct icap_svc *svc) { return bs_main(svc); }
