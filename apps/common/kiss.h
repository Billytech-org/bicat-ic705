/* kiss.h - KISS TNC framing (host <-> TNC byte stream): encoder, incremental decoder, and a small KISS TNC core that
 * MAIL.APP serves over TCP (apps/mail/mailkiss.h). Header-only, freestanding (no libc, no malloc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm source: M. Chepponis K3MC, P. Karn KA9Q, "The KISS TNC: A simple Host-to-TNC communications protocol"
 * (ARRL 6th Computer Networking Conference, 1987): FEND 0xC0 frames, FESC 0xDB with TFEND 0xDC / TFESC 0xDD, the type
 * byte (high nibble: port, low nibble: command), commands 0 data, 1 TXDELAY (10 ms units), 2 P (persistence,
 * p = (P + 1) / 256), 3 SlotTime (10 ms units), 4 TXtail, 5 FullDuplex, 6 SetHardware, 0xFF return; frames carry no
 * FCS (the TNC adds and checks it). KISS over TCP as Dire Wolf / AGW-style clients use it: the same byte stream on a
 * TCP connection (port 8001 by convention). Written from that description; no other implementation consulted. */
#ifndef KISS_H
#define KISS_H
#include <stdint.h>

#define KISS_FEND  0xC0
#define KISS_FESC  0xDB
#define KISS_TFEND 0xDC
#define KISS_TFESC 0xDD
#define KISS_MAXF  340                   /* largest AX.25 frame taken (7 x 10 addresses + 2 + 256 info), no FCS     */

/* one frame as KISS bytes: FEND type data FEND (data escaped). Returns the length, or -1 if out is too small
 * (2 n + 3 bytes always suffice) */
static int kiss_encode(uint8_t *out, int max, uint8_t type, const uint8_t *f, int n)
{
    int k = 0;
    if (max < 3) return -1;
    out[k++] = KISS_FEND; out[k++] = type;
    for (int i = 0; i < n; i++) {
        uint8_t c = f[i];
        if (c == KISS_FEND || c == KISS_FESC) { if (k + 3 > max) return -1; out[k++] = KISS_FESC; out[k++] = c == KISS_FEND ? KISS_TFEND : KISS_TFESC; }
        else { if (k + 2 > max) return -1; out[k++] = c; }
    }
    out[k++] = KISS_FEND;
    return k;
}

/* incremental decoder: kiss_feed returns the frame length (type byte + data, in d->buf) when a FEND ends a non-empty
 * frame, else 0. A frame longer than the buffer is dropped up to the next FEND (counted in d->overrun). */
struct kiss_dec { uint8_t buf[KISS_MAXF + 1]; int n; uint8_t esc, drop, in; uint32_t frames, overrun, badesc; };
static void kiss_dec_init(struct kiss_dec *d) { d->n = 0; d->esc = 0; d->drop = 0; d->in = 0; d->frames = d->overrun = d->badesc = 0; }
static int kiss_feed(struct kiss_dec *d, uint8_t c)
{
    if (c == KISS_FEND) {
        int n = d->drop ? 0 : d->n;
        d->n = 0; d->esc = 0; d->drop = 0; d->in = 1;
        if (n) d->frames++;
        return n;
    }
    if (!d->in) return 0;                                       /* bytes before the first FEND: line noise        */
    if (d->esc) {
        d->esc = 0;
        if (c == KISS_TFEND) c = KISS_FEND;
        else if (c == KISS_TFESC) c = KISS_FESC;
        else d->badesc++;                                       /* spec: an error, the byte is kept as it is      */
    } else if (c == KISS_FESC) { d->esc = 1; return 0; }
    if (d->drop) return 0;
    if (d->n >= (int)sizeof d->buf) { d->drop = 1; d->overrun++; return 0; }
    d->buf[d->n++] = c;
    return 0;
}

/* ---------------------------------------------------------------- the TNC side's parameters */
struct kiss_par { uint16_t txdelay_ms; uint8_t p; uint16_t slot_ms; uint16_t txtail_ms; uint8_t fulldup; };
static void kiss_par_default(struct kiss_par *k, uint16_t txdelay_ms) { k->txdelay_ms = txdelay_ms; k->p = 63; k->slot_ms = 100; k->txtail_ms = 0; k->fulldup = 0; }
/* one decoded frame (type + data, n bytes): a data frame for port 0 returns its length and *data; a parameter
 * command updates k and returns 0; another port, 0xFF (return) and SetHardware return 0; -1 for an empty data frame */
static int kiss_take(struct kiss_par *k, const uint8_t *b, int n, const uint8_t **data)
{
    if (n < 1) return 0;
    uint8_t t = b[0];
    if (t == 0xFF) return 0;                                    /* "return": leave KISS mode - nothing to leave    */
    if (t >> 4) return 0;                                       /* one port only: port 0                          */
    int v = n > 1 ? b[1] : -1;
    switch (t & 15) {
    case 0: if (n < 2) return -1; *data = b + 1; return n - 1;
    case 1: if (v >= 0) k->txdelay_ms = (uint16_t)(v * 10); return 0;
    case 2: if (v >= 0) k->p = (uint8_t)v; return 0;
    case 3: if (v >= 0) k->slot_ms = (uint16_t)(v * 10); return 0;
    case 4: if (v >= 0) k->txtail_ms = (uint16_t)(v * 10); return 0;
    case 5: if (v >= 0) k->fulldup = v != 0; return 0;
    default: return 0;                                          /* 6 SetHardware and unknown commands: ignored    */
    }
}

/* a plausible AX.25 frame from the PC: at least destination + source + control, address field ends (bit 0) within
 * 10 addresses, address characters printable shifted ASCII. 1 = send it */
static int kiss_ax25_ok(const uint8_t *f, int n)
{
    if (n < 15 || n > KISS_MAXF) return 0;
    int na = 0;
    for (;;) {
        if ((na + 1) * 7 > n - 1) return 0;
        const uint8_t *a = f + na * 7;
        for (int i = 0; i < 6; i++) { uint8_t c = (uint8_t)(a[i] >> 1); if (a[i] & 1) return 0; if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ')) return 0; }
        na++;
        if (a[6] & 1) break;
        if (na == 10) return 0;
    }
    return na >= 2;
}
#endif
