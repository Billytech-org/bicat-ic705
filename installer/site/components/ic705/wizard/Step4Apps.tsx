'use client';
// Step 4: the apps on the card: groups, tick boxes, sizes, licences, credits, the module-region (t2exec) notes.
import type { W } from './store';
import { kb } from './release';

export default function Step4Apps({ w }: { w: W }) {
  const { rel, picked } = w;
  if (!rel) return null;
  const t2 = w.get('BICAT.CFG', 't2exec') === '1';
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">4. Apps on the card</h3>
      <p className="text-white/60 text-sm mt-1">Apps and settings, run from the card and never flashed. Every file is checked (SHA-256) after download and read back after writing.</p>
      {rel.groups.map(([g, gname]) => {
        const list = rel.apps.filter(a => a.group === g);
        if (!list.length) return null;
        return (
          <div key={g} className="mt-4">
            <p className="text-white/70 font-semibold text-sm">{gname}</p>
            <div className="grid sm:grid-cols-2 gap-x-4">
              {list.map(a => {
                const blocked = a.requires.some(r => !picked[r]);
                return (
                  <label key={a.key} className={`flex gap-2 items-start py-1 text-sm ${a.standard || blocked ? 'opacity-70' : 'cursor-pointer'}`}>
                    <input type="checkbox" disabled={a.standard || blocked} checked={a.standard || (!!picked[a.key] && !blocked)}
                      onChange={e => w.setPicked(p => ({ ...p, [a.key]: e.target.checked }))} className="mt-1" />
                    <span>
                      <b>{a.title}</b> <span className="text-white/40">{kb(a.bytes)}</span>
                      {a.page && <> · <a href={`/ham/icom/ic705/${a.page}/`} className="text-accent underline" target="_blank">manual</a></>}
                      {a.licence && a.licence !== rel.licence && <span className="ml-1 rounded border border-white/20 px-1 text-[10px] text-white/60">{a.licence}</span>}
                      <span className="block text-white/50 text-xs">{a.role}</span>
                      {a.needs_t2 && picked[a.key] && !t2 && <span className="block text-amber-300 text-xs">Needs t2exec=1 (step 5) for {a.needs_t2}.</span>}
                      {a.credits && a.credits.length > 0 && (
                        <span className="block text-white/40 text-[11px]">Includes: {a.credits.map(([t, u], i) => (
                          <span key={i}>{i > 0 && '; '}{u ? <a href={u} className="underline" target="_blank" rel="noreferrer">{t}</a> : t}</span>))}</span>
                      )}
                    </span>
                  </label>
                );
              })}
            </div>
          </div>
        );
      })}
      <p className="text-xs text-white/40 mt-2">
        Added when needed: {rel.shared.map(s => `${s.file} (${s.role})`).join('; ')}. Always: BICAT.CFG and the settings
        files of the apps, made from your choices in steps 3, 5 and 6.
      </p>
    </section>
  );
}
