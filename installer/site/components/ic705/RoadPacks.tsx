'use client';
// Map maker section 7, road navigation: tick the states you drive in, the page picks the smallest BillyBEAST NAV pack
// that has them all and writes it to the SD card (File System Access, each file read back and checked), or offers its
// zip. The packs are built every three months from OpenStreetMap by the IC705 repo's apps/beast/nav/navset.py and
// served from this site under /nav/ (lib/navpacks.ts has the paths). A card holds one road pack.
import { useEffect, useMemo, useState } from 'react';
import { NAV_CURRENT, NavPack, NavSet, STATES, STATE_NAME, choosePacks, mb, navUrl, roomNeeded } from '@/lib/navpacks';
import { FileResult, Progress, writePack, writeOrder } from './navwrite';

const day = (iso: string) => new Date(iso.slice(0, 10) + 'T12:00:00Z').toLocaleDateString('en-GB', { day: 'numeric', month: 'long', year: 'numeric', timeZone: 'UTC' });
const states = (p: NavPack) => p.states.map(s => STATE_NAME[s] || s).join(', ');

function PackLine({ p }: { p: NavPack }) {
  return (
    <span><b className="text-white/90">{p.name}</b>{p.kind !== 'state' && !p.name.includes(p.states.join(' ')) && <span className="text-white/50"> ({p.states.join(' ')})</span>}
      {' '}<span className="text-white/60">· {mb(p.card_bytes)} on the card · {mb(p.zip.bytes)} zip</span>
      {p.addresses === false && <span className="text-amber-200/80" data-testid={`noaddr-${p.id}`}> · no house numbers yet</span>}</span>
  );
}

export default function RoadPacks() {
  const [set, setSet] = useState<NavSet | null>(null);
  const [err, setErr] = useState('');
  const [ticked, setTicked] = useState<string[]>([]);
  const [chosen, setChosen] = useState<string | null>(null);       // a pack picked from a cover list
  const [busy, setBusy] = useState(false);
  const [log, setLog] = useState<string[]>([]);
  const [res, setRes] = useState<FileResult[] | null>(null);
  const [prog, setProg] = useState<Progress | null>(null);
  const [fsa, setFsa] = useState(false);
  useEffect(() => { setFsa(typeof window !== 'undefined' && 'showDirectoryPicker' in window); }, []);
  useEffect(() => {
    (async () => {
      const cur = await fetch(NAV_CURRENT, { cache: 'no-cache' });
      if (!cur.ok) throw new Error(`HTTP ${cur.status}`);
      const { set: id } = await cur.json();
      const r = await fetch(navUrl(id, 'index.json'), { cache: 'no-cache' });
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      setSet(await r.json());
    })().catch(e => setErr(String(e?.message || e)));
  }, []);

  const choice = useMemo(() => (set ? choosePacks(set, ticked) : null), [set, ticked]);
  const pack = useMemo(() => {
    if (!set || !choice) return null;
    if (choice.one) return choice.one;
    return choice.cover.find(p => p.id === chosen) || null;
  }, [set, choice, chosen]);
  const divisions = useMemo(() => (set ? set.packs.filter(p => p.kind === 'division') : []), [set]);
  const toggle = (s: string) => { setChosen(null); setRes(null); setLog([]); setTicked(t => (t.includes(s) ? t.filter(x => x !== s) : [...t, s])); };
  const tickAll = (st: string[]) => { setChosen(null); setRes(null); setLog([]); setTicked(st); };

  async function write() {
    if (!set || !pack) return;
    setBusy(true); setRes(null); setLog([]);
    const say = (s: string) => setLog(l => [...l, s]);
    try {
      const root = await (window as any).showDirectoryPicker({ mode: 'readwrite', id: 'beastnav' });
      say(`Card: ${root.name}`);
      const r = await writePack(set, pack, root, say, setProg);
      setRes(r);
      say(r.length === pack.files.length && r.every(x => x.ok)
        ? `PASS: pack ${pack.id} is on the card, every file read back and checked. Eject the card safely before you take it out.`
        : 'FAIL: the pack is not complete on the card. Write it again; BillyBEAST may route wrongly with a mix of two packs.');
    } catch (e: any) {
      say(e?.name === 'AbortError' ? 'Cancelled.' : 'STOPPED: ' + (e?.message || e));
    } finally { setBusy(false); setProg(null); }
  }

  const ok = res && pack && res.length === pack.files.length && res.every(x => x.ok);
  return (
    <section className="card-glass p-5" data-testid="roadpacks">
      <h3 className="text-lg font-bold">7. Road navigation (optional)</h3>
      <p className="text-white/60 text-sm mt-1">
        With these files on the card, BillyBEAST's NAV follows the roads: turn-by-turn directions, the route on the map,
        spoken prompts (VOICE ON) and search for towns, places and street addresses. Without them it guides you in a
        straight line. They aren't built in your browser: I build them every three months from OpenStreetMap and the US
        Census address ranges, one pack per state and one per region, and this page copies the one you need.
      </p>
      <ul className="text-white/60 text-sm mt-2 list-disc pl-5 space-y-1">
        <li><b>One pack per card.</b> BillyBEAST routes only inside the pack on its card: a route can't run from one pack into another. Tick every state you'll drive in, and the page finds the smallest pack that has them all.</li>
        <li>The files go in <code>IC-705\Apps\</code> next to <code>BEAST.APP</code>: <code>ROUTE.NAV</code>, <code>SEARCH.NAV</code>, <code>ROADS.MAP</code>, <code>VOICE.PAK</code>, <code>NAVDATA.TXT</code>. Another pack's files are replaced.</li>
        <li>Needs BillyBEAST with its <code>NAV.OVL</code> from the same release. Car routing only; no turn restrictions yet.</li>
      </ul>
      {err && <p className="text-sm text-red-300 mt-3" data-testid="roadpacks-err">The list of road packs did not load ({err}).</p>}
      {set && (
        <>
          <p className="text-xs text-white/50 mt-3" data-testid="roadpacks-set">Road data of {day(set.osm_date)} · {set.packs.length} packs</p>
          <fieldset className="mt-3">
            <legend className="text-sm text-white/80">Where will you drive?</legend>
            <div className="mt-2 grid grid-cols-2 sm:grid-cols-3 md:grid-cols-4 gap-x-3 gap-y-1 text-sm" data-testid="statelist">
              {STATES.map(([s, name]) => (
                <label key={s} className="flex items-center gap-2 cursor-pointer">
                  <input type="checkbox" checked={ticked.includes(s)} onChange={() => toggle(s)} data-testid={`state-${s}`} disabled={busy} />
                  <span className={ticked.includes(s) ? 'text-white' : 'text-white/70'}>{name}</span>
                </label>
              ))}
            </div>
          </fieldset>
          <div className="mt-2 flex flex-wrap gap-2 text-xs" data-testid="divisions">
            <span className="text-white/50">A whole region:</span>
            {divisions.map(d => (
              <button key={d.id} onClick={() => tickAll(d.states)} disabled={busy} data-testid={`div-${d.id}`}
                className="rounded border border-white/20 px-2 py-0.5 text-white/70 hover:border-accent/60">{d.name}</button>
            ))}
            {ticked.length > 0 && <button onClick={() => tickAll([])} disabled={busy} className="rounded border border-white/20 px-2 py-0.5 text-white/50" data-testid="clear">Clear</button>}
          </div>

          {choice && ticked.length > 0 && (
            <div className="mt-4 rounded-lg border border-white/10 p-3 text-sm" data-testid="pick">
              {choice.missing.length > 0 && (
                <p className="text-amber-200" data-testid="missing">No pack has {choice.missing.map(s => STATE_NAME[s] || s).join(', ')} yet.</p>)}
              {choice.one && (
                <p data-testid="pick-one" data-pack={choice.one.id}>The smallest pack with {ticked.length === 1 ? 'that state' : ticked.length === 2 ? 'both states' : `all ${ticked.length} states`}:{' '}
                  <PackLine p={choice.one} /></p>)}
              {!choice.one && choice.cover.length > 0 && (
                <div data-testid="pick-cover">
                  <p className="text-amber-200">No single pack has all of these states. A card holds one road pack, and BillyBEAST
                    routes only inside it, so a trip from one of these packs into another can't be routed. These packs
                    together cover your states; put the one for this trip on the card:</p>
                  <ul className="mt-2 space-y-1">
                    {choice.cover.map(p => (
                      <li key={p.id} data-testid={`cover-${p.id}`}>
                        <label className="flex gap-2 items-start cursor-pointer">
                          <input type="radio" name="coverpack" checked={chosen === p.id} onChange={() => { setChosen(p.id); setRes(null); setLog([]); }} className="mt-1" disabled={busy} />
                          <span><PackLine p={p} /><span className="text-white/50"> · for {p.states.filter(s => ticked.includes(s)).map(s => STATE_NAME[s]).join(', ')}</span></span>
                        </label>
                      </li>
                    ))}
                  </ul>
                </div>
              )}
              {pack && (
                <div className="mt-3" data-testid="chosen" data-pack={pack.id}>
                  {pack.kind !== 'state' && <p className="text-white/60 text-xs">{pack.name} has {states(pack)}.</p>}
                  <p className="text-xs text-white/50 mt-1" data-testid="roadspace">
                    Needs {mb(roomNeeded(writeOrder(pack), {}))} free on the card (less when it replaces another pack). Browsers
                    don't tell a page how full a card is, so check that yourself if it's nearly full.</p>
                  <div className="mt-3 flex gap-3 flex-wrap items-center">
                    {fsa && <button onClick={write} disabled={busy} data-testid="roadwrite"
                      className="rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40">Write {pack.id} to SD card ...</button>}
                    <a href={navUrl(set.set, pack.zip.path)} download data-testid="roadzip"
                      className="rounded-lg border border-accent/60 px-4 py-2 text-accent">Download {pack.zip.name} ({mb(pack.zip.bytes)})</a>
                  </div>
                  <p className="text-xs text-white/50 mt-2">
                    {fsa ? '"Write to SD card" asks you to pick the card\'s top folder (the card itself, not a folder on your computer), copies the files and reads each one back. '
                      : 'Writing straight to the card needs Chrome or Edge on a computer; here, use the zip. '}
                    Unzip the zip at the top of the card. Its SHA-256:{' '}
                    <code className="break-all" data-testid="zipsha">{pack.zip.sha256}</code>{' '}
                    (Windows: <code>certutil -hashfile {pack.zip.name} SHA256</code>; Mac or Linux: <code>shasum -a 256 {pack.zip.name}</code>).
                  </p>
                  {prog && (
                    <p className="text-xs text-white/70 mt-2" data-testid="roadprog">{prog.file}: {mb(prog.done)} of {mb(prog.total)}</p>)}
                  {res && (
                    <div className={`mt-3 rounded-lg border p-3 text-xs ${ok ? 'border-accent/50 bg-accent/5' : 'border-red-400/50 bg-red-500/10'}`} data-testid="roadresult" data-ok={ok ? '1' : '0'}>
                      <p className={`text-sm font-semibold ${ok ? 'text-accent' : 'text-red-200'}`}>{ok ? 'PASS' : 'FAIL'}</p>
                      {res.map(r => <p key={r.name} className={`[overflow-wrap:anywhere] ${r.ok ? 'text-white/70' : 'text-red-200'}`} data-testid={`rf-${r.name}`}>{r.text}</p>)}
                    </div>
                  )}
                </div>
              )}
            </div>
          )}
          {log.length > 0 && <pre className="mt-3 text-xs bg-black/30 rounded p-3 whitespace-pre-wrap [overflow-wrap:anywhere]" data-testid="roadlog">{log.join('\n')}</pre>}
          {set.packs.some(p => p.addresses === false) && (
            <p className="text-xs text-white/50 mt-3" data-testid="noaddr-note">Packs marked "no house numbers yet" find towns, places,
              streets and ZIP codes, but not a house number on a street: the US Census address ranges weren't available
              when I built them. The next quarterly rebuild adds them.</p>)}
          {(set.splits || []).length > 0 && (
            <p className="text-xs text-white/50 mt-3">Too big for one pack, so split:{' '}
              {set.splits!.map(s => `${s.division} into ${s.into.map(i => `${i.name} (${i.states.join(' ')})`).join(' and ')}`).join('; ')}.</p>)}
          <details className="mt-3 text-xs text-white/50" data-testid="allpacks">
            <summary>Every pack, its size and SHA-256</summary>
            <table className="mt-2 w-full"><tbody>
              {set.packs.map(p => (
                <tr key={p.id} className="border-t border-white/10 align-top">
                  <td className="py-1 pr-2 whitespace-nowrap">{p.id}</td>
                  <td className="py-1 pr-2">{p.kind === 'state' ? p.name : `${p.name}: ${p.states.join(' ')}`}{p.addresses === false && <span className="text-amber-200/80"> (no house numbers yet)</span>}</td>
                  <td className="py-1 pr-2 text-right whitespace-nowrap">{mb(p.card_bytes)}</td>
                  <td className="py-1 pr-2 text-right whitespace-nowrap"><a className="text-accent" href={navUrl(set.set, p.zip.path)} download>{mb(p.zip.bytes)} zip</a></td>
                  <td className="py-1 [overflow-wrap:anywhere] hidden sm:table-cell"><code>{p.zip.sha256}</code></td>
                </tr>
              ))}
            </tbody></table>
          </details>
        </>
      )}
      <p className="text-xs text-white/50 mt-3" data-testid="roadpacks-credit">
        Road and place data © <a href="https://www.openstreetmap.org/copyright" className="underline">OpenStreetMap contributors</a>,
        ODbL 1.0: the packs are a database made from OpenStreetMap, under the{' '}
        <a href="https://opendatacommons.org/licenses/odbl/1-0/" className="underline">Open Database License</a>, and you may
        share and adapt them under the same licence. Street address ranges: US Census Bureau TIGER/Line (public domain).{' '}
        <code>NAVDATA.TXT</code> in each pack lists its sources and dates.
      </p>
    </section>
  );
}
