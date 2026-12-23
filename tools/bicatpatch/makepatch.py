# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md sections 8.1-8.4 (patch JSON members, byte ops, bootstrap section) and 8.5 (how a patch is
# made); the output MD5 comes from a full rebuild (section 9 steps 1-11, process.run).
"""Make a patch JSON from the official firmware and a new main image (the counterpart of `apply`)."""
import hashlib
import json

from . import container as C
from .process import run, decode_main

MERGE_GAP = 16


def diff_ops(original_image, new_image, load_address=C.LOAD_ADDRESS, gap=MERGE_GAP):
    """Byte ops turning `original_image` (zero-extended / cut to len(new_image)) into `new_image`: one op per run of
    differing bytes; two runs separated by fewer than `gap` equal bytes become one op."""
    n = len(new_image)
    old = bytes(original_image[:n])
    if len(old) < n:
        old += bytes(n - len(old))
    new = bytes(new_image)
    runs = []
    i = 0
    # fast skip over equal stretches in large blocks, then byte-exact edges
    BLK = 4096
    while i < n:
        if old[i:i + BLK] == new[i:i + BLK]:
            i += BLK
            continue
        end = min(i + BLK, n)
        while i < end:
            if old[i] != new[i]:
                s = i
                while i < n and old[i] != new[i]:
                    i += 1
                if runs and s - runs[-1][1] < gap:
                    runs[-1][1] = i
                else:
                    runs.append([s, i])
            else:
                i += 1
    return [{'at': '0x%x' % (load_address + s), 'hex': new[s:e].hex()} for s, e in runs]


def make_patch(original_image, new_image, *, container=None, name=None, description=None,
               input_file='705E140.dat', load_address=C.LOAD_ADDRESS, gap=MERGE_GAP, bootstrap=None):
    """Return a patch object (dict, member order as written by our release tooling).

    original_image: the official container (.dat bytes) -- the usual call -- or the decoded official main image,
    in which case `container` must hold the official .dat bytes. new_image: the new main image.
    The four MD5s of SPEC 8.1 are filled in; output.md5 comes from a full rebuild, which is also run once to check
    the patch end to end (raises Refusal if the image does not fit the main slot).
    bootstrap: a new 64 KiB bootstrap block (e.g. bicat/bootkey); adds the Compat bootstrap section of SPEC 8.4
    (ops = the differing runs, addresses = bootstrap offsets). None or the official block: no section."""
    if container is None:
        container = original_image
        cont = C.open_container(bytes(container))
        official = decode_main(cont)
    else:
        official = bytes(original_image)
    container = bytes(container)
    patch = {}
    if name is not None:
        patch['name'] = name
    if description is not None:
        patch['description'] = description
    patch['load_address'] = load_address
    patch['image_size'] = len(new_image)
    patch['input'] = {'file': input_file, 'md5': hashlib.md5(container).hexdigest(),
                      'main_md5': hashlib.md5(official).hexdigest()}
    patch['output'] = {'md5': None, 'main_md5': hashlib.md5(bytes(new_image)).hexdigest()}
    patch['ops'] = diff_ops(official, new_image, load_address, gap)
    if bootstrap is not None:
        official_boot = C.open_container(container).bootstrap
        bootstrap = bytes(bootstrap)
        if bootstrap != official_boot:
            patch['bootstrap'] = {'input_md5': hashlib.md5(official_boot).hexdigest(),
                                  'output_md5': hashlib.md5(bootstrap).hexdigest(),
                                  'ops': diff_ops(official_boot, bootstrap, 0, gap)}
    probe = json.loads(json.dumps(patch))
    probe['output']['md5'] = '0' * 32
    report = {}
    try:
        run(json.dumps(probe), container, report)
    except Exception as e:      # only OUTPUT_MD5 is expected here: the probe's output.md5 is a placeholder
        if getattr(e, 'cls', None) != 'OUTPUT_MD5':
            raise
    patch['output']['md5'] = report['output_md5']
    return patch


def dumps(patch):
    """Serialise like the release patches in release/patches/ (one-space indent, no trailing newline)."""
    return json.dumps(patch, indent=1)
