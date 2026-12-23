// SETUP.JSON: every value the user set (schema version, release, date, firmware, apps, then {file: {key: value}}),
// written to IC-705\Apps\SETUP.JSON with the card; read back by "Load my settings". Nothing is uploaded.
import type { Profile, Schema } from './types';
import { checkValue } from './cfgwrite';

export function makeSetup(p: Profile): string {
  const out: Profile = { version: p.version, release: p.release, date: p.date, firmware: p.firmware, apps: p.apps, files: p.files };
  return JSON.stringify(out, null, 1) + '\n';
}

// a SETUP.JSON is a few KB; anything bigger is not one (checked before the file is read)
export const SETUP_MAX = 256 * 1024;
export function setupTooBig(size: number): string {
  return size > SETUP_MAX ? `this is not a SETUP.JSON (${Math.round(size / 1024)} KB; one is a few KB, at most 256 KB)` : '';
}

export type Loaded = {
  files: Record<string, Record<string, string>>; apps: string[]; firmware: string; dropped: string[]; invalid: string[];
  missingApps: string[]; from: string;
};
// a saved profile against this release's schema: keys the schema no longer has are listed and dropped; keys it does
// not give keep their defaults (they are simply not set). Values that no longer validate are loaded (the steps mark
// them) and listed; apps this release does not have (appKeys: its apps) are listed and left out.
export function loadSetup(schema: Schema, text: string, appKeys: string[]): Loaded {
  let j: any;
  try { j = JSON.parse(text); } catch { throw new Error('this is not a SETUP.JSON (not JSON)'); }
  if (!j || typeof j !== 'object' || !j.files || typeof j.files !== 'object') throw new Error('this is not a SETUP.JSON (no files)');
  if (j.version !== schema.version)
    throw new Error(`SETUP.JSON version ${j.version ?? '(none)'}: this page reads version ${schema.version} (made by another release of this page?)`);
  const files: Record<string, Record<string, string>> = {}, dropped: string[] = [], invalid: string[] = [];
  for (const [f, kv] of Object.entries(j.files as Record<string, Record<string, unknown>>)) {
    const d = Object.hasOwn(schema.files, f) ? schema.files[f] : null;
    for (const [k, v] of Object.entries(kv && typeof kv === 'object' ? kv : {})) {
      const key = d?.keys.find(x => x.key === k && !x.link);
      if (!key || typeof v !== 'string') { dropped.push(`${f} ${k}`); continue; }
      (files[f] ??= {})[k] = v;
      const why = checkValue(key, v);
      if (why) invalid.push(`${f} ${k}: ${why}`);
    }
  }
  const named: string[] = Array.isArray(j.apps) ? j.apps.filter((a: unknown) => typeof a === 'string') : [];
  const apps = named.filter(a => appKeys.includes(a)), missingApps = named.filter(a => !appKeys.includes(a));
  const firmware = typeof j.firmware === 'string' ? j.firmware : '';
  return { files, apps, firmware, dropped, invalid, missingApps, from: `release ${j.release ?? '?'} of ${j.date ?? '?'}` };
}
