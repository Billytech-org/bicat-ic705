// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// B-ICAT boot-loop check: the checks a built firmware file must pass before anyone is offered it.
//
// Owner's request (2026-12-18): "a full RAM and flash check plus the flash A/B swapper as standard, pre build, to
// ensure the flash doesn't boot loop". Run on the BUILT file, after bicatpatch.js made it and before the page offers
// it (installer and billytech.org/ham/icom/ic705/install), and by tools/mksite_ic705.py on the owner's machine
// before a release goes on the site: the same file, the same checks, in node and in the browser.
//
// What a boot loop needs, and the check that rules it out:
//   flash  - a boot block the radio has not run (the block is single-copy: a bad one = no start at all) -> F3
//          - an update that writes slot A over the running firmware (no A/B tag) -> F4
//          - a main program the loader cannot unpack, or not the one that was tested -> F1 F2 F5 F6 F7
//   RAM    - a program that only starts on zeroed RAM (the 2026-12-06 black screen: .bss never cleared) -> R1, the
//            random-RAM emulator gate record for exactly this file (tools/gate_randomram.sh: 3 random fills + 0xFF)
//   A/B    - the way back: the frozen boot-key block (hold POWER at a cold start = the other slot) -> K1
// Sources: docs/rewrite/patcher/SPEC.md (3, 5, 10), docs/rewrite/bootkey/DESIGN.md (4, 5), docs/incident/HARDENING.md
// (and the incident analysis it follows). Uses only BicatPatch (bicatpatch.js). No dependencies.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.BootCheck = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const ICOM_BOOT_MD5 = '9f97d0004c205a5d5bb247578098e153';   // Icom's 1.40 boot block (E and J)
  const KEY_BOOT_MD5 = '6057284ea9d7959f78a21f358e1a6db5';    // the frozen B-ICAT boot-key block (bicat/bootkey); a checksum, not a secret  gitleaks:allow
  const STREAM_AT = 0x10008, MAIN_AT = 0x10000;

  /**
   * bp: BicatPatch. input: the official file (Uint8Array). output: the built file. patch: parsed patch
   * (bp.parsePatch). gate: the release's gate record for this output (or null). kind: 'bicat' | 'factorykey'.
   * Returns {ok, checks: [{id, group, name, ok, detail}]}. Never throws for a bad file: a failed check says why.
   */
  function check(bp, { input, output, patch, gate, kind }) {
    const C = bp.constants, out = [];
    const add = (id, group, name, ok, detail) => out.push({ id, group, name, ok: !!ok, detail: detail || '' });
    let ci = null, co = null;
    try { ci = bp.openContainer(input); } catch (e) { add('F0', 'flash', 'Your Icom file opens', false, e.message); }
    try { co = bp.openContainer(output); } catch (e) { add('F1', 'flash', 'Built file opens like the radio opens it', false, e.message); }
    if (!ci || !co) return { ok: false, checks: out };

    // F1 container: same size, header and trailer untouched (other processors' firmware), digest verifies
    const sameLen = output.length === input.length;
    const hdr = bp.md5(output, 0, C.HEADER_LEN) === bp.md5(input, 0, C.HEADER_LEN);
    const trl = bp.md5(output, C.HEADER_LEN + C.DOMAIN_LEN + 16) === bp.md5(input, C.HEADER_LEN + C.DOMAIN_LEN + 16);
    add('F1', 'flash', 'Built file opens like the radio opens it', sameLen && hdr && trl,
      `size ${output.length} (${sameLen ? 'same as Icom\'s' : 'DIFFERENT'}), header ${hdr ? 'unchanged' : 'CHANGED'}, ` +
      `other processors' firmware ${trl ? 'unchanged' : 'CHANGED'}, checksum verifies`);

    // F2 resources and the fixed region: byte for byte Icom's
    const fixIn = bp.md5(ci.body, C.SLOT_END), fixOut = bp.md5(co.body, C.SLOT_END);
    add('F2', 'flash', 'Fonts, DSP and resource areas are Icom\'s, unchanged', fixIn === fixOut,
      fixIn === fixOut ? `MD5 ${fixOut}` : `expected ${fixIn}, found ${fixOut}`);

    // F3 boot block: only a block that has run (Icom's, or the frozen boot-key block); it is written once, single copy
    const boot = co.body.subarray(0, C.BOOT_LEN), bootMD5 = bp.md5(boot);
    const want = patch.bootstrap ? patch.bootstrap.outputMD5 : bp.md5(ci.body, 0, C.BOOT_LEN);
    const known = bootMD5 === ICOM_BOOT_MD5 || bootMD5 === KEY_BOOT_MD5;
    add('F3', 'flash', 'Boot block is a known block (Icom\'s, or the frozen B-ICAT boot-key block)', known && bootMD5 === want,
      `MD5 ${bootMD5}` + (bootMD5 === KEY_BOOT_MD5 ? ' = frozen boot-key block' : bootMD5 === ICOM_BOOT_MD5 ? ' = Icom\'s block' : ' = UNKNOWN block'));

    // F4 A/B path: the tag makes Icom's updater write the slot that is NOT running and keep the old firmware
    let tagOK = true;
    for (let i = 0; i < 16; i++) if (boot[0x4F00 + i] !== ci.body[0x4F00 + i]) tagOK = false;
    const tag = String.fromCharCode.apply(null, boot.subarray(0x4F00, 0x4F10));
    add('F4', 'flash', 'Update goes to the other slot; your current firmware is kept', tagOK && tag === 'SX4075 V0.10-000',
      `A/B tag "${tag}" at boot block 0x4F00`);

    // F5 the loader's view: unpack the new main program from the built file and compare it with the tested image
    let img = null;
    try { img = bp.decode(co.body.subarray(STREAM_AT, STREAM_AT + co.packedLen), co.imageLen).image; }
    catch (e) { add('F5', 'flash', 'Main program unpacks to the tested image', false, 'does not unpack: ' + e.message); }
    if (img) {
      const m = bp.md5(img);
      let vec = img.length >= 8 && img[0] === 0x18 && img[1] === 0xf0 && img[2] === 0x9f && img[3] === 0xe5;
      add('F5', 'flash', 'Main program unpacks to the tested image', m === patch.outputMainMD5 && vec,
        `${co.imageLen} bytes, MD5 ${m}` + (m === patch.outputMainMD5 ? ' = tested' : ` (tested ${patch.outputMainMD5})`));
    }

    // F6 slot size: the packed program and its header fit the main slot with the fill after it
    const used = 8 + co.packedLen, room = C.SLOT_LEN;
    add('F6', 'flash', 'Main program fits its flash slot', used <= room,
      `${used} of ${room} bytes (${(100 * used / room).toFixed(1)} %)`);

    // F7 the whole file is the one that was tested
    const om = bp.md5(output);
    add('F7', 'flash', 'Whole file is byte for byte the tested file', om === patch.outputMD5, `MD5 ${om}`);

    // R1 RAM: boots from dirty RAM (the black-screen class of fault). Gate record for exactly this file.
    if (kind === 'factorykey') {
      const same = patch.outputMainMD5 === patch.inputMainMD5;
      add('R1', 'ram', 'Starts from random RAM (no uninitialised memory)', same,
        same ? 'main program is Icom\'s own, unchanged (MD5 equal): nothing of ours runs in RAM' : 'main program differs from Icom\'s');
    } else if (!gate || gate.output_md5 !== om) {
      add('R1', 'ram', 'Starts from random RAM (no uninitialised memory)', false, 'no random-RAM boot record for this file yet');
    } else {
      const fills = gate.runs || [];
      const all = gate.result === 'PASSED' && fills.length >= 4 && fills.every(r => r.pass);
      add('R1', 'ram', 'Starts from random RAM (no uninitialised memory)', all,
        `emulator, ${gate.date}: ` + fills.map(r => `${r.fill} ${r.pass ? 'pass' : 'FAIL'}`).join(', ') +
        ' (RAM filled with garbage before power-on, then main screen, B-ICAT task, two apps, zero faults)');
    }

    // K1 the way back: hold POWER at a cold power-on to start the other slot
    add('K1', 'ab', 'A/B boot key in the boot block', bootMD5 === KEY_BOOT_MD5,
      bootMD5 === KEY_BOOT_MD5 ? 'hold POWER about 2.5 s at a cold power-on: the other slot starts, for one boot'
        : 'no boot key: the boot block is Icom\'s');

    return { ok: out.every(c => c.ok), checks: out };
  }

  return { check, ICOM_BOOT_MD5, KEY_BOOT_MD5 };
});
