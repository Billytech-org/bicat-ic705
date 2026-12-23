# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md sections 3, 4, 5, 10 (container layout, domain scrambling, body layout,
# container checks and rebuild); MD5 = RFC 1321 (Python hashlib).
"""IC-705 firmware container (705E140, 705J140): split, verify, descramble, rebuild.

Terms (SPEC section 2): container = the .dat file; domain = its scrambled, digest-protected part;
body = the domain after descrambling; image = the decompressed main-CPU program.
"""
import hashlib

from .errors import Refusal

# ---- SPEC section 3: container layout of 705E140
HEADER_LEN = 0x64                 # S
DOMAIN_LEN = 0x9C0000             # value of the header's u32 at 0x38
DOMAIN_END = HEADER_LEN + DOMAIN_LEN   # D
DIGEST_LEN = 16
DOMAIN_LEN_FIELD = 0x38

# ---- SPEC section 4.2: scrambler constants
SCRAMBLE_KEY = 0x19               # K (every IC-705 release)
SCRAMBLE_INIT = 0x9B              # V of 705E140 (705J140: 0xA0); per file: scramble_init(header)
VERSION_AT, VERSION_LEN = 4, 8    # header [4, 12): version field, e.g. "4.52-E00" (E140), "4.52-J00" (J140)

# ---- SPEC section 5: body layout
BOOT_LEN = 0x10000
MAIN_AT = 0x10000                 # main header: u32 P, u32 U
STREAM_AT = 0x10008
SLOT_END = 0x262000               # first byte of the fixed region
SLOT_LEN = SLOT_END - MAIN_AT     # 0x252000: header + stream + 0xFF fill
TAG_AT = 0x4F00
TAG = b'SX4075 V0.10-000'         # SPEC 5.2 / 5.4: A/B-capable bootstrap tag
ARM_VECTORS = bytes.fromhex('18f09fe518f09fe5')   # SPEC 5.2: two words 0xE59FF018, little-endian
LOAD_ADDRESS = 0x20005000         # SPEC 7.1

MAX_IMAGE = 16 << 20              # SPEC 11.4 resource limit (also used as a sanity limit on U)


def scramble_init(header):
    """SPEC 4.2: V = sum of the header's version field [4, 12) mod 256 (0x9B for 705E140, 0xA0 for 705J140; holds
    for every official IC-705 file examined, E 1.10-1.40 and J 1.40). A wrong V fails the vector check of 10.1."""
    return sum(header[VERSION_AT:VERSION_AT + VERSION_LEN]) & 0xFF


def md5hex(data):
    return hashlib.md5(data).hexdigest()


def u32(buf, off):
    return int.from_bytes(buf[off:off + 4], 'little')


# ------------------------------------------------------------------ SPEC 4.1: scrambling
def _add_tables():
    return [bytes((x + c) & 0xFF for x in range(256)) for c in range(256)]


_ADD = _add_tables()


def scramble(body, start=HEADER_LEN, key=SCRAMBLE_KEY, init=SCRAMBLE_INIT):
    """Stored domain from a clear body: c[n] = p[n] xor ((p[n-1] + n - K) mod 256), p[start-1] = V.

    The clear bytes are all known here, so the keystream (previous clear byte + n - K) is built for the whole
    body at once: one table lookup per residue class of n mod 256, then a single wide XOR."""
    n = len(body)
    if n == 0:
        return b''
    prev = bytearray(n)
    prev[0] = init
    prev[1:] = body[:-1]
    stream = bytearray(n)
    for r in range(256):
        stream[r::256] = prev[r::256].translate(_ADD[(start + r - key) & 0xFF])
    x = int.from_bytes(stream, 'little') ^ int.from_bytes(body, 'little')
    return x.to_bytes(n, 'little')


def descramble(stored, start=HEADER_LEN, key=SCRAMBLE_KEY, init=SCRAMBLE_INIT):
    """Clear body from a stored domain: p[n] = c[n] xor ((p[n-1] + n - K) mod 256).

    The feedback runs over clear bytes, so this direction is sequential."""
    out = bytearray(len(stored))
    p = init
    k = (start - key) & 0xFF
    tbl = _ADD
    for i, c in enumerate(stored):
        p = c ^ tbl[k][p]
        out[i] = p
        k = (k + 1) & 0xFF
    return out


# ------------------------------------------------------------------ SPEC 10.1: input container
class Container:
    """A checked input container. Fields: data (whole file), body (clear domain), packed_len (P), image_len (U),
    init (V, the scrambler's initial feedback value of this file)."""

    def __init__(self, data, body, packed_len, image_len, init=SCRAMBLE_INIT):
        self.data = data
        self.body = body
        self.packed_len = packed_len
        self.image_len = image_len
        self.init = init

    @property
    def region(self):
        """region letter of the version field: 'E' (705E140, US/EU) or 'J' (705J140, Japan)"""
        return chr(self.data[VERSION_AT + 5])

    @property
    def header(self):
        return self.data[:HEADER_LEN]

    @property
    def domain(self):
        return self.data[HEADER_LEN:DOMAIN_END]

    @property
    def digest(self):
        return self.data[DOMAIN_END:DOMAIN_END + DIGEST_LEN]

    @property
    def trailer(self):
        return self.data[DOMAIN_END + DIGEST_LEN:]

    @property
    def bootstrap(self):
        return bytes(self.body[:BOOT_LEN])

    @property
    def stream(self):
        return bytes(self.body[STREAM_AT:STREAM_AT + self.packed_len])

    @property
    def fixed(self):
        return bytes(self.body[SLOT_END:])


def open_container(data):
    """SPEC 10.1 checks and section 4 descrambling (patch process step 3). Raises Refusal('CONTAINER')."""
    if len(data) < DOMAIN_END + DIGEST_LEN:
        raise Refusal('CONTAINER', 'file is %d bytes, shorter than header + domain + digest (%d)'
                      % (len(data), DOMAIN_END + DIGEST_LEN))
    if u32(data, DOMAIN_LEN_FIELD) != DOMAIN_LEN:
        raise Refusal('CONTAINER', 'header domain length 0x%x, expected 0x%x'
                      % (u32(data, DOMAIN_LEN_FIELD), DOMAIN_LEN))
    domain = data[HEADER_LEN:DOMAIN_END]
    stored_digest = data[DOMAIN_END:DOMAIN_END + DIGEST_LEN]
    if hashlib.md5(domain).digest() != stored_digest:
        raise Refusal('CONTAINER', 'domain digest does not verify (found %s, computed %s)'
                      % (stored_digest.hex(), md5hex(domain)))
    init = scramble_init(data[:HEADER_LEN])
    body = descramble(domain, init=init)
    if body[:8] != ARM_VECTORS:
        raise Refusal('CONTAINER', 'descrambled body does not start with the ARM vector pattern')
    if body[TAG_AT:TAG_AT + len(TAG)] != TAG:
        raise Refusal('CONTAINER', 'bootstrap A/B tag not found at body 0x%x' % TAG_AT)
    packed_len, image_len = u32(body, MAIN_AT), u32(body, MAIN_AT + 4)
    if not (0 < packed_len and 8 + packed_len <= SLOT_LEN):
        raise Refusal('CONTAINER', 'main header packed length %d out of range' % packed_len)
    if not (0 < image_len <= MAX_IMAGE):
        raise Refusal('CONTAINER', 'main header image length %d out of range' % image_len)
    fill = body[STREAM_AT + packed_len:SLOT_END]
    if fill.count(0xFF) != len(fill):
        raise Refusal('CONTAINER', 'main slot fill after the packed stream is not all 0xFF')
    if body[SLOT_END] == 0xFF:
        raise Refusal('CONTAINER', 'body byte 0x%x (start of the fixed region) is 0xFF' % SLOT_END)
    return Container(data, body, packed_len, image_len, init)


# ------------------------------------------------------------------ SPEC 10.2: rebuild
def build_main_section(stream, image_len):
    """u32 P', u32 U', stream, 0xFF up to the slot end. The caller has checked 8 + P' <= SLOT_LEN."""
    sec = bytearray(b'\xff' * SLOT_LEN)
    sec[0:4] = len(stream).to_bytes(4, 'little')
    sec[4:8] = image_len.to_bytes(4, 'little')
    sec[8:8 + len(stream)] = stream
    return sec


def rebuild(cont, bootstrap, stream, image_len):
    """Return (output container bytes, new body, new domain). SPEC 10.2 steps 1-5."""
    body = bytes(bootstrap) + bytes(build_main_section(stream, image_len)) + cont.fixed
    assert len(body) == DOMAIN_LEN
    domain = scramble(body, init=cont.init)
    digest = hashlib.md5(domain).digest()
    out = cont.header + domain + digest + cont.trailer
    return out, body, domain
