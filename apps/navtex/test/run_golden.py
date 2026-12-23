#!/usr/bin/env python3
"""Runs nvxhost on every golden NAVTEX input and writes the checker's JSON.
  run_golden.py [out.json]     (then: python3 tests/golden/check.py navtex out.json)
SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander"""
import json, os, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
GOLD = os.environ.get('NAVTEX_GOLDEN', '<work>/usb-debug-monitor/tests/golden/navtex')
exe = os.path.join(HERE, 'nvxhost')
subprocess.check_call(['gcc', '-O2', '-Wall', '-o', exe, os.path.join(HERE, 'nvxhost.c')])
G = json.load(open(os.path.join(GOLD, 'expected.json')))
res = []
for e in G['files']:
    t = subprocess.run([exe, os.path.join(GOLD, e['file']), str(e.get('rev', 0))], capture_output=True, text=True).stdout
    res.append(dict(file=e['file'], text=t))
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'navtex_cand.json')
json.dump(dict(app='navtex', files=res), open(out, 'w'), indent=1)
print('wrote', out)
