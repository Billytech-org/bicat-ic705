# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md sections 4, 6, 8, 9; own test data (synth.py, bad_patches.json).
"""Tests of tools/bicatpatch (Python). No firmware needed, except the release round trip:

    python3 tests/bicatpatch/test_bicatpatch.py                       # unit tests
    BICATPATCH_DAT=/path/705E140.dat python3 tests/bicatpatch/test_bicatpatch.py   # + make_patch == release JSONs

Prints MD5s and sizes only. The golden vectors are run by tests/golden/patcher/check.py (see BUILD.md)."""
import concurrent.futures as cf
import glob
import hashlib
import json
import os
import random
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [os.path.join(REPO, 'tools'), HERE]

import bicatpatch as bp            # noqa: E402
from bicatpatch import container as C, lzss   # noqa: E402
import synth                       # noqa: E402

# (length, image MD5, stream MD5, stream length) -- the same table is in tools/bicatpatch/go/bicatpatch_test.go
PARITY = [
    (0, "d41d8cd98f00b204e9800998ecf8427e", "d41d8cd98f00b204e9800998ecf8427e", 0),
    (1, "9e688c58a5487b8eaf69c9e1005ad0bf", "0cb988d042a7f28dd5fe2b55b3f5ac7a", 2),
    (2, "441077cc9e57554dd476bdfb8b8b8102", "a5bb83b82b98f41b359f20dbf9db6e44", 3),
    (3, "30a024b966b392d90a0c2d05e7ec3804", "5e3a99b9e78097c0d5accbf166b09a28", 4),
    (4, "d12dacf27ed8d8a43c50097f9917d95c", "57051d9279724595b13f109335a1bcfa", 5),
    (17, "4e591fac343d7277b84633f751f44bb4", "3abec18cdb9b599a85890fedbfa295c7", 20),
    (18, "dc9b3920f8e99247338f873fb393ff56", "b8e5bfc5addac6b2d4502887eea659fb", 17),
    (19, "02759c4c82e6896b1f60ee4daca18849", "64cf12141528cf37c05ebe4d82874cd9", 17),
    (21, "1f9b9227e2ef346b9fe370cbaabab034", "dd3a3514368ca455b3047cace36f1665", 24),
    (100, "d9914ce425805716decd80ec6d65c780", "dee0531db1c82bba738075e4e553b564", 78),
    (5000, "acafedea5894b79452f31e1db25e0fa9", "4997ec77a68fa9917abb9b56b4c96f3f", 1999),
    (70000, "2ba946171a83fd06608230e1a8715caa", "f77411e454be8491724b026ffd4b9d49", 28604),
    (300000, "073bd4b231ea50634557040588cdd6f4", "6abef5c0efaf35264b23bdb89671bb2e", 118304),
]


def md5(b):
    return hashlib.md5(b).hexdigest()


def brute_best(X, i, r):
    """SPEC 6.3 items 2-4 written out literally (slow reference for the test)."""
    N = len(X)
    if i + 3 > N:
        return 0, 0
    cand = [j for j in range(r - 1, -1, -1) if j + 3 <= N and X[j:j + 3] == X[i:i + 3] and i - j <= 4095][:256]
    bl, bd = 0, 0
    for j in cand:
        l = 0
        while l < min(18, N - i) and X[j + l] == X[i + l]:
            l += 1
        if l > bl:
            bl, bd = l, i - j
    return bl, bd


def brute_encode(X):
    """SPEC 6.3 items 5-6 written out literally on top of brute_best."""
    N, i, items = len(X), 0, []
    while i < N:
        l, d = brute_best(X, i, i)
        if l >= 3 and i + 1 < N and brute_best(X, i + 1, i)[0] > l:
            items.append(('L', X[i])); i += 1
        elif l >= 3:
            items.append(('R', l, d)); i += l
        else:
            items.append(('L', X[i])); i += 1
    out, produced = bytearray(), 0
    for g in range(0, len(items), 8):
        ctrl, body = 0, bytearray()
        for k, it in enumerate(items[g:g + 8]):
            if it[0] == 'L':
                ctrl |= 1 << k; body.append(it[1]); produced += 1
            else:
                q = (0xFEE + produced - it[2]) % 4096
                body += bytes([q & 0xFF, (q >> 8) * 16 + it[1] - 3]); produced += it[1]
        out.append(ctrl); out += body
    return bytes(out)


class Lzss(unittest.TestCase):
    def test_parity_table(self):
        for n, img_md5, st_md5, st_len in PARITY:
            x = synth.synth('bicatpatch-parity-%d' % n, n)
            self.assertEqual(md5(x), img_md5, n)
            s = lzss.encode(x)
            self.assertEqual((md5(s), len(s)), (st_md5, st_len), n)
            img, used = lzss.decode(s, n)
            self.assertEqual((img, used), (x, len(s)), n)

    def test_against_literal_spec(self):
        for n in (0, 1, 2, 3, 19, 100, 600, 5000):
            x = synth.synth('bicatpatch-brute-%d' % n, n)
            self.assertEqual(lzss.encode(x), brute_encode(x), n)
        # dense same-key data: chains far longer than 256 inside the window, and the 4095 distance limit
        rnd = random.Random(7)
        x = bytes(rnd.choice(b'\x00\x01') for _ in range(9000))
        self.assertEqual(lzss.encode(x), brute_encode(x))

    def test_limit(self):
        x = synth.synth('bicatpatch-parity-5000', 5000)
        self.assertIsNone(lzss.encode(x, limit=1998))
        self.assertEqual(len(lzss.encode(x, limit=1999)), 1999)

    def test_decode_short_stream(self):
        s = lzss.encode(b'abcabcabcabcabc')
        with self.assertRaises(lzss.StreamError):
            lzss.decode(s[:-1], 15)
        with self.assertRaises(lzss.StreamError):
            lzss.decode(s, 16)

    def test_unwritten_window_is_zero(self):
        # a reference to window position 0 before anything was written produces 0x00 bytes
        img, used = lzss.decode(bytes([0x00, 0x00, 0x00]), 3)
        self.assertEqual((img, used), (b'\x00\x00\x00', 3))
        # stops at U inside a reference
        img, used = lzss.decode(bytes([0x00, 0x00, 0x0F]), 5)
        self.assertEqual(img, bytes(5))


class Scramble(unittest.TestCase):
    def test_round_trip_and_formula(self):
        body = synth.synth('bicatpatch-scramble', 70000)
        st = C.scramble(body)
        self.assertEqual(bytes(C.descramble(st)), body)
        p = C.SCRAMBLE_INIT
        for i in range(2000):           # SPEC 4.1 literally
            n = C.HEADER_LEN + i
            self.assertEqual(st[i], body[i] ^ ((p + n - C.SCRAMBLE_KEY) % 256))
            p = body[i]

    def test_init_from_header(self):
        # SPEC 4.2: V = sum of the version field [4, 12) mod 256: E140 0x9B, J140 0xA0
        self.assertEqual(C.scramble_init(b'D\x00wU4.52-E001.00'), 0x9B)
        self.assertEqual(C.scramble_init(b'D\x00wU4.52-J001.00'), 0xA0)
        self.assertEqual(C.scramble_init(b'D\x00wU3.01-E001.00'), 0x94)     # E 1.10

    def test_fill_counts_down(self):
        # SPEC 4.4: 0xFF fill after 0xFF stores (K - n) mod 256
        st = C.scramble(b'\xff' * 600, init=0xFF)
        for i in range(600):
            self.assertEqual(st[i], (C.SCRAMBLE_KEY - (C.HEADER_LEN + i)) % 256)


class PatchForm(unittest.TestCase):
    def test_shared_cases(self):
        with open(os.path.join(HERE, 'bad_patches.json')) as f:
            cases = json.load(f)['cases']
        for c in cases:
            with self.subTest(c['name']):
                if c['parses']:
                    bp.parse_patch(c['text'].encode())
                else:
                    with self.assertRaises(bp.Refusal) as cm:
                        bp.parse_patch(c['text'].encode())
                    self.assertEqual(cm.exception.cls, 'BAD_PATCH')

    def test_not_utf8(self):
        with self.assertRaises(bp.Refusal) as cm:
            bp.parse_patch(b'{"name": "\xff"}')
        self.assertEqual(cm.exception.cls, 'BAD_PATCH')

    def test_apply_ops(self):
        p = bp.parse_patch(json.dumps({
            'load_address': 0x100, 'image_size': 8, 'input': {'md5': 'a' * 32, 'main_md5': 'a' * 32},
            'output': {'md5': 'a' * 32, 'main_md5': 'a' * 32},
            'ops': [{'at': '0x100', 'hex': '0102'}, {'at': '0x101', 'copy_from': '0x100', 'len': 3},
                    {'at': '0x108', 'hex': ''}]}).encode())
        self.assertEqual(bp.apply_ops(b'ABCD', p.main, 8), b'\x01ABC\x00\x00\x00\x00')
        for at, hx in (('0x107', '0000'), ('0xff', '00'), ('0x109', '')):
            p.main.ops = [bp.patchfile.Op(int(at, 16), data=bytes.fromhex(hx))]
            with self.assertRaises(bp.Refusal) as cm:
                bp.apply_ops(b'ABCD', p.main, 8)
            self.assertEqual(cm.exception.cls, 'OP_RANGE')
        p.main.ops = [bp.patchfile.Op(0x100, copy_from=0x102, length=3)]
        with self.assertRaises(bp.Refusal):
            bp.apply_ops(b'ABCD', p.main, 8)

    def test_no_output_on_refusal(self):
        with tempfile.TemporaryDirectory() as d:
            pat, inp, out = (os.path.join(d, n) for n in ('p.json', 'in.dat', 'out.dat'))
            with open(pat, 'w') as f:
                f.write('{}')
            with open(inp, 'wb') as f:
                f.write(b'x')
            with self.assertRaises(bp.Refusal):
                bp.apply_file(inp, pat, out)
            self.assertEqual(sorted(os.listdir(d)), ['in.dat', 'p.json'])


def _make_one(args):
    dat_path, path = args
    sys.path[:0] = [os.path.join(REPO, 'tools')]
    import bicatpatch as bpp
    dat = open(dat_path, 'rb').read()
    want = open(path, 'rb').read()
    p = bpp.parse_patch(want)
    cont = bpp.open_container(dat)
    official = bpp.decode_main(cont)
    new = bpp.apply_ops(official, p.main, p.main.image_size)
    made = bpp.make_patch(dat, new, name=p.name, description=p.description)
    return os.path.basename(path), bpp.dumps(made).encode() == want, made['output']['md5']


@unittest.skipUnless(os.environ.get('BICATPATCH_DAT'), 'set BICATPATCH_DAT to the official 705E140.dat')
class Releases(unittest.TestCase):
    def test_repack_identity(self):
        # repack() without a patch = the "identity" golden vector (tests/golden/patcher/vectors.json)
        dat = open(os.environ['BICATPATCH_DAT'], 'rb').read()
        res = bp.repack(dat, bp.decode_main(bp.open_container(dat)))
        self.assertEqual((res.report['out_packed_len'], md5(res.output)), (2033048, '3fa7ef7ba63479555e7bf4f7121fcb87'))

    def test_make_patch_reproduces_release_json(self):
        paths = sorted(glob.glob(os.path.join(REPO, 'release', 'patches', '705E140_bicat_*.json')))
        self.assertTrue(paths)
        with cf.ProcessPoolExecutor(max_workers=min(10, os.cpu_count() or 1)) as ex:
            for name, same, out_md5 in ex.map(_make_one, [(os.environ['BICATPATCH_DAT'], p) for p in paths]):
                print('  make_patch %s: byte-identical=%s output.md5=%s' % (name, same, out_md5))
                self.assertTrue(same, name)


@unittest.skipUnless(os.environ.get('BICATPATCH_DAT_J'), 'set BICATPATCH_DAT_J to the official 705J140.dat')
class JapanFile(unittest.TestCase):
    """705J140 (docs/J140.md): same layout as E140, its own V; the scrambler reproduces the official domain and a
    repacked image decodes back identical"""
    def test_j140(self):
        dat = open(os.environ['BICATPATCH_DAT_J'], 'rb').read()
        cont = bp.open_container(dat)
        self.assertEqual((cont.region, cont.init), ('J', 0xA0))
        self.assertEqual(C.scramble(bytes(cont.body), init=cont.init), cont.domain)
        img = bp.decode_main(cont)
        self.assertEqual((len(img), md5(img)), (3558076, 'c8202dfae07bca21b2d28f6015346863'))
        self.assertEqual(md5(cont.bootstrap), '9f97d0004c205a5d5bb247578098e153')    # = E140's
        res = bp.repack(dat, img)
        self.assertEqual(bp.decode_main(bp.open_container(res.output)), img)
        self.assertEqual(res.output[:C.HEADER_LEN], dat[:C.HEADER_LEN])


if __name__ == '__main__':
    unittest.main(verbosity=1)
