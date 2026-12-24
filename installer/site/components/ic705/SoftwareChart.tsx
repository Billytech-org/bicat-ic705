'use client';
// Bar chart of the program size of every IC-705 app (lib/ic705software.ts). One measure, one hue (#0d9488,
// validated against the page surface #0a0c0f: lightness band and contrast pass), grouped under headings, so no
// legend. Hover or keyboard focus on a row shows the tooltip; a table view carries every value.
import { useState } from 'react';
import Link from 'next/link';
import { SW_GROUPS, SW_RELEASE, type SwApp } from '@/lib/ic705software';

const BAR = '#0d9488';
const BAR_HOT = '#2dd4bf';
const kb = (b: number) => b / 1024;
const fmt = (b: number) => `${kb(b).toFixed(1)} KB`;
const ALL = SW_GROUPS.flatMap((g) => g.apps);
const TOTAL = ALL.reduce((s, a) => s + a.bytes, 0);
const MAX_KB = 125;                                   // the axis: a clean round end above the largest app
const TICKS = [0, 25, 50, 75, 100, 125];

function Row({ a, hot, setHot }: { a: SwApp; hot: string | null; setHot: (s: string | null) => void }) {
  const on = hot === a.name;
  const pct = (kb(a.bytes) / MAX_KB) * 100;
  const name = a.slug ? <Link href={`/ham/icom/ic705/${a.slug}/`} className="hover:text-white">{a.name}</Link> : a.name;
  return (
    <div
      className="relative grid grid-cols-[9.5rem_1fr] sm:grid-cols-[11rem_1fr] items-center gap-3 py-[5px] outline-none"
      tabIndex={0}
      onMouseEnter={() => setHot(a.name)} onMouseLeave={() => setHot(null)}
      onFocus={() => setHot(a.name)} onBlur={() => setHot(null)}
      aria-label={`${a.name}: ${fmt(a.bytes)}`}
      data-testid="sw-row"
    >
      <span className="text-sm text-white/75 truncate text-right">{name}</span>
      <div className="relative h-[14px]">
        <div
          className="absolute left-0 top-0 h-full rounded-r-[4px] transition-colors"
          style={{ width: `${pct}%`, background: on ? BAR_HOT : BAR }}
        />
        <span className="absolute top-1/2 -translate-y-1/2 text-xs text-white/60 pl-2 whitespace-nowrap" style={{ left: `${pct}%` }}>
          {kb(a.bytes).toFixed(0)}
        </span>
        {on && (
          <div role="tooltip" className="absolute z-10 -top-2 -translate-y-full rounded-lg border border-white/15 bg-[#12161b] px-3 py-2 text-xs text-white/80 shadow-lg whitespace-nowrap"
               style={{ left: `min(${pct}%, 60%)` }}>
            <div className="font-semibold text-white">{a.name}</div>
            <div>{fmt(a.bytes)} of code ({a.bytes.toLocaleString('en-US')} bytes)</div>
            <div className="text-white/50">{a.files.join(' + ')}</div>
          </div>
        )}
      </div>
    </div>
  );
}

export default function SoftwareChart() {
  const [hot, setHot] = useState<string | null>(null);
  return (
    <figure className="card-glass rounded-xl p-5" data-testid="sw-chart">
      <figcaption>
        <p className="font-semibold text-white">The apps I've written for the IC-705, by program size</p>
        <p className="text-sm text-white/55 mt-1">
          {ALL.length} programs, {(TOTAL / 1024).toFixed(0)} KB of code in all, release {SW_RELEASE}. Kilobytes of the app
          files on the SD card (the program, plus any module it loads); icons, settings, map symbols and pictures are left
          out. Hover a bar for details.
        </p>
      </figcaption>

      <div className="mt-5">
        {/* axis */}
        <div className="grid grid-cols-[9.5rem_1fr] sm:grid-cols-[11rem_1fr] gap-3">
          <span />
          <div className="relative h-4 text-[11px] text-white/40">
            {TICKS.map((t) => (
              <span key={t} className="absolute -translate-x-1/2 whitespace-nowrap" style={{ left: `${(t / MAX_KB) * 100}%` }}>{t}{t === MAX_KB ? ' KB' : ''}</span>
            ))}
          </div>
        </div>
        <div className="relative">
          {/* gridlines behind the bars */}
          <div className="pointer-events-none absolute inset-0 grid grid-cols-[9.5rem_1fr] sm:grid-cols-[11rem_1fr] gap-3">
            <span />
            <div className="relative">
              {TICKS.map((t) => (
                <span key={t} className="absolute top-0 bottom-0 w-px bg-white/[0.07]" style={{ left: `${(t / MAX_KB) * 100}%` }} />
              ))}
            </div>
          </div>
          {SW_GROUPS.map((g) => (
            <div key={g.group} className="relative mt-3 first:mt-1">
              <p className="text-[11px] uppercase tracking-wider text-white/45 mb-1">
                {g.group} <span className="normal-case tracking-normal text-white/30">· {(g.apps.reduce((s, a) => s + a.bytes, 0) / 1024).toFixed(0)} KB</span>
              </p>
              {g.apps.map((a) => <Row key={a.name} a={a} hot={hot} setHot={setHot} />)}
            </div>
          ))}
        </div>
      </div>

      <details className="mt-5 text-sm text-white/70">
        <summary className="cursor-pointer text-white/60 hover:text-white">Show as a table</summary>
        <table className="mt-3 w-full text-left text-xs" data-testid="sw-table">
          <thead className="text-white/50"><tr><th className="py-1 pr-3">Group</th><th className="pr-3">App</th><th className="pr-3">Files</th><th className="text-right">Bytes</th></tr></thead>
          <tbody>
            {SW_GROUPS.flatMap((g) => g.apps.map((a) => (
              <tr key={a.name} className="border-t border-white/10">
                <td className="py-1 pr-3 text-white/50">{g.group}</td><td className="pr-3">{a.name}</td>
                <td className="pr-3 text-white/50">{a.files.join(', ')}</td><td className="text-right tabular-nums">{a.bytes.toLocaleString('en-US')}</td>
              </tr>
            )))}
            <tr className="border-t border-white/20 font-semibold"><td className="py-1" colSpan={3}>Total</td><td className="text-right tabular-nums">{TOTAL.toLocaleString('en-US')}</td></tr>
          </tbody>
        </table>
      </details>
    </figure>
  );
}
