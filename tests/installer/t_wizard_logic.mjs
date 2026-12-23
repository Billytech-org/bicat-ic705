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

// step 7: the firmware on the card needs every backup answer and, on a held release, the hold notice
eq('fwCardBlock: nothing on the card', L.fwCardBlock(false, false, true, false), '');
eq('fwCardBlock: backups missing', L.fwCardBlock(true, false, false, false).includes('backup'), true);
eq('fwCardBlock: hold notice unticked', L.fwCardBlock(true, true, true, false).includes('hold notice'), true);
eq('fwCardBlock: all answered, hold ticked', L.fwCardBlock(true, true, true, true), '');
eq('fwCardBlock: no hold on the release', L.fwCardBlock(true, true, false, false), '');

// step 0: Next waits for an answer on every line (skip counts)
eq('step 0: unanswered', L.backupBlocker({ bkapp: 'done', icomset: '', flash: 'skip' }).length > 0, true);
eq('step 0: every line answered (skip counts)', L.backupBlocker({ bkapp: 'skip', icomset: 'skip', flash: 'done' }), '');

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
