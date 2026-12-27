'use client';
// The map maker page's state checklist: one set of ticks for the map layers (MapMaker.tsx, "The ticked states") and
// the road pack (RoadPacks.tsx, section 7). The ticks live in lib/statepick.ts. The region buttons are the road set's
// divisions (index.json), so they appear once that has loaded.
import { useEffect, useState } from 'react';
import { NavPack, STATES, STATE_NAME, loadNavSet } from '@/lib/navpacks';
import { setTicked, useStatePick } from '@/lib/statepick';

export default function StatePicker() {
  const { ticked, busy } = useStatePick();
  const [divs, setDivs] = useState<NavPack[]>([]);
  useEffect(() => { loadNavSet().then(s => setDivs(s.packs.filter(p => p.kind === 'division'))).catch(() => {}); }, []);
  const toggle = (s: string) => setTicked(t => (t.includes(s) ? t.filter(x => x !== s) : [...t, s]));
  return (
    <section className="card-glass p-5" id="states" data-testid="statepicker">
      <h3 className="text-lg font-bold">Which states?</h3>
      <p className="text-white/60 text-sm mt-1">
        Tick the states you want maps and roads for. The map layers (sections 1 and 2) take only the tiles inside these
        states, and section 7 picks the road pack that has them. For a small area, or outside the US, draw a box in
        section 1 instead.
      </p>
      <fieldset className="mt-3">
        <legend className="text-sm text-white/80">Where will you go?</legend>
        <div className="mt-2 grid grid-cols-2 sm:grid-cols-3 md:grid-cols-4 gap-x-3 gap-y-1 text-sm" data-testid="statelist">
          {STATES.map(([s, name]) => (
            <label key={s} className="flex items-center gap-2 cursor-pointer">
              <input type="checkbox" checked={ticked.includes(s)} onChange={() => toggle(s)} data-testid={`state-${s}`} disabled={busy > 0} />
              <span className={ticked.includes(s) ? 'text-white' : 'text-white/70'}>{name}</span>
            </label>
          ))}
        </div>
      </fieldset>
      <div className="mt-2 flex flex-wrap gap-2 text-xs" data-testid="divisions">
        {divs.length > 0 && <span className="text-white/50">A whole region:</span>}
        {divs.map(d => (
          <button key={d.id} onClick={() => setTicked(d.states)} disabled={busy > 0} data-testid={`div-${d.id}`}
            className="rounded border border-white/20 px-2 py-0.5 text-white/70 hover:border-accent/60">{d.name}</button>
        ))}
        {ticked.length > 0 && <button onClick={() => setTicked([])} disabled={busy > 0} className="rounded border border-white/20 px-2 py-0.5 text-white/50" data-testid="clear">Clear</button>}
      </div>
      {ticked.length > 0 && <p className="text-xs text-white/50 mt-2" data-testid="ticked">Ticked: {ticked.map(s => STATE_NAME[s] || s).join(', ')}</p>}
    </section>
  );
}
