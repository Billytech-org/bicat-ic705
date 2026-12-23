#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: tools/mkpatch.py (our own: command line, name / description, release layout); patch made and checked by
# tools/bicatpatch (docs/rewrite/patcher/SPEC.md 8.5, BUILD.md, PIPELINE.md).
"""B-ICAT release patch (patch-JSON format of SPEC section 8) made with our own patcher. Drop-in for tools/mkpatch.py.
Only our bytes are in the patch (the runtime blob and the hook words); no Icom firmware.

usage: mkpatch_own.py RELEASE [--fw E140|J140|E141|J141] [--dat 705E140.dat] [--image build/E140_bicat_emu/bicat_main.bin]
                      [--out release/patches] [--api N] [--go auto|yes|no] [--no-bootkey]
  RELEASE  e.g. 20261128a  -> <out>/705E140_bicat_20261128a.json (--fw J140: 705J140_bicat_20261128a.json, made
           against the official 705J140.dat with an image built by make_image_own.py --fw J140; docs/J140.md)
Defaults are relative to the repo this script is in. Checks after writing:
  1. the patch applied by bicatpatch (Python) gives output.md5;
  2. the Go implementation (tools/bicatpatch/go) gives the same file, if Go is available (--go auto);
  3. if the image's folder holds 705<FW>_bicat.TESTONLY.dat (make_image_own.py), its MD5 is output.md5.
Boot key (DEFAULT ON since 2026-12-08): the patch carries the frozen B-ICAT boot-key bootstrap as its bootstrap
section (SPEC 8.4; bicat/bootkey, docs/rewrite/bootkey/DESIGN.md); its output MD5 must be bootkey.PATCHED_MD5. J140's
bootstrap is identical to E140's (docs/J140.md), so the block is the same. --no-bootkey leaves it out (tests only);
build the image with make_image_own.py --no-bootkey too, or check 3 fails.
The section is our bytes only (two loader words and the boot-key code) and is the same in every release."""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import bicatpatch as bp            # noqa: E402
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bootkey'))
import bootkey                     # noqa: E402
sys.path.insert(0, os.path.join(REPO, 'bicat', 'bind'))
import fwaddr                      # noqa: E402

BASE = 0x20005000
GO_DIRS = ['<work>/tools/go/bin']


def md5(b):
    return hashlib.md5(b).hexdigest()


def api_from_header(path):
    for line in open(path):
        if line.startswith('#define BICAT_API_VERSION'):
            return line.split()[2].rstrip('u')
    return '?'


def find_go():
    for d in GO_DIRS:
        if os.access(os.path.join(d, 'go'), os.X_OK):
            return os.path.join(d, 'go')
    return shutil.which('go')


def go_check(go, patch_path, dat, want):
    """Build the Go command line into a temp folder and apply the patch with it. Returns (ok, text)."""
    src = os.path.join(REPO, 'tools', 'bicatpatch', 'go')
    with tempfile.TemporaryDirectory(prefix='mkpatch_go_') as t:
        exe = os.path.join(t, 'bicatpatch')
        env = dict(os.environ, GOCACHE=os.environ.get('GOCACHE', os.path.join(t, 'gocache')), GOFLAGS='-mod=mod')
        r = subprocess.run([go, 'build', '-o', exe, './cmd/bicatpatch'], cwd=src, env=env, capture_output=True,
                           text=True)
        if r.returncode:
            return False, 'go build failed: ' + r.stderr[-400:]
        o = os.path.join(t, 'o.dat')
        r = subprocess.run([exe, 'apply', dat, patch_path, o], capture_output=True, text=True)
        if r.returncode or not os.path.exists(o):
            return False, (r.stdout + r.stderr)[-400:]
        got = md5(open(o, 'rb').read())
        return got == want, 'output MD5 ' + got


def main(argv=None):
    a = argparse.ArgumentParser(description='B-ICAT release patch on bicatpatch (drop-in for mkpatch.py)')
    a.add_argument('release')
    a.add_argument('--fw', default='E140', choices=fwaddr.VARIANTS, help='Icom firmware variant (docs/J140.md)')
    a.add_argument('--dat', default=None, help='official .dat (default <work>/firmware/705<FW>.dat)')
    a.add_argument('--image', default=None, help='default build/<FW>_bicat_emu/bicat_main.bin')
    a.add_argument('--out', default=os.path.join(REPO, 'release', 'patches'))
    a.add_argument('--api', default=None, help='B-ICAT API version for the title (default: from bicat/sdk/bicat.h)')
    a.add_argument('--go', default='auto', choices=['auto', 'yes', 'no'], help='cross-check with the Go build')
    a.add_argument('--bootkey', dest='bootkey', action='store_true', default=True,
                   help='add the boot-key bootstrap section (the default; kept for old command lines)')
    a.add_argument('--no-bootkey', dest='bootkey', action='store_false', help='no bootstrap section (tests only)')
    g = a.parse_args(argv)
    F = fwaddr.FIRMWARE[g.fw]
    g.dat = g.dat or F['dat']
    g.image = g.image or os.path.join(REPO, 'build', g.fw + '_bicat_emu', 'bicat_main.bin')
    if g.api is None:
        g.api = api_from_header(os.path.join(REPO, 'bicat', 'sdk', 'bicat.h'))
    raw = open(g.dat, 'rb').read()
    img = open(g.image, 'rb').read()
    try:
        boot = bootkey.patch_bootstrap(bp.open_container(raw).bootstrap) if g.bootkey else None
        cont = bp.open_container(raw)
        if cont.region != g.fw[0]:
            print('REFUSED INPUT: %s is a %s file, not %s' % (g.dat, cont.region, F['name']))
            return 1
        fwaddr.check_image(bp.decode_main(cont), g.fw)
        if img[fwaddr.TAG_AT - BASE:fwaddr.TAG_AT - BASE + 4] != F['tag']:
            print('REFUSED IMAGE: %s is not built on %s (make_image_own.py --fw %s)' % (g.image, F['name'], g.fw))
            return 1
        import re as _re                                    # 1.40 or 1.41: the runtime names the variant it was built for
        m = _re.search(rb'Application runtime added to Icom firmware\n(705[EJ]14[01])\.', img)
        if not m or m.group(1).decode() != F['name']:
            print('REFUSED IMAGE: %s holds a runtime for %s, not %s (FW=%s bicat/runtime/build.sh)'
                  % (g.image, m and m.group(1).decode(), F['name'], g.fw))
            return 1
        patch = bp.make_patch(raw, img, name='%s_bicat_%s' % (F['name'], g.release),
                              description='IC-705 %s 1.%s%s + B-ICAT runtime (API %s), release %s%s'
                              % (g.fw[0], g.fw[2:], '' if g.fw[0] == 'E' else ' (%s)' % F['region'], g.api, g.release,
                                 ', boot key' if g.bootkey else ''),
                              input_file=F['name'] + '.dat', load_address=BASE, bootstrap=boot)
    except bootkey.BootkeyError as e:
        print('REFUSED BOOTSTRAP_INVALID: boot key: %s' % e)
        return 1
    except bp.Refusal as e:
        print('REFUSED %s: %s' % (e.cls, e.message))
        return 1
    except ValueError as e:
        print('REFUSED INPUT: %s' % e)
        return 1
    if g.bootkey and patch.get('bootstrap', {}).get('output_md5') != bootkey.PATCHED_MD5:
        print('REFUSED BOOTSTRAP_INVALID: the bootstrap section does not give the frozen boot-key block %s'
              % bootkey.PATCHED_MD5)
        return 1
    os.makedirs(g.out, exist_ok=True)
    pj = os.path.join(g.out, '%s_bicat_%s.json' % (F['name'], g.release))
    text = bp.dumps(patch)
    bp.write_atomic(pj, text.encode())
    nbytes = sum(len(o['hex']) // 2 for o in patch['ops'])
    want = patch['output']['md5']
    print('%s: %d ops, %d bytes; output .dat md5 %s' % (pj, len(patch['ops']), nbytes, want))
    if 'bootstrap' in patch:
        b = patch['bootstrap']
        print('  bootstrap section (boot key): %d ops, %d bytes, %s -> %s'
              % (len(b['ops']), sum(len(o['hex']) // 2 for o in b['ops']), b['input_md5'], b['output_md5']))

    ok = True
    # 1. apply the written file (Python)
    try:
        res = bp.run(open(pj, 'rb').read(), raw)
        c1 = md5(res.output) == want
    except bp.Refusal as e:
        c1 = False
        print('  apply (Python) refused: %s' % e)
    print('bicatpatch (Python) check:', 'OK' if c1 else 'FAILED')
    ok &= c1
    # 2. Go
    go = find_go() if g.go != 'no' else None
    if go:
        c2, why = go_check(go, pj, g.dat, want)
        print('bicatpatch (Go) check:', 'OK' if c2 else 'FAILED (%s)' % why)
        ok &= c2
    elif g.go == 'yes':
        print('bicatpatch (Go) check: FAILED (no Go toolchain)')
        ok = False
    else:
        print('bicatpatch (Go) check: skipped (no Go toolchain)')
    # 3. the .dat make_image_own.py wrote next to the image
    tdat = os.path.join(os.path.dirname(os.path.abspath(g.image)), '%s_bicat.TESTONLY.dat' % F['name'])
    if os.path.exists(tdat):
        c3 = md5(open(tdat, 'rb').read()) == want
        print('image build .dat check:', 'OK' if c3 else 'FAILED (%s differs)' % tdat)
        ok &= c3
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
