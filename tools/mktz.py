#!/usr/bin/env python3
# SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
"""NIXTZ.BIN, the time-zone table NIXIE reads to show local time from the GPS position (gap G21,
docs/research/FEATURE_GAP_SHACKBOX_OPEN705.md; reader apps/common/tzgps.h).

    python3 -I tools/mktz.py [OUT.BIN] [--data DIR] [--vectors OUT.txt] [--preview OUT.png] [--step 0.25]

Inputs, all public domain, checked by SHA-256:
  * Natural Earth 5.1.x GeoJSON (naturalearthdata.com, github.com/nvkelso/natural-earth-vector): ne_10m_time_zones
    (the standard offset of each place; nautical zones at sea), ne_50m_admin_0_countries (the country, ISO 3166-1),
    ne_50m_admin_1_states_provinces (states of AU, BR, CA, CN, ID, IN, RU, US, ZA). DIR (default
    <work>/research_thirdparty/natural_earth) holds them; they are fetched there when missing.
  * The IANA time-zone database (public domain) as installed in /usr/share/zoneinfo: zone.tab (each zone's country
    and reference point) and each zone's TZif file, whose last line is the POSIX TZ string of its current rule
    (e.g. "CST6CDT,M3.2.0,M11.1.0"). The rules come from there, not from a hand-made list.

Own method (nothing copied from other tools): every cell of an equirectangular grid (STEP degrees, cell centres) is
painted with the country, the state and Natural Earth's standard offset (even-odd fill). A cell in a country with
one IANA zone takes it. In a country with several (with its overseas parts, OVERSEAS) the zone is chosen among the
country's zone.tab reference points, the nearest of the first group that is not empty:
  1. those in the cell's state with the cell's standard offset;
  2. those in the cell's state where Natural Earth shows that offset for most of the state (a region whose law
     changed after Natural Earth's polygons, like Manitoba, still finds its zone);
  3. the country's with that standard offset, of its most common rule there (Arizona's rule is not Texas');
  4. the country's whose Natural Earth offset is the cell's;  5. the state's;  6. the country's.
POLICY changes this where Natural Earth is older than the law: Russia by region, Mexico and Kazakhstan by the nearest
reference point; STRIP zones (border strips narrower than a cell) are never chosen by distance. Sea cells up to COAST
cells from land take the land's zone (harbours left offshore by the 1:50m coast); each reference point's own cell
holds its zone (small islands, cities on a border); the rest of the sea within NEAR cells of land takes the nearer
land run of its row (no extra run); farther out it is "far sea" (255) and the reader uses the nautical zone of the
longitude. Each cell holds the index of its zone's POSIX rule; the rules are stored once each.

Known limits: 0.25 degree cells (about 28 km): near a zone line the answer can be the neighbour's (NIXIE keeps the
manual offset as an override); sub-state lines are as Natural Earth drew them about 2012; POSIX rules hold the
current law only (a later change needs a new NIXTZ.BIN), so Cuba's 2026-27 winter and Palestine's and Morocco's
Ramadan suspensions are not in them.

File layout (little-endian; tzgps.h is the reader):
  0   4  "NXTZ"
  4   1  version 1
  5   1  rules, n (<= 255)
  6   2  columns            8  2  rows            10  2  cell size, 1/100 degree       12  4  the runs' length
  16  28 n  rules: i16 standard offset (minutes east of UTC), i16 daylight offset (= standard: none),
            start: u8 month, u8 week (1-5, 5 = last), u8 weekday (0 = Sunday), u8 0, i16 minutes (local standard time);
            end: the same, i16 minutes (local daylight time); char std[6], char dst[6] (abbreviations, NUL padded)
  ..  2 rows  row offsets (u16, into the runs; identical rows share one copy)
  ..  runs: each row from 180 W eastwards, rows from 90 N southwards; a run is a length byte L (L < 128: L + 1
      cells; else ((L & 127) << 8 | next byte) + 1 cells) and the rule index byte
  ..  4  CRC-32 (IEEE, as zlib) of everything before it"""
import hashlib, json, math, os, struct, sys, urllib.request, zlib

NE_URL = 'https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/'
NE_SHA = {'ne_10m_time_zones.geojson': 'aa52ab97e5f906693f31fe2e625c9d6be78a4e74fcd4142a7261235b355cacfe',
          'ne_50m_admin_0_countries.geojson': '3e458fc036ad0a66411f2c1e6cac49c5d7bfb81cb1123bc513b22511a2b7fdeb',
          'ne_50m_admin_1_states_provinces.geojson': '69a0e06e640b2d505858ae1cb63034e4677f3000b35a98e16312932b98c426b9'}
ZI = '/usr/share/zoneinfo'
COAST = 2                         # sea cells this close to land (cells, 4-neighbour steps) take the land's zone
# countries whose Natural Earth offsets are older than their law: how the zone is chosen there
POLICY = {'RU': 'state',          # zones by region (2014, 2016, 2020 changes): the nearest reference in the region
          'MX': 'nearest',        # 2022: most of Mexico left DST, Chihuahua moved to -6
          'KZ': 'nearest'}        # 2024: one zone, +5
# zones that cover only a border strip, narrower than a cell: never chosen by distance
STRIP = {'America/Matamoros', 'America/Ojinaga', 'America/Ciudad_Juarez'}
# parts of a country that are another country code in zone.tab (Natural Earth draws them as the country)
OVERSEAS = {'FR': ['GF', 'RE', 'MQ', 'GP', 'YT', 'PM', 'BL', 'MF'], 'NL': ['BQ'], 'NO': ['SJ']}
# Natural Earth's country codes that are -99 (disputed areas): the country whose zone applies
ISO_FIX = {'Somaliland': 'SO', 'N. Cyprus': 'CY', 'Siachen Glacier': 'IN'}


def load(d, name):
    p = os.path.join(d, name)
    if not os.path.exists(p):
        os.makedirs(d, exist_ok=True); urllib.request.urlretrieve(NE_URL + name, p)
    b = open(p, 'rb').read()
    if hashlib.sha256(b).hexdigest() != NE_SHA[name]: sys.exit(f'{p}: SHA-256 differs from the Natural Earth copy used')
    return json.loads(b)


def polygons(g):
    if g['type'] == 'Polygon': yield g['coordinates']
    elif g['type'] == 'MultiPolygon': yield from g['coordinates']


class Grid:
    def __init__(self, step):
        self.step = step; self.W = round(360 / step); self.H = round(180 / step)

    def fill(self, layer, poly, value):
        """even-odd fill of one polygon (outer ring + holes) at the cell centres"""
        s, W = self.step, self.W
        lats = [p[1] for r in poly for p in r]
        y0 = max(0, int((90 - max(lats)) / s) - 1); y1 = min(self.H - 1, int((90 - min(lats)) / s) + 1)
        edges = [(r[i], r[(i + 1) % len(r)]) for r in poly for i in range(len(r))]
        for y in range(y0, y1 + 1):
            lat = 90 - (y + 0.5) * s; xs = []
            for (ax, ay), (bx, by) in edges:
                if (ay > lat) != (by > lat): xs.append(ax + (lat - ay) * (bx - ax) / (by - ay))
            xs.sort(); row = layer[y]
            for a, b in zip(xs[0::2], xs[1::2]):
                c0 = max(0, math.ceil((a + 180) / s - 0.5)); c1 = min(W, math.ceil((b + 180) / s - 0.5))
                for c in range(c0, c1): row[c] = value


def posix(tz):
    """the POSIX TZ string at the end of a TZif file (its current rule)"""
    b = open(os.path.join(ZI, tz), 'rb').read()
    return b.rstrip(b'\n').rsplit(b'\n', 1)[1].decode()


def parse_posix(s):
    """'CST6CDT,M3.2.0,M11.1.0' -> (std_min_east, dst_min_east, start, end, std_abbr, dst_abbr);
    start / end = (month, week, weekday, minutes); dst == std and zero transitions when there is no daylight saving"""
    i = 0

    def abbr():
        nonlocal i
        if s[i] == '<': j = s.index('>', i); a = s[i + 1:j]; i = j + 1; return a
        j = i
        while i < len(s) and s[i].isalpha(): i += 1
        return s[j:i]

    def hms(default_sign=1):
        nonlocal i
        sign = 1
        if s[i] in '+-': sign = -1 if s[i] == '-' else 1; i += 1
        parts = [0, 0, 0]; k = 0; j = i
        while i < len(s) and (s[i].isdigit() or s[i] == ':'): i += 1
        for k, p in enumerate(s[j:i].split(':')): parts[k] = int(p)
        return sign * (parts[0] * 60 + parts[1] + parts[2] // 60)

    def rule():
        nonlocal i
        assert s[i] == 'M', s
        j = i + 1
        while i < len(s) and s[i] not in '/,': i += 1
        m, w, d = (int(x) for x in s[j:i].split('.'))
        t = 120
        if i < len(s) and s[i] == '/': i += 1; t = hms()
        return (m, w, d, t)

    std = abbr(); off = -hms(); dst_a = ''; dst = off; st = en = (0, 0, 0, 0)
    if i < len(s) and s[i] != ',':
        dst_a = abbr(); dst = off + 60
        if i < len(s) and s[i] != ',': dst = -hms()
    if i < len(s) and s[i] == ',':
        i += 1; st = rule(); assert s[i] == ','; i += 1; en = rule()
    assert i == len(s), s
    return (off, dst, st, en, std, dst_a)


def dist(a, b):
    la1, lo1, la2, lo2 = (math.radians(v) for v in (a[0], a[1], b[0], b[1]))
    h = math.sin((la2 - la1) / 2) ** 2 + math.cos(la1) * math.cos(la2) * math.sin((lo2 - lo1) / 2) ** 2
    return 2 * math.asin(min(1.0, math.sqrt(h)))


def zone_tab():
    z = []
    for l in open(os.path.join(ZI, 'zone.tab'), encoding='utf-8'):
        if l.startswith('#') or not l.strip(): continue
        cc, co, tz = l.rstrip('\n').split('\t')[:3]
        k = 5 if co[5] in '+-' else 7                       # +DDMM+DDDMM or +DDMMSS+DDDMMSS
        la, lo = co[:k], co[k:]

        def deg(t, dd):
            sg = -1 if t[0] == '-' else 1; t = t[1:]
            v = int(t[:dd]) + int(t[dd:dd + 2]) / 60 + (int(t[dd + 2:dd + 4]) / 3600 if len(t) > dd + 2 else 0)
            return sg * v
        z.append(dict(cc=cc, lat=deg(la, 2), lon=deg(lo, 3), tz=tz, rule=posix(tz)))
    for e in z:
        r = parse_posix(e['rule']); e['std'] = min(r[0], r[1])     # Dublin's "negative DST": the smaller offset
    return z


def tzdata_version():
    try:
        return open(os.path.join(ZI, 'tzdata.zi')).readline().split()[-1]
    except OSError:
        return '?'


def build(step, data):
    g = Grid(step); W, H = g.W, g.H
    tzl = [[None] * W for _ in range(H)]                     # Natural Earth's offset (hours)
    cty = [[None] * W for _ in range(H)]                     # ISO country
    sta = [[None] * W for _ in range(H)]                     # ISO 3166-2 state
    for f in load(data, 'ne_10m_time_zones.geojson')['features']:
        for p in polygons(f['geometry']): g.fill(tzl, p, f['properties']['zone'])
    for f in load(data, 'ne_50m_admin_0_countries.geojson')['features']:
        pr = f['properties']; cc = pr['ISO_A2_EH'] if pr['ISO_A2_EH'] != '-99' else ISO_FIX.get(pr['NAME'])
        if cc:
            for p in polygons(f['geometry']): g.fill(cty, p, cc)
    for f in load(data, 'ne_50m_admin_1_states_provinces.geojson')['features']:
        for p in polygons(f['geometry']): g.fill(sta, p, f['properties']['iso_3166_2'])
    zones = zone_tab(); bycc = {}
    for e in zones: bycc.setdefault(e['cc'], []).append(e)

    def cell_of(lat, lon):
        return min(H - 1, int((90 - lat) / step)), min(W - 1, int((lon + 180) / step))
    for e in zones:                                            # the state each reference point lies in
        y, x = cell_of(e['lat'], e['lon']); e['state'] = sta[y][x]
        e['ne'] = round(tzl[y][x] * 60) if tzl[y][x] is not None else e['std']   # Natural Earth's offset there
    major = {}                                                 # each state's most common Natural Earth offset
    for y in range(H):
        for x in range(W):
            if sta[y][x] and tzl[y][x] is not None:
                c = major.setdefault(sta[y][x], {}); o = round(tzl[y][x] * 60); c[o] = c.get(o, 0) + 1
    for e in zones:                    # a zone in a state: the state's offset in Natural Earth (not a border cell's)
        if e['state'] in major: e['ne'] = max(major[e['state']].items(), key=lambda kv: kv[1])[0]

    def choose(cc, st, off_h, lat, lon):
        z = [e for c in [cc] + OVERSEAS.get(cc, []) for e in bycc.get(c, [])]
        cand = [e for e in z if e['tz'] not in STRIP] or z
        if not cand: return None
        if len(cand) == 1: return cand[0]
        here = (lat, lon); near = lambda L: min(L, key=lambda e: dist(here, (e['lat'], e['lon'])))
        pol = POLICY.get(cc); om = None if off_h is None else round(off_h * 60)
        ins = [e for e in cand if st and e['state'] == st]
        if pol == 'nearest': return near(cand)
        if pol == 'state' and ins: return near(ins)
        same = [e for e in cand if e['std'] == om]
        if same:                       # the country's zones with this offset: those of its most common rule
            n = {}
            for e in same: n[e['rule']] = n.get(e['rule'], 0) + 1
            top = max(n.values()); same = [e for e in same if n[e['rule']] == top]
        for L in ([e for e in ins if e['std'] == om], [e for e in ins if e['ne'] == om], same,
                  [e for e in cand if e['ne'] == om], ins, cand):
            if L: return near(L)

    zid = [[None] * W for _ in range(H)]                      # the chosen zone's POSIX rule per cell
    cache = {}
    for y in range(H):
        lat = 90 - (y + 0.5) * step
        for x in range(W):
            cc = cty[y][x]
            if not cc or cc == 'AQ': continue                    # sea, Antarctica: nautical time
            lon = (x + 0.5) * step - 180
            st = sta[y][x]; k = (cc, st, tzl[y][x], y // 4, x // 4)   # neighbours share the answer (speed)
            if k not in cache:
                e = choose(cc, st, tzl[y][x], lat, lon); cache[k] = e['rule'] if e else None
            zid[y][x] = cache[k]
    for _ in range(COAST):                                     # harbours: grow land zones into the sea
        nxt = [r[:] for r in zid]
        for y in range(H):
            for x in range(W):
                if zid[y][x] is not None: continue
                for yy, xx in ((y, (x - 1) % W), (y, (x + 1) % W), (y - 1, x), (y + 1, x)):
                    if 0 <= yy < H and zid[yy][xx] is not None: nxt[y][x] = zid[yy][xx]; break
        zid = nxt
    for e in zones:                                            # each reference point's own cell holds its zone
        y, x = cell_of(e['lat'], e['lon']); zid[y][x] = e['rule']
    return g, zid, zones


SEA = 255                         # the index of a far-sea cell: the reader takes the nautical zone of the longitude
NEAR = 8                          # sea cells within this many cells (Chebyshev) of land: "any" (cheapest run)


def near_land(zid, W, H, D):
    """True where a land cell is within D cells (rows and columns, the map wraps east-west)"""
    def spread(v, n, wrap):
        out = [False] * n; last = None
        for p in range(2 if wrap else 1):
            for x in range(n):
                if v[x]: last = x + p * n
                if last is not None and x + p * n - last <= D: out[x] = True
        last = None
        for p in range(2 if wrap else 1):
            for x in range(n - 1, -1, -1):
                if v[x]: last = x - p * n
                if last is not None and last - (x - p * n) <= D: out[x] = True
        return out
    h = [spread([v is not None for v in row], W, True) for row in zid]
    cols = [spread([h[y][x] for y in range(H)], H, False) for x in range(W)]
    return [[cols[x][y] for x in range(W)] for y in range(H)]


def finish(g, zid):
    """the cells as written: land zones; near-sea cells take the nearer land run along the row (no new run); far sea
    is SEA"""
    near = near_land(zid, g.W, g.H, NEAR); out = []
    for y, row in enumerate(zid):
        r = [v if v is not None else (None if near[y][x] else SEA) for x, v in enumerate(row)]
        x = 0
        while x < g.W:
            if r[x] is not None: x += 1; continue
            e = x
            while e < g.W and r[e] is None: e += 1
            a = r[x - 1] if x > 0 and r[x - 1] != SEA else None; b = r[e] if e < g.W and r[e] != SEA else None
            for k in range(x, e):
                r[k] = (a if (b is None or k - x < (e - x + 1) // 2) else b) if a is not None else (b if b is not None else SEA)
            x = e
        out.append(r)
    return out


def encode(g, cells):
    rules = sorted(set(r for row in cells for r in row if r != SEA), key=lambda r: (parse_posix(r)[0], r))
    assert len(rules) < SEA, len(rules)
    ri = {r: i for i, r in enumerate(rules)}; ri[SEA] = SEA
    rows, offs, seen = bytearray(), [], {}
    for row in cells:
        b = bytearray(); x = 0
        while x < g.W:
            v = row[x]; n = 1
            while x + n < g.W and row[x + n] == v: n += 1
            L = n - 1
            b += bytes([L]) if L < 128 else bytes([0x80 | L >> 8, L & 255])
            b.append(ri[v]); x += n
        b = bytes(b)
        if b not in seen: seen[b] = len(rows); rows += b
        offs.append(seen[b])
    assert len(rows) < 65536, len(rows)
    hdr = b'NXTZ' + struct.pack('<BBHHHI', 1, len(rules), g.W, g.H, round(g.step * 100), len(rows))
    rb = b''
    for r in rules:
        off, dst, st, en, sa, da = parse_posix(r)
        assert len(sa) <= 5 and len(da) <= 5, r
        rb += struct.pack('<hhBBBBhBBBBh6s6s', off, dst, st[0], st[1], st[2], 0, st[3], en[0], en[1], en[2], 0, en[3],
                          sa.encode(), da.encode())
    body = hdr + rb + b''.join(struct.pack('<H', o) for o in offs) + bytes(rows)
    return body + struct.pack('<I', zlib.crc32(body)), rules


def main():
    a = sys.argv[1:]

    def opt(name, d=None):
        if name in a: i = a.index(name); v = a[i + 1]; del a[i:i + 2]; return v
        return d
    data = opt('--data', '<work>/research_thirdparty/natural_earth')
    vec, pview, step = opt('--vectors'), opt('--preview'), float(opt('--step', '0.25'))
    here = os.path.dirname(os.path.abspath(__file__))
    dst = a[0] if a else os.path.join(here, '..', 'apps', 'nixie', 'NIXTZ.BIN')
    g, zid, zones = build(step, data)
    zid = finish(g, zid)
    b, rules = encode(g, zid)
    open(dst, 'wb').write(b)
    def at(lat, lon):
        return zid[min(g.H - 1, int((90 - lat) / step))][min(g.W - 1, int((lon + 180) / step))]
    sem = lambda r: None if r == SEA else parse_posix(r)[:4]
    hit = [e for e in zones if sem(at(e['lat'], e['lon'])) == sem(e['rule'])]
    miss = [e['tz'] for e in zones if e not in hit]
    print(f'{os.path.basename(dst)}: {g.W} x {g.H} cells of {step} degree, {len(rules)} rules, {len(b)} bytes, '
          f'tzdata {tzdata_version()}, SHA-256 {hashlib.sha256(b).hexdigest()}')
    print(f'zone.tab reference points: {len(hit)} of {len(zones)} get their zone\'s offsets and rule; not: {" ".join(miss)}')
    if vec:                                  # host-test vectors (apps/nixie/test/t_tz.c)
        import datetime, zoneinfo
        ri = {r: k for k, r in enumerate(rules)}
        with open(vec, 'w') as f:
            f.write(f'# tools/mktz.py, tzdata {tzdata_version()}, {len(b)} bytes, SHA-256 {hashlib.sha256(b).hexdigest()}\n'
                    '# P lat lon index (the rule of the cell, 255 = far sea): every zone.tab reference point\n'
                    '# T index unix_minute offset_min is_dst: zoneinfo against each rule, 2027-03-15 to 2031, every'
                    ' 91 days and both sides of each change\n# (Cuba kept summer time until 2027-03-14; the Ramadan'
                    ' suspensions of Palestine from 2032 on are not POSIX rules)\n')
            for e in zones:
                f.write(f"P {e['lat']:.4f} {e['lon']:.4f} {ri.get(at(e['lat'], e['lon']), SEA)} {e['tz']}\n")
            one = {}
            for e in zones: one.setdefault(e['rule'], e['tz'])
            for r in rules:
                tz = zoneinfo.ZoneInfo(one[r]) if r in one else None
                if tz is None:
                    continue
                t0 = int(datetime.datetime(2027, 3, 15, tzinfo=datetime.timezone.utc).timestamp()) // 60
                t1 = int(datetime.datetime(2032, 1, 1, tzinfo=datetime.timezone.utc).timestamp()) // 60
                prev = None
                for t in range(t0, t1, 360):            # every 6 h; and each change found minute by minute
                    d = datetime.datetime.fromtimestamp(t * 60, datetime.timezone.utc).astimezone(tz)
                    o = int(d.utcoffset().total_seconds()) // 60; ds = 1 if d.dst() else 0
                    if prev and prev[1] != o:
                        lo, hi = prev[0], t
                        while hi - lo > 1:
                            m = (lo + hi) // 2
                            dm = datetime.datetime.fromtimestamp(m * 60, datetime.timezone.utc).astimezone(tz)
                            if int(dm.utcoffset().total_seconds()) // 60 == prev[1]: lo = m
                            else: hi = m
                        for u in (lo, hi):
                            du = datetime.datetime.fromtimestamp(u * 60, datetime.timezone.utc).astimezone(tz)
                            f.write(f"T {ri[r]} {u} {int(du.utcoffset().total_seconds()) // 60} {1 if du.dst() else 0}\n")
                    if t % 131040 < 360: f.write(f'T {ri[r]} {t} {o} {ds}\n')      # every 91 days
                    prev = (t, o)
    if pview:
        from PIL import Image
        im = Image.new('RGB', (g.W, g.H)); px = []
        for row in zid:
            for r in row:
                h = zlib.crc32(str(r).encode()) if r != SEA else 0; px.append((h & 255, h >> 8 & 255, h >> 16 & 255))
        im.putdata(px); im.save(pview)

if __name__ == '__main__':
    main()
