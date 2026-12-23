#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Host test of apps/common/sha256.h against Python's hashlib: every length 0..200 (all padding boundaries),
random lengths up to 70 KB, uneven chunk sizes, and the FIPS 180-4 example "abc". Exit 0 = all equal."""
import hashlib, os, random, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
exe = os.path.join(tempfile.mkdtemp(), 'sha_host')
subprocess.run(['gcc', '-O2', '-Wall', '-Wextra', '-o', exe, os.path.join(HERE, 'sha_host.c')], check=True)
r = random.Random(705)
cases = [(b'abc', 64)] + [(bytes(r.getrandbits(8) for _ in range(n)), r.choice([1, 3, 63, 64, 65, 4096])) for n in range(201)]
cases += [(r.randbytes(r.randrange(1, 70000)), r.choice([7, 512, 1000, 65536])) for _ in range(20)]
bad = 0
for data, chunk in cases:
    got = subprocess.run([exe, str(chunk)], input=data, capture_output=True).stdout.decode().strip()
    if got != hashlib.sha256(data).hexdigest():
        bad += 1; print('MISMATCH len', len(data), 'chunk', chunk)
assert hashlib.sha256(b'abc').hexdigest().startswith('ba7816bf')
print(f'{len(cases)} cases, {bad} mismatches')
sys.exit(1 if bad else 0)
