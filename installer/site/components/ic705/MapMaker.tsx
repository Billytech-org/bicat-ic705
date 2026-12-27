'use client';
// BillyBEAST map maker: pick an area, build the radio's map packs (BMAP v3), ELEV.MAP and RPT.TXT in this browser.
// Tiles come straight from USGS The National Map and AWS Terrain Tiles (both CORS-open); billytech.org only serves
// this page and its scripts (public/ic705-maps/: beastmaps.js, beastmaps-worker.js, pako.min.js, copied from the IC705
// repo by tools/mksite_maps.py). Formats and line of sight are tested against the PC tools and beast.c
// (IC705 tests/installer/test_beastmaps.py).
// The area is the states ticked at the top of the page (StatePicker.tsx; lib/statemask.ts picks the tiles inside their
// outlines, plus a margin) or a box drawn on the map. The top zooms come down by themselves to keep each file under
// 4 GB and the lot on the card (lib/statemask.ts planZooms).
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { FILE_MAX, LayerPlan, MARGIN_M, Mask, STATES_URL, StateGeo, decodeStates, maskJobs, planZooms, stateMask, statesBox } from '@/lib/statemask';
import { STATE_NAME } from '@/lib/navpacks';
import { lockPick, useStatePick } from '@/lib/statepick';

const BASE = '/ic705-maps';
const V = '20261219';
type LKey = 'topo' | 'sat' | 'relief' | 'height';
type Cfg = Record<LKey, { on: boolean; z0: number; z1: number }> & { elev: { on: boolean; z: number } };
type Tower = { freq: number; offset: number; tone: string; call: string; lat: number; lon: number; ant_agl_m: number | null;
  place: string; ground_m?: number; source?: string; given?: boolean };
type Box = { S: number; W: number; N: number; E: number };
type Job = { name: string; done: number; total: number; missing: number; bytes: number; state: 'wait' | 'run' | 'ok' | 'err' };
type Los = any;

const LNAME: Record<LKey, string> = { topo: 'TOPO', sat: 'SAT', relief: 'RELIEF', height: 'HEIGHT' };
const LDESC: Record<LKey, string> = {
  topo: 'USGS topographic map: roads, names, contours. US only.',
  sat: 'USGS aerial imagery. US only.',
  relief: 'USGS shaded relief, grey hillshade. US only.',
  height: 'Coloured height with hillshade, made here from AWS terrain heights. Worldwide.',
};
const CAP_USGS = 50000, CAP_AWS = 100000, CAP_MEM = 1.5e9;
const CARD_USE = 0.95, CARD_RESERVE = 0.3e9;   // of a card's nominal size, what files get; kept for the apps and settings
const ELEV_KEEP = 20000;                       // ELEV tiles kept in this tab for step 5 after a build (8 KB each)
const C_TERR = '#d97706', C_LOS = '#0fa898', C_FRES = '#c026d3';   // validated on the dark surface (dataviz validator)

function loadScript(src: string): Promise<void> {
  return new Promise((res, rej) => {
    if (document.querySelector(`script[data-bt="${src}"]`)) return res();
    const s = document.createElement('script');
    s.src = src; s.async = true; s.dataset.bt = src;
    s.onload = () => res(); s.onerror = () => rej(new Error('could not load ' + src));
    document.head.appendChild(s);
  });
}
const mb = (n: number) => (n >= 1e9 ? `${(n / 1e9).toFixed(2)} GB` : n >= 1e6 ? `${(n / 1e6).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1e3))} KB`);
const dur = (s: number) => (s < 90 ? `${Math.ceil(s)} s` : s < 5400 ? `${Math.ceil(s / 60)} min` : `${(s / 3600).toFixed(1)} h`);

// ---------------------------------------------------------------- Web Mercator in world pixels
const wx = (lon: number, z: number) => (lon + 180) / 360 * 256 * 2 ** z;
const wy = (lat: number, z: number) => { const s = Math.sin(Math.max(-1.484, Math.min(1.484, lat * Math.PI / 180))); return (0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI)) * 256 * 2 ** z; };
const lonOf = (x: number, z: number) => x / (256 * 2 ** z) * 360 - 180;
const latOf = (y: number, z: number) => Math.atan(Math.sinh(Math.PI * (1 - 2 * y / (256 * 2 ** z)))) * 180 / Math.PI;

// ---------------------------------------------------------------- one output file, index filled in last
interface Sink { add(k: number, K: number, data: Uint8Array | null): void; finish(): Promise<number>; abort(): Promise<void> }
// Tiles arrive out of order (several requests in flight); they are written in grid order, as the PC tools write
// them, so the same tiles always make the same file. A null is a tile the source doesn't have.
// k: the worker's job number (0, 1, 2 ... in grid order); K: where the tile sits in the pack's index (= k for a box;
// for states the jobs skip the tiles outside them, which keep offset 0).
function inOrder(write: (K: number, d: Uint8Array) => void) {
  const pend = new Map<number, [number, Uint8Array | null]>(); let nk = 0;
  return (k: number, K: number, d: Uint8Array | null) => {
    pend.set(k, [K, d]);
    while (pend.has(nk)) { const [x, y] = pend.get(nk)!; pend.delete(nk); if (y) write(x, y); nk++; }
  };
}
async function makeSink(target: any, name: string, head: Uint8Array, idx: { pos: number; n: number }[], dataStart: number,
  saved: (name: string, blob: Blob) => void): Promise<Sink> {
  const total = idx.reduce((a, r) => a + r.n, 0), index = new Uint32Array(total);
  let pos = dataStart, q: Promise<void> = Promise.resolve(), err: any = null;
  const fill = () => { const b = new Uint8Array(dataStart); b.set(head); let k = 0;
    const dv = new DataView(b.buffer); for (const r of idx) for (let i = 0; i < r.n; i++, k++) dv.setUint32(r.pos + 4 * i, index[k], true); return b; };
  const grow = (k: number, n: number) => {
    if (pos + n > 0xFFFFFFFF) throw new Error(`${name} would pass 4 GB (FAT32 and the pack's 32-bit offsets stop there): fewer zooms or a smaller area`);
    index[k] = pos; pos += n;
  };
  if (target) {                                         // File System Access: stream to disk, seek back for the index
    const fh = await target.getFileHandle(name, { create: true }), w = await fh.createWritable({ keepExistingData: false });
    await w.write({ type: 'write', position: 0, data: new Uint8Array(dataStart) });
    return {
      add: inOrder((k, data) => { q = q.then(async () => { if (err) return; try { const at = pos; grow(k, data.length); await w.write({ type: 'write', position: at, data }); } catch (e) { err = e; } }); }),
      async finish() { await q; if (err) { await w.abort(); throw err; } await w.write({ type: 'write', position: 0, data: fill() }); await w.close(); return pos; },
      async abort() { await q; try { await w.abort(); } catch { /* closed */ } },
    };
  }
  const parts: Uint8Array[] = [];                       // no File System Access: in memory, then a download
  return {
    add: inOrder((k, data) => { if (err) return; try { grow(k, data.length); parts.push(data); } catch (e) { err = e; } }),
    async finish() { if (err) throw err; saved(name, new Blob([fill(), ...parts] as BlobPart[], { type: 'application/octet-stream' })); return pos; },
    async abort() { parts.length = 0; },
  };
}

// ---------------------------------------------------------------- FAA DOF: DAILY_DOF_CSV.ZIP or DOF.CSV
async function dofText(f: File): Promise<string> {
  const buf = new Uint8Array(await f.arrayBuffer());
  if (buf[0] !== 0x50 || buf[1] !== 0x4b) return new TextDecoder('latin1').decode(buf);
  const dv = new DataView(buf.buffer); let e = buf.length - 22;
  while (e > 0 && dv.getUint32(e, true) !== 0x06054b50) e--;
  if (e <= 0) throw new Error('not a zip file');
  let c = dv.getUint32(e + 16, true);
  for (let i = 0, n = dv.getUint16(e + 10, true); i < n; i++) {
    const meth = dv.getUint16(c + 10, true), csize = dv.getUint32(c + 20, true), nl = dv.getUint16(c + 28, true);
    const xl = dv.getUint16(c + 30, true), cl = dv.getUint16(c + 32, true), lo = dv.getUint32(c + 42, true);
    const name = new TextDecoder().decode(buf.subarray(c + 46, c + 46 + nl));
    if (/\.csv$/i.test(name)) {
      const ds = lo + 30 + dv.getUint16(lo + 26, true) + dv.getUint16(lo + 28, true), raw = buf.subarray(ds, ds + csize);
      if (meth === 0) return new TextDecoder('latin1').decode(raw);
      if (meth !== 8) throw new Error('unknown zip compression');
      const out = new Response(new Blob([raw]).stream().pipeThrough(new (window as any).DecompressionStream('deflate-raw')));
      return new TextDecoder('latin1').decode(await out.arrayBuffer());
    }
    c += 46 + nl + xl + cl;
  }
  throw new Error('no .CSV inside the zip');
}

// A number box that keeps what you type and hands the value over on Enter or when you leave it.
function NumField({ value, digits, onCommit, className, ...rest }: { value: number | null | undefined; digits: number;
  onCommit: (v: number) => void; className?: string; [k: string]: any }) {
  const [txt, setTxt] = useState(value == null ? '' : value.toFixed(digits)), focus = useRef(false);
  useEffect(() => { if (!focus.current) setTxt(value == null ? '' : value.toFixed(digits)); }, [value, digits]);
  const commit = () => { focus.current = false; const v = Number(txt); if (txt.trim() !== '' && isFinite(v)) onCommit(v); else setTxt(value == null ? '' : value.toFixed(digits)); };
  return <input {...rest} className={className} value={txt} inputMode="decimal" onFocus={() => { focus.current = true; }}
    onChange={e => setTxt(e.target.value)} onBlur={commit} onKeyDown={e => { if (e.key === 'Enter') (e.target as HTMLInputElement).blur(); }} />;
}

// ---------------------------------------------------------------- terrain profile (SVG, hover readout)
function Profile({ r }: { r: Los }) {
  const [hi, setHi] = useState<number | null>(null);
  const W = 640, H = 230, L = 48, R = 12, T = 14, B = 30, p = r.prof as any[];
  const lo = Math.min(...p.map(s => s.ground)), top = Math.max(...p.map(s => Math.max(s.terrain, s.los)));
  const span = Math.max(20, top - lo), step = [10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000].find(v => span / v <= 5) || 5000;
  const y0 = Math.floor((lo - 5) / step) * step, y1 = Math.ceil((top + 5) / step) * step, D = p[p.length - 1].d;
  const X = (d: number) => L + (d / D) * (W - L - R), Y = (v: number) => H - B - ((v - y0) / (y1 - y0)) * (H - T - B);
  const path = (f: (s: any) => number) => p.map((s, i) => `${i ? 'L' : 'M'}${X(s.d).toFixed(1)},${Y(f(s)).toFixed(1)}`).join('');
  const area = path(s => s.terrain) + `L${X(D)},${Y(y0)}L${X(0)},${Y(y0)}Z`;
  const ticks = Array.from({ length: Math.round((y1 - y0) / step) + 1 }, (_, i) => y0 + i * step), km = D / 1000;
  const xt = Array.from({ length: 6 }, (_, i) => (km * i) / 5);
  const h = hi == null ? null : p[hi];
  return (
    <div className="mt-3" data-testid="profile">
      <div className="flex gap-4 text-xs text-white/70 flex-wrap" aria-hidden>
        <span><i className="inline-block w-3 h-3 align-[-2px] mr-1 rounded-sm" style={{ background: C_TERR }} />Terrain + earth bulge</span>
        <span><i className="inline-block w-4 h-0.5 align-middle mr-1" style={{ background: C_LOS }} />Line of sight</span>
        <span><i className="inline-block w-4 align-middle mr-1 border-t-2 border-dashed" style={{ borderColor: C_FRES }} />60 % of the first Fresnel zone</span>
      </div>
      <svg viewBox={`0 0 ${W} ${H}`} className="w-full mt-1 select-none" role="img"
        aria-label={`Terrain profile, ${km.toFixed(1)} km: ${r.verdict}`}
        onMouseLeave={() => setHi(null)}
        onMouseMove={e => { const b = (e.currentTarget as SVGSVGElement).getBoundingClientRect(), x = ((e.clientX - b.left) / b.width) * W;
          setHi(Math.max(0, Math.min(p.length - 1, Math.round(((x - L) / (W - L - R)) * (p.length - 1))))); }}>
        {ticks.map(t => <g key={t}><line x1={L} x2={W - R} y1={Y(t)} y2={Y(t)} stroke="rgba(255,255,255,.08)" />
          <text x={L - 6} y={Y(t) + 4} textAnchor="end" fontSize="10" fill="rgba(255,255,255,.5)">{Math.round(t)}</text></g>)}
        {xt.map(t => <text key={t} x={X(t * 1000)} y={H - B + 16} textAnchor="middle" fontSize="10" fill="rgba(255,255,255,.5)">{t.toFixed(t < 10 ? 1 : 0)}</text>)}
        <text x={W - R} y={H - 2} textAnchor="end" fontSize="10" fill="rgba(255,255,255,.4)">km from you</text>
        <text x={4} y={T - 2} fontSize="10" fill="rgba(255,255,255,.4)">m</text>
        <path d={area} fill={C_TERR} fillOpacity={0.35} />
        <path d={path(s => s.terrain)} fill="none" stroke={C_TERR} strokeWidth={2} strokeLinejoin="round" />
        <path d={path(s => s.fresnel60)} fill="none" stroke={C_FRES} strokeWidth={2} strokeDasharray="5 4" />
        <path d={path(s => s.los)} fill="none" stroke={C_LOS} strokeWidth={2} />
        {r.worst < 1e8 && <circle cx={X(r.wd)} cy={Y(p.reduce((a: any, s: any) => (Math.abs(s.d - r.wd) < Math.abs(a.d - r.wd) ? s : a)).terrain)} r={4} fill="none" stroke="#fff" strokeWidth={2} />}
        {h && <g pointerEvents="none">
          <line x1={X(h.d)} x2={X(h.d)} y1={T} y2={H - B} stroke="rgba(255,255,255,.35)" />
          <rect x={Math.min(X(h.d) + 8, W - 178)} y={T} width={168} height={58} rx={6} fill="#0f1216" stroke="rgba(255,255,255,.2)" />
          <text x={Math.min(X(h.d) + 16, W - 170)} y={T + 16} fontSize="11" fill="#e8edf2">{(h.d / 1000).toFixed(2)} km</text>
          <text x={Math.min(X(h.d) + 16, W - 170)} y={T + 31} fontSize="11" fill="#b9c2cc">ground {Math.round(h.ground)} m + bulge {h.bulge.toFixed(1)} m</text>
          <text x={Math.min(X(h.d) + 16, W - 170)} y={T + 46} fontSize="11" fill="#b9c2cc">path {Math.round(h.los)} m · clear by {(h.los - h.terrain).toFixed(1)} m</text>
        </g>}
      </svg>
      <details className="text-xs text-white/60 mt-1">
        <summary className="cursor-pointer">The numbers (every 10th of the {p.length} samples)</summary>
        <table className="mt-1 w-full"><thead><tr className="text-white/40"><td>km</td><td>ground m</td><td>bulge m</td><td>path m</td><td>60 % Fresnel edge m</td><td>clearance m</td></tr></thead>
          <tbody>{p.filter((_, i) => i % 10 === 0 || i === p.length - 1).map(s => (
            <tr key={s.d}><td>{(s.d / 1000).toFixed(2)}</td><td>{Math.round(s.ground)}</td><td>{s.bulge.toFixed(1)}</td><td>{s.los.toFixed(1)}</td><td>{s.fresnel60.toFixed(1)}</td><td>{(s.los - s.terrain).toFixed(1)}</td></tr>))}</tbody></table>
      </details>
    </div>
  );
}

// the top zoom auto zoom chose, when it is below the one asked for
function Lowered({ r }: { r?: { want: number; z1: number; why?: string } }) {
  if (!r || r.z1 >= r.want) return null;
  return <span className="block whitespace-normal mt-1 text-amber-200/90 text-xs" data-testid="lowered">top zoom {r.z1} ({r.why})</span>;
}

// how the maps sit on the card, with the road pack from section 7 and room for the apps
function CardFit({ est, cardGB, road }: { est: { bytes: number; usable: number }; cardGB: number; road: number }) {
  const fits = est.bytes <= est.usable, pct = est.usable > 0 ? Math.min(100, (100 * est.bytes) / est.usable) : 100;
  return (
    <div className="mt-2" data-testid="cardfit" data-fits={fits ? '1' : '0'}>
      <div className="h-2 rounded bg-white/10 overflow-hidden" aria-hidden><div className={`h-full ${fits ? 'bg-accent' : 'bg-red-400'}`} style={{ width: `${pct}%` }} /></div>
      <p className={`mt-1 ${fits ? 'text-white/70' : 'text-red-300'}`}>
        {fits ? 'Fits' : 'Does not fit'} a {cardGB} GB card: these maps take about {mb(est.bytes)} of the {mb(Math.max(0, est.usable))} left for
        maps{road ? `, after the road pack (${mb(road)}) and` : ' after'} {mb(CARD_RESERVE)} for the apps and settings. A card holds a little
        less than its label says ({Math.round(CARD_USE * 100)} % counted here); maps already on it count too.
      </p>
    </div>
  );
}

export default function MapMaker() {
  const [ready, setReady] = useState(false), [loadErr, setLoadErr] = useState('');
  const BM = () => (window as any).BeastMaps;
  useEffect(() => {
    loadScript(`${BASE}/beastmaps.js?v=${V}`).then(() => setReady(true)).catch(e => setLoadErr(String(e.message || e)));
  }, []);

  // ---- map view
  const cvs = useRef<HTMLCanvasElement>(null), wrap = useRef<HTMLDivElement>(null);
  const view = useRef({ lat: 38.5, lon: -96, z: 4 });
  const [base, setBase] = useState<'topo' | 'sat' | 'height'>('topo');
  const [mode, setMode] = useState<'pan' | 'box' | 'tower' | 'me'>('pan');
  const [box, setBox] = useState<Box | null>(null);
  const [towers, setTowers] = useState<Tower[]>([]);
  const [me, setMe] = useState<{ lat: number; lon: number; ant: number } | null>(null);
  const [sel, setSel] = useState(-1);
  const [tick, setTick] = useState(0);
  const redraw = useCallback(() => setTick(t => t + 1), []);
  const tiles = useRef(new Map<string, any>());

  const [id, setId] = useState('HM');
  const [cfg, setCfg] = useState<Cfg>({
    topo: { on: true, z0: 8, z1: 15 }, sat: { on: true, z0: 8, z1: 15 }, relief: { on: false, z0: 8, z1: 13 },
    height: { on: true, z0: 8, z1: 13 }, elev: { on: true, z: 13 },
  });
  const [dof, setDof] = useState<Map<string, number[][]> | null>(null), [dofMsg, setDofMsg] = useState('');
  const [twMsg, setTwMsg] = useState('');
  const [jobs, setJobs] = useState<Job[]>([]), [log, setLog] = useState<string[]>([]), [busy, setBusy] = useState(false);
  const stopRef = useRef<() => void>(() => {});
  const elevTiles = useRef(new Map<string, Int16Array>()), elevZ = useRef(13);
  const [los, setLos] = useState<Los | null>(null), [losMsg, setLosMsg] = useState(''), [radioLambda, setRadioLambda] = useState(true);

  // ---- the area: the ticked states (outlines from public/ic705-states/) or the box
  const { ticked, roadBytes } = useStatePick();
  const [area, setArea] = useState<'states' | 'box'>('states');
  const [geo, setGeo] = useState<Record<string, StateGeo> | null>(null), [geoErr, setGeoErr] = useState('');
  const [cardGB, setCardGB] = useState(32), [auto, setAuto] = useState(true);
  useEffect(() => {
    fetch(STATES_URL).then(r => { if (!r.ok) throw new Error(`HTTP ${r.status}`); return r.json(); })
      .then(d => setGeo(decodeStates(d))).catch(e => setGeoErr(String(e?.message || e)));
  }, []);
  const geos = useMemo(() => (geo ? ticked.filter(t => geo[t]).sort().map(t => geo[t]) : []), [geo, ticked]);
  const byStates = area === 'states' && geos.length > 0;
  const masks = useRef(new Map<string, Mask>());
  const maskAt = useCallback((z: number) => {
    const key = geos.map(g => g.id).join(',') + '/' + z, m = masks.current; let r = m.get(key);
    if (!r) { r = stateMask(geos, z); m.set(key, r); if (m.size > 60) m.delete(m.keys().next().value as string); }
    return r;
  }, [geos]);

  // ---- tile drawing
  const tileImg = useCallback((layer: string, z: number, x: number, y: number) => {
    const key = `${layer}/${z}/${x}/${y}`, m = tiles.current; let t = m.get(key);
    if (t) return t.img;
    t = { img: null }; m.set(key, t);
    if (m.size > 600) for (const k of Array.from(m.keys()).slice(0, 200)) m.delete(k);
    const B = BM();
    if (layer === 'height') {
      fetch(B.tileUrl('height', z, x, y)).then(r => (r.ok ? r.blob() : null)).then(async b => {
        if (!b) return;
        const bmp = await createImageBitmap(b, { colorSpaceConversion: 'none' } as any), c = document.createElement('canvas');
        c.width = c.height = 256; const cx = c.getContext('2d', { willReadFrequently: true })!; cx.drawImage(bmp, 0, 0, 256, 256);
        const e = B.terrarium(cx.getImageData(0, 0, 256, 256).data), px = B.heightRender(e, z, y);
        cx.putImageData(new ImageData(new Uint8ClampedArray(px.buffer), 256, 256), 0, 0); t.img = c; redraw();
      }).catch(() => {});
    } else {
      const im = new Image(); im.onload = () => { t.img = im; redraw(); }; im.src = B.tileUrl(layer, z, x, y);
    }
    return null;
  }, [redraw]);

  useEffect(() => {
    if (!ready) return;
    const c = cvs.current, w = wrap.current; if (!c || !w) return;
    const dpr = window.devicePixelRatio || 1, Wd = w.clientWidth, Hd = 440;
    if (c.width !== Wd * dpr) { c.width = Wd * dpr; c.height = Hd * dpr; c.style.width = Wd + 'px'; c.style.height = Hd + 'px'; }
    const g = c.getContext('2d')!; g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.fillStyle = '#12161b'; g.fillRect(0, 0, Wd, Hd);
    const { lat, lon, z } = view.current, cxw = wx(lon, z) - Wd / 2, cyw = wy(lat, z) - Hd / 2;
    const zs = Math.min(z, base === 'height' ? 15 : 16), sc = 2 ** (z - zs), ts = 256 * sc;
    const n = 2 ** zs;
    for (let ty = Math.floor(cyw / ts); ty <= Math.floor((cyw + Hd) / ts); ty++) {
      if (ty < 0 || ty >= n) continue;
      for (let tx = Math.floor(cxw / ts); tx <= Math.floor((cxw + Wd) / ts); tx++) {
        const im = tileImg(base, zs, ((tx % n) + n) % n, ty);
        if (im) g.drawImage(im, tx * ts - cxw, ty * ts - cyw, ts, ts);
      }
    }
    const P = (la: number, lo: number) => [wx(lo, z) - cxw, wy(la, z) - cyw];
    if (area === 'states' && geos.length) {
      const sc2 = 256 * 2 ** z; g.beginPath();
      for (const st of geos) for (const r of st.rings) {
        for (let i = 0; i < r.length; i += 2) { const X = r[i] * sc2 - cxw, Y = r[i + 1] * sc2 - cyw; if (i) g.lineTo(X, Y); else g.moveTo(X, Y); }
        g.closePath();
      }
      g.fillStyle = 'rgba(45,212,191,.14)'; g.fill('evenodd'); g.strokeStyle = '#2dd4bf'; g.lineWidth = 1.5; g.stroke();
    }
    if (box && area === 'box') {
      const [x0, y0] = P(box.N, box.W), [x1, y1] = P(box.S, box.E);
      g.fillStyle = 'rgba(45,212,191,.12)'; g.fillRect(x0, y0, x1 - x0, y1 - y0);
      g.strokeStyle = '#2dd4bf'; g.lineWidth = 2; g.strokeRect(x0, y0, x1 - x0, y1 - y0);
    }
    if (me && sel >= 0 && towers[sel]) {
      const [a, b] = P(me.lat, me.lon), [c2, d] = P(towers[sel].lat, towers[sel].lon);
      g.strokeStyle = '#fff'; g.lineWidth = 4; g.beginPath(); g.moveTo(a, b); g.lineTo(c2, d); g.stroke();
      g.strokeStyle = C_LOS; g.lineWidth = 2; g.stroke();
    }
    g.font = '11px sans-serif';
    towers.forEach((t, i) => {
      const [x, y] = P(t.lat, t.lon); if (x < -20 || y < -20 || x > Wd + 20 || y > Hd + 20) return;
      g.fillStyle = i === sel ? '#2dd4bf' : '#f8fafc'; g.strokeStyle = '#0a0c0f'; g.lineWidth = 2;
      g.beginPath(); g.moveTo(x, y - 8); g.lineTo(x + 6, y + 4); g.lineTo(x - 6, y + 4); g.closePath(); g.stroke(); g.fill();
      if (z >= 9) { g.strokeText(t.freq ? t.freq.toFixed(3) : '?', x + 8, y + 4); g.fillText(t.freq ? t.freq.toFixed(3) : '?', x + 8, y + 4); }
    });
    if (me) {
      const [x, y] = P(me.lat, me.lon);
      g.fillStyle = '#2dd4bf'; g.strokeStyle = '#0a0c0f'; g.lineWidth = 3; g.beginPath(); g.arc(x, y, 6, 0, 7); g.stroke(); g.fill();
    }
    g.fillStyle = 'rgba(10,12,15,.7)'; g.fillRect(Wd - 250, Hd - 16, 250, 16); g.fillStyle = 'rgba(255,255,255,.7)'; g.font = '10px sans-serif';
    g.fillText(base === 'height' ? 'Heights: AWS Terrain Tiles (Mapzen, USGS, SRTM)' : 'Map: USGS The National Map', Wd - 244, Hd - 4);
  }, [ready, tick, base, box, towers, me, sel, tileImg, area, geos]);

  // ---- map input
  const drag = useRef<{ x: number; y: number; lat: number; lon: number; moved: boolean; box?: boolean } | null>(null);
  const evLatLon = (e: { clientX: number; clientY: number }) => {
    const c = cvs.current!, b = c.getBoundingClientRect(), { lat, lon, z } = view.current;
    const X = wx(lon, z) + (e.clientX - b.left - b.width / 2), Y = wy(lat, z) + (e.clientY - b.top - b.height / 2);
    return { lat: latOf(Y, z), lon: lonOf(X, z) };
  };
  const onDown = (e: React.PointerEvent) => {
    (e.target as Element).setPointerCapture(e.pointerId);
    const p = evLatLon(e); drag.current = { x: e.clientX, y: e.clientY, ...p, moved: false, box: mode === 'box' && !e.shiftKey };
  };
  const onMove = (e: React.PointerEvent) => {
    const d = drag.current; if (!d) return;
    if (Math.abs(e.clientX - d.x) + Math.abs(e.clientY - d.y) > 3) d.moved = true;
    if (d.box) { const p = evLatLon(e); setArea('box'); setBox({ S: Math.min(d.lat, p.lat), N: Math.max(d.lat, p.lat), W: Math.min(d.lon, p.lon), E: Math.max(d.lon, p.lon) }); return; }
    const v = view.current, z = v.z;
    v.lon = lonOf(wx(v.lon, z) - (e.clientX - d.x), z); v.lat = latOf(wy(v.lat, z) - (e.clientY - d.y), z);
    d.x = e.clientX; d.y = e.clientY; redraw();
  };
  const onUp = (e: React.PointerEvent) => {
    const d = drag.current; drag.current = null; if (!d || d.moved) return;
    const p = evLatLon(e);
    if (mode === 'me') setMe(m => ({ lat: p.lat, lon: p.lon, ant: m?.ant ?? 2 }));
    else if (mode === 'tower') { setTowers(t => [...t, { freq: 0, offset: 0, tone: '', call: '', lat: p.lat, lon: p.lon, ant_agl_m: null, place: '' }]); setSel(towers.length); }
    else {                                                // pan mode: tap a tower to pick it for the LOS check
      const z = view.current.z; let best = -1, bd = 12;
      towers.forEach((t, i) => { const dd = Math.hypot(wx(t.lon, z) - wx(p.lon, z), wy(t.lat, z) - wy(p.lat, z)); if (dd < bd) { bd = dd; best = i; } });
      if (best >= 0) setSel(best);
    }
  };
  const zoomBy = (dz: number, at?: { clientX: number; clientY: number }) => {
    const v = view.current, nz = Math.max(3, Math.min(17, v.z + dz)); if (nz === v.z) return;
    if (at) { const p = evLatLon(at), c = cvs.current!.getBoundingClientRect(), ox = at.clientX - c.left - c.width / 2, oy = at.clientY - c.top - c.height / 2;
      v.lon = lonOf(wx(p.lon, nz) - ox, nz); v.lat = latOf(wy(p.lat, nz) - oy, nz); }
    v.z = nz; redraw();
  };
  useEffect(() => {
    const c = cvs.current; if (!c) return;
    const h = (e: WheelEvent) => { e.preventDefault(); zoomBy(e.deltaY < 0 ? 1 : -1, e); };
    c.addEventListener('wheel', h, { passive: false }); return () => c.removeEventListener('wheel', h);
  });
  useEffect(() => { const h = () => redraw(); window.addEventListener('resize', h); return () => window.removeEventListener('resize', h); }, [redraw]);
  const goTo = (lat: number, lon: number, z: number) => { view.current = { lat, lon, z }; redraw(); };
  const fitBox = (b: Box) => {
    const Wd = wrap.current?.clientWidth || 600; let z = 17;
    while (z > 3 && (wx(b.E, z) - wx(b.W, z) > Wd - 40 || wy(b.S, z) - wy(b.N, z) > 400)) z--;
    goTo((b.S + b.N) / 2, (b.W + b.E) / 2, z);
  };

  // ticking states: the area follows them, the view shows them, the pack is named after the first one
  const tickKey = geos.map(g => g.id).join(',');
  useEffect(() => {
    if (!ready || !geos.length) return;
    setArea('states'); const [S, W, N, E] = statesBox(geos); fitBox({ S, W, N, E });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [ready, tickKey]);
  useEffect(() => {                                     // a box gets HM again, unless you named it yourself
    if (area === 'states' && geos.length) setId(i => (geos.length === 1 ? geos[0].id : geos.some(g => g.id === i) ? i : geos[0].id));
    else if (area === 'box') setId(i => (geos.some(g => g.id === i) ? 'HM' : i));
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [tickKey, area]);

  // ---- estimate and the top zooms (lib/statemask.ts planZooms)
  const fsa = typeof window !== 'undefined' && 'showDirectoryPicker' in window;
  const est = useMemo(() => {
    if (!ready) return null;
    const B = BM();
    let st: (z: number) => { tiles: number; rect: number }, bx: (z: number) => number, bbox: [number, number, number, number];
    if (byStates) {
      bbox = statesBox(geos);
      st = z => { const m = maskAt(z); return { tiles: m.count, rect: m.nx * m.ny }; };
    } else if (box && area === 'box') {
      bbox = [box.S, box.W, box.N, box.E];
      st = z => { const r = B.grid(box.S, box.W, box.N, box.E, z, z)[0]; return { tiles: r[3] * r[4], rect: r[3] * r[4] }; };
    } else return null;
    bx = z => { const r = B.grid(bbox[0], bbox[1], bbox[2], bbox[3], z, z)[0]; return r[3] * r[4]; };
    const base = { z1: 0, tiles: 0, boxTiles: 0, bytes: 0 };
    const layers: LayerPlan[] = [
      ...(['topo', 'sat', 'relief', 'height'] as LKey[]).map(k => ({ ...base, key: k, file: LNAME[k] + '.MAP', on: cfg[k].on && cfg[k].z1 >= cfg[k].z0,
        z0: cfg[k].z0, want: cfg[k].z1, kb: B.LAYERS[k].kb, aws: k === 'height' })),
      { ...base, key: 'elev', file: 'ELEV.MAP', on: cfg.elev.on, z0: cfg.elev.z, want: cfg.elev.z, kb: 8.192, aws: true },
    ];
    const usable = Math.max(0, cardGB * 1e9 * CARD_USE - CARD_RESERVE - roadBytes);
    const plan = planZooms(layers, st, bx, { card: usable, usgsTiles: CAP_USGS, awsTiles: CAP_AWS, mem: fsa ? Infinity : CAP_MEM }, auto)
      .filter(l => l.on).map(l => {
        const nz = l.key === 'elev' ? 1 : l.z1 - l.z0 + 1, boxBytes = l.key === 'elev' ? 64 + l.boxTiles * (4 + 8192) : 576 + 20 * nz + l.boxTiles * (4 + l.kb * 1000);
        return { ...l, boxBytes, secs: l.tiles / (l.key === 'elev' ? 20 : B.LAYERS[l.key].rate) };
      });
    const usgs = plan.filter(r => !r.aws), aws = plan.filter(r => r.aws), sum = (a: typeof plan, f: (r: typeof plan[0]) => number) => a.reduce((x, r) => x + f(r), 0);
    return { rows: plan, bbox, usable, usgsTiles: sum(usgs, r => r.tiles), awsTiles: sum(aws, r => r.tiles), bytes: sum(plan, r => r.bytes),
      boxBytes: sum(plan, r => r.boxBytes), secs: Math.max(sum(usgs, r => r.secs), sum(aws, r => r.secs)), states: byStates };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [ready, box, cfg, byStates, area, maskAt, cardGB, auto, roadBytes, fsa]);
  const tooBig = est ? est.rows.filter(r => r.bytes > FILE_MAX) : [];
  const over = est && (est.usgsTiles > CAP_USGS || est.awsTiles > CAP_AWS || (!fsa && est.bytes > CAP_MEM) || tooBig.length > 0);

  // ---- towers
  async function loadTowers(f?: File) {
    if (!f) return;
    try { const rows = BM().parseTowerList(await f.text()); setTowers(t => [...t, ...rows]); setTwMsg(`${rows.length} towers read from ${f.name}`); }
    catch (e: any) { setTwMsg('Could not read the list: ' + (e.message || e)); }
  }
  async function loadDof(f?: File) {
    if (!f) return;
    setDofMsg('Reading ' + f.name + ' ...');
    try {
      const rows = BM().parseDof(await dofText(f), -90, -180, 90, 180), m = new Map<string, number[][]>();
      for (const r of rows) { const k = Math.floor(r[0] * 100) + ',' + Math.floor(r[1] * 100); (m.get(k) || m.set(k, []).get(k)!).push(r); }
      setDof(m); setDofMsg(`${rows.length.toLocaleString()} towers, masts, buildings and tanks from the FAA file`);
    } catch (e: any) { setDofMsg('Could not read it: ' + (e.message || e)); }
  }
  const near = (la: number, lo: number) => {
    if (!dof) return [];
    const a = Math.floor(la * 100), b = Math.floor(lo * 100), o: number[][] = [];
    for (let i = -1; i <= 1; i++) for (let j = -1; j <= 1; j++) o.push(...(dof.get(a + i + ',' + (b + j)) || []));
    return o;
  };
  const gwork = useRef<Worker | null>(null);
  function worker() { return new Worker(`${BASE}/beastmaps-worker.js?v=${V}`); }
  function ask(w: Worker, msg: any, want: string): Promise<any> {
    return new Promise((res, rej) => {
      w.onmessage = ev => { if (ev.data.type === want) res(ev.data); else if (ev.data.type === 'error') rej(new Error(ev.data.detail)); };
      w.postMessage(msg);
    });
  }
  async function placed(list: Tower[]): Promise<Tower[]> {      // ground height (terrarium z13) + antenna height
    const B = BM(), need = list.filter(t => t.ground_m == null || isNaN(t.ground_m as number));
    const gm = new Map<Tower, number | null>();
    if (need.length) {
      gwork.current = gwork.current || worker();
      const r = await ask(gwork.current, { type: 'ground', pts: need.map(t => [t.lat, t.lon]) }, 'ground');
      need.forEach((t, i) => gm.set(t, r.m[i]));
    }
    return list.map(t => B.placeTower(t, near(t.lat, t.lon), () => gm.get(t) ?? 0));
  }
  const setT = (i: number, k: keyof Tower, v: any) => setTowers(ts => ts.map((t, j) => (j === i ? { ...t, [k]: v, given: false, ground_m: k === 'lat' || k === 'lon' ? undefined : t.ground_m } : t)));

  // ---- build
  async function build() {
    const B = BM(); if (!est) return;
    const sts = est.states, bb = est.bbox;
    setBusy(true); lockPick(true); setLog([]); setLos(null);
    const say = (s: string) => setLog(l => [...l, s]);
    const workers: Worker[] = [], sinks: Sink[] = [];
    let stopped = false;
    stopRef.current = () => { stopped = true; workers.forEach(w => w.postMessage({ type: 'stop' })); };
    const saved = (name: string, blob: Blob) => {
      const a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = name; a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 120000); say(`${name}: ${mb(blob.size)} downloaded`);
    };
    try {
      let dir: any = null;
      if (fsa) {
        const root = await (window as any).showDirectoryPicker({ mode: 'readwrite', id: 'beastmaps' });
        const path = ['IC-705', 'Apps', 'MAPS', id], skip = path.findIndex(p => p.toLowerCase() === String(root.name).toLowerCase());
        dir = root; for (const p of path.slice(skip + 1)) dir = await dir.getDirectoryHandle(p, { create: true });
        say(`Writing to ${root.name}\\${path.slice(skip + 1).join('\\')}`);
      } else say('This browser saves each file as a download. Put them in IC-705\\Apps\\MAPS\\' + id + '\\ on the card.');
      const made = new Date().toISOString().slice(0, 10), packLines: string[] = [];
      const J: Job[] = est.rows.map(r => ({ name: r.file, done: 0, total: r.tiles, missing: 0, bytes: 0, state: 'wait' }));
      setJobs(J.map(j => ({ ...j })));
      const upd = (i: number, p: Partial<Job>) => { Object.assign(J[i], p); setJobs(J.map(j => ({ ...j }))); };
      const put = async (name: string, text: string) => {
        const data = new TextEncoder().encode(text);
        if (dir) { const h = await dir.getFileHandle(name, { create: true }), w = await h.createWritable(); await w.write(data); await w.close(); say(`${name} written`); }
        else saved(name, new Blob([data], { type: 'text/plain' }));
      };
      if (towers.length) {
        say(`Towers: ground heights for ${towers.length} ...`);
        const pt = await placed(towers.filter(t => t.freq > 0)); await put('RPT.TXT', B.rptText(pt));
        const by = (s: string) => pt.filter((t: any) => String(t.source).startsWith(s)).length;
        say(`RPT.TXT: ${pt.length} towers (FAA height ${by('DOF')}, your height ${by('O')}, assumed 30 m ${by('EST')}, from your RPT.TXT ${pt.filter((t: any) => t.given).length})`);
      }
      // one output file from one or more worker messages (states: ELEV one per run of tiles); K(d): the tile's index entry
      const run = async (i: number, w: Worker, file: string, head: Uint8Array, idx: { pos: number; n: number }[], dataStart: number,
        msgs: any[], K: (d: any, k: number) => number, onTile?: (d: any) => void) => {
        const sink = await makeSink(dir, file, head, idx, dataStart, saved); sinks.push(sink); upd(i, { state: 'run' });
        let k0 = 0, d0 = 0, m0 = 0, b0 = 0;
        for (const msg of msgs) {
          if (stopped) throw new Error('stopped');
          let last = { done: 0, missing: 0, bytes: 0 };
          await new Promise<void>((res, rej) => {
            w.onmessage = ev => {
              const d = ev.data;
              if (d.type === 'tile' || d.type === 'etile') { if (d.data) onTile?.(d); sink.add(k0 + d.k, K(d, k0 + d.k), d.data ? new Uint8Array(d.data) : null); }
              else if (d.type === 'progress') { last = d; upd(i, { done: d0 + d.done, missing: m0 + d.missing, bytes: b0 + d.bytes }); }
              else if (d.type === 'done') res(); else if (d.type === 'error') rej(new Error(d.detail));
            };
            w.postMessage(msg);
          });
          k0 += msg.type === 'elev' ? msg.nx * msg.ny : (msg.grid as number[][]).reduce((x, r) => x + r[3] * r[4], 0);
          d0 += last.done; m0 += last.missing; b0 += last.bytes;
        }
        const size = await sink.finish(); upd(i, { state: 'ok', bytes: size });
      };
      const lane = async (aws: boolean) => {
        const w = worker(); workers.push(w);
        for (let i = 0; i < est.rows.length; i++) {
          const r = est.rows[i]; if (r.aws !== aws || stopped) continue;
          try {
            if (r.key === 'elev') {
              const z = r.z1, keep = r.tiles <= ELEV_KEEP;
              elevTiles.current = new Map(); elevZ.current = z;
              const onT = keep ? (d: any) => elevTiles.current.set(d.x + ',' + d.y, new Int16Array(d.data.slice(0))) : undefined;
              let x0: number, y0: number, nx: number, ny: number, msgs: any[];
              if (sts) {
                const m = maskAt(z); ({ x0, y0, nx, ny } = m); msgs = [];
                for (let j = 0; j < m.runs.length; j += 3) msgs.push({ type: 'elev', z, x0: m.runs[j + 1], y0: m.runs[j], nx: m.runs[j + 2] - m.runs[j + 1] + 1, ny: 1, n: 64 });
              } else {
                [[, x0, y0, nx, ny]] = B.grid(bb[0], bb[1], bb[2], bb[3], z, z); msgs = [{ type: 'elev', z, x0, y0, nx, ny, n: 64 }];
              }
              await run(i, w, 'ELEV.MAP', B.elevHead(z, x0, y0, nx, ny, 64), [{ pos: 64, n: nx * ny }], 64 + 4 * nx * ny, msgs,
                sts ? (d: any) => (d.y - y0) * nx + (d.x - x0) : (_d: any, k: number) => k, onT);
              if (!keep) elevTiles.current = new Map();
              packLines.push(`ELEV.MAP  ELEV  ${z}  ${r.tiles - J[i].missing}`);
            } else {
              const k = r.key as LKey;
              let g: number[][], msg: any, K: (d: any, k: number) => number;
              if (sts) {
                const ms: Mask[] = []; for (let z = r.z0; z <= r.z1; z++) ms.push(maskAt(z));
                g = ms.map(m => [m.z, m.x0, m.y0, m.nx, m.ny]);
                const jobs: number[][] = [], order = new Int32Array(r.tiles); let base = 0, n = 0;
                for (const m of ms) { const j = maskJobs(m, base); jobs.push(...j.grid); order.set(j.order, n); n += j.order.length; base += m.nx * m.ny; }
                msg = { type: 'layer', layer: k, grid: jobs }; K = (_d, kk) => order[kk];
              } else {
                g = B.grid(bb[0], bb[1], bb[2], bb[3], r.z0, r.z1); msg = { type: 'layer', layer: k, grid: g }; K = (_d, kk) => kk;
              }
              const h = B.bmapHead(k, g);
              await run(i, w, r.file, h.head, g.map((row: number[], j: number) => ({ pos: h.idxPos[j], n: row[3] * row[4] })), h.dataStart, [msg], K);
              packLines.push(`${r.file}  ${LNAME[k]}  ${r.z0}-${r.z1}  ${r.tiles - J[i].missing}`);
            }
            say(`${r.file}: ${mb(J[i].bytes)}, ${(r.tiles - J[i].missing).toLocaleString()} tiles` + (J[i].missing ? ` (${J[i].missing.toLocaleString()} the source doesn't have)` : ''));
          } catch (e) { upd(i, { state: 'err' }); throw e; }
        }
      };
      await Promise.all([lane(false), lane(true)]);
      let pt: string = B.packText(id, made, packLines, bb);
      if (sts) { const nl = pt.indexOf('\r\n') + 2;
        pt = pt.slice(0, nl) + `# area: the states ${geos.map(g => g.id).join(' ')}, US Census outlines + ${MARGIN_M / 1000} km; tiles outside them are left out\r\n` + pt.slice(nl); }
      await put('PACK.TXT', pt);
      say(dir ? `DONE. On the radio: BillyBEAST, SETTINGS › MAPS › CHECK MAPS, then look for ${id} in the list.`
        : `DONE. Copy the files into IC-705\\Apps\\MAPS\\${id}\\ on the card, then in BillyBEAST: SETTINGS › MAPS › CHECK MAPS.`);
    } catch (e: any) {
      for (const s of sinks) await s.abort();
      say(e?.name === 'AbortError' ? 'Cancelled.' : stopped ? 'Stopped. Unfinished files were not written.' : 'STOPPED: ' + (e?.message || e));
    } finally { workers.forEach(w => w.terminate()); setBusy(false); lockPick(false); }
  }

  // ---- line of sight
  async function testLos() {
    const B = BM(); setLos(null);
    if (!me) return setLosMsg('Set your position first (tap "Me" and then the map, or type it in).');
    const t = towers[sel]; if (!t) return setLosMsg('Pick a tower: tap one on the map in Move mode, or use the list.');
    try {
      setLosMsg('Getting terrain heights along the path ...');
      const [pt] = await placed([t]);
      if (B.gc(me.lat, me.lon, t.lat, t.lon).km > 400) return setLosMsg('Too far for a terrain profile (over 400 km). The radio says the same.');
      const z = elevTiles.current.size ? elevZ.current : cfg.elev.z, want: number[][] = [], seen = new Set<string>();
      for (let i = 0; i <= 600; i++) {
        const f = i / 600, la = me.lat + (t.lat - me.lat) * f, lo = me.lon + (t.lon - me.lon) * f, s = Math.sin(la * Math.PI / 180);
        const x = Math.floor((lo + 180) / 360 * 2 ** z), y = Math.floor((0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI)) * 2 ** z), k = x + ',' + y;
        if (!seen.has(k)) { seen.add(k); if (!elevTiles.current.has(k) || z !== elevZ.current) want.push([x, y]); }
      }
      const cells = new Map(z === elevZ.current ? elevTiles.current : []);
      if (want.length) {
        gwork.current = gwork.current || worker();
        const r = await ask(gwork.current, { type: 'cells', z, n: 64, tiles: want }, 'cells');
        for (const [x, y, d] of r.tiles) if (d) cells.set(x + ',' + y, new Int16Array(d));
      }
      const lam = radioLambda || !t.freq ? B.LAMBDA_APRS : 299.792458 / t.freq;
      const r = B.lineOfSight(me, pt, B.cellReader(cells, z, 64), lam);
      if (r.error) { setLosMsg(r.error); return; }
      setLos({ ...r, tower: pt, lam }); setLosMsg('');
    } catch (e: any) { setLosMsg('Stopped: ' + (e.message || e)); }
  }

  if (loadErr) return <div className="card-glass p-5 text-red-300">The map maker could not load: {loadErr}</div>;
  if (!ready) return <div className="card-glass p-5 text-white/60">Loading the map maker ...</div>;
  const btn = (on: boolean) => `rounded-lg px-3 py-1.5 text-sm border ${on ? 'border-accent bg-accent/15 text-accent' : 'border-white/15 text-white/70 hover:border-white/40'}`;
  const inp = 'rounded bg-white/5 border border-white/15 px-2 py-1 text-sm';

  return (
    <div className="space-y-8" data-testid="mapmaker">
      {/* 1. area */}
      <section className="card-glass p-5">
        <h3 className="text-lg font-bold">1. Pick the area</h3>
        <p className="text-white/60 text-sm mt-1">
          Either the states you ticked at the top of the page, or a box: choose <b>Draw area</b> and drag one on the map, or
          type its edges. A box suits a small area at high zoom, and places outside the US (HEIGHT and ELEV are worldwide).
          Zoom with the wheel or the buttons; drag to move.
        </p>
        <div className="mt-3 flex gap-2 flex-wrap items-center" role="group" aria-label="Area">
          <button className={btn(area === 'states')} onClick={() => setArea('states')} data-testid="area-states" aria-pressed={area === 'states'}>
            The ticked states{ticked.length ? ` (${ticked.length})` : ''}</button>
          <button className={btn(area === 'box')} onClick={() => setArea('box')} data-testid="area-box" aria-pressed={area === 'box'}>A box</button>
        </div>
        {area === 'states' && (
          <p className="text-sm mt-2" data-testid="area-note">
            {geoErr ? <span className="text-red-300">The state outlines did not load ({geoErr}).</span>
              : !ticked.length ? <span className="text-white/60">No state ticked yet: tick them in <a href="#states" className="text-accent hover:underline">Which states?</a> above, or draw a box.</span>
              : !geos.length ? <span className="text-white/60">Loading the state outlines ...</span>
              : <span className="text-white/70">The tiles inside {geos.map(g => STATE_NAME[g.id] || g.id).join(', ')}, and {MARGIN_M / 1000} km around
                  them (US Census outlines). The space between the states and around them is left out, so the files are smaller than for
                  the box around the states.</span>}
          </p>)}
        <div className="mt-3 flex gap-2 flex-wrap items-center">
          {(['pan', 'box', 'tower', 'me'] as const).map(m => (
            <button key={m} className={btn(mode === m)} onClick={() => { setMode(m); if (m === 'box') setArea('box'); }} data-testid={`mode-${m}`}>
              {{ pan: 'Move', box: 'Draw area', tower: 'Add tower', me: 'Me' }[m]}
            </button>
          ))}
          <span className="w-px h-6 bg-white/15 mx-1" />
          <button className={btn(false)} onClick={() => zoomBy(1)} aria-label="Zoom in">+</button>
          <button className={btn(false)} onClick={() => zoomBy(-1)} aria-label="Zoom out">−</button>
          <select className={inp} value={base} onChange={e => setBase(e.target.value as any)} aria-label="Background">
            <option value="topo">Topo</option><option value="sat">Satellite</option><option value="height">Height</option>
          </select>
          <button className={btn(false)} onClick={() => navigator.geolocation?.getCurrentPosition(p => {
            setMe(m => ({ lat: p.coords.latitude, lon: p.coords.longitude, ant: m?.ant ?? 2 })); goTo(p.coords.latitude, p.coords.longitude, 12); })}>
            Where am I?
          </button>
        </div>
        <div ref={wrap} className="mt-3 rounded-lg overflow-hidden border border-white/10">
          <canvas ref={cvs} data-testid="map" className={mode === 'pan' ? 'cursor-grab' : 'cursor-crosshair'} style={{ touchAction: 'none', display: 'block' }}
            onPointerDown={onDown} onPointerMove={onMove} onPointerUp={onUp} />
        </div>
        <div className="mt-3 grid grid-cols-2 sm:grid-cols-4 gap-2 text-sm">
          {(['S', 'W', 'N', 'E'] as const).map(k => (
            <label key={k} className="flex items-center gap-2">
              <span className="text-white/50 w-10">{{ S: 'South', W: 'West', N: 'North', E: 'East' }[k]}</span>
              <NumField className={inp + ' w-full'} data-testid={`box-${k}`} value={box ? box[k] : null} digits={4} placeholder="—"
                onCommit={v => { setArea('box'); setBox(b => { const n = { ...(b || { S: v, W: v, N: v, E: v }), [k]: v };
                  const o = { S: Math.min(n.S, n.N), N: Math.max(n.S, n.N), W: Math.min(n.W, n.E), E: Math.max(n.W, n.E) };
                  if (o.N > o.S && o.E > o.W) setTimeout(() => fitBox(o), 0); return o; }); }} />
            </label>
          ))}
        </div>
        {area === 'box' && box && <button className="mt-2 text-sm text-accent hover:underline" onClick={() => fitBox(box)}>Show the whole area</button>}
        {area === 'states' && geos.length > 0 && <button className="mt-2 text-sm text-accent hover:underline" onClick={() => { const [S, W, N, E] = statesBox(geos); fitBox({ S, W, N, E }); }}>Show the whole area</button>}
      </section>

      {/* 2. layers */}
      <section className="card-glass p-5">
        <h3 className="text-lg font-bold">2. Pick the layers and zooms</h3>
        <p className="text-white/60 text-sm mt-1">
          Each zoom level has four times the tiles of the one before, so the top zoom decides the size. 13 shows streets;
          15 shows houses. The radio zooms from 3 to 17 and uses the finest pack it has for each spot.
        </p>
        <label className="mt-3 flex flex-wrap items-center gap-2 text-sm">
          <span className="text-white/70">Pack name</span>
          <select className={inp} value={id} onChange={e => setId(e.target.value)} data-testid="packid">
            {BM().REGIONS.map((r: string) => <option key={r} value={r}>{r === 'HM' ? 'HM (home detail)' : r}</option>)}
          </select>
          <span className="text-white/40">folder IC-705\Apps\MAPS\{id}\ · a pack with the same name is replaced
            {est?.states && geos.length > 1 ? ` · one pack for all ${geos.length} states` : ''}</span>
        </label>
        <div className="mt-3 flex flex-wrap gap-x-5 gap-y-2 items-center text-sm">
          <label className="flex items-center gap-2"><span className="text-white/70">SD card</span>
            <NumField className={inp + ' w-20'} value={cardGB} digits={cardGB < 1 ? 2 : 0} data-testid="cardgb" list="bt-cards"
              onCommit={v => setCardGB(Math.max(0.001, v))} /> GB
            <datalist id="bt-cards">{[8, 16, 32, 64, 128, 256, 512].map(v => <option key={v} value={v} />)}</datalist></label>
          <label className="flex items-center gap-2"><input type="checkbox" checked={auto} onChange={e => setAuto(e.target.checked)} data-testid="autozoom" />
            <span className="text-white/70">Lower the top zooms to fit (each file under 4 GB, the card, this page's limits)</span></label>
        </div>
        <table className="mt-3 w-full text-sm">
          <tbody>
            {(['topo', 'sat', 'relief', 'height'] as LKey[]).map(k => (
              <tr key={k} className="border-t border-white/10 align-top">
                <td className="py-2 pr-2"><input type="checkbox" checked={cfg[k].on} data-testid={`layer-${k}`}
                  onChange={e => setCfg(c => ({ ...c, [k]: { ...c[k], on: e.target.checked } }))} /></td>
                <td className="py-2 pr-3"><b>{LNAME[k]}.MAP</b><span className="block text-white/50">{LDESC[k]}</span></td>
                <td className="py-2 whitespace-nowrap">
                  zoom <input type="number" className={inp + ' w-14'} min={3} max={BM().LAYERS[k].zmax} value={cfg[k].z0} data-testid={`z0-${k}`}
                    onChange={e => setCfg(c => ({ ...c, [k]: { ...c[k], z0: +e.target.value } }))} />
                  {' '}to <input type="number" className={inp + ' w-14'} min={3} max={BM().LAYERS[k].zmax} value={cfg[k].z1} data-testid={`z1-${k}`}
                    onChange={e => setCfg(c => ({ ...c, [k]: { ...c[k], z1: Math.min(BM().LAYERS[k].zmax, +e.target.value) } }))} />
                  <Lowered r={est?.rows.find(r => r.key === k)} />
                </td>
              </tr>
            ))}
            <tr className="border-t border-white/10 align-top">
              <td className="py-2 pr-2"><input type="checkbox" checked={cfg.elev.on} data-testid="layer-elev" onChange={e => setCfg(c => ({ ...c, elev: { ...c.elev, on: e.target.checked } }))} /></td>
              <td className="py-2 pr-3"><b>ELEV.MAP</b><span className="block text-white/50">Ground heights for line of sight and the height readout, 64 × 64 per tile (about 65 m apart at zoom 13). Worldwide.</span></td>
              <td className="py-2 whitespace-nowrap">zoom <input type="number" className={inp + ' w-14'} min={8} max={14} value={cfg.elev.z} data-testid="z-elev"
                onChange={e => setCfg(c => ({ ...c, elev: { ...c.elev, z: +e.target.value } }))} /><Lowered r={est?.rows.find(r => r.key === 'elev')} /></td>
            </tr>
          </tbody>
        </table>
        {!est && <p className="mt-3 text-sm text-white/50">Pick an area to see the size.</p>}
        {est && (
          <div className="mt-3 text-sm" data-testid="estimate" data-bytes={Math.round(est.bytes)} data-usable={Math.round(est.usable)} data-states={est.states ? '1' : '0'}>
            <div className="overflow-x-auto"><table className="w-full">
              <thead className="text-white/40 text-xs"><tr><td>file</td><td>zoom</td><td className="text-right">tiles</td><td className="text-right">size</td>
                {est.states && <td className="text-right hidden sm:table-cell">box around the states</td>}</tr></thead>
              <tbody>
                {est.rows.map(r => (
                  <tr key={r.file} className="text-white/70 border-t border-white/5" data-testid={`est-${r.key}`} data-z0={r.z0} data-z1={r.z1}
                    data-tiles={r.tiles} data-boxtiles={r.boxTiles} data-bytes={Math.round(r.bytes)} data-boxbytes={Math.round(r.boxBytes)}>
                    <td className="py-0.5 pr-2">{r.file}</td>
                    <td className="py-0.5 pr-2 whitespace-nowrap">{r.key === 'elev' ? r.z1 : `${r.z0}–${r.z1}`}</td>
                    <td className="py-0.5 pr-2 text-right">{r.tiles.toLocaleString()}</td>
                    <td className={`py-0.5 text-right whitespace-nowrap ${r.bytes > FILE_MAX ? 'text-red-300' : ''}`}>about {mb(r.bytes)}</td>
                    {est.states && <td className="py-0.5 pl-2 text-right text-white/40 hidden sm:table-cell">{r.boxTiles.toLocaleString()} tiles, <span className="whitespace-nowrap">{mb(r.boxBytes)}</span></td>}
                  </tr>))}
              </tbody>
              <tfoot><tr className="border-t border-white/15 text-white/90"><td className="pt-1">Total</td><td></td>
                <td className="pt-1 text-right">{est.rows.reduce((a, r) => a + r.tiles, 0).toLocaleString()}</td>
                <td className="pt-1 text-right whitespace-nowrap" data-testid="est-total"><b>about {mb(est.bytes)}</b></td>
                {est.states && <td className="pt-1 pl-2 text-right text-white/40 whitespace-nowrap hidden sm:table-cell">{mb(est.boxBytes)}</td>}</tr></tfoot>
            </table></div>
            {est.states && <p className="sm:hidden mt-1 text-white/40 text-xs">The box around the states would be {mb(est.boxBytes)}.</p>}
            <CardFit est={est} cardGB={cardGB} road={roadBytes} />
            <p className="mt-2 text-white/80">About <b>{dur(est.secs)}</b> to download at the sources' polite rate (USGS 8 tiles a second, AWS 20).</p>
            {tooBig.map(r => <p key={r.file} className="mt-1 text-red-300">{r.file} would pass 4 GB, the most a file can be on the card (FAT32, and the pack's 32-bit offsets). Lower its top zoom.</p>)}
            {est.usgsTiles > CAP_USGS && <p className="mt-1 text-amber-300">That is {est.usgsTiles.toLocaleString()} USGS tiles; this page stops at {CAP_USGS.toLocaleString()} (about 1.7 hours of their server). Lower the top zoom or make the area smaller. Whole states at high zoom are a job for the PC tools.</p>}
            {est.awsTiles > CAP_AWS && <p className="mt-1 text-amber-300">That is {est.awsTiles.toLocaleString()} terrain tiles; this page stops at {CAP_AWS.toLocaleString()}.</p>}
            {!fsa && est.bytes > CAP_MEM && <p className="mt-1 text-amber-300">This browser has to hold the files in memory before it saves them, so it stops at {mb(CAP_MEM)}. Use Chrome or Edge to write straight to the card, or build less.</p>}
          </div>
        )}
      </section>

      {/* 3. towers */}
      <section className="card-glass p-5">
        <h3 className="text-lg font-bold">3. Towers (optional)</h3>
        <p className="text-white/60 text-sm mt-1">
          Repeaters go into <code>RPT.TXT</code>: BillyBEAST shows them as their own layer and runs line of sight to them. Bring a
          list (an <code>RPT.TXT</code>, or a CSV with columns for frequency, latitude and longitude; call, offset, tone, antenna height in
          metres and place are used when they're there), or choose <b>Add tower</b> and tap the map.
        </p>
        <div className="mt-3 flex gap-3 flex-wrap text-sm">
          <label className="rounded-lg border border-dashed border-white/25 px-4 py-2 cursor-pointer hover:border-accent">
            <input type="file" accept=".txt,.csv" className="hidden" data-testid="towerfile" onChange={e => loadTowers(e.target.files?.[0])} />Open a tower list
          </label>
          <label className="rounded-lg border border-dashed border-white/25 px-4 py-2 cursor-pointer hover:border-accent">
            <input type="file" accept=".zip,.csv" className="hidden" data-testid="doffile" onChange={e => loadDof(e.target.files?.[0])} />FAA obstacle file (DAILY_DOF_CSV.ZIP)
          </label>
          {towers.length > 0 && <button className="text-white/50 hover:text-white" onClick={() => { setTowers([]); setSel(-1); setLos(null); }}>Clear the list</button>}
        </div>
        {twMsg && <p className="text-sm text-accent mt-2" data-testid="towermsg">{twMsg}</p>}
        {dofMsg && <p className="text-sm text-white/70 mt-1" data-testid="dofmsg">{dofMsg}</p>}
        <p className="text-xs text-white/40 mt-2">
          Antenna height: what you type wins. Otherwise, with the FAA file loaded, the top of the tallest registered structure
          within 250 m (towers, masts, poles, buildings, tanks), which is an upper bound. Otherwise 30 m is assumed. The FAA file
          is public; download it from aeronav.faa.gov (Digital Obstacle File, daily CSV) and drop it here. It is read in this tab.
        </p>
        {towers.length > 0 && (
          <div className="mt-3 max-h-72 overflow-auto">
            <table className="w-full text-sm" data-testid="towers">
              <thead className="text-white/40 text-xs"><tr><td></td><td>MHz</td><td>offset</td><td>tone</td><td>call</td><td>lat</td><td>lon</td><td>ant m</td><td></td></tr></thead>
              <tbody>
                {towers.map((t, i) => (
                  <tr key={i} className={`border-t border-white/10 ${i === sel ? 'bg-accent/10' : ''}`}>
                    <td><input type="radio" name="sel" checked={i === sel} onChange={() => setSel(i)} aria-label="Pick for line of sight" /></td>
                    <td><input className={inp + ' w-24'} value={t.freq || ''} onChange={e => setT(i, 'freq', +e.target.value || 0)} /></td>
                    <td><input className={inp + ' w-16'} value={t.offset} onChange={e => setT(i, 'offset', e.target.value as any)} onBlur={e => setT(i, 'offset', +e.target.value || 0)} /></td>
                    <td><input className={inp + ' w-14'} value={t.tone} onChange={e => setT(i, 'tone', e.target.value)} /></td>
                    <td><input className={inp + ' w-24'} value={t.call} onChange={e => setT(i, 'call', e.target.value.toUpperCase())} /></td>
                    <td className="text-white/60">{t.lat.toFixed(4)}</td><td className="text-white/60">{t.lon.toFixed(4)}</td>
                    <td><input className={inp + ' w-14'} value={t.ant_agl_m ?? ''} placeholder="auto" onChange={e => setT(i, 'ant_agl_m', e.target.value === '' ? null : +e.target.value)} /></td>
                    <td><button className="text-white/40 hover:text-red-300" aria-label="Remove" onClick={() => { setTowers(ts => ts.filter((_, j) => j !== i)); setSel(-1); }}>✕</button></td>
                  </tr>
                ))}
              </tbody>
            </table>
            {towers.some(t => !t.freq) && <p className="text-xs text-amber-300 mt-1">Rows without a frequency are left out of RPT.TXT.</p>}
          </div>
        )}
      </section>

      {/* 4. build */}
      <section className="card-glass p-5">
        <h3 className="text-lg font-bold">4. Build it on this computer</h3>
        <p className="text-white/60 text-sm mt-1">
          {fsa
            ? <>Pick the SD card (its top folder), or any folder on this computer. The page makes <code>IC-705\Apps\MAPS\{id}\</code> in it and writes the files there as the tiles arrive.</>
            : <>This browser can't write to a folder, so each file is saved as a download; put them in <code>IC-705\Apps\MAPS\{id}\</code> on the card. Chrome or Edge can write straight to the card.</>}
          {' '}Keep this tab open until it says DONE. If it stops, run it again: it starts from the beginning.
        </p>
        <div className="mt-3 flex gap-3">
          <button className="rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40" data-testid="build"
            disabled={busy || !est || !!over || !est.rows.length} onClick={build}>
            {fsa ? 'Choose the card and build' : 'Build and download'}
          </button>
          {busy && <button className="rounded-lg border border-white/25 px-4 py-2 text-sm" onClick={() => stopRef.current()}>Stop</button>}
        </div>
        {jobs.length > 0 && (
          <table className="mt-4 w-full text-sm" data-testid="jobs"><tbody>
            {jobs.map(j => (
              <tr key={j.name} className="border-t border-white/10">
                <td className={`py-1 pr-2 ${j.state === 'ok' ? 'text-accent' : j.state === 'err' ? 'text-red-300' : 'text-white/50'}`}>{{ wait: '·', run: '…', ok: '✓', err: '✗' }[j.state]}</td>
                <td className="py-1 pr-3">{j.name}</td>
                <td className="py-1 pr-3 text-white/60">{j.done.toLocaleString()} / {j.total.toLocaleString()} tiles{j.missing ? `, ${j.missing.toLocaleString()} not at the source` : ''}</td>
                <td className="py-1 text-white/60 text-right">{j.bytes ? mb(j.bytes) : ''}</td>
              </tr>
            ))}
          </tbody></table>
        )}
        {log.length > 0 && <pre className="mt-3 text-xs text-white/70 whitespace-pre-wrap" data-testid="log">{log.join('\n')}</pre>}
      </section>

      {/* 5. LOS */}
      <section className="card-glass p-5">
        <h3 className="text-lg font-bold">5. Try line of sight</h3>
        <p className="text-white/60 text-sm mt-1">
          The same calculation BillyBEAST does on the radio, on the same 64 × 64 height cells. Set where you are (<b>Me</b>, then tap
          the map), pick a tower, and check. It uses the ELEV tiles you just built, or fetches the few it needs.
        </p>
        <div className="mt-3 flex gap-3 flex-wrap items-center text-sm">
          <label>Me: <NumField className={inp + ' w-24'} placeholder="lat" value={me?.lat} digits={5} data-testid="me-lat"
            onCommit={v => setMe(m => ({ lat: v, lon: m?.lon ?? 0, ant: m?.ant ?? 2 }))} />{' '}
            <NumField className={inp + ' w-24'} placeholder="lon" value={me?.lon} digits={5} data-testid="me-lon"
              onCommit={v => setMe(m => ({ lat: m?.lat ?? 0, lon: v, ant: m?.ant ?? 2 }))} /></label>
          <label>antenna <input type="number" className={inp + ' w-16'} min={0} value={me?.ant ?? 2} data-testid="me-ant"
            onChange={e => setMe(m => (m ? { ...m, ant: +e.target.value } : m))} /> m above ground <span className="text-white/40">(BEAST.CFG <code>ant=</code>)</span></label>
          <label className="flex items-center gap-1"><input type="checkbox" checked={radioLambda} onChange={e => setRadioLambda(e.target.checked)} />
            Fresnel zone at 144.39 MHz, as the radio does</label>
          <button className="rounded-lg bg-accent px-4 py-1.5 font-semibold text-ink" onClick={testLos} data-testid="los">Check line of sight</button>
        </div>
        {losMsg && <p className="text-sm text-white/70 mt-2" data-testid="losmsg">{losMsg}</p>}
        {los && (
          <div className="mt-3" data-testid="losresult" data-los={JSON.stringify({ km: los.km, brg: los.brg, g0: los.g0, g1: los.g1, h0: los.h0, h1: los.h1, worst: los.worst, wd: los.wd, verdict: los.verdict })}>
            <p className="text-lg">
              <span className={los.blocked ? 'text-red-300' : los.fres ? 'text-amber-300' : 'text-accent'}>{los.blocked ? '✗' : los.fres ? '!' : '✓'} {los.verdict}</span>
            </p>
            <p className="text-sm text-white/70 mt-1">
              {los.tower.call || 'Tower'} {los.tower.freq ? los.tower.freq.toFixed(3) + ' MHz' : ''} · {los.km.toFixed(1)} km at {los.brg}° ·
              you {Math.round(los.h0)} m ({Math.round(los.g0)} ground + {me?.ant} antenna) · tower antenna {Math.round(los.h1)} m
              ({los.tower.source === 'EST' ? 'assumed 30 m mast' : los.tower.source?.startsWith('DOF') ? 'FAA structure top' : 'your height'}) ·
              tightest point {los.worst.toFixed(1)} m clear, {los.wd < 1000 ? `${Math.round(los.wd)} m` : `${(los.wd / 1000).toFixed(1)} km`} from you · wavelength {los.lam.toFixed(2)} m
            </p>
            <Profile r={los} />
          </div>
        )}
      </section>
    </div>
  );
}
