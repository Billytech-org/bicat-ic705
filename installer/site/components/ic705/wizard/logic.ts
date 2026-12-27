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

// step 7: what stops the firmware going on the card ('' = nothing). backupWhy: fwBackupBlock's answer; hold: the
// release or the chosen firmware is held (heldFw)
export function fwCardBlock(fwOnCard: boolean, backupWhy: string, hold: boolean, holdOK: boolean): string {
  if (!fwOnCard) return '';
  if (backupWhy) return `The firmware on the card needs step 0: ${backupWhy}.`;
  if (hold && !holdOK) return 'The firmware on the card needs the hold notice ticked.';
  return '';
}

// step 0: Next waits for an answer on every backup line (a skip counts: an SD card without firmware needs no backup)
export function backupBlocker(b: Record<string, string>): string {
  return Object.values(b).every(v => v !== '') ? '' : 'answer every backup line (done, or skip it)';
}

// step 0 -> step 2: what stops building the firmware file ('' = nothing). The BACKUP app: done, or 'first' (no B-ICAT on
// the radio yet, so no BACKUP app). Icom's own settings backup: done (always possible). The clip read: done or
// knowingly skipped (most people have no programmer; step 2 says what that means).
export function fwBackupBlock(b: Record<string, string>): string {
  if (b.bkapp !== 'done' && b.bkapp !== 'first') return 'the BACKUP app line needs Done, or "first install" if B-ICAT is not on the radio yet';
  if (b.icomset !== 'done') return "Icom's settings backup needs Done (MENU › SET › SD Card › Save Setting)";
  if (b.flash !== 'done' && b.flash !== 'skip') return 'the clip backup line needs an answer';
  return '';
}

// step 2: has this radio had B-ICAT before? '' not answered, 'yes', 'no' (first install, or not sure). The default
// choice: 'no' -> Icom + boot key (the first boot-block write with Icom's own main program), 'yes' -> B-ICAT; only an
// offered choice that is not held; else No firmware. '' -> nothing picked yet.
export type Pick = { id: string; kind: string; offered: boolean; hold?: boolean };
export function defaultChoice(choices: Pick[], had: string): string {
  if (!choices.length) return 'none';
  if (had !== 'yes' && had !== 'no') return '';
  const want = had === 'no' ? 'factorykey' : 'bicat';
  const c = choices.find(x => x.kind === want && x.offered && !x.hold);
  return c ? c.id : 'none';
}
// a choice needs the hold tick when the whole release or this firmware choice is held
export function heldFw(relHold: boolean, fw: { hold?: boolean } | undefined): boolean {
  return relHold || !!fw?.hold;
}
// step 2's Next: wait for the build; with an Icom file loaded, the question must be answered
export function flashBlocker(nChoices: number, had: string, building: boolean): string {
  if (building) return 'wait for the build to finish';
  if (nChoices && had !== 'yes' && had !== 'no') return 'answer the question: has this radio had B-ICAT before?';
  return '';
}

// step 7: the firmware file read back from the card after writing, against the tested SHA-256
export function cardCheck(want: string, got: string): { ok: boolean; text: string } {
  const ok = !!want && want === got;
  return { ok, text: ok ? `PASS: the firmware file on the card has the tested SHA-256 ${want}`
    : `FAIL: the firmware file on the card has SHA-256 ${got || '(unreadable)'}, the tested file has ${want}. Do not install it: format the card and write it again.` };
}

// the release the page loads: current.json's, or a previous one named in ?release= that releases.json lists
export type Index = { current?: string; previous?: { release: string; made?: string; hold?: boolean }[] } | null;
export function pickRelease(index: Index, cur: string, want: string | null): string {
  if (!want || want === cur || !index?.previous) return cur;
  return index.previous.some(p => p.release === want) ? want : cur;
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

// "Write to SD card": the names the browser refuses in the picked folder. Chrome on Windows refuses .CFG (its list of
// dangerous file types; seen 2026-12-26). Looking a name up without create makes nothing on the card: a refused name
// is a TypeError, a missing file another error.
export async function refusedNames(dir: { getFileHandle(n: string): Promise<unknown> }, names: string[]): Promise<string[]> {
  const bad: string[] = [];
  for (const n of names) { try { await dir.getFileHandle(n); } catch (e: any) { if (e?.name === 'TypeError') bad.push(n); } }
  return bad;
}
export function refusedText(bad: string[]): string {
  const more = bad.length > 3 ? ` and ${bad.length - 3} more` : '';
  return `this browser does not let a web page write ${bad.slice(0, 3).join(', ')}${more} (Chrome and Edge on Windows block .CFG files). `
    + 'Nothing was written. Use "Download as .zip" and unzip it to the top of the card.';
}
