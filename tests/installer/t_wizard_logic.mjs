// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// The setup wizard's pure rules (the site's components/ic705/wizard/logic.ts and setup.ts), run by node (23.6+ strips
// the types; extensionless relative imports get ".ts" here as Next resolves them):
//   node tests/installer/t_wizard_logic.mjs SITE_DIR SETTINGS_JSON
// SETTINGS_JSON: the schema (python3 tools/cfgschema.py --json OUT).
import { register } from 'node:module';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
register('data:text/javascript,' + encodeURIComponent(`
export async function resolve(spec, ctx, next) {
  if (/^\\.\\.?\\//.test(spec) && !/\\.[cm]?[jt]sx?$/.test(spec)) { try { return await next(spec + '.ts', ctx); } catch {} }
  return next(spec, ctx);
}`));
const [site, settings] = process.argv.slice(2);
const dir = `${site}/components/ic705/wizard`;
const L = await import(pathToFileURL(`${dir}/logic.ts`).href);
const SU = await import(pathToFileURL(`${dir}/setup.ts`).href);
const schema = JSON.parse(readFileSync(settings, 'utf8'));
let n = 0, fails = 0;
const eq = (name, got, want) => {
  n++;
  const ok = JSON.stringify(got) === JSON.stringify(want);
  if (!ok) { fails++; console.log(`FAIL  ${name}: got ${JSON.stringify(got)}, want ${JSON.stringify(want)}`); }
};
const throws = (name, fn, text) => {
  n++;
  try { fn(); fails++; console.log(`FAIL  ${name}: no error, want one with ${JSON.stringify(text)}`); }
  catch (e) { if (!String(e.message).includes(text)) { fails++; console.log(`FAIL  ${name}: ${e.message}`); } }
};

// latin1: every byte value through a string and back; long input (chunked)
const all = new Uint8Array(256).map((_, i) => i), big = new Uint8Array(20000).map((_, i) => (i * 7) & 0xff);
eq('latin1: 256 byte values round trip', Array.from(L.latin1Bytes(L.latin1(all))), Array.from(all));
eq('latin1: one character per byte', L.latin1(all).length, 256);
eq('latin1: 20,000 bytes round trip', L.latin1Bytes(L.latin1(big)).every((b, i) => b === big[i]), true);

// the firmware on the card: only a finished, passed build of exactly this choice and this input file
const fw = { id: 'bicat-E140', input_md5: 'aaa' };
const built = { fw, output: new Uint8Array(4), checks: [], ok: true };
eq('fwReady: the built choice and file', L.fwReady(built, 'bicat-E140', 'aaa'), true);
eq('fwReady: another choice picked after the build (No firmware)', L.fwReady(built, 'none', 'aaa'), false);
eq('fwReady: another choice picked (boot key only)', L.fwReady(built, 'factorykey-E140', 'aaa'), false);
eq('fwReady: another input file', L.fwReady(built, 'bicat-E140', 'bbb'), false);
eq('fwReady: no file', L.fwReady(built, 'bicat-E140', undefined), false);
eq('fwReady: a failed build', L.fwReady({ ...built, ok: false }, 'bicat-E140', 'aaa'), false);
eq('fwReady: no output', L.fwReady({ ...built, output: null }, 'bicat-E140', 'aaa'), false);
eq('fwReady: no build', L.fwReady(null, 'bicat-E140', 'aaa'), false);

// build counter: a late message of an older build is ignored
const b = L.newBuilds();
const first = L.startBuild(b), second = L.startBuild(b);
eq('builds: the older build is stale', [L.current(b, first), L.current(b, second)], [false, true]);
L.cancelBuilds(b);
eq('builds: cancelled, no build is current', L.current(b, second), false);

// step 7: the firmware on the card needs the step-0 backups (fwBackupBlock's answer) and, when held, the hold notice
eq('fwCardBlock: nothing on the card', L.fwCardBlock(false, 'x', true, false), '');
eq('fwCardBlock: backups missing', L.fwCardBlock(true, 'the BACKUP app line needs Done', false, false), 'The firmware on the card needs step 0: the BACKUP app line needs Done.');
eq('fwCardBlock: hold notice unticked', L.fwCardBlock(true, '', true, false).includes('hold notice'), true);
eq('fwCardBlock: backups done, hold ticked', L.fwCardBlock(true, '', true, true), '');
eq('fwCardBlock: nothing held', L.fwCardBlock(true, '', false, false), '');

// step 0: Next waits for an answer on every line (skip counts: an SD card without firmware)
eq('step 0: unanswered', L.backupBlocker({ bkapp: 'done', icomset: '', flash: 'skip' }).length > 0, true);
eq('step 0: every line answered (skip counts)', L.backupBlocker({ bkapp: 'skip', icomset: 'skip', flash: 'done' }), '');
eq('step 0: first install counts as an answer', L.backupBlocker({ bkapp: 'first', icomset: 'done', flash: 'skip' }), '');

// step 0 -> 2: building the firmware needs the BACKUP app done or "first install", Icom's backup done, the clip answered
const FB = (bkapp, icomset, flash) => L.fwBackupBlock({ bkapp, icomset, flash });
eq('fwBackup: all done', FB('done', 'done', 'done'), '');
eq('fwBackup: first install, no clip (knowingly)', FB('first', 'done', 'skip'), '');
eq('fwBackup: one-click skips no longer build the firmware', FB('skip', 'skip', 'skip').includes('BACKUP app'), true);
eq('fwBackup: BACKUP app skipped', FB('skip', 'done', 'done').includes('first install'), true);
eq('fwBackup: BACKUP app unanswered', FB('', 'done', 'done').includes('BACKUP app'), true);
eq('fwBackup: Icom settings skipped', FB('first', 'skip', 'done').includes('Save Setting'), true);
eq('fwBackup: Icom settings unanswered', FB('done', '', 'done').includes("Icom's settings backup"), true);
eq('fwBackup: clip unanswered', FB('done', 'done', '').includes('clip'), true);
eq('fwBackup: "first" is no answer for the clip line', FB('done', 'done', 'first').includes('clip'), true);

// step 2: the default choice follows "has this radio had B-ICAT before?"
const CH = [{ id: 'bicat-E140', kind: 'bicat', offered: true }, { id: 'factorykey-E140', kind: 'factorykey', offered: true }];
eq('default: no Icom file, No firmware', L.defaultChoice([], 'no'), 'none');
eq('default: not answered, nothing picked', L.defaultChoice(CH, ''), '');
eq('default: first install -> Icom + boot key', L.defaultChoice(CH, 'no'), 'factorykey-E140');
eq('default: had B-ICAT -> B-ICAT', L.defaultChoice(CH, 'yes'), 'bicat-E140');
eq('default: the list order does not matter', L.defaultChoice([CH[1], CH[0]], 'yes'), 'bicat-E140');
eq('default: a wanted choice that is not offered -> No firmware', L.defaultChoice([{ ...CH[0], offered: false }, CH[1]], 'yes'), 'none');
eq('default: a held choice is never the default', L.defaultChoice([CH[0], { ...CH[1], hold: true }], 'no'), 'none');
eq('default: hold on the other choice changes nothing', L.defaultChoice([{ ...CH[0], hold: true }, CH[1]], 'no'), 'factorykey-E140');

// per-choice hold: the release's hold or the choice's own
eq('heldFw: nothing held', L.heldFw(false, { hold: false }), false);
eq('heldFw: no hold field (older release data)', L.heldFw(false, {}), false);
eq('heldFw: this choice held', L.heldFw(false, { hold: true }), true);
eq('heldFw: the release held', L.heldFw(true, { hold: false }), true);
eq('heldFw: no choice', L.heldFw(false, undefined), false);

// step 2's Next: the build, then the question (only with an Icom file loaded)
eq('flashBlocker: building', L.flashBlocker(2, 'yes', true), 'wait for the build to finish');
eq('flashBlocker: question open', L.flashBlocker(2, '', false).includes('had B-ICAT before'), true);
eq('flashBlocker: answered', L.flashBlocker(2, 'no', false), '');
eq('flashBlocker: no Icom file, no question', L.flashBlocker(0, '', false), '');

// step 7: the firmware file read back from the card
const SHA = 'ab'.repeat(32);
eq('cardCheck: same SHA-256 passes', L.cardCheck(SHA, SHA), { ok: true, text: `PASS: the firmware file on the card has the tested SHA-256 ${SHA}` });
eq('cardCheck: another SHA-256 fails', [L.cardCheck(SHA, 'cd'.repeat(32)).ok, L.cardCheck(SHA, 'cd'.repeat(32)).text.startsWith('FAIL')], [false, true]);
eq('cardCheck: unreadable fails', [L.cardCheck(SHA, '').ok, L.cardCheck(SHA, '').text.includes('(unreadable)')], [false, true]);
eq('cardCheck: nothing to compare with fails', L.cardCheck('', '').ok, false);

// rollback: ?release= opens a previous release only when releases.json lists it
const IDX = { current: 'PRJ-3', previous: [{ release: 'PRJ-2', made: '2026-12-23 21:00' }] };
eq('pickRelease: no ?release=', L.pickRelease(IDX, 'PRJ-3', null), 'PRJ-3');
eq('pickRelease: a listed previous one', L.pickRelease(IDX, 'PRJ-3', 'PRJ-2'), 'PRJ-2');
eq('pickRelease: not listed', L.pickRelease(IDX, 'PRJ-3', 'PRJ-1'), 'PRJ-3');
eq('pickRelease: a path is not a release', L.pickRelease(IDX, 'PRJ-3', '../PRJ-2'), 'PRJ-3');
eq('pickRelease: no releases.json (older site)', L.pickRelease(null, 'PRJ-3', 'PRJ-2'), 'PRJ-3');
eq('pickRelease: the current one', L.pickRelease(IDX, 'PRJ-3', 'PRJ-3'), 'PRJ-3');

// step 6: run= must name an app on the card
eq('run: empty is fine', L.runBlocker('', ['FT8.APP']), '');
eq('run: an app on the card', L.runBlocker('FT8.APP', ['FT8.APP', 'FT8.BIC']), '');
eq('run: an app not on the card', L.runBlocker('BEAST.APP', ['FT8.APP']).includes('BEAST.APP is not on the card'), true);

// step 7: write / zip need every step 0-6 blocker empty (a SETUP.JSON loaded on step 7 must not get past them)
eq('writeBlock: all clear', L.writeBlock(['', '', '', '', '', '', ''], ''), '');
eq('writeBlock: names the first step that is not clear', L.writeBlock(['', '', '', '', '', '', 'B-ICAT, Start at power-on: FT8.APP is not on the card'], ''),
   'Step 6 (App settings): B-ICAT, Start at power-on: FT8.APP is not on the card');
eq('writeBlock: step 0 first', L.writeBlock(['answer every backup line', '', '', 'x', '', '', ''], '').startsWith('Step 0'), true);
eq('writeBlock: then the firmware rule', L.writeBlock(['', '', '', '', '', '', ''], 'needs the hold notice'), 'needs the hold notice');

// .OLD never overwrites an older .OLD (FAT names: any case)
eq('oldName: first', L.oldName('BEAST.CFG', new Set(['BEAST.CFG'])), 'BEAST.CFG.OLD');
eq('oldName: next free', L.oldName('BEAST.CFG', new Set(['beast.cfg.old', 'BEAST.CFG.OLD2'])), 'BEAST.CFG.OLD3');
eq('oldName: none free', L.oldName('X.CFG', new Set(['X.CFG.OLD', ...Array.from({ length: 98 }, (_, i) => `X.CFG.OLD${i + 2}`)])), null);

// "Write to SD card": names the browser refuses (TypeError) against names that are only missing
const asked = [];
const dir1 = { async getFileHandle(n, o) { asked.push(o); if (/\.cfg$/i.test(n)) throw new TypeError('Name is not allowed.');
  if (n === 'A.APP') return {}; throw new DOMException('not found', n === 'D' ? 'TypeMismatchError' : 'NotFoundError'); } };
eq('refusedNames: .CFG refused, missing and present files not', await L.refusedNames(dir1, ['A.APP', 'BICAT.CFG', 'X.TXT', 'D', 'FT8.CFG']), ['BICAT.CFG', 'FT8.CFG']);
eq('refusedNames: never creates', asked.every(o => !o), true);
eq('refusedText: three names, then the count', L.refusedText(['A.CFG', 'B.CFG', 'C.CFG', 'D.CFG']).includes('A.CFG, B.CFG, C.CFG and 1 more'), true);

// the local date (the header line and SETUP.JSON), not UTC
eq('localDate', L.localDate(new Date(2026, 11, 21, 23, 59)), '2026-12-21');
eq('localDate: January 1st', L.localDate(new Date(2027, 0, 1, 0, 1)), '2027-01-01');

// SETUP.JSON: size cap, version, own file names, values that no longer validate, apps not in this release
eq('setup: 256 KB is the cap', [SU.SETUP_MAX, SU.setupTooBig(SU.SETUP_MAX), SU.setupTooBig(SU.SETUP_MAX + 1)], [262144, '', SU.setupTooBig(SU.SETUP_MAX + 1)]);
eq('setup: over the cap says so', SU.setupTooBig(300000).includes('256 KB'), true);
const ok = { version: 1, release: 'PRJ-TEST', date: '2026-12-21', firmware: 'E140', apps: ['beast', 'gone'],
  files: { 'BICAT.CFG': { mycall: 'N0TEST', txmax: '9999' }, 'BEAST.CFG': { ssid: '10' } } };
const got = SU.loadSetup(schema, JSON.stringify(ok), ['beast', 'ft8']);
eq('setup: values loaded', got.files, { 'BICAT.CFG': { mycall: 'N0TEST', txmax: '9999' }, 'BEAST.CFG': { ssid: '10' } });
eq('setup: values that no longer validate listed', got.invalid, ['BICAT.CFG txmax: 5 to 600']);
eq('setup: apps not in this release listed and left out', [got.missingApps, got.apps], [['gone'], ['beast']]);
throws('setup: unknown version refused', () => SU.loadSetup(schema, JSON.stringify({ ...ok, version: 2 }), ['beast']), 'version 2');
throws('setup: no version refused', () => SU.loadSetup(schema, JSON.stringify({ ...ok, version: undefined }), ['beast']), 'version');
const proto = SU.loadSetup(schema, '{"version": 1, "files": {"__proto__": {"x": "1"}, "constructor": {"y": "2"}, "toString": {"z": "3"}}}', []);
eq('setup: inherited names are not files', [proto.files, proto.dropped.sort()], [{}, ['__proto__ x', 'constructor y', 'toString z']]);
const kproto = SU.loadSetup(schema, '{"version": 1, "files": {"BICAT.CFG": {"__proto__": "1", "hasOwnProperty": "2"}}}', []);
eq('setup: inherited names are not keys', [kproto.files, kproto.dropped.sort()], [{}, ['BICAT.CFG __proto__', 'BICAT.CFG hasOwnProperty']]);

console.log(`t_wizard_logic.mjs: ${n} checks, ` + (fails ? `${fails} FAILED` : 'ALL PASS'));
process.exit(fails ? 1 : 0);
