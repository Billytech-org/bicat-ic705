// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// BillyBEAST map packs, made in the browser (billytech.org/ham/icom/ic705/maps/) or in node (tests).
// Formats as the radio reads them and the PC tools write them (apps/beast/tools/mkmaps.py, bmap3.py, mkelev.py,
// mkrpt.py; reader: apps/beast/beast.c pk_probe / elev_at / rpt_file); line of sight as beast.c draw_los does it.
// Pure functions only: fetching and image decoding live in beastmaps-worker.js. Deflate: pako (MIT AND Zlib), passed in.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.BeastMaps = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  // ------------------------------------------------------------------ sources (all CORS-open, checked 2026-12-19)
  const USGS = 'https://basemap.nationalmap.gov/arcgis/rest/services/{s}/MapServer/tile/{z}/{y}/{x}';
  const TERRARIUM = 'https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png';
  const LAYERS = {   // id: BMAP layer byte; src: USGS service; rate: downloads per second (mkmaps.py defaults)
    topo:   { id: 1, name: 'TOPO',   src: 'USGSTopo',             rate: 8,  us: true,  kb: 26.7, zmax: 16 },
    sat:    { id: 2, name: 'SAT',    src: 'USGSImageryOnly',      rate: 8,  us: true,  kb: 29.6, zmax: 16 },
    relief: { id: 3, name: 'RELIEF', src: 'USGSShadedReliefOnly', rate: 8,  us: true,  kb: 9.0,  zmax: 14 },
    height: { id: 4, name: 'HEIGHT', src: null,                   rate: 20, us: false, kb: 14.0, zmax: 15 },
  };
  function tileUrl(layer, z, x, y) {
    if (layer === 'height' || layer === 'elev') return TERRARIUM.replace('{z}', z).replace('{x}', x).replace('{y}', y);
    return USGS.replace('{s}', LAYERS[layer].src).replace('{z}', z).replace('{y}', y).replace('{x}', x);
  }
  // Region ids BEAST knows (beast.c PKID): "HM" = home detail; states; US; NA.
  const REGIONS = 'HMUSNAALAKAZARCACOCTDEDCFLGAHIIAIDILINKSKYLAMEMDMAMIMNMSMOMTNENVNHNJNMNYNCNDOHOKORPARISCSDTNTXUTVTVAWAWVWIWY'
    .match(/../g);

  // ------------------------------------------------------------------ Web Mercator
  const MAXLAT = 85.0511287798;
  function tileXY(lat, lon, z) {                         // mkmaps.tile_xy: int() of the fractional tile coordinate
    lat = Math.max(-MAXLAT, Math.min(MAXLAT, lat));
    const n = 2 ** z, x = (lon + 180) / 360 * n;
    const y = (1 - Math.asinh(Math.tan(lat * Math.PI / 180)) / Math.PI) / 2 * n;
    return [Math.floor(x), Math.floor(y)];
  }
  function tileLat(y, z) { return Math.atan(Math.sinh(Math.PI * (1 - 2 * y / 2 ** z))) * 180 / Math.PI; }
  function tileLon(x, z) { return x / 2 ** z * 360 - 180; }
  function grid(S, W, N, E, z0, z1) {                     // per zoom: [z, x0, y0, nx, ny]
    const g = [];
    for (let z = z0; z <= z1; z++) {
      const [x0, y0] = tileXY(N, W, z), [x1, y1] = tileXY(S, E, z);
      g.push([z, x0, y0, x1 - x0 + 1, y1 - y0 + 1]);
    }
    return g;
  }
  const tileCount = g => g.reduce((a, r) => a + r[3] * r[4], 0);

  // ------------------------------------------------------------------ palette (mkmaps.palette): 6x7x6 cube + 4 greys
  const PAL = (() => {
    const c = [];
    for (let r = 0; r < 6; r++) for (let g = 0; g < 7; g++) for (let b = 0; b < 6; b++)
      c.push([Math.floor(r * 255 / 5), Math.floor(g * 255 / 6), Math.floor(b * 255 / 5)]);
    c.push([64, 64, 64], [128, 128, 128], [192, 192, 192], [224, 224, 224]);
    return c;
  })();
  const ARGB = PAL.map(([r, g, b]) => 0xF000 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4));
  function levelLut(levels) {                             // value 0..255 -> nearest level index (ties: lower)
    const t = new Uint8Array(256);
    for (let v = 0; v < 256; v++) {
      let bi = 0, bd = 1e9;
      levels.forEach((L, i) => { const d = Math.abs(v - L); if (d < bd) { bd = d; bi = i; } });
      t[v] = bi;
    }
    return t;
  }
  const LV5 = [0, 51, 102, 153, 204, 255], LV6 = [0, 42, 85, 127, 170, 212, 255];
  const LUT_R = levelLut(LV5), LUT_G = levelLut(LV6);
  function nearest(r, g, b) {                             // exact nearest of the 256 entries (cube is separable)
    const ri = LUT_R[r], gi = LUT_G[g], bi = LUT_R[b];
    let best = ri * 42 + gi * 6 + bi;
    let bd = (r - LV5[ri]) ** 2 + (g - LV6[gi]) ** 2 + (b - LV5[bi]) ** 2;
    for (let k = 252; k < 256; k++) {
      const p = PAL[k], d = (r - p[0]) ** 2 + (g - p[1]) ** 2 + (b - p[2]) ** 2;
      if (d < bd) { bd = d; best = k; }
    }
    return best;
  }
  // Floyd-Steinberg (7/16 3/16 5/16 1/16), left to right: RGBA (256 x 256) -> 65536 palette indices
  function quantize(rgba, w = 256, h = 256) {
    const out = new Uint8Array(w * h);
    let cur = new Float32Array((w + 2) * 3), nxt = new Float32Array((w + 2) * 3);
    const c8 = v => (v < 0 ? 0 : v > 255 ? 255 : Math.round(v));
    for (let y = 0; y < h; y++) {
      nxt.fill(0);
      for (let x = 0; x < w; x++) {
        const i = (y * w + x) * 4, e = (x + 1) * 3;
        const r = c8(rgba[i] + cur[e]), g = c8(rgba[i + 1] + cur[e + 1]), b = c8(rgba[i + 2] + cur[e + 2]);
        const k = nearest(r, g, b); out[y * w + x] = k;
        const p = PAL[k], er = [r - p[0], g - p[1], b - p[2]];
        for (let c = 0; c < 3; c++) {
          cur[e + 3 + c] += er[c] * 7 / 16; nxt[e - 3 + c] += er[c] * 3 / 16;
          nxt[e + c] += er[c] * 5 / 16; nxt[e + 3 + c] += er[c] / 16;
        }
      }
      const t = cur; cur = nxt; nxt = t;
    }
    return out;
  }
  // relief: one fixed contrast stretch for every tile (USGS shaded relief is mostly near white)
  function reliefStretch(rgba) {
    for (let i = 0; i < rgba.length; i++) if ((i & 3) !== 3) {
      const v = Math.trunc((rgba[i] - 120) * 255 / 135); rgba[i] = v < 0 ? 0 : v > 255 ? 255 : v;
    }
    return rgba;
  }

  // ------------------------------------------------------------------ terrain (AWS terrarium) and the HEIGHT render
  function terrarium(rgba) {                              // metres = R*256 + G + B/256 - 32768
    const e = new Float64Array(rgba.length / 4);
    for (let i = 0, j = 0; j < e.length; i += 4, j++) e[j] = rgba[i] * 256 + rgba[i + 1] + rgba[i + 2] / 256 - 32768;
    return e;
  }
  const RAMP = [[-1e9, [70, 120, 200]], [0.5, [110, 160, 100]], [200, [150, 185, 110]], [600, [205, 200, 130]],
    [1100, [190, 150, 100]], [1700, [150, 120, 100]], [2400, [170, 170, 170]], [3200, [245, 245, 245]]];
  function heightRender(e, z, y) {                        // mkmaps.height_render: hypsometric tint x hillshade
    const n = 256, lat = Math.atan(Math.sinh(Math.PI * (1 - 2 * (y + 0.5) / 2 ** z))) * 180 / Math.PI;
    const px = 156543.03 * Math.cos(lat * Math.PI / 180) / 2 ** z;
    const az = 315 * Math.PI / 180, alt = 45 * Math.PI / 180, out = new Uint8ClampedArray(n * n * 4);
    const at = (r, c) => e[r * n + c];
    for (let r = 0; r < n; r++) for (let c = 0; c < n; c++) {
      const gy = r === 0 ? (at(1, c) - at(0, c)) / px : r === n - 1 ? (at(n - 1, c) - at(n - 2, c)) / px : (at(r + 1, c) - at(r - 1, c)) / (2 * px);
      const gx = c === 0 ? (at(r, 1) - at(r, 0)) / px : c === n - 1 ? (at(r, n - 1) - at(r, n - 2)) / px : (at(r, c + 1) - at(r, c - 1)) / (2 * px);
      const slope = Math.atan(Math.hypot(gx, gy)), asp = Math.atan2(-gx, gy);
      let hs = Math.sin(alt) * Math.cos(slope) + Math.cos(alt) * Math.sin(slope) * Math.cos(az - asp);
      hs = hs < 0 ? 0 : hs > 1 ? 1 : hs;
      const v = at(r, c); let col = RAMP[RAMP.length - 1][1];
      if (v < RAMP[RAMP.length - 1][0]) for (let i = 0; i < RAMP.length - 1; i++) {
        const [lo, c0] = RAMP[i], [hi, c1] = RAMP[i + 1];
        if (v >= lo && v < hi) {
          let t = 0;
          if (lo > -1e8) { const l = Math.max(lo, -100); t = (v - l) / (hi - l); t = t < 0 ? 0 : t > 1 ? 1 : t; }
          col = [c0[0] * (1 - t) + c1[0] * t, c0[1] * (1 - t) + c1[1] * t, c0[2] * (1 - t) + c1[2] * t];
          break;
        }
      }
      const sh = v <= 0.5 ? 1 : 0.45 + 0.55 * hs, o = (r * n + c) * 4;
      for (let k = 0; k < 3; k++) { const q = col[k] * sh; out[o + k] = q < 0 ? 0 : q > 255 ? 255 : Math.trunc(q); }
      out[o + 3] = 255;
    }
    return out;
  }
  // ELEV tile (mkelev.py): n x n cell means of the 256 x 256 terrarium grid, rounded half to even, int16
  function roundHalfEven(v) { const f = Math.floor(v), d = v - f; return d > 0.5 ? f + 1 : d < 0.5 ? f : (f % 2 === 0 ? f : f + 1); }
  function elevCells(e, n = 64) {
    const k = 256 / n, out = new Int16Array(n * n);
    for (let i = 0; i < n; i++) for (let j = 0; j < n; j++) {
      let s = 0;
      for (let a = 0; a < k; a++) for (let b = 0; b < k; b++) s += e[(i * k + a) * 256 + j * k + b];
      const v = roundHalfEven(s / (k * k)); out[i * n + j] = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
    }
    return out;
  }

  // ------------------------------------------------------------------ BMAP v3 (bmap3.encode_tile) and its header
  const NBANDS = 16;
  function encodeTile(q, pako) {                          // 65536 indices -> 17 u32 band offsets + 16 raw-deflate bands
    const bands = [];
    for (let b = 0; b < NBANDS; b++) {
      const src = q.subarray(b * 4096, (b + 1) * 4096);
      const d = pako.deflateRaw(src, { level: 9, windowBits: 9, memLevel: 9 });
      const back = pako.inflateRaw(d, { windowBits: 9 });   // proves every distance fits the radio's 512-byte window
      if (back.length !== 4096 || back.some((v, i) => v !== src[i])) throw new Error('deflate band does not round-trip');
      bands.push(d);
    }
    let off = 4 * (NBANDS + 1); const total = off + bands.reduce((a, d) => a + d.length, 0);
    const out = new Uint8Array(total), dv = new DataView(out.buffer);
    bands.forEach((d, b) => { dv.setUint32(4 * b, off, true); out.set(d, off); off += d.length; });
    dv.setUint32(4 * NBANDS, off, true);
    return out;
  }
  // Pack layout: header 64 | palette 512 | zoom table 20 x zooms | index (u32 per tile, 0 = none) | tiles.
  // Returns the head (header, palette, zoom table) and where each zoom's index starts.
  function bmapHead(layer, g) {
    const L = LAYERS[layer], palOff = 64, ztOff = palOff + 512;
    let pos = ztOff + 20 * g.length; const idxPos = [];
    const head = new Uint8Array(pos), dv = new DataView(head.buffer);
    head.set([66, 77, 65, 80]);                           // "BMAP"
    dv.setUint16(4, 3, true); dv.setUint16(6, 256, true);
    head[8] = g[0][0]; head[9] = g[g.length - 1][0]; head[10] = L.id; head[11] = 16;
    for (let i = 0; i < L.name.length; i++) head[12 + i] = L.name.charCodeAt(i);
    dv.setUint32(28, palOff, true); dv.setUint32(32, ztOff, true);
    ARGB.forEach((v, i) => dv.setUint16(palOff + 2 * i, v, true));
    g.forEach(([z, x0, y0, nx, ny], i) => {
      const o = ztOff + 20 * i;
      dv.setUint32(o, x0, true); dv.setUint32(o + 4, y0, true); dv.setUint32(o + 8, nx, true); dv.setUint32(o + 12, ny, true);
      dv.setUint32(o + 16, pos, true); idxPos.push(pos); pos += 4 * nx * ny;
    });
    return { head, idxPos, dataStart: pos };
  }
  function elevHead(z, x0, y0, nx, ny, n = 64) {          // "BELV" v1; index at 64, tiles after it
    const h = new Uint8Array(64), dv = new DataView(h.buffer);
    h.set([66, 69, 76, 86]); dv.setUint16(4, 1, true); dv.setUint16(6, n, true); h[8] = z;
    dv.setUint32(12, x0, true); dv.setUint32(16, y0, true); dv.setUint32(20, nx, true); dv.setUint32(24, ny, true);
    dv.setUint32(28, 64, true);
    return h;
  }
  const u32le = arr => { const b = new Uint8Array(4 * arr.length), dv = new DataView(b.buffer); arr.forEach((v, i) => dv.setUint32(4 * i, v, true)); return b; };

  // ------------------------------------------------------------------ towers: RPT.TXT (mkrpt.py line format)
  function distM(a, b, c, d) { return Math.hypot((c - a) * 111195, (d - b) * 111195 * Math.cos(a * Math.PI / 180)); }
  const fix = (v, n) => (Math.round(v * 10 ** n) / 10 ** n).toFixed(n);
  function rptLine(t) {                                   // freq,offset,tone,call,lat,lon,ground_m,ant_agl_m,source,place
    const off = Number(t.offset || 0), offs = (off < 0 || Object.is(off, -0) ? '' : '+') + fix(off, 3);
    return [fix(Number(t.freq), 4), offs, t.tone || '', (t.call || '').toUpperCase(), fix(t.lat, 6), fix(t.lon, 6),
      Math.round(t.ground_m), Math.round(t.ant_agl_m), t.source, (t.place || '').replace(/,/g, ' ').slice(0, 24)].join(',');
  }
  function rptText(towers) {
    const head = ['# BillyBEAST towers: freq_MHz,offset_MHz,tone,call,lat,lon,ground_m,ant_agl_m,source,place',
      '# made at billytech.org/ham/icom/ic705/maps/ - source: O your antenna height, DOF:<ft> top of the FAA-listed',
      '# structure within 250 m (upper bound), EST 30 m assumed. ground_m: terrain at the position. Edit freely.'];
    return head.concat(towers.slice().sort((a, b) => a.freq - b.freq).map(rptLine)).join('\r\n') + '\r\n';
  }
  // A list the user brings: RPT.TXT itself, or a CSV with a header naming at least freq / lat / lon (call, offset,
  // tone, ant (m), place optional; common column names accepted).
  function parseTowerList(text) {
    const lines = text.replace(/\r/g, '').split('\n').filter(l => l.trim() && !l.startsWith('#'));
    if (!lines.length) return [];
    const split = l => { const o = []; let cur = '', q = false; for (const ch of l) { if (ch === '"') q = !q; else if (ch === ',' && !q) { o.push(cur.trim()); cur = ''; } else cur += ch; } o.push(cur.trim()); return o; };
    const first = split(lines[0]), isNum = s => s !== '' && !isNaN(Number(s));
    if (isNum(first[0]) && first.length >= 9 && isNum(first[4]) && isNum(first[5])) {       // RPT.TXT rows
      return lines.map(split).filter(f => f.length >= 9 && isNum(f[4])).map(f => ({ freq: +f[0], offset: +f[1] || 0, tone: f[2],
        call: f[3], lat: +f[4], lon: +f[5], ground_m: +f[6], ant_agl_m: +f[7], source: f[8], place: f[9] || '', given: true }));
    }
    const h = first.map(s => s.toLowerCase().replace(/[^a-z]/g, ''));
    const col = (...names) => h.findIndex(x => names.includes(x));
    const iF = col('freq', 'frequency', 'output', 'outputfrequency', 'outputfreq', 'freqmhz', 'rx'),
      iLa = col('lat', 'latitude'), iLo = col('lon', 'long', 'longitude', 'lng'), iC = col('call', 'callsign', 'repeatercallsign'),
      iO = col('offset', 'offsetmhz', 'shift'), iT = col('tone', 'ctcss', 'pl', 'uplinktone', 'accesstone'),
      iA = col('ant', 'antm', 'antagl', 'antaglm', 'antennaheight', 'antennaheightm', 'aglm'), iP = col('place', 'city', 'location', 'nearestcity');
    if (iF < 0 || iLa < 0 || iLo < 0) throw new Error('the list needs columns for frequency, latitude and longitude');
    return lines.slice(1).map(split).filter(f => isNum(f[iLa]) && isNum(f[iLo]) && isNum(f[iF])).map(f => ({
      freq: +f[iF], offset: iO >= 0 ? +f[iO] || 0 : 0, tone: iT >= 0 ? f[iT] : '', call: iC >= 0 ? f[iC] : '',
      lat: +f[iLa], lon: +f[iLo], ant_agl_m: iA >= 0 && isNum(f[iA]) ? +f[iA] : null, place: iP >= 0 ? f[iP] : '' }));
  }
  // FAA Digital Obstacle File rows near a box (DOF.CSV: LATDEC, LONDEC, TYPE, AGL ft, AMSL ft), mkrpt.py's types
  const DOF_TYPES = new Set(['TOWER', 'T-L TWR', 'ANTENNA', 'POLE', 'BLDG', 'TANK']);
  function parseDof(text, S, W, N, E) {
    const out = []; let i = text.indexOf('\n'); const hdr = text.slice(0, i).replace(/\r/g, '').split(',');
    const c = n => hdr.indexOf(n), iLa = c('LATDEC'), iLo = c('LONDEC'), iT = c('TYPE'), iA = c('AGL'), iM = c('AMSL');
    if (iLa < 0 || iLo < 0 || iA < 0) throw new Error('not the FAA DOF.CSV (no LATDEC / LONDEC / AGL columns)');
    while (i >= 0 && i < text.length) {
      const j = text.indexOf('\n', i + 1), line = text.slice(i + 1, j < 0 ? text.length : j); i = j;
      if (!line) continue;
      const f = line.split(','), la = +f[iLa], lo = +f[iLo];
      if (!(la >= S - 0.1 && la <= N + 0.1 && lo >= W - 0.1 && lo <= E + 0.1)) continue;
      if (!DOF_TYPES.has((f[iT] || '').trim())) continue;
      out.push([la, lo, parseInt(f[iA], 10), parseInt(f[iM], 10)]);
    }
    return out;
  }
  // Fill in what the user did not give: antenna height from an FAA structure within 250 m (upper bound), else 30 m.
  function placeTower(t, dof, groundAt) {
    const o = Object.assign({}, t);
    if (o.ground_m == null || isNaN(o.ground_m)) o.ground_m = groundAt(o.lat, o.lon);
    if (o.given) return o;
    if (o.ant_agl_m != null && !isNaN(o.ant_agl_m)) { o.source = 'O'; return o; }
    let best = null, bd = 1e9;
    for (const s of dof || []) { const d = distM(o.lat, o.lon, s[0], s[1]); if (d < bd) { bd = d; best = s; } }
    if (best && bd <= 250) { o.ant_agl_m = Math.round(best[2] * 0.3048); o.source = 'DOF:' + best[2]; }
    else { o.ant_agl_m = 30; o.source = 'EST'; }
    return o;
  }
  // terrarium pixel under a point at zoom z (mkrpt.ground: z 13, nearest pixel)
  function pixelOf(lat, lon, z) {
    const n = 2 ** z, x = (lon + 180) / 360 * n, s = Math.sin(lat * Math.PI / 180);
    const y = (0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI)) * n;
    return { tx: Math.floor(x), ty: Math.floor(y), px: Math.floor((x % 1) * 256), py: Math.floor((y % 1) * 256) };
  }

  // ------------------------------------------------------------------ line of sight (beast.c draw_los, gc)
  function gc(la1, lo1, la2, lo2) {                       // haversine km, initial bearing (degrees)
    const R = Math.PI / 180, p1 = la1 * R, p2 = la2 * R, dl = (lo2 - lo1) * R;
    const a = Math.min(1, Math.sin((p2 - p1) / 2) ** 2 + Math.cos(p1) * Math.cos(p2) * Math.sin(dl / 2) ** 2);
    const km = 2 * 6371 * Math.asin(Math.sqrt(a));
    const brg = (Math.atan2(Math.sin(dl) * Math.cos(p2), Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl)) / R + 360) % 360;
    return { km, brg: Math.round(brg) % 360 };
  }
  const NLOS = 120, K_EARTH = 1.3333, R_EARTH = 6371000, LAMBDA_APRS = 2.0763;   // 299.792458 / 144.39 MHz
  // me: {lat, lon, ant}; tower: {lat, lon, ground_m, ant_agl_m}; elevAt(lat, lon) -> metres or null (the ELEV grid)
  function lineOfSight(me, tower, elevAt, lambda = LAMBDA_APRS) {
    const { km, brg } = gc(me.lat, me.lon, tower.lat, tower.lon);
    if (km > 400) return { error: 'too far for a terrain profile (over 400 km)', km, brg };
    const g0 = elevAt(me.lat, me.lon), g1 = elevAt(tower.lat, tower.lon);
    if (g0 == null || g1 == null) return { error: 'no elevation data here: the ELEV layer must cover both ends', km, brg };
    const D = km * 1000, h0 = g0 + me.ant; let h1 = g1 + 2;
    const alt = tower.ground_m + tower.ant_agl_m; if (alt > g1 + 2) h1 = alt;   // the tower's antenna (RPT.TXT)
    const prof = []; let blocked = false, fres = false, worst = 1e9, wd = 0;
    for (let k = 0; k < NLOS; k++) {
      const f = k / (NLOS - 1), d = f * D;
      let e = elevAt(me.lat + (tower.lat - me.lat) * f, me.lon + (tower.lon - me.lon) * f); if (e == null) e = 0;
      const bulge = d * (D - d) / (2 * K_EARTH * R_EARTH), te = e + bulge;
      const los = h0 + (h1 - h0) * f, r1 = Math.sqrt(lambda * d * (D - d) / (D > 1 ? D : 1)), c = los - te;
      if (k > 0 && k < NLOS - 1) { if (c < 0) blocked = true; else if (c < 0.6 * r1) fres = true; if (c < worst) { worst = c; wd = d; } }
      prof.push({ d, ground: e, bulge, terrain: te, los, fresnel60: los - 0.6 * r1 });
    }
    const verdict = blocked ? 'BLOCKED by terrain' : fres ? 'Fresnel zone obstructed (weaker)' : 'CLEAR line of sight';
    return { km, brg, g0, g1, h0, h1, prof, blocked, fres, worst, wd, verdict };
  }
  // elevAt over ELEV cells (what the radio reads): tiles = Map key "x,y" -> Int16Array(n*n), zoom z
  function cellReader(tiles, z, n = 64) {
    return (lat, lon) => {
      const N2 = 2 ** z, gx = (lon + 180) / 360 * N2, s = Math.sin(Math.max(-1.484, Math.min(1.484, lat * Math.PI / 180)));
      const gy = (0.5 - 0.5 * Math.log((1 + s) / (1 - s)) / (2 * Math.PI)) * N2, tx = Math.floor(gx), ty = Math.floor(gy);
      const t = tiles.get(tx + ',' + ty); if (!t) return null;
      return t[Math.floor((gy - ty) * n) * n + Math.floor((gx - tx) * n)];
    };
  }

  function packText(id, made, layers, bbox) {             // PACK.TXT for the folder: what, where from, licences
    return ['# BillyBEAST map pack ' + id + ', made in the browser at billytech.org/ham/icom/ic705/maps/ on ' + made +
      (bbox ? '  bbox S,W,N,E ' + bbox.map(v => v.toFixed(4)).join(',') : '') + '  format BMAP v3',
      '# TOPO / SAT / RELIEF: USGS The National Map (public domain). HEIGHT / ELEV: AWS Terrain Tiles (Mapzen / AWS Open',
      '# Data; sources and attribution: https://github.com/tilezen/joerd/blob/master/docs/attribution.md). Towers: your list,',
      '# FAA Digital Obstacle File heights (public domain).', '# file  layer  zooms  tiles'].concat(layers).join('\r\n') + '\r\n';
  }

  return { LAYERS, REGIONS, tileUrl, tileXY, tileLat, tileLon, grid, tileCount, PAL, ARGB, nearest, quantize, reliefStretch,
    terrarium, heightRender, elevCells, roundHalfEven, encodeTile, bmapHead, elevHead, u32le, rptLine, rptText,
    parseTowerList, parseDof, placeTower, pixelOf, distM, gc, lineOfSight, cellReader, NLOS, K_EARTH, R_EARTH,
    LAMBDA_APRS, packText };
});
