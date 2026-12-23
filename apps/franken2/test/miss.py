#!/usr/bin/env python3
"""List truth frames the candidate missed / false decodes for one golden id (analysis helper)."""
import json, sys
sys.path.insert(0, '<work>/usb-debug-monitor/tests/golden')
import check
G = json.load(open('<work>/usb-debug-monitor/tests/golden/franken/expected.json'))
C = {}
for l in open(sys.argv[1]):
    e = json.loads(l); C[e['id']] = e
for e in G['files']:
    if e['id'] not in C or (len(sys.argv) > 2 and e['id'] != sys.argv[2]): continue
    T = G['truth'][e['truth']] if e.get('truth') else []
    c = C[e['id']]
    m = check.fr_match(c['decodes'], T, e['rate']); cur = check.fr_match(e['decodes'], T, e['rate'])
    got = {i for i, b, d in m if i is not None}; cg = {i for i, b, d in cur if i is not None}
    fal = [d for (i, b, du), d in zip(m, c['decodes']) if i is None]
    print(e['id'], 'cand', len(got), 'cur', len(cg), 'false', len(fal), 'missing-vs-cur', sorted(cg - got)[:30])
    if len(sys.argv) > 2:
        for i in sorted(set(range(len(T))) - got): print('  miss', i, T[i]['mode'], T[i]['type'], T[i]['pos24'])
        for d in fal: print('  false', d['mode'], d['pos'], d.get('fields'))
