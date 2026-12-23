'use client';
// "Load my settings": SETUP.JSON from the card (File System Access) or from a file the user picks; fills every step.
import { useState } from 'react';
import type { W } from './store';
import { loadSetup, setupTooBig } from './setup';

export default function LoadSetup({ w }: { w: W }) {
  const [msg, setMsg] = useState('');
  const fsa = typeof window !== 'undefined' && 'showDirectoryPicker' in window;
  async function apply(file: File) {
    try {
      const big = setupTooBig(file.size);
      if (big) throw new Error(big);
      const got = loadSetup(w.schema!, await file.text(), w.rel!.apps.map(a => a.key));
      w.setVals(got.files); w.setFwHint(got.firmware);
      if (got.apps.length) w.setPicked(p => Object.fromEntries(Object.keys(p).map(k => [k, got.apps.includes(k)])));
      const n = Object.values(got.files).reduce((a, kv) => a + Object.keys(kv).length, 0);
      setMsg(`Loaded ${n} settings (${got.from}).`
        + (got.dropped.length ? ` Not in this release, dropped: ${got.dropped.join(', ')}.` : '')
        + (got.invalid.length ? ` No longer valid here, fix them in their step: ${got.invalid.join('; ')}.` : '')
        + (got.missingApps.length ? ` Apps this release does not have: ${got.missingApps.join(', ')}.` : ''));
    } catch (e: any) { setMsg('Not loaded: ' + (e?.message || e)); }
  }
  async function fromCard() {
    let f: File;
    try {
      const root = await (window as any).showDirectoryPicker({ mode: 'read' });
      const apps = await (await root.getDirectoryHandle('IC-705')).getDirectoryHandle('Apps');
      f = await (await apps.getFileHandle('SETUP.JSON')).getFile();
    } catch (e: any) { setMsg(e?.name === 'AbortError' ? '' : 'No IC-705\\Apps\\SETUP.JSON on that card.'); return; }
    await apply(f);
  }
  return (
    <div className="rounded-xl border border-white/10 p-3 text-sm flex flex-wrap gap-3 items-center">
      <b>Set up before?</b>
      {fsa && <button onClick={fromCard} className="rounded border border-accent/60 px-3 py-1 text-accent focus-visible:outline focus-visible:outline-2 focus-visible:outline-accent">Load my settings from the card ...</button>}
      <label className="cursor-pointer underline text-white/70 rounded px-1 focus-within:outline focus-within:outline-2 focus-within:outline-accent">
        {fsa ? 'or pick SETUP.JSON' : 'Load my settings: pick SETUP.JSON'}
        <input type="file" accept=".json,.JSON" className="sr-only" data-testid="loadsetup"
          onChange={e => { const f = e.target.files?.[0]; if (f) apply(f); e.target.value = ''; }} /></label>
      {msg && <span className="text-white/60" role="status" data-testid="loadmsg">{msg}</span>}
    </div>
  );
}
