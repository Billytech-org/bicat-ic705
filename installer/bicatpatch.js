// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// B-ICAT's own IC-705 firmware patcher in JavaScript, for the browser installer (installer/index.html) and for
// node (installer/bicatpatch-cli.js, the SPEC 13 command the golden vectors drive).
//
// Port of our clean-room patcher tools/bicatpatch/go (same structure, same checks, same refusal classes).
// Sources: docs/rewrite/patcher/SPEC.md (sections 3-12), docs/rewrite/patcher/BUILD.md (design, extra form checks),
// RFC 1321 (MD5), RFC 8259 (JSON). No other patcher was opened. Design notes: docs/INSTALLER.md.
//
// Runs unchanged as a classic browser script (defines window.BicatPatch) and as a CommonJS module. No dependencies.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.BicatPatch = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  // ------------------------------------------------------------------ constants (SPEC 3, 4.2, 5, 7; BUILD.md)
  const HEADER_LEN = 0x64;                 // S
  const DOMAIN_LEN = 0x9C0000;             // header u32 at 0x38
  const DOMAIN_END = HEADER_LEN + DOMAIN_LEN;
  const DIGEST_LEN = 16;
  const DOMAIN_LEN_FIELD = 0x38;
  const SCRAMBLE_KEY = 0x19;               // K
  const VERSION_AT = 4, VERSION_LEN = 8;   // header [4, 12): "4.52-E00" (705E140) / "4.52-J00" (705J140); 1.41: "4.61-E00"
  const BOOT_LEN = 0x10000;
  const MAIN_AT = 0x10000;
  const STREAM_AT = 0x10008;
  const SLOT_END = 0x262000;
  const SLOT_LEN = SLOT_END - MAIN_AT;     // 0x252000
  const TAG_AT = 0x4F00;
  const MAX_IMAGE = 16 << 20;
  const MAX_PATCH_FILE = 64 << 20;
  const MAX_ADDRESS = 0xFFFFFFFF;
  const ADDR_SATURATE = 2 ** 52;           // any `at` / `copy_from` above this is out of range for every image
  const TAG = [...'SX4075 V0.10-000'].map(c => c.charCodeAt(0));
  const ARM_VECTORS = [0x18, 0xf0, 0x9f, 0xe5, 0x18, 0xf0, 0x9f, 0xe5];

  // ------------------------------------------------------------------ refusals (SPEC 11.1)
  const CLASSES = ['BAD_PATCH', 'INPUT_MD5', 'CONTAINER', 'MAIN_MD5', 'OP_RANGE', 'PATCHED_MAIN_MD5',
    'BOOTSTRAP_MD5', 'PATCHED_BOOTSTRAP_MD5', 'BOOTSTRAP_INVALID', 'SLOT_OVERFLOW', 'OUTPUT_MD5'];

  class Refusal extends Error {
    constructor(cls, message) { super(cls + ': ' + message); this.cls = cls; this.detail = message; }
  }
  const refuse = (cls, msg) => new Refusal(cls, msg);
  const bad = msg => refuse('BAD_PATCH', msg);
  const hex32 = v => '0x' + v.toString(16);

  // ------------------------------------------------------------------ MD5 (RFC 1321), own implementation
  const MD5_S = [7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15,
    21, 6, 10, 15, 21];
  const MD5_T = new Int32Array(64);
  for (let i = 0; i < 64; i++) MD5_T[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) | 0;

  /** MD5 of a Uint8Array (or a part of it), as 32 lower-case hex digits. */
  function md5(data, start, end) {
    start = start || 0; end = end === undefined ? data.length : end;
    const n = end - start;
    let a0 = 0x67452301, b0 = 0xefcdab89 | 0, c0 = 0x98badcfe | 0, d0 = 0x10325476;
    const w = new Int32Array(16);
    const tail = new Uint8Array(128);          // last partial block + padding (at most two blocks)
    const full = n - (n % 64);
    const tl = n - full;
    tail.set(data.subarray(start + full, end));
    tail[tl] = 0x80;
    const tlen = (tl + 9 + 63) & ~63;
    const bits = n * 8;
    for (let k = 0; k < 8; k++) tail[tlen - 8 + k] = Math.floor(bits / 2 ** (8 * k)) & 0xff;
    const block = (buf, p) => {
      for (let k = 0; k < 16; k++, p += 4) w[k] = buf[p] | buf[p + 1] << 8 | buf[p + 2] << 16 | buf[p + 3] << 24;
      let a = a0, b = b0, c = c0, d = d0;
      for (let i = 0; i < 64; i++) {
        let f, g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        const t = d; d = c; c = b;
        const x = (a + f + MD5_T[i] + w[g]) | 0;
        b = (b + ((x << MD5_S[i]) | (x >>> (32 - MD5_S[i])))) | 0;
        a = t;
      }
      a0 = (a0 + a) | 0; b0 = (b0 + b) | 0; c0 = (c0 + c) | 0; d0 = (d0 + d) | 0;
    };
    for (let p = start; p < start + full; p += 64) block(data, p);
    for (let p = 0; p < tlen; p += 64) block(tail, p);
    let s = '';
    for (const v of [a0, b0, c0, d0]) for (let k = 0; k < 4; k++) s += ((v >>> (8 * k)) & 0xff).toString(16).padStart(2, '0');
    return s;
  }

  const toHex = (u8) => Array.from(u8, b => b.toString(16).padStart(2, '0')).join('');
  const equalAt = (buf, at, pat) => { for (let i = 0; i < pat.length; i++) if (buf[at + i] !== pat[i]) return false; return true; };
  const u32 = (b, at) => (b[at] | b[at + 1] << 8 | b[at + 2] << 16 | b[at + 3] << 24) >>> 0;

  // ------------------------------------------------------------------ strict JSON (RFC 8259) keeping number text
  // JSON.parse cannot tell 3 from 3.0 or 3e0, and accepts no way to reject them; the patch format needs JSON
  // integers only (BUILD.md, "Patch file"). Objects are null-prototype; a repeated key keeps the last value.
  class JNum { constructor(src) { this.src = src; } }

  function parseJSON(text) {
    let i = 0;
    const fail = (what) => { throw bad('patch file is not JSON: ' + what + ' at character ' + i); };
    const ws = () => { while (i < text.length && (text[i] === ' ' || text[i] === '\t' || text[i] === '\n' || text[i] === '\r')) i++; };
    const value = (depth) => {
      if (depth > 64) fail('nested too deeply');
      ws();
      const c = text[i];
      if (c === '{') {
        i++; const o = Object.create(null); ws();
        if (text[i] === '}') { i++; return o; }
        for (;;) {
          ws(); if (text[i] !== '"') fail('expected a member name');
          const k = string(); ws();
          if (text[i] !== ':') fail('expected ":"');
          i++; o[k] = value(depth + 1); ws();
          if (text[i] === ',') { i++; continue; }
          if (text[i] === '}') { i++; return o; }
          fail('expected "," or "}"');
        }
      }
      if (c === '[') {
        i++; const a = []; ws();
        if (text[i] === ']') { i++; return a; }
        for (;;) {
          a.push(value(depth + 1)); ws();
          if (text[i] === ',') { i++; continue; }
          if (text[i] === ']') { i++; return a; }
          fail('expected "," or "]"');
        }
      }
      if (c === '"') return string();
      if (text.startsWith('true', i)) { i += 4; return true; }
      if (text.startsWith('false', i)) { i += 5; return false; }
      if (text.startsWith('null', i)) { i += 4; return null; }
      const m = /^-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?/.exec(text.slice(i, i + 400));
      if (!m) fail('unexpected character');
      i += m[0].length;
      return new JNum(m[0]);
    };
    const string = () => {
      i++; let s = '';
      for (;;) {
        if (i >= text.length) fail('unterminated string');
        const c = text[i];
        if (c === '"') { i++; return s; }
        if (c < ' ') fail('control character in a string');
        if (c !== '\\') { s += c; i++; continue; }
        const e = text[i + 1];
        const simple = { '"': '"', '\\': '\\', '/': '/', b: '\b', f: '\f', n: '\n', r: '\r', t: '\t' }[e];
        if (simple !== undefined) { s += simple; i += 2; continue; }
        if (e === 'u' && /^[0-9A-Fa-f]{4}$/.test(text.slice(i + 2, i + 6))) {
          s += String.fromCharCode(parseInt(text.slice(i + 2, i + 6), 16)); i += 6; continue;
        }
        fail('bad escape');
      }
    };
    const v = value(0); ws();
    if (i !== text.length) fail('data after the value');
    return v;
  }

  // ------------------------------------------------------------------ patch file (SPEC 8, 11.4, 16)
  const has = (o, k) => Object.prototype.hasOwnProperty.call(o, k);
  const isObj = v => v !== null && typeof v === 'object' && !Array.isArray(v) && !(v instanceof JNum);
  const ADDR_RE = /^(?:0[xX])?([0-9A-Fa-f]+)$/;
  const HEX_RE = /^(?:[0-9A-Fa-f]{2})*$/;
  const MD5_RE = /^[0-9A-Fa-f]{32}$/;
  const INT_RE = /^-?(?:0|[1-9][0-9]*)$/;

  function getObj(p, k, where, required) {
    if (!has(p, k)) { if (required) throw bad(`${where}: member "${k}" missing`); return null; }
    if (!isObj(p[k])) throw bad(`${where}.${k}: not an object`);
    return p[k];
  }
  function getString(p, k, where, required) {
    if (!has(p, k)) { if (required) throw bad(`${where}: member "${k}" missing`); return ''; }
    if (typeof p[k] !== 'string') throw bad(`${where}.${k}: not a string`);
    return p[k];
  }
  function getMD5(p, k, where) {
    const s = getString(p, k, where, true);
    if (!MD5_RE.test(s)) throw bad(`${where}.${k}: not 32 hex digits`);
    return s.toLowerCase();
  }
  function asInt(v, where, lo, hi) {
    if (!(v instanceof JNum) || !INT_RE.test(v.src)) throw bad(`${where}: not an integer`);
    const digits = v.src.replace(/^-/, '');
    const n = digits.length > 15 ? (v.src[0] === '-' ? -Infinity : Infinity) : Number(v.src);
    if (n < lo || n > hi) throw bad(`${where}: ${v.src} outside ${lo}..${hi}`);
    return n === 0 ? 0 : n;   // -0 is 0
  }
  function getInt(p, k, where, def, lo, hi) { return has(p, k) ? asInt(p[k], where + '.' + k, lo, hi) : def; }

  /** `at` / `copy_from` (SPEC 8.2): hex digits, optional 0x / 0X; values above 2^52 saturate. null = malformed. */
  function parseAddress(s) {
    if (typeof s !== 'string') return null;
    const m = ADDR_RE.exec(s);
    if (!m) return null;
    const d = m[1].replace(/^0+/, '');
    if (d.length > 13) return ADDR_SATURATE;
    const v = d ? parseInt(d, 16) : 0;
    return v > ADDR_SATURATE ? ADDR_SATURATE : v;
  }
  function hexBytes(s) {
    const out = new Uint8Array(s.length / 2);
    for (let k = 0; k < out.length; k++) out[k] = parseInt(s.substr(2 * k, 2), 16);
    return out;
  }

  function parseOps(p, where) {
    if (!has(p, 'ops')) throw bad(`${where}: member "ops" missing`);
    if (!Array.isArray(p.ops)) throw bad(`${where}.ops: not an array`);
    return p.ops.map((op, n) => {
      const w = `${where}.ops[${n}]`;
      if (!isObj(op)) throw bad(`${w}: not an object`);
      if (!has(op, 'at')) throw bad(`${w}: member "at" missing`);
      const at = parseAddress(op.at);
      if (at === null) throw bad(`${w}.at: not a hex address string`);
      const hasHex = has(op, 'hex'), hasCopy = has(op, 'copy_from');
      if (hasHex === hasCopy) throw bad(`${w}: needs exactly one of "hex" and "copy_from"`);
      if (hasHex) {
        if (typeof op.hex !== 'string' || !HEX_RE.test(op.hex)) throw bad(`${w}.hex: not an even number of hex digits`);
        const data = hexBytes(op.hex);
        return { at, data, isCopy: false, len: data.length };
      }
      const src = parseAddress(op.copy_from);
      if (src === null) throw bad(`${w}.copy_from: not a hex address string`);
      if (!has(op, 'len')) throw bad(`${w}: copy op without "len"`);
      return { at, isCopy: true, copyFrom: src, len: asInt(op.len, w + '.len', 0, MAX_IMAGE) };
    });
  }

  /** Process step 1: read and check a patch file (Uint8Array or string). Throws Refusal BAD_PATCH. */
  function parsePatch(data) {
    let text = data;
    if (typeof data !== 'string') {
      if (data.length > MAX_PATCH_FILE) throw bad(`patch file larger than ${MAX_PATCH_FILE} bytes`);
      try { text = new TextDecoder('utf-8', { fatal: true }).decode(data); } catch (e) { throw bad('patch file is not UTF-8'); }
      if (text.charCodeAt(0) === 0xFEFF) throw bad('patch file is not JSON: byte-order mark');
    }
    const root = parseJSON(text);
    if (!isObj(root)) throw bad('patch file is not a JSON object');
    const p = { main: {}, bootstrap: null };
    p.name = getString(root, 'name', 'patch', false);
    p.description = getString(root, 'description', 'patch', false);
    p.main.loadAddress = getInt(root, 'load_address', 'patch', 0, 0, MAX_ADDRESS);
    p.main.imageSize = getInt(root, 'image_size', 'patch', -1, 0, MAX_IMAGE);
    const inp = getObj(root, 'input', 'patch', true);
    p.inputFile = getString(inp, 'file', 'input', false);
    p.inputMD5 = getMD5(inp, 'md5', 'input');
    p.inputMainMD5 = getMD5(inp, 'main_md5', 'input');
    const out = getObj(root, 'output', 'patch', true);
    p.outputMainMD5 = getMD5(out, 'main_md5', 'output');
    p.outputMD5 = getMD5(out, 'md5', 'output');
    p.main.ops = parseOps(root, 'patch');
    const b = getObj(root, 'bootstrap', 'patch', false);
    if (b) {
      p.bootstrap = {
        loadAddress: getInt(b, 'load_address', 'bootstrap', 0, 0, MAX_ADDRESS),
        imageSize: getInt(b, 'image_size', 'bootstrap', BOOT_LEN, 0, MAX_IMAGE),
      };
      p.bootstrap.ops = parseOps(b, 'bootstrap');
      p.bootstrap.inputMD5 = getMD5(b, 'input_md5', 'bootstrap');
      p.bootstrap.outputMD5 = getMD5(b, 'output_md5', 'bootstrap');
    }
    return p;
  }

  /** SPEC 8.3: working copy = original cut / zero-extended to size, ops in order; copy ops read the original. */
  function applyOps(original, sec, size, what) {
    const work = new Uint8Array(size);
    work.set(original.length > size ? original.subarray(0, size) : original);
    sec.ops.forEach((op, n) => {
      const off = op.at - sec.loadAddress;
      if (off < 0 || off + op.len > size) {
        throw refuse('OP_RANGE', `${what} op ${n} writes [${hex32(op.at)}, +${op.len}) outside [${hex32(sec.loadAddress)}, ${hex32(sec.loadAddress + size)})`);
      }
      if (!op.isCopy) { work.set(op.data, off); return; }
      const src = op.copyFrom - sec.loadAddress;
      if (src < 0 || src + op.len > original.length) {
        throw refuse('OP_RANGE', `${what} op ${n} copies [${hex32(op.copyFrom)}, +${op.len}) from outside the official ${what}`);
      }
      work.set(original.subarray(src, src + op.len), off);
    });
    return work;
  }

  // ------------------------------------------------------------------ container (SPEC 3, 4, 5, 10)
  /** V of a container (SPEC 4.2): sum of the header's version field mod 256 (0x9B for 705E140, 0xA0 for 705J140). */
  function scrambleInitFor(data) {
    let v = 0;
    for (let k = VERSION_AT; k < VERSION_AT + VERSION_LEN; k++) v += data[k];
    return v & 0xff;
  }

  /** c[n] = p[n] xor ((p[n-1] + n - K) mod 256), n = file offset from S, p[S-1] = V (SPEC 4.1). */
  function scramble(body, v) {
    const out = new Uint8Array(body.length);
    let p = v, k = HEADER_LEN - SCRAMBLE_KEY;
    for (let i = 0; i < body.length; i++) { const b = body[i]; out[i] = b ^ ((p + k) & 0xff); p = b; k++; }
    return out;
  }
  function descramble(stored, v) {
    const out = new Uint8Array(stored.length);
    let p = v, k = HEADER_LEN - SCRAMBLE_KEY;
    for (let i = 0; i < stored.length; i++) { p = stored[i] ^ ((p + k) & 0xff); out[i] = p; k++; }
    return out;
  }

  /** Process step 3: the checks of SPEC 10.1 and the descrambled body. Throws Refusal CONTAINER. */
  function openContainer(data) {
    if (data.length < DOMAIN_END + DIGEST_LEN) {
      throw refuse('CONTAINER', `file is ${data.length} bytes, shorter than header + domain + digest (${DOMAIN_END + DIGEST_LEN})`);
    }
    const dl = u32(data, DOMAIN_LEN_FIELD);
    if (dl !== DOMAIN_LEN) throw refuse('CONTAINER', `header domain length ${hex32(dl)}, expected ${hex32(DOMAIN_LEN)}`);
    const domain = data.subarray(HEADER_LEN, DOMAIN_END);
    const sum = md5(domain);
    const stored = toHex(data.subarray(DOMAIN_END, DOMAIN_END + DIGEST_LEN));
    if (sum !== stored) throw refuse('CONTAINER', `domain digest does not verify (found ${stored}, computed ${sum})`);
    const init = scrambleInitFor(data);
    const body = descramble(domain, init);
    if (!equalAt(body, 0, ARM_VECTORS)) throw refuse('CONTAINER', 'descrambled body does not start with the ARM vector pattern');
    if (!equalAt(body, TAG_AT, TAG)) throw refuse('CONTAINER', `bootstrap A/B tag not found at body ${hex32(TAG_AT)}`);
    const P = u32(body, MAIN_AT), U = u32(body, MAIN_AT + 4);
    if (!(P > 0 && 8 + P <= SLOT_LEN)) throw refuse('CONTAINER', `main header packed length ${P} out of range`);
    if (!(U > 0 && U <= MAX_IMAGE)) throw refuse('CONTAINER', `main header image length ${U} out of range`);
    for (let k = STREAM_AT + P; k < SLOT_END; k++) {
      if (body[k] !== 0xFF) throw refuse('CONTAINER', 'main slot fill after the packed stream is not all 0xFF');
    }
    if (body[SLOT_END] === 0xFF) throw refuse('CONTAINER', `body byte ${hex32(SLOT_END)} (start of the fixed region) is 0xFF`);
    return { data, body, packedLen: P, imageLen: U, init };
  }

  // ------------------------------------------------------------------ LZSS (SPEC 6)
  const LZ_START = 0xFEE, LZ_MIN = 3, LZ_MAX = 18, LZ_MAXDIST = 4095, LZ_MAXCAND = 256;

  /** SPEC 6.2: n image bytes from the stream; window byte q read after k bytes = out[k - d], negative = 0x00. */
  function decode(stream, n) {
    const out = new Uint8Array(n);
    let pos = 0, k = 0;
    const len = stream.length;
    while (k < n) {
      if (pos >= len) throw new Error(`stream ends after ${pos} bytes, ${k} of ${n} image bytes produced`);
      const ctrl = stream[pos++];
      for (let bit = 0; bit < 8 && k < n; bit++) {
        if ((ctrl >> bit) & 1) {
          if (pos >= len) throw new Error(`stream ends inside a literal at ${pos}`);
          out[k++] = stream[pos++];
          continue;
        }
        if (pos + 2 > len) throw new Error(`stream ends inside a reference at ${pos}`);
        const x = stream[pos], y = stream[pos + 1];
        pos += 2;
        const q = x | ((y & 0xF0) << 4);
        let l = (y & 0x0F) + LZ_MIN;
        if (l > n - k) l = n - k;
        let d = (LZ_START + k - q) & 0xFFF;
        if (d === 0) d = 4096;
        const m = k - d;
        for (let t = 0; t < l; t++) { const s = m + t; out[k + t] = s >= 0 ? out[s] : 0; }
        k += l;
      }
    }
    return { image: out, used: pos };
  }

  /**
   * SPEC 6.3 encoder as a generator: yields the number of image bytes done now and then, returns the stream
   * (Uint8Array) or null as soon as it exceeds `limit` bytes (limit < 0: none).
   * head[key] = newest position with that 3-byte key + 1, link[j] = the previous one (+1). Positions are linked as
   * the parse passes them, so a chain walk gives j < r in decreasing order; the walk stops after 256 entries or at
   * i - j > 4095; a farther candidate replaces the best only if strictly longer (nearest first on ties).
   */
  function* encodeSteps(x, limit) {
    const n = x.length;
    const head = new Int32Array(1 << 24);
    const link = new Int32Array(n);
    const lastKey = n - LZ_MIN;
    let inserted = 0;
    const cap = limit >= 0 ? limit + 32 : n + (n >> 3) + 32;
    const out = new Uint8Array(cap);
    let olen = 0;
    let bestDist = 0;
    const best = (i) => {               // returns the length; the distance goes to bestDist
      if (i > lastKey) return 0;
      const maxlen = n - i > LZ_MAX ? LZ_MAX : n - i;
      let bl = 0, bj = -1;
      let j = head[(x[i] << 16) | (x[i + 1] << 8) | x[i + 2]] - 1;
      for (let c = 0; j >= 0 && c < LZ_MAXCAND; c++) {
        if (i - j > LZ_MAXDIST) break;
        let l = 0;
        while (l < maxlen && x[j + l] === x[i + l]) l++;
        if (l > bl) { bl = l; bj = j; if (l === maxlen) break; }
        j = link[j] - 1;
      }
      bestDist = bl ? i - bj : 0;
      return bl;
    };
    let ctrlAt = -1, nitems = 8, produced = 0, nextYield = 1 << 16;
    for (let i = 0; i < n;) {
      const l = best(i);
      const d = bestDist;
      let literal = true;
      if (l >= LZ_MIN) {
        literal = false;
        if (i + 1 < n && best(i + 1) > l) literal = true;
      }
      if (nitems === 8) { ctrlAt = olen; out[olen++] = 0; nitems = 0; }
      let step = 1;
      if (literal) {
        out[ctrlAt] |= 1 << nitems;
        out[olen++] = x[i];
      } else {
        const q = (LZ_START + produced - d) & 0xFFF;
        out[olen++] = q & 0xff;
        out[olen++] = ((q >> 8) << 4) | (l - LZ_MIN);
        step = l;
      }
      nitems++;
      produced += step;
      i += step;
      const stop = i < lastKey + 1 ? i : lastKey + 1;
      for (let p = inserted; p < stop; p++) {
        const h = (x[p] << 16) | (x[p + 1] << 8) | x[p + 2];
        link[p] = head[h];
        head[h] = p + 1;
      }
      if (i > inserted) inserted = i;
      if (limit >= 0 && olen > limit) return null;
      if (i >= nextYield) { nextYield = i + (1 << 16); yield i; }
    }
    return out.slice(0, olen);
  }

  function drive(gen) { for (;;) { const r = gen.next(); if (r.done) return r.value; } }
  function encode(x, limit) { return drive(encodeSteps(x, limit === undefined ? -1 : limit)); }

  /** SPEC 10.3 (step 9). Throws Refusal BOOTSTRAP_INVALID. */
  function checkBootstrap(boot, official) {
    if (boot.length !== BOOT_LEN) throw refuse('BOOTSTRAP_INVALID', `bootstrap is ${boot.length} bytes, must be ${hex32(BOOT_LEN)}`);
    if (!equalAt(boot, 0, ARM_VECTORS)) throw refuse('BOOTSTRAP_INVALID', 'bootstrap does not start with the ARM vector pattern');
    if (!equalAt(boot, TAG_AT, official.subarray(TAG_AT, TAG_AT + TAG.length))) {
      throw refuse('BOOTSTRAP_INVALID', `bootstrap A/B tag at ${hex32(TAG_AT)} changed: the updater would overwrite slot A`);
    }
  }

  const expect = (cls, what, want, got) => { if (want !== got) throw refuse(cls, `${what}: expected MD5 ${want}, found ${got}`); };

  // ------------------------------------------------------------------ process (SPEC 9), as a generator
  /**
   * Steps 2-11 with a parsed patch. Yields {step, frac} progress records; returns {output, report}. Throws Refusal.
   * `report` collects the SPEC 12 values in order.
   */
  function* runSteps(p, input) {
    const r = {};
    // 2.
    yield { step: 'input', frac: 0 };
    const inMD5 = md5(input);
    if (inMD5 !== p.inputMD5) {
      const name = p.inputFile || 'the official firmware file';
      throw refuse('INPUT_MD5', `input MD5 ${inMD5}, the patch was made for ${name} (MD5 ${p.inputMD5}). Download ${name} from Icom and use it unchanged.`);
    }
    // 3.-4.
    yield { step: 'container', frac: 0 };
    const c = openContainer(input);
    const d = c.data;
    r.in_container_size = d.length;
    r.in_container_md5 = inMD5;
    r.in_header_md5 = md5(d, 0, HEADER_LEN);
    r.in_domain_md5 = md5(d, HEADER_LEN, DOMAIN_END);
    r.in_digest = toHex(d.subarray(DOMAIN_END, DOMAIN_END + DIGEST_LEN));
    r.in_trailer_md5 = md5(d, DOMAIN_END + DIGEST_LEN);
    r.in_body_md5 = md5(c.body);
    r.in_bootstrap_md5 = md5(c.body, 0, BOOT_LEN);
    r.in_packed_len = c.packedLen;
    r.in_image_len = c.imageLen;
    r.in_packed_md5 = md5(c.body, STREAM_AT, STREAM_AT + c.packedLen);
    r.tail_md5 = md5(c.body, SLOT_END);
    yield { step: 'decode', frac: 0 };
    let img;
    try { img = decode(c.body.subarray(STREAM_AT, STREAM_AT + c.packedLen), c.imageLen).image; }
    catch (e) { throw refuse('CONTAINER', 'main image does not decode: ' + e.message); }
    if (!equalAt(img, 0, ARM_VECTORS)) throw refuse('CONTAINER', 'decoded main image does not start with the ARM vector pattern');
    r.main_md5 = md5(img);
    // 5.
    expect('MAIN_MD5', 'decoded official main image', p.inputMainMD5, r.main_md5);
    // 6.-7.
    const size = p.main.imageSize < 0 ? img.length : p.main.imageSize;
    const patched = applyOps(img, p.main, size, 'image');
    r.patched_main_md5 = md5(patched);
    r.patched_main_len = patched.length;
    expect('PATCHED_MAIN_MD5', 'patched main image', p.outputMainMD5, r.patched_main_md5);
    // 8.
    const official = c.body.subarray(0, BOOT_LEN);
    let boot = official;
    if (p.bootstrap) {
      expect('BOOTSTRAP_MD5', 'official bootstrap', p.bootstrap.inputMD5, r.in_bootstrap_md5);
      boot = applyOps(official, p.bootstrap, p.bootstrap.imageSize, 'bootstrap');
      r.patched_bootstrap_md5 = md5(boot);
      expect('PATCHED_BOOTSTRAP_MD5', 'patched bootstrap', p.bootstrap.outputMD5, r.patched_bootstrap_md5);
    }
    // 9.
    checkBootstrap(boot, official);
    // 10.
    const gen = encodeSteps(patched, SLOT_LEN - 8);
    let stream;
    for (;;) {
      const s = gen.next();
      if (s.done) { stream = s.value; break; }
      yield { step: 'compress', frac: s.value / patched.length };
    }
    if (stream === null) throw refuse('SLOT_OVERFLOW', `compressed image exceeds the main slot (${SLOT_LEN - 8} bytes for the stream)`);
    r.out_packed_len = stream.length;
    r.out_packed_md5 = md5(stream);
    // 11. (SPEC 10.2)
    yield { step: 'rebuild', frac: 0 };
    const body = new Uint8Array(DOMAIN_LEN);
    body.set(boot, 0);
    body.fill(0xFF, MAIN_AT, SLOT_END);
    const pl = stream.length, il = patched.length;
    for (let k = 0; k < 4; k++) { body[MAIN_AT + k] = (pl >>> (8 * k)) & 0xff; body[MAIN_AT + 4 + k] = (il >>> (8 * k)) & 0xff; }
    body.set(stream, STREAM_AT);
    body.set(c.body.subarray(SLOT_END), SLOT_END);
    const domain = scramble(body, c.init);
    const digest = md5(domain);
    const out = new Uint8Array(d.length);
    out.set(d.subarray(0, HEADER_LEN), 0);
    out.set(domain, HEADER_LEN);
    out.set(hexBytes(digest), DOMAIN_END);
    out.set(d.subarray(DOMAIN_END + DIGEST_LEN), DOMAIN_END + DIGEST_LEN);
    r.out_body_md5 = md5(body);
    r.out_bootstrap_md5 = md5(body, 0, BOOT_LEN);
    r.out_domain_md5 = digest;
    r.out_digest = digest;
    r.out_header_md5 = md5(out, 0, HEADER_LEN);
    r.out_trailer_md5 = md5(out, DOMAIN_END + DIGEST_LEN);
    yield { step: 'verify', frac: 0 };
    r.output_md5 = md5(out);
    r.output_size = out.length;
    expect('OUTPUT_MD5', 'rebuilt container', p.outputMD5, r.output_md5);
    return { output: out, report: r };
  }

  /** Steps 1-11, synchronous. Throws Refusal. */
  function run(patchData, input) { return drive(runSteps(parsePatch(patchData), input)); }

  /** Steps 2-11 in the browser: gives the page a chance to repaint between chunks. onProgress({step, frac}). */
  async function runAsync(patch, input, onProgress) {
    const gen = runSteps(patch, input);
    for (;;) {
      const s = gen.next();
      if (s.done) return s.value;
      if (onProgress) onProgress(s.value);
      await new Promise(res => setTimeout(res, 0));
    }
  }

  // ------------------------------------------------------------------ what is this file? (installer messages)
  /**
   * Looks at a file the user picked, before patching: returns {kind, region, md5} where kind is
   *  'match' (the MD5 equals one of the patches' input.md5; `patch` is that patch), 'zip' (an unzipped Icom download
   *  is needed), 'icom' (an IC-705 firmware container, but not the file of any patch: another version, or changed),
   *  'other' (not an IC-705 firmware file). region is 'E' / 'J' / '' from the header's version field.
   */
  function identify(data, patches) {
    const m = md5(data);
    for (const p of patches) if (p.inputMD5 === m) return { kind: 'match', patch: p, md5: m, region: regionOf(data) };
    if (data.length >= 4 && data[0] === 0x50 && data[1] === 0x4B && data[2] === 3 && data[3] === 4) return { kind: 'zip', md5: m, region: '' };
    if (data.length > DOMAIN_LEN_FIELD + 4 && u32(data, DOMAIN_LEN_FIELD) === DOMAIN_LEN && regionOf(data)) {
      return { kind: 'icom', md5: m, region: regionOf(data) };
    }
    return { kind: 'other', md5: m, region: '' };
  }
  // Icom's header version, e.g. "4.52" (Icom firmware 1.40) or "4.61" (1.41); '' if the file has none
  function headerVersion(data) {
    if (data.length < VERSION_AT + VERSION_LEN) return '';
    const v = String.fromCharCode.apply(null, data.subarray(VERSION_AT, VERSION_AT + VERSION_LEN));
    const m = /^(\d\.\d\d)-[A-Z]\d\d$/.exec(v);
    return m ? m[1] : '';
  }
  function regionOf(data) {
    if (data.length < VERSION_AT + VERSION_LEN) return '';
    const v = String.fromCharCode.apply(null, data.subarray(VERSION_AT, VERSION_AT + VERSION_LEN));
    const m = /^\d\.\d\d-([A-Z])\d\d$/.exec(v);
    return m ? m[1] : '';
  }

  return {
    CLASSES, Refusal, md5, parseJSON, parsePatch, parseAddress, applyOps, scrambleInitFor, scramble, descramble,
    openContainer, decode, encode, encodeSteps, checkBootstrap, runSteps, run, runAsync, identify, regionOf, headerVersion,
    constants: { HEADER_LEN, DOMAIN_LEN, DOMAIN_END, DIGEST_LEN, BOOT_LEN, SLOT_END, SLOT_LEN, TAG_AT, MAX_IMAGE },
  };
});
