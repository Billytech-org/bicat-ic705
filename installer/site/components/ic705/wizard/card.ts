// The SD card: the files of the chosen apps (downloaded and checked), the settings files (made here from the schema
// and the user's values), the firmware file; written to the card (File System Access, read back) or packed as a zip.
import type { CardFile } from './types';
import type { W } from './store';
import { kb, sha256hex } from './release';
import { makeZip } from './zip';
import { keepFile, keepValues, render } from './cfgwrite';
import { makeSetup } from './setup';
import { cardCheck, latin1, latin1Bytes, oldName, refusedNames, refusedText, runBlocker } from './logic';


async function cardFiles(w: W, say: (s: string) => void): Promise<CardFile[]> {
  const rel = w.rel!, schema = w.schema!, out: CardFile[] = [];
  // backstop of step 7's buttons: nothing is made while a step before it is not clear, nor with a run= app that is
  // not on the card
  const why = w.wblock || runBlocker(w.get('BICAT.CFG', 'run'), w.need);
  if (why) throw new Error(`${why}. Nothing written.`);
  const fetched = w.need.filter(n => !(n in schema.files));             // settings files are made here, not downloaded
  for (const n of fetched) {
    const meta = rel.files[n];
    const d = new Uint8Array(await (await fetch(`${w.dir}/${meta.href}`)).arrayBuffer());
    if ((await sha256hex(d)) !== meta.sha256) throw new Error(`${n}: download damaged (SHA-256), nothing written`);
    out.push({ path: `IC-705/Apps/${n}`, data: d, user: rel.user_files.includes(n) });
  }
  say(`${fetched.length} files downloaded and checked (SHA-256)`);
  for (const f of w.cfgFiles) out.push({ path: `IC-705/Apps/${f}`, data: new TextEncoder().encode(render(schema, w.profile, f)), user: true });
  say(`${w.cfgFiles.length} settings files made: ${w.cfgFiles.join(', ')}`);
  out.push({ path: 'IC-705/Apps/SETUP.JSON', data: new TextEncoder().encode(makeSetup(w.profile)) });
  if (w.fwOnCard) out.push({ path: `IC-705/${w.result!.fw.out_name}`, data: w.result!.output! });
  return out;
}

async function put(d: any, name: string, data: Uint8Array) {
  const h = await d.getFileHandle(name, { create: true });
  const wr = await h.createWritable(); await wr.write(data); await wr.close();
}
// write, read back, compare (SHA-256); every file the card gets goes through here, .NEW and .OLD too
async function putChecked(d: any, name: string, data: Uint8Array, path: string, say: (s: string) => void) {
  await put(d, name, data);
  const back = new Uint8Array(await (await (await d.getFileHandle(name)).getFile()).arrayBuffer());
  if ((await sha256hex(back)) !== (await sha256hex(data))) throw new Error(`${path}: read back differs from what was written`);
  say(`${path}  ${kb(data.length)}  written, read back OK`);
}

export async function writeCard(w: W) {
  const picker = (window as any).showDirectoryPicker;
  w.setBusy(true); w.setLog([]); w.setFwCheck(null);
  const say = (s: string) => w.setLog(l => [...l, s]);
  try {
    const root = await picker({ mode: 'readwrite' });
    say(`Card: ${root.name}`);
    // every name first, before anything is downloaded or made on the card
    const bad = await refusedNames(root, [...w.need, ...w.cfgFiles, 'SETUP.JSON', ...(w.fwOnCard ? [w.result!.fw.out_name] : [])]
      .map(n => n.split('/').pop()!).filter((n, i, all) => all.indexOf(n) === i));
    if (bad.length) throw new Error(refusedText(bad));
    const files = await cardFiles(w, say);
    const notKept: string[] = [];
    for (const f of files) {
      const parts = f.path.split('/'); let d = root;
      for (const p of parts.slice(0, -1)) d = await d.getDirectoryHandle(p, { create: true });
      const name = parts[parts.length - 1], dirPath = parts.slice(0, -1).join('/');
      let data = f.data;
      if (f.user && w.keep) {
        let old: Uint8Array | null = null;
        try { old = new Uint8Array(await (await (await d.getFileHandle(name)).getFile()).arrayBuffer()); } catch (e: any) {
          // only a missing file is "not there": one that cannot be read is never written over
          if (e?.name !== 'NotFoundError') throw new Error(`${f.path}: the file on the card cannot be read (${e?.message || e}), so it was not replaced. Nothing more written`);
        }
        if (old) {
          const isCfg = w.cfgFiles.includes(name);
          const kept = isCfg ? keepFile(w.schema!, w.profile, name, latin1(old)) : latin1(old);
          if (kept === null) {
            // the user's file with this page's settings set in it cannot be read by the app as it should (too long,
            // a key past its reader's window, line ends its reader does not take): not kept. Saved under a free name.
            const names = new Set<string>();
            for await (const [n] of d.entries()) names.add(n);
            const on = oldName(name, names);
            if (!on) throw new Error(`${dirPath}/${name}: cannot be kept and ${name}.OLD to .OLD99 are all taken: move them off the card first. Nothing more written`);
            await putChecked(d, on, old, `${dirPath}/${on}`, say);
            notKept.push(`${name} (yours: ${on})`);
            say(`NOT kept: your ${name} with this page's settings would not read right in the app (too long for the `
              + `${w.schema!.files[name].limit} B it reads, or lines it would not see). The new ${name} is written; yours is saved as ${on}.`);
          } else {
            await putChecked(d, name + '.NEW', f.data, `${dirPath}/${name}.NEW`, say);
            data = latin1Bytes(kept);
            const kv = isCfg ? Object.entries(keepValues(w.schema!, w.profile, name)) : [];
            say(`kept your ${name}; ` + (kv.length ? `set in it: ${kv.map(([k, v]) => `${k}=${w.schema!.files[name].keys.find(x => x.key === k)?.secret ? '•••••' : v}`).join(', ')}`
              : 'nothing set in it') + `; the new one is ${name}.NEW`);
          }
        }
      }
      await putChecked(d, name, data, f.path, say);
    }
    if (w.fwOnCard) {
      const out = w.result!.fw.out_name;
      const ic = await root.getDirectoryHandle('IC-705');
      // the firmware file once more, read back from the card after every write, against the tested SHA-256
      let got = '';
      try { got = await sha256hex(new Uint8Array(await (await (await ic.getFileHandle(out)).getFile()).arrayBuffer())); } catch { /* unreadable */ }
      const c = cardCheck(w.result!.fw.output_sha256 || w.result!.sha256 || '', got);
      w.setFwCheck(c); say(`IC-705/${out}: ${c.text}`);
      if (!c.ok) return;
      const dats: string[] = [];
      for await (const [n, h] of ic.entries()) if (h.kind === 'file' && /\.dat$/i.test(n) && n !== out) dats.push(n);
      if (dats.length) say(`Note: IC-705 also holds ${dats.join(', ')}. Icom's updater lists every .dat there: pick ${out}.`);
    }
    if (notKept.length) say(`Note: not kept: ${notKept.join(', ')}.`);
    say('DONE. Eject the card safely before you take it out.');
  } catch (e: any) {
    say(e?.name === 'AbortError' ? 'Cancelled.' : 'STOPPED: ' + (e?.message || e));
  } finally { w.setBusy(false); }
}

export async function downloadZip(w: W) {
  w.setBusy(true); w.setLog([]); w.setFwCheck(null);
  const say = (s: string) => w.setLog(l => [...l, s]);
  try {
    const files = await cardFiles(w, say);
    const z = makeZip(files.map(f => ({ name: f.path, data: f.data })));
    const a = document.createElement('a');
    a.href = URL.createObjectURL(z); a.download = `BICAT-card-${w.rel!.release}.zip`; a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 60000);
    say(`Zip made (${kb(z.size)}). Unzip it to the root of the card: it makes IC-705\\Apps\\` + (w.fwOnCard ? ` and IC-705\\${w.result!.fw.out_name}.` : '.'));
    if (w.fwOnCard) say(`Firmware file IC-705\\${w.result!.fw.out_name}: SHA-256 ${w.result!.fw.output_sha256 || w.result!.sha256}. Check it on the card (above).`);
  } catch (e: any) { say('STOPPED: ' + (e?.message || e)); } finally { w.setBusy(false); }
}
