#!/usr/bin/env python3
"""Build FRANKEN-Verter's contact database DMRID.BIN from a CSV (RadioID.net "user.csv": RADIO_ID,CALLSIGN,
FIRST_NAME,LAST_NAME,...; or simply id,call,name). Copy DMRID.BIN to \\IC-705\\Apps\\ on the SD card.

Layout (little-endian), sized for a lookup with two small reads and ~1.5 KB of RAM on the radio:
  header (512 B): "FRID" u32 version=1, u32 count, u32 nblocks, u32 nchunks, u32 data_off, u32 index_off,
                  then u32 first_id of every index chunk (up to 120 chunks = 15360 blocks = 645120 contacts)
  index chunks (512 B each): u32 first_id of 128 data blocks
  data blocks (1024 B each): 42 records of 24 B: u32 id, char call[8], char name[12] (NUL-padded), sorted by id
Usage: mkdmrid.py user.csv DMRID.BIN
NXDN (FRANKEN 2.3): the same tool on RadioID's NXDN registry makes NXDNID.BIN, which FRANKEN reads for NXDN calls:
       mkdmrid.py nxdn.csv NXDNID.BIN       (NXDN unit IDs are a separate 16-bit registry: never mix the two files)"""
import csv, struct, sys

REC, PER_BLK, BLK, CHUNK, PER_CHUNK, HDR = 24, 42, 1024, 512, 128, 512
MAX_CHUNKS = (HDR - 28) // 4

def load(path):
    out = {}
    with open(path, newline='', encoding='utf-8', errors='replace') as f:
        rows = list(csv.reader(f))
    if not rows: return out
    h = [c.strip().upper() for c in rows[0]]
    if 'RADIO_ID' in h:                                   # RadioID.net export
        i_id, i_call, i_fn = h.index('RADIO_ID'), h.index('CALLSIGN'), h.index('FIRST_NAME') if 'FIRST_NAME' in h else None
        body = rows[1:]
    else:
        i_id, i_call, i_fn = 0, 1, 2
        body = rows[1:] if not rows[0][0].strip().isdigit() else rows
    for r in body:
        try: rid = int(r[i_id])
        except (ValueError, IndexError): continue
        if not 0 < rid < 1 << 24: continue
        call = r[i_call].strip().upper()[:8] if len(r) > i_call else ''
        name = r[i_fn].strip()[:12] if i_fn is not None and len(r) > i_fn else ''
        out[rid] = (call, name)
    return out

def build(contacts):
    ids = sorted(contacts)
    blocks = [ids[i:i + PER_BLK] for i in range(0, len(ids), PER_BLK)]
    chunks = [blocks[i:i + PER_CHUNK] for i in range(0, len(blocks), PER_CHUNK)]
    if len(chunks) > MAX_CHUNKS: raise SystemExit(f'too many contacts ({len(ids)}), max {MAX_CHUNKS * PER_CHUNK * PER_BLK}')
    index_off = HDR; data_off = HDR + CHUNK * len(chunks)
    hdr = struct.pack('<4s6I', b'FRID', 1, len(ids), len(blocks), len(chunks), data_off, index_off)
    hdr += b''.join(struct.pack('<I', c[0][0]) for c in chunks)
    hdr = hdr.ljust(HDR, b'\0')
    idx = b''.join(b''.join(struct.pack('<I', b[0]) for b in c).ljust(CHUNK, b'\xff') for c in chunks)
    data = b''
    for b in blocks:
        recs = b''.join(struct.pack('<I8s12s', i, contacts[i][0].encode('ascii', 'replace'), contacts[i][1].encode('ascii', 'replace')) for i in b)
        data += recs.ljust(BLK, b'\0')
    return hdr + idx + data

def lookup(img, rid):                                     # the radio's algorithm, for the self-test
    magic, ver, count, nblocks, nchunks, data_off, index_off = struct.unpack_from('<4s6I', img, 0)
    firsts = struct.unpack_from(f'<{nchunks}I', img, 28)
    c = max([k for k in range(nchunks) if firsts[k] <= rid], default=-1)
    if c < 0: return None
    chunk = img[index_off + c * CHUNK: index_off + (c + 1) * CHUNK]
    nb = min(PER_CHUNK, nblocks - c * PER_CHUNK)
    bf = struct.unpack_from(f'<{nb}I', chunk, 0)
    b = max([k for k in range(nb) if bf[k] <= rid], default=-1)
    blk = img[data_off + (c * PER_CHUNK + b) * BLK: data_off + (c * PER_CHUNK + b + 1) * BLK]
    for r in range(PER_BLK):
        i, call, name = struct.unpack_from('<I8s12s', blk, r * REC)
        if i == rid: return call.rstrip(b'\0').decode(), name.rstrip(b'\0').decode()
    return None

if __name__ == '__main__':
    if len(sys.argv) != 3: print(__doc__); sys.exit(1)
    c = load(sys.argv[1]); img = build(c)
    open(sys.argv[2], 'wb').write(img)
    bad = sum(1 for k in list(c)[:2000] if lookup(img, k) != (c[k][0], c[k][1]))
    print(f'{sys.argv[2]}: {len(c)} contacts, {len(img)} bytes, self-test {"OK" if not bad else f"{bad} FAILED"}')
