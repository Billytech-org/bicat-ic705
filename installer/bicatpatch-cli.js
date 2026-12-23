#!/usr/bin/env node
// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Command line around installer/bicatpatch.js (the browser installer's patcher), for the golden vectors and tests.
// Same contract as tools/bicatpatch (SPEC 13, BUILD.md "Command line"):
//
//   node bicatpatch-cli.js apply IN.dat PATCH.json OUT.dat [--report R.json]
//   node bicatpatch-cli.js parse PATCH.json            (step 1 only: exit 0 = form OK, 1 = REFUSED BAD_PATCH)
//
// Exit status 0 ok, 1 refused ("REFUSED <CLASS>" on stdout, message on stderr), 2 usage, 3 I/O error.
'use strict';
const fs = require('fs');
const path = require('path');
const BP = require('./bicatpatch.js');

function usage() {
  process.stderr.write('usage: bicatpatch-cli.js apply IN.dat PATCH.json OUT.dat [--report R.json]\n' +
                       '       bicatpatch-cli.js parse PATCH.json\n');
  process.exit(2);
}

function writeAtomic(file, data) {                 // SPEC 11.3: temp file in the same folder, then rename
  const tmp = path.join(path.dirname(file), `.bicatpatch_${process.pid}_${Date.now()}.part`);
  try {
    const fd = fs.openSync(tmp, 'w');
    try { fs.writeSync(fd, data); fs.fsyncSync(fd); } finally { fs.closeSync(fd); }
    fs.renameSync(tmp, file);
  } catch (e) {
    try { fs.unlinkSync(tmp); } catch (_) { /* gone already */ }
    throw e;
  }
}

function main(argv) {
  const [cmd, ...rest] = argv;
  let report = null;
  const ri = rest.indexOf('--report');
  if (ri >= 0) { report = rest[ri + 1]; if (!report) usage(); rest.splice(ri, 2); }
  try {
    if (cmd === 'parse' && rest.length === 1) {
      let pdata;
      try { pdata = fs.readFileSync(rest[0]); } catch (e) { throw new BP.Refusal('BAD_PATCH', 'cannot read the patch file: ' + e.message); }
      BP.parsePatch(pdata);
      process.stdout.write('OK\n');
      return 0;
    }
    if (cmd !== 'apply' || rest.length !== 3) usage();
    const [inPath, patchPath, outPath] = rest;
    let pdata;
    try { pdata = fs.readFileSync(patchPath); } catch (e) { throw new BP.Refusal('BAD_PATCH', 'cannot read the patch file: ' + e.message); }
    const patch = BP.parsePatch(pdata);
    let input;
    try { input = fs.readFileSync(inPath); } catch (e) { process.stderr.write('ERROR ' + e.message + '\n'); return 3; }
    const u8 = new Uint8Array(input.buffer, input.byteOffset, input.length);
    const gen = BP.runSteps(patch, u8);
    let res;
    for (;;) { const s = gen.next(); if (s.done) { res = s.value; break; } }
    if (report) fs.writeFileSync(report, JSON.stringify(res.report, null, 1));
    writeAtomic(outPath, res.output);
    process.stdout.write(`OK ${res.report.output_md5} ${res.report.output_size}\n`);
    return 0;
  } catch (e) {
    if (e instanceof BP.Refusal) {
      process.stdout.write(`REFUSED ${e.cls}\n`);
      process.stderr.write(e.detail + '\n');
      return 1;
    }
    process.stderr.write('ERROR ' + (e && e.message || e) + '\n');
    return 3;
  }
}

process.exitCode = main(process.argv.slice(2));
