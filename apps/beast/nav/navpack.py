#!/usr/bin/env python3
"""BillyBEAST-NAV road navigation packs: OpenStreetMap US state extracts (Geofabrik) -> the card files of one pack,
SHA-256 sums and a manifest, ready to publish. Publishing (GitHub Release assets) is a separate step the owner approves.

  navpack.py build PACK STATE [STATE ...] [--out DIR] [--set DIR] [--name NAME] [--kind K] [--date YYMMDD]
                   [--pbf STATE=FILE ...] [--tiger-year Y] [--tiger-dir DIR] [--no-search] [--no-roads] [--voice FILE]
                   [--verify N] [--keep-work]
  navpack.py fetch STATE ...|conus [--date YYMMDD]   downloads only, one file at a time (extracts, .md5, TIGER)
  navpack.py check PACKDIR          re-hash the files against the pack's SHA256SUMS and manifest.json
  navpack.py states                 the state slugs this tool knows (Geofabrik name, FIPS, postal code)
  navpack.py set-index SETDIR       SETDIR/index.json: every pack of a dated set (the map maker reads it)
  navpack.py index PACKDIR ... --tag nav-YYMMDD [--repo R] [--published]   navpacks.json (GitHub Release layout)
  navset.py                         builds a whole dated set (the continental US) with a job / memory budget

A pack is one or more states routed together: BEAST opens one ROUTE.NAV and one SEARCH.NAV (fixed names next to
BEAST.APP), so a route can only cross a state line inside one pack. PACK is its id (e.g. AL, or SE4 for AL MS TN GA).

  default --out <work>/publish/nav (outside git: the files are hundreds of MB)
  OUT/src/                         downloads, kept: <state>-<YYMMDD>.osm.pbf (+ .md5), tiger<Y>/tl_<Y>_<county>_addrfeat.zip
  OUT/<PACK>-<YYMMDD>/card/IC-705/Apps/   ROUTE.NAV, SEARCH.NAV, ROADS.MAP, VOICE.PAK, NAVDATA.TXT (copy to the card)
  OUT/<PACK>-<YYMMDD>/BEAST-NAV-<PACK>-<YYMMDD>.zip   the same tree, for one download (unzip at the card's root)
  OUT/<PACK>-<YYMMDD>/manifest.json, SHA256SUMS, build.log
  --set SETDIR (the hosted layout, SETDIR = .../<YYMMDD>, served as billytech.org/nav/<YYMMDD>/; YYMMDD is the OSM
  data date, or with --rebuild a later one, for the same extracts built again):
  SETDIR/<PACK>/ROUTE.NAV, SEARCH.NAV, ROADS.MAP, NAVDATA.TXT, BEAST-NAV-<PACK>-<YYMMDD>.zip, manifest.json,
  SHA256SUMS, build.log; SETDIR/VOICE.PAK once for every pack (the zips carry a copy); SETDIR/index.json (set-index)

Inputs are pinned: by default the newest dated Geofabrik extract (<state>-YYMMDD.osm.pbf, Geofabrik keeps the last
days), or --date, or a local file (--pbf). Its MD5 is checked against Geofabrik's .md5 file. YYMMDD in the pack name
is the OSM data date (the extract's replication timestamp; the oldest of the pack's states).

Steps: navextract.py (pyosmium: car road graph) -> navch (Contraction Hierarchies, ROUTE.NAV v4) -> navq --verify (CH
against plain Dijkstra on random pairs; the build fails on a mismatch) -> navroads (ROADS.MAP) -> navsearch.py (OSM
places / POIs + TIGER ADDRFEAT house-number ranges -> SEARCH.NAV) -> VOICE.PAK (--voice, else mkvoice.py with Piper).
Needs: pyosmium + pyshp (PYTHONPATH <work>/tools/pylib_nav, set here), gcc; Piper only without --voice.
Road data (c) OpenStreetMap contributors, ODbL 1.0: the card files are a derived database. The manifest and
NAVDATA.TXT carry the attribution and the ODbL offer. Tests: tests/nav/test_navpack.py (small extract, no network).
SPDX-License-Identifier: MIT """
import argparse, datetime, ftplib, hashlib, json, os, re, shutil, subprocess, sys, time, urllib.parse, urllib.request, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
PYLIB_NAV = os.environ.get('NAV_PYLIB', '<work>/tools/pylib_nav')
PYLIB_TTS = os.environ.get('NAV_PYLIB_TTS', '<work>/tools/pylib_tts')
OUT_DEFAULT = '<work>/publish/nav'
GEOFABRIK = os.environ.get('NAV_GEOFABRIK', 'https://download.geofabrik.de/north-america/us')
TIGER = os.environ.get('NAV_TIGER', 'https://www2.census.gov/geo/tiger')
# census.gov's own FTP server for bulk downloads: NAV_TIGER=ftp://ftp2.census.gov/geo/tiger (2026-12-25: it served the
# ADDRFEAT zips while the HTTPS site answered "Request Rejected"). Same files, same 2.5 s between them.
UA = 'BillyBEAST-navpack/1.0 (+https://billytech.org)'
ATTRIB = '(c) OpenStreetMap contributors, ODbL 1.0 (https://www.openstreetmap.org/copyright)'
ATTRIB_WEB = '\u00a9 OpenStreetMap contributors, ODbL 1.0'          # index.json and the site
OSM_COPYRIGHT = 'https://www.openstreetmap.org/copyright'
TIGER_ATTRIB = 'TIGER/Line ADDRFEAT, US Census Bureau (public domain)'
VOICE_ATTRIB = 'Voice prompts: Piper TTS, voice en_US-amy-medium (see its model card)'
GIT_LIMIT = 2 * 1024 ** 3                # GitHub Release asset limit (bytes): every file and the zip must stay below
FAT32_LIMIT = 4 * 1024 ** 3 - 1          # FAT32 file size limit (the radio's card)
TIGER_GAP, TIGER_BACKOFF, TIGER_TRIES = 2.5, 120.0, 6   # census.gov: seconds between files, first back-off, tries
NAV_BLOCK_LIMIT = 0x40000000             # navch: node blocks and edge blocks each below 1 GB (30-bit handles)

# Geofabrik slug -> (FIPS, postal code); 50 states + DC + PR
STATES = {
    'alabama': ('01', 'AL'), 'alaska': ('02', 'AK'), 'arizona': ('04', 'AZ'), 'arkansas': ('05', 'AR'),
    'california': ('06', 'CA'), 'colorado': ('08', 'CO'), 'connecticut': ('09', 'CT'), 'delaware': ('10', 'DE'),
    'district-of-columbia': ('11', 'DC'), 'florida': ('12', 'FL'), 'georgia': ('13', 'GA'), 'hawaii': ('15', 'HI'),
    'idaho': ('16', 'ID'), 'illinois': ('17', 'IL'), 'indiana': ('18', 'IN'), 'iowa': ('19', 'IA'),
    'kansas': ('20', 'KS'), 'kentucky': ('21', 'KY'), 'louisiana': ('22', 'LA'), 'maine': ('23', 'ME'),
    'maryland': ('24', 'MD'), 'massachusetts': ('25', 'MA'), 'michigan': ('26', 'MI'), 'minnesota': ('27', 'MN'),
    'mississippi': ('28', 'MS'), 'missouri': ('29', 'MO'), 'montana': ('30', 'MT'), 'nebraska': ('31', 'NE'),
    'nevada': ('32', 'NV'), 'new-hampshire': ('33', 'NH'), 'new-jersey': ('34', 'NJ'), 'new-mexico': ('35', 'NM'),
    'new-york': ('36', 'NY'), 'north-carolina': ('37', 'NC'), 'north-dakota': ('38', 'ND'), 'ohio': ('39', 'OH'),
    'oklahoma': ('40', 'OK'), 'oregon': ('41', 'OR'), 'pennsylvania': ('42', 'PA'), 'rhode-island': ('44', 'RI'),
    'south-carolina': ('45', 'SC'), 'south-dakota': ('46', 'SD'), 'tennessee': ('47', 'TN'), 'texas': ('48', 'TX'),
    'utah': ('49', 'UT'), 'vermont': ('50', 'VT'), 'virginia': ('51', 'VA'), 'washington': ('53', 'WA'),
    'west-virginia': ('54', 'WV'), 'wisconsin': ('55', 'WI'), 'wyoming': ('56', 'WY'), 'puerto-rico': ('72', 'PR'),
}
STATE_NAMES = {s: ('District of Columbia' if s == 'district-of-columbia' else s.replace('-', ' ').title()) for s in STATES}
CARD_FILES = ('ROUTE.NAV', 'SEARCH.NAV', 'ROADS.MAP', 'VOICE.PAK', 'NAVDATA.TXT')


class BuildError(Exception):
    pass


# ---------------------------------------------------------------- small helpers

def sha256(path, md5=False):
    h = hashlib.md5() if md5 else hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def fetch(url, dest=None):
    """GET url -> bytes, or into dest (via dest.part, renamed when complete)"""
    req = urllib.request.Request(url, headers={'User-Agent': UA})
    with urllib.request.urlopen(req, timeout=120) as r:
        if dest is None: return r.read()
        tmp = dest + '.part'
        with open(tmp, 'wb') as f: shutil.copyfileobj(r, f, 1 << 20)
    os.replace(tmp, dest); return None


class Log:
    def __init__(self, path=None):
        self.f = open(path, 'a', encoding='utf-8') if path else None
    def __call__(self, *a):
        s = ' '.join(str(x) for x in a); print(s, flush=True)
        if self.f: self.f.write(s + '\n'); self.f.flush()


def run(log, name, cmd, env=None, cwd=None):
    """run a step; returns {seconds, peak_rss_mb, output tail}. Raises BuildError on a non-zero exit."""
    log(f'== {name}: {" ".join(cmd)}')
    t0 = time.monotonic()
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=cwd, text=True)
    tail = []
    for line in p.stdout:
        line = line.rstrip('\n'); tail = (tail + [line])[-40:]
        if log.f: log.f.write('   ' + line + '\n')
    _, status, ru = os.wait4(p.pid, 0)
    p.returncode = os.waitstatus_to_exitcode(status)
    dt = time.monotonic() - t0
    log(f'   {name}: {dt:.1f} s, peak RSS {ru.ru_maxrss / 1024:.0f} MB, exit {p.returncode}')
    if p.returncode != 0:
        raise BuildError(f'{name} failed (exit {p.returncode}):\n' + '\n'.join(tail[-15:]))
    return {'seconds': round(dt, 1), 'peak_rss_mb': round(ru.ru_maxrss / 1024), 'tail': tail}


def pyenv(lib):
    e = dict(os.environ); e['PYTHONPATH'] = lib + (os.pathsep + e['PYTHONPATH'] if e.get('PYTHONPATH') else '')
    return e


def osm_date(pbf):
    """the extract's replication timestamp (ISO string) from the .osm.pbf header, else the file's mtime"""
    code = ('import osmium,sys\nr=osmium.io.Reader(sys.argv[1], osmium.osm.osm_entity_bits.NOTHING)\n'
            'print(r.header().get("osmosis_replication_timestamp") or ""); r.close()')
    try:
        out = subprocess.run([sys.executable, '-c', code, pbf], env=pyenv(PYLIB_NAV), capture_output=True, text=True,
                             timeout=60).stdout.strip()
    except subprocess.TimeoutExpired:
        out = ''
    if re.match(r'\d{4}-\d\d-\d\dT', out): return out
    return datetime.datetime.fromtimestamp(os.path.getmtime(pbf), datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


# ---------------------------------------------------------------- inputs

def geofabrik_dates(state):
    """dated extracts Geofabrik lists for a state (YYMMDD strings, oldest first)"""
    html = fetch(f'{GEOFABRIK}/{state}/').decode('utf-8', 'replace')
    return sorted(set(re.findall(rf'{re.escape(state)}-(\d{{6}})\.osm\.pbf', html)))


def get_pbf(log, src, state, date=None):
    """download (or reuse) <state>-<YYMMDD>.osm.pbf, MD5-checked against Geofabrik's .md5 -> (path, info)"""
    if not date:
        ds = geofabrik_dates(state)
        if not ds: raise BuildError(f'Geofabrik lists no dated extract for {state} ({GEOFABRIK}/{state}/)')
        date = ds[-1]
    name = f'{state}-{date}.osm.pbf'; url = f'{GEOFABRIK}/{state}/{name}'; dest = os.path.join(src, name)
    # a dated extract never changes: Geofabrik's .md5 is kept next to it, and a later build checks against that copy
    # without asking Geofabrik again (a set of 58 packs would fetch it 58 times)
    mfile = dest + '.md5'; want = None
    if os.path.exists(dest) and os.path.exists(mfile):
        want = open(mfile).read().split()[0].lower()
        if re.fullmatch(r'[0-9a-f]{32}', want) and sha256(dest, md5=True) == want:
            log(f'   {name}: cached, MD5 ok (Geofabrik .md5 kept)')
            return dest, {'state': state, 'source': url, 'file': name, 'bytes': os.path.getsize(dest), 'md5': want}
    raw = fetch(url + '.md5'); want = raw.decode().split()[0].lower()
    if not re.fullmatch(r'[0-9a-f]{32}', want): raise BuildError(f'bad .md5 file for {url}')
    if os.path.exists(dest) and sha256(dest, md5=True) == want:
        log(f'   {name}: cached, MD5 ok')
    else:
        log(f'   {name}: downloading {url}'); t0 = time.monotonic(); fetch(url, dest)
        got = sha256(dest, md5=True)
        if got != want:
            os.replace(dest, dest + '.bad'); raise BuildError(f'{name}: MD5 {got}, Geofabrik says {want}')
        log(f'   {name}: {os.path.getsize(dest) / 1e6:.1f} MB in {time.monotonic() - t0:.0f} s, MD5 ok')
    with open(mfile, 'wb') as f: f.write(raw)
    return dest, {'state': state, 'source': url, 'file': name, 'bytes': os.path.getsize(dest), 'md5': want}


class TigerFTP:
    """one anonymous FTP session to the TIGER server, opened on first use and again after an error"""
    def __init__(self, url):
        u = urllib.parse.urlparse(url); self.host, self.root, self.ftp = u.hostname, u.path.rstrip('/'), None
        self.names = {}                                    # folder -> names (one listing per run, not per state)

    def conn(self):
        if self.ftp is None:
            self.ftp = ftplib.FTP(self.host, timeout=120); self.ftp.login(); self.ftp.set_pasv(True)
        return self.ftp

    def drop(self):
        try:
            if self.ftp: self.ftp.close()
        except OSError:
            pass
        self.ftp = None

    def nlst(self, folder):
        if folder not in self.names:
            self.names[folder] = self.conn().nlst(f'{self.root}/{folder}')
        return self.names[folder]

    def get(self, folder, name, dest):
        """RETR into dest (via dest.part) -> the size the server gave (SIZE), checked against the bytes received"""
        f = self.conn(); path = f'{self.root}/{folder}/{name}'
        f.voidcmd('TYPE I'); want = f.size(path); tmp = dest + '.part'
        with open(tmp, 'wb') as o: f.retrbinary(f'RETR {path}', o.write, 1 << 20)
        got = os.path.getsize(tmp)
        if want is not None and got != want: os.remove(tmp); raise OSError(f'{name}: {got} bytes, the server said {want}')
        os.replace(tmp, dest); return want


_FTP = {}


def tiger_is_zip(p):
    with open(p, 'rb') as f: head = f.read(4)
    return head == b'PK\x03\x04' and zipfile.is_zipfile(p)


def get_tiger(log, tdir, fips, year):
    """the state's ADDRFEAT county zips (TIGER/Line, public domain) -> list of files"""
    os.makedirs(tdir, exist_ok=True)
    have = tiger_files(tdir, fips, year)
    if have is not None:                                   # complete already: no request to census.gov
        log(f'   TIGER{year} ADDRFEAT FIPS {fips}: {len(have)} counties (complete, kept)')
        return [os.path.join(tdir, n) for n in have]
    if TIGER.startswith('ftp://'): names, got = get_tiger_ftp(log, tdir, fips, year)
    else: names, got = get_tiger_https(log, tdir, fips, year)
    log(f'   TIGER{year} ADDRFEAT FIPS {fips}: {len(names)} counties ({got} downloaded)')
    lst = tiger_list(tdir, fips, year)                     # written last: this state's counties are all here
    with open(lst + '.part', 'w') as f: f.write(''.join(n + '\n' for n in names))
    os.replace(lst + '.part', lst)
    return [os.path.join(tdir, n) for n in names]


def get_tiger_ftp(log, tdir, fips, year, tries=3):
    """over census.gov's FTP server: one listing, then one file at a time TIGER_GAP apart; each file's size is checked
    against SIZE and its first bytes against the zip signature. An FTP error backs off (120 s, 240 s); after `tries`
    the fetch stops (BuildError): no further escalation."""
    ftp = _FTP.setdefault(TIGER, TigerFTP(TIGER)); folder = f'TIGER{year}/ADDRFEAT'
    def attempt(what, fn):
        for k in range(tries):
            try:
                return fn()
            except (ftplib.Error, OSError, EOFError) as e:
                ftp.drop()
                if k == tries - 1: raise BuildError(f'{what}: FTP refused {tries} times ({e}); stopped')
                wait = TIGER_BACKOFF * 2 ** k
                log(f'   {what}: FTP error ({e}), retry in {wait:.0f} s'); time.sleep(wait)
    allnames = attempt(f'{folder} listing', lambda: ftp.nlst(folder))
    names = sorted({n for n in (x.rsplit('/', 1)[-1] for x in allnames) if re.fullmatch(rf'tl_{year}_{fips}\d{{3}}_addrfeat\.zip', n)})
    if not names: raise BuildError(f'no ADDRFEAT files for FIPS {fips} in {TIGER}/{folder}/')
    got = 0
    for n in names:
        p = os.path.join(tdir, n)
        if os.path.exists(p) and tiger_is_zip(p): continue
        def one():
            ftp.get(folder, n, p); time.sleep(TIGER_GAP)
            if not tiger_is_zip(p):
                body = open(p, 'rb').read(60); os.remove(p); raise OSError(f'not a zip ({body!r})')
        attempt(n, one); got += 1
    return names, got


def get_tiger_https(log, tdir, fips, year):
    base = f'{TIGER}/TIGER{year}/ADDRFEAT/'
    for k in range(TIGER_TRIES):
        page = fetch(base).decode('utf-8', 'replace')
        names = sorted(set(re.findall(rf'tl_{year}_{fips}\d{{3}}_addrfeat\.zip', page)))
        if names or 'Rejected' not in page: break
        log(f'   TIGER{year} folder list rejected by census.gov, retry in {TIGER_BACKOFF * 2 ** k:.0f} s')
        time.sleep(TIGER_BACKOFF * 2 ** k)
    if not names: raise BuildError(f'no ADDRFEAT files for FIPS {fips} in {base}')
    got = 0
    for n in names:
        p = os.path.join(tdir, n)
        if not os.path.exists(p) or not zipfile.is_zipfile(p):
            # census.gov's firewall answers a fast client with a 200 "Request Rejected" HTML page instead of the zip
            # (2026-12-24: after ~1,600 files at 0.2 s apart): one file a second, and back off when it happens
            for k in range(TIGER_TRIES):
                fetch(base + n, p); time.sleep(TIGER_GAP)
                if zipfile.is_zipfile(p): break
                body = open(p, 'rb').read(400); os.remove(p)
                wait = TIGER_BACKOFF * 2 ** k
                log(f'   {n}: not a zip ({"rejected by census.gov" if b"Rejected" in body else body[:60]!r}), retry in {wait:.0f} s')
                time.sleep(wait)
            else:
                raise BuildError(f'{n}: not a zip after {TIGER_TRIES} tries')
            got += 1
    return names, got


def tiger_list(tdir, fips, year):
    return os.path.join(tdir, f'tl_{year}_{fips}_addrfeat.list')


def tiger_files(tdir, fips, year):
    """a state's county zips in a local TIGER folder, from the list get_tiger wrote when the state was complete
    (a folder still being downloaded must not give a search index with counties missing); None: not complete"""
    lst = tiger_list(tdir, fips, year)
    if not os.path.exists(lst): return None
    names = open(lst).read().split()
    if not names or not all(zipfile.is_zipfile(os.path.join(tdir, n)) for n in names): return None
    return names


# ---------------------------------------------------------------- the pack

def navdata_txt(m):
    st = ', '.join(f'{s["state"]} ({s["osm_date"][:10]})' for s in m['sources'])
    lines = [
        'BillyBEAST-NAV road navigation data',
        f'Pack {m["pack"]}: {", ".join(m["postal"])}. OSM data date {m["osm_date"]}. Built {m["built"]}.',
        '',
        'Road and place data ' + ATTRIB + '.',
        'ROUTE.NAV, SEARCH.NAV and ROADS.MAP are a derived database of OpenStreetMap: you may use, share and adapt',
        'them under the Open Database License 1.0 (https://opendatacommons.org/licenses/odbl/1-0/). If you share them or',
        'a database made from them, keep this notice and offer that database under the ODbL too.',
        'Source extracts (Geofabrik GmbH, download.geofabrik.de): ' + st + '.',
        'Made by apps/beast/nav/navpack.py (source: github.com/Billytech-org/bicat-ic705), files listed in manifest.json.',
    ]
    if m.get('tiger'): lines.append(f'Street address ranges: {TIGER_ATTRIB}, TIGER{m["tiger"]["year"]}.')
    elif m.get('files', {}).get('SEARCH.NAV') or not m.get('addresses', True):
        lines.append('No house numbers in this pack (search finds towns, places, streets and ZIPs; not addresses).')
    if m['files'].get('VOICE.PAK'): lines.append(VOICE_ATTRIB + '.')
    lines += ['', 'Copy these files to \\IC-705\\Apps\\ on the radio\'s card, next to BEAST.APP and NAV.OVL.',
              'One pack on a card at a time: ROUTE.NAV and SEARCH.NAV of another pack replace these.']
    return '\r\n'.join(lines) + '\r\n'


def parse_verify(tail):
    for l in reversed(tail):
        m = re.search(r'(\d+) / (\d+) pairs equal \((\d+) unreachable\)', l)
        if m:
            v = {'equal': int(m.group(1)), 'pairs': int(m.group(2)), 'unreachable': int(m.group(3)), 'line': l.strip()}
            x = re.search(r'peak (\d+) of (\d+) entries/side, (\d+) hit memory limit', l)
            if x: v.update(peak_entries=int(x.group(1)), cap_entries=int(x.group(2)), memory_limit_hits=int(x.group(3)))
            return v
    return None


def build(a):
    out = os.path.abspath(a.out); src = os.path.join(out, 'src'); os.makedirs(src, exist_ok=True)
    pack = a.pack.upper()
    if not re.fullmatch(r'[A-Z0-9]{2,8}(-[A-Z0-9]{1,3})?', pack):          # e.g. AL, SE4, ENC-W (a split's part)
        raise BuildError(f'pack id {a.pack!r}: 2-8 letters / digits, optionally -1..3 more (ENC-W)')
    states = [s.lower() for s in a.states]
    for s in states:
        if s not in STATES: raise BuildError(f'unknown state {s!r} (navpack.py states)')
    if len(set(states)) != len(states): raise BuildError('a state is listed twice')
    local = dict(x.split('=', 1) for x in (a.pbf or []))
    for s in local:
        if s not in states: raise BuildError(f'--pbf {s}: not in the pack')
    t_all = time.monotonic(); tmp_log = Log(None)

    # ---- inputs
    pbfs, sources = [], []
    for s in states:
        if s in local:
            p = os.path.abspath(local[s]); info = {'state': s, 'source': 'local', 'file': os.path.basename(p),
                                                    'bytes': os.path.getsize(p), 'md5': sha256(p, md5=True)}
        else:
            p, info = get_pbf(tmp_log, src, s, a.date)
        info['osm_date'] = osm_date(p); pbfs.append(p); sources.append(info)
    odate = min(s['osm_date'] for s in sources)
    ymd = f'{odate[2:4]}{odate[5:7]}{odate[8:10]}'; tag = f'{pack}-{ymd}'
    setdir = os.path.abspath(a.set) if a.set else None
    if setdir:
        # a set is named after its OSM data date; --rebuild: a later date, for the same OSM data built again (261225:
        # the 261223 extracts with the TIGER house numbers census.gov refused on 2026-12-24), never an earlier one
        sn = os.path.basename(setdir)
        if re.fullmatch(r'\d{6}', sn) and (sn < ymd if a.rebuild else sn != ymd):
            raise BuildError(f'--set {setdir}: that set is OSM data {sn}, this pack is {ymd}'
                             + (' (--rebuild: the set may only be dated later)' if a.rebuild else ''))
        pdir = os.path.join(setdir, pack); apps = pdir; shared_voice = os.path.join(setdir, 'VOICE.PAK')
    else:
        pdir = os.path.join(out, tag); apps = os.path.join(pdir, 'card', 'IC-705', 'Apps'); shared_voice = None
    work = os.path.join(pdir, 'work')
    if os.path.exists(pdir): shutil.rmtree(pdir)
    os.makedirs(work); os.makedirs(apps, exist_ok=True)
    log = Log(os.path.join(pdir, 'build.log'))
    log(f'navpack {pack}: {" ".join(states)} -> {pdir}')
    for s in sources: log(f'   {s["file"]}: {s["bytes"]} B, MD5 {s["md5"]}, OSM {s["osm_date"]}')
    steps = {}

    # ---- tools
    tools = {}
    for t, extra in (('navch', []), ('navq', ['-lm']), ('navroads', ['-lm'])):
        exe = os.path.join(work, t)
        subprocess.run(['gcc', '-O2', '-o', exe, os.path.join(HERE, t + '.c')] + extra, check=True)
        tools[t] = exe
    env = pyenv(PYLIB_NAV); py = [sys.executable]
    graph = os.path.join(work, 'graph')

    # ---- road graph, CH, verify
    steps['extract'] = run(log, 'extract', py + [os.path.join(HERE, 'navextract.py'), graph] + pbfs, env=env)
    route = os.path.join(apps, 'ROUTE.NAV')
    steps['ch'] = run(log, 'ch', [tools['navch'], graph, route])
    # the size limit first (before the CH check and the search index: a too big pack fails in minutes, not hours)
    import struct
    with open(route, 'rb') as f: h = struct.unpack('<32I', f.read(128))
    if h[0] != 0x56414e42 or h[1] != 4: raise BuildError('ROUTE.NAV: not BNAV v4')
    stats = {'nodes': h[2], 'search_arcs': h[3], 'edges': h[4], 'geometry_points': h[5], 'names': h[6],
             'node_blocks_bytes': h[8], 'edge_blocks_bytes': h[11] - h[9]}
    log(f'   ROUTE.NAV blocks: nodes {stats["node_blocks_bytes"] / 2**20:.1f} MiB, edges {stats["edge_blocks_bytes"] / 2**20:.1f} MiB'
        f' (limit {NAV_BLOCK_LIMIT // 2**20} MiB each)')
    if stats['node_blocks_bytes'] >= NAV_BLOCK_LIMIT or stats['edge_blocks_bytes'] >= NAV_BLOCK_LIMIT:
        raise BuildError('ROUTE.NAV: a block area reached 1 GB (navch handles are 30 bit): split the pack')
    shutil.move(route + '.map', os.path.join(work, 'ROUTE.NAV.map'))
    os.symlink(os.path.join(work, 'ROUTE.NAV.map'), route + '.map')          # navq --verify reads ROUTE.NAV.map
    steps['verify'] = run(log, 'verify', [tools['navq'], route, '--verify', graph, str(a.verify)])
    os.unlink(route + '.map')
    ver = parse_verify(steps['verify']['tail'])
    if not ver or ver['equal'] != ver['pairs']:
        raise BuildError(f'CH verify failed: {ver and ver["line"]}')
    # ---- vector roads
    if not a.no_roads:
        steps['roads'] = run(log, 'roads', [tools['navroads'], graph, os.path.join(apps, 'ROADS.MAP')])
    # ---- search
    tiger = None
    if not a.no_search:
        tdir = a.tiger_dir or os.path.join(src, f'tiger{a.tiger_year}')
        if a.no_addresses: pass                            # places, POIs and streets from OSM only: no house numbers
        elif not a.tiger_dir:
            t0 = time.monotonic()
            for s in states: get_tiger(log, tdir, STATES[s][0], a.tiger_year)
            steps['tiger_download'] = {'seconds': round(time.monotonic() - t0, 1)}
        tz = []
        for s in ([] if a.no_addresses else states):
            got = tiger_files(tdir, STATES[s][0], a.tiger_year)
            if got is None: raise BuildError(f'TIGER{a.tiger_year} ADDRFEAT of {s} not complete in {tdir} (navpack.py fetch {s})')
            tz += got
        tz.sort()
        tiger = None if a.no_addresses else {'year': a.tiger_year, 'counties': len(tz), 'source': f'{TIGER}/TIGER{a.tiger_year}/ADDRFEAT/',
                 'sha256_of_list': hashlib.sha256('\n'.join(f'{f} {sha256(os.path.join(tdir, f))}' for f in tz).encode()).hexdigest()}
        sdir = os.path.join(work, 'tiger'); os.makedirs(sdir)
        for f in tz: os.symlink(os.path.join(tdir, f), os.path.join(sdir, f))   # only this pack's states
        steps['search'] = run(log, 'search', py + [os.path.join(HERE, 'navsearch.py'), os.path.join(apps, 'SEARCH.NAV'), sdir]
                              + [f'{p}:{STATES[s][1]}' for p, s in zip(pbfs, states)], env=env)
    # ---- voice (the same file for every pack)
    voice = None
    vpath = shared_voice or os.path.join(apps, 'VOICE.PAK')
    if shared_voice and os.path.exists(shared_voice):
        if a.voice and sha256(a.voice) != sha256(shared_voice):
            raise BuildError(f'--voice {a.voice} differs from the set\'s {shared_voice}')
        voice = 'shared'
    elif a.voice:
        shutil.copyfile(a.voice, vpath + '.part'); os.replace(vpath + '.part', vpath); voice = 'shared' if shared_voice else 'copied'
    elif not a.no_voice:
        steps['voice'] = run(log, 'voice', py + [os.path.join(HERE, 'mkvoice.py'), vpath],
                             env=pyenv(PYLIB_TTS)); voice = 'built'

    # ---- checks on the outputs
    if os.path.exists(os.path.join(apps, 'SEARCH.NAV')):
        with open(os.path.join(apps, 'SEARCH.NAV'), 'rb') as f: sh = f.read(8)
        if sh[:4] != b'BSRC': raise BuildError('SEARCH.NAV: bad magic')
    if os.path.exists(vpath):
        with open(vpath, 'rb') as f:
            if f.read(4) != b'BVOX': raise BuildError('VOICE.PAK: bad magic')

    # ---- manifest, NAVDATA.TXT, zip, sums
    postal = [STATES[s][1] for s in states]
    name = a.name or (STATE_NAMES.get(states[0], pack) if len(states) == 1 else pack)
    kind = a.kind or ('state' if len(states) == 1 else 'region')
    m = {'format': 'billybeast-navpack/1', 'pack': pack, 'name': name, 'kind': kind, 'states': states, 'postal': postal,
         'osm_date': odate, 'built': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'),
         'attribution': ATTRIB, 'licence': {'data': 'ODbL-1.0', 'data_url': 'https://opendatacommons.org/licenses/odbl/1-0/',
         'tool': 'MIT'}, 'sources': sources, 'tiger': tiger, 'voice': voice,
         'card_path': '\\IC-705\\Apps\\', 'needs': 'BEAST.APP with NAV.OVL (BEAST NAV v0.5 or later: ROUTE.NAV v4, SEARCH.NAV v1, VOICE.PAK v1)',
         'route_nav': stats, 'verify': ver, 'files': {}, 'addresses': not a.no_search and not a.no_addresses,
         'tool': {'commit': git_commit(), 'navpack': 'apps/beast/nav/navpack.py'}}
    def where(n):
        return vpath if n == 'VOICE.PAK' else os.path.join(apps, n)
    for n in CARD_FILES[:-1]:
        p = where(n)
        if os.path.exists(p):
            m['files'][n] = {'bytes': os.path.getsize(p), 'sha256': sha256(p)}
            if n == 'VOICE.PAK' and shared_voice: m['files'][n]['shared'] = '../VOICE.PAK'   # one copy for the set
    with open(os.path.join(apps, 'NAVDATA.TXT'), 'w', encoding='ascii', newline='') as f: f.write(navdata_txt(m))
    p = os.path.join(apps, 'NAVDATA.TXT'); m['files']['NAVDATA.TXT'] = {'bytes': os.path.getsize(p), 'sha256': sha256(p)}
    for n, v in m['files'].items():
        if v['bytes'] > FAT32_LIMIT: raise BuildError(f'{n}: {v["bytes"]} B is over FAT32\'s 4 GB file limit')
    t0 = time.monotonic()
    zname = f'BEAST-NAV-{tag}.zip'; zpath = os.path.join(pdir, zname)
    with zipfile.ZipFile(zpath + '.part', 'w', zipfile.ZIP_DEFLATED, compresslevel=a.zip_level, allowZip64=True) as z:
        z.comment = f'BillyBEAST-NAV {tag}. Road data {ATTRIB}. See IC-705/Apps/NAVDATA.TXT.'.encode()[:65535]
        for n in CARD_FILES:
            fp = where(n)
            if os.path.exists(fp):
                zi = zipfile.ZipInfo(f'IC-705/Apps/{n}', date_time=(int(odate[:4]), int(odate[5:7]), int(odate[8:10]), 0, 0, 0))
                zi.compress_type = zipfile.ZIP_DEFLATED
                with open(fp, 'rb') as fi, z.open(zi, 'w', force_zip64=True) as fo: shutil.copyfileobj(fi, fo, 1 << 20)
    os.replace(zpath + '.part', zpath)
    steps['zip'] = {'seconds': round(time.monotonic() - t0, 1)}
    m['zip'] = {'name': zname, 'bytes': os.path.getsize(zpath), 'sha256': sha256(zpath)}
    for n, v in list(m['files'].items()) + [(zname, m['zip'])]:
        if v['bytes'] >= GIT_LIMIT: raise BuildError(f'{n}: {v["bytes"]} B is over the 2 GB GitHub Release asset limit')
    m['card_bytes'] = sum(v['bytes'] for v in m['files'].values())
    for k in steps: steps[k].pop('tail', None)
    m['steps'] = steps; m['build_seconds'] = round(time.monotonic() - t_all, 1)
    m['host'] = {'cpus': os.cpu_count(), 'python': sys.version.split()[0]}
    with open(os.path.join(pdir, 'manifest.json'), 'w') as f: json.dump(m, f, indent=1); f.write('\n')
    with open(os.path.join(pdir, 'SHA256SUMS'), 'w') as f:
        for n, v in m['files'].items():
            f.write(f'{v["sha256"]}  {v.get("shared") or (n if setdir else "card/IC-705/Apps/" + n)}\n')
        f.write(f'{m["zip"]["sha256"]}  {zname}\n')
        f.write(f'{sha256(os.path.join(pdir, "manifest.json"))}  manifest.json\n')
    if not a.keep_work: shutil.rmtree(work)
    log(f'pack {tag}: card {m["card_bytes"] / 1e6:.1f} MB ({", ".join(f"{n} {v["bytes"] / 1e6:.1f} MB" for n, v in m["files"].items())}),'
        f' zip {m["zip"]["bytes"] / 1e6:.1f} MB, {m["build_seconds"]:.0f} s; verify {ver["line"]}')
    return pdir


CONUS = [s for s, (_, p) in STATES.items() if p not in ('AK', 'HI', 'PR')]   # 48 contiguous states + DC


def fetch_all(a):
    """downloads only, strictly one file at a time (polite to Geofabrik and the Census Bureau)"""
    out = os.path.abspath(a.out); src = os.path.join(out, 'src'); os.makedirs(src, exist_ok=True); log = Log(None)
    states = CONUS if a.states == ['conus'] else [s.lower() for s in a.states]
    for s in states:
        if s not in STATES: raise BuildError(f'unknown state {s!r}')
    for s in states:
        get_pbf(log, src, s, a.date); time.sleep(1)
    if not a.no_tiger:
        for s in states: get_tiger(log, os.path.join(src, f'tiger{a.tiger_year}'), STATES[s][0], a.tiger_year)


def git_commit():
    try:
        r = subprocess.run(['git', '-C', HERE, 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True, timeout=20)
        d = subprocess.run(['git', '-C', HERE, 'status', '--porcelain', '--', '.'], capture_output=True, text=True, timeout=20)
        return r.stdout.strip() + ('-dirty' if d.stdout.strip() else '')
    except (OSError, subprocess.TimeoutExpired):
        return ''


def check(pdir):
    """re-hash: every line of SHA256SUMS matches, and the manifest agrees with it"""
    m = json.load(open(os.path.join(pdir, 'manifest.json'))); bad = []
    apps = os.path.join(pdir, 'card', 'IC-705', 'Apps')
    if not os.path.isdir(apps): apps = pdir                                    # the --set layout: files flat
    for line in open(os.path.join(pdir, 'SHA256SUMS')):
        h, n = line.rstrip('\n').split('  ', 1)
        if not os.path.exists(os.path.join(pdir, n)) or sha256(os.path.join(pdir, n)) != h: bad.append(n)
    for n, v in m['files'].items():
        p = os.path.join(pdir, v['shared']) if v.get('shared') else os.path.join(apps, n)
        if not os.path.exists(p) or os.path.getsize(p) != v['bytes'] or sha256(p) != v['sha256']: bad.append(n)
    if ATTRIB not in open(os.path.join(apps, 'NAVDATA.TXT')).read(): bad.append('NAVDATA.TXT attribution')
    return bad


def set_index(setdir):
    """SETDIR/index.json: the packs of one dated set, as the map maker fetches them (paths relative to SETDIR,
    served as /nav/<YYMMDD>/). VOICE.PAK is listed once and every pack refers to it."""
    setdir = os.path.abspath(setdir); packs = []; voice = None
    for d in sorted(os.listdir(setdir)):
        mp = os.path.join(setdir, d, 'manifest.json')
        if not os.path.isfile(mp): continue
        m = json.load(open(mp)); files = []
        for n, v in m['files'].items():
            if v.get('shared'):
                f = {'name': n, 'bytes': v['bytes'], 'sha256': v['sha256'], 'path': os.path.normpath(os.path.join(d, v['shared'])), 'shared': True}
                if voice and voice['sha256'] != v['sha256']: raise BuildError(f'{d}: VOICE.PAK differs from the other packs')
                voice = {'name': n, 'bytes': v['bytes'], 'sha256': v['sha256'], 'path': f['path']}
            else:
                f = {'name': n, 'bytes': v['bytes'], 'sha256': v['sha256'], 'path': f'{d}/{n}'}
            files.append(f)
        ver = m['verify'] or {}
        packs.append({'id': m['pack'], 'name': m.get('name', m['pack']), 'kind': m.get('kind', 'state' if len(m['states']) == 1 else 'region'),
                      'states': m['postal'], 'state_slugs': m['states'], 'osm_date': m['osm_date'], 'built': m['built'],
                      'card_bytes': m['card_bytes'], 'files': files,
                      'zip': {'name': m['zip']['name'], 'path': f'{d}/{m["zip"]["name"]}', 'bytes': m['zip']['bytes'], 'sha256': m['zip']['sha256']},
                      'manifest': {'path': f'{d}/manifest.json', 'sha256': sha256(mp)},
                      'route_check': {k: ver.get(k) for k in ('pairs', 'equal', 'unreachable', 'peak_entries', 'cap_entries', 'memory_limit_hits')},
                      'route_nav': {k: m['route_nav'][k] for k in ('nodes', 'edges', 'node_blocks_bytes', 'edge_blocks_bytes')},
                      'addresses': m.get('addresses', bool(m.get('tiger'))),
                      'build_seconds': m['build_seconds'], 'peak_rss_mb': max((s.get('peak_rss_mb') or 0) for s in m['steps'].values()),
                      'attribution': ATTRIB_WEB})
    if not packs: raise BuildError(f'{setdir}: no packs')
    order = {'state': 0, 'division': 1, 'region': 2, 'extra': 3}
    packs.sort(key=lambda p: (order.get(p['kind'], 9), p['id']))
    dates = sorted({p['osm_date'][:10] for p in packs})
    hosted = sum(f['bytes'] for p in packs for f in p['files'] if not f.get('shared')) + sum(p['zip']['bytes'] for p in packs)
    hosted += (voice['bytes'] if voice else 0) + sum(os.path.getsize(os.path.join(setdir, p['manifest']['path'])) for p in packs)
    plan = os.path.join(setdir, 'plan.json')
    ix = {'format': 'billybeast-navset/1', 'set': os.path.basename(setdir), 'osm_date': min(p['osm_date'] for p in packs),
          'osm_dates': dates, 'generated': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'),
          'attribution': ATTRIB_WEB, 'licence': 'ODbL-1.0', 'licence_url': 'https://opendatacommons.org/licenses/odbl/1-0/',
          'osm_copyright_url': OSM_COPYRIGHT, 'card_path': '\\IC-705\\Apps\\', 'voice': voice,
          'splits': json.load(open(plan)).get('splits', []) if os.path.exists(plan) else [],
          'totals': {'packs': len(packs), 'zip_bytes': sum(p['zip']['bytes'] for p in packs), 'hosted_bytes': hosted},
          'packs': packs}
    with open(os.path.join(setdir, 'index.json.part'), 'w') as f: json.dump(ix, f, indent=1, ensure_ascii=False); f.write('\n')
    os.replace(os.path.join(setdir, 'index.json.part'), os.path.join(setdir, 'index.json'))
    return ix


def index(pdirs, tag, repo, published):
    """navpacks.json for the map maker: one entry per pack, download URLs of the GitHub release `tag`.
    published=False (the default) marks the list as not yet downloadable: the page shows the packs without links."""
    packs = []
    for d in pdirs:
        m = json.load(open(os.path.join(d, 'manifest.json')))
        packs.append({'pack': m['pack'], 'states': m['states'], 'postal': m['postal'], 'osm_date': m['osm_date'],
                      'card_bytes': m['card_bytes'], 'files': {n: v['bytes'] for n, v in m['files'].items()},
                      'zip': dict(m['zip'], url=f'https://github.com/{repo}/releases/download/{tag}/{m["zip"]["name"]}'),
                      'manifest_sha256': sha256(os.path.join(d, 'manifest.json'))})
    packs.sort(key=lambda p: (-len(p['states']), p['pack']))
    return {'format': 'billybeast-navpacks/1', 'tag': tag, 'repo': repo, 'published': bool(published),
            'release_url': f'https://github.com/{repo}/releases/tag/{tag}', 'attribution': ATTRIB,
            'licence': 'ODbL-1.0', 'card_path': '\\IC-705\\Apps\\', 'packs': packs}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sp = ap.add_subparsers(dest='cmd', required=True)
    b = sp.add_parser('build'); b.add_argument('pack'); b.add_argument('states', nargs='+')
    b.add_argument('--out', default=OUT_DEFAULT); b.add_argument('--date', help='YYMMDD Geofabrik extract (default newest)')
    b.add_argument('--set', help='SETDIR: the hosted layout SETDIR/<PACK>/ (files flat, VOICE.PAK shared in SETDIR)')
    b.add_argument('--name', help='display name (default: the state name, or PACK)')
    b.add_argument('--kind', choices=('state', 'division', 'region', 'extra'))
    b.add_argument('--pbf', action='append', help='STATE=FILE: a local extract instead of a download')
    b.add_argument("--tiger-year", type=int, default=2026); b.add_argument('--tiger-dir', help='local ADDRFEAT zips (no download)')
    b.add_argument('--no-addresses', action='store_true', help='SEARCH.NAV without TIGER house-number ranges')
    b.add_argument('--no-search', action='store_true'); b.add_argument('--no-roads', action='store_true')
    b.add_argument('--voice', help='an existing VOICE.PAK (default: build it with Piper)'); b.add_argument('--no-voice', action='store_true')
    b.add_argument('--verify', type=int, default=200, help='random pairs for the CH check (default 200)')
    b.add_argument('--rebuild', action='store_true', help='--set may be dated after the OSM data (a rebuild of the same extracts)')
    b.add_argument('--zip-level', type=int, default=6); b.add_argument('--keep-work', action='store_true')
    g = sp.add_parser('fetch', help='download extracts (+ TIGER ADDRFEAT) one at a time, reusing files already present')
    g.add_argument('states', nargs='+', help="state slugs, or 'conus' for the 48 contiguous states + DC")
    g.add_argument('--out', default=OUT_DEFAULT); g.add_argument('--date'); g.add_argument('--tiger-year', type=int, default=2026)
    g.add_argument('--no-tiger', action='store_true')
    c = sp.add_parser('check'); c.add_argument('packdir')
    sp.add_parser('states')
    si = sp.add_parser('set-index'); si.add_argument('setdir')
    x = sp.add_parser('index'); x.add_argument('packdirs', nargs='+'); x.add_argument('--tag', required=True)
    x.add_argument('--repo', default='Billytech-org/bicat-ic705'); x.add_argument('--published', action='store_true')
    a = ap.parse_args(argv)
    try:
        if a.cmd == 'states':
            for s, (f, p) in STATES.items(): print(f'{s:22s} {f} {p}')
        elif a.cmd == 'index':
            json.dump(index(a.packdirs, a.tag, a.repo, a.published), sys.stdout, indent=1); print()
        elif a.cmd == 'set-index':
            ix = set_index(a.setdir); print(f'{a.setdir}/index.json: {ix["totals"]["packs"]} packs, '
                                            f'{ix["totals"]["hosted_bytes"] / 1e9:.2f} GB hosted')
        elif a.cmd == 'fetch':
            fetch_all(a)
        elif a.cmd == 'check':
            bad = check(a.packdir); print('OK' if not bad else 'BAD: ' + ', '.join(bad)); return 1 if bad else 0
        else:
            build(a)
    except BuildError as e:
        print(f'navpack: {e}', file=sys.stderr); return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
