#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""End-to-end test of the browser installer in headless Chromium (Playwright).

    python3 tests/installer/e2e_browser.py --release-dir RELDIR --dat 705E140.dat [--wrong FILE ...] [--keep]

RELDIR is a bicat-release-PRJ release folder (705E140_bicat_<REL>.json + app bundle). The test builds the installer
with tools/mkinstaller.py into a temp folder (never into RELDIR), opens it over file:// and over http://, picks the
official file, waits for the page's verdict, saves the offered file through the Save button and checks that its MD5
equals output.md5 of the release patch. --wrong FILE: each must be refused with a plain message (no Save button).
Prints MD5s and sizes only; the patched file is deleted at the end. Chromium: /usr/bin/chromium (no bundled browsers).
"""
import argparse, functools, glob, hashlib, http.server, json, os, shutil, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import mkinstaller                                    # noqa: E402
from playwright.sync_api import sync_playwright      # noqa: E402

CHROMIUM = '/usr/bin/chromium'


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


def md5_file(p):
    h = hashlib.md5()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def run_page(page, url, pick, timeout_s=300):
    page.goto(url)
    page.wait_for_function('window.BicatPatch && document.getElementById("relname").textContent.length > 0')
    page.evaluate('delete document.body.dataset.result')
    page.set_input_files('#pick', pick)
    page.wait_for_function('document.body.dataset.result !== undefined', timeout=timeout_s * 1000)
    return page.evaluate('document.body.dataset.result'), page.inner_text('#verdict')


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--release-dir', required=True)
    a.add_argument('--dat', required=True)
    a.add_argument('--wrong', nargs='*', default=[])
    a.add_argument('--override', nargs=2, action='append', default=[], metavar=('PATCH', 'DAT'),
                   help='also: pick PATCH under "Use another patch file", then DAT; expect PATCH\'s output.md5')
    a.add_argument('--keep', action='store_true', help='keep the temp folder (installer copy only; the .dat is deleted)')
    g = a.parse_args()
    dmd5 = hashlib.md5(open(g.dat, 'rb').read()).hexdigest()       # the patch made for this file (1.40 / 1.41, E / J)
    patch = [p for p in sorted(glob.glob(os.path.join(g.release_dir, '705?14?_bicat_*.json')))
             if json.load(open(p))['input']['md5'] == dmd5][-1]
    want = json.load(open(patch))['output']['md5']
    tmp = tempfile.mkdtemp(prefix='bicat_e2e_')
    fails = 0
    try:
        # a private copy of the release folder (patch + bundle), with the installer inside it as in a release
        rel = os.path.join(tmp, os.path.basename(os.path.normpath(g.release_dir)))
        os.makedirs(rel)
        for f in glob.glob(os.path.join(g.release_dir, '705?14?_bicat_*.json')) + glob.glob(os.path.join(g.release_dir, 'BICAT-PRJ-apps-*.zip')):
            shutil.copy(f, rel)
        out, pjs, bundle = mkinstaller.build(rel, bootkey=False)   # the page itself; release policy: mkinstaller CLI
        print(f'installer built: {", ".join(pjs)}; bundle {bundle["file"] if bundle else None}; want output MD5 {want}')
        srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=tmp))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        urls = [('file', 'file://' + os.path.join(out, 'index.html')),
                ('http', f'http://127.0.0.1:{srv.server_address[1]}/{os.path.basename(rel)}/installer/index.html')]
        with sync_playwright() as p:
            b = p.chromium.launch(executable_path=CHROMIUM, headless=True)
            ctx = b.new_context(accept_downloads=True)
            page = ctx.new_page()
            errors = []
            page.on('pageerror', lambda e: errors.append(str(e)))
            for mode, url in urls:
                t0 = time.time()
                res, text = run_page(page, url, g.dat)
                ok = res == want
                saved_md5 = None
                if ok:
                    with page.expect_download() as dl:
                        page.click('#save')
                    d = dl.value
                    path = os.path.join(tmp, d.suggested_filename)
                    d.save_as(path)
                    saved_md5, size = md5_file(path), os.path.getsize(path)
                    os.remove(path)
                    ok = saved_md5 == want
                    print(f'[{mode}] page result {res}, saved {d.suggested_filename} {size} bytes MD5 {saved_md5} '
                          f'({time.time() - t0:.1f} s): {"PASS" if ok else "FAIL"}')
                else:
                    print(f'[{mode}] FAIL: page result {res}: {text[:300]}')
                fails += not ok
                if mode == 'http' and bundle:
                    href = page.get_attribute('#bundle', 'href')
                    with page.expect_download() as dl:
                        page.click('#bundle')
                    path = os.path.join(tmp, 'bundle.zip'); dl.value.save_as(path)
                    bok = hashlib.sha256(open(path, 'rb').read()).hexdigest() == bundle['sha256']
                    print(f'[{mode}] bundle link {href}: SHA-256 {"PASS" if bok else "FAIL"}')
                    fails += not bok
            for w in g.wrong:
                res, text = run_page(page, urls[0][1], w, 120)
                shown = page.is_visible('#done')
                ok = (res.startswith('NOMATCH') or res.startswith('REFUSED')) and not shown
                print(f'[wrong] {os.path.basename(w)}: {res}: "{" ".join(text.split())[:160]}": {"PASS" if ok else "FAIL"}')
                fails += not ok
            for opatch, odat in g.override:
                owant = json.load(open(opatch))['output']['md5']
                page.goto(urls[0][1])
                page.wait_for_function('window.BicatPatch')
                page.set_input_files('#pickpatch', opatch)
                page.wait_for_function('document.getElementById("patchinfo").textContent.length > 0')
                page.evaluate('delete document.body.dataset.result')
                page.set_input_files('#pick', odat)
                page.wait_for_function('document.body.dataset.result !== undefined', timeout=300000)
                res = page.evaluate('document.body.dataset.result')
                boot = page.is_visible('#bootnote')
                has_boot = 'bootstrap' in json.load(open(opatch))
                ok = res == owant and boot == has_boot
                print(f'[override] {os.path.basename(opatch)} on {os.path.basename(odat)}: {res}, boot-block note '
                      f'{"shown" if boot else "not shown"}: {"PASS" if ok else "FAIL"}')
                fails += not ok
            if errors:
                print('page errors:', errors); fails += 1
            b.close()
        srv.shutdown()
    finally:
        if g.keep:
            print('kept', tmp)
        else:
            shutil.rmtree(tmp)
    print('E2E:', 'PASS' if not fails else f'{fails} FAIL')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
