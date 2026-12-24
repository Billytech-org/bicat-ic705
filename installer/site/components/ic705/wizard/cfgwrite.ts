// Card settings file writer: the TypeScript twin of the IC705 repo's tools/cfgwrite.py (same rules, same bytes; the
// repo's tests/cfgschema/test_twin.py runs both on the same profiles and compares). Pure: no imports and only erasable
// TypeScript, so node runs this file as it is. The schema is the release's settings.json (tools/cfgschema.py --json).
export type Choice = [string, string];
export type SchemaKey = {
  key: string; type: string; default: string; card: string; min: number | null; max: number | null;
  maxlen: number | null; minlen: number; choices: Choice[] | null; label: string; help: string; cls: string;
  radio: string | null; src: string | null; blank: boolean; link: [string, string] | null; widget: string | null; secret?: boolean;
  refuse: string[]; fw: string[] | null; pattern: string | null; pattern_msg: string | null; upper: boolean;
  dup: string | null; step: number;      // step: the wizard step that asks it (3 identity, 5 transmit, 6 the rest, 0 never)
  window: number | null;                 // the bytes from the file's start its own reader reads (null: the whole file)
};
export type SchemaFile = {
  title: string; reader: string; limit: number; dup: string; header: boolean; apps: string[];
  write: 'all' | 'changed'; rules: [string, string, number][]; limits: [string, string, Record<string, number>][];
  cross: [string, string, string, string, string, string][]; keys: SchemaKey[];
  cr_eol: boolean;                       // the reader also ends a line at a lone CR (else at LF only)
};
// tx_gate [file, key, on]: "Apps may transmit"; while it is off, every key of class auto takes its start value
export type Schema = {
  version: number; header: string; eol: string; tx_gate: [string, string, string]; files: Record<string, SchemaFile>;
  data_files: Record<string, string>;
};
// SETUP.JSON: what the user set, per file and key (keys left out take the schema's card value)
export type Profile = {
  version: number; release: string; date: string; firmware: string; apps: string[];
  files: Record<string, Record<string, string>>;
};

export class CfgError extends Error {
  constructor(msg: string) { super(msg); this.name = 'CfgError'; }
}

const CALL = /^[A-Z0-9/]*$/;
const LATLON = /^(-?\d{1,2}(\.\d{1,6})?),(-?\d{1,3}(\.\d{1,6})?)$/;
const LEN_TYPES = ['call', 'text', 'hex', 'digits', 'latlon', 'freqlist', 'hostport'];

// '' if v is a valid value of key k, else the reason (shown next to the field); cfgschema.py check_value
export function checkValue(k: SchemaKey, v: string): string {
  const why = checkType(k, v);
  if (why || v === '' || !k.pattern) return why;
  return new RegExp(k.pattern).test(v) ? '' : k.pattern_msg!;
}
function checkType(k: SchemaKey, v: string): string {
  if (typeof v !== 'string') return 'not text';
  if (v === '') return k.blank ? '' : 'needed';
  if (k.refuse.includes(v)) return `${v} is a placeholder`;
  const t = k.type;
  if (/[\r\n=]/.test(v)) return 'no line breaks or =';
  if (/[^ -~]/.test(v)) return 'plain ASCII only';
  if (LEN_TYPES.includes(t) && k.maxlen && v.length > k.maxlen) return `at most ${k.maxlen} characters`;
  if (v.length < k.minlen) return `at least ${k.minlen} characters`;
  if (t === 'call') return CALL.test(v) ? '' : 'A-Z, 0-9 and / only';
  if (t === 'int') {
    if (!/^-?\d+$/.test(v) || (v.length > 1 && v.replace(/^-/, '').startsWith('0'))) return 'a whole number';
    const x = parseInt(v, 10);
    return k.min! <= x && x <= k.max! ? '' : `${k.min} to ${k.max}`;
  }
  if (t === 'bool' || t === 'choice') return (k.choices || []).some(c => c[0] === v) ? '' : 'one of the choices';
  if (t === 'text') return v !== v.replace(/^ +| +$/g, '') ? 'no space at the start or end' : '';
  if (t === 'hex') return /^[0-9A-Fa-f]+$/.test(v) ? '' : 'hex digits only';
  if (t === 'digits') {
    if (!/^\d+$/.test(v)) return 'digits only';
    if (k.min !== null && !(k.min <= parseInt(v, 10) && parseInt(v, 10) <= k.max!)) return `${k.min} to ${k.max}`;
    return '';
  }
  if (t === 'latlon') {
    const m = LATLON.exec(v);
    if (!m) return 'latitude,longitude in degrees, e.g. 34.7300,-86.5861';
    return Math.abs(parseFloat(m[1])) <= 90 && Math.abs(parseFloat(m[3])) <= 180 ? '' : 'out of range';
  }
  if (t === 'freqlist') return /^\d{1,4}(\.\d{1,6})?(,\d{1,4}(\.\d{1,6})?)*$/.test(v) ? '' : 'MHz values, comma separated';
  if (t === 'hostport') {
    const m = /^([A-Za-z0-9.-]+):(\d{1,5})$/.exec(v);
    return m && 1 <= parseInt(m[2], 10) && parseInt(m[2], 10) <= 65535 ? '' : 'host:port';
  }
  return 'unknown type';
}

// cross-key rules of file f ([a, b, gap]: b >= a + gap); '' or the reason; cfgschema.py check_rules
export function checkRules(schema: Schema, f: string, values: Record<string, string>): string {
  for (const [a, b, gap] of schema.files[f].rules) {
    const va = values[a], vb = values[b];
    if (va && vb && /^-?\d+$/.test(va) && /^-?\d+$/.test(vb) && parseInt(vb, 10) < parseInt(va, 10) + gap)
      return `${b} must be at least ${a} + ${gap}`;
  }
  for (const [a, b, mx] of schema.files[f].limits) {
    const va = values[a], vb = values[b];
    if (va && typeof vb === 'string' && Object.prototype.hasOwnProperty.call(mx, vb) && /^-?\d+$/.test(va) && parseInt(va, 10) > mx[vb])
      return `${a} must be at most ${mx[vb]} with ${b}=${vb}`;
  }
  return '';
}

export function schemaKey(schema: Schema, f: string, key: string): SchemaKey {
  const k = schema.files[f].keys.find(x => x.key === key);
  // a schema fault, not a refusal: a plain Error, as cfgwrite.py fails here with StopIteration (not CfgError)
  if (!k) throw new Error(`${f} has no key ${key}`);
  return k;
}

// the value file f gets for key k: a link takes the linked value; a key of class auto its card value while "Apps may
// transmit" (schema.tx_gate) is off; else the profile's, else the card value. cfgwrite.py value
export function valueOf(schema: Schema, p: Profile, f: string, k: SchemaKey): string {
  if (k.link) return valueOf(schema, p, k.link[0], schemaKey(schema, k.link[0], k.link[1]));
  if (k.cls === 'auto' && !txOn(schema, p)) return k.card;
  const v = p.files?.[f]?.[k.key];                     // no files at all: every key takes its card value
  return v === undefined ? k.card : v;
}
// BICAT.CFG tx=1 (Apps may transmit) in the profile, or its start value; cfgwrite.py tx_on
export function txOn(schema: Schema, p: Profile): boolean {
  const [gf, gk, on] = schema.tx_gate;
  return valueOf(schema, p, gf, schemaKey(schema, gf, gk)) === on;
}

// [key, value] in schema order: the lines file f gets; cfgwrite.py lines
export function lines(schema: Schema, p: Profile, f: string): [string, string][] {
  const d = schema.files[f], out: [string, string][] = [];
  for (const k of d.keys) {
    if (k.fw && !k.fw.includes(p.firmware)) continue;
    const v = valueOf(schema, p, f, k);
    if (v === '' && k.default === '') continue;
    if (d.write === 'changed' && v === k.default && k.cls !== 'id') continue;
    out.push([k.key, v]);
  }
  return out;
}

// refusals of the profile itself for file f: the date (it goes into the header line) and keys the file does not have
// (a misspelt key would be lost without a word); cfgwrite.py check_profile
export function checkProfile(schema: Schema, p: Profile, f: string): string[] {
  const bad: string[] = [];
  if (typeof p.date !== 'string' || !/^[0-9]{4}-[0-9]{2}-[0-9]{2}$/.test(p.date)) bad.push('date: not YYYY-MM-DD');
  const have = new Set(schema.files[f].keys.map(k => k.key));
  for (const k of Object.keys((p.files ?? {})[f] ?? {})) if (!have.has(k)) bad.push(`${f} ${k}: not a key of this file`);
  return bad;
}

// the file's rules on a key of another file ([a, when, f2, b, must, msg]: when value a matches when, value b of f2 must
// match must; BEAST ssid= needs a BICAT mycall without /; a rule with no key a holds whenever the file is written:
// BEAST keeps 9 characters of mycall); the refusals. cfgwrite.py check_cross
export function checkCross(schema: Schema, p: Profile, f: string): string[] {
  const bad: string[] = [];
  for (const [a, when, f2, b, must, msg] of schema.files[f].cross ?? []) {
    const va = a ? valueOf(schema, p, f, schemaKey(schema, f, a)) : '', vb = valueOf(schema, p, f2, schemaKey(schema, f2, b));
    if (typeof va === 'string' && typeof vb === 'string' && new RegExp(when).test(va) && !new RegExp(must).test(vb))
      bad.push(a ? `${f} ${a}: ${msg}` : `${f}: ${msg}`);
  }
  return bad;
}

// the text of file f (ASCII); CfgError when a value is invalid or the file is over the reader's limit
export function render(schema: Schema, p: Profile, f: string): string {
  const d = schema.files[f], pre = checkProfile(schema, p, f);
  if (pre.length) throw new CfgError(pre.join('; '));
  const got = lines(schema, p, f);
  const bad: string[] = [];
  for (const [k, v] of got) { const why = checkValue(schemaKey(schema, f, k), v); if (why) bad.push(`${f} ${k}: ${why}`); }
  const rule = checkRules(schema, f, Object.fromEntries(got));
  if (rule) bad.push(`${f}: ${rule}`);
  bad.push(...checkCross(schema, p, f));
  if (bad.length) throw new CfgError(bad.join('; '));
  let text = d.header ? schema.header.replace('{file}', f).replace('{date}', p.date) + schema.eol : '';
  for (const [k, v] of got) text += `${k}=${v}${schema.eol}`;
  // not reached (values and date are checked): a plain Error, as cfgwrite.py's encode('ascii') would fail
  if (/[^\x00-\x7f]/.test(text)) throw new Error(`${f}: not ASCII`);
  if (text.length > d.limit) throw new CfgError(`${f} is ${text.length} B; the app reads only ${d.limit} B`);
  const w = windowBad(schema, f, text);
  if (w) throw new CfgError(`${f} ${w.key}: past the first ${w.window} B its reader reads`);
  return text;
}

// keep-my-settings: the values set into the user's own copy of file f; cfgwrite.py keep_values. Only what the wizard
// asked in steps 3 and 5: an identity key (step 3; a linked key by its source) when the user entered a non-blank
// value (a blank ID leaves the kept value as it is), and every key of step 5 (BICAT.CFG's transmit keys, the keys that
// make an app transmit by itself) with exactly the value shown there. Every other line of the kept file stays.
export function keepValues(schema: Schema, p: Profile, f: string): Record<string, string> {
  const bad = checkProfile(schema, p, f).filter(b => !b.startsWith('date'));
  const out: Record<string, string> = {};
  for (const k of schema.files[f].keys) {
    if (k.fw && !k.fw.includes(p.firmware)) continue;
    const src = k.link ? schemaKey(schema, k.link[0], k.link[1]) : k;
    const [lf, lk] = k.link ?? [f, k.key];
    if (src.step === 3 && k.cls === 'id') {
      const given = p.files?.[lf]?.[lk];
      if (given === undefined || given === null || given === '') continue;
    } else if (k.step !== 5) continue;
    const v = valueOf(schema, p, f, k), why = checkValue(k, v);
    if (why) bad.push(`${f} ${k.key}: ${why}`);
    out[k.key] = v;
  }
  bad.push(...checkCross(schema, p, f));
  if (bad.length) throw new CfgError(bad.join('; '));
  return out;
}
// the lines of text, each with its own line ending: CR LF, LF or a lone CR (cfg.c ends a line at either; the last line
// may have none). cfgwrite.py _lines
function linesOf(text: string): string[] { return text.match(/[^\r\n]*(?:\r\n|\r|\n)|[^\r\n]+$/g) ?? []; }
function bodyOf(l: string): string { return l.replace(/[\r\n]+$/, ''); }
// a line any reader may take as key k: leading spaces and tabs (cfg.c, digi4.c skip them), the key in either case
// (digi4.c), spaces before = (digi4.c). Wider than each reader, so keep my settings never misses a copy. cfgwrite.py _key_re
function keyRe(k: string): RegExp {
  const e = Array.from(k).map(c => (/[A-Za-z]/.test(c) ? `[${c.toUpperCase()}${c.toLowerCase()}]` : c.replace(/[.*+?^${}()|[\]\\/-]/g, '\\$&'))).join('');
  return new RegExp('^[ \\t]*' + e + ' *=');
}
// every line any reader may take as one of the keys set to key=value (the line keeps its own line ending); a missing
// key goes right after the leading comment lines (the header), before the old body, with the file's line ending (its
// first one, else the schema's). Every other line, and every character of it, stays. cfgwrite.py set_keys
export function setKeys(text: string, kv: Record<string, string>, eolDefault = '\r\n'): string {
  const ls = linesOf(text), m = /\r\n|\r|\n/.exec(text), eol = m ? m[0] : eolDefault, add: string[] = [];
  for (const [k, v] of Object.entries(kv)) {
    let hit = false;
    const kr = keyRe(k);
    for (let i = 0; i < ls.length; i++) {
      const b = bodyOf(ls[i]);
      if (kr.test(b)) { ls[i] = `${k}=${v}` + ls[i].slice(b.length); hit = true; }
    }
    if (!hit) add.push(`${k}=${v}${eol}`);
  }
  let h = 0;
  while (h < ls.length && bodyOf(ls[h]).replace(/^[ \t]+/, '').startsWith('#')) h++;
  if (add.length && h && bodyOf(ls[h - 1]) === ls[h - 1]) ls[h - 1] += eol;
  return [...ls.slice(0, h), ...add, ...ls.slice(h)].join('');
}
// the first key whose line ends past the window its own reader reads, or null; cfgwrite.py window_bad
export function windowBad(schema: Schema, f: string, text: string): SchemaKey | null {
  for (const k of schema.files[f].keys) {
    if (k.window === null || k.window === undefined) continue;
    const kr = keyRe(k.key);
    let pos = 0;
    for (const l of linesOf(text)) {
      const b = bodyOf(l);
      if (kr.test(b) && pos + b.length > k.window) return k;
      pos += l.length;
    }
  }
  return null;
}
// keep my settings: the user's file (old: its bytes as latin1 characters, one per byte, so no byte changes) with
// keepValues set in it; null when it cannot be kept: over the reader's limit, a key line past its reader's window, or
// a lone CR where the reader ends lines at LF only (it would not see the lines this sees). The page then writes the
// new file and saves the user's as <name>.OLD. cfgwrite.py keep_file
export function keepFile(schema: Schema, p: Profile, f: string, old: string): string | null {
  const d = schema.files[f], kv = keepValues(schema, p, f);
  if (!d.cr_eol && /\r(?!\n)/.test(old)) return null;
  const t = setKeys(old, kv, schema.eol);
  if (windowBad(schema, f, t)) return null;
  return t.length <= d.limit ? t : null;
}
