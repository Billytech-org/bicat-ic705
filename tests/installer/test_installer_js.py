#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md; own test data shared with tools/bicatpatch (tests/bicatpatch/synth.py,
# bad_patches.json, the PARITY table of test_bicatpatch.py).
"""Unit tests of installer/bicatpatch.js (the browser installer's patcher) under node.

    python3 tests/installer/test_installer_js.py           (needs node; skips without it)
    BICATPATCH_DAT=<work>/firmware/705E140.dat  also: container / identity checks on the official file
    BICATPATCH_DAT_J=<work>/firmware/705J140.dat  also: 705J140 container round trip (V from the header)

The golden vectors are run separately (docs/INSTALLER.md): tests/golden/patcher/check.py with
--cmd 'node installer/bicatpatch-cli.js apply {input} {patch} {output} --report {report}'.
Prints MD5s and sizes only; derived files stay in a temp folder.
"""
import hashlib, json, os, random, re, shutil, subprocess, sys, tempfile, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
JS = os.path.join(REPO, 'installer', 'bicatpatch.js')
sys.path.insert(0, os.path.join(REPO, 'tests', 'bicatpatch'))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import synth                                  # noqa: E402
from test_bicatpatch import PARITY, brute_encode   # noqa: E402

NODE = shutil.which('node')


def md5(b):
    return hashlib.md5(b).hexdigest()


def node(script, *args):
    """Run a node snippet with BP = installer/bicatpatch.js; returns its stdout parsed as JSON."""
    pre = "const BP = require(%s); const fs = require('fs'); const A = process.argv.slice(1);\n" % json.dumps(JS)
    r = subprocess.run([NODE, '-e', pre + script, '--', *args], capture_output=True, text=True, timeout=600)
    if r.returncode:
        raise AssertionError('node failed: ' + r.stderr[-2000:])
    return json.loads(r.stdout)


@unittest.skipUnless(NODE, 'node not installed')
class JsPatcher(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def put(self, name, data):
        p = os.path.join(self.tmp, name)
        with open(p, 'wb') as f:
            f.write(data)
        return p

    def test_md5(self):
        rnd = random.Random(5)
        blobs = [bytes(rnd.randrange(256) for _ in range(n)) for n in (0, 1, 55, 56, 57, 63, 64, 65, 119, 120, 128, 4097)]
        paths = [self.put('m%d' % i, b) for i, b in enumerate(blobs)]
        got = node("console.log(JSON.stringify(A.map(p => BP.md5(new Uint8Array(fs.readFileSync(p))))))", *paths)
        self.assertEqual(got, [md5(b) for b in blobs])

    def test_patch_form_shared_cases(self):
        with open(os.path.join(REPO, 'tests', 'bicatpatch', 'bad_patches.json')) as f:
            cases = json.load(f)['cases']
        p = self.put('cases.json', json.dumps(cases).encode())
        got = node("""const cs = JSON.parse(fs.readFileSync(A[0], 'utf8')); const out = {};
            for (const c of cs) { try { BP.parsePatch(new TextEncoder().encode(c.text)); out[c.name] = true; }
                                  catch (e) { out[c.name] = e.cls || ('THROW ' + e.message); } }
            console.log(JSON.stringify(out));""", p)
        for c in cases:
            with self.subTest(c['name']):
                self.assertEqual(got[c['name']], True if c['parses'] else 'BAD_PATCH')
        got = node("try { BP.parsePatch(new Uint8Array([0x7b,0x22,0x6e,0x22,0x3a,0x22,0xff,0x22,0x7d])); console.log('true') }"
                   " catch (e) { console.log(JSON.stringify(e.cls)) }")
        self.assertEqual(got, 'BAD_PATCH')            # not UTF-8

    def test_encoder_parity_table(self):
        paths = []
        for n, img_md5, _, _ in PARITY:
            x = synth.synth('bicatpatch-parity-%d' % n, n)
            self.assertEqual(md5(x), img_md5)
            paths.append(self.put('p%d' % n, x))
        got = node("""console.log(JSON.stringify(A.map(p => { const x = new Uint8Array(fs.readFileSync(p));
            const s = BP.encode(x); const d = BP.decode(s, x.length);
            return [BP.md5(s), s.length, BP.md5(d.image) === BP.md5(x) && d.used === s.length]; })))""", *paths)
        for (n, _, st_md5, st_len), g in zip(PARITY, got):
            self.assertEqual(g, [st_md5, st_len, True], n)

    def test_encoder_against_literal_spec(self):
        imgs = [synth.synth('bicatpatch-brute-%d' % n, n) for n in (0, 1, 2, 3, 19, 100, 600, 5000)]
        rnd = random.Random(7)
        imgs.append(bytes(rnd.choice(b'\x00\x01') for _ in range(9000)))   # chains > 256, distance limit
        paths = [self.put('b%d' % i, x) for i, x in enumerate(imgs)]
        got = node("console.log(JSON.stringify(A.map(p => BP.md5(BP.encode(new Uint8Array(fs.readFileSync(p)))))))", *paths)
        self.assertEqual(got, [md5(brute_encode(x)) for x in imgs])

    def test_limit_and_decode_edges(self):
        p = self.put('l', synth.synth('bicatpatch-parity-5000', 5000))
        got = node("""const x = new Uint8Array(fs.readFileSync(A[0]));
            const r = [BP.encode(x, 1998) === null, BP.encode(x, 1999).length];
            const z = BP.decode(new Uint8Array([0, 0, 0]), 3); r.push(Array.from(z.image), z.used);
            r.push(Array.from(BP.decode(new Uint8Array([0, 0, 0x0F]), 5).image));
            try { BP.decode(new Uint8Array([0, 0, 0]), 4); r.push('no error'); } catch (e) { r.push('short'); }
            console.log(JSON.stringify(r));""", p)
        self.assertEqual(got, [True, 1999, [0, 0, 0], 3, [0] * 5, 'short'])

    def test_scramble_round_trip(self):
        body = synth.synth('bicatpatch-scramble', 70000)
        p = self.put('s', body)
        got = node("""const b = new Uint8Array(fs.readFileSync(A[0])); const r = [];
            for (const v of [0x9B, 0xA0]) { const st = BP.scramble(b, v); r.push(BP.md5(BP.descramble(st, v)), BP.md5(st)); }
            console.log(JSON.stringify(r));""", p)
        # SPEC 4.1 literally, for both V values
        for k, v in enumerate((0x9B, 0xA0)):
            st, prev = bytearray(), v
            for i, b in enumerate(body):
                st.append(b ^ ((prev + 0x64 + i - 0x19) % 256)); prev = b
            self.assertEqual(got[2 * k:2 * k + 2], [md5(body), md5(bytes(st))])

    @unittest.skipUnless(os.environ.get('BICATPATCH_DAT'), 'BICATPATCH_DAT not set')
    def test_official_identify(self):
        # any official file (705E140 / E141 / J140 / J141): its own MD5 matches, one changed byte is "icom"
        import hashlib
        dat = os.environ['BICATPATCH_DAT']; base = os.path.basename(dat)
        m = re.match(r'705([EJ])(14[01])', base)
        got = node("""const d = new Uint8Array(fs.readFileSync(A[0]));
            const pt = [{inputMD5: A[1]}];
            const id = BP.identify(d, pt); const changed = d.slice(); changed[0x100000] ^= 1;
            console.log(JSON.stringify([id.kind, id.region, BP.scrambleInitFor(d), BP.identify(changed, pt).kind,
              BP.identify(new Uint8Array([0x50, 0x4B, 3, 4, 0]), pt).kind, BP.identify(new Uint8Array(10), pt).kind,
              BP.headerVersion(d)]));""", dat, hashlib.md5(open(dat, 'rb').read()).hexdigest())
        self.assertEqual(got[0], 'match'); self.assertEqual(got[3:6], ['icom', 'zip', 'other'])
        if m:
            self.assertEqual(got[1], m.group(1))
            self.assertEqual(got[6], {'140': '4.52', '141': '4.61'}[m.group(2)])
        if base == '705E140.dat':
            self.assertEqual(got[2], 0x9B)

    @unittest.skipUnless(os.environ.get('BICATPATCH_DAT_J'), 'BICATPATCH_DAT_J not set')
    def test_j140_container_round_trip(self):
        # V comes from the header (0xA0 for 705J140); the container verifies, the image decodes, and the same body
        # scrambled again with that V gives the stored domain and its digest back.
        got = node("""const d = new Uint8Array(fs.readFileSync(A[0])); const c = BP.openContainer(d);
            const img = BP.decode(c.body.subarray(0x10008, 0x10008 + c.packedLen), c.imageLen).image;
            const k = BP.constants; const dom = BP.scramble(c.body, c.init);
            console.log(JSON.stringify([BP.regionOf(d), c.init, Array.from(img.subarray(0, 8)),
              BP.md5(dom) === BP.md5(d, k.HEADER_LEN, k.DOMAIN_END)]));""", os.environ['BICATPATCH_DAT_J'])
        self.assertEqual(got, ['J', 0xA0, [0x18, 0xf0, 0x9f, 0xe5] * 2, True])


if __name__ == '__main__':
    unittest.main(verbosity=2)
