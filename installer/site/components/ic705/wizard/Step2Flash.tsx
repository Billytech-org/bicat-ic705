'use client';
// Step 2: what gets flashed (B-ICAT, Icom + boot key, or nothing), patched in a Web Worker, with the boot-loop check.
// "Has this radio had B-ICAT before?" sets the default: a first install gets Icom + boot key (logic.ts defaultChoice).
// The power rules are here, where the user can save the file; building needs step 0's backups (fwBackupBlock) and, for
// a held release or choice, the hold tick.
import type { W } from './store';
import { GROUP_NAME, STEP_NAMES, sha256hex, verOf } from './release';
import { cardCheck, current, startBuild } from './logic';
import PowerRules from './PowerRules';

export default function Step2Flash({ w }: { w: W }) {
  const { rel, choices, choice, sel, run, result } = w;
  if (!rel) return null;

  // one build at a time: a new build, another choice or another file (store.ts) stops the worker of the old one, and
  // a message that arrives from it late is ignored (logic.ts builds)
  async function build() {
    if (!rel || !w.file) return;
    const fw = rel.firmware.find(f => f.id === choice);
    if (!fw) return;
    const B = w.builds.current, id = startBuild(B);
    w.setResult(null); w.setRun({ step: 'input', frac: 0, done: [] });
    const patchText = await (await fetch(`${w.dir}/${fw.patch}`)).text();
    if (!current(B, id)) return;
    const wk = new Worker(`${w.dir}/patch-worker.js`);
    B.wk = wk;
    const input = w.file.data.slice(0).buffer;
    wk.onmessage = async (ev: MessageEvent) => {
      if (!current(B, id)) { wk.terminate(); return; }
      const m = ev.data;
      if (m.type === 'progress') {
        w.setRun(r => {
          const done = r ? [...r.done] : [];
          if (r && r.step !== m.step && !done.includes(r.step)) done.push(r.step);
          return { step: m.step, frac: m.frac, done };
        });
      } else {
        wk.terminate(); B.wk = null; w.setRun(null);
        if (m.type === 'done') {
          const out = new Uint8Array(m.output);
          const sha = m.ok ? await sha256hex(out) : '';
          if (!current(B, id)) return;
          // the release names the tested file's SHA-256 too (the card check): a passed build must have it
          if (m.ok && fw.output_sha256 && !cardCheck(fw.output_sha256, sha).ok) {
            w.setResult({ fw, output: null, checks: m.checks, ok: false, err: `SHA256: the built file's SHA-256 ${sha} is not the tested ${fw.output_sha256}` });
            return;
          }
          if (w.saveUrl.current) URL.revokeObjectURL(w.saveUrl.current);
          w.saveUrl.current = m.ok ? URL.createObjectURL(new Blob([out as any], { type: 'application/octet-stream' })) : '';
          w.setResult({ fw, output: m.ok ? out : null, checks: m.checks, ok: m.ok, sha256: sha });
        } else {
          w.setResult({ fw, output: null, checks: [], ok: false, err: m.type === 'refused' ? `${m.cls}: ${m.detail}` : m.detail });
        }
      }
    };
    wk.postMessage({ input, patchText, gate: fw.gate, kind: fw.kind }, [input]);
  }

  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">2. What gets flashed</h3>
      <p className="text-white/60 text-sm mt-1">Pick one firmware file, or none. It is the only file Icom's updater writes into the radio.</p>
      {!choices.length && <p className="text-white/50 text-sm mt-1">Pick your Icom file first.</p>}
      {choices.length > 0 && (
        <div className="mt-3 rounded-lg border border-white/10 p-3 text-sm" data-testid="had">
          <b>Has this radio had B-ICAT before?</b>
          <span className="block text-white/60 mt-1">Any B-ICAT or boot-key file from this page counts. If you went back
            to Icom's own file since, answer No: that file removed the boot key.</span>
          <div className="mt-2 flex gap-x-4 gap-y-1 flex-wrap">
            <label className="flex gap-2 items-center"><input type="radio" name="had" data-testid="had-no" checked={w.had === 'no'}
              onChange={() => w.setHad('no')} />No, or I'm not sure</label>
            <label className="flex gap-2 items-center"><input type="radio" name="had" data-testid="had-yes" checked={w.had === 'yes'}
              onChange={() => w.setHad('yes')} />Yes, it has had B-ICAT with the boot key</label>
          </div>
        </div>
      )}
      {w.had === 'no' && choices.length > 0 && (
        <div className="mt-3 rounded-lg border border-accent/40 bg-accent/5 p-3 text-sm" data-testid="firstrec">
          <b className="text-accent">Recommended first install: Icom + boot key.</b>{' '}
          <span className="text-white/70">The first file with the boot key rewrites the radio's boot block, and a power cut
            in that second can only be fixed with a flash programmer. Make that one write with Icom's own main program and
            check the boot key works, then install B-ICAT: later installs don't rewrite the boot block.</span>
          {w.backup.flash === 'skip' && <span className="block text-amber-200 mt-1" data-testid="noclip">You have no clip
            backup (step 0): if the power fails during that write, the radio needs a programmer and a flash image to start again.</span>}
        </div>
      )}
      <div className="mt-3 space-y-2">
        {choices.map(c => (
          <label key={c.id} className={`flex gap-3 items-start rounded-lg p-3 border ${choice === c.id ? 'border-accent/70 bg-accent/5' : 'border-white/10'} ${c.offered ? 'cursor-pointer' : 'opacity-60'}`}>
            <input type="radio" name="fw" disabled={!c.offered} checked={choice === c.id} onChange={() => w.setChoice(c.id)} className="mt-1" />
            <span>
              <b>{c.kind === 'bicat' ? `B-ICAT ${rel.release}` : `Icom ${verOf(c)} + boot key only`}</b>
              {c.kind === 'factorykey' && w.had === 'no' && <span className="ml-2 text-xs text-accent">recommended for a first install</span>}
              {c.hold && <span className="ml-2 text-xs text-red-300" data-testid={`held-${c.id}`}>held</span>}
              <span className="block text-sm text-white/60">
                {c.kind === 'bicat'
                  ? `Icom's ${verOf(c)} with the B-ICAT runtime: the HOMEBREW menu and the apps on your card. Includes the boot key.`
                  : "Icom's own main program, unchanged, with the B-ICAT boot key added to the boot block. Use it to get the boot key without B-ICAT, or to go back to factory and keep the key."}
              </span>
              {c.hold && c.offered && <span className="block text-sm text-red-300 mt-1">Held: build it to look at it, not to install it.</span>}
              {!c.offered && <span className="block text-sm text-amber-300 mt-1">Not offered: {c.checks.filter(k => !k.ok).map(k => k.detail).join('; ')}</span>}
              <span className="block text-xs text-white/40 mt-1">Card file name: IC-705\{c.out_name} · tested MD5 {c.output_md5}</span>
            </span>
          </label>
        ))}
        {choices.length > 0 && (
          <label className="flex gap-3 items-start rounded-lg p-3 border border-white/10 cursor-pointer">
            <input type="radio" name="fw" checked={choice === 'none'} onChange={() => w.setChoice('none')} className="mt-1" />
            <span><b>No firmware</b><span className="block text-sm text-white/60">Only build the SD card (B-ICAT is already on the radio).</span></span>
          </label>
        )}
      </div>
      <div className="mt-4 text-sm">
        <p className="text-white/70 font-semibold">Standard in every build (can't be switched off):</p>
        <ul className="mt-1 space-y-1 text-white/60">
          <li>☑ <b>A/B boot key:</b> hold POWER at a cold power-on to start the other firmware slot.</li>
          <li>☑ <b>Flash check:</b> seven checks that the built file is what the radio's loader and updater expect.</li>
          <li>☑ <b>RAM check:</b> this exact file booted from garbage-filled RAM in the emulator, four times, without a fault.</li>
        </ul>
        <p className="text-white/40 mt-1">A file that fails any of them is not offered.</p>
      </div>
      {sel && sel.hold && !rel.hold && (
        <div className="mt-4 rounded-xl border border-red-400/50 bg-red-500/10 p-4 text-red-200 text-sm" data-testid="holdfw">
          <b>Hold on this firmware choice.</b> Build the file to look at it, not to install it.
          <label className="mt-3 flex gap-2 items-start text-red-100">
            <input type="checkbox" checked={w.holdOK} onChange={e => w.setHoldOK(e.target.checked)} className="mt-1" />
            <span>I understand. I'm testing, and I have a full flash backup of my radio and a way to write it back.</span>
          </label>
        </div>
      )}
      {sel && <PowerRules />}
      {sel && (
        <button
          disabled={!!run || (w.held && !w.holdOK) || !!w.fwBackupWhy} onClick={build} data-testid="build"
          className="mt-4 rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40">
          Build and check
        </button>
      )}
      {sel && w.held && !w.holdOK && <p className="text-xs text-red-300 mt-2">Tick the hold notice first.</p>}
      {sel && w.fwBackupWhy && <p className="text-xs text-red-300 mt-2" data-testid="needbackup">Step 0 first: {w.fwBackupWhy}.</p>}
      {run && (
        <ol className="mt-4 space-y-1 text-sm">
          {Object.keys(STEP_NAMES).map(s => (
            <li key={s} className={run.done.includes(s) ? 'text-accent' : s === run.step ? 'text-white' : 'text-white/30'}>
              {run.done.includes(s) ? '✓' : s === run.step ? '…' : '·'} {STEP_NAMES[s]}
              {s === run.step && s === 'compress' && ` ${Math.round(run.frac * 100)} %`}
            </li>
          ))}
        </ol>
      )}
      {result && (
        <div className="mt-4" data-testid="result">
          {result.err && <p className="text-red-300 text-sm">Stopped: {result.err}. Nothing was made.</p>}
          {result.checks.length > 0 && (
            <table className="w-full text-sm mt-2">
              <tbody>
                {result.checks.map(c => (
                  <tr key={c.id} className="border-t border-white/10 align-top">
                    <td className={`py-1 pr-2 ${c.ok ? 'text-accent' : 'text-red-300'}`}>{c.ok ? '✓' : '✗'}</td>
                    <td className="py-1 pr-2 text-white/40">{GROUP_NAME[c.group] || c.group}</td>
                    <td className="py-1"><span className="text-white/80">{c.name}</span><span className="block text-xs text-white/40 break-all">{c.detail}</span></td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
          {result.ok && result.output && (
            <div className="mt-3 rounded-lg border border-accent/40 bg-accent/5 p-3 text-sm" data-testid="ok">
              <b className="text-accent">All checks passed.</b> {result.fw.out_name} · {result.output.length.toLocaleString()} bytes · MD5 {result.fw.output_md5}
              <span className="block text-xs text-white/50 break-all" data-testid="oksha">SHA-256 {result.sha256}</span>
              {/* a backup answer or the hold tick taken back after the build: no Save (step 7 checks the same) */}
              {!w.fwBackupWhy && !(w.held && !w.holdOK) && (
                <div className="mt-2 flex gap-3 flex-wrap">
                  <a href={w.saveUrl.current} download={result.fw.out_name} className="rounded-lg border border-accent/60 px-3 py-1.5 text-accent hover:bg-accent/10">Save {result.fw.out_name}</a>
                  <span className="text-white/50 self-center">or put it on the card in step 7.</span>
                </div>
              )}
            </div>
          )}
          {!result.ok && !result.err && <p className="text-red-300 text-sm mt-2">A check failed: the file is not offered.</p>}
        </div>
      )}
    </section>
  );
}
