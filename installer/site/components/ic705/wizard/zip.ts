// Small zip writer (stored, CRC-32): the "Download as .zip" card.
const CRC = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
export function crc32(d: Uint8Array) { let c = 0xffffffff; for (let i = 0; i < d.length; i++) c = CRC[(c ^ d[i]) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; }
export function makeZip(entries: { name: string; data: Uint8Array }[]): Blob {
  const parts: any[] = [], central: any[] = [];
  let off = 0;
  const enc = new TextEncoder();
  for (const e of entries) {
    const nm = enc.encode(e.name), crc = crc32(e.data), h = new DataView(new ArrayBuffer(30));
    h.setUint32(0, 0x04034b50, true); h.setUint16(4, 20, true); h.setUint16(8, 0, true); h.setUint16(10, 0, true);
    h.setUint16(12, 0x5821, true); h.setUint32(14, crc, true); h.setUint32(18, e.data.length, true);
    h.setUint32(22, e.data.length, true); h.setUint16(26, nm.length, true);
    parts.push(h.buffer, nm, e.data);
    const c = new DataView(new ArrayBuffer(46));
    c.setUint32(0, 0x02014b50, true); c.setUint16(4, 20, true); c.setUint16(6, 20, true); c.setUint16(14, 0x5821, true);
    c.setUint32(16, crc, true); c.setUint32(20, e.data.length, true); c.setUint32(24, e.data.length, true);
    c.setUint16(28, nm.length, true); c.setUint32(42, off, true);
    const cc = new Uint8Array(46 + nm.length); cc.set(new Uint8Array(c.buffer), 0); cc.set(nm, 46); central.push(cc);
    off += 30 + nm.length + e.data.length;
  }
  const csize = central.reduce((a, c) => a + c.length, 0), end = new DataView(new ArrayBuffer(22));
  end.setUint32(0, 0x06054b50, true); end.setUint16(8, entries.length, true); end.setUint16(10, entries.length, true);
  end.setUint32(12, csize, true); end.setUint32(16, off, true);
  return new Blob([...parts, ...central, end.buffer], { type: 'application/zip' });
}
