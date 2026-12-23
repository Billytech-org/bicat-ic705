# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md section 13 (conformance interface), 11 (refusals), 12 (report names).
"""Command line.

  python3 -m bicatpatch apply IN.dat PATCH.json OUT.dat [--report R.json]
  python3 -m bicatpatch verify FILE.dat [--patch PATCH.json]
  python3 -m bicatpatch info FILE.dat [--json]
  python3 -m bicatpatch make OFFICIAL.dat NEW_IMAGE.bin OUT.json [--name N] [--description D]
                              [--no-bootkey | --bootstrap BOOT.bin]   (bootstrap section, SPEC 8.4)
        make adds the frozen B-ICAT boot-key bootstrap by default (owner decision 2026-12-08; bicat/bootkey,
        docs/rewrite/bootkey/DESIGN.md): --no-bootkey for no bootstrap section, --bootstrap for another block.
        The Go command line's make does the same (tools/bicatpatch/go/bootkey.go, same JSON bytes).
  python3 -m bicatpatch extract OFFICIAL.dat MAIN.bin [--body BODY.bin]   (build input: decoded main image, clear body)

Exit status: 0 ok, 1 refused (a line "REFUSED <CLASS>" on stdout), 2 usage, 3 I/O error. Nothing but MD5s, sizes
and offsets is ever printed.
"""
import argparse
import hashlib
import json
import os
import sys

from . import container as C
from .errors import Refusal
from .makepatch import make_patch, dumps
from .patchfile import parse_patch
from .process import run, apply_file, decode_main, input_intermediates, write_atomic


def _refused(e):
    print('REFUSED %s' % e.cls)
    print('  %s' % e.message, file=sys.stderr)
    return 1


def _write_report(path, report):
    if path:
        with open(path, 'w') as f:
            json.dump(report, f, indent=1)


def cmd_apply(a):
    report = {}
    try:
        res = apply_file(a.input, a.patch, a.output, report)
    except Refusal as e:
        _write_report(a.report, report)
        return _refused(e)
    except OSError as e:
        _write_report(a.report, report)
        print('ERROR %s' % e, file=sys.stderr)
        return 3
    _write_report(a.report, report)
    print('OK %s  %d bytes  MD5 %s  (packed image %d bytes)' % (a.output, len(res.output), report['output_md5'],
                                                               report['out_packed_len']))
    return 0


def _read(path):
    with open(path, 'rb') as f:
        return f.read()


def cmd_info(a):
    data = _read(a.file)
    report = {}
    try:
        cont = C.open_container(data)
        input_intermediates(cont, report)
        report['main_md5'] = hashlib.md5(decode_main(cont)).hexdigest()
    except Refusal as e:
        report.update(in_container_size=len(data), in_container_md5=hashlib.md5(data).hexdigest())
        if a.json:
            print(json.dumps(report, indent=1))
        return _refused(e)
    if a.json:
        print(json.dumps(report, indent=1))
    else:
        for k, v in report.items():
            print('%-20s %s' % (k, v))
    return 0


def cmd_verify(a):
    """Container structure (SPEC 10.1) of an official or a patched file; with --patch, also: the file is the
    patch's input (then steps 1-11 are run without writing) or its output (then the image MD5 is checked)."""
    data = _read(a.file)
    md5 = hashlib.md5(data).hexdigest()
    try:
        cont = C.open_container(data)
        image = decode_main(cont)
        img_md5 = hashlib.md5(image).hexdigest()
        print('container OK  %d bytes  MD5 %s  P=%d U=%d  image MD5 %s'
              % (len(data), md5, cont.packed_len, cont.image_len, img_md5))
        if not a.patch:
            return 0
        patch = parse_patch(_read(a.patch))
        if md5 == patch.output_md5:
            if img_md5 != patch.output_main_md5:
                raise Refusal('PATCHED_MAIN_MD5', 'file has the output MD5 but image MD5 %s, patch says %s'
                              % (img_md5, patch.output_main_md5))
            print('this is the patch\'s output file (output.md5 and output.main_md5 match)')
            return 0
        if md5 != patch.input_md5:
            raise Refusal('INPUT_MD5', 'file MD5 %s is neither the patch\'s input (%s) nor its output (%s)'
                          % (md5, patch.input_md5, patch.output_md5))
        res = run(patch, data)
        print('patch applies: output would be %d bytes, MD5 %s' % (len(res.output), res.report['output_md5']))
        return 0
    except Refusal as e:
        return _refused(e)


def _bootkey(official):
    """The frozen B-ICAT boot-key bootstrap (bicat/bootkey/bootkey.py in the repo this package is in)."""
    import os
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(here)), 'bicat', 'bootkey'))
    try:
        import bootkey
    except ImportError:
        raise Refusal('BOOTSTRAP_INVALID', 'boot key: bicat/bootkey/bootkey.py not found next to tools/ '
                      '(make adds the boot key by default; --no-bootkey for none)')
    try:
        return bootkey.patch_bootstrap(C.open_container(official).bootstrap)
    except bootkey.BootkeyError as e:
        raise Refusal('BOOTSTRAP_INVALID', 'boot key: %s' % e)


def cmd_make(a):
    try:
        official = _read(a.official)
        boot = None
        if a.bootstrap:
            boot = _read(a.bootstrap)
        elif a.bootkey:                                   # the default
            boot = _bootkey(official)
        patch = make_patch(official, _read(a.image), name=a.name, description=a.description, bootstrap=boot,
                           input_file=os.path.basename(a.official))        # the file it was made from (was 705E140.dat)
    except Refusal as e:
        return _refused(e)
    write_atomic(a.output, dumps(patch).encode())
    print('OK %s  %d ops  output MD5 %s' % (a.output, len(patch['ops']), patch['output']['md5']))
    if 'bootstrap' in patch:
        print('   bootstrap section: %d ops  %s -> %s' % (len(patch['bootstrap']['ops']),
                                                         patch['bootstrap']['input_md5'],
                                                         patch['bootstrap']['output_md5']))
    return 0


def cmd_extract(a):
    """Write the decoded main image (and optionally the clear body) of a checked container. These are Icom's bytes:
    for local build folders only (the runtime build's binding table reads the stock image), never for a commit."""
    data = _read(a.file)
    try:
        cont = C.open_container(data)
        image = decode_main(cont)
    except Refusal as e:
        return _refused(e)
    write_atomic(a.output, image)
    if a.body:
        write_atomic(a.body, bytes(cont.body))
    print('OK %s  %d bytes  MD5 %s' % (a.output, len(image), hashlib.md5(image).hexdigest()))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog='bicatpatch', description='B-ICAT IC-705 firmware patcher')
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('apply', help='patch the official .dat')
    p.add_argument('input')
    p.add_argument('patch')
    p.add_argument('output')
    p.add_argument('--report', help='write the SPEC section-12 values here (JSON)')
    p.set_defaults(fn=cmd_apply)
    p = sub.add_parser('verify', help='check a container (and optionally a patch against it)')
    p.add_argument('file')
    p.add_argument('--patch')
    p.set_defaults(fn=cmd_verify)
    p = sub.add_parser('info', help='container values (sizes and MD5s)')
    p.add_argument('file')
    p.add_argument('--json', action='store_true')
    p.set_defaults(fn=cmd_info)
    p = sub.add_parser('make', help='make a patch JSON from the official .dat and a new main image')
    p.add_argument('official')
    p.add_argument('image')
    p.add_argument('output')
    p.add_argument('--name')
    p.add_argument('--description')
    g = p.add_mutually_exclusive_group()
    g.add_argument('--bootkey', dest='bootkey', action='store_true', default=True,
                   help='add the B-ICAT boot-key bootstrap (bicat/bootkey): the default')
    g.add_argument('--no-bootkey', dest='bootkey', action='store_false', help='no bootstrap section')
    g.add_argument('--bootstrap', help='add this 64 KiB bootstrap block as the bootstrap section (instead of the key)')
    p.set_defaults(fn=cmd_make)
    p = sub.add_parser('extract', help='write the decoded main image of a container (local build input)')
    p.add_argument('file')
    p.add_argument('output')
    p.add_argument('--body', help='also write the clear body (0x9C0000 bytes)')
    p.set_defaults(fn=cmd_extract)
    a = ap.parse_args(argv)
    try:
        return a.fn(a)
    except OSError as e:
        print('ERROR %s' % e, file=sys.stderr)
        return 3


if __name__ == '__main__':
    sys.exit(main())
