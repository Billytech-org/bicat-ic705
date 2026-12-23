#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Runs q65dec on every golden input (settings from expected.json) and writes the checker's candidate JSON.
#   run_dec.py q65dec_binary golden_dir out.json
import json, subprocess, sys, os
from multiprocessing.pool import ThreadPool
exe, gdir, outp = sys.argv[1:4]
G = json.load(open(os.path.join(gdir, 'expected.json')))
def one(e):
    r = subprocess.run([exe, os.path.join(gdir, e['file']), str(e['period']), str(e['sub']), str(e['txhz']), str(e['deep'])],
                       capture_output=True, text=True)
    d = [json.loads(l) for l in r.stdout.splitlines() if l.startswith('{')]
    return dict(file=e['file'], decodes=d, log=r.stderr)
res = ThreadPool(8).map(one, G['files'])
json.dump(dict(files=[{k: v for k, v in x.items() if k != 'log'} for x in res]), open(outp, 'w'), indent=1)
for x in res:
    if '-v' in sys.argv: print(x['file'], x['log'].strip().replace('\n', ' | '))
