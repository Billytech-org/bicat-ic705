# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md section 9 (patch process, step order), 10 (checks, rebuild),
# 11.3 (output written atomically), 12 (named intermediate values).
"""The patch process of SPEC section 9: steps 1-11 in memory, step 12 writes the file."""
import hashlib
import os
import tempfile

from . import container as C
from . import lzss
from .errors import Refusal
from .patchfile import parse_patch, apply_ops, BOOT_SIZE


class Result:
    """Outcome of steps 1-11: the output container and the section-12 values."""

    def __init__(self, output, report):
        self.output = output
        self.report = report


def _md5(b):
    return hashlib.md5(b).hexdigest()


def input_intermediates(cont, report):
    d = cont.data
    report.update(in_container_size=len(d), in_container_md5=_md5(d),
                  in_header_md5=_md5(cont.header), in_domain_md5=_md5(cont.domain), in_digest=cont.digest.hex(),
                  in_trailer_md5=_md5(cont.trailer), in_body_md5=_md5(cont.body),
                  in_bootstrap_md5=_md5(cont.bootstrap), in_packed_len=cont.packed_len,
                  in_image_len=cont.image_len, in_packed_md5=_md5(cont.stream), tail_md5=_md5(cont.fixed))


def decode_main(cont):
    """Step 4: decode U image bytes within P stream bytes. Raises Refusal('CONTAINER')."""
    try:
        image, _used = lzss.decode(cont.body[C.STREAM_AT:C.STREAM_AT + cont.packed_len], cont.image_len)
    except lzss.StreamError as e:
        raise Refusal('CONTAINER', 'main image does not decode: %s' % e)
    if image[:8] != C.ARM_VECTORS:
        raise Refusal('CONTAINER', 'decoded main image does not start with the ARM vector pattern')
    return image


def check_bootstrap(boot, official_boot):
    """Step 9 / SPEC 10.3. Raises Refusal('BOOTSTRAP_INVALID')."""
    if len(boot) != BOOT_SIZE:
        raise Refusal('BOOTSTRAP_INVALID', 'bootstrap is %d bytes, must be 0x%x' % (len(boot), BOOT_SIZE))
    if boot[:8] != C.ARM_VECTORS:
        raise Refusal('BOOTSTRAP_INVALID', 'bootstrap does not start with the ARM vector pattern')
    t = slice(C.TAG_AT, C.TAG_AT + len(C.TAG))
    if boot[t] != official_boot[t]:
        raise Refusal('BOOTSTRAP_INVALID', 'bootstrap A/B tag at 0x%x changed: the updater would overwrite slot A'
                      % C.TAG_AT)


def _expect(cls, what, expected, found):
    if expected != found:
        raise Refusal(cls, '%s: expected MD5 %s, found %s' % (what, expected, found))


def run(patch_data, input_data, report=None):
    """Steps 1-11. patch_data: bytes/str of the patch JSON (or an already parsed Patch); input_data: the input
    container bytes. Returns Result; raises Refusal. `report` (a dict) collects section-12 values as they appear."""
    if report is None:
        report = {}
    # 1. patch
    patch = patch_data if hasattr(patch_data, 'main') else parse_patch(patch_data)
    # 2. input MD5
    in_md5 = _md5(input_data)
    if in_md5 != patch.input_md5:
        name = patch.input_file or 'the official firmware file'
        raise Refusal('INPUT_MD5', 'input MD5 %s, the patch was made for %s (MD5 %s). Download %s from Icom '
                      'and use it unchanged.' % (in_md5, name, patch.input_md5, name))
    # 3. container, descramble
    cont = C.open_container(input_data)
    input_intermediates(cont, report)
    # 4. decode
    image = decode_main(cont)
    # 5. image MD5
    main_md5 = _md5(image)
    report['main_md5'] = main_md5
    _expect('MAIN_MD5', 'decoded official main image', patch.input_main_md5, main_md5)
    # 6. main ops
    size = patch.main.image_size if patch.main.image_size is not None else len(image)
    patched = apply_ops(image, patch.main, size, 'image')
    report['patched_main_md5'] = _md5(patched)
    report['patched_main_len'] = len(patched)
    # 7.
    _expect('PATCHED_MAIN_MD5', 'patched main image', patch.output_main_md5, report['patched_main_md5'])
    # 8. bootstrap section (Compat)
    official_boot = cont.bootstrap
    boot = official_boot
    if patch.bootstrap is not None:
        b = patch.bootstrap
        _expect('BOOTSTRAP_MD5', 'official bootstrap', b.input_md5, _md5(official_boot))
        boot = apply_ops(official_boot, b, b.image_size, 'bootstrap')
        report['patched_bootstrap_md5'] = _md5(boot)
        _expect('PATCHED_BOOTSTRAP_MD5', 'patched bootstrap', b.output_md5, report['patched_bootstrap_md5'])
    # 9.
    check_bootstrap(boot, official_boot)
    # 10. compress
    room = C.SLOT_LEN - 8
    stream = lzss.encode(patched, limit=room)
    if stream is None:
        raise Refusal('SLOT_OVERFLOW', 'compressed image exceeds the main slot (%d bytes for the stream)' % room)
    report['out_packed_len'] = len(stream)
    report['out_packed_md5'] = _md5(stream)
    # 11. rebuild
    out, body, domain = C.rebuild(cont, boot, stream, len(patched))
    report.update(out_body_md5=_md5(body), out_bootstrap_md5=_md5(body[:C.BOOT_LEN]),
                  out_domain_md5=_md5(domain), out_digest=out[C.DOMAIN_END:C.DOMAIN_END + C.DIGEST_LEN].hex(),
                  out_header_md5=_md5(out[:C.HEADER_LEN]), out_trailer_md5=_md5(out[C.DOMAIN_END + C.DIGEST_LEN:]),
                  output_md5=_md5(out), output_size=len(out))
    _expect('OUTPUT_MD5', 'rebuilt container', patch.output_md5, report['output_md5'])
    return Result(out, report)


def repack(input_data, image, bootstrap=None, report=None):
    """Container for a new main image without a patch file (what a release build needs): the input checks (steps
    3-4), the bootstrap check (step 9), compression (10) and the rebuild (11). Returns Result; raises Refusal
    (CONTAINER, BOOTSTRAP_INVALID, SLOT_OVERFLOW). The caller decides what the output MD5 must be."""
    if report is None:
        report = {}
    cont = C.open_container(input_data)
    input_intermediates(cont, report)
    report['main_md5'] = _md5(decode_main(cont))
    official_boot = cont.bootstrap
    boot = official_boot if bootstrap is None else bytes(bootstrap)
    check_bootstrap(boot, official_boot)
    image = bytes(image)
    report['patched_main_md5'] = _md5(image)
    report['patched_main_len'] = len(image)
    stream = lzss.encode(image, limit=C.SLOT_LEN - 8)
    if stream is None:
        raise Refusal('SLOT_OVERFLOW', 'compressed image exceeds the main slot (%d bytes for the stream)'
                      % (C.SLOT_LEN - 8))
    report['out_packed_len'] = len(stream)
    report['out_packed_md5'] = _md5(stream)
    out, body, domain = C.rebuild(cont, boot, stream, len(image))
    report.update(out_body_md5=_md5(body), out_domain_md5=_md5(domain), output_md5=_md5(out), output_size=len(out))
    return Result(out, report)


def write_atomic(path, data):
    """Step 12 / SPEC 11.3: temp file in the same folder, fsync, rename over the output name."""
    folder = os.path.dirname(os.path.abspath(path))
    fd, tmp = tempfile.mkstemp(prefix='.bicatpatch_', suffix='.part', dir=folder)
    try:
        with os.fdopen(fd, 'wb') as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def apply_file(input_path, patch_path, output_path, report=None):
    """Steps 1-12 on files. Returns Result; raises Refusal or OSError (no output written in either case)."""
    try:
        with open(patch_path, 'rb') as f:
            pdata = f.read(MAX_READ + 1)
    except OSError as e:
        raise Refusal('BAD_PATCH', 'cannot read the patch file: %s' % e)
    patch = parse_patch(pdata)
    with open(input_path, 'rb') as f:
        idata = f.read()
    res = run(patch, idata, report)
    write_atomic(output_path, res.output)
    return res


MAX_READ = 64 << 20
