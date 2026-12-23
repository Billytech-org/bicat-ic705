'use client';
// Step 6: every key of every settings file of the chosen apps, one collapsed section per file. Keys asked in steps 3
// and 5 are shown read-only here; "Reset this app" puts the file back to the defaults. Open sections stay open
// across Back / Next (store open6).
import type { W } from './store';
import { stepOf } from './store';
import Field from './Field';

export default function Step6Settings({ w }: { w: W }) {
  const { schema } = w;
  if (!schema) return null;
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">6. App settings (optional)</h3>
      <p className="text-white/60 text-sm mt-1">Every setting of the apps on your card. You can change all of them later
        on the radio; the defaults are the apps' own.</p>
      {w.cfgFiles.map(f => {
        const d = schema.files[f], changed = d.keys.filter(k => w.get(f, k.key) !== k.card).length;
        return (
          <details key={f} className="mt-3 rounded-lg border border-white/10 p-3" data-testid={`sec-${f}`} open={!!w.open6[f]}
            onToggle={e => { const o = (e.currentTarget as HTMLDetailsElement).open; w.setOpen6(x => (!!x[f] === o ? x : { ...x, [f]: o })); }}>
            <summary className="cursor-pointer"><b>{d.title}</b> <span className="text-white/40 text-xs">{f}</span>
              {changed > 0 && <span className="ml-2 text-xs text-accent">{changed} changed</span>}</summary>
            <button onClick={() => w.resetFile(f)} className="mt-2 text-xs underline text-white/60">Reset this app</button>
            {d.keys.map(k => {
              const s = k.link ? 0 : stepOf(k);
              const note = k.link ? `Always the same as ${k.link[0]} ${k.link[1]} (step 3).` : s !== 6 ? `Set in step ${s}.` : undefined;
              return <Field key={k.key} w={w} f={f} k={k} ro={s !== 6} note={note} />;
            })}
          </details>
        );
      })}
    </section>
  );
}
