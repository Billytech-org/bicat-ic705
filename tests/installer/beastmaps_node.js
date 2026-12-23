// SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
// Node side of tests/installer/test_beastmaps.py: runs installer/beastmaps.js on pixels the Python side decoded.
//   node beastmaps_node.js CMD JSON_ARGS     (raw inputs / outputs as files named in the args)
const fs = require('fs'), path = require('path');
const BM = require(path.join(__dirname, '../../installer/beastmaps.js'));
const pako = require(process.env.PAKO || 'pako');
const [cmd, argJson] = process.argv.slice(2), a = JSON.parse(argJson || '{}');
const rd = f => new Uint8Array(fs.readFileSync(f));
const out = {};
if (cmd === 'palette') out.argb = BM.ARGB;
if (cmd === 'head') { const r = BM.bmapHead(a.layer, BM.grid(a.S, a.W, a.N, a.E, a.z0, a.z1)); fs.writeFileSync(a.out, r.head); out.dataStart = r.dataStart; out.idxPos = r.idxPos; }
if (cmd === 'encode') fs.writeFileSync(a.out, BM.encodeTile(rd(a.q), pako));
if (cmd === 'quantize') { let px = rd(a.rgba); if (a.relief) px = BM.reliefStretch(px); fs.writeFileSync(a.out, BM.quantize(px)); }
if (cmd === 'height') fs.writeFileSync(a.out, BM.heightRender(BM.terrarium(rd(a.rgba)), a.z, a.y));
if (cmd === 'elev') { const c = BM.elevCells(BM.terrarium(rd(a.rgba)), a.n); fs.writeFileSync(a.out, Buffer.from(c.buffer)); }
if (cmd === 'elevhead') fs.writeFileSync(a.out, BM.elevHead(a.z, a.x0, a.y0, a.nx, a.ny, a.n));
if (cmd === 'los') {                                    // synthetic terrain: flat at a.flat m, optional ridge
  const at = (la, lo) => (a.ridge && Math.abs(lo - a.ridge.lon) < a.ridge.w ? a.ridge.h : a.flat);
  const r = BM.lineOfSight(a.me, a.tower, at, a.lambda); delete r.prof; Object.assign(out, r);
}
if (cmd === 'rpt') out.text = BM.rptText(a.towers.map(t => BM.placeTower(t, a.dof, () => a.ground)));
if (cmd === 'parse') out.rows = BM.parseTowerList(a.text);
process.stdout.write(JSON.stringify(out));
