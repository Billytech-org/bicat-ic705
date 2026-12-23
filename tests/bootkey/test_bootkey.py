# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: bicat/bootkey/bootkey.py, bootkey.S; docs/rewrite/bootkey/DESIGN.md; docs/rewrite/patcher/SPEC.md 8.4.
"""Tests of the frozen boot-key bootstrap patch.

    python3 tests/bootkey/test_bootkey.py          # no firmware needed for the first group
    BICATPATCH_DAT=/path/705E140.dat python3 tests/bootkey/test_bootkey.py   # + the official-file tests
(default for BICATPATCH_DAT: <work>/firmware/705E140.dat when it exists). Prints MD5s only."""
import hashlib
import json
import os
import shutil
import struct
import sys
import re
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [os.path.join(REPO, 'tools'), os.path.join(REPO, 'bicat', 'bootkey')]

import bootkey as K                # noqa: E402
import bicatpatch as bp            # noqa: E402

DAT = os.environ.get('BICATPATCH_DAT', '<work>/firmware/705E140.dat')
HAVE_DAT = os.path.exists(DAT)
HAVE_TC = os.path.exists(os.path.join(K.TOOLCHAIN, 'arm-none-eabi-as'))
TAG_AT, VEC_LEN = 0x4F00, 8
GODIR = os.path.join(REPO, 'tools', 'bicatpatch', 'go')
GO = shutil.which('go') or ('<work>/tools/go/bin/go' if os.path.exists('<work>/tools/go/bin/go') else None)


class Frozen(unittest.TestCase):
    def test_code_md5_and_place(self):
        c = K.code()
        self.assertEqual(hashlib.md5(c).hexdigest(), K.CODE_MD5)
        self.assertLessEqual(K.CODE_OFF + len(c), K.CODE_END_MAX)
        # clear of the loader copy (0x4000-0x49bc), the tag (0x4F00) and the vectors
        self.assertGreaterEqual(K.CODE_OFF, 0x5000)

    def test_hooks(self):
        (o1, w1, s1, _), (o2, w2, s2, _) = K.HOOKS
        self.assertEqual(w1 & 0xFFFFF000, 0xE59FF000)              # ldr pc, [pc, #imm12]
        self.assertEqual(o1 + 8 + (w1 & 0xFFF), o2)                 # ... reads the second hook word
        self.assertEqual(w2, K.FLASH_BASE + K.CODE_OFF)             # = the code entry
        self.assertEqual(s1 & 0xFF000000, 0xEB000000)               # the stock word is a BL ...
        target = (0x20000000 + o1 + 8 + ((s1 & 0xFFFFFF) - (1 << 24)) * 4) & 0xFFFFFFFF
        self.assertEqual(target, 0x200045b4)                        # ... to the marker compare
        self.assertEqual(s2, 0)

    def test_code_literals_are_frozen_constants(self):
        """Every literal-pool word is a fixed hardware address, stock-loader address, slot constant or time; none is
        a release value (image size, packed length, MD5 fragment)."""
        c = K.code()
        allowed = {0x200045b4, 0x20004608, 0x20004f20, 0xfcfe0004, 0xfcff1808, 0xfcfe3000, 0xfcfe7020,
                   0x18010000, 0x18600000, 0x5f0000 - 8, 1000000000, 40000000, 200000000, 3200000000}
        pool = c[len(c) - 4 * len(allowed):]
        words = set(struct.unpack('<%dI' % (len(pool) // 4), pool))
        self.assertEqual(words, allowed)

    def test_go_copy_is_the_same(self):
        """The Go patcher's make (tools/bicatpatch/go/bootkey.go) carries a copy of the frozen values."""
        g = open(os.path.join(GODIR, 'bootkey.go')).read()
        self.assertEqual(''.join(re.findall(r'"([0-9a-f]{96}|[0-9a-f]{1,95})"', g.split('BootkeyCodeHex')[1].split(')')[0])),
                         K.CODE_HEX)
        for name, val in (('StockBootMD5', K.STOCK_MD5), ('FrozenBootMD5', K.PATCHED_MD5),
                          ('FrozenCodeMD5', K.CODE_MD5), ('BootkeyCodeOff', '0x%X' % K.CODE_OFF)):
            self.assertRegex(g, r'%s\s*=\s*"?%s"?' % (name, re.escape(val)))
        hooks = re.findall(r'\{0x([0-9A-Fa-f]+), 0x([0-9A-Fa-f]+), 0x([0-9A-Fa-f]+)\}', g)
        self.assertEqual([tuple(int(x, 16) for x in h) for h in hooks], [(o, n, s) for o, n, s, _ in K.HOOKS])

    @unittest.skipUnless(HAVE_TC, 'Arm GNU toolchain not found')
    def test_assembles_to_frozen_bytes(self):
        t = tempfile.mkdtemp(prefix='bootkey_t_')
        try:
            self.assertEqual(K.assemble(t).hex(), K.CODE_HEX)
        finally:
            shutil.rmtree(t)


@unittest.skipUnless(HAVE_DAT, 'official 705E140.dat not found (set BICATPATCH_DAT)')
class WithOfficialFile(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(DAT, 'rb') as f:
            cls.raw = f.read()
        cls.cont = bp.open_container(cls.raw)
        cls.stock = cls.cont.bootstrap

    def test_patch_is_frozen(self):
        b = K.patch_bootstrap(self.stock)
        self.assertEqual(hashlib.md5(b).hexdigest(), K.PATCHED_MD5)
        self.assertEqual(K.patch_bootstrap(b), b)                    # idempotent on the patched block
        self.assertEqual(b[:VEC_LEN], self.stock[:VEC_LEN])          # SPEC 10.3
        self.assertEqual(b[TAG_AT:TAG_AT + 16], self.stock[TAG_AT:TAG_AT + 16])
        bp.process.check_bootstrap(b, self.stock)
        diff = [i for i in range(K.BOOT_LEN) if b[i] != self.stock[i]]
        self.assertLessEqual(len(diff), 4 + 4 + len(K.code()))
        self.assertTrue(all(i in range(0x4604, 0x4608) or i in range(0x47f8, 0x47fc)
                            or i in range(K.CODE_OFF, K.CODE_OFF + len(K.code())) for i in diff))
        self.assertEqual(struct.unpack_from('<I', b, 0x88)[0], 0x9bc)  # loader copy length unchanged

    def test_refuses_other_bootstraps(self):
        bad = bytearray(self.stock)
        bad[0x5000] ^= 1
        with self.assertRaises(K.BootkeyError):
            K.patch_bootstrap(bytes(bad))
        with self.assertRaises(K.BootkeyError):
            K.patch_bootstrap(self.stock[:-1])

    def test_patch_section_is_our_bytes_only_and_the_same_for_two_images(self):
        boot = K.patch_bootstrap(self.stock)
        img = bp.decode_main(self.cont)
        secs = []
        for new in (img, img + b'B-ICAT test tail'):
            p = bp.make_patch(self.raw, new, bootstrap=boot)
            secs.append(p['bootstrap'])
            out = bp.run(json.dumps(p), self.raw).output
            self.assertEqual(bp.open_container(out).bootstrap, boot)
        self.assertEqual(secs[0], secs[1])
        ours = {0x4604: struct.pack('<I', K.HOOKS[0][1]), 0x47f9: struct.pack('<I', K.HOOKS[1][1])[1:],
                K.CODE_OFF: K.code()}
        self.assertEqual({int(o['at'], 16): bytes.fromhex(o['hex']) for o in secs[0]['ops']}, ours)

    @unittest.skipUnless(GO, 'Go toolchain not found')
    def test_make_defaults_to_the_key_python_and_go_alike(self):
        """`bicatpatch make` (Python and Go command lines) adds the frozen section unless --no-bootkey, and both
        write the same bytes."""
        t = tempfile.mkdtemp(prefix='bootkey_mk_')
        try:
            exe = os.path.join(t, 'bicatpatch')
            subprocess.run([GO, 'build', '-o', exe, './cmd/bicatpatch'], cwd=GODIR, check=True,
                           env=dict(os.environ, CGO_ENABLED='0'))
            img = os.path.join(t, 'new.bin')
            with open(img, 'wb') as f:
                f.write(bp.decode_main(self.cont) + b'B-ICAT test tail')
            out = {}
            for extra in ([], ['--no-bootkey']):
                for lang, cmd in (('py', [sys.executable, '-m', 'bicatpatch']), ('go', [exe])):
                    j = os.path.join(t, '%s%d.json' % (lang, len(extra)))
                    subprocess.run(cmd + ['make', DAT, img, j] + extra, check=True, stdout=subprocess.DEVNULL,
                                   env=dict(os.environ, PYTHONPATH=os.path.join(REPO, 'tools')))
                    with open(j, 'rb') as f:
                        out[lang, len(extra)] = f.read()
            self.assertEqual(out['py', 0], out['go', 0])
            self.assertEqual(out['py', 1], out['go', 1])
            self.assertEqual(json.loads(out['go', 0])['bootstrap']['output_md5'], K.PATCHED_MD5)
            self.assertNotIn('bootstrap', json.loads(out['go', 1]))
        finally:
            shutil.rmtree(t)

    def test_factory_dat_keeps_the_official_body(self):
        out, body = K.factory_dat(self.raw)
        self.assertEqual(len(out), len(self.raw))
        self.assertEqual(bytes(body[K.BOOT_LEN:]), bytes(self.cont.body[K.BOOT_LEN:]))
        self.assertEqual(hashlib.md5(bytes(body[:K.BOOT_LEN])).hexdigest(), K.PATCHED_MD5)
        self.assertEqual(out[:0x64], self.raw[:0x64])                 # header and trailer unchanged
        self.assertEqual(out[0x9C0074:], self.raw[0x9C0074:])


if __name__ == '__main__':
    unittest.main(verbosity=1)
