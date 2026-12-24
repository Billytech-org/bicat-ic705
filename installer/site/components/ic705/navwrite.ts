// Writing a road pack to the SD card with the File System Access API (Chrome / Edge on a computer), the way the install
// wizard's step 7 writes the apps: each file streams from this site to \IC-705\Apps\ while its SHA-256 is worked out,
// a file whose download does not match index.json is thrown away before it replaces anything (a writable only takes
// the place of the old file on close), and every file is then read back from the card and hashed again: PASS / FAIL.
import { CARD_DIR, NavFile, NavPack, NavSet, mb, navUrl, roomNeeded } from '@/lib/navpacks';
import { hashStream } from '@/lib/sha256';

export type FileResult = { name: string; ok: boolean; text: string };
export type Progress = { file: string; done: number; total: number };

// files in the order they go on the card: NAVDATA.TXT, which names the pack, last
export const writeOrder = (p: NavPack): NavFile[] =>
  p.files.slice().sort((a, b) => Number(a.name === 'NAVDATA.TXT') - Number(b.name === 'NAVDATA.TXT'));

async function appsDir(root: any) {
  let d = root;
  for (const p of CARD_DIR) d = await d.getDirectoryHandle(p, { create: true });
  return d;
}

// sizes of this pack's file names already in \IC-705\Apps\ (another pack's road files, replaced by these)
export async function existingSizes(root: any, files: NavFile[]): Promise<Record<string, number>> {
  const out: Record<string, number> = {};
  let d: any = root;
  try { for (const p of CARD_DIR) d = await d.getDirectoryHandle(p); } catch { return out; }
  for (const f of files) {
    try { out[f.name] = (await (await d.getFileHandle(f.name)).getFile()).size; } catch { /* not there */ }
  }
  return out;
}

// Free space on the card, if the browser says. No browser tells a page how full a folder's disk is: the storage
// estimate is the page's own storage, not the card. So this returns null today, and the page says what is needed.
export async function cardFree(_root: any): Promise<number | null> {
  return null;
}

function full(e: any) {
  return e?.name === 'QuotaExceededError' || /quota|space|full/i.test(String(e?.message || ''));
}

export async function writePack(set: NavSet, pack: NavPack, root: any, say: (s: string) => void,
                                progress: (p: Progress | null) => void): Promise<FileResult[]> {
  const files = writeOrder(pack), res: FileResult[] = [];
  const have = await existingSizes(root, files), need = roomNeeded(files, have);
  const free = await cardFree(root);
  const replaced = Object.values(have).reduce((a, b) => a + b, 0);
  say(`Pack ${pack.id} (${pack.name}): ${files.length} files, ${mb(pack.card_bytes)} on the card` +
      (replaced ? `, replacing ${mb(replaced)} of road files already there` : ''));
  if (free === null) say(`Room needed on the card while it writes: ${mb(need)}. Your browser doesn't tell this page how much is free.`);
  else if (free < need) throw new Error(`the card has ${mb(free)} free and the pack needs ${mb(need)}. Nothing written`);
  const apps = await appsDir(root);
  let last = 0;
  const tick = (p: Progress) => { const t = Date.now(); if (t - last > 200 || p.done === p.total) { last = t; progress(p); } };
  for (const f of files) {
    const path = `${CARD_DIR.join('\\')}\\${f.name}`;
    try {
      const r = await fetch(navUrl(set.set, f.path));
      if (!r.ok || !r.body) throw new Error(`download failed (HTTP ${r.status})`);
      const fh = await apps.getFileHandle(f.name, { create: true });
      const w = await fh.createWritable({ keepExistingData: false });
      let n = 0;
      let got: string, len: number;
      try {
        [got, len] = await hashStream(r.body, async c => { await w.write(c); n += c.length; tick({ file: f.name, done: n, total: f.bytes }); });
      } catch (e) { await w.abort().catch(() => {}); throw e; }
      if (got !== f.sha256 || len !== f.bytes) {
        await w.abort().catch(() => {});                     // the old file on the card stays as it was
        throw new Error(`download damaged (${len} B, SHA-256 ${got.slice(0, 16)}..., expected ${f.bytes} B, ${f.sha256.slice(0, 16)}...): not written`);
      }
      await w.close();
      let m = 0;
      const [back, blen] = await hashStream((await fh.getFile()).stream(), c => { m += c.length; tick({ file: `${f.name}, reading back`, done: m, total: f.bytes }); });
      if (back !== f.sha256 || blen !== f.bytes) throw new Error(`read back from the card differs (SHA-256 ${back.slice(0, 16)}...)`);
      res.push({ name: f.name, ok: true, text: `PASS  ${path}  ${mb(f.bytes)}  SHA-256 ${f.sha256}` });
    } catch (e: any) {
      const why = full(e) ? 'the card is full' : (e?.message || String(e));
      res.push({ name: f.name, ok: false, text: `FAIL  ${path}  ${why}` });
      break;                                                 // stop at the first bad file: no more of this pack goes on
    } finally { progress(null); }
  }
  return res;
}
