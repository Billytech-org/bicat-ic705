#!/usr/bin/env python3
"""tx_expected.json inputs -> plain text for txtest (one 'case' block per case). Data conversion only."""
import json, sys
T = json.load(open(sys.argv[1]))
for c in T['cases']:
    i = c['input']
    print('case', c['name'], c['mode'])
    for k in ('cc', 'src', 'dst', 'nac', 'ran'):
        if k in i: print('p', k, i[k])
    for k in ('call', 'to'):
        if k in i: print('s', k, i[k])
    for v in i['voice']:
        print('v', ''.join(v) if isinstance(v, list) else v)
    print('end')
