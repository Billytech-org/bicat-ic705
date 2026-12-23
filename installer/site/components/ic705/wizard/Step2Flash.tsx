'use client';
// Step 2: what gets flashed (B-ICAT, Icom + boot key, or nothing), patched in a Web Worker, with the boot-loop check.
import type { W } from './store';
import { GROUP_NAME, STEP_NAMES, verOf } from './release';
import { current, startBuild } from './logic';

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
    wk.onmessage = (ev: MessageEvent) => {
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
          if (w.saveUrl.current) URL.revokeObjectURL(w.saveUrl.current);
          w.saveUrl.current = m.ok ? URL.createObjectURL(new Blob([out as any], { type: 'application/octet-stream' })) : '';
          w.setResult({ fw, output: m.ok ? out : null, checks: m.checks, ok: m.ok });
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
      <div className="mt-3 space-y-2">
        {choices.map(c => (
          <label key={c.id} className={`flex gap-3 items-start rounded-lg p-3 border ${choice === c.id ? 'border-accent/70 bg-accent/5' : 'border-white/10'} ${c.offered ? 'cursor-pointer' : 'opacity-60'}`}>
            <input type="radio" name="fw" disabled={!c.offered} checked={choice === c.id} onChange={() => w.setChoice(c.id)} className="mt-1" />
            <span>
              <b>{c.kind === 'bicat' ? `B-ICAT ${rel.release}` : `Icom ${verOf(c)} + boot key only`}</b>
              <span className="block text-sm text-white/60">
                {c.kind === 'bicat'
                  ? `Icom's ${verOf(c)} with the B-ICAT runtime: the HOMEBREW menu and the apps on your card. Includes the boot key.`
                  : "Icom's own main program, unchanged, with the B-ICAT boot key added to the boot block. Use it to get the boot key without B-ICAT, or to go back to factory and keep the key."}
              </span>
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
      {sel && (
        <button
          disabled={!!run || (rel.hold && !w.holdOK) || !w.backupDone} onClick={build} data-testid="build"
          className="mt-4 rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40">
          Build and check
        </button>
      )}
      {sel && rel.hold && !w.holdOK && <p className="text-xs text-red-300 mt-2">Tick the hold notice above first.</p>}
      {sel && !w.backupDone && <p className="text-xs text-red-300 mt-2" data-testid="needbackup">Answer every backup line of step 0 first.</p>}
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
              <div className="mt-2 flex gap-3 flex-wrap">
                <a href={w.saveUrl.current} download={result.fw.out_name} className="rounded-lg border border-accent/60 px-3 py-1.5 text-accent hover:bg-accent/10">Save {result.fw.out_name}</a>
                <span className="text-white/50 self-center">or put it on the card in step 7.</span>
              </div>
            </div>
          )}
          {!result.ok && !result.err && <p className="text-red-300 text-sm mt-2">A check failed: the file is not offered.</p>}
        </div>
      )}
    </section>
  );
}
