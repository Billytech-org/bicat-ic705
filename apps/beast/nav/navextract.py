#!/usr/bin/env python3
"""BillyBEAST-NAV step 1: OpenStreetMap extracts (.osm.pbf) -> car road graph (junction to junction) for navch.

  PYTHONPATH=<work>/tools/pylib_nav navextract.py OUTDIR state1.osm.pbf [state2 ...]

Keeps car roads (motorway .. residential, links, unclassified, living_street; not service / track / private / no
access), one-way (oneway=yes/-1, roundabouts, motorways), speed (maxspeed, else a default per class), name or ref.
Ways are split at junctions (nodes shared by ways) and at way ends. Output (little endian):
  nodes.bin  N x (int32 lat_e6, int32 lon_e6)
  edges.bin  M x (u32 from, u32 to, u32 time_ds, u32 len_m, u32 name, u32 geom_off, u16 geom_n, u8 cls, u8 dir)
             dir: 1 forward allowed, 2 backward allowed (3 both); geometry = geom_n points including both ends
  geom.bin   int32 lat_e6, lon_e6 pairs;  names.txt one name per line (line number = name id; 0 = no name)
Data (c) OpenStreetMap contributors, ODbL. """
import sys, os, struct, math, array, re, gc
import osmium

CLS = {'motorway': 0, 'trunk': 1, 'primary': 2, 'secondary': 3, 'tertiary': 4, 'unclassified': 5, 'residential': 6,
       'living_street': 7, 'motorway_link': 8, 'trunk_link': 9, 'primary_link': 10, 'secondary_link': 11, 'tertiary_link': 12}
KMH = [105, 90, 75, 65, 55, 45, 40, 15, 65, 55, 50, 45, 40]           # default speeds per class (US roads)

def maxspeed(v):
    if not v: return None
    m = re.match(r'\s*(\d+(?:\.\d+)?)\s*(mph)?', v)
    if not m: return None
    s = float(m.group(1)); return s * 1.609344 if (m.group(2) or 'mph' in v) else s

class H(osmium.SimpleHandler):
    """car ways -> self.ways [(cls, dir, kmh, name, refs, latlon)], refs array('q') of node ids, latlon array('i')
    of lat_e6, lon_e6 pairs: about 16 B a point (a Python tuple per point was ~170 B: 4.75 GB for SE4)"""
    def __init__(self, seen):
        super().__init__(); self.seen = seen; self.ways = []
    def way(self, w):
        if w.id in self.seen: return
        t = w.tags; hw = t.get('highway')
        if hw not in CLS: return
        acc = t.get('motor_vehicle') or t.get('motorcar') or t.get('vehicle') or t.get('access')
        if acc in ('no', 'private', 'agricultural', 'forestry', 'delivery', 'customers', 'destination_no'): return
        if t.get('area') == 'yes': return
        c = CLS[hw]; ow = t.get('oneway', '')
        d = 3
        if ow in ('yes', 'true', '1') or t.get('junction') in ('roundabout', 'circular') or (hw == 'motorway' and ow != 'no'): d = 1
        elif ow == '-1': d = 2
        spd = maxspeed(t.get('maxspeed')) or KMH[c]
        name = t.get('name') or t.get('ref') or ''
        if t.get('ref') and t.get('name') and c <= 2: name = f"{t.get('ref')} {t.get('name')}"
        refs = array.array('q'); ll = array.array('i')
        try:
            for n in w.nodes:
                loc = n.location; ll.append(int(round(loc.lat * 1e6))); ll.append(int(round(loc.lon * 1e6))); refs.append(n.ref)
        except osmium.InvalidLocationError: return
        if len(refs) < 2: return
        self.seen.add(w.id); self.ways.append((c, d, spd, sys.intern(name), refs, ll))

NBUCKET = 16

def junctions(ways):
    """node ids used twice or more (a way's end counts twice): where ways are split. Counted per bucket of ids, so
    only 1/NBUCKET of the counts is in a dict at a time (a dict of every node id was 1.5 GB for SE4)"""
    bk = [array.array('q') for _ in range(NBUCKET)]
    for w in ways:
        refs = w[4]; last = len(refs) - 1
        for k, r in enumerate(refs):
            b = bk[r % NBUCKET]; b.append(r)
            if k == 0 or k == last: b.append(r)
    J = set()
    for i in range(NBUCKET):
        cnt = {}
        for r in bk[i]: cnt[r] = cnt.get(r, 0) + 1
        bk[i] = None
        J.update(r for r, n in cnt.items() if n >= 2)
        del cnt
    return J

def main():
    gc.disable()                                  # millions of small objects, no cycles: the collector only costs time
    out = sys.argv[1]; os.makedirs(out, exist_ok=True)
    seen, ways = set(), []
    for f in sys.argv[2:]:
        h = H(seen); h.apply_file(f, locations=True, idx='flex_mem', filters=[osmium.filter.KeyFilter('highway')])
        ways += h.ways
        print(f'{os.path.basename(f)}: {len(h.ways)} car ways', flush=True)
    seen = None
    J = junctions(ways)
    nodeid = {}; lat = array.array('i'); lon = array.array('i')
    names = {'': 0}; nl = ['']
    E = open(os.path.join(out, 'edges.bin'), 'wb'); G = open(os.path.join(out, 'geom.bin'), 'wb'); goff = 0; ne = 0
    def nid_of(n, la, lo):
        i = nodeid.get(n)
        if i is None: i = nodeid[n] = len(lat); lat.append(la); lon.append(lo)
        return i
    cos, hypot, pack = math.cos, math.hypot, struct.pack
    for wi in range(len(ways)):
        c, d, spd, name, refs, ll = ways[wi]; ways[wi] = None        # free each way's points once it is written
        if name not in names: names[name] = len(nl); nl.append(name)
        nm = names[name]; start = 0; n = len(refs)
        for k in range(1, n):
            if k == n - 1 or refs[k] in J:
                L = 0.0
                for j in range(start, k):
                    la1, lo1, la2, lo2 = ll[2 * j], ll[2 * j + 1], ll[2 * j + 2], ll[2 * j + 3]
                    dy = (la2 - la1) * 0.11119; dx = (lo2 - lo1) * 0.11119 * cos(la1 * 1.745329e-8); L += hypot(dx, dy)
                u = nid_of(refs[start], ll[2 * start], ll[2 * start + 1]); v = nid_of(refs[k], ll[2 * k], ll[2 * k + 1])
                if u != v:
                    t = int(L / (spd / 3.6) * 10 + 0.5) or 1
                    E.write(pack('<6IHBB', u, v, t, int(L + 0.5), nm, goff, k + 1 - start, c, d)); ne += 1
                    G.write(ll[2 * start:2 * k + 2].tobytes()); goff += k + 1 - start
                start = k
    E.close(); G.close()
    with open(os.path.join(out, 'nodes.bin'), 'wb') as f:
        nb = array.array('i', bytes(8 * len(lat))); nb[0::2] = lat; nb[1::2] = lon; f.write(nb.tobytes())
    with open(os.path.join(out, 'names.txt'), 'w', encoding='utf-8') as f: f.write('\n'.join(n.replace('\n', ' ') for n in nl) + '\n')
    print(f'graph: {len(lat)} junction nodes, {ne} edges, {goff} geometry points, {len(nl)} names')

if __name__ == '__main__':
    main()
