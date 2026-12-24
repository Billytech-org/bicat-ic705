'use client';
// One setting: label, a control by type, the default, help, where it is on the radio, and what is wrong with it.
import type { SchemaKey } from './types';
import type { W } from './store';
import { checkValue } from './cfgwrite';

// common APRS symbols for the symbol fields (any two characters are allowed); the page renders the list once
// (<AprsSymbols />) and every aprssym field points to it
const APRS_SYMBOLS: [string, string][] = [['/>', 'Car'], ['/-', 'House'], ['/[', 'Walker'], ['/<', 'Motorcycle'],
  ['/b', 'Bicycle'], ['/k', 'Pickup truck'], ['/v', 'Van'], ['/j', 'Jeep'], ['/R', 'RV'], ['/Y', 'Yacht'],
  ['/O', 'Balloon'], ['/_', 'Weather station'], ['/#', 'Digipeater']];

export function AprsSymbols() {
  return <datalist id="aprs-symbols">{APRS_SYMBOLS.map(([s, n]) => <option key={s} value={s}>{n}</option>)}</datalist>;
}

export default function Field({ w, f, k, ro, note }: { w: W; f: string; k: SchemaKey; ro?: boolean; note?: string }) {
  const v = w.get(f, k.key);
  const why = ro ? '' : checkValue(k, v);
  const id = `f-${f}-${k.key}`;
  const shown = (x: string) => (k.choices?.find(c => c[0] === x)?.[1] ?? (x === '' ? '(empty)' : x));
  const cls = `mt-1 w-full rounded bg-white/5 border px-2 py-1 ${why ? 'border-red-400' : 'border-white/15'}`;
  // help, where it is, and the error are read with the control (aria-describedby); digits get the number keyboard
  const aria = { 'aria-describedby': `${id}-help${why ? ` ${id}-err` : ''}`, 'aria-invalid': why ? true : undefined };
  const numeric = k.type === 'digits' || (k.type === 'int' && (k.min ?? 0) >= 0);
  let control;
  if (k.type === 'bool') {
    control = <input type="checkbox" data-testid={id} {...aria} disabled={ro} checked={v === '1'} onChange={e => w.set(f, k.key, e.target.checked ? '1' : '0')} className="mt-1" />;
  } else if (k.type === 'choice' || k.widget === 'app') {
    const opts: [string, string][] = k.choices ?? [['', 'none (the radio starts like stock)'],
      ...w.need.filter(n => /\.APP$/.test(n)).map(n => [n, n] as [string, string])];
    if (!opts.some(o => o[0] === v)) opts.push([v, v]);
    control = (
      <select data-testid={id} {...aria} disabled={ro} value={v} onChange={e => w.set(f, k.key, e.target.value)} className={cls}>
        {opts.map(([val, label]) => <option key={val} value={val}>{label}</option>)}
      </select>
    );
  } else {
    control = (
      <input data-testid={id} {...aria} disabled={ro} value={v} list={k.widget === 'aprssym' ? 'aprs-symbols' : undefined}
        type={k.secret ? 'password' : undefined} autoComplete={k.secret ? 'off' : undefined}
        inputMode={numeric ? 'numeric' : undefined}
        onChange={e => w.set(f, k.key, k.type === 'call' || k.upper ? e.target.value.toUpperCase() : e.target.value)} className={cls} />
    );
  }
  return (
    <div className="py-2 border-t border-white/10 text-sm">
      <label className={k.type === 'bool' ? 'flex gap-2 items-start' : 'block'}>
        {k.type === 'bool' && control}
        <span><b className="text-white/85">{k.label}</b>{v !== k.card && <span className="ml-1 text-accent" title="changed">•</span>}
          <span className="ml-2 text-white/40 text-xs">default {shown(k.default)}</span></span>
        {k.type !== 'bool' && control}
      </label>
      <div id={`${id}-help`}>
        <p className="text-white/50 text-xs mt-1">{k.help}</p>
        <p className="text-white/35 text-xs">{note ?? (k.radio ? `On the radio: ${k.radio}` : 'File only (not on the radio)')}</p>
      </div>
      {why && <p className="text-red-300 text-xs" id={`${id}-err`} data-testid={`err-${id}`}>{why}</p>}
    </div>
  );
}
