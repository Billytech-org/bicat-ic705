/* marschat.h -- MarsChat receive: M0NKA's mcHF slow text chat carried in WSPR frames (gap G3,
 * docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md). On the air it is a normal WSPR transmission; only the 50 message
 * bits are read another way. Header-only, freestanding (no libc, no 64-bit maths). Receive only.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Format source: ShackBox's docs/MARSCHAT.md (MIT; it describes in its own words M0NKA's "MarsChat - On-Air Protocol
 * Specification" 1.0, 2026-08-30) and, for the CRC's byte layout, the mechanism of its crates/marschat (read only;
 * nothing copied). M0NKA's GPL document itself was not read.
 *
 * The 50 bits, b0 first (b0 = the top bit of WSPR's packed data[0], as wspr_msg.h packs them):
 *   b0 marker (1) | b1-2 kind: 0 beacon, 1 data, 2 ACK, 3 control | b3-5 sequence | b6-8 the other side's sequence
 *   last received | b9 encrypted, b10 more fragments follow, b11 Cyrillic | b12-41 payload: five 6-bit codes, a
 *   report (SNR + 32, |DT| in quarter seconds, drift + 32) or a control opcode (6 bits) and a 24-bit argument |
 *   b42-49 CRC-8/AUTOSAR (polynomial 0x2F, register 0xFF, result inverted, MSB first) over the first six bytes of the
 *   packed form with b42-47 zero.
 * Codes: 0 end of text, 1-26 A-Z, 27-36 0-9, 37 space, 38-59 punctuation (which mark is not published under a
 * licence we may use: shown "{38}"), 62 escape: the next code is a phrase number (shown "{P3}"), 60, 61, 63 reserved
 * (63 as the first code of a clear text frame: a later protocol version, dropped). The Cyrillic flag is shown as a
 * "[CYR]" tag before the Latin letters of the same keys (the screen font has no Cyrillic).
 * A decode is MarsChat when b0 is 1 and the CRC matches (a random WSPR spot passes about 1 in 350).
 *
 * Joining (own design after the description): a station is a signal within MC_DF Hz in one parity of the 2-minute
 * slots (a beacon may use both); fragments join in sequence order until one has "more" clear; a frame repeated
 * with the same bits is shown once; a gap in the numbering is a lost frame ("_____"); 20 minutes unheard ends it. */
#ifndef MARSCHAT_H
#define MARSCHAT_H
#include <stdint.h>

#define MC_FN static __attribute__((unused))
#define MC_TXT 64                 /* one joined message, characters                                           */
#define MC_NST 4                  /* stations followed at once                                                */
#define MC_DF 5.0f                /* Hz: the same station                                                     */
#define MC_LOST 10                /* slots (2 min each) unheard: the station is dropped                       */

struct mc_frame { uint8_t kind, seq, ack, enc, more, cyr; uint32_t payload; uint8_t crc; };

MC_FN uint32_t mc__bits(const uint8_t d[7], int pos, int n)     /* n <= 30 bits from bit pos (b0 = d[0] top bit) */
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++, pos++) v = v << 1 | (uint32_t)(d[pos >> 3] >> (7 - (pos & 7)) & 1u);
    return v;
}
MC_FN uint8_t mc_crc8(const uint8_t *p, int n)
{
    uint8_t r = 0xFF;
    while (n--) { r ^= *p++; for (int k = 0; k < 8; k++) r = (uint8_t)(r & 0x80 ? r << 1 ^ 0x2F : r << 1); }
    return (uint8_t)~r;
}
/* 1 = a MarsChat frame (marker and CRC), fields in *f */
MC_FN int mc_parse(const uint8_t d[7], struct mc_frame *f)
{
    if (!(d[0] & 0x80)) return 0;
    uint8_t b[6] = { d[0], d[1], d[2], d[3], d[4], (uint8_t)(d[5] & 0xC0) };
    uint8_t crc = (uint8_t)mc__bits(d, 42, 8);
    if (mc_crc8(b, 6) != crc) return 0;
    f->kind = (uint8_t)mc__bits(d, 1, 2); f->seq = (uint8_t)mc__bits(d, 3, 3); f->ack = (uint8_t)mc__bits(d, 6, 3);
    f->enc = (uint8_t)mc__bits(d, 9, 1); f->more = (uint8_t)mc__bits(d, 10, 1); f->cyr = (uint8_t)mc__bits(d, 11, 1);
    f->payload = mc__bits(d, 12, 30); f->crc = crc;
    return 1;
}
MC_FN int mc_code(const struct mc_frame *f, int i) { return (int)(f->payload >> (24 - 6 * i) & 63u); }

MC_FN char *mc__ps(char *p, char *e, const char *s) { while (*s && p < e) *p++ = *s++; return p; }
MC_FN char *mc__pi(char *p, char *e, int v)
{
    char t[12]; int n = 0; if (v < 0 && p < e) { *p++ = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n && p < e) *p++ = t[--n];
    return p;
}
/* the frame's text (beacon / data) appended at p (up to e): returns the end; *later = 1 for a later version */
MC_FN char *mc_text(const struct mc_frame *f, char *p, char *e, int *later)
{
    *later = 0;
    if (f->enc) return mc__ps(p, e, "{encrypted}");
    if (mc_code(f, 0) == 63) { *later = 1; return p; }
    for (int i = 0; i < 5; i++) {
        int c = mc_code(f, i);
        if (c == 0) break;
        if (c >= 1 && c <= 26) { if (p < e) *p++ = (char)('A' + c - 1); }
        else if (c <= 36) { if (p < e) *p++ = (char)('0' + c - 27); }
        else if (c == 37) { if (p < e) *p++ = ' '; }
        else if (c <= 59) { p = mc__ps(p, e, "{"); p = mc__pi(p, e, c); p = mc__ps(p, e, "}"); }
        else if (c == 62) {                                    /* escape: the next code is a phrase (dropped last) */
            if (++i >= 5) break;
            int n = mc_code(f, i); if (n < 16) { p = mc__ps(p, e, "{P"); p = mc__pi(p, e, n); p = mc__ps(p, e, "}"); }
        }
    }
    return p;
}

/* ---------------------------------------------------------------- joining across slots */
struct mc_station {
    float hz; uint8_t used, parity, beacon, last_seq, open; uint32_t slot, last_bits[2];
    char cyr; char txt[MC_TXT + 1]; uint8_t n;
};
struct mc_mon { struct mc_station st[MC_NST]; };
typedef void (*mc_out_fn)(void *ctx, float hz, const char *line);

MC_FN void mc__flush(struct mc_station *s, void *ctx, mc_out_fn out, const char *tail)
{
    if (!s->n) return;
    char l[MC_TXT + 24], *p = l, *e = l + sizeof l - 1;
    p = mc__ps(p, e, s->beacon ? "MC beacon: " : "MC: ");
    if (s->cyr) p = mc__ps(p, e, "[CYR] ");
    s->txt[s->n] = 0; p = mc__ps(p, e, s->txt); p = mc__ps(p, e, tail); *p = 0;
    out(ctx, s->hz, l);
    s->n = 0; s->open = 0; s->cyr = 0;
}
/* one decoded frame at audio hz in 2-minute slot number slot (minutes since midnight / 2); every line to out */
MC_FN void mc_feed(struct mc_mon *m, const struct mc_frame *f, float hz, uint32_t slot, void *ctx, mc_out_fn out)
{
    for (int i = 0; i < MC_NST; i++) {                          /* stations unheard for MC_LOST slots: done      */
        struct mc_station *s = &m->st[i];
        if (s->used && slot - s->slot > MC_LOST && slot > s->slot) { mc__flush(s, ctx, out, " (unfinished)"); s->used = 0; }
    }
    struct mc_station *s = 0;
    uint8_t par = (uint8_t)(slot & 1u);
    for (int i = 0; i < MC_NST && !s; i++) {
        struct mc_station *c = &m->st[i]; float d = c->hz - hz;
        if (c->used && d < MC_DF && d > -MC_DF && (c->parity == par || (c->beacon && f->kind == 0))) s = c;
    }
    char l[40], *p, *e = l + sizeof l - 1;
    uint32_t bits0 = f->payload, bits1 = (uint32_t)f->kind << 16 | (uint32_t)f->seq << 8 | (uint32_t)f->more << 1 | f->cyr;
    if (s && s->last_bits[0] == bits0 && s->last_bits[1] == bits1) { s->slot = slot; return; }   /* a repeat */
    if (!s) {                                                   /* a new station (the oldest goes)               */
        int k = 0;
        for (int i = 0; i < MC_NST; i++) { if (!m->st[i].used) { k = i; break; } if (m->st[i].slot < m->st[k].slot) k = i; }
        s = &m->st[k];
        if (s->used) mc__flush(s, ctx, out, " (unfinished)");
        for (unsigned i = 0; i < sizeof *s; i++) ((char *)s)[i] = 0;
        s->used = 1; s->hz = hz; s->parity = par; s->last_seq = (uint8_t)((f->seq + 7) & 7);
    }
    s->slot = slot; s->last_bits[0] = bits0; s->last_bits[1] = bits1;
    if (f->kind == 0) s->beacon = 1;
    int gap = (f->seq - s->last_seq - 1) & 7;                   /* frames lost between the last and this one     */
    s->last_seq = f->seq;
    if (f->kind >= 2) {                                         /* ACK (a report) and control: one line each     */
        p = l;
        if (f->kind == 2) {
            p = mc__ps(p, e, "MC ack: snr "); p = mc__pi(p, e, mc_code(f, 0) - 32); p = mc__ps(p, e, " dB dt ");
            int q = mc_code(f, 1); p = mc__pi(p, e, q / 4); p = mc__ps(p, e, "."); p = mc__pi(p, e, q % 4 * 25); p = mc__ps(p, e, " s");
        } else {
            static const char *const OP[4] = { "ping", "time sync", "otp sync", "script next" };
            int op = (int)(f->payload >> 24 & 63u);
            p = mc__ps(p, e, "MC control: ");
            if (op < 4) p = mc__ps(p, e, OP[op]); else { p = mc__ps(p, e, "op "); p = mc__pi(p, e, op); }
        }
        *p = 0; out(ctx, hz, l);
        return;
    }
    if (s->open && gap) { for (int g = 0; g < gap && g < 3; g++) { char *q = s->txt + s->n; char *qe = s->txt + MC_TXT; q = mc__ps(q, qe, "_____"); s->n = (uint8_t)(q - s->txt); } }
    if (f->cyr) s->cyr = 1;
    int later; char *q = mc_text(f, s->txt + s->n, s->txt + MC_TXT, &later);
    if (later) return;
    s->n = (uint8_t)(q - s->txt); s->open = 1;
    if (!f->more || s->n >= MC_TXT) mc__flush(s, ctx, out, "");
}
#endif
