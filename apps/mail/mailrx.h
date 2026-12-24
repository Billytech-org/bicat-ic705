/* MAIL.APP receive side: which frames heard on the channel become mail for us (design section 5, v1).
 *   MRX_UI      a UI frame addressed to our call (SSID in mailssid=, or any) with text
 *   MRX_TRIED   a SABM to our call: someone tried to connect (once per station per 10 minutes)
 *   MRX_IFRAME  text sent to us in a connected session we are not part of (nothing answers in v1)
 *   MRX_HEARD   a frame between other stations that names our call as a mail recipient: "SP N0TEST", "To: N0TEST",
 *               an FBB proposal "FA / FB <P|B> <from> <bbs> N0TEST ..." (a BBS forwarding mail for us): stored as
 *               "heard for you" with the BBS's call, so the user can go and read it there
 * The same text from the same station within 10 minutes counts once (digipeated copies, retries).
 * Header-only, freestanding. SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander */
#ifndef MAIL_RX_H
#define MAIL_RX_H
#include "ax25.h"

enum { MRX_NONE = 0, MRX_UI, MRX_TRIED, MRX_IFRAME, MRX_HEARD };
#define MRX_HOLD_MS 600000u
struct mrx {
    struct ax25_addr me; uint16_t ssids;              /* bit n: SSID n is ours; 0 = every SSID                     */
    struct { uint32_t h, t; } seen[24]; int nseen;
};
static void mrx_init(struct mrx *m, const struct ax25_addr *me, uint16_t ssids)
{ uint8_t *z = (uint8_t *)m; for (unsigned i = 0; i < sizeof *m; i++) z[i] = 0; m->me = *me; m->ssids = ssids; }
/* mailssid= "0,7,10" -> mask; "" -> 0 (any); returns -1 on a bad list */
static int mrx_ssids(const char *s, uint16_t *mask)
{
    uint16_t k = 0; int v = -1;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') { v = (v < 0 ? 0 : v * 10) + (*s - '0'); if (v > 15) return -1; continue; }
        if (*s == ',' || *s == ' ' || !*s) { if (v >= 0) k |= (uint16_t)(1u << v); v = -1; if (!*s) break; continue; }
        return -1;
    }
    *mask = k; return 0;
}
static int mrx_to_me(const struct mrx *m, const struct ax25_addr *a)
{
    for (int i = 0; i < 6; i++) if (a->call[i] != m->me.call[i]) return 0;
    return !m->ssids || (m->ssids >> a->ssid & 1);
}
static int mrx__up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* our base call as a whole word at t[i] */
static int mrx__call_at(const struct mrx *m, const uint8_t *t, int n, int i)
{
    int k = 0; while (k < 6 && m->me.call[k]) { if (i + k >= n || mrx__up(t[i + k]) != m->me.call[k]) return 0; k++; }
    if (i > 0) { int p = mrx__up(t[i - 1]); if ((p >= 'A' && p <= 'Z') || (p >= '0' && p <= '9')) return 0; }
    if (i + k < n) { int q = mrx__up(t[i + k]); if ((q >= 'A' && q <= 'Z') || (q >= '0' && q <= '9') || q == '/') return 0; }
    return 1;
}
/* "SP CALL", "TO: CALL", "FA|FB P|B from bbs CALL" (case does not matter) */
static int mrx__names_me(const struct mrx *m, const uint8_t *t, int n)
{
    for (int i = 0; i < n; i++) {
        int at_line = i == 0 || t[i - 1] == '\r' || t[i - 1] == '\n';
        int c0 = mrx__up(t[i]), c1 = i + 1 < n ? mrx__up(t[i + 1]) : 0, c2 = i + 2 < n ? t[i + 2] : 0;
        if (c0 == 'S' && c1 == 'P' && c2 == ' ' && (at_line || t[i - 1] == ' ')) {      /* SP CALL [@ BBS]           */
            int j = i + 3; while (j < n && t[j] == ' ') j++; if (mrx__call_at(m, t, n, j)) return 1;
        }
        if (c0 == 'T' && c1 == 'O' && c2 == ':') { int j = i + 3; while (j < n && t[j] == ' ') j++; if (mrx__call_at(m, t, n, j)) return 1; }
        if (at_line && c0 == 'F' && (c1 == 'A' || c1 == 'B') && c2 == ' ') {            /* FBB proposal: 5th field  */
            int j = i, f = 0; while (j < n && t[j] != '\r' && t[j] != '\n' && f < 4) { if (t[j] == ' ') { f++; while (j + 1 < n && t[j + 1] == ' ') j++; } j++; }
            if (f == 4 && mrx__call_at(m, t, n, j)) return 1;
        }
    }
    return 0;
}
static uint32_t mrx__hash(const struct ax25_frame *f)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 7; i++) h = (h ^ (uint8_t)f->src.call[i]) * 16777619u;
    h = (h ^ f->src.ssid) * 16777619u; h = (h ^ (uint32_t)(f->kind == AX_U ? f->type : 0x100)) * 16777619u;
    for (int i = 0; i < f->ilen; i++) h = (h ^ f->info[i]) * 16777619u;
    return h;
}
static int mrx__fresh(struct mrx *m, uint32_t h, uint32_t now)   /* 1 = not seen in the last 10 minutes (and noted) */
{
    for (int i = 0; i < 24; i++) if (m->seen[i].t && m->seen[i].h == h && now - m->seen[i].t < MRX_HOLD_MS) return 0;
    int w = m->nseen++ % 24; m->seen[w].h = h; m->seen[w].t = now | 1; return 1;
}
/* what this frame is for us; frames a running link of ours took are not given here */
static int mrx_classify(struct mrx *m, const struct ax25_frame *f, uint32_t now)
{
    if (ax25_same_call(&f->src, &m->me)) return MRX_NONE;                     /* our own (any SSID)                 */
    int to_me = mrx_to_me(m, &f->dst), kind = MRX_NONE;
    if (to_me && f->kind == AX_U && f->type == AX_UI && f->ilen) kind = MRX_UI;
    else if (to_me && f->kind == AX_U && f->type == AX_SABM) kind = MRX_TRIED;
    else if (to_me && f->kind == AX_I && f->ilen) kind = MRX_IFRAME;
    else if (!to_me && f->ilen && mrx__names_me(m, f->info, f->ilen)) kind = MRX_HEARD;
    if (kind == MRX_NONE) return MRX_NONE;
    uint32_t h = mrx__hash(f); if (kind == MRX_TRIED) { h = 0; for (int i = 0; i < 6; i++) h = h * 31u + (uint8_t)f->src.call[i]; h ^= 0x5abc0000u ^ f->src.ssid; }
    return mrx__fresh(m, h, now) ? kind : MRX_NONE;
}
#endif
