/* adifrd.h - a streaming ADIF reader: bytes in (any piece size), one callback per data field and one per <EOH> /
 * <EOR>. The tag scanner of autoseq.h as_scan_log, generalised (docs/superpowers/specs/2026-12-24-eight-features-
 * design.md 2.5). Header-only, freestanding (no libc).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Own code. Source: ADIF 3.1.4 specification (adif.org), "ADI File Format": a data specifier is <F:L:T>D or <F:L>D
 * (field name, data length, optional type indicator), field names are case-insensitive, text between specifiers is
 * ignored, a header is any text before <EOH> (none when the file starts with '<'), records end with <EOR>.
 *   struct adr r; adr_init(&r);  adr_feed(&r, buf, n, cb, ctx) ...
 *   cb(ctx, "CALL", "N0ABC", 5)     a field: tag upper case, the value (at most ADR_VMAX - 1 bytes kept), its length
 *   cb(ctx, "EOR", 0, 0)            the end of a record ("EOH": the end of the header)
 * Header fields reach cb like record fields; a reader that wants records only starts a new record at EOH and EOR.
 * Tags without a length other than EOH / EOR (text that looks like a tag) are skipped. */
#ifndef ADIFRD_H
#define ADIFRD_H
#include <stdint.h>

#ifndef ADR_VMAX
#define ADR_VMAX 64
#endif
#define ADR_TMAX 32
struct adr { uint8_t st, tl; uint32_t vn, vl; char tag[ADR_TMAX], val[ADR_VMAX]; };
typedef void (*adr_cb)(void *ctx, const char *tag, const char *val, int vl);
static __attribute__((unused)) void adr_init(struct adr *r) { r->st = 0; r->tl = 0; r->vn = 0; r->vl = 0; r->tag[0] = 0; }
static __attribute__((unused)) void adr_feed(struct adr *r, const char *b, int n, adr_cb cb, void *ctx)
{
    for (int i = 0; i < n; i++) {
        char ch = b[i];
        switch (r->st) {
        case 0: if (ch == '<') { r->st = 1; r->tl = 0; r->vl = 0; } break;          /* outside: wait for a tag   */
        case 1:                                                                     /* the tag name              */
            if (ch == ':') { r->tag[r->tl] = 0; r->st = 2; }
            else if (ch == '>') {
                r->tag[r->tl] = 0; r->st = 0;
                const char *t = r->tag;
                if (r->tl == 3 && t[0] == 'E' && t[1] == 'O' && (t[2] == 'R' || t[2] == 'H')) cb(ctx, t, 0, 0);
            } else if (ch == '<') r->tl = 0;                                        /* "<<" : start again         */
            else if (r->tl < ADR_TMAX - 1) r->tag[r->tl++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch);
            break;
        case 2:                                                                     /* the length, then :T or >  */
            if (ch >= '0' && ch <= '9') { if (r->vl < 100000u) r->vl = r->vl * 10u + (uint32_t)(ch - '0'); }
            else if (ch == ':') r->st = 3;
            else if (ch == '>') { r->vn = 0; if (r->vl) r->st = 4; else { r->val[0] = 0; r->st = 0; cb(ctx, r->tag, r->val, 0); } }
            else r->st = 0;                                                         /* not a data specifier       */
            break;
        case 3:                                                                     /* the type indicator         */
            if (ch == '>') { r->vn = 0; if (r->vl) r->st = 4; else { r->val[0] = 0; r->st = 0; cb(ctx, r->tag, r->val, 0); } }
            break;
        default:                                                                    /* the value, vl bytes        */
            if (r->vn < ADR_VMAX - 1) r->val[r->vn] = ch;
            if (++r->vn >= r->vl) {
                r->val[r->vn < ADR_VMAX - 1 ? r->vn : ADR_VMAX - 1] = 0; r->st = 0;
                cb(ctx, r->tag, r->val, (int)r->vl);
            }
        }
    }
}
#endif
