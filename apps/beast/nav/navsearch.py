#!/usr/bin/env python3
"""BillyBEAST-NAV search index: places + points of interest (OpenStreetMap) and street addresses (US Census TIGER
ADDRFEAT house-number ranges) -> SEARCH.NAV for the SD card.

  PYTHONPATH=<work>/tools/pylib_nav navsearch.py OUT.NAV TIGERDIR state.osm.pbf[:ST] ...
  e.g. navsearch.py SEARCH.NAV tiger alabama-latest.osm.pbf:AL mississippi-latest.osm.pbf:MS ...

SEARCH.NAV (little endian):
  header 64: "BSRC" u32 ver=1, nrec, off_rec, off_text, off_rng, nrng, poi grid: i32 lat0 lon0 u32 cell nx ny off_cells
             off_poi npoi
  records nrec x 64, sorted by key: char key[36] (normalised, NUL padded), u8 type (1 place, 2 poi, 3 street, 4 zip),
             u8 cat (poi category / place rank 1 city .. 4 hamlet), u16 pad, i32 lat_e6, lon_e6, u32 text (offset into
             the text pool: display line), u32 rng (first range), u32 nrng
  text pool  NUL-terminated display lines ("Main St, Huntsville AL 35801")
  ranges     24 B: u32 from, u32 to (house numbers; from > to allowed), i32 lat1, lon1, lat2, lon2 (the side's ends);
             bit31 of 'from' set: odd/even parity applies (from and to share parity)
  poi grid   cells nx*ny+1 x u32 (start index), pois 16 B: u8 cat, u8 pad[3], i32 lat, lon, u32 text
Key normalisation (navsearch.h does the same): upper case, anything but A-Z 0-9 = space, words through ABBR.
Data: (c) OpenStreetMap contributors, ODbL; TIGER/Line (US Census Bureau, public domain). """
import sys, os, re, struct, zipfile, io, math, glob, collections, gc
import osmium, shapefile

ABBR = {'STREET': 'ST', 'AVENUE': 'AVE', 'ROAD': 'RD', 'DRIVE': 'DR', 'BOULEVARD': 'BLVD', 'LANE': 'LN', 'COURT': 'CT',
        'CIRCLE': 'CIR', 'PLACE': 'PL', 'PARKWAY': 'PKWY', 'HIGHWAY': 'HWY', 'TRAIL': 'TRL', 'TERRACE': 'TER', 'NORTH': 'N',
        'SOUTH': 'S', 'EAST': 'E', 'WEST': 'W', 'NORTHEAST': 'NE', 'NORTHWEST': 'NW', 'SOUTHEAST': 'SE', 'SOUTHWEST': 'SW',
        'COUNTY': 'CO', 'MOUNT': 'MT', 'FORT': 'FT', 'EXPRESSWAY': 'EXPY', 'FREEWAY': 'FWY', 'POINT': 'PT', 'SQUARE': 'SQ',
        'CROSSING': 'XING', 'RIDGE': 'RDG', 'CREEK': 'CRK', 'COVE': 'CV', 'MOUNTAIN': 'MTN', 'CENTER': 'CTR', 'PLAZA': 'PLZ',
        'HEIGHTS': 'HTS', 'SPRINGS': 'SPGS', 'LAKE': 'LK', 'VALLEY': 'VLY', 'HOLLOW': 'HOLW', 'ALLEY': 'ALY', 'BRIDGE': 'BRG',
        'CR': 'CO RD', 'STATE': 'ST', 'ROUTE': 'RTE', 'SAINT': 'ST', 'INTERSTATE': 'I'}
def norm(s):
    w = re.sub(r'[^A-Z0-9]+', ' ', s.upper()).split()
    return ' '.join(ABBR.get(x, x) for x in w)

# POI categories (radio: navsearch.h CAT words)
def poi_cat(t):
    a, sh, tu, hw, ae = t.get('amenity'), t.get('shop'), t.get('tourism'), t.get('highway'), t.get('aeroway')
    if a == 'fuel': return 1
    if a in ('restaurant', 'fast_food'): return 2
    if a == 'cafe': return 3
    if tu in ('hotel', 'motel', 'guest_house', 'hostel'): return 4
    if a == 'hospital': return 5
    if a == 'pharmacy': return 6
    if a == 'police': return 7
    if sh in ('supermarket', 'convenience', 'grocery'): return 9
    if tu in ('camp_site', 'caravan_site'): return 10
    if hw in ('rest_area', 'services'): return 11
    if a in ('bank', 'atm'): return 12
    if a == 'charging_station': return 13
    if a == 'fire_station': return 14
    if ae == 'aerodrome': return 15
    if tu in ('museum', 'attraction', 'viewpoint'): return 16
    if sh: return 17                                           # any other named shop (name search: "Walmart")
    if a in ('post_office', 'library', 'townhall', 'clinic', 'doctors', 'school', 'college', 'university'): return 18
    return 0
CATN = {1: 'fuel', 2: 'food', 3: 'coffee', 4: 'lodging', 5: 'hospital', 6: 'pharmacy', 7: 'police', 9: 'grocery', 10: 'camping',
        11: 'rest area', 12: 'bank / ATM', 13: 'EV charging', 14: 'fire station', 15: 'airport', 16: 'sight', 17: 'shop', 18: 'public'}
PRANK = {'city': 1, 'town': 2, 'village': 3, 'hamlet': 4}

class OSM(osmium.SimpleHandler):
    def __init__(s, st):
        super().__init__(); s.st = st; s.places = []; s.pois = []
    def _poi(s, t, la, lo):
        c = poi_cat(t)
        if c and t.get('name'): s.pois.append((c, t['name'], la, lo, s.st))
        elif c in (1, 11, 13, 15) and not t.get('name'): s.pois.append((c, t.get('brand') or CATN[c], la, lo, s.st))
    def node(s, n):
        t = n.tags
        if not n.location.valid(): return
        la, lo = int(round(n.location.lat * 1e6)), int(round(n.location.lon * 1e6))
        if t.get('place') in PRANK and t.get('name'): s.places.append((t['name'], PRANK[t['place']], la, lo, s.st))
        s._poi(t, la, lo)
    def way(s, w):
        t = w.tags
        if not poi_cat(t): return
        try: pts = [(n.location.lat, n.location.lon) for n in w.nodes]
        except osmium.InvalidLocationError: return
        if pts: s._poi(t, int(sum(p[0] for p in pts) / len(pts) * 1e6), int(sum(p[1] for p in pts) / len(pts) * 1e6))

class Grid:                                       # nearest place
    def __init__(s, places, cell=0.2):
        s.c = cell; s.g = collections.defaultdict(list)
        for p in places:
            if p[1] <= 3: s.g[(int(p[2] / 1e6 / cell), int(p[3] / 1e6 / cell))].append(p)
    def near(s, la, lo):
        cy, cx = int(la / 1e6 / s.c), int(lo / 1e6 / s.c); best, bd = None, 1e18; k = math.cos(la / 1e6 * math.pi / 180)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for p in s.g.get((cy + dy, cx + dx), ()):
                    d = (p[2] - la) ** 2 + ((p[3] - lo) * k) ** 2 + (p[1] - 1) * 2.5e9   # bigger towns win close calls
                    if d < bd: bd, best = d, p
        return best

from navpack import STATES                    # every state: FIPS -> postal code (TIGER file names carry the FIPS)
STFIPS = {f: p for f, p in STATES.values()}

# only objects with one of these keys reach Python (poi_cat and the place test read nothing else): the node callback
# for every node of the extract was 95% of this step (Mississippi 123 s -> 7 s, the same places and POIs)
KEYS = ('place', 'amenity', 'shop', 'tourism', 'highway', 'aeroway')
RNG = struct.Struct('<IIiiii')

def main():
    gc.disable()                                  # millions of small objects, no cycles: the collector only costs time
    out, tdir = sys.argv[1], sys.argv[2]; places, pois = [], []
    for a in sys.argv[3:]:
        f, st = a.split(':'); h = OSM(st); h.apply_file(f, locations=True, idx='flex_mem', filters=[osmium.filter.KeyFilter(*KEYS)])
        places += h.places; pois += h.pois; print(f'{os.path.basename(f)}: {len(h.places)} places, {len(h.pois)} pois', flush=True)
    near = Grid(places)
    # ---- TIGER: street sides grouped by (name, zip)
    groups = collections.defaultdict(bytearray)  # (key, name, zip, st) -> ranges, packed (24 B each, not a tuple)
    for z in sorted(glob.glob(os.path.join(tdir, 'tl_*_addrfeat.zip'))):
        st = STFIPS.get(os.path.basename(z)[8:10], '');
        zz = zipfile.ZipFile(z); nm = zz.namelist(); b = lambda e: io.BytesIO(zz.read([n for n in nm if n.endswith(e)][0]))
        r = shapefile.Reader(shp=b('.shp'), dbf=b('.dbf'), shx=b('.shx'))
        fl = [f[0] for f in r.fields[1:]]; I = {k: fl.index(k) for k in ('FULLNAME', 'LFROMHN', 'LTOHN', 'RFROMHN', 'RTOHN', 'ZIPL', 'ZIPR', 'PARITYL', 'PARITYR')}
        for sr in r.iterShapeRecords():
            rec, pts = sr.record, sr.shape.points
            name = rec[I['FULLNAME']]
            if not name or len(pts) < 2: continue
            la1, lo1, la2, lo2 = int(pts[0][1] * 1e6), int(pts[0][0] * 1e6), int(pts[-1][1] * 1e6), int(pts[-1][0] * 1e6)
            for side in 'LR':
                f, t = rec[I[side + 'FROMHN']], rec[I[side + 'TOHN']]
                if not (f.isdigit() and t.isdigit()): continue
                par = rec[I['PARITY' + side]] in ('O', 'E')
                zp = rec[I['ZIP' + side]] or ''
                groups[(norm(name), name, zp, st)] += RNG.pack(int(f) | (0x80000000 if par else 0), int(t), la1, lo1, la2, lo2)
        print(os.path.basename(z), len(groups), flush=True)
    # ---- records
    text = bytearray(); recs = []; rng = bytearray(); nr = 0
    def T(s):
        o = len(text); text.extend(s.encode('utf-8', 'replace')[:60] + b'\0'); return o
    zips = collections.defaultdict(list)
    for (key, name, zp, st), rb in groups.items():
        rr = list(RNG.iter_unpack(rb))
        la = sum(r[2] + r[4] for r in rr) // (2 * len(rr)); lo = sum(r[3] + r[5] for r in rr) // (2 * len(rr))
        p = near.near(la, lo); town = f', {p[0]}' if p else ''
        rr.sort(key=lambda r: min(r[0] & 0x7fffffff, r[1]))
        recs.append((key, 3, 0, la, lo, T(f'{name}{town} {st} {zp}'.strip()), nr, len(rr)))
        for r in rr: rng.extend(RNG.pack(*r)); nr += 1
        if zp: zips[zp].append((la, lo, st))
    for zp, l in zips.items():
        la = sum(x[0] for x in l) // len(l); lo = sum(x[1] for x in l) // len(l); p = near.near(la, lo)
        recs.append((zp, 4, 0, la, lo, T(f'ZIP {zp}' + (f', {p[0]} {l[0][2]}' if p else '')), 0, 0))
    for name, rank, la, lo, st in places:
        recs.append((norm(name), 1, rank, la, lo, T(f'{name}, {st} ({ {1: "city", 2: "town", 3: "village", 4: "hamlet"}[rank]})'), 0, 0))
    for c, name, la, lo, st in pois:
        p = near.near(la, lo)
        recs.append((norm(name), 2, c, la, lo, T(f'{name}' + (f', {p[0]}' if p else '') + f' {st} ({CATN[c]})'), 0, 0))
    recs = [r for r in recs if r[0]]
    recs.sort(key=lambda r: (r[0][:35], r[1]))
    # ---- poi grid (0.1 deg)
    la0 = min(p[2] for p in pois); lo0 = min(p[3] for p in pois); cell = 100000
    nx = (max(p[3] for p in pois) - lo0) // cell + 1; ny = (max(p[2] for p in pois) - la0) // cell + 1
    cells = collections.defaultdict(list)
    poi_text = {}
    for r in recs:
        if r[1] == 2: poi_text[(r[3], r[4], r[2])] = r[5]
    for c, name, la, lo, st in pois:
        cells[((la - la0) // cell) * nx + (lo - lo0) // cell].append((c, la, lo, poi_text.get((la, lo, c), 0)))
    # ---- write
    hdr = 64; off_rec = hdr; off_text = off_rec + 64 * len(recs); off_rng = (off_text + len(text) + 7) & ~7
    off_cells = off_rng + len(rng); off_poi = off_cells + 4 * (nx * ny + 1)
    with open(out, 'wb') as f:
        f.write(struct.pack('<4sIIIIIIiiIIIIII', b'BSRC', 1, len(recs), off_rec, off_text, off_rng, nr, la0, lo0, cell, nx, ny, off_cells, off_poi, len(pois)))
        f.write(b'\0' * (hdr - f.tell()))
        for key, typ, cat, la, lo, t, r0, rn in recs:
            f.write(struct.pack('<36sBBHiiIII', key.encode()[:35], typ, cat, 0, la, lo, off_text + t, r0, rn) + b'\0' * 4)
        f.write(text); f.write(b'\0' * (off_rng - off_text - len(text))); f.write(rng)
        start = 0; cs = []
        for i in range(nx * ny): cs.append(start); start += len(cells.get(i, ()))
        cs.append(start); f.write(struct.pack(f'<{len(cs)}I', *cs))
        for i in range(nx * ny):
            for c, la, lo, t in cells.get(i, ()): f.write(struct.pack('<BxxxiiI', c, la, lo, off_text + t if t else 0))
    print(f'{out}: {len(recs)} records ({sum(1 for r in recs if r[1]==3)} streets, {len(zips)} zips, {len(places)} places, {len(pois)} pois), '
          f'{nr} address ranges, {os.path.getsize(out) / 1e6:.1f} MB')

if __name__ == '__main__':
    main()
