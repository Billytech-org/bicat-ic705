// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Web Worker for the billytech.org install page: patch the user's own Icom file, then run the boot-loop check
// (bootcheck.js) on the result. Everything stays in this browser tab; nothing is sent anywhere.
// Message in:  {input: ArrayBuffer (the official .dat), patchText: string, gate: record|null, kind}
// Messages out: {type:'progress', step, frac} ... then {type:'done', output: ArrayBuffer, report, checks, ok}
//               or {type:'refused', cls, detail} / {type:'error', detail}
importScripts('bicatpatch.js', 'bootcheck.js');

onmessage = async function (ev) {
  const { input, patchText, gate, kind } = ev.data;
  const bp = self.BicatPatch;
  try {
    const data = new Uint8Array(input);
    const patch = bp.parsePatch(patchText);
    const gen = bp.runSteps(patch, data);
    let last = 0, res;
    for (;;) {
      const s = gen.next();
      if (s.done) { res = s.value; break; }
      const now = Date.now();
      if (now - last > 100 || s.value.frac === 0) { postMessage({ type: 'progress', step: s.value.step, frac: s.value.frac }); last = now; }
    }
    postMessage({ type: 'progress', step: 'check', frac: 0 });
    const bc = self.BootCheck.check(bp, { input: data, output: res.output, patch, gate, kind });
    const buf = res.output.buffer;
    postMessage({ type: 'done', output: buf, report: res.report, checks: bc.checks, ok: bc.ok }, [buf]);
  } catch (e) {
    if (e && e.cls) postMessage({ type: 'refused', cls: e.cls, detail: e.detail });
    else postMessage({ type: 'error', detail: String(e && e.message || e) });
  }
};
