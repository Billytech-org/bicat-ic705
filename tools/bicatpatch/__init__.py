# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md (B-ICAT / PATCHER-SPEC rev. 1); design notes: docs/rewrite/patcher/BUILD.md.
"""bicatpatch: B-ICAT's own IC-705 (705E140) firmware patcher. Python standard library only.

    from bicatpatch import apply_file, run, Refusal, make_patch, open_container
    res = run(open('patch.json','rb').read(), open('705E140.dat','rb').read())   # bytes in, Result out
    apply_file('705E140.dat', 'patch.json', 'out.dat')                          # steps 1-12, atomic write
"""
from .errors import Refusal, CLASSES
from .container import open_container, scramble, descramble, Container
from .lzss import decode, encode, StreamError
from .patchfile import parse_patch, apply_ops, parse_address, Patch
from .process import run, apply_file, decode_main, write_atomic, Result, repack
from .makepatch import make_patch, diff_ops, dumps

__all__ = ['Refusal', 'CLASSES', 'open_container', 'scramble', 'descramble', 'Container', 'decode', 'encode',
           'StreamError', 'parse_patch', 'apply_ops', 'parse_address', 'Patch', 'run', 'apply_file', 'decode_main',
           'write_atomic', 'Result', 'repack', 'make_patch', 'diff_ops', 'dumps']
