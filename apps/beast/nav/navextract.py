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
import sys, os, struct, math, array, re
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
        try: pts = [(n.ref, int(round(n.location.lat * 1e6)), int(round(n.location.lon * 1e6))) for n in w.nodes]
        except osmium.InvalidLocationError: return
        if len(pts) < 2: return
        self.seen.add(w.id); self.ways.append((c, d, spd, name, pts))

def main():
    out = sys.argv[1]; os.makedirs(out, exist_ok=True)
    seen, ways = set(), []
    for f in sys.argv[2:]:
        h = H(seen); h.apply_file(f, locations=True, idx='flex_mem'); ways += h.ways
        print(f'{os.path.basename(f)}: {len(h.ways)} car ways', flush=True)
    cnt = {}
    for c, d, spd, name, pts in ways:
        for k, (nid, la, lo) in enumerate(pts):
            cnt[nid] = cnt.get(nid, 0) + (2 if k in (0, len(pts) - 1) else 1)
    nodeid = {}; lat = array.array('i'); lon = array.array('i')
    names = {'': 0}; nl = ['']
    E = open(os.path.join(out, 'edges.bin'), 'wb'); G = open(os.path.join(out, 'geom.bin'), 'wb'); goff = 0; ne = 0
    def nid_of(n, la, lo):
        i = nodeid.get(n)
        if i is None: i = nodeid[n] = len(lat); lat.append(la); lon.append(lo)
        return i
    for c, d, spd, name, pts in ways:
        if name not in names: names[name] = len(nl); nl.append(name)
        nm = names[name]; start = 0
        for k in range(1, len(pts)):
            if k == len(pts) - 1 or cnt[pts[k][0]] >= 2:
                seg = pts[start:k + 1]; L = 0.0
                for (a, la1, lo1), (b, la2, lo2) in zip(seg, seg[1:]):
                    dy = (la2 - la1) * 0.11119; dx = (lo2 - lo1) * 0.11119 * math.cos(la1 * 1.745329e-8); L += math.hypot(dx, dy)
                u = nid_of(*seg[0]); v = nid_of(*seg[-1])
                if u != v:
                    t = int(L / (spd / 3.6) * 10 + 0.5) or 1
                    E.write(struct.pack('<6IHBB', u, v, t, int(L + 0.5), nm, goff, len(seg), c, d)); ne += 1
                    G.write(array.array('i', [x for p in seg for x in (p[1], p[2])]).tobytes()); goff += len(seg)
                start = k
    E.close(); G.close()
    with open(os.path.join(out, 'nodes.bin'), 'wb') as f:
        for a, b in zip(lat, lon): f.write(struct.pack('<ii', a, b))
    with open(os.path.join(out, 'names.txt'), 'w', encoding='utf-8') as f: f.write('\n'.join(n.replace('\n', ' ') for n in nl) + '\n')
    print(f'graph: {len(lat)} junction nodes, {ne} edges, {goff} geometry points, {len(nl)} names')

if __name__ == '__main__':
    main()
