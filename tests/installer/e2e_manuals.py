#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""End-to-end check of the manuals page (/ham/icom/ic705/manuals) in headless Chromium.

    python3 tests/installer/e2e_manuals.py --www SITE_OUT_DIR [--pdf-dir docs/manual]
    python3 tests/installer/e2e_manuals.py --url https://billytech.org        (after a deploy, with the owner's OK)

The page loads without script errors and lists both books with document number, release, date, pages and SHA-256 as
in ic705-manuals/manuals.json; both download links fetch a PDF whose SHA-256 is the one the page shows (and, with
--pdf-dir, the same bytes as the local build); the install page and the IC-705 overview link to the page."""
import argparse, functools, hashlib, http.server, json, os, sys, threading
from playwright.sync_api import sync_playwright

ap = argparse.ArgumentParser()
ap.add_argument('--www'); ap.add_argument('--url'); ap.add_argument('--pdf-dir')
a = ap.parse_args()
if not (a.www or a.url): sys.exit(__doc__)


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *x): pass


srv = None
if a.www:
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=a.www))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    base = f'http://127.0.0.1:{srv.server_port}'
else:
    base = a.url.rstrip('/')
fails = 0


def check(name, ok, detail=''):
    global fails
    fails += not ok
    print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}')


with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox'])
    pg = b.new_page(viewport={'width': 1100, 'height': 900})
    errs = []
    pg.on('pageerror', lambda e: errs.append(str(e)))
    man = pg.request.get(base + '/ic705-manuals/manuals.json').json()
    check('manuals.json lists the Quick Start Guide and the Operating Manual', [f['key'] for f in man['files']] == ['qs', 'om'])
    pg.goto(base + '/ham/icom/ic705/manuals/')
    pg.wait_for_selector('h1', timeout=30000)
    check('page title', 'B-ICAT manuals' in pg.inner_text('h1'), pg.inner_text('h1'))
    for f in man['files']:
        box = pg.locator(f'[data-testid=book-{f["key"]}]')
        t = box.inner_text()
        check(f'{f["key"]}: document, release, date, pages shown', all(s in t for s in (f['docno'], f['release'], f['date'], f'{f["pages"]} pages')),
              t.replace('\n', ' | ')[:200])
        shown = pg.inner_text(f'[data-testid=sha-{f["key"]}]').strip()
        check(f'{f["key"]}: SHA-256 on the page = manuals.json', shown == f['sha256'])
        href = pg.get_attribute(f'[data-testid=dl-{f["key"]}]', 'href')
        r = pg.request.get(base + href)
        body = r.body()
        check(f'{f["key"]}: {href} downloads a PDF', r.ok and body[:5] == b'%PDF-', f'HTTP {r.status}, {len(body)} bytes')
        check(f'{f["key"]}: downloaded SHA-256 = the page', hashlib.sha256(body).hexdigest() == shown)
        check(f'{f["key"]}: bytes = manuals.json', len(body) == f['bytes'])
        if a.pdf_dir:
            local = open(os.path.join(a.pdf_dir, f['file']), 'rb').read()
            check(f'{f["key"]}: same bytes as the local build', local == body)
    for page in ('/ham/icom/ic705/', '/ham/icom/ic705/install/'):
        pg.goto(base + page)
        pg.wait_for_selector('h1', timeout=30000)
        check(f'{page} links to the manuals', pg.locator('a[href="/ham/icom/ic705/manuals/"]').count() >= 1)
    check('no script errors', not errs, '; '.join(errs)[:300])
    b.close()
if srv: srv.shutdown()
print('e2e_manuals: ' + ('ALL PASS' if not fails else f'{fails} FAILED'))
sys.exit(1 if fails else 0)
