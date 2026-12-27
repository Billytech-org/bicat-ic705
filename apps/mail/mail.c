/* MAIL -- packet BBS mailbox and Winlink over telnet for the IC-705 (B-ICAT app, full screen).
 * Design: docs/superpowers/specs/2026-12-24-eight-features-design.md, features 3 and 7 (v1; 1.1 adds the v2 answering mailbox, pms.h).
 *   MONITOR  every AX.25 frame heard (1200 Bd AFSK, apps/beast/afsk1200.h unchanged)
 *   INBOX    mail for our call: UI frames to us, connect attempts, text sent to us, BBS traffic naming us ("heard for
 *            you"), Winlink mail; folders IN / OUT / SENT; read, delete; SEND runs a Winlink session over telnet
 *   WRITE    a new Winlink message into the outbox
 *   LINK     connect out to a BBS or node and type (an AX.25 connected-mode link: transmits, so tx=1 and the usual
 *            gates)
 *   PMS      v2 (1.1): the answering personal mailbox on MYCALL-<pmsssid> (apps/mail/pms.h), only with pmstx=1 in
 *            MAIL.CFG AND B-ICAT's transmit gates open (tx=1, FM-D, DATA MOD = WLAN: probed before every answer, so a
 *            closed gate means not one bit on the air). Every transmission goes through apps/common/txguard.h: at most
 *            MAIL_TXMAX_MS, 400 ms queued ahead, a touch or EXIT stops it at once (HALT, and the PMS goes off)
 *   SETUP    MAIL.CFG (B-ICAT form)
 *   KISS     1.2 (gap G53): kiss=1 makes MAIL a KISS TNC on TCP kissport= (8001) through B-ICAT's server socket (API 34):
 *            every frame heard goes to the PC program, frames from it are sent only with kisstx=1 and B-ICAT's gates
 *            (apps/mail/mailkiss.h, apps/common/kiss.h)
 *   HF       1.2 (gap G57): hf=1 switches the modem to HF packet, 300 Bd 1600 / 1800 Hz in USB-D (BillyBEAST's
 *            bm_cfg_hf300 / tx_set_hf), for the KISS TNC, MONITOR, mail heard and LINK alike
 * Mail store: apps/common/mailstore.h (LOGS\MAILA.DAT / MAILB.DAT). Winlink: apps/common/b2f.h over the runtime's TCP
 * client (mailwl.h). The Winlink password would come from \IC-705\Apps\MAIL.KEY; this build has no secure-login answer
 * (the construction is not published, owner decision D13), so it only says whether the file is there and never reads
 * it further. Nothing logs it.
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdint.h>
#include <stddef.h>
#include "app_api.h"
#include "bicat.h"
#include "gfx.h"
#include "gfx_shared.h"                       /* B-ICAT's gfx (API 26): not linked into MAIL */
#include "osk.h"
#include "about.h"
#define BM_MINFRAME 17                       /* SABM / UA / RR without digipeaters are 17 bytes with the FCS */
#include "mailfec.h"                          /* FX.25 / IL2P (gap G8): sets BM_RAW_HOOK before the receiver */
#include "../beast/afsk1200.h"                /* BillyBEAST's receiver (BM_MINFRAME, BM_RAW_HOOK above) */
#include "../beast/aprs_tx.h"                 /* its HDLC framing and AFSK modulator          */
#include "mailfec.h"                          /* the hook's body and mfec_tx (need the two above) */
#include "ax25.h"
#include "mailstore.h"
#include "b2f.h"
#include "mailrx.h"
#include "mailwl.h"
#include "pms.h"
#include "txguard.h"
#include "mailkiss.h"                          /* KISS TNC over TCP (G53)                       */

#define VERSION "1.2"
#define MAIL_TXMAX_MS 20000u                  /* one transmission: k=7 x 256 B at 1200 Bd is about 16 s */
#define MAIL_LEAD_MS 400u
void *memset(void *d, int c, __SIZE_TYPE__ n);                /* gcc's zeroing of local arrays (as bbit2.c, ftx_mem.h) */
__attribute__((used)) void *memset(void *d, int c, __SIZE_TYPE__ n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }
#define W 480
#define H BICAT_SCREEN_H
#define SCR_Y BICAT_SCREEN_Y
#define TOP 50                                 /* content starts below the title and tab bars                  */
#define NMON 40
#define MONW 78
#define NTERM 48
#define TERMW 60
#define NWLOG 9                                /* session lines shown above the footer       */
#define VIEWMAX 6144
#define BODYMAX 2048
#define UMAX 16384u                           /* largest Winlink message MAIL takes (plain)                   */

/* ---------------------------------------------------------------- data (the app heap) */
struct wlbuf { struct lzh lz; uint8_t ubuf[UMAX]; uint8_t cbuf[4]; };
struct db {
    union { struct bm_modem m; struct wlbuf w; } u;   /* the receiver and a Winlink session never run together */
    struct ms_store ms; struct wl_run wl; struct ax25_link L; struct mrx rx; struct pms P;   /* L: LINK or the PMS */
    char mon[NMON][MONW]; uint8_t monk[NMON]; int nmon;
    char term[NTERM][TERMW]; int nterm; char tin[TERMW]; int tinn;
    uint8_t view[VIEWMAX]; int viewn, viewid, vscroll;
    char cto[64], csubj[64], cbody[BODYMAX]; int nto, nsubj, nbody;
    char wlog[NWLOG][64]; int nwlog;
    uint8_t scratch[1024]; int16_t tbuf[256]; uint8_t fr[AX25_MAXFRAME];
};
#define CMAX ((uint32_t)(sizeof(((struct db *)0)->u) - offsetof(struct wlbuf, cbuf)))
_Static_assert(sizeof(struct wlbuf) <= sizeof(struct bm_modem) + 64, "Winlink buffers fit in the receiver's place");
_Static_assert(sizeof(struct db) <= 98304u - 20480u - 4096u, "the heap (96 KB carve - 20 KB stack) keeps 4 KB free");
static struct db *D;
static struct gfx_surf S;
static const struct bicat_stats *ST;

/* ---------------------------------------------------------------- small text helpers (no libc) */
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char *ps(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *pn(char *p, const char *s, int n) { while (*s && n-- > 0) *p++ = *s++; *p = 0; return p; }
static char *pu(char *p, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *p2(char *p, unsigned v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); *p = 0; return p; }
static void scpy(char *d, const char *s, int n) { int i = 0; while (s[i] && i < n - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int num(const char *s) { int v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

/* ---------------------------------------------------------------- settings (MAIL.CFG) */
static char v_ssid[24] = "", v_path[40] = "", v_bbs[10] = "", v_t1[3] = "6", v_n2[3] = "10", v_paclen[4] = "128", v_maxf[2] = "4",
            v_txd[5] = "300", v_host[40] = "server.winlink.org", v_port[6] = "8772", v_pmstx[2] = "0", v_pmsssid[3] = "1",
            v_fec[2] = "0", v_icrc[2] = "0", v_kiss[2] = "0", v_kport[6] = "8001", v_ktx[2] = "0", v_hf[2] = "0";
static struct { const char *key; char *v; int n; } CK[] = {
    { "mailssid", v_ssid, sizeof v_ssid }, { "bbs", v_bbs, sizeof v_bbs }, { "path", v_path, sizeof v_path },
    { "t1", v_t1, sizeof v_t1 }, { "n2", v_n2, sizeof v_n2 }, { "paclen", v_paclen, sizeof v_paclen },
    { "maxframe", v_maxf, sizeof v_maxf }, { "txdelay", v_txd, sizeof v_txd }, { "wlhost", v_host, sizeof v_host },
    { "wlport", v_port, sizeof v_port },
    { "pmstx", v_pmstx, sizeof v_pmstx }, { "pmsssid", v_pmsssid, sizeof v_pmsssid },
    { "fec", v_fec, sizeof v_fec }, { "il2pcrc", v_icrc, sizeof v_icrc },
    { "kiss", v_kiss, sizeof v_kiss }, { "kissport", v_kport, sizeof v_kport }, { "kisstx", v_ktx, sizeof v_ktx },
    { "hf", v_hf, sizeof v_hf },
};
#define NCK (int)(sizeof CK / sizeof CK[0])
static void cfg_clamp(void)
{
    int t1 = num(v_t1), n2 = num(v_n2), pl = num(v_paclen), mf = num(v_maxf), td = num(v_txd), pt = num(v_port), fc = num(v_fec);
    if (t1 < 2 || t1 > 30) scpy(v_t1, "6", sizeof v_t1);
    if (n2 < 1 || n2 > 20) scpy(v_n2, "10", sizeof v_n2);
    if (pl < 32 || pl > 256) scpy(v_paclen, "128", sizeof v_paclen);
    if (mf < 1 || mf > 7) scpy(v_maxf, "4", sizeof v_maxf);
    if (td < 100 || td > 1000) scpy(v_txd, "300", sizeof v_txd);
    if (pt < 1 || pt > 65535) scpy(v_port, "8772", sizeof v_port);
    int pss = num(v_pmsssid);
    if (v_pmstx[0] != '1' || v_pmstx[1]) scpy(v_pmstx, "0", sizeof v_pmstx);           /* only exactly "1" arms the mailbox */
    if (pss < 0 || pss > 15) scpy(v_pmsssid, "1", sizeof v_pmsssid);
    if (!v_pmsssid[0]) scpy(v_pmsssid, "1", sizeof v_pmsssid);
    if (fc < 0 || fc > 4) scpy(v_fec, "0", sizeof v_fec);
    if (v_icrc[0] != '1' || v_icrc[1]) scpy(v_icrc, "0", sizeof v_icrc);           /* il2pcrc: exactly "1" or off */
    if (v_kiss[0] != '1' || v_kiss[1]) scpy(v_kiss, "0", sizeof v_kiss);           /* kiss, kisstx: exactly "1"   */
    if (v_ktx[0] != '1' || v_ktx[1]) scpy(v_ktx, "0", sizeof v_ktx);
    int hfv = num(v_hf), kp = num(v_kport);                                        /* hf: 0 1200 Bd, 1 HF 300 Bd */
    if (hfv < 0 || hfv > 1) scpy(v_hf, "0", sizeof v_hf);
    if (kp < 1024 || kp > 65535) scpy(v_kport, "8001", sizeof v_kport);
    uint16_t mk; if (mrx_ssids(v_ssid, &mk) < 0) v_ssid[0] = 0;
}
static void cfg_load(void)
{
    char b[512]; int fd = icap_open("MAIL.CFG", ICAP_O_READ); if (fd < 0) return;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd); if (n <= 0) return; b[n] = 0;
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n' && *e != '\r') e++;
        char sv = *e; *e = 0;
        char *v = l; while (*v && *v != '=') v++;
        if (*v == '=' && *l != '#') { *v++ = 0; for (int i = 0; i < NCK; i++) if (seq(l, CK[i].key)) scpy(CK[i].v, v, CK[i].n); }
        *e = sv; l = *e ? e + 1 : e;
    }
    cfg_clamp();
}
static int cfg_save(void)
{
    char b[512], *p = ps(b, "# MAIL settings (written by MAIL's SETUP; the manual has every key). The Winlink password is in MAIL.KEY.\r\n");
    for (int i = 0; i < NCK; i++) { p = ps(p, CK[i].key); *p++ = '='; p = ps(p, CK[i].v); p = ps(p, "\r\n"); }
    int fd = icap_open("MAIL.CFG", ICAP_O_WRITE); if (fd < 0) return -1;
    int w = icap_write(fd, b, (uint32_t)(p - b)); icap_close(fd);
    return w == p - b ? 0 : -1;
}
/* MAIL.KEY: is a password there? (read, checked, wiped; this build never uses it, see the top) */
static int key_present(void)
{
    char b[80]; int ok = 0, fd = icap_open("MAIL.KEY", ICAP_O_READ); if (fd < 0) return 0;
    int n = icap_read(fd, b, sizeof b - 1); icap_close(fd);
    if (n > 0) {
        b[n] = 0; const char *k = "password=";
        for (int i = 0; i + 9 < n; i++) {
            int m = 1; for (int j = 0; j < 9; j++) if (b[i + j] != k[j]) { m = 0; break; }
            if (m && (i == 0 || b[i - 1] == '\n') && b[i + 9] != '\r' && b[i + 9] != '\n') { ok = 1; break; }
        }
    }
    for (int i = 0; i < (int)sizeof b; i++) ((volatile char *)b)[i] = 0;
    return ok;
}

/* ---------------------------------------------------------------- state */
static char mycall[12]; static struct ax25_addr ME; static int me_ok, key_ok;
static struct mailkiss KS;                                          /* KISS TNC over TCP (G53): window bss   */
static int tab, quit, dirty, kbd, field, folder = 'I', scroll, wl_on, wl_was;   /* field: 0 To 1 Subject 2 Body / LINK: 0 call 1 path */
static char status[64] = "listening";
static uint32_t heard, last_bell;
static const char *const TABN[5] = { "MONITOR", "INBOX", "WRITE", "LINK", "SETUP" };
static uint32_t now(void) { return icap_ticks(); }
static int g_rate = 8000, in_frame;
static int role;                               /* the one link: 0 LINK (the owner connects out), 1 the mailbox */
#define PMSB (role == 1 && ax25_busy(&D->L))

/* card access for the store */
static int io_open(const char *n, int m) { return icap_open(n, m == 0 ? ICAP_O_READ : m == 1 ? ICAP_O_WRITE : ICAP_O_WRITE | BICAT_O_APPEND); }
static int io_seek(int fd, uint32_t off) { return bicat_f_seek(fd, off); }
static const struct ms_io IO = { io_open, icap_read, icap_write, icap_close, io_seek };

static void utc_date(char *o)                   /* "YYYY/MM/DD HH:MM": GPS UTC when valid, else the radio clock */
{
    if (ST && ST->utc_ok) {
        const char *d = ST->utc_date, *t = ST->utc_time;
        o = ps(o, "20"); *o++ = d[4]; *o++ = d[5]; *o++ = '/'; *o++ = d[2]; *o++ = d[3]; *o++ = '/'; *o++ = d[0]; *o++ = d[1];
        *o++ = ' '; *o++ = t[0]; *o++ = t[1]; *o++ = ':'; *o++ = t[2]; *o++ = t[3]; *o = 0; return;
    }
    struct icap_time c; if (icap_clock_now(&c) != 0) { ps(o, "2026/01/01 00:00"); return; }
    o = pu(o, c.year); *o++ = '/'; o = p2(o, c.mon); *o++ = '/'; o = p2(o, c.day); *o++ = ' '; o = p2(o, c.hour); *o++ = ':'; p2(o, c.min);
}
static void hhmm(char *o) { char d[20]; utc_date(d); for (int i = 0; i < 5; i++) o[i] = d[11 + i]; o[5] = 0; }
static uint32_t midseq;
static void new_mid(char *o) { b2f_mid(o, now() * 2654435761u ^ ++midseq * 40503u ^ (ST ? ST->uptime_s : 0)); }

/* ---------------------------------------------------------------- monitor and terminal text */
static void mon_add(const char *t, int kind)
{
    if (D->nmon == NMON) { for (int i = 1; i < NMON; i++) { for (int k = 0; k < MONW; k++) D->mon[i - 1][k] = D->mon[i][k]; D->monk[i - 1] = D->monk[i]; } D->nmon--; }
    scpy(D->mon[D->nmon], t, MONW); D->monk[D->nmon++] = (uint8_t)kind; dirty = 1;
}
static void term_line(const char *t)
{
    if (D->nterm == NTERM) { for (int i = 1; i < NTERM; i++) for (int k = 0; k < TERMW; k++) D->term[i - 1][k] = D->term[i][k]; D->nterm--; }
    scpy(D->term[D->nterm++], t, TERMW); dirty = 1;
}
static char tpart[TERMW]; static int tpn;
static void term_text(const uint8_t *p, int n)                   /* received text: lines at CR / LF, wrapped */
{
    for (int i = 0; i < n; i++) {
        char c = (char)p[i];
        if (c == '\r' || c == '\n') { if (tpn || c == '\r') { tpart[tpn] = 0; term_line(tpart); tpn = 0; } continue; }
        if (c < ' ' || c > '~') c = '.';
        tpart[tpn++] = c; if (tpn == TERMW - 1) { tpart[tpn] = 0; term_line(tpart); tpn = 0; }
    }
    tpart[tpn] = 0; dirty = 1;
}
static void wlog_line(void *u, const char *l)
{
    (void)u;
    if (D->nwlog == NWLOG) { for (int i = 1; i < NWLOG; i++) for (int k = 0; k < 64; k++) D->wlog[i - 1][k] = D->wlog[i][k]; D->nwlog--; }
    scpy(D->wlog[D->nwlog++], l, 64); dirty = 1;
}

/* ---------------------------------------------------------------- storing packet mail */
static void store_packet(const struct ax25_frame *f, int kind)
{
    static const char *const SUBJ[] = { "", "UI frame from ", "Connect attempt by ", "Text from ", "Heard for you at " };
    char src[12], subj[48], date[20], mid[13], body[300]; ax25_fmt(src, &f->src);
    ps(ps(subj, SUBJ[kind]), src); utc_date(date); new_mid(mid);
    int bl = 0;
    if (kind == MRX_TRIED) { char *q = ps(body, src); q = ps(q, " sent a connect request (SABM) to "); q = ax25_fmt(q, &f->dst); q = ps(q, ". MAIL did not answer (mailbox off or the TX gates closed)."); bl = (int)(q - body); }
    else for (int i = 0; i < f->ilen && bl < (int)sizeof body - 2; i++) { char c = (char)f->info[i]; if (c == '\r') { body[bl++] = '\r'; body[bl++] = '\n'; } else if (c != '\n') body[bl++] = c < ' ' || c > '~' ? '.' : c; }
    char *m = (char *)D->scratch;
    int n = b2f_msg_build(m, sizeof D->scratch, mid, date, src, mycall, subj, src, body, bl);
    int id = n > 0 ? ms_add(&D->ms, 'I', MS_PKT | (kind == MRX_HEARD ? MS_HEARD : 0), (uint8_t *)m, (uint32_t)n) : -1;
    char line[80]; char *q = ps(line, id > 0 ? "MAIL: stored " : "MAIL: NOT stored (card or mailbox full) "); ps(q, subj);
    icap_decode_out(line); scpy(status, id > 0 ? subj : "mailbox or card full: delete some mail", sizeof status);
    last_bell = now(); dirty = 1;
}

/* ---------------------------------------------------------------- receive */
static void link_data(void *u, const uint8_t *p, int n) { (void)u; term_text(p, n); }
static void link_event(void *u, int ev)
{
    (void)u; char t[48], *p;
    static const char *const E[] = { "", "*** connected to ", "*** disconnected from ", "*** busy / refused by ", "*** no answer from ", "*** link reset with ", "*** retry " };
    p = ps(t, E[ev]); ax25_fmt(p, &D->L.peer); term_line(t); icap_decode_out(t + 4);
}
static void on_frame(void *u, const uint8_t *f, int n, int slicer, int fixed)
{
    (void)u; (void)slicer; (void)fixed;
    mk_heard(&KS, f, n);                                            /* the PC gets every frame (KISS, G53)     */
    struct ax25_frame fr; if (!ax25_parse(f, n, &fr)) return;
    heard++;
    char line[MONW + 60], tm[6]; hhmm(tm); char *p = ps(line, tm); *p++ = ' ';
    if (fixed >= 100) { p = ps(p, fixed >= 200 ? "[IL2P" : "[FX.25"); if (fixed % 100) { *p++ = ' '; p = pu(p, (uint32_t)(fixed % 100)); *p++ = 'f'; } p = ps(p, "] "); }
    p = ax25_describe(p, &fr);
    if (fr.ilen) { *p++ = ':'; *p++ = ' '; for (int i = 0; i < fr.ilen && p < line + MONW - 1; i++) *p++ = fr.info[i] < ' ' || fr.info[i] > '~' ? '.' : (char)fr.info[i]; *p = 0; }
    int kind = 0;
    if (me_ok && role == 0 && ax25_busy(&D->L) && ax25_rx(&D->L, &fr, now())) kind = 9;    /* our link's frame  */
    else if (me_ok && role == 1 && pms_rx(&D->P, &fr, now())) kind = 10;                    /* the mailbox's     */
    else if (me_ok) { kind = mrx_classify(&D->rx, &fr, now()); if (kind) store_packet(&fr, kind); }
    mon_add(line, kind);
}
static void rx_frame(void *u, const uint8_t *f, int n, int slicer, int fixed) { in_frame = 1; on_frame(u, f, n, slicer, fixed); in_frame = 0; }
static void modem_start(void)                                       /* hf=1: HF packet 300 Bd (G57)            */
{
    int hf = v_hf[0] == '1'; tx_set_hf(hf);
    struct bm_cfg c = hf ? bm_cfg_hf300() : bm_cfg_default(); bm_init_cfg(&D->u.m, (float)g_rate, rx_frame, 0, &c); mfec_init(num(v_icrc));
}
static void audio_pump(void)
{
    int16_t ab[256]; int n, got = 0;
    if (in_frame) return;
    bicat_input_get(0);                                             /* keeps the full-screen grab alive        */
    while ((n = icap_audio_read(ab, 256)) > 0 && got < 8000) {
        got += n;
        if (!wl_on) for (int i = 0; i < n; i++) bm_sample(&D->u.m, ab[i] * (1.0f / 32768.0f));
    }
}

/* ---------------------------------------------------------------- transmit (LINK and the PMS) through txguard.h */
static int tx_gate_now(void) { struct bicat_cap c; return bicat_probe(BICAT_F_TX_MODES, &c) == 0 ? (int)c.cur : -1; }
static int tg_rate(uint32_t hz) { return bicat_tx_set_rate(hz); }
static int tg_w(const int16_t *b, int n) { return icap_tx_write(b, n); }
static uint32_t tg_t(void) { return icap_ticks(); }
static void tg_s(uint32_t ms) { icap_sleep_ms(ms); }
static int tx_halted;
static int tg_poll(void *u)                                     /* HALT: any touch or EXIT while MAIL transmits */
{
    (void)u; struct bicat_input e;
    while (bicat_input_get(&e))
        if (e.type == BICAT_IN_TOUCH_DOWN || (e.type == BICAT_IN_KEY && e.code == BICAT_KEYC_EXIT) || (e.type == BICAT_IN_CHAR && e.code == 0x1b)) { tx_halted = 1; return 1; }
    return 0;
}
static const struct tg_ops TGO = { tx_gate_now, tg_rate, icap_tx_begin, tg_w, icap_tx_end, tg_t, tg_s, icap_should_stop, tg_poll, 0 };
static struct tg G; static int tbn, tx_err, tx_now;
static void tx_flush(void) { if (tbn && !tx_err) { int r = tg_write(&G, D->tbuf, tbn); if (r < 0) tx_err = r; } tbn = 0; }
static void tx_out(void *u, int16_t v) { (void)u; if (tx_err) return; D->tbuf[tbn++] = v; if (tbn == 256) tx_flush(); }
static uint32_t rnd_s = 0x1234567u; static uint32_t rnd(void) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return rnd_s; }
static uint32_t slot_at;
static int pms_off;                                             /* HALT during a PMS answer: off until turned on again */
static char pms_why[40] = "off (pmstx=0)";
static void mon_tx(const uint8_t *f, int n)                    /* our own frames in MONITOR (the radio hears none of them) */
{
    struct ax25_frame fr; if (!ax25_parse(f, n, &fr)) return;
    char line[MONW + 60], tm[6]; hhmm(tm); char *p = ps(line, tm); p = ps(p, " TX "); p = ax25_describe(p, &fr);
    if (fr.ilen) { *p++ = ':'; *p++ = ' '; for (int i = 0; i < fr.ilen && p < line + MONW - 1; i++) *p++ = fr.info[i] < ' ' || fr.info[i] > '~' ? '.' : (char)fr.info[i]; *p = 0; }
    mon_add(line, 10);
}
static void draw(void);
/* one transmission of link k: every frame it has now (at most k + 2), then T1 counts from the end */
static void link_tx(struct ax25_link *k, int is_pms)
{
    tx_now = 1; tx_halted = 0; draw();                           /* the title says TX - touch to stop       */
    int r = tg_begin(&G, &TGO, 8000, MAIL_TXMAX_MS, MAIL_LEAD_MS);
    if (r == TG_E_BEGIN) { int g = tx_gate_now(); if (g > 0) G.gate = g; }   /* tx_begin's own reason          */
    if (r < 0) {
        tx_now = 0;
        const char *why = tg_why(G.gate);
        if (is_pms) { pms_tx_refused(&D->P, G.gate); char *p = ps(status, "PMS: TX refused: "); pn(p, why, 36); return; }
        char *p = ps(status, "TX refused: "); pn(p, why, 44);
        term_line("*** transmit refused:"); term_line(why); k->need_u = 0; ax25__down(k, AXE_DISCONNECTED); return;
    }
    struct tx_mod m; tx_mod_init(&m, 8000, 14000); tbn = 0; tx_err = tg_silence(&G, (uint32_t)r);   /* B-ICAT's key-up time */
    int n, first = 1, cnt = 0;
    while (!tx_err && cnt < k->k + 2 && (n = ax25_out(k, D->fr, sizeof D->fr, now())) > 0) {
        mon_tx(D->fr, n); mfec_tx(&m, D->fr, n, num(v_fec), num(v_icrc), first ? num(v_txd) : 0, tx_out, 0); first = 0; cnt++;   /* LINK and the mailbox: fec= */
    }
    for (int i = 0; i < 400; i++) tx_out(0, 0);
    tx_flush(); tg_end(&G); tx_now = 0;
    ax25_sent(k, now());
    char *p = ps(status, is_pms ? "PMS sent " : "sent "); p = pu(p, (uint32_t)cnt); ps(p, cnt == 1 ? " frame" : " frames");
    if (tx_err) {
        const char *w = tx_err == TG_E_HALT ? "HALT: transmission stopped" : tx_err == TG_E_MAX ? "stopped: MAIL's 20 s limit" : "transmission stopped early";
        scpy(status, w, sizeof status); icap_decode_out(w);
        if (is_pms) { pms_tx_refused(&D->P, 0); if (tx_err == TG_E_HALT) pms_off = 1; }
        else { term_line("*** "); term_line(w); if (tx_err == TG_E_HALT) { k->need_u = 0; ax25__down(k, AXE_DISCONNECTED); } }
    }
    dirty = 1;
}
static void link_service(void)
{
    uint32_t t = now();
    if (role == 1) pms_tick(&D->P, t); else ax25_tick(&D->L, t);
    if (!ax25_pending(&D->L) || (int32_t)(t - slot_at) < 0) return;
    slot_at = t + 100;                                              /* p-persistence: slot 100 ms, p = 1/4     */
    if (bm_dcd(&D->u.m) || (rnd() & 3)) return;
    link_tx(&D->L, role == 1);
}
/* ---------------------------------------------------------------- KISS TNC (G53): the network glue and its transmit turn */
static int kn_listen(uint32_t port) { return bicat_net_listen(port, 0); }
static int kn_accept(int lh) { return bicat_net_accept(lh, 0); }
static int kn_send(int h, const void *b, uint32_t n) { return icap_net_send(h, b, n, 50); }
static int kn_recv(int h, void *b, uint32_t n) { return icap_net_recv(h, b, n, 0); }
static const struct mk_net KNET = { kn_listen, kn_accept, kn_send, kn_recv, icap_net_close, icap_ticks };
static void kiss_apply(void) { mk_stop(&KS); mk_init(&KS, &KNET, (uint32_t)num(v_kport), v_kiss[0] == '1', v_ktx[0] == '1', (uint16_t)num(v_txd)); }
static uint32_t kslot_at;
static void kiss_tx_service(void)                                   /* the PC's frames: one transmission for all queued */
{
    const uint8_t *q; if (!mk_peek(&KS, &q) || tx_now || ax25_pending(&D->L)) return;
    uint32_t t = now(); if ((int32_t)(t - kslot_at) < 0) return;
    kslot_at = t + (KS.par.slot_ms ? KS.par.slot_ms : 100u);
    if (bm_dcd(&D->u.m) || !mk_persist(&KS, (uint8_t)rnd())) return;   /* clear channel, then KISS P / SlotTime    */
    tx_now = 1; tx_halted = 0; draw();
    int r = tg_begin(&G, &TGO, 8000, MAIL_TXMAX_MS, MAIL_LEAD_MS);
    if (r == TG_E_BEGIN) { int g = tx_gate_now(); if (g > 0) G.gate = g; }
    if (r < 0) {
        tx_now = 0; char *p = ps(status, "KISS: TX refused: "); pn(p, tg_why(G.gate), 40);
        while (mk_peek(&KS, &q)) { mk_pop(&KS); KS.dropped++; KS.sent--; }   /* the PC's client resends if it wants  */
        dirty = 1; return;
    }
    struct tx_mod m; tx_mod_init(&m, 8000, 14000); tbn = 0; tx_err = tg_silence(&G, (uint32_t)r);
    int n, first = 1, cnt = 0;
    while (!tx_err && (n = mk_peek(&KS, &q)) > 0) {
        mon_tx(q, n); mfec_tx(&m, q, n, num(v_fec), num(v_icrc), first ? KS.par.txdelay_ms : 0, tx_out, 0); first = 0; cnt++; mk_pop(&KS);
    }
    for (int i = 0; i < 400 + (int)KS.par.txtail_ms * 8; i++) tx_out(0, 0);
    tx_flush(); tg_end(&G); tx_now = 0;
    char *p = ps(status, "KISS sent "); p = pu(p, (uint32_t)cnt); ps(p, cnt == 1 ? " frame" : " frames");
    if (tx_err) { scpy(status, tx_err == TG_E_HALT ? "KISS: HALT, transmission stopped" : "KISS: transmission stopped early", sizeof status); icap_decode_out(status); }
    dirty = 1;
}
/* the PMS answers only now: pmstx=1, a call, FM-D, B-ICAT's gate open, nothing else on the air from us */
static uint32_t arm_at;
static void pms_take(void);
static void pms_arm_check(void)
{
    uint32_t t = now(); if ((int32_t)(t - arm_at) < 0) return; arm_at = t + 500;
    const char *why = 0; struct icap_radio rs;
    if (v_pmstx[0] != '1') why = "off (pmstx=0)";
    else if (pms_off) why = "off (HALT): touch PMS";
    else if (!me_ok) why = "off: no call sign";
    else if (wl_on || (role == 0 && ax25_busy(&D->L))) why = "waits: link in use";
    else if (icap_radio_state(&rs) != 0 || rs.mode != 0x71) why = "TX off: not FM-D";
    else { int g = tx_gate_now(); if (g > 0) why = tg_why(g); }
    if (!why && role == 0) pms_take();                            /* the link becomes the mailbox's            */
    if (role == 1) pms_arm(&D->P, !why);                       /* role 0: the link is LINK's, the mailbox has none */
    char nw[40]; if (why) { char *p = ps(nw, why[0] == 'o' || why[0] == 'w' || why[0] == 'T' ? "" : "TX off: "); pn(p, why, 30); }
    else { char *p = ps(nw, PMSB ? "caller " : "answering "); ps(p, PMSB ? D->P.peer : D->P.name); }
    if (!seq(nw, pms_why)) { scpy(pms_why, nw, sizeof pms_why); dirty = 1; }
}
static void link_apply_cfg(void)
{
    D->L.t1_ms = (uint32_t)num(v_t1) * 1000u; D->L.n2 = num(v_n2); D->L.paclen = num(v_paclen); D->L.k = num(v_maxf);
    if (role == 1 && !ax25_busy(&D->L)) pms_config(&D->P, (uint32_t)num(v_t1) * 1000u, num(v_n2), num(v_paclen), num(v_maxf));
}
static void link_go(void)
{
    if (!me_ok) { term_line("*** set your call sign (BICAT.CFG mycall=) first"); return; }
    if (PMSB) { term_line("*** the mailbox has a caller: wait"); return; }
    if (ax25_busy(&D->L)) { ax25_disconnect(&D->L, now()); term_line("*** disconnecting"); return; }
    if (role == 1) { ax25_link_init(&D->L, &ME, link_data, link_event, 0); role = 0; }   /* the link is LINK's again */
    link_apply_cfg();
    if (ax25_connect(&D->L, v_bbs, v_path, now()) < 0) { term_line("*** not a valid call or path"); return; }
    char t[60]; char *p = ps(t, "*** connecting to "); p = ps(p, v_bbs); if (v_path[0]) { p = ps(p, " via "); pn(p, v_path, 30); }
    term_line(t); cfg_save();
}
static void link_send_line(void)
{
    if (role != 0 || (D->L.state != AXS_CONN && D->L.state != AXS_RECOV)) { term_line("*** not connected"); return; }
    D->tin[D->tinn++] = '\r';
    int k = ax25_send(&D->L, (const uint8_t *)D->tin, D->tinn);
    D->tin[D->tinn - 1] = 0; char t[TERMW + 2] = "> "; pn(t + 2, D->tin, TERMW - 3); term_line(t);
    if (k < D->tinn) term_line("*** send queue full: line cut");
    D->tinn = 0; D->tin[0] = 0;
}
static void link_save(void)                                     /* the session text into the inbox */
{
    char *m = (char *)D->view, date[20], mid[13], subj[40], peer[12]; int bl = 0;
    static char body[3000];
    for (int i = 0; i < D->nterm && bl < (int)sizeof body - TERMW - 2; i++) { const char *l = D->term[i]; while (*l) body[bl++] = *l++; body[bl++] = '\r'; body[bl++] = '\n'; }
    ax25_fmt(peer, &D->L.peer); ps(ps(subj, "Link session with "), peer[0] ? peer : v_bbs); utc_date(date); new_mid(mid);
    int n = b2f_msg_build(m, VIEWMAX, mid, date, peer[0] ? peer : v_bbs, mycall, subj, mycall, body, bl);
    int id = n > 0 ? ms_add(&D->ms, 'I', MS_PKT | MS_READ, (uint8_t *)m, (uint32_t)n) : -1;
    scpy(status, id > 0 ? "session saved to the inbox" : "not saved (card or mailbox full)", sizeof status); D->viewid = 0;
}

/* ---------------------------------------------------------------- Winlink */
static int n_open(const char *h, uint32_t p, uint32_t f, uint32_t t) { return icap_net_open(h, p, f, t); }
static int n_send(int h, const void *b, uint32_t n, uint32_t t) { return icap_net_send(h, b, n, t); }
static int n_recv(int h, void *b, uint32_t n, uint32_t t) { return icap_net_recv(h, b, n, t); }
static int n_close(int h) { return icap_net_close(h); }
static const struct wl_net NET = { n_open, n_send, n_recv, n_close };
static void wl_go(void)
{
    if (wl_on) { wl_abort(&D->wl); return; }
    if (!me_ok) { wlog_line(0, "set your call sign (BICAT.CFG mycall=) first"); return; }
    if (ax25_busy(&D->L)) { wlog_line(0, "disconnect the packet link first"); return; }
    D->nwlog = 0;
    char hp[48], *p = ps(hp, v_host); *p++ = ':'; ps(p, v_port);
    /* the real CMS asks for secure login, which this build cannot answer (D13): do not bother it */
    int real = 0; { const char *a = v_host; char low[40]; int i = 0; for (; a[i] && i < 39; i++) low[i] = (char)(a[i] >= 'A' && a[i] <= 'Z' ? a[i] + 32 : a[i]); low[i] = 0;
        const char *w = "winlink.org"; int n = slen(low), m = slen(w); real = n >= m && seq(low + n - m, w); }
    if (real) { wlog_line(0, "Winlink's servers need secure login, which this"); wlog_line(0, "build cannot answer yet (owner decision D13)."); wlog_line(0, "Nothing was sent."); return; }
    D->wl.log = wlog_line; D->wl.pr = 0;
    wl_on = 1;                                                      /* the receiver's memory is the session's now */
    if (wl_start(&D->wl, &D->ms, &NET, mycall, hp, D->u.w.cbuf, CMAX, D->u.w.ubuf, UMAX, &D->u.w.lz, now()) < 0) { wl_on = 0; modem_start(); }
    dirty = 1;
}
static void wl_service(void)
{
    if (!wl_on) return;
    if (!wl_step(&D->wl, now(), 30)) {
        wl_on = 0; modem_start();
        char t[64], *p = ps(t, D->wl.result == 0 ? "Winlink: done, " : "Winlink: stopped, ");
        p = pu(p, (uint32_t)D->wl.s.rx_ok); p = ps(p, " in, "); p = pu(p, (uint32_t)D->wl.s.tx_ok); ps(p, " out");
        wlog_line(0, t); icap_decode_out(t); scpy(status, t, sizeof status);
    }
    dirty = 1;
}

/* ---------------------------------------------------------------- drawing */
#define C_BG   GFX_ARGB(0xff, 0x08, 0x0c, 0x10)
#define C_BAR  GFX_ARGB(0xff, 0x20, 0x28, 0x30)
#define C_ACC  GFX_ARGB(0xff, 0xff, 0x66, 0x00)
#define C_ACC2 GFX_ARGB(0xff, 0x00, 0xbb, 0xff)
#define C_TXT  GFX_ARGB(0xff, 0xee, 0xee, 0xee)
#define C_DIM  GFX_ARGB(0xff, 0x90, 0x98, 0xa0)
#define C_BTN  GFX_ARGB(0xff, 0x34, 0x3c, 0x48)
#define C_SEL  GFX_ARGB(0xff, 0x50, 0x40, 0x20)
static void btn(int x, int y, int w, int h, const char *t, int on)
{
    gfx_fill(&S, x + 1, y + 1, w - 2, h - 2, on ? C_SEL : C_BTN); gfx_frame(&S, x + 1, y + 1, w - 2, h - 2, on ? C_ACC : C_DIM);
    gfx_text(&S, x + (w - gfx_text_w(t, GFX_FONT_S)) / 2, y + (h - 16) / 2, t, GFX_FONT_S, C_TXT);
}
static void text_cut(int x, int y, const char *t, int maxw, gfx_px c)
{
    char b[80]; int n = 0; while (t[n] && n < 79 && (n + 1) * 8 <= maxw) { b[n] = t[n]; n++; } b[n] = 0;
    gfx_text(&S, x, y, b, GFX_FONT_S, c);
}
static int list_ids[MS_MAX]; static int nlist;
static void build_list(void)
{
    nlist = 0;
    for (int i = D->ms.n - 1; i >= 0; i--) if (D->ms.e[i].folder == folder && !(D->ms.e[i].flags & MS_DEL)) list_ids[nlist++] = D->ms.e[i].id;
}
static void draw_title(void)
{
    gfx_fill(&S, 0, 0, W, 22, C_BAR); gfx_hline(&S, 0, 21, W, C_ACC);
    char t[80], *p = ps(t, "MAIL "); p = ps(p, mycall[0] ? mycall : "(no call)");
    gfx_text(&S, 6, 3, t, GFX_FONT_S, C_ACC);
    int un = ms_count(&D->ms, 'I', 1); p = t; *p = 0;
    if (un) { p = ps(p, "BELL "); p = pu(p, (uint32_t)un); p = ps(p, " new  "); }
    if (tx_now) p = ps(p, "TX - touch to stop  "); else if (PMSB) { p = ps(p, "PMS "); p = ps(p, D->P.peer); p = ps(p, "  "); }
    else if (wl_on) p = ps(p, "WINLINK  "); else if (ax25_busy(&D->L)) p = ps(p, D->L.state == AXS_CONN ? "LINKED  " : "LINK...  ");
    else if (bm_dcd(&D->u.m)) p = ps(p, "DCD  ");
    if (KS.on) { p = mk_status(&KS, p); p = ps(p, "  "); }
    if (v_hf[0] == '1') p = ps(p, "HF 300  ");
    p = pu(p, heard); ps(p, " heard");
    gfx_text(&S, W - 6 - gfx_text_w(t, GFX_FONT_S), 3, t, GFX_FONT_S, un ? C_ACC2 : C_DIM);
    for (int i = 0; i < 5; i++) btn(i * 96, 22, 96, 28, TABN[i], i == tab);
}
static void draw_monitor(void)
{
    int rows = (H - TOP - 20) / 16, n = D->nmon, first = n - rows - scroll; if (first < 0) first = 0;
    for (int r = 0, i = first; r < rows && i < n; r++, i++)
        text_cut(4, TOP + 2 + r * 16, D->mon[i], W - 8, D->monk[i] >= 9 ? C_ACC2 : D->monk[i] ? C_ACC : C_TXT);
    if (!n) gfx_text(&S, 8, TOP + 40, v_hf[0] == '1' ? "Tune an HF packet frequency (USB-D, 300 Bd: 10.1476 MHz) and wait."
                                                    : "Tune a packet frequency (FM-D, 1200 Bd) and wait.", GFX_FONT_S, C_DIM);
}
static void draw_reader(void)
{
    btn(0, TOP, 80, 28, "BACK", 0); btn(80, TOP, 80, 28, "UP", 0); btn(160, TOP, 80, 28, "DOWN", 0); btn(240, TOP, 80, 28, "DELETE", 0);
    if (folder == 'O') btn(320, TOP, 80, 28, "TO SENT", 0);
    int y = TOP + 32, line = 0; const char *v = (const char *)D->view; int i = 0;
    while (i < D->viewn && y < H - 18) {                           /* wrap at 59 characters, CR LF lines      */
        char l[60]; int k = 0;
        while (i < D->viewn && v[i] != '\r' && v[i] != '\n' && k < 59) l[k++] = v[i++];
        l[k] = 0; if (i < D->viewn && v[i] == '\r') i++; if (i < D->viewn && v[i] == '\n') i++;
        if (line++ >= D->vscroll) { gfx_text(&S, 4, y, l, GFX_FONT_S, C_TXT); y += 16; }
    }
}
static void draw_inbox(void)
{
    if (D->viewid) { draw_reader(); return; }
    btn(0, TOP, 80, 28, "IN", folder == 'I'); btn(80, TOP, 80, 28, "OUT", folder == 'O'); btn(160, TOP, 80, 28, "SENT", folder == 'S');
    btn(320, TOP, 160, 28, wl_on ? "STOP WINLINK" : "WINLINK SEND", wl_on);
    if (wl_on || D->nwlog) {                                        /* the session's progress                  */
        for (int i = 0; i < D->nwlog; i++) text_cut(4, TOP + 32 + i * 16, D->wlog[i], W - 8, C_ACC2);
        if (!wl_on) gfx_text(&S, 4, H - 18, "touch a folder to see the mail", GFX_FONT_S, C_DIM);
        return;
    }
    build_list();
    int rows = (H - TOP - 50) / 16;
    if (scroll > nlist - rows) scroll = nlist - rows; if (scroll < 0) scroll = 0;
    for (int r = 0; r < rows && r + scroll < nlist; r++) {
        struct ms_ent *e = ms_get(&D->ms, list_ids[r + scroll]); char t[80], *p = t;
        *p++ = e->flags & MS_READ ? ' ' : '*'; *p++ = e->flags & MS_HEARD ? 'H' : e->flags & MS_PKT ? 'P' : 'W'; *p++ = ' ';
        p = pn(p, e->date, 11); *p++ = ' '; p = pn(p, e->from, 10); while (p < t + 26) *p++ = ' '; pn(p, e->subj, 23);   /* from cut to 10: a space before the subject */
        text_cut(4, TOP + 32 + r * 16, t, W - 8, e->flags & MS_READ ? C_TXT : C_ACC);
    }
    if (!nlist) gfx_text(&S, 8, TOP + 50, folder == 'I' ? "No mail yet." : "Nothing here.", GFX_FONT_S, C_DIM);
    gfx_text(&S, 4, H - 18, "* new  P packet  H heard for you  W Winlink", GFX_FONT_S, C_DIM);
}
static void draw_field(int x, int y, int w, const char *label, const char *v, int on)
{
    gfx_text(&S, x, y + 6, label, GFX_FONT_S, C_DIM);
    int lw = gfx_text_w(label, GFX_FONT_S) + 6;
    gfx_fill(&S, x + lw, y, w - lw, 26, on ? C_SEL : C_BTN); gfx_frame(&S, x + lw, y, w - lw, 26, on ? C_ACC : C_DIM);
    int maxc = (w - lw - 8) / 8, n = slen(v), off = n > maxc - 1 ? n - (maxc - 1) : 0;   /* the end stays in view */
    char t[80]; pn(t, v + off, 79); if (on) { int k = slen(t); t[k] = '_'; t[k + 1] = 0; }
    gfx_text(&S, x + lw + 4, y + 5, t, GFX_FONT_S, C_TXT);
}
static void draw_write(void)
{
    draw_field(0, TOP + 2, 320, "To", D->cto, field == 0); draw_field(0, TOP + 30, 320, "Subj", D->csubj, field == 1);
    btn(320, TOP, 80, 28, "KBD", kbd); btn(400, TOP, 80, 28, "SAVE", 0); btn(320, TOP + 28, 160, 28, "CLEAR", 0);
    int y = TOP + 60; gfx_fill(&S, 0, y, W, H - y - 18, field == 2 ? C_SEL : C_BTN);
    const char *b = D->cbody; int n = D->nbody, lines = 0, i = 0, rows = kbd ? 2 : 8;
    int start = 0; { int k = 0, cnt = 0; for (; k < n; k++) if (b[k] == '\n' || ++cnt == 58) { cnt = 0; lines++; } }
    int skip = lines - rows + 1; if (skip < 0) skip = 0;
    for (int r = 0; i <= n && r < rows + skip; r++) {
        char l[60]; int k = 0; while (i < n && b[i] != '\n' && k < 58) l[k++] = b[i++];
        if (i < n && b[i] == '\n') i++;
        if (r == rows + skip - 1 || i >= n) { if (field == 2) l[k++] = '_'; }
        l[k] = 0; if (r >= skip) gfx_text(&S, 4, y + 2 + (r - skip) * 16, l, GFX_FONT_S, C_TXT);
        if (i >= n) break;
    }
    (void)start;
    gfx_text(&S, 4, H - 18, "Via Winlink (telnet). SAVE puts it in the outbox; INBOX > OUT > WINLINK SEND.", GFX_FONT_S, C_DIM);
    if (kbd) osk_draw(&S, 0, 122, W, 130);
}
static void draw_link(void)
{
    int conn = role == 0 && ax25_busy(&D->L);
    draw_field(0, TOP + 2, 200, "Call", v_bbs, !conn && field == 0); draw_field(200, TOP + 2, 200, "Via", v_path, !conn && field == 1);
    btn(400, TOP, 80, 28, conn ? "DISC" : "CONNECT", conn);
    btn(400, TOP + 28, 80, 28, "KBD", kbd); btn(320, TOP + 28, 80, 28, "SAVE", 0);
    char st[48], *p = ps(st, (const char *const[]){ "disconnected", "connecting", "disconnecting", "connected", "connected (recovery)" }[D->L.state]);
    if (D->L.retries) { p = ps(p, ", retries "); pu(p, D->L.retries); }
    gfx_text(&S, 4, TOP + 34, st, GFX_FONT_S, conn ? C_ACC2 : C_DIM);
    int rows = kbd ? 3 : 8, y0 = TOP + 58, first = D->nterm - rows; if (first < 0) first = 0;
    for (int r = 0, i = first; i < D->nterm && r < rows; r++, i++) gfx_text(&S, 4, y0 + r * 16, D->term[i], GFX_FONT_S, D->term[i][0] == '>' ? C_ACC : D->term[i][0] == '*' ? C_DIM : C_TXT);
    if (tpn) gfx_text(&S, 4, y0 + rows * 16, tpart, GFX_FONT_S, C_TXT);
    int iy = kbd ? 104 + 2 : H - 20;
    draw_field(0, iy - 4, W, ">", D->tin, conn && D->L.state >= AXS_CONN);
    if (kbd) osk_draw(&S, 0, 130, W, 122);
}
static void draw(void)
{
    gfx_fill(&S, 0, 0, W, H, C_BG);
    draw_title();
    if (tab == 0) draw_monitor(); else if (tab == 1) draw_inbox(); else if (tab == 2) draw_write(); else if (tab == 3) draw_link();
    if (tab != 2 && tab != 3 && !(tab == 1 && D->viewid)) { gfx_fill(&S, 0, H - 2, W, 2, C_BAR); }
    if (tab == 0) {                                               /* status, and the mailbox switch          */
        text_cut(4, H - 18, status, 228, C_DIM);
        int on = (role == 1 && D->P.armed) || PMSB;
        text_cut(236, H - 18, pms_why, 160, on ? C_ACC2 : C_DIM);
        btn(400, H - 22, 80, 22, v_pmstx[0] == '1' && !pms_off ? "PMS ON" : "PMS OFF", on);
    }
    bicat_screen_present();
}

/* ---------------------------------------------------------------- typing */
static void type_into(char *b, int *n, int max, int c, int multi)
{
    if (c == 0x08) { if (*n) b[--*n] = 0; return; }
    if (c == 0x0d) { if (multi && *n < max - 1) { b[(*n)++] = '\n'; b[*n] = 0; } return; }
    if (c < ' ' || c > '~' || *n >= max - 1) return;
    b[(*n)++] = (char)c; b[*n] = 0;
}
static void on_char(int c)
{
    if (tab == 2) {
        if (c == 0x09) { field = (field + 1) % 3; return; }
        if (field == 0) type_into(D->cto, &D->nto, sizeof D->cto, c == 0x0d ? 0 : c, 0);
        else if (field == 1) type_into(D->csubj, &D->nsubj, sizeof D->csubj, c == 0x0d ? 0 : c, 0);
        else type_into(D->cbody, &D->nbody, BODYMAX, c, 1);
        if (c == 0x0d && field < 2) field++;
    } else if (tab == 3) {
        if (PMSB) return;                                       /* the mailbox's caller is not the owner's terminal */
        if (ax25_busy(&D->L)) { if (c == 0x0d) link_send_line(); else type_into(D->tin, &D->tinn, TERMW - 1, c, 0); }
        else {
            if (c == 0x09 || c == 0x0d) { field = !field; if (c == 0x0d && !field) link_go(); return; }
            int n = slen(field ? v_path : v_bbs);
            if (c >= 'a' && c <= 'z') c -= 32;
            if (field) type_into(v_path, &n, sizeof v_path, c, 0); else type_into(v_bbs, &n, sizeof v_bbs, c, 0);
        }
    }
}
static void compose_save(void)
{
    if (!D->nto || !D->nbody) { scpy(status, "To and the text are needed", sizeof status); wlog_line(0, "WRITE: To and the text are needed"); return; }
    char mid[13], date[20]; new_mid(mid); utc_date(date);
    char *m = (char *)D->view;
    int n = b2f_msg_build(m, VIEWMAX, mid, date, mycall, D->cto, D->nsubj ? D->csubj : "(no subject)", mycall, D->cbody, D->nbody);
    int id = n > 0 ? ms_add(&D->ms, 'O', MS_READ, (uint8_t *)m, (uint32_t)n) : -1;
    if (id > 0) { D->nto = D->nsubj = D->nbody = 0; D->cto[0] = D->csubj[0] = D->cbody[0] = 0; field = 0; tab = 1; folder = 'O'; D->nwlog = 0; }
    scpy(status, id > 0 ? "saved in the outbox" : n < 0 ? "too long" : "not saved: card or mailbox full", sizeof status);
    D->viewid = 0;
}
static void open_msg(int id)
{
    if (PMSB) { scpy(status, "the mailbox is serving a caller: read it after", sizeof status); return; }   /* it uses the reader's buffer */
    int n = ms_read(&D->ms, id, 0, D->view, VIEWMAX); if (n < 0) return;
    D->viewn = n; D->viewid = id; D->vscroll = 0;
    struct ms_ent *e = ms_get(&D->ms, id); if (e && !(e->flags & MS_READ)) ms_set(&D->ms, id, e->folder, e->flags | MS_READ);
}

/* ---------------------------------------------------------------- the mailbox (pms.h) */
static void pms_log(void *u, const char *l) { (void)u; icap_decode_out(l); dirty = 1; }
static void pms_stamp(void *u, char mid[13], char date[20]) { (void)u; new_mid(mid); utc_date(date); }
static const struct pms_cb PCB = { pms_log, pms_stamp, 0 };
static void pms_take(void)                                      /* the idle link as MYCALL-<pmsssid>, answering */
{
    if (!me_ok || ax25_busy(&D->L)) return;
    struct ax25_addr a = ME; a.ssid = (uint8_t)num(v_pmsssid); a.bit7 = 0;
    pms_init(&D->P, &D->L, (char *)D->view, VIEWMAX, &a, mycall, &D->ms, &PCB);   /* lends the reader's buffer */
    pms_config(&D->P, (uint32_t)num(v_t1) * 1000u, num(v_n2), num(v_paclen), num(v_maxf));
    role = 1; D->viewid = 0;
}
static void pms_setup(void) { if (role == 1 && !ax25_busy(&D->L)) pms_take(); arm_at = 0; }   /* SETUP saved */

/* ---------------------------------------------------------------- SETUP form */
static char f_hint[44] = "Password file MAIL.KEY: missing";
static struct bicat_field F[] = {
    { "PACKET", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Mail SSIDs (empty: all)", v_ssid, 23, BICAT_FK_TEXT, 0, 0 },
    { "Link: BBS / node call", v_bbs, 9, BICAT_FK_TEXT, 0, 0 },
    { "Link: via (digipeaters)", v_path, 39, BICAT_FK_TEXT, 0, 0 },
    { "T1 retry time (s)", v_t1, 2, BICAT_FK_NUM, 0, 0 },
    { "N2 retries", v_n2, 2, BICAT_FK_NUM, 0, 0 },
    { "Packet length", v_paclen, 3, BICAT_FK_NUM, 0, 0 },
    { "Frames per turn (k)", v_maxf, 1, BICAT_FK_NUM, 0, 0 },
    { "TX delay (ms)", v_txd, 4, BICAT_FK_NUM, 0, 0 },
    { "Transmit as", v_fec, 1, BICAT_FK_OPT, 0, "AX.25|FX.25 (16 check)|FX.25 (32 check)|FX.25 (64 check)|IL2P" },
    { "IL2P trailing CRC", v_icrc, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "MAILBOX (ANSWERS, TRANSMITS)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Answer connects (pmstx)", v_pmstx, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "Mailbox SSID (call-SSID)", v_pmsssid, 2, BICAT_FK_NUM, 0, 0 },
    { "Needs tx=1, FM-D, DATA MOD = WLAN", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Modem", v_hf, 1, BICAT_FK_OPT, 0, "1200 Bd (VHF, FM-D)|300 Bd (HF, USB-D)" },
    { "KISS TNC FOR PC PROGRAMS (WI-FI)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "KISS server", v_kiss, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "KISS TCP port", v_kport, 5, BICAT_FK_NUM, 0, 0 },
    { "PC may transmit", v_ktx, 1, BICAT_FK_OPT, 0, "Off|On" },
    { "WINLINK (TELNET)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Server", v_host, 39, BICAT_FK_TEXT, 0, 0 },
    { "Port", v_port, 5, BICAT_FK_NUM, 0, 0 },
    { f_hint, 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Password is never shown; it stays on the card", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Secure login: not in this build (D13)", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "ABOUT", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "MAIL v" VERSION " - mailbox, PMS, Winlink, KISS", 0, 0, BICAT_FK_HEAD, 0, 0 },
    { "Manual: billytech.org/ham/icom/ic705/mail", 0, 0, BICAT_FK_HEAD, 0, 0 },
};
static int settings(void)
{
    key_ok = key_present(); scpy(f_hint, key_ok ? "Password file MAIL.KEY: present" : "Password file MAIL.KEY: missing", sizeof f_hint);
    struct bicat_form f; for (unsigned i = 0; i < sizeof f; i++) ((char *)&f)[i] = 0;
    f.title = "MAIL SETUP"; f.fld = F; f.n = (uint8_t)(sizeof F / sizeof F[0]); f.sel = 1;
    int stop = 0;
    for (;;) {
        int r = bicat_form_poll(&f);
        if (r == BICAT_FORM_SAVE) { cfg_clamp(); f.status = cfg_save() == 0 ? "Saved to MAIL.CFG" : "SD card: not saved"; f.dirty = 0; f.redraw = 1;
            uint16_t mk = 0; mrx_ssids(v_ssid, &mk); D->rx.ssids = mk; link_apply_cfg(); pms_setup();
            if (!wl_on) modem_start();                                  /* hf= may have changed                    */
            kiss_apply(); }
        if (r == BICAT_FORM_EXIT) break;
        if (icap_should_stop()) { stop = 1; break; }
        audio_pump();
        icap_sleep_ms(20);
    }
    tab = 0;
    return stop;
}

/* ---------------------------------------------------------------- touch */
static void touch(int x, int y)
{
    if (y < 22) {
        static const char *const L[] = { "Packet mailbox: mail for your call heard", "on 1200 Bd packet, BBS traffic naming you,",
                                         "connect out to a BBS or node (tx=1).", "PMS: answers MYCALL-SSID (pmstx=1, tx=1,", "FM-D, DATA MOD WLAN). Touch stops TX.",
                                         "Winlink over Wi-Fi (telnet): secure login", "waits for the Winlink team (D13)." };
        about_show(&S, "MAIL", VERSION, "mail", L, 7); return;
    }
    if (y < TOP) { int t = x / 96; if (t == 4) { if (settings()) quit = 1; return; } tab = t; scroll = 0; kbd = 0; field = 0; D->viewid = 0; return; }
    if (tab == 0) {
        if (y >= H - 24 && x >= 400) {                              /* PMS ON / OFF: pmstx in MAIL.CFG          */
            if (v_pmstx[0] == '1' && !pms_off) { scpy(v_pmstx, "0", sizeof v_pmstx); if (PMSB) pms_tx_refused(&D->P, 0); }
            else { scpy(v_pmstx, "1", sizeof v_pmstx); pms_off = 0; }
            cfg_save(); arm_at = now(); pms_arm_check(); return;
        }
        scroll = y < (H + TOP) / 2 ? scroll + 4 : scroll - 4; if (scroll < 0) scroll = 0; return;
    }
    if (tab == 1) {
        if (D->viewid) {
            if (y < TOP + 28) {
                int b = x / 80; struct ms_ent *e = ms_get(&D->ms, D->viewid);
                if (b == 0) D->viewid = 0;
                else if (b == 1) { if (D->vscroll) D->vscroll -= 6; if (D->vscroll < 0) D->vscroll = 0; }
                else if (b == 2) D->vscroll += 6;
                else if (b == 3 && e) { ms_set(&D->ms, e->id, e->folder, e->flags | MS_DEL); D->viewid = 0;
                    if (ms_want_compact(&D->ms)) ms_compact(&D->ms, D->scratch, sizeof D->scratch); }
                else if (b == 4 && e && folder == 'O') { ms_set(&D->ms, e->id, 'S', e->flags); D->viewid = 0; }
            }
            return;
        }
        if (y < TOP + 28) {
            if (x < 240) { folder = "IOS"[x / 80]; scroll = 0; D->nwlog = wl_on ? D->nwlog : 0; }
            else if (x >= 320) wl_go();
            return;
        }
        if (wl_on || D->nwlog) return;
        int r = (y - TOP - 32) / 16; build_list();
        if (r >= 0 && r + scroll < nlist) open_msg(list_ids[r + scroll]);
        return;
    }
    if (tab == 2) {
        if (kbd && y >= 122) { int c = osk_hit(0, 122, W, 130, x, y); if (c) on_char(c); return; }
        if (y < TOP + 28 && x >= 320) { if (x < 400) kbd = !kbd; else compose_save(); return; }
        if (y < TOP + 56 && x >= 320) { D->nto = D->nsubj = D->nbody = 0; D->cto[0] = D->csubj[0] = D->cbody[0] = 0; return; }
        field = y < TOP + 30 ? 0 : y < TOP + 58 ? 1 : 2; return;
    }
    if (tab == 3) {
        if (kbd && y >= 130) { int c = osk_hit(0, 130, W, 122, x, y); if (c) on_char(c); return; }
        if (y < TOP + 28) { if (x >= 400) link_go(); else if (role == 1 || !ax25_busy(&D->L)) field = x >= 200; return; }
        if (y < TOP + 56 && x >= 320) { if (x >= 400) kbd = !kbd; else link_save(); return; }
    }
}

/* LOGS\MAILNEW.TXT: the unread count for the launcher's MAIL tile (written when it changes) */
static int last_unread = -1;
static void unread_note(void)
{
    int un = ms_count(&D->ms, 'I', 1); if (un == last_unread) return;
    char b[12], *p = pu(b, (uint32_t)un); p = ps(p, "\r\n");
    int fd = icap_open("LOGS\\MAILNEW.TXT", ICAP_O_WRITE); if (fd < 0) return;
    if (icap_write(fd, b, (uint32_t)(p - b)) == p - b) last_unread = un;
    icap_close(fd);
}

/* ---------------------------------------------------------------- main */
__attribute__((noinline)) static int mail_main(const struct icap_svc *svc);
__attribute__((target("arm"), optimize("no-optimize-sibling-calls"))) int app_main(const struct icap_svc *svc) { return mail_main(svc); }
__attribute__((noinline)) static int mail_main(const struct icap_svc *svc)
{
    icap_use(svc);
    uint8_t *h = icap_heap(); uint32_t hs = icap_heap_size();
    if (!bicat_present() || !h || hs < sizeof(struct db)) {
        char t[64], *p = ps(t, "MAIL: heap "); p = pu(p, hs / 1024); p = ps(p, " KB, needs "); p = pu(p, (uint32_t)(sizeof(struct db) / 1024 + 1)); ps(p, " KB");
        icap_set_line(0, t); while (!icap_should_stop()) icap_sleep_ms(200); return 1;
    }
    D = (struct db *)h; { uint8_t *z = h; for (unsigned i = 0; i < sizeof *D; i++) z[i] = 0; }
    if (!BICAT_HAS(gfx_tab)) { icap_set_line(0, "MAIL needs B-ICAT API 26: install this release's firmware"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    struct bicat_gfx g;
    if (bicat_screen_open(&g) != 0) { icap_set_line(0, "MAIL: full screen not available (t2exec=1)"); while (!icap_should_stop()) icap_sleep_ms(200); return 1; }
    S.px = g.px; S.w = g.w; S.h = g.h; S.stride = g.stride;
    if (BICAT_HAS(stats)) ST = BICAT__S->stats();
    { int fd = icap_open("@MYCALL", ICAP_O_READ); if (fd >= 0) { int k = icap_read(fd, mycall, sizeof mycall - 1); icap_close(fd); mycall[k > 0 ? k : 0] = 0;
        for (int i = 0; mycall[i]; i++) if (mycall[i] == '\r' || mycall[i] == '\n' || mycall[i] == ' ') mycall[i] = 0; } }
    me_ok = mycall[0] && !seq(mycall, "N0CALL") && ax25_call(&ME, mycall);
    if (!me_ok && mycall[0]) scpy(status, "call sign not valid for AX.25 (1-6 letters/digits, -SSID)", sizeof status);
    if (!mycall[0]) scpy(status, "no call sign: set BICAT.CFG mycall=", sizeof status);
    cfg_load(); key_ok = key_present();
    uint16_t mk = 0; mrx_ssids(v_ssid, &mk); mrx_init(&D->rx, &ME, mk);
    ax25_link_init(&D->L, &ME, link_data, link_event, 0);
    rnd_s ^= now() * 2654435761u;
    if (ms_open(&D->ms, &IO, D->scratch, sizeof D->scratch) < 0) scpy(status, "mail store: card error (LOGS folder?)", sizeof status);
    pms_setup(); link_apply_cfg();
    int rate = bicat_audio_set_rate(8000); if (rate <= 0) rate = icap_audio_rate(); if (rate <= 0) rate = 8000;
    g_rate = rate; modem_start();
    kiss_apply();
    draw();
    struct bicat_input e; uint32_t last_draw = now();
    while (!quit && !icap_should_stop()) {
        while (bicat_input_get(&e)) {
            if (e.type == BICAT_IN_CHAR) { if (e.code == 0x1b) { if (D->viewid) D->viewid = 0; else if (kbd) kbd = 0; else quit = 1; } else on_char((int)e.code); dirty = 1; }
            else if (e.type == BICAT_IN_KEY && !(e.flags & BICAT_INF_HOLD)) {
                if (e.code == BICAT_KEYC_EXIT) { if (D->viewid) D->viewid = 0; else if (kbd) kbd = 0; else quit = 1; }
                else if (e.code == BICAT_KEYC_LEFT) { tab = (tab + 3) % 4; D->viewid = 0; kbd = 0; }
                else if (e.code == BICAT_KEYC_RIGHT) { tab = (tab + 1) % 4; D->viewid = 0; kbd = 0; }
                else if (e.code == BICAT_KEYC_UP) { if (D->viewid) { if (D->vscroll) D->vscroll--; } else scroll++; }
                else if (e.code == BICAT_KEYC_DOWN) { if (D->viewid) D->vscroll++; else if (scroll) scroll--; }
                dirty = 1;
            } else if (e.type == BICAT_IN_TOUCH_DOWN && (e.flags & BICAT_INF_GRAB)) { touch(e.x, e.y - SCR_Y); dirty = 1; }
        }
        audio_pump();
        wl_service();
        if (!wl_on) { pms_arm_check(); link_service(); }
        mk_service(&KS);                                            /* KISS: listen, accept, read, write        */
        if (!wl_on) kiss_tx_service();
        if (PMSB && D->viewid) D->viewid = 0;                     /* a caller: the reader's buffer is the mailbox's */
        if (ax25_busy(&D->L) != wl_was) { wl_was = ax25_busy(&D->L); dirty = 1; }
        uint32_t t = now();
        if ((dirty && t - last_draw >= 150) || t - last_draw >= 1000) { draw(); dirty = 0; last_draw = t; if (!wl_on) unread_note(); }
        if (!wl_on) icap_sleep_ms(10);
    }
    mk_stop(&KS);
    if (wl_on) wl_abort(&D->wl);
    if (role == 0 && ax25_busy(&D->L)) ax25__down(&D->L, AXE_DISCONNECTED);
    if (PMSB) pms_tx_refused(&D->P, 0);                              /* MAIL ends: the caller's TNC times out  */
    unread_note();
    bicat_screen_close();
    return 0;
}
