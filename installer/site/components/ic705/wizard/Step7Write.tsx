'use client';
// Step 7: review and write. What is flashed, what is on the card, every setting that differs from the default (per
// file), the card size; keep-my-settings (Write to SD card only), the firmware on the card (needs step 0 and, on a
// held release or choice, the hold notice); "Write to SD card" / "Download as .zip". With the firmware on the card:
// the power rules, the tested SHA-256 and how to check it; "Write to SD card" reads the file back and says PASS / FAIL.
import type { W } from './store';
import { kb, verOf } from './release';
import { downloadZip, writeCard } from './card';
import { keepValues, lines, txOn } from './cfgwrite';
import PowerRules from './PowerRules';

export default function Step7Write({ w }: { w: W }) {
  const { rel, schema, result, need } = w;
  if (!rel || !schema) return null;
  const canWrite = !w.busy && !w.wblock;
  const fsa = typeof window !== 'undefined' && 'showDirectoryPicker' in window;
  const win = fsa && /Windows/.test(navigator.userAgent);                // Chrome / Edge there refuse .CFG names (logic.ts refusedNames)
  const keeping = fsa && w.keep;                                        // the zip always holds fresh files
  const fetched = need.filter(n => !(n in schema.files));
  const nfiles = fetched.length + w.cfgFiles.length + 1;                // + SETUP.JSON
  // a key differs when it is not the app's default; a key that makes an app transmit by itself, left at the wizard's
  // start (off) value, is not a change (BEAST query: default 1, start 0)
  const diffs = w.cfgFiles.map(f => {
    const keys = Object.fromEntries(schema.files[f].keys.map(k => [k.key, k]));
    return [f, lines(schema, w.profile, f).filter(([k, v]) => v !== keys[k].default && !(keys[k].cls === 'auto' && v === keys[k].card))] as [string, [string, string][]];
  }).filter(([, d]) => d.length);
  // keep my settings: the keys set in a kept file (the rest of the changes go only into <name>.NEW)
  const keptKeys = (f: string) => { try { return Object.keys(keepValues(schema, w.profile, f)); } catch { return []; } };
  const major = 'rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40';
  const minor = 'rounded-lg border border-accent/60 px-4 py-2 text-accent disabled:opacity-40';
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">7. Review and write</h3>
      <div className="mt-3 rounded-lg border border-white/10 p-3 text-sm" data-testid="summary">
        <p><b className="text-amber-200">Flashed:</b>{' '}
          {w.fwBuilt && result
            ? <><code>{result.fw.out_name}</code> ({result.fw.kind === 'bicat' ? `Icom ${verOf(result.fw)} + B-ICAT + boot key` : `Icom ${verOf(result.fw)} + boot key`}){w.fwOnCard ? ', put on the card for Icom\'s updater' : ', saved separately'}</>
            : <span className="text-white/50">nothing (no firmware built in step 2)</span>}</p>
        <p className="mt-1"><b className="text-accent">On the card, not flashed:</b>{' '}
          {rel.apps.filter(a => need.includes(a.files[0])).map(a => a.title).join(', ')}, {w.cfgFiles.filter(f => !need.includes(f)).join(', ')}, SETUP.JSON
          <span className="text-white/40"> · {nfiles} files in IC-705\Apps\</span></p>
        <p className="mt-1 text-white/60">Card total: <b>{kb(w.cardBytes)}</b> in {nfiles + (w.fwOnCard ? 1 : 0)} files.</p>
        <div className="mt-2" data-testid="diffs">
          <p className="text-white/70">Settings that differ from the apps' defaults:</p>
          {diffs.length === 0 && <p className="text-white/40">none</p>}
          {diffs.map(([f, d]) => (
            <p key={f} className="text-xs text-white/60"><b className="text-white/80">{f}</b>{' '}
              {d.map(([k, v]) => `${k}=${schema.files[f].keys.find(x => x.key === k)?.secret ? '•••••' : v}`).join('  ')}</p>
          ))}
          {!txOn(schema, w.profile) && w.cfgFiles.some(f => schema.files[f].keys.some(k => k.cls === 'auto')) && (
            <p className="text-xs text-amber-200 mt-1" data-testid="txoff">The settings that make an app transmit by itself
              (beacons, automatic CQ, answers) are written off: &quot;Apps may transmit&quot; is off (step 5).</p>)}
        </div>
      </div>
      {fsa ? (
        <label className="mt-3 flex gap-2 items-start text-sm"><input type="checkbox" checked={w.keep} onChange={e => w.setKeep(e.target.checked)} className="mt-1" />
          <span>Write to SD card: keep my settings files already on the card ({rel.user_files.join(', ')}); the new ones go
            next to them as <code>.NEW</code>, and your call sign, IDs and transmit settings from steps 3 and 5 are set in the
            kept ones. A kept file the app would not read right (too long, or line ends it does not take) is not kept: the
            new one is written and yours is saved as <code>.OLD</code> (<code>.OLD2</code> ... when that exists).</span></label>
      ) : null}
      {keeping && (
        <div className="text-xs text-amber-200/80 mt-1" data-testid="kept">
          <p>Every one of these already on the card is kept as it is, except what is set in it; all the other changes
            above go only into its <code>.NEW</code>:</p>
          <ul className="ml-4 list-disc">
            {w.cfgFiles.map(f => { const kk = keptKeys(f); return (
              <li key={f}><b>{f}</b>: {kk.length ? `${kk.join(', ')} set` : 'nothing set'}</li>); })}
            {rel.user_files.filter(f => !(f in schema.files) && need.includes(f)).map(f => <li key={f}><b>{f}</b>: kept unchanged</li>)}
          </ul>
        </div>
      )}
      <p className="text-xs text-white/50 mt-1" data-testid="zipfresh">The zip always holds fresh settings files (nothing is kept from a card).</p>
      {w.fwBuilt && result ? (
        <label className="mt-2 flex gap-2 items-start text-sm"><input type="checkbox" checked={w.withFw} onChange={e => w.setWithFw(e.target.checked)} className="mt-1" />
          <span>Also put the firmware file from step 2 on the card (<code>IC-705\{result.fw.out_name}</code>). Say YES when
            Icom's updater offers to save the settings.</span></label>
      ) : <p className="text-xs text-white/40 mt-2">No firmware file on this card (none built in step 2).</p>}
      {w.fwOnCard && result && (
        <div className="mt-3 rounded-lg border border-white/10 p-3 text-sm" data-testid="fwsha">
          <p><b>Firmware file:</b> <code>IC-705\{result.fw.out_name}</code>, SHA-256{' '}
            <code className="break-all">{result.fw.output_sha256 || result.sha256}</code></p>
          <p className="text-white/60 mt-1">{fsa ? '"Write to SD card" reads it back from the card and checks it. ' : ''}
            To check it yourself on the card: <code>certutil -hashfile E:\IC-705\{result.fw.out_name} SHA256</code>{' '}
            (Windows, E: is the card) or <code>shasum -a 256 IC-705/{result.fw.out_name}</code> (Mac or Linux, in the
            card's top folder). It must print the SHA-256 above.</p>
        </div>
      )}
      {w.fwCheck && (
        <p className={`mt-2 rounded-lg border p-3 text-sm break-all ${w.fwCheck.ok ? 'border-accent/50 bg-accent/5 text-accent' : 'border-red-400/50 bg-red-500/10 text-red-200'}`}
          data-testid="fwcheck">{w.fwCheck.text}</p>
      )}
      {w.fwOnCard && <PowerRules />}
      {w.wblock && <p className="text-sm text-amber-300 mt-2" data-testid="writeblock">{w.wblock}</p>}
      {win && (
        <p className="mt-3 rounded-lg border border-amber-400/50 bg-amber-400/5 p-3 text-sm text-amber-100" data-testid="winzip">
          <b>On Windows, use &quot;Download as .zip&quot;.</b> Chrome and Edge on Windows block web pages from writing .CFG
          files, so &quot;Write to SD card&quot; stops before it writes anything. Unzip to the top of the card, so that you get
          <code> IC-705\Apps</code> and not a folder inside a folder. The zip replaces the settings files already on the
          card: copy your own .CFG and .KEY files and TXMEM.TXT somewhere safe first.</p>
      )}
      <div className="mt-3 flex gap-3 flex-wrap">
        {fsa && <button disabled={!canWrite} onClick={() => writeCard(w)} className={win ? minor : major}>Write to SD card ...</button>}
        <button disabled={!canWrite} onClick={() => downloadZip(w)} data-testid="zip" className={win ? major : minor}>Download as .zip</button>
      </div>
      <p className="text-xs text-white/40 mt-2">
        {fsa ? '"Write to SD card" asks you to pick the card\'s top folder (the card itself, not a folder on your computer). '
          : 'Writing straight to the card needs Chrome or Edge on a computer; here, use the zip. '}
        Best: a small card (32 GB or less), freshly formatted in the radio (MENU › SET › SD Card › Format, FAT32). Copy
        your backups off it first: formatting erases them.
      </p>
      <p className="text-xs text-amber-200/80 mt-1" data-testid="passnote">SETUP.JSON holds your APRS-IS passcode{w.cfgFiles.includes('MAIL.KEY') ? ' and your Winlink password (also in MAIL.KEY on the card)' : ''}. Don't post them when asking for help.</p>
      {w.log.length > 0 && <pre className="mt-3 text-xs bg-black/30 rounded p-3 whitespace-pre-wrap [overflow-wrap:anywhere]" data-testid="log">{w.log.join('\n')}</pre>}
    </section>
  );
}
