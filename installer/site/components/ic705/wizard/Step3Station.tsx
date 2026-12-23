'use client';
// Step 3: who you are, written to every file that needs it (the identity keys of the settings schema).
import type { W } from './store';
import { stepOf } from './store';
import Field from './Field';
import { checkCross } from './cfgwrite';

export default function Step3Station({ w }: { w: W }) {
  const { schema, rel } = w;
  if (!schema || !rel) return null;
  const have = new Set(rel.apps.map(a => a.key));
  const files = Object.keys(schema.files).filter(f => schema.files[f].apps.some(a => a === '*' || have.has(a))
    && schema.files[f].keys.some(k => stepOf(k) === 3));
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">3. Your station</h3>
      <p className="text-white/60 text-sm mt-1">Written to every settings file that needs it. Test calls are fine for a
        look around; the apps refuse to transmit with the placeholders.</p>
      {files.map(f => {
        const d = schema.files[f], used = w.cfgFiles.includes(f);
        return (
          <div key={f} className="mt-5">
            <p className="font-semibold">{d.title} <span className="text-white/40 text-xs">{f}</span>
              {!used && <span className="ml-2 text-xs text-white/40">(used when {d.title} is on the card: step 4)</span>}</p>
            {d.keys.filter(k => stepOf(k) === 3).map(k => <Field key={k.key} w={w} f={f} k={k} />)}
            {!used && checkCross(schema, w.profile, f).map(x => (   // a file not on the card yet: its rules as a note
              <p key={x} className="text-xs text-amber-300 mt-2" data-testid={`cross-${f}`}>With {d.title} on the card: {x}</p>
            ))}
            {f === 'FRNK.CFG' && (
              <p className="text-xs text-white/50 mt-2">
                The call sign above is FRANKEN's too (DMR text, YSF, M17). A DMR ID comes from{' '}
                <a href="https://radioid.net/" className="text-accent underline" target="_blank" rel="noreferrer">RadioID.net</a>.
                D-STAR is Icom's own: set MENU › SET › My Station › My Call Sign and TX Message on the radio;
                FRANKEN's &quot;D-STAR heard → DV&quot; (step 6) hands the radio over to it.
              </p>
            )}
          </div>
        );
      })}
    </section>
  );
}
