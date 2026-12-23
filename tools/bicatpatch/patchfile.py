# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md section 8 (patch file: members, number strings, operations, bootstrap
# section), 11.4 (resource limits), 16 (behaviour set on purpose).
"""Patch JSON: parse and check every member (patch process step 1), apply operations (steps 6 and 8)."""
import json
import re

from .errors import Refusal

MAX_PATCH_FILE = 64 << 20
MAX_IMAGE_SIZE = 16 << 20
MAX_ADDRESS = 0xFFFFFFFF          # load addresses are 32-bit (extra form check, see BUILD.md)
BOOT_SIZE = 0x10000

_ADDR_RE = re.compile(r'(?:0[xX])?([0-9A-Fa-f]+)\Z')
_HEX_RE = re.compile(r'(?:[0-9A-Fa-f]{2})*\Z')
_MD5_RE = re.compile(r'[0-9A-Fa-f]{32}\Z')


class Op:
    """One operation: target offset `at` (absolute address as written), and either data or (copy_from, length)."""
    __slots__ = ('at', 'data', 'copy_from', 'length')

    def __init__(self, at, data=None, copy_from=None, length=None):
        self.at = at
        self.data = data
        self.copy_from = copy_from
        self.length = len(data) if data is not None else length


class Section:
    """A set of ops with its address base and size: the main image, or the bootstrap (Compat)."""

    def __init__(self, load_address, image_size, ops, input_md5=None, output_md5=None):
        self.load_address = load_address
        self.image_size = image_size      # None = default (official length), resolved by the caller
        self.ops = ops
        self.input_md5 = input_md5
        self.output_md5 = output_md5


class Patch:
    def __init__(self, raw, name, description, input_file, input_md5, input_main_md5, output_md5,
                 output_main_md5, main, bootstrap):
        self.raw = raw
        self.name = name
        self.description = description
        self.input_file = input_file
        self.input_md5 = input_md5
        self.input_main_md5 = input_main_md5
        self.output_md5 = output_md5
        self.output_main_md5 = output_main_md5
        self.main = main
        self.bootstrap = bootstrap


def _bad(msg):
    return Refusal('BAD_PATCH', msg)


def _is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


def _obj(parent, key, where, required=True):
    if key not in parent:
        if required:
            raise _bad('%s: member "%s" missing' % (where, key))
        return None
    v = parent[key]
    if not isinstance(v, dict):
        raise _bad('%s.%s: not an object' % (where, key))
    return v


def _string(parent, key, where, required=False):
    if key not in parent:
        if required:
            raise _bad('%s: member "%s" missing' % (where, key))
        return None
    v = parent[key]
    if not isinstance(v, str):
        raise _bad('%s.%s: not a string' % (where, key))
    return v


def _md5(parent, key, where):
    v = _string(parent, key, where, required=True)
    if not _MD5_RE.match(v):
        raise _bad('%s.%s: not 32 hex digits' % (where, key))
    return v.lower()


def _int(parent, key, where, default, lo=None, hi=None):
    if key not in parent:
        return default
    v = parent[key]
    if not _is_int(v):
        raise _bad('%s.%s: not an integer' % (where, key))
    if lo is not None and v < lo:
        raise _bad('%s.%s: %d below %d' % (where, key, v, lo))
    if hi is not None and v > hi:
        raise _bad('%s.%s: %d above the limit %d' % (where, key, v, hi))
    return v


def parse_address(s):
    """SPEC 8.2: hex digits with an optional 0x / 0X prefix, nothing else. Returns None if malformed."""
    if not isinstance(s, str):
        return None
    m = _ADDR_RE.match(s)
    return int(m.group(1), 16) if m else None


def _ops(parent, where):
    if 'ops' not in parent:
        raise _bad('%s: member "ops" missing' % where)
    arr = parent['ops']
    if not isinstance(arr, list):
        raise _bad('%s.ops: not an array' % where)
    ops = []
    for n, op in enumerate(arr):
        w = '%s.ops[%d]' % (where, n)
        if not isinstance(op, dict):
            raise _bad('%s: not an object' % w)
        if 'at' not in op:
            raise _bad('%s: member "at" missing' % w)
        at = parse_address(op['at'])
        if at is None:
            raise _bad('%s.at: not a hex address string' % w)
        has_hex, has_copy = 'hex' in op, 'copy_from' in op
        if has_hex == has_copy:
            raise _bad('%s: needs exactly one of "hex" and "copy_from"' % w)
        if has_hex:
            h = op['hex']
            if not isinstance(h, str) or not _HEX_RE.match(h):
                raise _bad('%s.hex: not an even number of hex digits' % w)
            ops.append(Op(at, data=bytes.fromhex(h)))
        else:
            src = parse_address(op['copy_from'])
            if src is None:
                raise _bad('%s.copy_from: not a hex address string' % w)
            if 'len' not in op:
                raise _bad('%s: copy op without "len"' % w)
            n_ = op['len']
            if not _is_int(n_) or n_ < 0:
                raise _bad('%s.len: not a non-negative integer' % w)
            if n_ > MAX_IMAGE_SIZE:
                raise _bad('%s.len: %d above the limit' % (w, n_))
            ops.append(Op(at, copy_from=src, length=n_))
    return ops


def parse_patch(text_or_bytes):
    """Step 1: parse and check. Returns a Patch or raises Refusal('BAD_PATCH')."""
    if isinstance(text_or_bytes, (bytes, bytearray)):
        if len(text_or_bytes) > MAX_PATCH_FILE:
            raise _bad('patch file larger than %d bytes' % MAX_PATCH_FILE)
        try:
            text = bytes(text_or_bytes).decode('utf-8')
        except UnicodeDecodeError as e:
            raise _bad('patch file is not UTF-8: %s' % e)
    else:
        text = text_or_bytes

    def no_constants(name):
        raise ValueError('%s is not JSON' % name)
    try:
        raw = json.loads(text, parse_constant=no_constants)
    except (ValueError, RecursionError) as e:
        raise _bad('patch file is not JSON: %s' % e)
    if not isinstance(raw, dict):
        raise _bad('patch file is not a JSON object')
    name = _string(raw, 'name', 'patch')
    description = _string(raw, 'description', 'patch')
    load_address = _int(raw, 'load_address', 'patch', 0, lo=0, hi=MAX_ADDRESS)
    image_size = _int(raw, 'image_size', 'patch', None, lo=0, hi=MAX_IMAGE_SIZE)
    inp = _obj(raw, 'input', 'patch')
    input_file = _string(inp, 'file', 'input')
    input_md5 = _md5(inp, 'md5', 'input')
    input_main_md5 = _md5(inp, 'main_md5', 'input')
    out = _obj(raw, 'output', 'patch')
    output_main_md5 = _md5(out, 'main_md5', 'output')
    output_md5 = _md5(out, 'md5', 'output')
    main = Section(load_address, image_size, _ops(raw, 'patch'))
    boot = None
    b = _obj(raw, 'bootstrap', 'patch', required=False)
    if b is not None:
        boot = Section(_int(b, 'load_address', 'bootstrap', 0, lo=0, hi=MAX_ADDRESS),
                       _int(b, 'image_size', 'bootstrap', BOOT_SIZE, lo=0, hi=MAX_IMAGE_SIZE),
                       _ops(b, 'bootstrap'),
                       input_md5=_md5(b, 'input_md5', 'bootstrap'),
                       output_md5=_md5(b, 'output_md5', 'bootstrap'))
    return Patch(raw, name, description, input_file, input_md5, input_main_md5, output_md5, output_main_md5,
                 main, boot)


def apply_ops(original, section, size, what='image'):
    """SPEC 8.3: working copy = original cut / zero-extended to `size`; ops in order; copy ops read the original.
    Raises Refusal('OP_RANGE')."""
    work = bytearray(original[:size])
    if len(work) < size:
        work += bytes(size - len(work))
    base = section.load_address
    olen = len(original)
    for n, op in enumerate(section.ops):
        off = op.at - base
        ln = op.length
        if off < 0 or off + ln > size:
            raise Refusal('OP_RANGE', '%s op %d writes [0x%x, +%d) outside [0x%x, 0x%x)'
                          % (what, n, op.at, ln, base, base + size))
        if op.data is not None:
            work[off:off + ln] = op.data
        else:
            src = op.copy_from - base
            if src < 0 or src + ln > olen:
                raise Refusal('OP_RANGE', '%s op %d copies [0x%x, +%d) from outside the official %s'
                              % (what, n, op.copy_from, ln, what))
            work[off:off + ln] = original[src:src + ln]
    return bytes(work)
