// Pure rules of the wizard, without React or the browser: no runtime imports and only erasable TypeScript, so node
// runs this file as it is (the IC705 repo's tests/installer/t_wizard_logic.mjs tests it).
import type { Built } from './types';

// bytes <-> one character per byte (latin1): a kept file's bytes go through keepFile unchanged (TextDecoder('latin1')
// is windows-1252 and TextEncoder UTF-8, so neither is used)
export function latin1(b: Uint8Array): string {
  let s = '';
  for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode(...b.subarray(i, i + 8192));
  return s;
}
export function latin1Bytes(s: string): Uint8Array {
  const b = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i) & 0xff;
  return b;
}

// the firmware file may go on the card only from a finished, passed build of exactly the choice now picked and the
// Icom file now loaded (picking another choice or file after a build must not put the old build on the card)
export function fwReady(r: Built | null, choice: string, md5: string | undefined): boolean {
  return !!r && r.ok && !!r.output && r.fw.id === choice && !!md5 && r.fw.input_md5 === md5;
}

// builds in the Web Worker: each gets a number; a message of a build that is no longer the current one is ignored
export type Builds = { n: number; cur: number; wk: { terminate(): void } | null };
export function newBuilds(): Builds { return { n: 0, cur: 0, wk: null }; }
export function startBuild(b: Builds): number {
  if (b.wk) { b.wk.terminate(); b.wk = null; }
  b.cur = ++b.n;
  return b.cur;
}
export function current(b: Builds, id: number): boolean { return id !== 0 && b.cur === id; }
export function cancelBuilds(b: Builds) {
  if (b.wk) { b.wk.terminate(); b.wk = null; }
  b.cur = 0;
}

// step 7: what stops the firmware going on the card ('' = nothing)
export function fwCardBlock(fwOnCard: boolean, backupDone: boolean, hold: boolean, holdOK: boolean): string {
  if (!fwOnCard) return '';
  if (!backupDone) return 'The firmware on the card needs step 0: answer every backup line first.';
  if (hold && !holdOK) return 'The firmware on the card needs the hold notice at the top of the page ticked.';
  return '';
}

// step 0: Next waits for an answer (done or skip) on every backup line
export function backupBlocker(b: Record<string, string>): string {
  return Object.values(b).every(v => v !== '') ? '' : 'answer every backup line (done, or skip it)';
}

// step 6: the app started at power-on must be on the card
export function runBlocker(run: string, need: string[]): string {
  return !run || need.includes(run) ? '' : `B-ICAT, Start at power-on: ${run} is not on the card (tick its app in step 4, or pick another)`;
}

// today's date where the user is (YYYY-MM-DD; toISOString would give the UTC date)
export function localDate(d: Date): string {
  const p = (x: number) => String(x).padStart(2, '0');
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`;
}

// step 7: write / zip need every step 0-6 blocker empty (blockers[s] = step s's, '' = clear), then the firmware rule
export const STEPS = ['Back up first', 'Your Icom file', 'What gets flashed', 'Your station', 'Apps on the card',
  'Transmit and safety', 'App settings', 'Review and write'];
export function writeBlock(blockers: string[], fwBlock: string): string {
  const s = blockers.findIndex(b => b !== '');
  return s >= 0 ? `Step ${s} (${STEPS[s]}): ${blockers[s]}` : fwBlock;
}

// the name the user's file is saved under when it is not kept: <name>.OLD, else .OLD2 ... .OLD99 (never over an
// older one; FAT names compare in any case); null when all are taken
export function oldName(name: string, have: Set<string>): string | null {
  const up = new Set(Array.from(have, n => n.toUpperCase()));
  for (let i = 1; i < 100; i++) {
    const n = `${name}.OLD${i > 1 ? i : ''}`;
    if (!up.has(n.toUpperCase())) return n;
  }
  return null;
}
