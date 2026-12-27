#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Put a release of the own-code line on billytech.org: the in-browser patcher and SD-card builder data, after the
pre-build boot-loop gate (owner 2026-12-18; docs/SITE_INSTALLER.md).

    tools/mksite_ic705.py RELEASE_DIR [--site DIR] [--gate [--gate-regions EJ]] [--no-hold] [--hold-fw LIST]
                          [--keep-previous N] [--keep-work]

RELEASE_DIR: a folder of tools/mkrelease_prj.py (repos-prj/bicat-release-PRJ/releases/PRJ-YYYYMMDD).

For every firmware choice the site offers, per variant (705E140, 705J140, 705E141, 705J141) whose official file is on
this machine:
  bicat       the release patch (B-ICAT runtime + the frozen boot-key boot block)
  factorykey  Icom's main program (1.40 or 1.41) unchanged + the frozen boot-key boot block (made here with bicatpatch make;
              no main-image op, so the patch holds only the 567 boot-key bytes, which are ours)
the file is built from the official .dat (read in place) into a work folder outside the repo, then:
  1. flash check: installer/bootcheck.js under node, the same code the page runs in the browser (F1-F7, K1);
  2. RAM check: tools/gate_randomram.sh, the release's card, 3 random RAM fills + 0xFF (bicat only; factorykey runs
     Icom's own main program, unchanged). Only with --gate (about 10 minutes per fill); results are kept in
     release/site_gates.json (MD5s and pass/fail only) so a later run reuses them.
A choice without a passing record is listed on the page but not offered. The built files are deleted; nothing
derived from Icom's firmware leaves the work folder (<work>/emufarm/site_gate/<REL>-*/, one per run).

Writes, in the site (default <site>):
  public/ic705-release/current.json            {"release": REL} (the page reads only this to find the release)
  public/ic705-release/releases.json           {"current": REL, "made": ..., "previous": [{"release", "made", "hold"}]}:
                                               the kept previous releases, newest first (the page offers them as a
                                               secondary "previous release" choice)
  public/ic705-release/REL/release.json        firmware choices, gate records, the app catalogue, card defaults
  public/ic705-release/REL/settings.json       the settings schema (tools/cfgschema.py) the setup wizard runs on;
                                               release.json names it with its SHA-256 (settings: {href, sha256})
  public/ic705-release/REL/patches/*.json      the patches (bicat from the release, factorykey made here)
  public/ic705-release/REL/apps/...            the card files, one by one (the SD-card builder picks from them)
  public/ic705-release/REL/{bicatpatch,bootcheck,patch-worker}.js
The newest --keep-previous (default 1) other release folders under public/ic705-release are kept for rollback, by
release name (PRJ-YYYYMMDD[b...] sorts by date; "made" is local time of whichever machine ran this); older ones, and folders that are not a release, are removed. The release is written into
a staging folder and moved into place only when everything passed, so a run that stops leaves the live folders as
they were. Every text file is scanned for private strings.
--no-hold drops the release-wide HOLD; --hold-fw holds single firmware choices (a variant such as E141, which holds
both of its choices, or a choice id such as bicat-J141): they are listed, and need the hold tick on the page. Nothing
is held per choice unless named.
"""
import argparse, datetime, hashlib, json, os, re, shutil, subprocess, sys, tempfile, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cfgschema, cfgwrite                           # noqa: E402  (the wizard's schema and writer)
import publish_scan                                  # noqa: E402  (the owner's private list)

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATS = {fw: f'<work>/firmware/705{fw}.dat' for fw in ('E140', 'J140', 'E141', 'J141')}   # 1.41: docs/F141.md
WORK = '<work>/emufarm/site_gate'
GATES = os.path.join(REPO, 'release', 'site_gates.json')
KEY_BOOT_MD5 = '6057284ea9d7959f78a21f358e1a6db5'   # MD5 of our boot-key block (bicat/bootkey PATCHED_MD5), not a secret  gitleaks:allow
# Never on the site. Generic only: the private words are in the private deny list (publish_scan.DENY_FILE) and the
# owner's private list (publish_scan.PRIVATE_FILE), both loaded by main(); addresses are caught by IPV4.
PRIVATE = [b'/workspace']
IPV4 = re.compile(rb'(?<![\d.])(?:\d{1,3}\.){3}\d{1,3}(?![\d.])')
IP_OK = {b'127.0.0.1', b'0.0.0.0', b'255.255.255.255'}
LICENCE_NAME = 'B-ICAT Personal-Use Licence 1.0'     # supersedes PolyForm Noncommercial 1.0.0 (owner, 2026-12-22)

# The card catalogue. Every file of the release's MANIFEST must be named here (a new app needs a line), so nothing
# reaches the site by accident. (key, title, group, files, app page slug, ticked by default, standard = always on)
APPS = [
    ('launch', 'HOMEBREW launcher', 'standard', ['LAUNCH.APP', 'B-ICAT.BIC', 'STATUS.BIC', 'ABOUT.BIC', 'LOGS/README.TXT'], None, True, True),
    ('backup', 'BACKUP', 'standard', ['BACKUP.APP'], None, True, True),
    ('ft8', 'FT8', 'weak', ['FT8.APP', 'FT8.BIC'], 'ft8', True, False),
    ('ft4', 'FT4', 'weak', ['FT4.APP', 'FT4.BIC'], 'ft4', True, False),
    ('wspr', 'WSPR', 'weak', ['WSPR.APP', 'WSPR.BIC'], 'wspr', True, False),
    ('q65', 'Q65', 'weak', ['Q65.APP', 'Q65.BIC'], 'q65', False, False),
    ('jt4', 'JT4', 'weak', ['JT4.APP', 'JT4.BIC'], 'jt4', False, False),
    ('pi4', 'PI4', 'weak', ['PI4.APP', 'PI4.BIC'], 'pi4', False, False),
    # 2026-12-25 (work/jtk, G4): JT65 / JT9 decoder apps (own code); not ticked by default; JT65.CFG / JT9.CFG are the wizard's
    ('jt65', 'JT65', 'weak', ['JT65.APP', 'JT65.BIC'], 'jt65', False, False),
    ('jt9', 'JT9', 'weak', ['JT9.APP', 'JT9.BIC'], 'jt9', False, False),
    ('js8', 'JS8', 'weak', ['JS8.APP', 'JS8.BIC'], 'js8', True, False),
    ('scope3d', 'SCOPE3D 3D scope', 'weak', ['SCOPE3D.APP', 'SCOPE3D.BIC'], None, False, False),
    ('bbit2', 'B-BIT 2', 'keyboard', ['BBIT2.APP', 'BBIT2.BIC'], 'bbit', True, False),
    ('cwdx', 'CWDX', 'keyboard', ['CWDX.APP', 'CWDX.BIC', 'CWDXSET.APP', 'CWNN.BIN'], 'cwdx', True, False),
    ('hell', 'HELL', 'keyboard', ['HELL.APP', 'HELL.BIC'], 'hell', False, False),
    ('mail', 'MAIL (packet mailbox, Winlink)', 'keyboard', ['MAIL.APP', 'MAIL.BIC'], 'mail', False, False),
    ('sstv', 'SSTV', 'pictures', ['SSTV.APP', 'SSTV.BIC'], 'sstv', True, False),
    ('sstvcards', 'SSTV picture cards (5 x 240 KB)', 'pictures', ['SSTV1.BMP', 'SSTV2.BMP', 'SSTV3.BMP', 'SSTV4.BMP', 'SSTV5.BMP'], None, True, False),
    ('wefax', 'WEFAX', 'pictures', ['WEFAX.APP', 'WEFAX.BIC'], 'wefax', True, False),
    ('navtex', 'NAVTEX', 'receive', ['NAVTEX.APP', 'NAVTEX.BIC'], 'navtex', True, False),
    ('pocsag', 'POCSAG', 'receive', ['POCSAG.APP', 'POCSAG.BIC'], 'pocsag', False, False),
    ('acars', 'ACARS', 'receive', ['ACARS.APP', 'ACARS.BIC'], 'acars', False, False),
    ('freedv', 'FreeDV', 'voice', ['FREEDV.APP'], 'freedv', False, False),
    # FRANKEN-Verter 2 (owner 2026-12-18): VOXIMBE.MOD = IMBE + Codec 2, transmit behind tx=1. AMBE+2 voice only with a
    # decoder module the user brings (owner 2026-12-25): no AMBE2RX.MOD is ever in this list (private_vocoder STOPs)
    ('franken', 'FRANKEN-Verter', 'voice', ['FRANKEN.APP', 'FRANKEN.BIC', 'VOXIMBE.MOD', 'FRNK.CFG', 'FRANKLOG.BIC', 'FRNK.BIC', 'FRNKCC.BIN',
                                            'DMR.BIC', 'P25.BIC', 'NXDN.BIC', 'YSF.BIC', 'M17.BIC', 'DSTAR.BIC'], 'franken', False, False),
    ('sysmon', 'SYSMON', 'tools', ['SYSMON.APP', 'SYSMON.BIC'], 'sysmon', True, False),
    ('nixie', 'NIXIE clock', 'tools', ['NIXIE.APP', 'NIXIE.BIC', 'NIXWORLD.BIC', 'NIXTZ.BIN'], 'nixie', True, False),
    # 2026-12-24 (work/f8-dtmfpota): not ticked by default - DTMF is clear text on the air (the page and the manual say
    # so); POTA needs the full screen (t2exec=1). DTMF.CFG is the wizard's (cfgschema), DTMF.TXT the starter code list.
    ('dtmf', 'DTMF automation', 'tools', ['DTMF.APP', 'DTMF.BIC', 'DTMF.TXT'], 'dtmf', False, False),
    ('pota', 'POTA/SOTA log', 'tools', ['POTA.APP', 'POTA.BIC'], 'pota', False, False),
    # 2026-12-25 (work/w1log): full screen (t2exec=1); CONTEST.CFG / DXCLUS.CFG are the wizard's (cfgschema)
    ('contest', 'CONTEST log', 'tools', ['CONTEST.APP', 'CONTEST.BIC'], 'contest', False, False),
    ('dxclus', 'DX cluster', 'tools', ['DXCLUS.APP', 'DXCLUS.BIC'], 'dxclus', False, False),
    # 2026-12-25 (work/bfgap, G45): weather over plain HTTP; not ticked by default, and off until turned on in the app
    # (WX.CFG on=0: the wizard's, cfgschema). Open-Meteo credit in CREDITS.
    ('wx', 'WX weather + propagation', 'tools', ['WX.APP', 'WX.BIC'], 'wx', False, False),
    # 2026-12-25 (work/bfgap, G56): EiBi broadcast list; SWLIST.BIN is made by tools/mkswlist.py (not shipped by the site)
    ('swlist', 'SWLIST broadcast list', 'receive', ['SWLIST.APP', 'SWLIST.BIC'], 'swlist', False, False),   # PROP map: NIXIE's NIXWORLD.BIC (NIXIE is ticked by default)
    # 2026-12-25 (work/hotspot): M17 reflector listener over Wi-Fi, never RF; needs a runtime with API 34 (release RA).
    # Not ticked by default (it needs the reflector's address); HOTSPOT.CFG is the wizard's (cfgschema).
    ('hotspot', 'HOTSPOT (M17 reflector, listen)', 'voice', ['HOTSPOT.APP', 'HOTSPOT.BIC'], 'hotspot', False, False),
    # 2026-12-25 (work/billyspot): BillySpot, the multi-mode hotspot and bridge; needs API 34 (release RA). Not ticked by
    # default (it needs a network address); BILLYSPT.CFG / BILLYSPT.KEY are the wizard's (cfgschema): 705 only by default.
    ('billyspot', 'BillySpot (DMR / YSF / P25 / NXDN / M17 hotspot)', 'voice', ['BILLYSPT.APP', 'BILLYSPT.BIC'], 'billyspot', False, False),
    # 2026-12-25 (work/w1rx, wave 1 receive apps): not ticked by default. SAT ships no element sets (TLE.TXT is the
    # user's: CelesTrak); SCOUT and SAT tune the receiver (tune capability); MORSE is speaker only.
    ('sat', 'SAT passes', 'receive', ['SAT.APP', 'SAT.BIC'], 'sat', False, False),
    ('fox', 'FOX hunting', 'receive', ['FOX.APP', 'FOX.BIC'], 'fox', False, False),
    ('scout', 'SCOUT band watch', 'weak', ['SCOUT.APP', 'SCOUT.BIC'], 'scout', False, False),
    ('morse', 'MORSE trainer', 'tools', ['MORSE.APP', 'MORSE.BIC'], 'morse', False, False),
]
# Apps from outside the own-code release (owner 2026-12-18: "include the BillyBEAST as an option"). Built here from
# main's committed tree (git archive HEAD, never uncommitted work) with their own licence shown on the page.
# BillyBEAST: own code, MIT (not in the PRJ line, built here from main's HEAD); since 2026-12-18 on the own app glue
# (apps/common/app_api.h, app_start.S, app.ld, tools/mkapp_own.py): nothing of the ICAP SDK.
# Map packs are not on the site (hundreds of MB per region, and the owner's packs show his home area).
EXTRA_APPS = [
    ('beast', 'BillyBEAST', 'aprs', ['BEAST.APP', 'NAV.OVL', 'BFONT.PAK', 'BFONTL.PAK', 'BFONT.TXT', 'BEAST.BIC', 'BEAST.CFG', 'BEASTDEV.TXT', 'SYMBILLY.PAK', 'SYMAPRS.PAK', 'SYMAPRS.TXT'],
     'beast', False, False),
]
EXTRA_ROLES = {
    'BEAST.APP': 'BillyBEAST: APRS 1200 Bd decoder, stations, messages, beacons, map and navigation (full screen: needs t2exec=1). '
                 'Map packs are not included.',
    'BEAST.BIC': 'launcher icon (64 x 40)', 'BEAST.CFG': 'BillyBEAST settings (starter; your call comes from BICAT.CFG)',
    'BEASTDEV.TXT': 'APRS device names: aprs-deviceid by OH7LZB / aprs.fi, CC BY-SA 2.0',
    'SYMBILLY.PAK': 'map symbols, BillyBEAST set', 'SYMAPRS.PAK': 'map symbols, aprs.fi set by OH7LZB (licences in SYMAPRS.TXT)',
    'SYMAPRS.TXT': 'aprs.fi symbol set: source and licences',
    'NAV.OVL': 'BillyBEAST-NAV route planner, place search and the screen layout, loaded by BEAST.APP at start',
    'BFONT.PAK': 'screen fonts and icons (Atkinson Hyperlegible, SIL OFL 1.1)', 'BFONTL.PAK': 'large text fonts (fontsize=2)',
    'BFONT.TXT': 'the fonts\' licence (SIL Open Font License 1.1) and copyright',
}
LICENCE = {'beast': 'MIT'}
CREDITS = {'wx': [['Weather data by Open-Meteo.com, CC BY 4.0 (free API for non-commercial use; WX.CFG url= for a paid plan)', 'https://open-meteo.com/'],
                  ['Solar numbers: NOAA Space Weather Prediction Center, wwv.txt (US Government work, public domain)', 'https://www.swpc.noaa.gov/'],
                  ['World map NIXWORLD.BIC: Natural Earth 1:110m (public domain)', 'https://www.naturalearthdata.com/']],
           'swlist': [['Broadcast schedule: EiBi (Eike Bierwirth), free to download, use, copy and distribute', 'http://www.eibispace.de/']],
           'beast': [
    ['aprs.fi APRS symbol set by Heikki Hannikainen OH7LZB (SYMAPRS.PAK; sources and terms in SYMAPRS.TXT)', 'https://github.com/hessu/aprs-symbols'],
    ['APRS device identification list by OH7LZB / aprs.fi, CC BY-SA 2.0 (BEASTDEV.TXT)', 'https://github.com/aprsorg/aprs-deviceid'],
    ['Atkinson Hyperlegible by the Braille Institute of America, SIL Open Font License 1.1 (BFONT.PAK, BFONTL.PAK; licence in BFONT.TXT)', 'https://github.com/googlefonts/atkinson-hyperlegible']]}
# apps that need BICAT.CFG t2exec=1 (module region) for the part named; the page warns when one is ticked and t2exec is off
NEEDS_T2 = {'jt65': 'its decoder heap: without it JT65 only says "needs t2exec=1"', 'jt9': 'its decoder heap: without it JT9 only says "needs t2exec=1"',
            'franken': 'voice (VOXIMBE.MOD)', 'scope3d': 'its decoder heap: without it SCOPE3D only says "needs t2exec=1"', 'beast': 'its full screen: without it BillyBEAST does not open',
            'pota': 'its full screen: without it POTA does not open',
            'contest': 'its full screen: without it CONTEST does not open', 'dxclus': 'its full screen: without it DXCLUS does not open',
            'wx': 'its full screen: without it WX does not open', 'swlist': 'its full screen: without it SWLIST does not open',
            'fox': 'its full view (without it FOX runs on the half panel)', 'scout': 'its FT8 decoder heap (without it activity only)',
            'morse': 'its full screen: without it MORSE does not open', 'sat': 'its full view (without it SAT runs on the half panel)'}
APRSFI = '<work>/research_thirdparty/aprs_symbols/hessu'
TC = '<work>/tools/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin'


def build_beast(work):
    """BEAST.APP and its card files from HEAD (apps/beast/build.sh), BEAST.CFG from tools/cfgwrite.py (beast_cfg)."""
    src = os.path.join(work, 'beast_src'); os.makedirs(src)
    paths = ['apps/beast', 'apps/common/inflate.h', 'apps/common/app_api.h', 'apps/common/app_start.S', 'apps/common/app.ld',
             'bicat/sdk', 'bicat/gfx', 'tools/mkapp_own.py', 'art/radio/BEAST.BIC']
    if subprocess.run(['git', 'cat-file', '-e', 'HEAD:art/masters/aprs_symbols'], cwd=REPO).returncode == 0:
        paths.append('art/masters/aprs_symbols')
    tar = subprocess.run(['git', 'archive', 'HEAD', *paths], cwd=REPO, capture_output=True)
    if tar.returncode: sys.exit('git archive for BillyBEAST failed: ' + tar.stderr.decode()[-300:])
    subprocess.run(['tar', '-x', '-C', src], input=tar.stdout, check=True)
    for dp, _dn, fn in os.walk(os.path.join(src, 'apps', 'beast')):         # fail closed: no third-party app glue
        for f in fn:
            if f.endswith(('.c', '.h', '.sh', '.S', '.py', '.ld')) and re.search(
                    r'icap-sdk|ICAP_SDK|icap_start|mkapp\.py|#include\s*"icap\.h"', open(os.path.join(dp, f), errors='replace').read()):
                sys.exit(f'BillyBEAST source {f} still refers to the ICAP SDK')
    r = subprocess.run(['sh', 'apps/beast/build.sh'], cwd=src, capture_output=True, text=True,
                       env=dict({k: v for k, v in os.environ.items() if k != 'ICAP_SDK'}, ARM_TC=TC, APRSFI=APRSFI))
    if r.returncode: sys.exit('BillyBEAST build failed:\n' + (r.stdout + r.stderr)[-1500:])
    b = os.path.join(src, 'apps', 'beast')
    out = {f: open(os.path.join(b, f), 'rb').read() for f in ('BEAST.APP', 'NAV.OVL', 'BFONT.PAK', 'BFONTL.PAK', 'BFONT.TXT', 'BEASTDEV.TXT', 'SYMBILLY.PAK', 'SYMAPRS.PAK', 'SYMAPRS.TXT')}
    out['BEAST.BIC'] = open(os.path.join(src, 'art', 'radio', 'BEAST.BIC'), 'rb').read()
    out['BEAST.CFG'] = beast_cfg()
    committed = subprocess.run(['git', 'show', 'HEAD:apps/beast/BEAST.APP'], cwd=REPO, capture_output=True).stdout
    say(f'BillyBEAST built from HEAD: BEAST.APP {len(out["BEAST.APP"])} bytes '
        f'({"same as" if committed == out["BEAST.APP"] else "differs from"} the committed BEAST.APP)')
    return out


def beast_cfg():
    """BEAST.CFG of the card catalogue: every key at the wizard's start value (the wizard writes the user's own)"""
    return cfgwrite.render({'version': 1, 'release': 'site', 'date': datetime.date.today().isoformat(), 'firmware': 'E140',
                            'apps': ['beast'], 'files': {}}, 'BEAST.CFG')


REQUIRES = {'sstvcards': ['sstv']}
# shared files: on the card when any of these apps is
SHARED = {'AUTOSET.APP': (['ft8', 'ft4', 'q65', 'jt4', 'js8', 'jt65', 'jt9'], 'autoseq'), 'TXMEM.TXT': (['hell', 'sstv', 'bbit2'], None)}
GENERATED = {'BICAT.CFG'}            # written by the page from the release's template and the user's choices
USER_FILES = list(cfgschema.FILES) + ['TXMEM.TXT']   # every file the wizard writes: kept if already on the card (.NEW beside it)
GROUPS = [('standard', 'Standard (always on the card)'), ('weak', 'Weak-signal and QSO modes'),
          ('keyboard', 'Keyboard modes'), ('pictures', 'Pictures'), ('receive', 'Receive only'),
          ('voice', 'Digital voice'), ('aprs', 'APRS, maps and navigation'), ('tools', 'Tools')]


def settings_file():
    """settings.json: the schema for the wizard, the same bytes as tools/cfgschema.py --json"""
    bad = cfgschema.self_check()
    if bad: sys.exit('schema problems:\n  ' + '\n  '.join(bad))
    return (json.dumps(cfgschema.as_json(), indent=1, ensure_ascii=False) + '\n').encode('utf-8')


INDEX = 'releases.json'


def parse_hold_fw(s):
    """--hold-fw 'E141,bicat-J141' -> {'E141', 'bicat-J141'}; '' -> nothing held. An unknown name stops the run."""
    known = set(DATS) | {f'{k}-{fw}' for k in ('bicat', 'factorykey') for fw in DATS}
    held = set()
    for x in (s or '').split(','):
        x = x.strip()
        if not x: continue
        if '-' in x: k, _, v = x.partition('-'); x = f'{k.lower()}-{v.upper()}'
        else: x = x.upper()
        if x not in known: sys.exit(f'--hold-fw: unknown firmware {x!r} (a variant {", ".join(sorted(DATS))}, or a choice such as bicat-E141)')
        held.add(x)
    return held


def is_held(choice_id, fw, held):
    """a choice is held when its variant or its own id is in --hold-fw"""
    return fw in held or choice_id in held


def keep_releases(base, rel, keep):
    """Keep the `keep` newest release folders under base other than rel (by name: PRJ-YYYYMMDD[b...]; "made" is not
    used to order, its time zone is whichever machine ran mksite);
    remove the older ones and every folder that is not a release (no release.json naming that folder). rel is never
    touched. Returns the kept ones newest first: [{'release', 'made', 'hold'}]."""
    olds = []
    for d in sorted(os.listdir(base)):
        p = os.path.join(base, d)
        if d == rel or not os.path.isdir(p): continue
        try: doc = json.load(open(os.path.join(p, 'release.json')))
        except (OSError, ValueError): doc = None
        if not isinstance(doc, dict) or doc.get('release') != d:
            shutil.rmtree(p); say(f'removed {d}: not a release folder'); continue
        olds.append((d, str(doc.get('made', '')), bool(doc.get('hold'))))
    olds.sort(reverse=True)
    kept = []
    for i, (d, made, hold) in enumerate(olds):
        if i < max(0, keep): kept.append({'release': d, 'made': made, 'hold': hold}); say(f'kept previous release {d} ({made})')
        else: shutil.rmtree(os.path.join(base, d)); say(f'removed older release {d}')
    return kept


def write_index(base, rel, made, kept):
    """releases.json: the current release and the kept previous ones (current.json stays the page's pointer)"""
    p = os.path.join(base, INDEX)
    json.dump({'current': rel, 'made': made, 'previous': kept}, open(p, 'w'), indent=1)
    return p


def say(*a): print(*a, flush=True)
def sha256(b): return hashlib.sha256(b).hexdigest()
def md5f(p):
    h = hashlib.md5()
    with open(p, 'rb') as f:
        for c in iter(lambda: f.read(1 << 20), b''): h.update(c)
    return h.hexdigest()


def manifest(rel_dir):
    rows = {}
    for line in open(os.path.join(rel_dir, 'MANIFEST.TXT'), encoding='utf-8'):
        m = re.match(r'^(\S+)\s+(\d+)\s+([0-9a-f]{8})\s+(.*)$', line.rstrip())
        if m: rows[m.group(1)] = {'size': int(m.group(2)), 'role': m.group(4)}
    return rows


def input_file(fw, pdoc):
    """the official file a choice of variant fw is made from: 705<fw>.dat; a patch that names another stops the run"""
    want, said = f'705{fw}.dat', (pdoc.get('input') or {}).get('file')
    if said not in (None, want): sys.exit(f'{fw}: the patch names {said} as its input, want {want}')
    return want


def bicatpatch(*args):
    r = subprocess.run([sys.executable, '-m', 'bicatpatch', *args], cwd=os.path.join(REPO, 'tools'),
                       capture_output=True, text=True)
    if r.returncode: sys.exit(f'bicatpatch {args[0]} failed: {r.stdout.strip()} {r.stderr.strip()}')
    return r.stdout


def node_check(dat, out, patch_path, gate, kind):
    js = r'''
const fs = require('fs'), bp = require(process.argv[1] + '/bicatpatch.js'), bc = require(process.argv[1] + '/bootcheck.js');
const input = new Uint8Array(fs.readFileSync(process.argv[2])), output = new Uint8Array(fs.readFileSync(process.argv[3]));
const patch = bp.parsePatch(new Uint8Array(fs.readFileSync(process.argv[4])));
const gate = process.argv[5] === 'null' ? null : JSON.parse(process.argv[5]);
console.log(JSON.stringify(bc.check(bp, {input, output, patch, gate, kind: process.argv[6]})));'''
    r = subprocess.run(['node', '-e', js, os.path.join(REPO, 'installer'), dat, out, patch_path,
                        json.dumps(gate) if gate else 'null', kind], capture_output=True, text=True)
    if r.returncode: sys.exit('bootcheck.js failed: ' + r.stderr)
    return json.loads(r.stdout)


def run_gate(dat, card, app):
    say(f'  random-RAM gate on {os.path.basename(dat)}, apps SYSMON + {app} (about 40 minutes) ...')
    p = subprocess.run(['bash', os.path.join(REPO, 'tools', 'gate_randomram.sh'), dat, '--card', card, '--app', app],
                       capture_output=True, text=True)
    log = p.stdout + p.stderr
    m = re.search(r'RANDOM-RAM GATE (PASSED|FAILED): (.*)', log)
    if not m:
        say(log[-2000:]); sys.exit('gate gave no result line (setup error?)')
    runs = [{'fill': f.split()[0], 'pass': f.split()[1] == 'pass'} for f in m.group(2).split(', ')]
    say('  ' + m.group(0))
    return {'result': m.group(1), 'runs': runs, 'tool': 'tools/gate_randomram.sh'}


def vocoder_stop(files):
    """STOP when a card file {name: bytes} is the owner's private AMBE+2 module or carries mbelib
    (publish_scan.private_vocoder). FRANKEN.APP names AMBE2RX.MOD for its bring-your-own slot: that passes."""
    for n, d in sorted(files.items()):
        why = publish_scan.private_vocoder(n, d)
        if why: sys.exit(f'STOP: {n}: {"; ".join(why)} (the private AMBE+2 module is never on the site)')


def scan_private(path, private, deny=()):
    """STOP on a built-in private string, an IPv4 address (not loopback / any / broadcast), an item of the owner's
    private list or an entry of the private deny list [(regex, label)] (both named by number, never printed)"""
    data = open(path, 'rb').read()
    for i, s in enumerate(PRIVATE):
        if s in data: sys.exit(f'STOP: private string #{i + 1} of the built-in list in {path}')
    for m in IPV4.finditer(data):
        if m.group(0) not in IP_OK and all(int(x) <= 255 for x in m.group(0).split(b'.')):
            sys.exit(f'STOP: IPv4 address {m.group(0).decode()} in {path}')
    text = data.decode('utf-8', 'replace')
    for i, rx in enumerate(private):
        if rx.search(text): sys.exit(f'STOP: private item #{i + 1} in {path}')
    for i, (rx, _) in enumerate(deny):
        if rx.search(text): sys.exit(f'STOP: private deny #{i + 1} in {path}')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('release_dir')
    ap.add_argument('--site', default='<site>')
    ap.add_argument('--gate', action='store_true', help='run the random-RAM emulator gate where no record exists')
    ap.add_argument('--gate-regions', default='EJ', help='regions the gate may run for (J140 boots slowly in the farm)')
    ap.add_argument('--gate-fw', default='E140,J140,E141,J141', help='variants the gate may run for (comma list)')
    ap.add_argument('--no-hold', action='store_true', help='drop the HOLD notice (only after a release ran on a real radio)')
    ap.add_argument('--hold-fw', default='', help='hold these firmware choices only: variants (E141) or choice ids '
                    '(bicat-J141), comma list; default none')
    ap.add_argument('--keep-previous', type=int, default=1, help='previous release folders kept for rollback (default 1)')
    ap.add_argument('--keep-work', action='store_true')
    a = ap.parse_args()
    held = parse_hold_fw(a.hold_fw)
    private = publish_scan.load_private()
    if private is None: sys.exit(f"refused: {publish_scan.PRIVATE_FILE} missing (the owner's private list)")
    deny = publish_scan.load_deny()
    if deny is None:
        say(f'private deny list not found ({publish_scan.DENY_FILE}): generic rules only'); deny = []
    rd = os.path.abspath(a.release_dir); rel = os.path.basename(rd.rstrip('/'))
    man = manifest(rd)
    zips = [f for f in os.listdir(rd) if f.startswith('BICAT-PRJ-apps-') and f.endswith('.zip')]
    if len(zips) != 1: sys.exit('release folder needs exactly one BICAT-PRJ-apps-*.zip')

    # --- catalogue: every manifest file must be named
    named = {f for k in APPS for f in k[3]} | set(SHARED) | GENERATED
    missing = sorted(set(man) - named); extra = sorted(named - set(man))
    if missing: sys.exit(f'files in the release but not in the catalogue (add them to APPS): {missing}')
    if extra: sys.exit(f'catalogue names files the release does not have: {extra}')

    os.makedirs(WORK, exist_ok=True)   # one work folder per run: a gate of another run may still read its card
    work = tempfile.mkdtemp(prefix=rel + '-', dir=WORK)
    card = os.path.join(work, 'card')
    with zipfile.ZipFile(os.path.join(rd, zips[0])) as z:
        z.extractall(card)
        cfiles = {n[len('IC-705/Apps/'):]: z.read(n) for n in z.namelist() if not n.endswith('/')}
    for n, d in cfiles.items():
        if n in man and man[n]['size'] != len(d): sys.exit(f'{n}: zip size {len(d)} != MANIFEST {man[n]["size"]}')
    vocoder_stop(cfiles)                              # the owner's private AMBE+2 module never reaches the site
    for n, d in build_beast(work).items():            # outside the release: own licence, not in its MANIFEST
        if n in cfiles: sys.exit(f'{n}: in the release and in EXTRA_APPS')
        cfiles[n] = d; man[n] = {'size': len(d), 'role': EXTRA_ROLES[n]}

    gates = json.load(open(GATES)) if os.path.exists(GATES) else {}
    base = os.path.join(a.site, 'public', 'ic705-release')
    final_rel = os.path.join(base, rel)
    site_rel = os.path.join(base, f'.{rel}.staging')   # moved to final_rel at the end; a stop leaves the live folders
    shutil.rmtree(site_rel, ignore_errors=True); os.makedirs(os.path.join(site_rel, 'patches'))

    firmware = []
    for pf in sorted(f for f in os.listdir(rd) if re.match(r'705[EJ]14[01]_bicat_.*\.json$', f)):
        fw, region = pf[3:7], pf[3]                   # 'E141', 'E'
        ver = '1.' + fw[2:]
        pj = json.load(open(os.path.join(rd, pf)))
        if (pj.get('bootstrap') or {}).get('output_md5') != KEY_BOOT_MD5: sys.exit(f'{pf}: no frozen boot-key section')
        dat = DATS[fw]
        if not os.path.exists(dat) or md5f(dat) != pj['input']['md5']:
            say(f'{pf}: official file not on this machine ({dat}): {fw} left out'); continue
        # factory + boot key: Icom's main program, our boot-key block (bicatpatch make: no main op, bootstrap section)
        fk_name = f'705{fw}_factorykey_{rel}.json'
        main_bin = os.path.join(work, f'main_{fw}.bin')
        bicatpatch('extract', dat, main_bin)
        bicatpatch('make', dat, main_bin, os.path.join(work, fk_name), '--name', fk_name[:-5], '--description',
                   f'Icom 705{fw} {ver} main program unchanged + the frozen B-ICAT boot-key boot block ({rel})')
        os.remove(main_bin)
        fk = json.load(open(os.path.join(work, fk_name)))
        if fk['ops'] or fk['bootstrap']['output_md5'] != KEY_BOOT_MD5 or fk['output']['main_md5'] != fk['input']['main_md5']:
            sys.exit(f'{fk_name}: not a boot-key-only patch')
        shutil.copy(os.path.join(rd, pf), os.path.join(site_rel, 'patches', pf))
        shutil.copy(os.path.join(work, fk_name), os.path.join(site_rel, 'patches', fk_name))
        for kind, name, pdoc in (('bicat', pf, pj), ('factorykey', fk_name, fk)):
            ppath = os.path.join(site_rel, 'patches', name)
            out = os.path.join(work, f'out_{kind}_{fw}.dat')
            say(f'{name}: build')
            bicatpatch('apply', dat, ppath, out)
            om = md5f(out)
            osha = sha256(open(out, 'rb').read())
            if om != pdoc['output']['md5']: sys.exit(f'{name}: output {om} != patch {pdoc["output"]["md5"]}')
            gate = None
            if kind == 'bicat':
                gate = gates.get(om)
                if (not gate or gate['result'] != 'PASSED') and a.gate and region in a.gate_regions and fw in a.gate_fw.split(','):
                    app2 = 'FRANKEN' if os.path.exists(os.path.join(card, 'IC-705', 'Apps', 'FRANKEN.APP')) else 'NAVTEX'
                    g = run_gate(out, card, app2)
                    gate = {'output_md5': om, 'main_md5': pdoc['output']['main_md5'], 'patch': name, 'region': region, 'fw': fw,
                            'date': datetime.date.today().isoformat(), 'apps': ['SYSMON', app2], **g}
                    gates[om] = gate
                    json.dump(gates, open(GATES, 'w'), indent=1)
            res = node_check(dat, out, ppath, gate, kind)
            if not a.keep_work: os.remove(out)
            bad = [c for c in res['checks'] if not c['ok']]
            say(f'  flash/RAM/A-B checks: {"ALL PASS" if res["ok"] else "FAIL: " + "; ".join(c["id"] + " " + c["detail"] for c in bad)}')
            firmware.append({
                'id': f'{kind}-{fw}', 'kind': kind, 'region': region, 'fw': fw, 'version': ver, 'patch': f'patches/{name}',
                'input_md5': pdoc['input']['md5'], 'input_file': input_file(fw, pdoc),
                'output_md5': om, 'output_sha256': osha, 'out_name': f'705{region}{"BICT" if kind == "bicat" else "FKEY"}.dat',
                'gate': gate, 'checks': res['checks'], 'offered': res['ok'], 'hold': is_held(f'{kind}-{fw}', fw, held),
            })
    if not firmware: sys.exit('no firmware choice could be built (official files missing?)')

    # --- card files
    os.makedirs(os.path.join(site_rel, 'apps', 'LOGS'))
    files = {}
    for n, d in cfiles.items():
        if n in GENERATED: continue
        dst = os.path.join(site_rel, 'apps', n)
        with open(dst, 'wb') as f: f.write(d)
        files[n] = {'size': len(d), 'sha256': sha256(d), 'href': f'apps/{n}'}
    apps = []
    for key, title, group, fl, page, dflt, std in APPS + EXTRA_APPS:
        apps.append({'key': key, 'title': title, 'group': group, 'files': fl, 'page': page, 'default': dflt,
                     'standard': std, 'role': man[fl[0]]['role'], 'requires': REQUIRES.get(key, []),
                     'bytes': sum(files[f]['size'] for f in fl), 'licence': LICENCE.get(key, LICENCE_NAME), 'needs_t2': NEEDS_T2.get(key), 'credits': CREDITS.get(key, [])})
    shared = [{'file': f, 'with': w, 'page': pg, 'role': man[f]['role']} for f, (w, pg) in SHARED.items()]

    for js in ('bicatpatch.js', 'bootcheck.js', 'patch-worker.js'):
        shutil.copy(os.path.join(REPO, 'installer', js), os.path.join(site_rel, js))
    if open(os.path.join(rd, 'installer', 'bicatpatch.js'), 'rb').read() != open(os.path.join(REPO, 'installer', 'bicatpatch.js'), 'rb').read():
        sys.exit('installer/bicatpatch.js differs from the release\'s copy: rebuild the release or check out its version')

    sj = settings_file()
    with open(os.path.join(site_rel, 'settings.json'), 'wb') as f: f.write(sj)

    build = open(os.path.join(rd, 'BUILD.TXT'), encoding='utf-8').read().split('\n')[0]
    doc = {
        'release': rel, 'made': datetime.datetime.now().strftime('%Y-%m-%d %H:%M'),
        'hold': not a.no_hold, 'build': build[:200], 'licence': LICENCE_NAME,
        'firmware': firmware, 'apps': apps, 'shared': shared, 'files': files, 'groups': GROUPS,
        'bicat_cfg': cfiles['BICAT.CFG'].decode('ascii'), 'user_files': USER_FILES,
        'settings': {'href': 'settings.json', 'sha256': sha256(sj)},
        'card_bytes': sum(v['size'] for v in files.values()),
    }
    json.dump(doc, open(os.path.join(site_rel, 'release.json'), 'w'), indent=1)
    for dp, _, fs in os.walk(site_rel):
        for f in fs:
            if f.endswith(('.json', '.js', '.TXT', '.CFG')): scan_private(os.path.join(dp, f), private, deny)
            if f.lower().endswith('.dat') or os.path.getsize(os.path.join(dp, f)) > 2 << 20:
                sys.exit(f'STOP: {f} must not be on the site')
    # every check passed: the staging folder becomes the release, then the pointer, then the kept previous releases
    shutil.rmtree(final_rel, ignore_errors=True); os.rename(site_rel, final_rel); site_rel = final_rel
    json.dump({'release': rel}, open(os.path.join(base, 'current.json'), 'w'))
    kept = keep_releases(base, rel, a.keep_previous)
    scan_private(write_index(base, rel, doc['made'], kept), private, deny)
    if not a.keep_work: shutil.rmtree(work, ignore_errors=True)
    say(f'site data: {site_rel} ({len(files)} card files, {len(firmware)} firmware choices, '
        f'{sum(1 for f in firmware if f["offered"])} offered, held: {", ".join(f["id"] for f in firmware if f["hold"]) or "none"}; '
        f'previous kept: {", ".join(k["release"] for k in kept) or "none"})')


if __name__ == '__main__':
    main()
