#!/usr/bin/env python3
"""BMAP v3 for BillyBEAST: tiles as 16 bands of 16 rows, each band one raw deflate stream with a 512-byte window.

  bmap3.py IN.MAP OUT.MAP          repack a v2 (PackBits) or v3 pack as v3 - lossless, no download
  bmap3.py --info PACK.MAP         per-zoom tile count and average tile size
  (mkmaps.py writes v3 directly with --format 3; encode_tile() below is shared)

v3 differs from v2 (see mkmaps.py) only in the header version (3) and the tile body:
  tile: 17 x u32 band offsets from the tile start (band b = rows 16b..16b+15, bytes off[b]..off[b+1]), then the bands.
  band: raw DEFLATE (RFC 1951) of 4096 palette indices, window 512 bytes (zlib wbits -9): the radio decodes it with a
        1 KB history ring (apps/common/inflate.h) row by row into the screen; a partial redraw starts at its band.
Measured on Alabama tiles: topo 64 -> 26.7 KB, satellite 66 -> 29.6 KB, relief 47 -> 9 KB per tile.
"""
import os, struct, sys, zlib
from multiprocessing import Pool

BAND_ROWS = 16; NBANDS = 256 // BAND_ROWS

def encode_tile(q):
    """65536 palette indices (bytes) -> v3 tile body"""
    bands = []
    for b in range(NBANDS):
        c = zlib.compressobj(9, zlib.DEFLATED, -9, 9)
        d = c.compress(q[b * 4096:(b + 1) * 4096]) + c.flush()
        assert zlib.decompressobj(-9).decompress(d) == q[b * 4096:(b + 1) * 4096]   # proves distances <= 512
        bands.append(d)
    off = 4 * (NBANDS + 1); offs = []
    for d in bands: offs.append(off); off += len(d)
    offs.append(off)
    return struct.pack(f'<{NBANDS + 1}I', *offs) + b''.join(bands)

def unpackbits(b, pos, n=256):
    out = bytearray()
    while len(out) < n:
        c = b[pos]; pos += 1
        if c < 128: out += b[pos:pos + c + 1]; pos += c + 1
        else: out += bytes([b[pos]]) * (257 - c); pos += 1
    return bytes(out[:n])

def read_pack(path):
    f = open(path, 'rb'); h = f.read(64)
    if h[:4] != b'BMAP': raise SystemExit(f'{path}: not a BMAP pack')
    ver = struct.unpack_from('<H', h, 4)[0]; zmin, zmax = h[8], h[9]; po, zo = struct.unpack_from('<II', h, 28)
    f.seek(zo); zt = [struct.unpack('<5I', f.read(20)) for _ in range(zmin, zmax + 1)]
    idx = []
    for x0, y0, nx, ny, io in zt:
        f.seek(io); idx.append(list(struct.unpack(f'<{nx * ny}I', f.read(4 * nx * ny))))
    return f, h, ver, zmin, zmax, po, zo, zt, idx

def tile_indices(f, ver, off, size_hint=None):
    """the 65536 palette indices of the tile at off (v2 or v3)"""
    if ver == 2:
        f.seek(off); ro = struct.unpack('<256I', f.read(1024)); f.seek(off); blob = f.read(ro[255] + 300)
        return b''.join(unpackbits(blob, ro[r]) for r in range(256))
    f.seek(off); bo = struct.unpack(f'<{NBANDS + 1}I', f.read(4 * (NBANDS + 1))); f.seek(off); blob = f.read(bo[-1])
    return b''.join(zlib.decompressobj(-9).decompress(blob[bo[b]:bo[b + 1]]) for b in range(NBANDS))

_SRC = None
def _work(args):
    global _SRC
    path, ver, off = args
    if _SRC is None: _SRC = open(path, 'rb')
    return encode_tile(tile_indices(_SRC, ver, off))

def repack(src, dst):
    f, h, ver, zmin, zmax, po, zo, zt, idx = read_pack(src)
    f.seek(po); pal = f.read(512)
    hdr = bytearray(h); struct.pack_into('<H', hdr, 4, 3); hdr[11] = BAND_ROWS
    pal_off = 64; zt_off = pal_off + 512; pos = zt_off + 20 * len(zt); ztab = b''; ipos = []
    for (x0, y0, nx, ny, _), ix in zip(zt, idx): ztab += struct.pack('<5I', x0, y0, nx, ny, pos); ipos.append(pos); pos += 4 * nx * ny
    struct.pack_into('<II', hdr, 28, pal_off, zt_off)
    tmp = dst + '.part'; o = open(tmp, 'wb'); o.write(bytes(hdr) + pal + ztab); o.write(bytes(pos - o.tell()))
    jobs = [(src, ver, off) for ix in idx for off in ix if off]
    new = {}; n = 0
    with Pool(os.cpu_count() or 4) as pool:
        for (s, v, off), blob in zip(jobs, pool.imap(_work, jobs, chunksize=16)):
            new[off] = o.tell(); o.write(blob); n += 1
            if n % 5000 == 0: print(f'  {n} / {len(jobs)} tiles', flush=True)
    for ip, ix in zip(ipos, idx):
        o.seek(ip); o.write(struct.pack(f'<{len(ix)}I', *[new[x] if x else 0 for x in ix]))
    o.close(); os.replace(tmp, dst)
    print(f'{dst}: v{ver} {os.path.getsize(src) / 1e6:.1f} MB -> v3 {os.path.getsize(dst) / 1e6:.1f} MB, {n} tiles')

def info(path):
    f, h, ver, zmin, zmax, po, zo, zt, idx = read_pack(path); size = os.path.getsize(path)
    allo = sorted((o, z) for z, ix in zip(range(zmin, zmax + 1), idx) for o in ix if o); st = {}
    for i, (o, z) in enumerate(allo):
        e = allo[i + 1][0] if i + 1 < len(allo) else size; c, b = st.get(z, (0, 0)); st[z] = (c + 1, b + e - o)
    print(f'{path}: v{ver} {h[12:28].rstrip(bytes(1)).decode()} {size / 1e6:.1f} MB ' + ' '.join(f'z{z}:{c}@{b / c / 1e3:.1f}K' for z, (c, b) in sorted(st.items())))

if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--info': info(sys.argv[2])
    elif len(sys.argv) == 3: repack(sys.argv[1], sys.argv[2])
    else: print(__doc__); sys.exit(2)
