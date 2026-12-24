'use client';
// The wizard's state in one hook: the release and its settings schema, the step, the backups, the Icom file, the
// firmware build, the apps, and the settings the user set (vals: {file: {key: value}}, the SETUP.JSON profile).
// Every step component gets the whole store (w) and changes it through the setters.
import { useEffect, useMemo, useRef, useState } from 'react';
import type { Built, IcomFile, Profile, Release, Run, Schema, SchemaKey } from './types';
import { BASE, loadScript, sha256hex } from './release';
import { checkCross, checkRules, checkValue, render, valueOf } from './cfgwrite';
import { backupBlocker, cancelBuilds, defaultChoice, flashBlocker, fwBackupBlock, fwCardBlock, fwReady, heldFw, localDate, newBuilds,
  pickRelease, runBlocker, writeBlock } from './logic';
import type { Index } from './logic';
import { makeSetup } from './setup';

export { STEPS } from './logic';
export const BACKUPS = ['bkapp', 'icomset', 'flash'] as const;
export type Backup = typeof BACKUPS[number];
// the step that asks for key k (the schema's step: 3 identity, 5 transmit and the keys that make an app transmit by
// itself, 6 the rest, 0 a linked key, never asked: it shows its source). The keep-my-settings rule of cfgwrite uses
// the same steps.
export function stepOf(k: SchemaKey): number {
  return k.step;
}

export function useWizard() {
  const [rel, setRel] = useState<Release | null>(null);
  const [schema, setSchema] = useState<Schema | null>(null);
  const [loadErr, setLoadErr] = useState('');
  const [step, setStep] = useState(0);
  // bkapp: done | first (no B-ICAT on the radio yet) | skip; icomset, flash: done | skip (fwBackupBlock: what building needs)
  const [backup, setBackup] = useState<Record<Backup, '' | 'done' | 'skip' | 'first'>>({ bkapp: '', icomset: '', flash: '' });
  const [had, setHad] = useState<'' | 'yes' | 'no'>('');             // step 2: has this radio had B-ICAT before?
  const [index, setIndex] = useState<Index>(null);                   // releases.json: the kept previous releases
  const [currentRel, setCurrentRel] = useState('');                  // current.json's release (rel may be a previous one)
  const [fwCheck, setFwCheck] = useState<{ ok: boolean; text: string } | null>(null);   // step 7: the card read back
  const [file, setFile] = useState<IcomFile | null>(null);
  const [fileMsg, setFileMsg] = useState('');
  const [choice, setChoice] = useState<string>('');
  const [holdOK, setHoldOK] = useState(false);
  const [run, setRun] = useState<Run | null>(null);
  const [result, setResult] = useState<Built | null>(null);
  const [picked, setPicked] = useState<Record<string, boolean>>({});
  const [vals, setVals] = useState<Record<string, Record<string, string>>>({});
  const [fwHint, setFwHint] = useState('');                        // the firmware of a loaded SETUP.JSON
  const [keep, setKeep] = useState(true); const [withFw, setWithFw] = useState(true);
  const [log, setLog] = useState<string[]>([]); const [busy, setBusy] = useState(false);
  const [open6, setOpen6] = useState<Record<string, boolean>>({});   // step 6: which file sections are open
  const saveUrl = useRef<string>('');
  const builds = useRef(newBuilds());                               // the firmware build in its Web Worker
  const dir = `${BASE}/${rel?.release ?? ''}`;

  useEffect(() => {
    (async () => {
      try {
        const cur = await (await fetch(`${BASE}/current.json`, { cache: 'no-cache' })).json();
        // releases.json (the kept previous releases) is optional: a site without it offers no previous release
        let idx: Index = null;
        try { const ri = await fetch(`${BASE}/releases.json`, { cache: 'no-cache' }); if (ri.ok) idx = await ri.json(); } catch { /* none */ }
        const name = pickRelease(idx, cur.release, new URLSearchParams(window.location.search).get('release'));
        const r: Release = await (await fetch(`${BASE}/${name}/release.json`, { cache: 'no-cache' })).json();
        if (!r.settings) throw new Error('this release has no settings.json, so the wizard cannot start');
        const sb = new Uint8Array(await (await fetch(`${BASE}/${name}/${r.settings.href}`, { cache: 'no-cache' })).arrayBuffer());
        if ((await sha256hex(sb)) !== r.settings.sha256) throw new Error('settings.json is damaged (SHA-256), so the wizard cannot start');
        await loadScript(`${BASE}/${name}/bicatpatch.js`);
        setIndex(idx); setCurrentRel(cur.release);
        setSchema(JSON.parse(new TextDecoder().decode(sb)));
        setRel(r);
        setPicked(Object.fromEntries(r.apps.map(a => [a.key, a.default || a.standard])));
      } catch (e: any) { setLoadErr(String(e?.message || e)); }
    })();
  }, []);

  // the choices made for exactly this file (its MD5): 1.40 and 1.41 of one region are different inputs
  const choices = useMemo(() => (rel && file?.kind === 'match' ? rel.firmware.filter(f => f.input_md5 === file.md5) : []), [rel, file]);
  // the default choice follows the answer to step 2's question (logic.ts defaultChoice)
  useEffect(() => { setChoice(defaultChoice(choices, had)); setResult(null); }, [choices, had]);
  // another choice or another file: the build of the old one is stopped and its result dropped (a late message of
  // that build is ignored: builds.current)
  useEffect(() => { cancelBuilds(builds.current); setRun(null); setResult(null); }, [choice, file]);
  const sel = choices.find(c => c.id === choice);
  const firmware = sel?.fw ?? (choices[0]?.fw || fwHint);         // 'E140' ...: keys read by one firmware only (region)

  // the apps on the card (standard, or ticked with what they require), their files, the settings files they need
  const on = useMemo(() => new Set(rel ? rel.apps.filter(a => a.standard || picked[a.key]).filter(a => a.requires.every(r => picked[r])).map(a => a.key) : []), [rel, picked]);
  const need = useMemo(() => {
    if (!rel) return [] as string[];
    const files = rel.apps.filter(a => on.has(a.key)).flatMap(a => a.files);
    for (const s of rel.shared) if (s.with.some(k => on.has(k))) files.push(s.file);
    return files;
  }, [rel, on]);
  const cfgFiles = useMemo(() => (schema ? Object.keys(schema.files).filter(f => schema.files[f].apps.some(a => a === '*' || on.has(a))) : []), [schema, on]);
  const fwBuilt = fwReady(result, choice, file?.md5);              // a passed build of exactly this choice and file
  const fwOnCard = withFw && fwBuilt;
  const fwBackupWhy = fwBackupBlock(backup);                       // '' = the firmware may be built
  const held = heldFw(!!rel?.hold, sel);                           // the chosen firmware needs the hold tick
  const fwBlock = fwCardBlock(fwOnCard, fwBackupWhy, heldFw(!!rel?.hold, result?.fw), holdOK);
  const isPrev = !!rel && !!currentRel && rel.release !== currentRel;

  const profile: Profile = {
    version: schema?.version ?? 1, release: rel?.release ?? '', date: localDate(new Date()), firmware,
    apps: Array.from(on), files: vals,
  };
  // the card: downloaded files, every settings file as it will be written, SETUP.JSON, the firmware file
  const rendered = (f: string) => { try { return render(schema!, profile, f).length; } catch { return 0; } };
  const cardBytes = need.filter(n => !(schema && n in schema.files)).reduce((a, n) => a + (rel?.files[n]?.size ?? 0), 0)
    + cfgFiles.reduce((a, f) => a + rendered(f), 0) + makeSetup(profile).length + (fwOnCard ? result!.output!.length : 0);
  const key = (f: string, k: string) => schema!.files[f].keys.find(x => x.key === k)!;
  const get = (f: string, k: string) => valueOf(schema!, profile, f, key(f, k));
  const set = (f: string, k: string, v: string) => setVals(o => ({ ...o, [f]: { ...o[f], [k]: v } }));
  const resetFile = (f: string) => setVals(o => ({                   // the step-6 keys only: identity and transmit stay
    ...o, [f]: Object.fromEntries(Object.entries(o[f] ?? {}).filter(([k]) => stepOf(key(f, k)) !== 6)) }));

  // what stops Next on a step ('' = nothing): the first invalid value of the step's keys, named
  function blocker(s: number): string {
    if (s === 0) return backupBlocker(backup);
    if (s === 2) return flashBlocker(choices.length, had, !!run);
    if (!schema || (s !== 3 && s !== 4 && s !== 5 && s !== 6)) return '';
    for (const f of cfgFiles) {
      for (const k of schema.files[f].keys) {
        if (k.link || stepOf(k) !== s) continue;
        const why = checkValue(k, get(f, k.key));
        if (why) return `${schema.files[f].title}, ${k.label}: ${why}`;
      }
      // BEAST ssid= with a / call, a call over BEAST's 9 characters: on step 3, and on step 4 where BEAST gets ticked
      if (s === 3 || s === 4) { const x = checkCross(schema, profile, f); if (x.length) return x[0]; }
      if (s === 6) {
        const rule = checkRules(schema, f, Object.fromEntries(schema.files[f].keys.map(k => [k.key, get(f, k.key)])));
        if (rule) return `${schema.files[f].title}: ${rule}`;
        try { render(schema, profile, f); } catch (e: any) { return String(e?.message || e); }
      }
    }
    if (s === 6) return runBlocker(get('BICAT.CFG', 'run'), need);
    return '';
  }
  // step 7's write / zip: every step before it clear (a SETUP.JSON loaded on step 7 changes them), then the firmware
  const wblock = schema ? writeBlock([0, 1, 2, 3, 4, 5, 6].map(blocker), fwBlock) : 'loading';

  return {
    rel, schema, loadErr, step, setStep, backup, setBackup, fwBackupWhy, had, setHad, held, index, currentRel, isPrev,
    fwCheck, setFwCheck, file, setFile, fileMsg, setFileMsg, choice,
    setChoice, holdOK, setHoldOK, run, setRun, result, setResult, picked, setPicked, vals, setVals, setFwHint, get, set, resetFile,
    keep, setKeep, withFw, setWithFw, log, setLog, busy, setBusy, saveUrl, builds, open6, setOpen6, dir, choices, sel,
    firmware, on, need, cfgFiles, fwBuilt, fwOnCard, fwBlock, wblock, cardBytes, profile, blocker,
  };
}
export type W = ReturnType<typeof useWizard>;
