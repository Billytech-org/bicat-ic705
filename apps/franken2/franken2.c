/* FRANKEN-Verter 2 - B-ICAT digital-voice receiver for the IC-705 on our own protocol stack: DMR, P25 phase 1, NXDN,
 * YSF and M17 heard at the same time from the FM-D audio (24 kHz, or 8 kHz on plain ICAP), D-STAR handed to the radio's
 * DV mode. The screen is B-ICAT's FRANKEN panel (ui_frank_draw, bicat/gfx/frank_ui.h); SETUP is a B-ICAT form, ABOUT
 * the shared about screen. Voice frames go to a vocoder sink (dv_vocoder.h); no vocoder is linked here (separate track).
 * Touch: title bar = SETUP, RX box (right end of the title bar) or FUNCTION = ABOUT.
 * Stack: apps/common/dv_rx.h (own). Manual: docs/manual/FRANKEN_VERTER_USER_MANUAL.md. Design: docs/rewrite/franken.md.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"
#include "frank_ui.h"
#include "../common/view.h"
#include "../common/about.h"
#include "../common/dv_rx.h"
#include "../common/voxown_mod.h"
#include "../common/a2rx_abi.h"
#include "../common/dv_country.h"
static int voice_state, voc_mode_reset[7];       /* voice: 0 none, 1 playing, 2 codec not installed            */

#define VERSION "2.4"
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

static struct dv_rx RX;
static struct view V;
static struct frank_ui UI;

/* ---------------------------------------------------------------- strings */
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *px(char *p, uint32_t v, int nd) { for (int i = nd - 1; i >= 0; i--) *p++ = "0123456789ABCDEF"[(v >> (4 * i)) & 15]; *p = 0; return p; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static uint32_t atou(const char *s) { uint32_t v = 0; while (*s >= '0' && *s <= '9') v = v * 10u + (uint32_t)(*s++ - '0'); return v; }
static uint32_t atox(const char *s) { uint32_t v = 0; for (;; s++) { int c = *s; if (c >= '0' && c <= '9') c -= '0'; else if ((c | 32) >= 'a' && (c | 32) <= 'f') c = (c | 32) - 'a' + 10; else break; v = v * 16u + (uint32_t)c; } return v; }

/* ---------------------------------------------------------------- settings (FRNK.CFG, the SETUP form) */
static char c_call[11] = "N0CALL", c_dmrid[9] = "1234567", c_tg[9] = "9", c_dmrcc[3], c_ysfcall[11], c_p25id[9], c_p25tg[6],
            c_p25nac[4], c_nxdnid[6] = "1", c_nxdntg[6], c_ran[3] = "1", c_voice[2] = "1", c_voicetx[2] = "0", c_txmode[2] = "0",
            c_mute[2] = "1", c_record[2] = "0", c_log[2] = "1", c_icomrec[2] = "1", c_dstar[2] = "1", c_modes[3] = "31", c_txtest[2] = "0",
            c_slot[2] = "2", c_dgid[3], c_can[3], c_bench[2] = "0",
            c_rxcc[3], c_rxnac[4], c_rxran[3], c_rxdg[3], c_rxcan[3];   /* receive filters (G11): blank = any call */
static int dmradj;                                         /* FRNK.CFG dmradj=: 24 kHz samples (radio-day value) */
static int txlevel = 100, txinv;                             /* FRNK.CFG txlevel= % / txinv=1 (radio day: SDR)   */
static int rxpol;                                          /* FRNK.CFG rxpol= 0 infer, 1 normal, 2 (-1) inverted */
static struct bicat_field FLD[] = {
    { "STATION", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Call sign", c_call, 10, BICAT_FK_TEXT, 0, 0 },
    { "DMR", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Radio ID", c_dmrid, 8, BICAT_FK_NUM, 0, 0 },
    { "Talkgroup", c_tg, 8, BICAT_FK_NUM, 0, 0 },
    { "CC (blank: heard)", c_dmrcc, 2, BICAT_FK_NUM, 0, 0 },
    { "Slot (no plan / heard)", c_slot, 1, BICAT_FK_NUM, 0, 0 },
    { "RX only CC (blank: all)", c_rxcc, 2, BICAT_FK_NUM, 0, 0 },
    { "YSF", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Call sign (blank: station)", c_ysfcall, 10, BICAT_FK_TEXT, 0, 0 },
    { "DG-ID TX (blank: heard)", c_dgid, 2, BICAT_FK_NUM, 0, 0 },
    { "RX only DG-ID (blank: all)", c_rxdg, 2, BICAT_FK_NUM, 0, 0 },
    { "P25", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Unit ID (blank: DMR ID)", c_p25id, 8, BICAT_FK_NUM, 0, 0 },
    { "Talkgroup (blank: DMR TG)", c_p25tg, 5, BICAT_FK_NUM, 0, 0 },
    { "NAC hex (blank: heard)", c_p25nac, 3, BICAT_FK_TEXT, 0, 0 },
    { "RX only NAC (blank: all)", c_rxnac, 3, BICAT_FK_TEXT, 0, 0 },
    { "NXDN", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Unit ID", c_nxdnid, 5, BICAT_FK_NUM, 0, 0 },
    { "Talkgroup (blank: DMR TG)", c_nxdntg, 5, BICAT_FK_NUM, 0, 0 },
    { "RAN", c_ran, 2, BICAT_FK_NUM, 0, 0 },
    { "RX only RAN (blank: all)", c_rxran, 2, BICAT_FK_NUM, 0, 0 },
    { "M17", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "CAN (blank: heard)", c_can, 2, BICAT_FK_NUM, 0, 0 },
    { "RX only CAN (blank: all)", c_rxcan, 2, BICAT_FK_NUM, 0, 0 },
    { "VOICE", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Decode voice", c_voice, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "PTT sends voice", c_voicetx, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "TX mode", c_txmode, 1, BICAT_FK_OPT, 0, "Auto|NXDN|YSF|P25|DMR|M17" },
    { "Receiver hiss", c_mute, 1, BICAT_FK_OPT, 0, "Heard|Muted|Muted while voice" },
    { "RECORDING", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Record calls", c_record, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "Heard list (LOG.CSV)", c_log, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "Pause Icom REC", c_icomrec, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "D-STAR", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "D-STAR heard -> DV", c_dstar, 1, BICAT_FK_OPT, 0, "Off|On" },
};
#define NFLD ((int)(sizeof FLD / sizeof FLD[0]))
static const char *const KEY[NFLD] = { 0, "call", 0, "dmrid", "tg", "dmrcc", "slot", "rxcc", 0, "ysfcall", "dgid", "rxdg", 0, "p25id",
    "p25tg", "p25nac", "rxnac", 0, "nxdnid", "nxdntg", "ran", "rxran", 0, "can", "rxcan", 0, "voice", "voicetx", "txmode", "mute", 0, "record", "log", "icomrec", 0, "dstar" };

/* FRNK.CFG into CFG[1280] (NUL-terminated); its length, 0 = none. The text lives on the caller's stack only while it is
 * read or rewritten (2026-12-24: the 1,280-byte bss copy made room for the TH-D74 port, docs/MEMORY_MOVES.md). */
static int cfg_read(char *CFG)
{
    int fd = icap_open("FRNK.CFG", ICAP_O_READ), n = 0;
    if (fd >= 0) { n = icap_read(fd, CFG, 1279); icap_close(fd); if (n < 0) n = 0; }
    CFG[n] = 0;
    return n;
}
static void cfg_load(void)
{
    char CFG[1280];
    c_bench[0] = '0'; dmradj = 0; txlevel = 100; txinv = 0; rxpol = 0;
    if (cfg_read(CFG) <= 0) return;
    for (char *l = CFG; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char k[16], v[16]; int i = 0, j = 0; char *p = l;
        while (p < e && *p != '=' && i < 15) k[i++] = *p++;
        k[i] = 0;
        if (p < e && *p == '=') { p++; while (p < e && *p != '\r' && j < 15) v[j++] = *p++; }
        v[j] = 0;
        for (int f = 0; f < NFLD; f++) if (KEY[f] && seq(k, KEY[f])) {
            int m = 0; for (; m < FLD[f].max && v[m]; m++) FLD[f].val[m] = v[m];
            if (v[m]) {                    /* too long for the field: a shortened ID or call is somebody else's  */
                m = 0; char t[48], *q = ps(t, "FRNK.CFG: "); q = ps(q, k); ps(q, "= too long, ignored"); icap_decode_out(t);
            }
            FLD[f].val[m] = 0;
        }
        if (seq(k, "modes")) { int m = 0; for (; m < 2 && v[m]; m++) c_modes[m] = v[m]; c_modes[m] = 0; }
        if (seq(k, "txtest")) { c_txtest[0] = v[0] ? v[0] : '0'; c_txtest[1] = 0; }
        if (seq(k, "bench")) { c_bench[0] = v[0] == '1' ? '1' : '0'; c_bench[1] = 0; }   /* file only: dummy load */
        if (seq(k, "dmradj")) dmradj = v[0] == '-' ? -(int)atou(v + 1) : (int)atou(v);
        if (seq(k, "txlevel")) { txlevel = (int)atou(v); if (txlevel < 25) txlevel = 25; if (txlevel > 200) txlevel = 200; }
        if (seq(k, "txinv")) txinv = v[0] == '1';
        if (seq(k, "rxpol")) rxpol = v[0] == '1' ? 1 : v[0] == '2' ? -1 : 0;   /* the receiver's polarity (radio day) */
        l = *e ? e + 1 : e;
    }
}
static void cfg_save(void)                                 /* our keys rewritten, other lines kept as they were  */
{
    char CFG[1280], out[2560], *o = out;                   /* on the stack (20 KB): only while saving        */
    int cfg_n = cfg_read(CFG);
    for (char *l = CFG; l < CFG + cfg_n && *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        int ours = 0;
        for (int f = 0; f < NFLD; f++) if (KEY[f]) { const char *k = KEY[f]; char *p = l; while (*k && *p == *k) { p++; k++; } if (!*k && *p == '=') ours = 1; }
        if (!ours && e > l) { for (char *p = l; p < e && o < out + 2000; ) *o++ = *p++; *o++ = '\n'; }
        l = *e ? e + 1 : e;
    }
    for (int f = 0; f < NFLD; f++) if (KEY[f]) { o = ps(o, KEY[f]); *o++ = '='; o = ps(o, FLD[f].val); *o++ = '\r'; *o++ = '\n'; }
    int fd = icap_open("FRNK.CFG", ICAP_O_WRITE);
    if (fd >= 0) { icap_write(fd, out, (uint32_t)(o - out)); icap_close(fd); }
    cfg_load();
}
static void cfg_apply(void)
{
    uint32_t m = atou(c_modes); RX.enabled = (int)(m ? m & 31u : 31u);
    /* FRNK.CFG mask: 1 NXDN, 2 YSF, 4 P25, 8 DMR, 16 M17 -> receiver bits (DMR, P25, NXDN, YSF, M17) */
    RX.enabled = ((m >> 3) & 1) | ((m >> 2) & 1) << 1 | (m & 1) << 2 | ((m >> 1) & 1) << 3 | ((m >> 4) & 1) << 4;
    int mu = c_mute[0] - '0';
    bicat_spk_set_mute(mu == 1 ? BICAT_MUTE_ALWAYS : mu == 2 ? BICAT_MUTE_PLAYING : BICAT_MUTE_NEVER);
    bicat_icomrec_pause(c_icomrec[0] == '1');
    dv_rx_set_pol(&RX, rxpol);                             /* DMR / M17 joined mid-call need it (dv_rx.h)       */
}


/* ---------------------------------------------------------------- contacts: DMRID.BIN (tools/mkdmrid.py layout,
 * docs/SIZE_AND_STORAGE.md 4-contacts): 512 B header "FRID" u32 version, count, nblocks, nchunks, data_off, index_off,
 * then the first ID of every 512 B index chunk; a chunk holds the first ID of 128 data blocks; a 1 KB block holds 42
 * records {u32 id, call[8], name[12]} sorted by ID. Little-endian. Two reads per lookup, 8 callers cached.
 * NXDNID.BIN (nx = 1) is the same layout made from RadioID's NXDN registry (nxdn.csv): NXDN unit IDs are a separate,
 * 16-bit registry, so NXDN 26205 and DMR 26205 are different people (TH-D74 FrankenVerter edff051, 2026-12-23). The
 * cache key carries the registry in bit 31 (IDs are 24-bit); DH holds the header of the file read last (dh_for). */
static uint32_t DH[128]; static int8_t id_ok[2] = { -1, -1 }; static int dh_for = -1; static uint8_t DB[1024];
struct dcache { uint32_t id; char call[9], name[13]; } DC[8]; static int dc_next;
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int dmrid_find(int nx, uint32_t id, char *call, char *name)
{
    uint32_t key = id | (uint32_t)nx << 31;
    for (int i = 0; i < 8; i++) if (DC[i].id == key && id) { ps(call, DC[i].call); ps(name, DC[i].name); return 1; }
    if (id_ok[nx] == 0) return 0;
    int fd = icap_open(nx ? "NXDNID.BIN" : "DMRID.BIN", ICAP_O_READ); if (fd < 0) { id_ok[nx] = 0; return 0; }
    int found = 0;
    if (dh_for != nx) {
        dh_for = -1;
        if (icap_read(fd, DH, 512) != 512 || DH[0] != 0x44495246u) { icap_close(fd); id_ok[nx] = 0; return 0; }
        id_ok[nx] = 1; dh_for = nx;
    }
    uint32_t nblocks = DH[3], nchunks = DH[4], data_off = DH[5], index_off = DH[6];
    if (nchunks > 121) nchunks = 121;
    int c = -1; for (uint32_t i = 0; i < nchunks; i++) if (DH[7 + i] <= id) c = (int)i;
    if (c >= 0 && bicat_f_seek(fd, index_off + 512u * (uint32_t)c) == 0 && icap_read(fd, DB, 512) == 512) {
        int b = -1; for (int i = 0; i < 128; i++) { uint32_t f = le32(DB + 4 * i); if (f == 0xFFFFFFFFu) break; if (f <= id) b = i; }
        uint32_t blk = (uint32_t)c * 128u + (uint32_t)b;
        if (b >= 0 && blk < nblocks && bicat_f_seek(fd, data_off + 1024u * blk) == 0 && icap_read(fd, DB, 1024) == 1024)
            for (int r = 0; r < 42; r++) if (le32(DB + 24 * r) == id) {
                struct dcache *d = &DC[dc_next]; dc_next = (dc_next + 1) & 7; d->id = key;
                for (int k = 0; k < 8; k++) { d->call[k] = (char)DB[24 * r + 4 + k]; } d->call[8] = 0;
                for (int k = 0; k < 12; k++) { d->name[k] = (char)DB[24 * r + 12 + k]; } d->name[12] = 0;
                ps(call, d->call); ps(name, d->name); found = 1; break;
            }
    }
    icap_close(fd);
    return found;
}

/* ---------------------------------------------------------------- the caller's country: FRNKCC.BIN (tools/mkfrankcc.py,
 * apps/common/dv_country.h): DMR / P25 from the radio ID's MCC, YSF / M17 from the call sign's ITU prefix, NXDN from
 * the call sign NXDNID.BIN gives (an NXDN ID has no MCC). The last answer is kept: the ID line comes with every LC. */
static uint32_t cc_key = 1; static char cc_val[3];
static int cc_rd(void *c, uint32_t off, uint8_t *b, int n) { int fd = *(int *)c; return bicat_f_seek(fd, off) == 0 ? icap_read(fd, b, n) : -1; }
static void cc_for(int mode, int numeric, uint32_t src, const char *call, char *cc)
{
    char cs[9], nm[13];
    cc[0] = 0;
    if (mode == DV_MODE_DSTAR) return;
    if (numeric) {
        if (mode != DV_MODE_NXDN) call = 0;
        else if (dmrid_find(1, src, cs, nm)) call = cs;
        else return;
    }
    uint32_t k = (uint32_t)mode << 28 ^ (call ? 0 : src);
    if (call) for (const char *q = call; *q; q++) k = k * 31u + (uint8_t)*q;
    if (k != cc_key) {
        cc_key = k; cc_val[0] = 0;
        int fd = icap_open("FRNKCC.BIN", ICAP_O_READ);
        if (fd >= 0) {
            uint8_t h[4];
            if (icap_read(fd, h, 4) == 4 && le32(h) == DVC_MAGIC) { if (call) dvc_call(call, 12, cc_val, cc_rd, &fd); else dvc_id(src, cc_val, cc_rd, &fd); }
            icap_close(fd);
        }
    }
    ps(cc, cc_val);
}

/* ---------------------------------------------------------------- channel plan: FRNKCH.CSV (tools/frankplan.py), the
 * digital half of a memory channel. The Icom channel holds frequency, duplex, tone and FM-D; this file holds what
 * FM-D has no field for, keyed by the receive frequency (apps see the frequency, not the channel number):
 *     RX,Route,Dest,Name        444.925,DMR2C1,TG3101,N0RPT BM AL
 * RX: MHz (with a point) or Hz. Route = the TH-D74 route string (FrankenVerter docs/ROUTES.md): DMR<slot>C<cc>
 * (slot 1 / 2, or none), P25<NAC hex>, NXD<RAN>, YSF<DG-ID>, M17C<CAN>. Dest: TG<n> group, P<n> private, a bare
 * number = TG; YSF / M17: ALL or a call sign. Name: up to 16 characters. Up to NPLAN rows per frequency (one
 * repeater can carry several modes); '#' starts a comment. Read again whenever the frequency moves by > 1 kHz;
 * the read borrows the contacts block buffer DB. */
#define NPLAN 4
struct prow { uint32_t hz, dst; uint16_t par; uint8_t mode, slot, priv; char to[10], name[17]; };
static struct prow PL[NPLAN]; static int npl; static uint32_t rf_hz, pl_hz = 1;
static int route_parse(const char *s, uint8_t *mode, uint8_t *slot, uint16_t *par)
{
    *slot = 0;
    if (s[0] == 'D' && s[1] == 'M' && s[2] == 'R') {
        s += 3; if (*s == '1' || *s == '2') *slot = (uint8_t)(*s++ - '0');
        if (*s++ != 'C') return 0;
        *mode = DV_MODE_DMR; *par = (uint16_t)atou(s); return *s >= '0' && *s <= '9' && *par < 16;
    }
    if (s[0] == 'P' && s[1] == '2' && s[2] == '5') { *mode = DV_MODE_P25; *par = (uint16_t)atox(s + 3); return s[3] != 0; }
    if (s[0] == 'N' && s[1] == 'X' && s[2] == 'D') { *mode = DV_MODE_NXDN; *par = (uint16_t)atou(s + 3); return *par < 64; }
    if (s[0] == 'Y' && s[1] == 'S' && s[2] == 'F') { *mode = DV_MODE_YSF; *par = (uint16_t)atou(s + 3); return *par < 128; }
    if (s[0] == 'M' && s[1] == '1' && s[2] == '7' && s[3] == 'C') { *mode = DV_MODE_M17; *par = (uint16_t)atou(s + 4); return *par < 16; }
    return 0;
}
static uint32_t hz_parse(const char *s)
{
    uint32_t i = atou(s), f = 0, d = 0;
    while (*s >= '0' && *s <= '9') s++;
    if (*s != '.') return i > 1000000u ? i : i * 1000000u;
    for (s++; *s >= '0' && *s <= '9' && d < 6; s++, d++) f = f * 10u + (uint32_t)(*s - '0');
    while (d++ < 6) f *= 10u;
    return i * 1000000u + f;
}
static void plan_line(char *l)
{
    char *c[4]; int n = 0;
    while (*l == ' ') l++;
    if (*l == '#' || npl >= NPLAN) return;
    for (c[n++] = l; *l && n < 4; l++) if (*l == ',') { *l = 0; c[n++] = l + 1; }
    if (n < 2) return;
    uint32_t hz = hz_parse(c[0]); struct prow *r = &PL[npl];
    if (hz + 1000u < rf_hz || hz > rf_hz + 1000u || !route_parse(c[1], &r->mode, &r->slot, &r->par)) return;
    r->hz = hz; r->dst = 0; r->priv = 0; r->to[0] = 0;
    const char *d = n > 2 ? c[2] : "";
    if (d[0] == 'T' && d[1] == 'G') r->dst = atou(d + 2);
    else if (d[0] == 'P' && d[1] >= '0' && d[1] <= '9') { r->dst = atou(d + 1); r->priv = 1; }
    else if (d[0] >= '0' && d[0] <= '9') r->dst = atou(d);
    else { int k = 0; for (; k < 9 && d[k] && d[k] != ' ' && d[k] != '\r'; k++) r->to[k] = d[k]; r->to[k] = 0; }
    int k = 0; if (n > 3) for (const char *q = c[3]; k < 16 && *q && *q != '\r'; ) r->name[k++] = *q++;
    r->name[k] = 0;
    npl++;
}
static void route_fmt(char *p, int mode, int slot, uint32_t par)
{
    switch (mode) {
    case DV_MODE_DMR: p = ps(p, "DMR"); if (slot) *p++ = (char)('0' + slot); p = ps(p, "C"); pu(p, par); break;
    case DV_MODE_P25: p = ps(p, "P25"); px(p, par, 3); break;
    case DV_MODE_NXDN: p = ps(p, "NXD"); pu(p, par); break;
    case DV_MODE_YSF: p = ps(p, "YSF"); pu(p, par); break;
    case DV_MODE_M17: p = ps(p, "M17C"); pu(p, par); break;
    default: *p = 0;
    }
}
static void plan_load(void)
{
    npl = 0; pl_hz = rf_hz;
    int fd = icap_open("FRNKCH.CSV", ICAP_O_READ); if (fd < 0) return;
    char ln[96]; int lk = 0, n;
    while ((n = icap_read(fd, DB, sizeof DB)) > 0)
        for (int i = 0; i < n; i++) {
            char ch = (char)DB[i];
            if (ch == '\n') { ln[lk] = 0; plan_line(ln); lk = 0; }
            else if (lk < 95) ln[lk++] = ch;
        }
    if (lk) { ln[lk] = 0; plan_line(ln); }
    icap_close(fd);
    for (int i = 0; i < npl; i++) {
        char t[64], *p = ps(t, "plan: "); p = ps(p, PL[i].name); *p++ = ' '; route_fmt(p, PL[i].mode, PL[i].slot, PL[i].par);
        while (*p) p++;
        *p++ = ' ';
        if (PL[i].to[0]) ps(p, PL[i].to); else { p = ps(p, PL[i].priv ? "P" : "TG"); pu(p, PL[i].dst); }
        icap_decode_out(t);
    }
}
static const struct prow *plan_for(int mode) { for (int i = 0; i < npl; i++) if (PL[i].mode == mode) return &PL[i]; return 0; }

/* ---------------------------------------------------------------- receiver events */
static int last_mode, nframes, voxn; static uint32_t t_lock; static char L_src[12], L_dst[16], L_info[20], L_info2[8], L_name[13], L_cc[3];
static int dstar_req;
static const uint8_t FUI[7] = { FUI_NONE, FUI_DMR, FUI_P25, FUI_NXDN, FUI_YSF, FUI_M17, FUI_DSTAR };
static const char *const MN[7] = { "", "DMR", "P25", "NXDN", "YSF", "M17", "D-STAR" };
/* the mode's own field (L_info: CC / NAC / RAN / DG-ID ...) and its second one (L_info2: the YSF data type); ui_fill
 * puts them on the details line after the state, with the frame count, as far as whole fields fit */
static void info_line(const struct dv_frame *f)
{
    char *p = L_info; L_info2[0] = 0;
    switch (f->mode) {
    case DV_MODE_DMR: if (f->has & DV_F_CC) { p = ps(p, "CC "); p = pu(p, (uint32_t)f->cc); } else p = ps(p, "DMR"); break;
    case DV_MODE_P25: p = ps(p, "NAC "); p = px(p, (uint32_t)f->nac, 3); break;
    case DV_MODE_NXDN: if (f->has & DV_F_SACCH) { p = ps(p, "RAN "); p = pu(p, (uint32_t)f->ran); } else p = ps(p, "NXDN"); break;
    case DV_MODE_YSF: p = ps(p, "DG-ID "); p = pu(p, (uint32_t)f->dgid); ps(L_info2, f->ysf_dt == 2 ? "V/D2" : f->ysf_dt == 0 ? "V/D1" : f->ysf_dt == 1 ? "DATA" : "VW"); break;
    case DV_MODE_M17: p = ps(p, "M17 3200"); break;
    }
}
/* what the air said about the current / last call, per mode: par = CC / NAC / RAN / DG-ID / CAN, slot (DMR through a
 * repeater), enc (encrypted: voice muted), mism (differs from the plan row: warned once per call) */
static struct heard { uint16_t par; uint8_t slot, enc, known, mism, said, pk, filt; uint32_t hz; } H[7];   /* hz: at the call's first frame;
                                                                    pk: par heard in this call; filt: par differs from the RX filter */
/* the receive filter of a mode (FRNK.CFG rxcc / rxnac / rxran / rxdg / rxcan): -1 = blank, every call */
static int32_t rx_want(int mode)
{
    static char *const F[6] = { 0, c_rxcc, c_rxnac, c_rxran, c_rxdg, c_rxcan };
    if (mode < 1 || mode > 5 || !F[mode][0]) return -1;
    return (int32_t)(mode == DV_MODE_P25 ? atox(F[mode]) : atou(F[mode]));
}
/* audio clock (icap_ticks x 24 = 24 kHz ticks of the radio's 48 kHz audio clock) <-> receiver samples: clk_off is the
 * smallest (ticks x 24 - samples read) seen since the last overrun, so clk_off + a sample's 24 kHz index is the
 * clock time it reached us. bs_clk / bs_slot: the start and slot of the last repeater (base-station) DMR burst. */
static uint32_t rx_in24; static int32_t clk_off = 0x7fffffff; static uint32_t bs_clk, bs_tick; static int bs_slot;
static int rx_k(void) { return RX.fe.rate == 8000 ? 3 : 1; }
static void heard_update(const struct dv_frame *f)
{
    struct heard *h = &H[f->mode];
    if (!RX.m[f->mode - 1].call_active) { h->slot = 0; h->enc = 0; h->known = f->mode == DV_MODE_YSF; h->mism = 0; h->said = 0; h->pk = 0; h->filt = 0; h->hz = rf_hz; }   /* a new call */
    int has = 0; uint32_t par = 0;
    if (f->mode == DV_MODE_DMR && (f->has & DV_F_CC)) { has = 1; par = (uint32_t)f->cc; }
    if (f->mode == DV_MODE_P25 && (f->ftype == DV_FT_P25_LDU1 || f->ftype == DV_FT_P25_LDU2)) { has = 1; par = (uint32_t)f->nac; }
    if (f->mode == DV_MODE_NXDN && (f->has & DV_F_SACCH)) { has = 1; par = (uint32_t)f->ran; }
    if (f->mode == DV_MODE_YSF && (f->has & DV_F_FICH)) { has = 1; par = (uint32_t)f->dgid; }
    if (f->mode == DV_MODE_M17 && (f->has & DV_F_M17LSF)) { has = 1; par = (uint32_t)f->can; }
    if (has) { h->par = (uint16_t)par; h->pk = 1; int32_t w = rx_want(f->mode); h->filt = w >= 0 && (uint32_t)w != par; }
    if (f->has & DV_F_ENC) { h->known = 1; if (f->enc) h->enc = 1; }   /* once encrypted, the whole call is      */
    if ((f->has & DV_F_SLOT) && f->slot > 0) {
        h->slot = (uint8_t)f->slot;
        /* + 24: the smallest (ticks x 24 - samples) is a read just before a tick, so it sits up to 1 ms early */
        if (clk_off != 0x7fffffff) { bs_clk = (uint32_t)clk_off + 24u + (uint32_t)f->pos * (uint32_t)rx_k(); bs_slot = f->slot; bs_tick = icap_ticks(); }
    }
    const struct prow *r = plan_for(f->mode);                      /* the plan says otherwise: warn once per call  */
    if (r && has && !h->mism && f->mode != DV_MODE_YSF && par != r->par) {
        static const char *const pn[7] = { "", "CC ", "NAC ", "RAN ", "", "CAN " };
        char t[64], *p = ps(t, "plan "); p = ps(p, r->name); p = ps(p, ": heard "); p = ps(p, pn[f->mode]);
        p = f->mode == DV_MODE_P25 ? px(p, par, 3) : pu(p, par); p = ps(p, ", plan "); p = ps(p, pn[f->mode]);
        if (f->mode == DV_MODE_P25) px(p, r->par, 3); else pu(p, r->par);
        icap_decode_out(t); h->mism = 1;
    }
}
static void on_frame(void *ctx, const struct dv_frame *f)
{
    (void)ctx;
    heard_update(f);
    if (f->mode != last_mode || !RX.m[f->mode - 1].call_active) { if (f->mode != last_mode) { L_src[0] = L_dst[0] = L_name[0] = L_cc[0] = 0; } nframes = 0; t_lock = icap_ticks(); }
    if (!nframes) t_lock = icap_ticks();
    if (!RX.m[f->mode - 1].call_active) { voc_mode_reset[f->mode] = 0; voice_state = 0; }   /* new call: vocoder reset */
    last_mode = f->mode; nframes++;
    if (!L_src[0]) {                                       /* no IDs yet: the mode's own ID                      */
        char *p = L_src;
        if (f->mode == DV_MODE_P25) { p = ps(p, "NAC "); px(p, (uint32_t)f->nac, 3); }
        else if (f->mode == DV_MODE_DMR && (f->has & DV_F_CC)) { p = ps(p, "CC "); pu(p, (uint32_t)f->cc); }
        else if (f->mode == DV_MODE_NXDN && (f->has & DV_F_SACCH)) { p = ps(p, "RAN "); pu(p, (uint32_t)f->ran); }
        else ps(p, MN[f->mode]);
        L_dst[0] = 0;
    }
    info_line(f);
}
static void on_id(void *ctx, const struct dv_idline *l)
{
    (void)ctx; char t[64], *p;
    if (l->numeric) {
        p = pu(L_src, l->src); p = ps(L_dst, l->group ? "TG " : "ID "); pu(p, l->dst);
        char cs[9], nm[13];
        if (l->mode <= DV_MODE_NXDN && dmrid_find(l->mode == DV_MODE_NXDN, l->src, cs, nm)) {   /* DMR P25 NXDN */
            p = ps(t, MN[l->mode]); *p++ = ' '; p = pu(p, l->src); p = ps(p, " = "); p = ps(p, cs); *p++ = ' '; ps(p, nm);
            icap_decode_out(t);
            ps(L_src, cs); ps(L_name, nm);
        } else L_name[0] = 0;
    }
    else { ps(L_src, l->src_call); ps(L_dst, l->dst_call[0] ? l->dst_call : "ALL"); }   /* dv_rx: no named dest */
    cc_for(l->mode, l->numeric, l->src, l->src_call, L_cc);
    p = ps(t, MN[l->mode]); *p++ = ' '; p = ps(p, L_src); p = ps(p, " > "); p = ps(p, L_dst);
    if (L_cc[0]) { p = ps(p, " ("); p = ps(p, L_cc); ps(p, ")"); }
    icap_decode_out(t);
}
static void p2(char **p, uint32_t v) { *(*p)++ = (char)('0' + v / 10 % 10); *(*p)++ = (char)('0' + v % 10); }
static void on_call(void *ctx, const struct dv_callrec *c)
{
    (void)ctx;
    if (c_log[0] != '1') return;
    static int warned; char t[128], *p = t; struct icap_time tm;
    if (icap_clock_now(&tm) == 0) {
        p = pu(p, tm.year); *p++ = '-'; p2(&p, tm.mon); *p++ = '-'; p2(&p, tm.day); *p++ = ',';
        p2(&p, tm.hour); *p++ = ':'; p2(&p, tm.min); *p++ = ':'; p2(&p, tm.sec);
    } else *p++ = ',';
    *p++ = ','; p = ps(p, MN[c->mode]); *p++ = ',';
    if (c->numeric) { p = pu(p, c->src); *p++ = ','; if (c->mode != DV_MODE_M17) p = ps(p, c->group ? "TG " : "ID "); p = pu(p, c->dst); }
    else { p = ps(p, c->src_call); *p++ = ','; p = ps(p, c->dst_call[0] ? c->dst_call : "ALL"); }
    *p++ = ',';
    if (c->numeric && c->mode <= DV_MODE_NXDN) { char cs[9], nm[13]; if (dmrid_find(c->mode == DV_MODE_NXDN, c->src, cs, nm)) p = ps(p, nm); }
    *p++ = ',';
    uint32_t ds = (uint32_t)(c->t1 - c->t0) / 2400u; p = pu(p, ds / 10u); *p++ = '.'; p = pu(p, ds % 10u); *p++ = ',';
    p = pu(p, (uint32_t)c->frames); *p++ = ',';
    uint32_t fer = (c->frames + c->bad) ? 1000u * (uint32_t)c->bad / (uint32_t)(c->frames + c->bad) : 0;
    p = pu(p, fer / 10u); *p++ = '.'; p = pu(p, fer % 10u); *p++ = ',';
    /* mhz, route (the plan's / TH-D74's route string of what was heard: tools/frankplan.py --from-log), enc, cc */
    /* the frequency of the call's first frame: the dial may have moved before the call closes (1.5 s after its last
     * frame when no terminator is received), and LOG.CSV said the next channel (2026-12-24) */
    const struct heard *h = &H[c->mode]; uint32_t hz = h->hz ? h->hz : rf_hz;
    if (hz) { p = pu(p, hz / 1000000u); *p++ = '.'; uint32_t f5 = hz % 1000000u / 10u; for (uint32_t d = 10000u; d; d /= 10u) *p++ = (char)('0' + f5 / d % 10u); }
    *p++ = ','; route_fmt(p, c->mode, h->slot, h->par); while (*p) p++;
    *p++ = ','; if (h->enc) p = ps(p, "ENC");
    *p++ = ','; cc_for(c->mode, c->numeric, c->src, c->src_call, p); while (*p) p++;   /* country (FRNKCC.BIN) */
    *p++ = '\r'; *p++ = '\n';
    int fd = icap_open("LOG.CSV", ICAP_O_WRITE | BICAT_O_APPEND);
    if (fd < 0) { if (!warned++) icap_decode_out(fd == ICAP_E_FULL ? "heard list paused: SD card full" : "heard list: LOG.CSV not writable"); return; }
    warned = 0;                                                    /* written again (card had room): warn anew later */
    icap_write(fd, t, (uint32_t)(p - t)); icap_close(fd);
}
static void on_dstar(void *ctx, long pos) { (void)ctx; (void)pos; dstar_req = 1; }
/* ---------------------------------------------------------------- voice: two kinds of card module; B-ICAT holds one
 * at a time (bicat/runtime/mod.c). Main: VOXOWN.MOD (IMBE + AMBE+2: PRIVATE, bench only) when it is on the card, else
 * VOXIMBE.MOD (own IMBE for P25, own Codec 2 for M17). Slot: AMBE2RX.MOD, bring your own (apps/common/a2rx_abi.h,
 * docs/AMBE2_BYO_MODULE.md), receive only, for DMR / NXDN / YSF DN when the main module has no AMBE+2. FRANKEN swaps
 * the two in the main loop when a call needs the other one (frames until then are not played); transmit loads only the
 * main module. The full screen (SETUP, ABOUT) takes the region: the main module is loaded again afterwards. */
static struct dv_vocoder VOC; static int voc_ok; static const char *voc_name = "";
static const struct a2rx_exports *A2; static void *a2_st;
static int voc_cur, voc_want, a2_gone, a2_fail;   /* module in the region: 0 none, 1 main, 2 AMBE2RX; a2_gone: 1 not
                                                   * on the card or refused, 2 failed while decoding */
static int16_t *PCM;                 /* one 20 ms frame, in the module region after the module's state (A2RX_APPMEM;
                                      * 2.4: was 960 B of bss, docs/MEMORY_MOVES.md) */
static void voc_load(void)
{
    void *ex = 0, *mem = 0; uint32_t memsz = 0; voc_ok = voc_cur = 0;
    if (c_voice[0] != '1' && c_voicetx[0] != '1') return;
    static const char *const nm[2] = { "VOXOWN.MOD", "VOXIMBE.MOD" };
    for (int i = 0; i < 2 && !voc_ok; i++) {
        if (bicat_mod_load(nm[i], &ex, &mem, &memsz) != 0 || !ex) continue;
        const struct voxown_exports *x = (const struct voxown_exports *)ex;
        if (x->magic != VOXOWN_MAGIC || x->abi != VOXOWN_ABI || x->state_size + A2RX_APPMEM > memsz || x->init(mem, memsz) != 0) continue;
        PCM = (int16_t *)(void *)((uint8_t *)mem + ((x->state_size + 63u) & ~63u));
        VOC.state = mem; VOC.codecs = x->codecs; VOC.decode = x->decode; VOC.reset = x->reset; VOC.encode = x->encode;
        voc_ok = voc_cur = 1; voc_name = nm[i];
    }
}
static void a2_load(void)                                         /* replaces the main module (receive only)      */
{
    void *ex = 0, *mem = 0; uint32_t memsz = 0; char t[48], *p;
    voc_ok = voc_cur = 0;
    int k = bicat_mod_load(A2RX_NAME, &ex, &mem, &memsz);
    A2 = (const struct a2rx_exports *)ex;
    if (!k) k = !ex ? 6 : a2rx_check(A2, memsz);
    if (!k && A2->init(mem, memsz) != 0) k = 9;
    if (k) {                                                       /* refused: the main module back, said once     */
        a2_gone = 1; p = ps(t, A2RX_NAME " refused ");
        if (k < 0) { *p++ = '-'; k = -k; }
        pu(p, (uint32_t)k); icap_decode_out(t); voc_load(); return;
    }
    a2_st = mem; voc_cur = 2; a2_fail = 0; PCM = (int16_t *)(void *)((uint8_t *)mem + ((A2->state_size + 63u) & ~63u));
    p = ps(t, "voice: "); ps(p, A2->id); icap_decode_out(t);
}
static int voc_has(int codec) { return voc_cur == 1 && ((VOC.codecs() >> codec) & 1); }
static void spk_out(int n)
{
    int off = 0, tries = 0;
    while (off < n && tries < 3) { int k = bicat_spk_write(PCM + off, n - off); if (k < 0) break; if (k == 0) tries++; off += k > 0 ? k : 0; }
}
static void a2_play(int codec, const uint8_t *bits, int nbits)    /* through AMBE2RX.MOD: fec72 (not YSF V/D 2), decode49 */
{
    struct a2rx_err e; uint8_t b49[49]; int fb = codec == DV_VC_AMBE2_49 ? 49 : 72;
    for (int o = 0; o + fb <= nbits; o += fb) {
        const uint8_t *b = bits + o; e.c0 = e.c1 = e.total = 0; e.flags = 0;
        int n = -1;
        if (fb == 49 || (A2->fec72(a2_st, b, b49, &e) >= 0 && (b = b49))) n = A2->decode49(a2_st, b, &e, PCM);
        if (n != 160) {                                            /* a failing module is turned off, main back    */
            if (++a2_fail >= A2RX_MAXFAIL) { a2_gone = 2; voc_cur = 0; voc_want = 1; voice_state = 2; icap_decode_out(A2RX_NAME " failed: no voice"); }
            return;
        }
        a2_fail = 0; voice_state = 1; spk_out(160);
    }
}
static void on_voice(void *ctx, int mode, const uint8_t *bits, int nbits)
{
    (void)ctx; voxn++;
    int m = mode & 15, codec = dv_voice_codec(mode, nbits), a2 = codec == DV_VC_AMBE2_72 || codec == DV_VC_AMBE2_49;
    if (c_voice[0] != '1') return;
    if (m < 6 && rx_want(m) >= 0 && (!H[m].pk || H[m].filt)) {   /* RX filter: muted until the code is heard, and */
        if (H[m].filt && H[m].said != 2) { icap_decode_out("RX filter: other code, voice muted"); H[m].said = 2; }   /* for good if it differs */
        return;
    }
    if (m < 7 && !H[m].known) return;                             /* not known yet whether it is encrypted (late  */
                                                                   /* entry: P25 before its LDU2, DMR burst A)     */
    if (m < 7 && H[m].enc) {                                       /* encrypted: never decoded, never played       */
        if (!H[m].said) { icap_decode_out("encrypted call: voice muted"); H[m].said = 1; }
        return;
    }
    if (a2 && voc_cur == 2) {
        if (!voc_mode_reset[m]) { A2->reset(a2_st); voc_mode_reset[m] = 1; }
        a2_play(codec, bits, nbits); return;
    }
    if (!voc_has(codec)) {
        if (a2 ? !a2_gone : voc_cur == 2) { voc_want = a2 ? 2 : 1; voc_mode_reset[m] = 0; return; }   /* swap: main loop */
        if (voice_state != 2) icap_decode_out(a2 ? (a2_gone == 2 ? A2RX_NAME " failed: no voice" : "AMBE+2 voice: no decoder module (bring your own)")
                                               : voc_ok ? "codec not in the vocoder module: no voice" : "no vocoder module (VOXIMBE.MOD / VOXOWN.MOD): no voice");
        voice_state = 2; return;
    }
    if (!voc_mode_reset[m]) { VOC.reset(VOC.state, codec); voc_mode_reset[m] = 1; }
    int fb = codec == DV_VC_AMBE2_72 ? 72 : nbits;              /* DMR hands over 3 frames: one at a time       */
    for (int o = 0; o + fb <= nbits; o += fb) {
        int n = VOC.decode(VOC.state, codec, bits + o, fb, PCM, 160);
        if (n <= 0) return;
        voice_state = 1; spk_out(n);
    }
}
static struct dv_voice_sink VS = { 0, on_voice };



/* ---------------------------------------------------------------- header art (.BIC from the card, as v0.21):
 * FRANKLOG.BIC banner + one badge per mode; without the files B-ICAT draws the text banner and a coloured badge */
static uint8_t LOGO[3400], BADGE[1856];   /* 2.4: BADGE was 2048; the largest badge (NXDN.BIC) is 1808 B */ static uint32_t logo_n, badge_n; static int badge_mode = -1;
static uint32_t load(const char *name, uint8_t *buf, uint32_t max)
{
    int fd = icap_open(name, ICAP_O_READ); if (fd < 0) return 0;
    int n = icap_read(fd, buf, max); icap_close(fd);
    return n > 0 && (uint32_t)n < max ? (uint32_t)n : 0;        /* a file that does not fit is not used         */
}
static void art_update(int mode)
{
    static const char *const bn[7] = { "FRNK.BIC", "DMR.BIC", "P25.BIC", "NXDN.BIC", "YSF.BIC", "M17.BIC", "DSTAR.BIC" };
    if (mode == badge_mode) return;
    badge_mode = mode; badge_n = load(bn[mode], BADGE, sizeof BADGE);
}

/* ---------------------------------------------------------------- screen */
/* EYE: the caller's 240 samples (draw()'s stack: UI.eye is read only inside bicat_ui_frank_draw; was bss to 2026-12-24) */
static void ui_fill(int16_t *EYE)
{
    struct dv_mrx *m = last_mode ? &RX.m[last_mode - 1] : 0;
    int locked = 0; for (int i = 0; i < 5; i++) locked |= RX.m[i].locked;
    UI.mode = last_mode ? FUI[last_mode] : FUI_NONE; UI.locked = (uint8_t)locked;
    art_update(last_mode);
    UI.logo = logo_n ? LOGO : 0; UI.logo_len = logo_n; UI.badge = badge_n ? BADGE : 0; UI.badge_len = badge_n;
    uint32_t lv = (uint32_t)(RX.fe.lev / 60.f); UI.level = (uint8_t)(lv > 100 ? 100 : lv);
    UI.ber_x10 = 0;
    if (m && m->call_active) { uint32_t n = (uint32_t)(m->call.frames + m->call.bad); UI.ber_x10 = (uint16_t)(n ? 1000u * (uint32_t)m->call.bad / n : 0); }
    static uint32_t dur_keep;                               /* frozen when the call ends                          */
    if (m && m->call_active) dur_keep = icap_ticks() - t_lock;
    if (!last_mode) dur_keep = 0;
    UI.dur_ms = dur_keep;
    for (int i = 0; i < 12; i++) UI.src[i] = 0;
    for (int i = 0; i < 11 && L_src[i]; i++) UI.src[i] = L_src[i];
    for (int i = 0; i < 16; i++) UI.dst[i] = 0;
    for (int i = 0; i < 15 && L_dst[i]; i++) UI.dst[i] = L_dst[i];
    if (!L_dst[0] && last_mode) { char *p = ps(UI.dst, "#"); pu(p, (uint32_t)nframes); }
    /* details line, 19 characters on the screen: the state first, then the mode's field, its second field and the
     * frame count, each only if it fits whole (no cut words). "no voice": no codec for this mode in the vocoder module
     * (VOXIMBE.MOD has none for DMR / NXDN / YSF by design) or no module; the log line says which. The contact name
     * is not here: draw() puts it beside the call sign. */
    for (int i = 0; i < 20; i++) UI.info[i] = 0;
    {   char cnt[12]; const char *st = 0;
        if (m && m->call_active && H[last_mode].enc) st = "ENCRYPTED";
        else if (m && m->call_active && H[last_mode].filt) st = "FILTERED";
        else if (m && m->call_active && H[last_mode].mism) st = "CHECK PLAN";
        else if (m && m->call_active && voice_state >= 2 && c_voice[0] == '1') st = "no voice";
        else if (m && m->call_active && voice_state == 1) st = "VOX";
        cnt[0] = 0; if (last_mode && last_mode != DV_MODE_DSTAR) { cnt[0] = '#'; pu(cnt + 1, (uint32_t)nframes); }
        const char *part[4] = { st, L_info, L_info2, cnt };
        int n = 0;
        for (int k = 0; k < 4; k++) {
            const char *s = part[k]; if (!s || !s[0]) continue;
            int l = 0; while (s[l]) l++;
            if (n + (n > 0) + l > 19) break;
            if (n) UI.info[n++] = ' ';
            while (*s) UI.info[n++] = *s++;
        } }
    /* eye: the last 2 x 24 symbols of the mode heard last, scaled to its +3 level */
    if (m) {
        const float *ring = m->sps == 10 ? RX.fe.r24 : RX.fe.r48;
        long end = RX.fe.n - 1 - (m->sps == 10 ? 20 : 0);
        float g = m->a < 0 ? -m->a : m->a; if (g < 1) g = 1;
        int n = 48 * m->sps; if (n > 240) n = 240;
        long st = end - n, off = (st - (long)m->t0) % m->sps; if (off < 0) off += m->sps; st -= off;   /* symbol phase */
        for (int i = 0; i < n; i++) { float v = -(ring[(st + i) & DV_RMASK] - m->b) * (m->pol < 0 ? -1.f : 1.f); EYE[i] = (int16_t)(v * 1000.f / g); }
        UI.eye = EYE; UI.eye_n = (uint32_t)n; UI.sps_q8 = (uint32_t)(m->sps * 256); UI.eye_scale = 3000;
    } else { UI.eye = 0; UI.eye_n = 0; UI.sps_q8 = 5 * 256; UI.eye_scale = 3000; }
}
static void draw(void)
{
    if (!V.open || !V.half) return;
    int16_t eye[240];
    ui_fill(eye);
    bicat_ui_frank_draw(&V.s, &UI, sizeof UI);              /* draws now and keeps nothing (bicat/runtime/svc.c) */
    UI.eye = 0;                                             /* eye[] ends with this call                         */
    if (UI.src[0] && (L_name[0] || L_cc[0])) {              /* contact name (DMRID.BIN / NXDNID.BIN) and country  */
        char t[17], *p = ps(t, L_name);                     /* (FRNKCC.BIN) beside the call sign                   */
        if (L_cc[0]) { if (L_name[0]) *p++ = ' '; ps(p, L_cc); }
        gfx_text(&V.s, 16 + gfx_text_w(UI.src, GFX_FONT_L), 34, t, GFX_FONT_S, GFX_ARGB(0xff, 0xf0, 0xf0, 0xf0));
    }
    view_present(&V);
}

/* ---------------------------------------------------------------- test transmission (FRNK.CFG txtest=1: every 20 s;
 * touch the mode badge: once). Mode = txmode, else the mode heard last, else DMR. Header / voice / terminator frames
 * of dv_tx.h with fixed voice frames (no vocoder): framing, keying and the air interface, not speech. Needs B-ICAT
 * tx=1, FM-D, DATA MOD = WLAN. RX pauses meanwhile; the frame buffer borrows the receiver's soft-bit scratch. */
static struct dv_mod MOD; static int16_t TXB[240]; static int txn, txdec, tx_abort, txrate = 24000;
static void tx_flush(void)
{
    int k = 0;
    while (k < txn && !tx_abort) {
        int w = icap_tx_write(TXB + k, txn - k);
        if (w < 0) { tx_abort = 1; break; }
        k += w;
        if (k < txn) { if (icap_should_stop()) tx_abort = 1; else icap_sleep_ms(5); }
    }
    txn = 0;
}
static void tx_out(void *c, int16_t v)
{
    (void)c;
    if (txrate == 8000 && (txdec++ % 3)) return;            /* 8 kHz TX path: every third sample (RRC: < 3.3 kHz) */
    TXB[txn++] = v; if (txn == 240) tx_flush();
}
static void tx_emit(void *c, const struct dv_txframe *f) { (void)c; if (!tx_abort) dv_mod_txframe(&MOD, f); }
/* Modulator for one transmission. Deviation per mode from dv_dev_khz (DMR 1.944, P25 1.8, NXDN 1.05, YSF 3.0, M17
 * 2.4 kHz outer) instead of v0.22's per-mode levels, which were not in those ratios (TH-D74 finding 2026-12-12).
 * Scale: 2600 / 3.0 output units per kHz keeps YSF exactly where v0.22 had it (NXDN +1 %, DMR -6 %, M17 +13 %,
 * P25 -28 %). The IC-705's own units-to-kHz is unmeasured: txlevel= scales all modes, txinv= flips the sign; both
 * are radio-day values (SDR capture beside a radio the receiver decodes, as the TH-D74 was settled). */
static void tx_mod_init(int mode)
{
    tx_abort = 0; txn = 0; txdec = 0;
    dv_mod_init(&MOD, mode, tx_out, 0);
    dv_mod_set_dev(&MOD, mode, 2600.f / 3.0f * (float)txlevel / 100.f, txinv);
}
static int rate_div(int r) { (void)r; return RX.fe.rate == 24000 ? 3 : 1; }
static void tx_params(int mode, struct dv_txparam *pp)
{
    struct dv_txparam p;
    uint32_t dmrid = atou(c_dmrid), tg = atou(c_tg);
    p.cc = c_dmrcc[0] ? (int)atou(c_dmrcc) : (RX.m[0].dmr_cc ? RX.m[0].dmr_cc : 1);
    p.nac = c_p25nac[0] ? (int)atox(c_p25nac) : (RX.m[1].p25_nac ? RX.m[1].p25_nac : 0x293);
    p.ran = (int)atou(c_ran);
    p.dgid = c_dgid[0] ? (int)atou(c_dgid) : H[DV_MODE_YSF].par;          /* blank: the DG-ID heard (else 0)       */
    p.can = c_can[0] ? (int)atou(c_can) & 15 : H[DV_MODE_M17].par;        /* blank: the CAN heard (else 0)         */
    p.priv = 0;
    p.call = c_ysfcall[0] ? c_ysfcall : c_call; p.to = "ALL";
    p.src = dmrid; p.dst = tg;
    if (mode == DV_MODE_P25) { if (c_p25id[0]) p.src = atou(c_p25id); if (c_p25tg[0]) p.dst = atou(c_p25tg); }
    if (mode == DV_MODE_NXDN) { p.src = atou(c_nxdnid); if (c_nxdntg[0]) p.dst = atou(c_nxdntg); }
    if (mode == DV_MODE_M17) p.call = c_call;
    *pp = p;
}
/* Where to transmit (docs/FRANKEN_WRITEUP_LICENSING_CHANNELS.md B7): TX mode = the SETUP's fixed mode, else the plan
 * row for the mode heard last, else the plan's first row, else the mode heard last; with none of these a voice
 * transmission is refused ("no route": FM-D has no stock digital mode to fall back to), the test transmission
 * sends DMR. Parameters: the settings / heard values (tx_params), then the plan row's. DMR slot: the plan row's,
 * else the one heard through the repeater, else SETUP's (TS2). Returns the mode, 0 = refused. */
static int tx_route(int test, struct dv_txparam *p, int *slot)
{
    static const int tm[6] = { 0, DV_MODE_NXDN, DV_MODE_YSF, DV_MODE_P25, DV_MODE_DMR, DV_MODE_M17 };
    int fixed = c_txmode[0] - '0', heard = last_mode >= DV_MODE_DMR && last_mode <= DV_MODE_M17 ? last_mode : 0, mode;
    if (fixed >= 1 && fixed <= 5) mode = tm[fixed];
    else if (npl) mode = plan_for(heard) ? heard : PL[0].mode;
    else mode = heard ? heard : test ? DV_MODE_DMR : 0;
    if (!mode) { icap_decode_out("TX refused: no route (nothing heard, no FRNKCH.CSV row for this frequency)"); return 0; }
    tx_params(mode, p);
    *slot = H[DV_MODE_DMR].slot ? H[DV_MODE_DMR].slot : c_slot[0] == '1' ? 1 : 2;
    const struct prow *r = plan_for(mode);
    if (r) {
        switch (mode) {
        case DV_MODE_DMR: p->cc = r->par; if (r->slot) *slot = r->slot; break;
        case DV_MODE_P25: p->nac = r->par; break;
        case DV_MODE_NXDN: p->ran = r->par; break;
        case DV_MODE_YSF: p->dgid = r->par; break;
        case DV_MODE_M17: p->can = r->par; break;
        }
        if (r->dst) { p->dst = r->dst; p->priv = r->priv; }
        if (r->to[0]) p->to = r->to;
    }
    /* identity: never transmit the starter file's placeholders (FRNK.CFG bench=1: dummy load / emulator only) */
    const char *why = 0;
    if (c_bench[0] != '1') {
        if (!c_call[0] || seq(c_call, "N0CALL")) why = "TX refused: set your call sign (SETUP > STATION)";
        else if ((mode == DV_MODE_DMR || (mode == DV_MODE_P25 && !c_p25id[0])) && (!c_dmrid[0] || seq(c_dmrid, "1234567")))
            why = "TX refused: set your DMR radio ID (SETUP > DMR)";
    }
    /* NXDN unit IDs and talkgroups are 16 bits (1-65519; 65520+ are reserved): a bigger number used to be cut to its
     * low 16 bits and went out as somebody else's ID (the TH-D74 sent 3150793 as 5065, another licensee) */
    if (!why && mode == DV_MODE_NXDN && (p->src == 0 || p->src > 65519u || p->dst > 65535u))
        why = "TX refused: NXDN unit ID 1-65519, talkgroup 0-65535 (SETUP > NXDN)";
    if (why) { icap_decode_out(why); return 0; }
    return mode;
}
/* DMR through a repeater (TS 102 361-1 4.2: inbound and outbound burst centres aligned; inbound slot n starts 30 ms
 * after outbound slot n): carrier ahead of the first burst so that it starts in our inbound slot. The last downlink
 * burst's start is on the audio clock (bs_clk), so the next inbound start is bs_clk + 30 ms (same slot) or + 60 ms
 * (other slot) + n x 60 ms. Less the modulator's RRC delay (20 samples) and dmradj (the radio's own receive +
 * transmit delay, radio day). Only with a downlink in the last 10 s. Returns 24 kHz carrier samples, at least 10 ms;
 * pre adds one 60 ms frame (voice TX: keeps the TX ring ahead of the vocoder so no underrun moves the slot). -1 =
 * no alignment (no repeater heard). The clock reading is in 1 ms steps: within +-0.5 ms (host test fkhost.c). */
static int dmr_pad(int slot, int pre)
{
    if (!bs_slot || slot < 1 || slot > 2 || icap_ticks() - bs_tick > 10000u) return -1;
    uint32_t now = icap_ticks() * 24u + 12u;                       /* the tick is whole ms: now is in the next 24  */
    uint32_t start = bs_clk + (slot == bs_slot ? 720u : 1440u) - 20u - (uint32_t)dmradj;
    int32_t d = (int32_t)(start - now) % 1440; if (d < 0) d += 1440;
    if (d < 240) d += 1440;
    return d + (pre ? 1440 : 0);
}
static int tx_lead(int mode, int slot, int pre)                  /* carrier before the first symbol: written now   */
{
    int pad = mode == DV_MODE_DMR ? dmr_pad(slot, pre) : -1;
    if (pad < 0) { for (int i = 0; i < 240 && txrate == 24000; i++) tx_out(0, 0); return -1; }   /* as before    */
    for (int i = 0; i < pad; i++) tx_out(0, 0);
    char t[48], *q = ps(t, "DMR TS"); q = pu(q, (uint32_t)slot); q = ps(q, ": repeater timing, lead "); q = pu(q, (uint32_t)pad / 24u); ps(q, " ms");
    icap_decode_out(t);
    return pad;
}
static void test_tx(void)
{
    struct dv_txparam p; int slot, mode = tx_route(1, &p, &slot);
    if (!mode) return;
    txrate = bicat_tx_set_rate(24000) == 24000 ? 24000 : 8000;
    bicat_tx_set_keying(BICAT_KEY_IMMEDIATE);
    int r = icap_tx_begin();
    if (r < 0) { icap_decode_out("TX refused: tx=1, FM-D, DATA MOD=WLAN"); return; }
    char t[48], *q = ps(t, "TX test "); ps(q, MN[mode]); icap_decode_out(t);
    UI.tx = 1; draw();
    tx_mod_init(mode);
    tx_lead(mode, slot, 0);                                         /* 10 ms of carrier, or the repeater's timing  */
    dv_tx_test_call(mode, &p, mode == DV_MODE_P25 ? 4 : 12, (struct dv_txframe *)(void *)RX.soft, tx_emit, 0);
    dv_mod_flush(&MOD); tx_flush();
    icap_tx_end();
    UI.tx = 0;
}

/* ---------------------------------------------------------------- PTT voice TX (voicetx=1): the operator keys the radio,
 * B-ICAT hands us the microphone (stream MIC) and keeps the radio keyed until tx_end (KEY_EXTERNAL: up to 2 s of
 * tail for the terminator). Microphone -> 8 kHz -> vocoder encode (20 ms frames) -> dv_tx frames -> dv_mod -> TX audio.
 * Mode as for the test TX; M17 voice through the module's own Codec 2 3200 (packed 8-byte frames, 2 per stream frame). The receiver pauses meanwhile; frame and
 * voice-bit buffers borrow its soft-bit scratch (6.9 KB). */
static int ptt_down(void)
{
    struct icap_radio rs;
    if (icap_radio_state(&rs) != 0) return 0;
    return (rs.reserved[0] & BICAT_RS_PTT_VALID) && (rs.reserved[0] & BICAT_RS_OPERATOR);
}
static void voice_tx(void)
{
    struct dv_txparam p; int slot, mode = tx_route(0, &p, &slot);
    if (!mode) return;
    int codec = mode == DV_MODE_P25 ? DV_VC_IMBE_144 : mode == DV_MODE_YSF ? DV_VC_AMBE2_49 : mode == DV_MODE_M17 ? DV_VC_C2_3200 : DV_VC_AMBE2_72;
    int fbits = codec == DV_VC_IMBE_144 ? 144 : codec == DV_VC_AMBE2_49 ? 49 : codec == DV_VC_C2_3200 ? 8 : 72;   /* C2: 8 packed bytes */
    int per = mode == DV_MODE_P25 ? 9 : mode == DV_MODE_DMR ? 3 : mode == DV_MODE_NXDN ? 4 : mode == DV_MODE_M17 ? 2 : 5;   /* frames per air frame */
    if (voc_cur != 1) voc_load();                                       /* never AMBE2RX.MOD: it has no encoder  */
    if (!voc_has(codec)) { icap_decode_out("no vocoder for this mode: no voice TX"); return; }
    txrate = bicat_tx_set_rate(24000) == 24000 ? 24000 : 8000;
    bicat_tx_set_keying(BICAT_KEY_EXTERNAL);
    if (bicat_audio_set_stream(BICAT_STREAM_MIC) != 0) { icap_decode_out("voice TX: no microphone stream"); return; }
    int r = icap_tx_begin();
    if (r < 0) { bicat_audio_set_stream(BICAT_STREAM_RX_AF); icap_decode_out("TX refused: tx=1, FM-D, DATA MOD=WLAN"); return; }
    char t[48], *q = ps(t, "voice TX "); ps(q, MN[mode]); icap_decode_out(t);
    UI.tx = 1; draw();
    struct dv_txframe *F = (struct dv_txframe *)(void *)RX.soft;
    uint8_t *vb = (uint8_t *)(void *)RX.soft + 2048;                     /* up to 9 x 144 voice bits              */
    const uint8_t *vp[9]; for (int i = 0; i < 9; i++) vp[i] = vb + fbits * i;
    struct dv_tx T;
    tx_mod_init(mode);
    tx_lead(mode, slot, 1);
    switch (mode) {
    case DV_MODE_DMR: dv_tx_dmr_begin(&T, p.cc, p.src, p.dst); if (p.priv) dv_tx_dmr_private(&T); break;
    case DV_MODE_P25: dv_tx_p25_begin(&T, p.nac, p.src, p.dst); break;
    case DV_MODE_NXDN: dv_tx_nxdn_begin(&T, p.ran, p.src, p.dst); break;
    case DV_MODE_M17: dv_tx_m17_begin(&T, p.call, p.to, p.can); break;
    default: dv_tx_ysf_begin(&T, p.call, p.to); T.dgid = p.dgid; break;
    }
    for (int i = 0; dv_tx_setup(&T, i, F); i++) dv_mod_txframe(&MOD, F);   /* call setup, repeated (dv_tx.h)    */
    VOC.reset(VOC.state, codec);
    int16_t *mic = (int16_t *)(void *)((uint8_t *)(void *)RX.soft + 3584), *pcm8 = mic + 512;   /* scratch: 1.3 KB */
    int np = 0, nv = 0, dec = 0, held = 1, frames = 0, micpk = 0;
    uint32_t t0 = icap_ticks();
    while (!tx_abort && !icap_should_stop()) {
        if (held && !ptt_down()) held = 0;
        int n = icap_audio_read(mic, 512);
        if (n <= 0 && !held) {                                          /* released: finish the air frame       */
            if (nv == 0) break;
            for (int i = 0; i < 512; i++) mic[i] = 0;
            n = rate_div(txrate) * 160 - np * rate_div(txrate); if (n < 1) n = 1;
        }
        if (n <= 0) { icap_sleep_ms(5); continue; }
        for (int i = 0; i < n; i++) {
            if (++dec < rate_div(txrate) && rate_div(txrate) > 1) continue;   /* 24 -> 8 kHz: every 3rd (mic is band-limited) */
            dec = 0; pcm8[np++] = mic[i];
            { int a = mic[i] < 0 ? -mic[i] : mic[i]; if (a > micpk) micpk = a; }
            if (np < 160) continue;
            np = 0;
            if (VOC.encode(VOC.state, codec, pcm8, 160, vb + fbits * nv, 144) <= 0) continue;
            if (++nv < per) continue;
            nv = 0; frames++;
            switch (mode) {
            case DV_MODE_DMR: dv_tx_dmr_voice(&T, vb, F); break;
            case DV_MODE_P25: dv_tx_p25_ldu(&T, vp, F); break;
            case DV_MODE_NXDN: dv_tx_nxdn_voice(&T, vb, F); break;
            case DV_MODE_M17: dv_tx_m17_stream(&T, vb, 0, F); break;
            default: dv_tx_ysf_voice(&T, vp, F); break;
            }
            dv_mod_txframe(&MOD, F);
        }
        if (!held && nv == 0 && np == 0) break;
    }
    for (int i = 0; !tx_abort && dv_tx_release(&T, i, F); i++) dv_mod_txframe(&MOD, F);   /* release, twice */
    dv_mod_flush(&MOD); tx_flush();
    icap_tx_end();
    bicat_audio_set_stream(BICAT_STREAM_RX_AF);
    q = ps(t, "voice TX end, "); q = pu(q, (uint32_t)frames); q = ps(q, " frames, mic peak "); pu(q, (uint32_t)micpk); icap_decode_out(t); (void)t0;
    UI.tx = 0;
}

static void voc_load(void);
static void about(void)
{
    static const char *const ln[] = { "DMR, P25, NXDN, YSF, M17 receiver", "on our own protocol stack", "(ETSI DMR, TIA-102, NXDN TS,",
                                      "M17 spec); D-STAR -> radio DV.", "Voice: separate vocoder module." };
    if (view_open(&V, 0) == 0 && !V.half) about_show(&V.s, "FRANKEN-Verter", VERSION, "franken", ln, 5);
    view_open(&V, 1);
    voc_load();                                             /* the full screen took the module region           */
}
static void setup(void)
{
    if (view_open(&V, 0) != 0 || V.half) { view_open(&V, 1); icap_popup("SETUP needs the full screen (t2exec=1)"); return; }
    static struct bicat_form F; for (unsigned i = 0; i < sizeof F; i++) ((uint8_t *)&F)[i] = 0;
    F.title = "FRANKEN SETUP"; F.fld = FLD; F.n = (uint8_t)NFLD;
    for (;;) {
        if (icap_should_stop()) break;
        int r = bicat_form_poll(&F);
        if (r == BICAT_FORM_SAVE) { cfg_save(); cfg_apply(); F.dirty = 0; F.status = "saved to FRNK.CFG"; F.redraw = 1; }
        if (r == BICAT_FORM_EXIT) break;
        icap_sleep_ms(30);
    }
    view_open(&V, 1);
    voc_load();
}

static int run(void);
#ifdef FK_HOST                                             /* test/fkhost.c runs the app on the PC               */
#define FK_ENTRY
#else
#define FK_ENTRY __attribute__((target("arm"), optimize("no-optimize-sibling-calls")))
#endif
FK_ENTRY int app_main(const struct icap_svc *svc)          /* ARM entry; BLX to Thumb run() (as beast.c)         */
{
    icap_use(svc);
    return run();
}
__attribute__((noinline)) static int run(void)             /* Thumb-2 like the rest: the main loop and what it inlines */
{
    int bicat = bicat_present() && BICAT_HAS(gfx_tab) && BICAT_HAS(ui_frank_draw);
    int rate = 8000;
    struct bicat_cap cap;
    if (bicat_probe(BICAT_F_AUDIO_RATES, &cap) == 0 && (cap.value & BICAT_RATE_24K) && bicat_audio_set_rate(24000) == 24000) rate = 24000;
    dv_rx_init(&RX, rate);
    RX.sink.frame = on_frame; RX.sink.idline = on_id; RX.sink.call_end = on_call; RX.sink.dstar = on_dstar;
    RX.voice = &VS;
    cfg_load(); cfg_apply();
    if (bicat) view_open(&V, 1);
    icap_decode_out(rate == 24000 ? "FRANKEN-Verter " VERSION ": 24 kHz, DMR P25 NXDN YSF M17" : "FRANKEN-Verter " VERSION ": 8 kHz");
    int16_t ab[512];                                    /* on the stack (2.2: was bss), 1 KB of the 20 KB    */
    uint32_t next = icap_ticks(), next_tx = icap_ticks() + 20000, next_rf = icap_ticks(); int ptt_seen = 0;
    logo_n = load("FRANKLOG.BIC", LOGO, sizeof LOGO);
    voc_load();
    {   int fd = icap_open(A2RX_NAME, ICAP_O_READ); a2_gone = fd < 0; if (fd >= 0) icap_close(fd);   /* the slot   */
        char t[64], *p = ps(t, "voice: "); p = ps(p, voc_ok ? voc_name : "no vocoder module"); if (!a2_gone) ps(p, ", " A2RX_NAME); icap_decode_out(t); }
    while (!icap_should_stop()) {
        int n, got = 0;
        while ((n = icap_audio_read(ab, 512)) > 0) {
            rx_in24 += (uint32_t)(n * rx_k());                             /* audio clock <-> samples (dmr_pad)     */
            int32_t o = (int32_t)(icap_ticks() * 24u - rx_in24); if (o < clk_off) clk_off = o;
            dv_rx_process(&RX, ab, n); got = 1;
        }
        if (n == ICAP_E_OVERRUN) { icap_decode_out("audio overrun"); clk_off = 0x7fffffff; }   /* samples lost  */
        if ((int32_t)(icap_ticks() - next_rf) >= 0) {                      /* the frequency: the channel plan       */
            struct icap_radio rs; next_rf = icap_ticks() + 500;
            if (icap_radio_state(&rs) == 0 && !rs.is_tx) {
                rf_hz = rs.freq_hz;
                if (rf_hz + 1000u < pl_hz || rf_hz > pl_hz + 1000u) plan_load();
            }
        }
        if (dstar_req) {
            dstar_req = 0; last_mode = DV_MODE_DSTAR; ps(L_src, "D-STAR"); L_dst[0] = 0; ps(L_info, "-> DV"); L_info2[0] = 0;
            if (c_dstar[0] == '1' && bicat_frnk_dv() == 0) { draw(); break; }
        }
        struct bicat_input e;
        while (bicat && bicat_input_get(&e)) {
            if (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_FUNCTION) { about(); break; }
            if (e.type == BICAT_IN_TOUCH_UP && (e.flags & BICAT_INF_PANEL)) {
                int y = view_y(&V, &e);
                if (y >= 0 && y < 22) { if (e.x >= 430) about(); else if (e.x >= 258 && e.x < 330) { test_tx(); clk_off = 0x7fffffff; } else setup(); break; }
            }
        }
        if (bicat && (int32_t)(icap_ticks() - next) >= 0) { next = icap_ticks() + 100; draw(); }
        if (c_txtest[0] == '1' && (int32_t)(icap_ticks() - next_tx) >= 0) { next_tx = icap_ticks() + 20000; test_tx(); clk_off = 0x7fffffff; }
        if (c_voicetx[0] == '1' && ptt_down()) { if (!ptt_seen) { ptt_seen = 1; voice_tx(); clk_off = 0x7fffffff; } }   /* once per press */
        else ptt_seen = 0;
        if (voc_want) { if (voc_want == 2) a2_load(); else voc_load(); voc_want = 0; }   /* module swap (on_voice) */
        if (!got) icap_sleep_ms(10);
    }
    dv_rx_flush(&RX);
    if (bicat) { bicat_icomrec_pause(0); view_close(&V); }
    return 0;
}
