/* m17rx.h - M17 stream receiver for a network client: one stream at a time from the 54-byte stream packets
 * (m17ip.h), put back in frame-number order in a jitter buffer, played out one 40 ms frame at a time with packet loss
 * concealment, and ended by the last-frame bit or by silence. No audio here: mrx_pop hands back the 16 payload bytes
 * (two Codec 2 3200 frames) or says "conceal" / "silence"; the caller decodes. Header-only, no libc, no float.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources: M17 Protocol Specification Part I 2.2.0 (stream frames: 16-bit frame number, bit 15 the last frame, 40 ms
 * per frame; "Lost Frames": a receiver may replace a lost voice frame by repeating or fading the previous one or by
 * silence, shall not present a substitute as received, and shall not start a stream from a frame it could not
 * decode; reserved TYPE values: play only voice / voice+data with a supported encryption type), Part II (SID: random,
 * constant within a stream; the LSD in every packet, so a late joiner can open the stream from any packet). The
 * buffer and its policy are our own (docs/superpowers/specs/2026-12-24-eight-features-design.md feature 5: a 500 ms
 * jitter buffer for a phone hotspot's latency).
 *
 * Use (times in ms, caller's clock):
 *   struct mrx R; mrx_init(&R, prebuf_frames);
 *   ev = mrx_put(&R, &pkt, now);         MRX_NEW (a new stream: R.cur holds its LSD and texts), MRX_FRAME, MRX_DUP,
 *                                        MRX_LATE (behind the play-out point), MRX_BUSY (another stream is on),
 *                                        MRX_RESUME (the stream that silence ended goes on: same SID within
 *                                        MRX_RESUME_MS; the gap counts as lost, R.cur continues R.last)
 *   r = mrx_pop(&R, now, pay16);         when the player has room for 40 ms: MRX_P_FRAME (pay16 filled), MRX_P_CONCEAL
 *                                        (a lost frame: pay16 = the previous one, play it once), MRX_P_SILENCE (play
 *                                        40 ms of silence), MRX_P_WAIT (nothing to play yet), MRX_P_END (the stream is
 *                                        over: R.last holds its summary)
 */
#ifndef M17RX_H
#define M17RX_H
#include <stdint.h>
#include "m17ip.h"

#define MRX_N        64              /* slots (power of 2): 2.56 s of frames                                       */
#define MRX_FN_MASK  0x7FFFu
#define MRX_END_MS   1500u           /* no packet this long while playing: the stream is over (lost last frame)     */
#define MRX_RESUME_MS 10000u         /* the same SID again within this time after such an end: the same stream      */
#define MRX_SWITCH_MS 1500u          /* a stream silent this long gives way to another SID                         */

enum { MRX_NONE, MRX_NEW, MRX_FRAME, MRX_DUP, MRX_LATE, MRX_BUSY, MRX_RESUME };
enum { MRX_P_WAIT, MRX_P_FRAME, MRX_P_CONCEAL, MRX_P_SILENCE, MRX_P_END };

struct mrx_info {                    /* what the screen shows and the log records of one stream                    */
    uint16_t sid;
    uint8_t  lsd[M17_LSD_LEN];
    char     src[11], dst[11], orig[11], via[11];   /* via / orig: Extended Callsign Data, when the META carries it */
    uint8_t  dt, enc, can, play;     /* play: 1 = voice we decode (3200, not encrypted)                             */
    uint32_t t0, t1;                 /* first and last packet                                                       */
    uint32_t frames, lost, late, dup, conceal;
    uint32_t skip;                   /* received but never played: the buffer overflowed (a frame > 63 ahead)       */
    uint8_t  ended;                  /* 1 last-frame bit, 2 silence, 3 cut (app exit)           */
};
struct mrx {
    int prebuf;
    uint8_t  active, playing, have_last, miss_run;
    uint16_t next;                   /* frame number (15 bits) the player wants next                               */
    uint16_t top;                    /* one past the highest frame number put                                      */
    uint16_t last_next;              /* the play-out point when the last stream ended                               */
    int32_t  end_fn;                 /* the frame with the last-frame bit, -1 none yet                             */
    uint32_t t_rx;
    uint8_t  have[MRX_N];
    uint8_t  pay[MRX_N][16];
    uint8_t  last_pay[16];
    struct mrx_info cur, last;
};
static inline int16_t mrx__d(uint16_t a, uint16_t b) { int d = (int)((a - b) & MRX_FN_MASK); return (int16_t)(d >= 0x4000 ? d - 0x8000 : d); }
static inline void mrx_init(struct mrx *r, int prebuf)
{
    uint8_t *p = (uint8_t *)r; for (unsigned i = 0; i < sizeof *r; i++) p[i] = 0;
    r->prebuf = prebuf < 1 ? 1 : prebuf > MRX_N / 2 ? MRX_N / 2 : prebuf; r->end_fn = -1;
}
static inline void mrx__info(struct mrx_info *i, const struct m17_stream_pkt *p, uint32_t now)
{
    uint8_t *z = (uint8_t *)i; for (unsigned k = 0; k < sizeof *i; k++) z[k] = 0;
    i->sid = p->sid; for (int k = 0; k < M17_LSD_LEN; k++) i->lsd[k] = p->lsd[k];
    m17_addr_decode(p->lsd, i->dst); m17_addr_decode(p->lsd + 6, i->src);
    i->dt = (uint8_t)m17_type_dt(p->lsd); i->enc = (uint8_t)m17_type_enc(p->lsd); i->can = (uint8_t)m17_type_can(p->lsd);
    if (i->enc == 0 && m17_type_sub(p->lsd) == M17_META_ECD) {           /* originator / reflector name in META      */
        m17_addr_decode(p->lsd + 14, i->orig); m17_addr_decode(p->lsd + 20, i->via);
    }
    i->play = m17_type_stream(p->lsd) && i->dt == M17_DT_VOICE && i->enc == 0;
    i->t0 = i->t1 = now;
}
static inline void mrx__end(struct mrx *r, int how)
{
    r->cur.ended = (uint8_t)how; r->last = r->cur; r->last_next = r->next;
    r->active = r->playing = r->have_last = 0; r->miss_run = 0; r->end_fn = -1;
    for (int i = 0; i < MRX_N; i++) r->have[i] = 0;
}
static inline int mrx_put(struct mrx *r, const struct m17_stream_pkt *p, uint32_t now)
{
    uint16_t fn = (uint16_t)(p->fn & MRX_FN_MASK);
    if (r->active && p->sid != r->cur.sid) {
        if (now - r->t_rx < MRX_SWITCH_MS) return MRX_BUSY;
        mrx__end(r, 2);
    }
    if (!r->active && r->last.ended == 2 && p->sid == r->last.sid && now - r->last.t1 < MRX_RESUME_MS) {
        int16_t g = mrx__d(fn, r->last_next);
        if (g >= 0) {                                 /* the stalled stream goes on: one stream, the gap lost          */
            r->cur = r->last; r->cur.ended = 0; r->cur.lost += (uint32_t)g; r->cur.t1 = now;
            r->active = 1; r->playing = 0; r->next = fn; r->end_fn = -1; r->have_last = 0; r->miss_run = 0;
            for (int i = 0; i < MRX_N; i++) r->have[i] = 0;
            r->have[fn & (MRX_N - 1)] = 1; for (int i = 0; i < 16; i++) r->pay[fn & (MRX_N - 1)][i] = p->pay[i];
            r->top = (uint16_t)((fn + 1) & MRX_FN_MASK); r->cur.frames++; r->t_rx = now;
            if (p->fn & 0x8000u) r->end_fn = fn;
            r->last.ended = 0;                        /* resumed: not a candidate again                               */
            return MRX_RESUME;
        }
    }
    if (!r->active) {                                 /* a new stream (or a late joiner): starts at this frame         */
        mrx__info(&r->cur, p, now);
        r->active = 1; r->playing = 0; r->next = fn; r->top = fn; r->end_fn = -1; r->have_last = 0; r->miss_run = 0;
        for (int i = 0; i < MRX_N; i++) r->have[i] = 0;
        r->t_rx = now;
        int ev = MRX_NEW;
        r->have[fn & (MRX_N - 1)] = 1; for (int i = 0; i < 16; i++) r->pay[fn & (MRX_N - 1)][i] = p->pay[i];
        r->top = (uint16_t)((fn + 1) & MRX_FN_MASK); r->cur.frames++;
        if (p->fn & 0x8000u) r->end_fn = fn;
        return ev;
    }
    r->t_rx = now; r->cur.t1 = now;
    int16_t d = mrx__d(fn, r->next);
    if (d < 0) { r->cur.late++; return MRX_LATE; }
    if (d >= MRX_N) {                                 /* far ahead (a long gap): skip the player forward              */
        uint16_t nn = (uint16_t)((fn - (MRX_N - 1)) & MRX_FN_MASK);
        for (uint16_t k = r->next; k != nn; k = (uint16_t)((k + 1) & MRX_FN_MASK))
            if (!r->have[k & (MRX_N - 1)]) r->cur.lost++; else { r->have[k & (MRX_N - 1)] = 0; r->cur.skip++; }
        r->next = nn;
    }
    int s = fn & (MRX_N - 1);
    if (r->have[s]) { r->cur.dup++; return MRX_DUP; }
    r->have[s] = 1; for (int i = 0; i < 16; i++) r->pay[s][i] = p->pay[i];
    r->cur.frames++;
    if (mrx__d(fn, r->top) >= 0) r->top = (uint16_t)((fn + 1) & MRX_FN_MASK);
    if (p->fn & 0x8000u) r->end_fn = fn;
    return MRX_FRAME;
}
/* frames buffered from the play-out point on (lost ones included) */
static inline int mrx_depth(const struct mrx *r) { return r->active ? mrx__d(r->top, r->next) : 0; }
static inline int mrx_pop(struct mrx *r, uint32_t now, uint8_t *pay16)
{
    if (!r->active) return MRX_P_WAIT;
    if (r->end_fn >= 0 && mrx__d(r->next, (uint16_t)r->end_fn) > 0) { mrx__end(r, 1); return MRX_P_END; }
    if (!r->playing) {
        if (mrx_depth(r) >= r->prebuf || r->end_fn >= 0) r->playing = 1;
        else if (now - r->t_rx >= MRX_END_MS) { mrx__end(r, 2); return MRX_P_END; }
        else return MRX_P_WAIT;
    }
    int s = r->next & (MRX_N - 1);
    if (r->have[s]) {
        r->have[s] = 0;
        for (int i = 0; i < 16; i++) { pay16[i] = r->pay[s][i]; r->last_pay[i] = pay16[i]; }
        r->have_last = 1; r->miss_run = 0;
        r->next = (uint16_t)((r->next + 1) & MRX_FN_MASK);
        return MRX_P_FRAME;
    }
    if (mrx_depth(r) > 0) {                           /* a hole with newer frames behind it: that frame is lost        */
        r->cur.lost++; r->next = (uint16_t)((r->next + 1) & MRX_FN_MASK);
        if (r->have_last && r->miss_run++ == 0) { for (int i = 0; i < 16; i++) pay16[i] = r->last_pay[i]; r->cur.conceal++; return MRX_P_CONCEAL; }
        return MRX_P_SILENCE;
    }
    /* nothing buffered: an underrun (late network) or the end without its last-frame packet */
    if (now - r->t_rx >= MRX_END_MS) { mrx__end(r, 2); return MRX_P_END; }
    r->playing = 0;                                   /* fill the buffer again before playing on                       */
    return MRX_P_WAIT;
}
/* the stream's length in ms (frames x 40) */
static inline uint32_t mrx_ms(const struct mrx_info *i) { return (i->frames + i->lost) * 40u; }
#endif
