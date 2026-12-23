'use client';
// Step 1: the user's own official Icom file, recognised by its MD5 (read in this tab, never sent anywhere).
import type { W } from './store';
import { ICOM_VER, verOf } from './release';

export default function Step1File({ w }: { w: W }) {
  const { rel, file } = w;
  async function onFile(f: File | undefined) {
    if (!f || !rel) return;
    w.setResult(null); w.setFileMsg('Reading ' + f.name + ' ...');
    const data = new Uint8Array(await f.arrayBuffer());
    const bp = (window as any).BicatPatch;
    const fake = rel.firmware.map(x => ({ inputMD5: x.input_md5 }));
    const id = bp.identify(data, fake);
    const region = id.kind === 'match' ? rel.firmware.find(x => x.input_md5 === id.md5)!.region : id.region;
    w.setFile({ name: f.name, data, md5: id.md5, kind: id.kind, region });
    const where = region === 'J' ? 'Japan (J)' : 'US/EU (E)';
    const vers = Array.from(new Set(rel.firmware.filter(x => x.region === region).map(verOf))).sort().reverse().join(' or ');
    const hv = ICOM_VER[bp.headerVersion ? bp.headerVersion(data) : ''];
    const m = rel.firmware.find(x => x.input_md5 === id.md5);
    w.setFileMsg(
      id.kind === 'match' && m ? `Recognised: Icom's official ${m.input_file}, firmware ${verOf(m)}, ${where}.`
      : id.kind === 'zip' ? "This is a zip file. Unzip Icom's download first and pick the .dat inside."
      : id.kind === 'icom' && !vers ? `This is an IC-705 firmware file (${where}), but this release has nothing for ${where} radios yet.`
      : id.kind === 'icom' && hv && !vers.includes(hv) ? `This is Icom's IC-705 firmware ${hv} (${where}). This release is made for ${vers}: download one of those from Icom and use it unchanged.`
      : id.kind === 'icom' ? `This is an IC-705 firmware file (${where}), but not the official Icom file this release was made for (${vers}). Download it from Icom again and use it unchanged.`
      : 'This is not an IC-705 firmware file.');
  }

  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">1. Your Icom file</h3>
      <p className="text-white/60 text-sm mt-1">
        Pick Icom's official file for your radio, firmware 1.41 or 1.40: <code>705E141.dat</code> or <code>705E140.dat</code>{' '}
        (US/EU), <code>705J141.dat</code> or <code>705J140.dat</code> (Japan), as downloaded from Icom and unzipped. It is
        read here, in this tab, and never sent anywhere.
      </p>
      <label
        className="mt-3 block rounded-lg border border-dashed border-white/25 p-6 text-center cursor-pointer hover:border-accent focus-within:border-accent focus-within:outline focus-within:outline-2 focus-within:outline-accent"
        onDragOver={e => e.preventDefault()}
        onDrop={e => { e.preventDefault(); onFile(e.dataTransfer.files[0]); }}>
        <input type="file" accept=".dat,.zip" className="sr-only" data-testid="datfile" onChange={e => onFile(e.target.files?.[0])} />
        <span className="text-white/70">Drop the file here, or click to pick it</span>
      </label>
      {w.fileMsg && <p className={`mt-3 text-sm ${file?.kind === 'match' ? 'text-accent' : 'text-amber-300'}`} data-testid="filemsg">{w.fileMsg}</p>}
      {file && <p className="text-xs text-white/40 mt-1">{file.name} · {file.data.length.toLocaleString()} bytes · MD5 {file.md5}</p>}
    </section>
  );
}
