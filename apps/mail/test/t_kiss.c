/* t_kiss - host test of KISS framing (apps/common/kiss.h) and MAIL's KISS TNC service (apps/mail/mailkiss.h) with a
 * scripted network (listen / accept / recv / send / close as B-ICAT's API 34 server socket answers them):
 *   framing  escapes, random frames round trip byte by byte and in random pieces, noise before the first FEND,
 *            overrun, a bad escape, parameter commands, other ports, "return"
 *   service  listen errors (NOSYS: never again; NONET: again after 5 s), accept, heard frames out as KISS, a frame
 *            from the PC queued only with kisstx=1 and a valid AX.25 address field, the queue's limit, a closed
 *            connection and the next client, a PC that does not read (newest frames dropped)
 *   e2e      a frame from the PC through MAIL's transmit path (BEAST's modulator, plain / FX.25 / IL2P via mfec_tx) into
 *            BEAST's receiver with MAIL's hook, at 1200 Bd and HF 300 Bd, back to the PC: the same bytes
 * N0 calls only.  gcc -O2 -I../../common t_kiss.c -lm -o t_kiss && ./t_kiss
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BM_MINFRAME 17
#include "../mailfec.h"
#include "../../beast/afsk1200.h"
#include "../../beast/aprs_tx.h"
#include "../mailfec.h"
#include "../mailkiss.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static uint32_t rs_ = 7;
static uint32_t rnd(void) { rs_ ^= rs_ << 13; rs_ ^= rs_ >> 17; rs_ ^= rs_ << 5; return rs_; }

/* ---------------------------------------------------------------- a scripted network */
static uint32_t T; static int l_ret = 2, a_ret = MK_E_TIMEOUT, nlisten, nclose;
static uint8_t inq[8192]; static int inh, inn, closed_peer;            /* bytes the PC sends                         */
static uint8_t outb[65536]; static int outn, send_lim = 1 << 30;         /* bytes MAIL sends                           */
static int f_listen(uint32_t p) { (void)p; nlisten++; return l_ret; }
static int f_accept(int lh) { (void)lh; int a = a_ret; if (a >= 0) a_ret = MK_E_TIMEOUT; return a; }
static int f_send(int h, const void *b, uint32_t n) { (void)h; int k = (int)n < send_lim ? (int)n : send_lim; if (k <= 0) return MK_E_TIMEOUT; memcpy(outb + outn, b, (size_t)k); outn += k; return k; }
static int f_recv(int h, void *b, uint32_t n) { (void)h; if (inh == inn) return closed_peer ? 0 : MK_E_TIMEOUT; int k = inn - inh < (int)n ? inn - inh : (int)n; k = k > 1 ? 1 + (int)(rnd() % (uint32_t)k) : k; memcpy(b, inq + inh, (size_t)k); inh += k; return k; }
static int f_close(int h) { (void)h; nclose++; return 0; }
static uint32_t f_now(void) { return T; }
static const struct mk_net NET = { f_listen, f_accept, f_send, f_recv, f_close, f_now };
static void pc_send(const uint8_t *b, int n) { memcpy(inq + inn, b, (size_t)n); inn += n; }

/* an AX.25 UI frame N0ABC>APZBST,WIDE2-1 with text */
static int ui(uint8_t *f, const char *src, const char *txt) { return tx_frame(f, KISS_MAXF, src, "APZBST", "WIDE2-1", (const uint8_t *)txt, (int)strlen(txt)); }

/* ---------------------------------------------------------------- e2e: PC -> TX path -> RX -> PC */
static uint8_t got[KISS_MAXF]; static int gotn, gotc;
static void rx_cb(void *u, const uint8_t *f, int n, int s, int fx) { (void)u; (void)s; (void)fx; if (n <= KISS_MAXF) { memcpy(got, f, (size_t)n); gotn = n; } gotc++; }
static float audio[8000 * 40]; static int an;
static void aout(void *u, int16_t v) { (void)u; if (an < (int)(sizeof audio / sizeof audio[0])) audio[an++] = v; }

int main(void)
{
    /* ---- framing */
    { uint8_t f[] = { 0x01, KISS_FEND, 0x02, KISS_FESC, 0x03 }, o[32];
      int n = kiss_encode(o, sizeof o, 0x00, f, 5);
      uint8_t want[] = { KISS_FEND, 0x00, 0x01, KISS_FESC, KISS_TFEND, 0x02, KISS_FESC, KISS_TFESC, 0x03, KISS_FEND };
      CHECK(n == (int)sizeof want && !memcmp(o, want, sizeof want), "escapes (n=%d)", n);
      CHECK(kiss_encode(o, 9, 0x00, f, 5) < 0, "too small out refused"); }
    for (int t = 0; t < 2000; t++) {
        uint8_t f[KISS_MAXF], o[2 * KISS_MAXF + 3]; int n = 1 + (int)(rnd() % KISS_MAXF);
        for (int i = 0; i < n; i++) f[i] = (uint8_t)(rnd() % 4 == 0 ? (rnd() & 1 ? KISS_FEND : KISS_FESC) : rnd());
        int m = kiss_encode(o, sizeof o, 0x00, f, n); struct kiss_dec d; kiss_dec_init(&d);
        kiss_feed(&d, 0x55); kiss_feed(&d, 0x66);                    /* noise before the first FEND is ignored */
        int r = 0; for (int i = 0; i < m; i++) { int x = kiss_feed(&d, o[i]); if (x) r = x; }
        CHECK(r == n + 1 && d.buf[0] == 0 && !memcmp(d.buf + 1, f, (size_t)n), "round trip %d (got %d)", n, r);
    }
    { struct kiss_dec d; kiss_dec_init(&d); kiss_feed(&d, KISS_FEND);
      for (int i = 0; i < KISS_MAXF + 20; i++) kiss_feed(&d, 0x41);
      CHECK(kiss_feed(&d, KISS_FEND) == 0 && d.overrun == 1, "overrun dropped");
      kiss_feed(&d, 0x00); kiss_feed(&d, 0x41); CHECK(kiss_feed(&d, KISS_FEND) == 2, "next frame after an overrun");
      kiss_feed(&d, 0x00); kiss_feed(&d, KISS_FESC); kiss_feed(&d, 0x42); CHECK(kiss_feed(&d, KISS_FEND) == 2 && d.buf[1] == 0x42 && d.badesc == 1, "bad escape kept, counted");
      CHECK(kiss_feed(&d, KISS_FEND) == 0, "empty frame (FEND FEND) ignored"); }
    { struct kiss_par k; kiss_par_default(&k, 300); const uint8_t *dp = 0;
      uint8_t c1[] = { 0x01, 50 }, c2[] = { 0x02, 127 }, c3[] = { 0x03, 20 }, c4[] = { 0x04, 3 }, c5[] = { 0x05, 1 }, c6[] = { 0x06, 9 }, cf[] = { 0xFF }, p1[] = { 0x10, 1, 2 }, d0[] = { 0x00 }, d1[] = { 0x00, 7, 8 };
      kiss_take(&k, c1, 2, &dp); kiss_take(&k, c2, 2, &dp); kiss_take(&k, c3, 2, &dp); kiss_take(&k, c4, 2, &dp); kiss_take(&k, c5, 2, &dp);
      CHECK(k.txdelay_ms == 500 && k.p == 127 && k.slot_ms == 200 && k.txtail_ms == 30 && k.fulldup == 1, "parameters");
      CHECK(kiss_take(&k, c6, 2, &dp) == 0 && kiss_take(&k, cf, 1, &dp) == 0 && kiss_take(&k, p1, 3, &dp) == 0, "SetHardware, return, port 1 ignored");
      CHECK(kiss_take(&k, d0, 1, &dp) == -1, "empty data frame");
      CHECK(kiss_take(&k, d1, 3, &dp) == 2 && dp == d1 + 1, "data frame"); }
    { uint8_t f[KISS_MAXF]; int n = ui(f, "N0ABC", "hello");
      CHECK(kiss_ax25_ok(f, n), "UI frame ok"); f[3] = 0x41 << 1 | 1; CHECK(!kiss_ax25_ok(f, n), "end bit inside a call refused");
      n = ui(f, "N0ABC", "x"); f[1] = 0x01 << 1; CHECK(!kiss_ax25_ok(f, n), "control character in a call refused");
      CHECK(!kiss_ax25_ok(f, 10), "short frame refused"); }

    /* ---- the service */
    static struct mailkiss K;
    mk_stop(&K); CHECK(nclose == 0, "stop before init: no close");
    l_ret = MK_E_NOSYS; mk_init(&K, &NET, 8001, 1, 1, 300); T = 1000; mk_service(&K); T += 60000; mk_service(&K);
    { char s[48]; mk_status(&K, s); CHECK(nlisten == 1 && !strcmp(s, "KISS: needs B-ICAT API 34"), "NOSYS: one try (%d), status '%s'", nlisten, s); }
    nlisten = 0; l_ret = MK_E_NONET; mk_init(&K, &NET, 8001, 1, 1, 300); T = 1000; mk_service(&K); T += 1000; mk_service(&K); T += 4100; mk_service(&K);
    CHECK(nlisten == 2, "NONET: again after 5 s (%d tries)", nlisten);
    nlisten = 0; l_ret = 2; mk_init(&K, &NET, 18001, 1, 0, 300); T = 1000; mk_service(&K);
    { char s[48]; mk_status(&K, s); CHECK(K.lh == 2 && !strcmp(s, "KISS 18001 waiting"), "listening, status '%s'", s); }
    { uint8_t f[KISS_MAXF]; int n = ui(f, "N0ABC", "before"); mk_heard(&K, f, n); CHECK(K.to_pc == 0, "no client: nothing kept"); }
    a_ret = 0; mk_service(&K); CHECK(K.ch == 0 && K.clients == 1, "client accepted");
    { char s[48]; mk_status(&K, s); CHECK(!strcmp(s, "KISS 18001 PC (RX only)"), "status '%s'", s); }
    /* heard frames out */
    uint8_t f1[KISS_MAXF], k1[2 * KISS_MAXF + 3]; int n1 = ui(f1, "N0ABC", "test \xC0 \xDB end"), m1 = kiss_encode(k1, sizeof k1, 0, f1, n1);
    outn = 0; mk_heard(&K, f1, n1); mk_service(&K);
    CHECK(outn == m1 && !memcmp(outb, k1, (size_t)m1), "heard frame as KISS (%d of %d bytes)", outn, m1);
    /* a frame from the PC with kisstx=0: dropped */
    pc_send(k1, m1); for (int i = 0; i < 60; i++) mk_service(&K);
    { const uint8_t *q; CHECK(mk_peek(&K, &q) == 0 && K.from_pc == 1 && K.dropped == 1, "kisstx=0: dropped (from %u dropped %u)", K.from_pc, K.dropped); }
    /* kisstx=1 */
    K.txok = 1; pc_send(k1, m1); for (int i = 0; i < 60; i++) mk_service(&K);
    { const uint8_t *q; int n = mk_peek(&K, &q); CHECK(n == n1 && !memcmp(q, f1, (size_t)n1), "kisstx=1: queued (%d)", n); mk_pop(&K); CHECK(K.qn == 0 && K.sent == 1, "popped"); }
    /* not AX.25: dropped; the queue's limit */
    { uint8_t junk[] = { KISS_FEND, 0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, KISS_FEND }; uint32_t d0 = K.dropped; pc_send(junk, sizeof junk);
      for (int i = 0; i < 60; i++) mk_service(&K); CHECK(K.qn == 0 && K.dropped == d0 + 1, "junk frame dropped"); }
    { uint32_t d0 = K.dropped; for (int i = 0; i < MK_NQ + 2; i++) pc_send(k1, m1); for (int i = 0; i < 400; i++) mk_service(&K);
      CHECK(K.qn == MK_NQ && K.dropped == d0 + 2, "queue holds %d, %u dropped", K.qn, K.dropped - d0); while (K.qn) mk_pop(&K); }
    /* a PC that does not read: the out buffer fills, the newest frames are dropped, the older ones stay in order */
    { send_lim = 0; outn = 0; uint32_t d0 = K.dropped; for (int i = 0; i < 80; i++) { mk_heard(&K, f1, n1); mk_service(&K); }
      CHECK(K.dropped > d0 && K.no <= MK_OUT, "slow PC: %u dropped, %d bytes waiting", K.dropped - d0, K.no);
      send_lim = 1 << 30; mk_service(&K); CHECK(K.no == 0 && outn % m1 == 0 && !memcmp(outb, k1, (size_t)m1), "flushed whole frames (%d B)", outn); }
    /* the PC closes: the next one is taken */
    closed_peer = 1; mk_service(&K); CHECK(K.ch == -1, "closed connection dropped"); closed_peer = 0;
    a_ret = 1; mk_service(&K); CHECK(K.ch == 1 && K.clients == 2, "second client");
    mk_stop(&K); CHECK(K.ch == -1 && K.lh == -1, "stop closes both");

    /* ---- e2e: the PC's frame through the transmit path and the receiver, back as KISS, 1200 Bd and 300 Bd */
    for (int hf = 0; hf < 2; hf++) for (int fec = 0; fec <= 4; fec += 2) {
        if (hf && fec) continue;                                     /* HF: plain AX.25 (FX.25 / IL2P are VHF here) */
        uint8_t f[KISS_MAXF]; char txt[80]; snprintf(txt, sizeof txt, "!3330.00N/08454.00W-KISS e2e hf=%d fec=%d", hf, fec);
        int n = ui(f, "N0TNC", txt); uint8_t k[2 * KISS_MAXF + 3]; int m = kiss_encode(k, sizeof k, 0, f, n);
        mk_init(&K, &NET, 8001, 1, 1, 300); l_ret = 2; a_ret = 0; inh = inn = 0; T = 0; mk_service(&K); mk_service(&K);
        pc_send(k, m); for (int i = 0; i < 200; i++) mk_service(&K);
        const uint8_t *q; int qn = mk_peek(&K, &q); CHECK(qn == n, "e2e queued");
        tx_set_hf(hf); struct tx_mod tm; tx_mod_init(&tm, 8000, 14000); an = 0;
        for (int i = 0; i < 2000; i++) aout(0, 0);
        mfec_tx(&tm, q, qn, fec, 0, K.par.txdelay_ms, aout, 0); mk_pop(&K);
        for (int i = 0; i < 4000; i++) aout(0, 0);
        struct bm_cfg c = hf ? bm_cfg_hf300() : bm_cfg_default(); static struct bm_modem dm; bm_init_cfg(&dm, 8000, rx_cb, 0, &c); mfec_init(0);
        gotc = 0; gotn = 0;
        for (int i = 0; i < an; i++) bm_sample(&dm, audio[i] / 32768.0f + 0.02f * ((float)(rnd() % 2001) / 1000.0f - 1.0f));
        CHECK(gotc >= 1 && gotn == n && !memcmp(got, f, (size_t)n), "e2e hf=%d fec=%d: received %d frames, len %d of %d", hf, fec, gotc, gotn, n);
        outn = 0; mk_heard(&K, got, gotn); mk_service(&K);
        CHECK(outn == m && !memcmp(outb, k, (size_t)m), "e2e hf=%d fec=%d: back to the PC byte for byte", hf, fec);
    }
    printf("t_kiss: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
