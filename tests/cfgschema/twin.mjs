// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// The site's cfgwrite.ts run by node on the cases of tests/cfgschema/test_twin.py (node 23.6+ strips the types).
//   node twin.mjs CFGWRITE_TS SETTINGS_JSON CASES_JSON OUTDIR      writes OUTDIR/<n>.out: the file text, "ERROR <msg>"
//   for a CfgError, "NOKEEP" for a kept file over its limit, or "CRASH" for any other exception. A case's 'patch'
//   [file, key|null, field, value] changes one field of a copy of the schema for that case (as test_twin.py does).
import { readFileSync, writeFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
const [tsPath, settingsPath, casesPath, outDir] = process.argv.slice(2);
const W = await import(pathToFileURL(tsPath).href);
const schema = JSON.parse(readFileSync(settingsPath, 'utf8'));
const cases = JSON.parse(readFileSync(casesPath, 'utf8'));
const patched = (patch) => {
  if (!patch) return schema;
  const [f, k, field, v] = patch, s = structuredClone(schema);
  (k === null ? s.files[f] : s.files[f].keys.find(x => x.key === k))[field] = v;
  return s;
};
cases.forEach((c, n) => {
  const s = patched(c.patch);
  let out;
  try {
    out = c.keep !== undefined ? (W.keepFile(s, c.profile, c.file, c.keep) ?? 'NOKEEP') : W.render(s, c.profile, c.file);
  } catch (e) {
    out = e instanceof W.CfgError ? 'ERROR ' + e.message : 'CRASH';
  }
  writeFileSync(`${outDir}/${n}.out`, out, 'latin1');
});
console.log(`twin.mjs: ${cases.length} cases`);
