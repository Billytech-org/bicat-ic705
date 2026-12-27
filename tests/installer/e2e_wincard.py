#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The wizard's "Write to SD card" where the browser refuses file names (Chrome on Windows: .CFG), headless Chromium.

    python3 tests/installer/e2e_wincard.py (--www SITE_OUT_DIR | --url https://billytech.org)

Chromium refuses names whose extension its download_file_types list marks DANGEROUS on that system: .cfg on Windows
(a tester's report, 2026-12-26). Neither Linux nor the browser's private storage does, so the card here is a mock that
refuses them as Chromium does (TypeError "Name is not allowed."). It must stop with nothing at all made on the card and
name the zip; the zip must hold the settings files. Also: a settings file on the card that cannot be read is never
written over. e2e_site.py covers the normal write in full.
"""
import argparse, functools, http.server, io, json, os, sys, tempfile, threading, zipfile
from playwright.sync_api import sync_playwright
ap = argparse.ArgumentParser(); ap.add_argument('--www'); ap.add_argument('--url', help='a live site instead, e.g. https://billytech.org'); ap.add_argument('--shots'); a = ap.parse_args()

class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *x): pass
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=a.www or '.'))
threading.Thread(target=srv.serve_forever, daemon=True).start()
PAGE = (a.url.rstrip('/') if a.url else f'http://127.0.0.1:{srv.server_port}') + '/ham/icom/ic705/install/'
WIN = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/156 Safari/537.36'
fails = 0
def check(name, ok, detail=''):
    global fails
    fails += not ok
    print(f'{"PASS" if ok else "FAIL"}  {name}  {detail}', flush=True)

MOCK = r'''
(() => {
  window.__refuse = /\.(cfg|lnk|scf|url)$/i;
  const name = n => { if (window.__refuse && window.__refuse.test(n))
    throw new TypeError("Failed to execute 'getFileHandle' on 'FileSystemDirectoryHandle': Name is not allowed."); };
  class FH { constructor(n, t) { this.kind = 'file'; this.name = n; this.data = new TextEncoder().encode(t || ''); this.bad = false; }
    async createWritable() { const s = this; let v = new Uint8Array(0);
      return { async write(d) { v = new Uint8Array(d.buffer.slice(d.byteOffset, d.byteOffset + d.byteLength)); }, async close() { s.data = v; s.bad = false; } }; }
    async getFile() { if (this.bad) throw new DOMException('could not be read', 'NotReadableError'); return new Blob([this.data]); } }
  class DH { constructor(n) { this.kind = 'directory'; this.name = n; this.m = new Map(); }
    get(n, o, C) { if (!this.m.has(n)) { if (!(o && o.create)) throw new DOMException('not found', 'NotFoundError'); this.m.set(n, new C(n)); } return this.m.get(n); }
    async getDirectoryHandle(n, o) { return this.get(n, o, DH); }
    async getFileHandle(n, o) { name(n); return this.get(n, o, FH); }
    async *entries() { for (const e of this.m) yield e; } }
  window.__newCard = () => { window.__root = new DH('CARD'); };
  window.__put = (n, text, bad) => { const d = window.__root.get('IC-705', { create: true }, DH).get('Apps', { create: true }, DH);
    const f = new FH(n, text); f.bad = !!bad; d.m.set(n, f); };
  window.__list = () => { const o = []; const w = (d, p) => { for (const [n, h] of d.m) { o.push(p + n); if (h.kind === 'directory') w(h, p + n + '/'); } }; w(window.__root, ''); return o; };
  window.__text = n => new TextDecoder().decode(window.__root.m.get('IC-705').m.get('Apps').m.get(n).data);
  window.__newCard();
  window.showDirectoryPicker = async () => window.__root;
})();'''

def step7(pg, setup):
    pg.goto(PAGE); pg.wait_for_selector('[data-testid=steps]', timeout=30000)
    pg.set_input_files('[data-testid=loadsetup]', setup)
    pg.wait_for_function("(document.querySelector('[data-testid=loadmsg]') || {innerText: ''}).innerText.startsWith('Loaded')")
    for bk in ('bkapp', 'icomset', 'flash'): pg.click(f'[data-testid=bk-{bk}-skip]')
    for s in range(1, 8):
        pg.click('[data-testid=next]'); pg.wait_for_selector(f'[data-testid=step-{s}][aria-current=step]', timeout=10000)
def write(pg):
    pg.get_by_role('button', name='Write to SD card ...').click()
    pg.wait_for_function("/DONE|STOPPED|Cancelled/.test((document.querySelector('[data-testid=log]') || {innerText: ''}).innerText)", timeout=60000)
    return pg.inner_text('[data-testid=log]')

with sync_playwright() as p:
    b = p.chromium.launch(executable_path='/usr/bin/chromium', args=['--no-sandbox'])
    tmp = tempfile.mkdtemp(prefix='e2e_wincard_'); setup = os.path.join(tmp, 'SETUP.JSON')
    json.dump({'version': 1, 'release': 'x', 'date': '2026-12-27', 'firmware': '', 'apps': [], 'files': {'BICAT.CFG': {'mycall': 'N0TEST'}}}, open(setup, 'w'))
    errs = []
    def page(ua=None):
        pg = b.new_context(accept_downloads=True, viewport={'width': 1200, 'height': 900}, **({'user_agent': ua} if ua else {})).new_page()
        pg.on('pageerror', lambda e: errs.append(str(e))); pg.add_init_script(MOCK); step7(pg, setup); return pg

    pg = page(WIN)
    note = pg.locator('[data-testid=winzip]')
    check('Windows: step 7 says to use the zip, and that it replaces settings', note.count() == 1 and '.zip' in note.inner_text() and 'replace' in note.inner_text(),
          note.inner_text()[:200] if note.count() else 'no note')
    log = write(pg); last = log.split('\n')[-1]
    check('Windows: the write stops with nothing made on the card', pg.evaluate('window.__list()') == [] and 'DONE' not in log, str(pg.evaluate('window.__list()')[-3:]))
    check('Windows: the message names .CFG and the zip', 'BICAT.CFG' in last and 'Download as .zip' in last and 'Nothing' in last, last[:260])
    if a.shots: pg.screenshot(path=os.path.join(a.shots, 'wincard.png'), full_page=True)
    with pg.expect_download(timeout=60000) as d: pg.click('[data-testid=zip]')
    z = zipfile.ZipFile(io.BytesIO(open(d.value.path(), 'rb').read()))
    check('Windows: the zip has the settings files', z.testzip() is None and b'mycall=N0TEST' in z.read('IC-705/Apps/BICAT.CFG') and 'IC-705/Apps/SETUP.JSON' in z.namelist())
    pg.evaluate("() => { window.__newCard(); window.__put('BICAT.CFG', 'mine'); }")
    before = pg.evaluate('window.__list()'); log = write(pg)
    check('Windows: a card with settings on it is left as it was', pg.evaluate('window.__list()') == before and pg.evaluate("window.__text('BICAT.CFG')") == 'mine')

    pg = page()
    check('other systems: no Windows note', pg.locator('[data-testid=winzip]').count() == 0)
    log = write(pg)
    check('other system, names refused all the same: nothing made on the card', pg.evaluate('window.__list()') == [] and 'Download as .zip' in log)
    pg.evaluate('() => { window.__refuse = null; }')
    log = write(pg); names = pg.evaluate('window.__list()')
    check('names allowed: the card is written', log.endswith('DONE. Eject the card safely before you take it out.') and 'IC-705/Apps/BICAT.CFG' in names, f'{len(names)} entries')
    log = write(pg)
    check('names allowed, second write: settings kept', 'kept your BICAT.CFG' in log and 'DONE' in log)
    pg.evaluate("() => { window.__newCard(); window.__put('BICAT.CFG', 'mine', true); }")
    log = write(pg)
    check('a settings file that cannot be read is not written over', pg.evaluate("window.__text('BICAT.CFG')") == 'mine' and 'DONE' not in log and 'BICAT.CFG' in log.split('\n')[-1], log.split('\n')[-1][:200])
    check('no page errors', not errs, '; '.join(errs)[:300])
    b.close()
srv.shutdown()
print('e2e wincard:', 'ALL PASS' if not fails else f'{fails} FAILED')
sys.exit(1 if fails else 0)
