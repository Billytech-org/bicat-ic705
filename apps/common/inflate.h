/* inflate.h - our own freestanding raw DEFLATE decoder (RFC 1951), streaming, small.
 *
 * Made for BillyBEAST's BMAP v3 tiles: each 16-row band of a tile is one raw deflate stream packed with a 512-byte
 * window (zlib wbits -9), so back-references reach at most 512 bytes and a 1 KB history ring is enough. No libc, no
 * heap, no output buffer: each finished row of 256 bytes is handed over straight from the history ring (a screen row).
 *
 *   struct infl z;  infl_init(&z, fill, fill_ctx);           fill(ctx, buf, max) -> bytes read (0 = end of input)
 *   int r = infl_run(&z, row, row_ctx, max_out);             row(ctx, p): every INFL_ROW (256) bytes, p = those bytes
 *                                                            in the ring; stops after max_out bytes or at the end
 *   r: bytes produced (>= 0) or INFL_E_* (< 0)
 *
 * RAM: struct infl ~3.4 KB + the input window (1 KB ring, 0.7 KB canonical code tables, 1.5 KB lookup tables);
 * stack ~0.4 KB while reading a dynamic block's code lengths. Decoding: codes up to 9 bits (literal / length) or
 * 8 bits (distance) by one table lookup, longer ones one bit at a time with first-code tables (the method of Mark
 * Adler's puff, written fresh here).
 */
#ifndef INFLATE_H
#define INFLATE_H
#include <stdint.h>

#define INFL_E_DATA   (-1)    /* bad block type, bad code, distance too far back */
#define INFL_E_INPUT  (-2)    /* input ended inside a block */
#ifndef INFL_FN
#define INFL_FN static inline   /* a size-tight app may define it as plain static (one copy of each helper) */
#endif
#define INFL_RING     1024u   /* history ring: >= the packer's window (512 B); a multiple of INFL_ROW */
#define INFL_ROW      256u
#ifndef INFL_IN
#define INFL_IN       192u   /* input window; BEAST uses 2 KB (fewer SD reads) */
#endif

struct infl_huff { uint16_t count[16]; uint16_t sym[288]; uint16_t fast[1u << 9]; };   /* fast: (sym << 4) | len, 0 = longer */
struct infl_dhuff { uint16_t count[16]; uint16_t sym[32]; uint16_t fast[1u << 8]; };
struct infl {
    int (*fill)(void *ctx, uint8_t *buf, int max); void *fctx;
    uint8_t in[INFL_IN]; int in_n, in_at, in_end;
    uint32_t bits; int nbits;
    uint8_t ring[INFL_RING]; uint32_t rpos;
    struct infl_huff lit; struct infl_dhuff dist;
};

INFL_FN void infl_init(struct infl *z, int (*fill)(void *, uint8_t *, int), void *ctx)
{
    z->fill = fill; z->fctx = ctx; z->in_n = z->in_at = 0; z->in_end = 0; z->bits = 0; z->nbits = 0; z->rpos = 0;
}
INFL_FN int infl__byte(struct infl *z)
{
    if (z->in_at >= z->in_n) {
        if (z->in_end) return -1;
        z->in_n = z->fill(z->fctx, z->in, (int)INFL_IN); z->in_at = 0;
        if (z->in_n <= 0) { z->in_n = 0; z->in_end = 1; return -1; }
    }
    return z->in[z->in_at++];
}
INFL_FN int infl__need(struct infl *z, int n)             /* make n (<= 24) bits available; 0 or INFL_E_INPUT */
{
    while (z->nbits < n) { int b = infl__byte(z); if (b < 0) return INFL_E_INPUT; z->bits |= (uint32_t)b << z->nbits; z->nbits += 8; }
    return 0;
}
INFL_FN int infl__bits(struct infl *z, int n)             /* n bits LSB first, or < 0 */
{
    if (n == 0) return 0;
    if (infl__need(z, n)) return INFL_E_INPUT;
    int v = (int)(z->bits & ((1u << n) - 1)); z->bits >>= n; z->nbits -= n; return v;
}
/* canonical code from lengths; 0 ok, <0 over-subscribed (incomplete codes are allowed, as zlib does for 1-code sets) */
INFL_FN int infl__build(uint16_t *count, uint16_t *sym, const uint8_t *len, int n)
{
    uint16_t offs[16]; int left = 1;
    for (int i = 0; i < 16; i++) count[i] = 0;
    for (int i = 0; i < n; i++) count[len[i]]++;
    if (count[0] == n) return 0;
    for (int i = 1; i < 16; i++) { left <<= 1; left -= count[i]; if (left < 0) return INFL_E_DATA; }
    offs[1] = 0; for (int i = 1; i < 15; i++) offs[i + 1] = (uint16_t)(offs[i] + count[i]);
    for (int i = 0; i < n; i++) if (len[i]) sym[offs[len[i]]++] = (uint16_t)i;
    return left;
}
/* lookup table for the codes up to fb bits: index = the next fb input bits (LSB first, so codes are bit-reversed) */
INFL_FN void infl__fast(uint16_t *fast, int fb, const uint16_t *count, const uint16_t *sym)
{
    for (int i = 0; i < (1 << fb); i++) fast[i] = 0;
    int code = 0, k = 0;
    for (int len = 1; len < 16; len++) {
        for (int i = 0; i < count[len]; i++, code++) {
            int s = sym[k++]; if (len > fb) continue;
            int r = 0; for (int b = 0; b < len; b++) r |= ((code >> b) & 1) << (len - 1 - b);
            for (int j = r; j < (1 << fb); j += 1 << len) fast[j] = (uint16_t)(s << 4 | len);
        }
        code <<= 1;
    }
}
INFL_FN int infl__decode(struct infl *z, const uint16_t *count, const uint16_t *sym)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        if (z->nbits == 0) { int b = infl__byte(z); if (b < 0) return INFL_E_INPUT; z->bits = (uint32_t)b; z->nbits = 8; }
        code |= (int)(z->bits & 1); z->bits >>= 1; z->nbits--;
        int c = count[l];
        if (code - c < first) return sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    return INFL_E_DATA;
}
INFL_FN int infl__sym(struct infl *z, const uint16_t *fast, int fb, const uint16_t *count, const uint16_t *sym)
{
    if (z->nbits < fb) (void)infl__need(z, fb);                   /* near the end there may be fewer: slow path */
    if (z->nbits >= fb) { uint16_t e = fast[z->bits & ((1u << fb) - 1)];
        if (e) { int l = e & 15; z->bits >>= l; z->nbits -= l; return e >> 4; } }
    return infl__decode(z, count, sym);
}
static const uint16_t INFL_LBASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t  INFL_LEXT[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t INFL_DBASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t  INFL_DEXT[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

INFL_FN int infl__fixed(struct infl *z)
{
    uint8_t l[288]; int i = 0;
    for (; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    infl__build(z->lit.count, z->lit.sym, l, 288);
    for (i = 0; i < 30; i++) l[i] = 5;
    infl__build(z->dist.count, z->dist.sym, l, 30);
    infl__fast(z->lit.fast, 9, z->lit.count, z->lit.sym); infl__fast(z->dist.fast, 8, z->dist.count, z->dist.sym);
    return 0;
}
INFL_FN int infl__dynamic(struct infl *z)
{
    static const uint8_t ORD[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t l[320]; uint16_t cc[16], cs[19];
    int nlen = infl__bits(z, 5), ndist = infl__bits(z, 5), ncode = infl__bits(z, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return INFL_E_INPUT;
    nlen += 257; ndist += 1; ncode += 4;
    if (nlen > 286 || ndist > 30) return INFL_E_DATA;
    int i = 0;
    for (; i < ncode; i++) { int v = infl__bits(z, 3); if (v < 0) return v; l[ORD[i]] = (uint8_t)v; }
    for (; i < 19; i++) l[ORD[i]] = 0;
    if (infl__build(cc, cs, l, 19) != 0) return INFL_E_DATA;     /* the code-length code must be complete */
    for (i = 0; i < nlen + ndist;) {
        int s = infl__decode(z, cc, cs); if (s < 0) return s;
        if (s < 16) { l[i++] = (uint8_t)s; continue; }
        int v = 0, rep;
        if (s == 16) { if (i == 0) return INFL_E_DATA; v = l[i - 1]; rep = infl__bits(z, 2); if (rep < 0) return rep; rep += 3; }
        else if (s == 17) { rep = infl__bits(z, 3); if (rep < 0) return rep; rep += 3; }
        else { rep = infl__bits(z, 7); if (rep < 0) return rep; rep += 11; }
        if (i + rep > nlen + ndist) return INFL_E_DATA;
        while (rep--) l[i++] = (uint8_t)v;
    }
    if (l[256] == 0) return INFL_E_DATA;                         /* no end-of-block code */
    int e = infl__build(z->lit.count, z->lit.sym, l, nlen);
    if (e < 0 || (e > 0 && nlen - z->lit.count[0] != 1)) return INFL_E_DATA;
    e = infl__build(z->dist.count, z->dist.sym, l + nlen, ndist);
    if (e < 0 || (e > 0 && ndist - z->dist.count[0] != 1)) return INFL_E_DATA;
    infl__fast(z->lit.fast, 9, z->lit.count, z->lit.sym); infl__fast(z->dist.fast, 8, z->dist.count, z->dist.sym);
    return 0;
}
/* decode the whole stream (all blocks) or until max_out bytes were produced */
#define INFL__OUT(v) do { z->ring[z->rpos++ & (INFL_RING - 1)] = (uint8_t)(v); \
    if (!(z->rpos & (INFL_ROW - 1))) row(rctx, z->ring + ((z->rpos - INFL_ROW) & (INFL_RING - 1))); } while (0)
INFL_FN int infl_run(struct infl *z, void (*row)(void *, const uint8_t *), void *rctx, int max_out)
{
    int out = 0, last = 0;
    while (!last && out < max_out) {
        int h = infl__bits(z, 3); if (h < 0) return h;
        last = h & 1; int type = h >> 1;
        if (type == 0) {                                         /* stored */
            z->bits = 0; z->nbits = 0;
            int a = infl__byte(z), b = infl__byte(z), c = infl__byte(z), d = infl__byte(z);
            if ((a | b | c | d) < 0) return INFL_E_INPUT;
            int n = a | b << 8; if ((n ^ 0xffff) != (c | d << 8)) return INFL_E_DATA;
            while (n-- && out < max_out) { int v = infl__byte(z); if (v < 0) return INFL_E_INPUT;
                INFL__OUT(v); out++; }
            continue;
        }
        if (type == 3) return INFL_E_DATA;
        int e = type == 1 ? infl__fixed(z) : infl__dynamic(z); if (e < 0) return e;
        for (;;) {
            int s = infl__sym(z, z->lit.fast, 9, z->lit.count, z->lit.sym); if (s < 0) return s;
            if (s < 256) { INFL__OUT(s); if (++out >= max_out) return out; continue; }
            if (s == 256) break;
            s -= 257; if (s >= 29) return INFL_E_DATA;
            int x = infl__bits(z, INFL_LEXT[s]); if (x < 0) return x;
            int len = INFL_LBASE[s] + x;
            int ds = infl__sym(z, z->dist.fast, 8, z->dist.count, z->dist.sym); if (ds < 0) return ds; if (ds >= 30) return INFL_E_DATA;
            x = infl__bits(z, INFL_DEXT[ds]); if (x < 0) return x;
            uint32_t dist = (uint32_t)(INFL_DBASE[ds] + x);
            if (dist > INFL_RING || dist > z->rpos) return INFL_E_DATA;
            if (len > max_out - out) len = max_out - out;
            out += len;
            while (len--) { uint8_t v = z->ring[(z->rpos - dist) & (INFL_RING - 1)]; INFL__OUT(v); }
            if (out >= max_out) return out;
        }
    }
    return out;
}
#endif
