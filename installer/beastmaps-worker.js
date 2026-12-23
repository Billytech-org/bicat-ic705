// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Web Worker for the billytech.org BEAST map maker: fetches public tiles straight from their sources (USGS The
// National Map, AWS Terrain Tiles; both send Access-Control-Allow-Origin: *), decodes them, and encodes them into
// the radio's formats with beastmaps.js. Nothing goes through billytech.org. One worker = one lane at one rate.
// In:  {type:'layer', layer, grid:[[z,x0,y0,nx,ny]...]}     -> {type:'tile', k, data}  (k: index in the pack; data
//      {type:'elev', z, x0, y0, nx, ny, n}                   -> {type:'etile', k, x, y, data}   null: no such tile)
//      {type:'cells', z, n, tiles:[[x,y]...]}                -> {type:'cells', tiles:[[x,y,data|null]...]}
//      {type:'ground', pts:[[lat,lon]...]}                   -> {type:'ground', m:[metres|null...]}
//      {type:'stop'}
// Out also: {type:'progress', done, total, missing, bytes}, {type:'done', ...}, {type:'error', detail}
importScripts('pako.min.js', 'beastmaps.js');
const BM = self.BeastMaps;
let stopped = false, next = 0;

async function slot(rate) {                       // polite rate: one request start every 1/rate s across the lane
  const now = Date.now(), t = Math.max(now, next); next = t + 1000 / rate;
  if (t > now) await new Promise(r => setTimeout(r, t - now));
}
async function fetchTile(url, rate) {             // -> Blob, or null when the source has no such tile
  for (let a = 0; a < 4; a++) {
    if (stopped) throw new Error('stopped');
    await slot(rate);
    try {
      const r = await fetch(url, { mode: 'cors', credentials: 'omit' });
      if (r.status === 404 || r.status === 400) return null;
      if (r.ok) { const b = await r.blob(); return b.size ? b : null; }
    } catch (e) { /* network: retry */ }
    await new Promise(r => setTimeout(r, 2000 + 3000 * a));
  }
  throw new Error('the tile server stopped answering (' + url.replace(/\/\d+\/\d+\/\d+(\.png)?$/, '/...') + ')');
}
const cv = new OffscreenCanvas(256, 256), cx = cv.getContext('2d', { willReadFrequently: true });
async function pixels(blob, size = 256) {         // RGBA 256x256; no colour management (terrain heights are data)
  const bmp = await createImageBitmap(blob, { colorSpaceConversion: 'none', premultiplyAlpha: 'none' });
  cx.clearRect(0, 0, 256, 256); cx.imageSmoothingEnabled = true; cx.imageSmoothingQuality = 'high';
  cx.drawImage(bmp, 0, 0, size, size); bmp.close();
  return new Uint8Array(cx.getImageData(0, 0, 256, 256).data.buffer);
}
async function reliefKids(z, x, y, rate) {        // USGS relief lacks some levels: build the tile from its 4 children
  const big = new OffscreenCanvas(512, 512), bx = big.getContext('2d'); let any = false;
  for (let i = 0; i < 4; i++) {
    const b = await fetchTile(BM.tileUrl('relief', z + 1, 2 * x + (i & 1), 2 * y + (i >> 1)), rate);
    if (!b) continue;
    const bmp = await createImageBitmap(b, { colorSpaceConversion: 'none' }); bx.drawImage(bmp, (i & 1) * 256, (i >> 1) * 256, 256, 256); bmp.close(); any = true;
  }
  if (!any) return null;
  cx.clearRect(0, 0, 256, 256); cx.imageSmoothingQuality = 'high'; cx.drawImage(big, 0, 0, 256, 256);
  return new Uint8Array(cx.getImageData(0, 0, 256, 256).data.buffer);
}

async function pool(jobs, width, fn) {           // a few requests in flight; the rate is held by slot()
  let i = 0;
  await Promise.all(Array.from({ length: width }, async () => { while (i < jobs.length && !stopped) { const j = i++; await fn(jobs[j], j); } }));
  if (stopped) throw new Error('stopped');
}

async function layerJob(layer, grid) {
  const L = BM.LAYERS[layer], rate = L.rate, jobs = [];
  for (const [z, x0, y0, nx, ny] of grid) for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) jobs.push([z, x0 + i, y0 + j]);
  let done = 0, missing = 0, bytes = 0, last = 0;
  await pool(jobs, 4, async ([z, x, y], k) => {
    const blob = await fetchTile(BM.tileUrl(layer, z, x, y), rate);
    let px = blob ? await pixels(blob) : layer === 'relief' && z < L.zmax ? await reliefKids(z, x, y, rate) : null;
    if (px) {
      let rgba;
      if (layer === 'height') rgba = BM.heightRender(BM.terrarium(px), z, y);
      else rgba = layer === 'relief' ? BM.reliefStretch(px) : px;
      const t = BM.encodeTile(BM.quantize(rgba), pako); bytes += t.length;
      postMessage({ type: 'tile', k, data: t.buffer }, [t.buffer]);
    } else { missing++; postMessage({ type: 'tile', k, data: null }); }
    done++;
    if (Date.now() - last > 250 || done === jobs.length) { last = Date.now(); postMessage({ type: 'progress', done, total: jobs.length, missing, bytes }); }
  });
  postMessage({ type: 'done', total: jobs.length, missing, bytes });
}

async function terrCells(z, x, y, n) {           // one terrarium tile -> ELEV cells (Int16Array), or null
  const b = await fetchTile(BM.tileUrl('elev', z, x, y), BM.LAYERS.height.rate);
  return b ? BM.elevCells(BM.terrarium(await pixels(b)), n) : null;
}
async function elevJob(z, x0, y0, nx, ny, n) {
  const jobs = []; for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) jobs.push([x0 + i, y0 + j]);
  let done = 0, missing = 0, last = 0;
  await pool(jobs, 4, async ([x, y], k) => {
    const c = await terrCells(z, x, y, n);
    if (c) postMessage({ type: 'etile', k, x, y, data: c.buffer }, [c.buffer]); else { missing++; postMessage({ type: 'etile', k, x, y, data: null }); }
    done++;
    if (Date.now() - last > 250 || done === jobs.length) { last = Date.now(); postMessage({ type: 'progress', done, total: jobs.length, missing, bytes: done * 2 * n * n }); }
  });
  postMessage({ type: 'done', total: jobs.length, missing });
}

onmessage = async function (ev) {
  const m = ev.data;
  if (m.type === 'stop') { stopped = true; return; }
  stopped = false;
  try {
    if (m.type === 'layer') await layerJob(m.layer, m.grid);
    else if (m.type === 'elev') await elevJob(m.z, m.x0, m.y0, m.nx, m.ny, m.n || 64);
    else if (m.type === 'cells') {
      const out = [];
      await pool(m.tiles, 4, async ([x, y]) => { const c = await terrCells(m.z, x, y, m.n || 64); out.push([x, y, c ? c.buffer : null]); });
      postMessage({ type: 'cells', tiles: out }, out.filter(t => t[2]).map(t => t[2]));
    } else if (m.type === 'ground') {             // mkrpt.ground: terrarium z13, nearest pixel
      const byTile = new Map(), res = [];
      for (const [la, lo] of m.pts) {
        const p = BM.pixelOf(la, lo, 13), key = p.tx + ',' + p.ty;
        if (!byTile.has(key)) { const b = await fetchTile(BM.tileUrl('elev', 13, p.tx, p.ty), BM.LAYERS.height.rate); byTile.set(key, b ? BM.terrarium(await pixels(b)) : null); }
        const e = byTile.get(key); res.push(e ? Math.round(e[p.py * 256 + p.px]) : null);
      }
      postMessage({ type: 'ground', m: res });
    }
  } catch (e) {
    postMessage({ type: 'error', detail: String(e && e.message || e) });
  }
};
