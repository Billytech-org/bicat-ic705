# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Clean-room measurement of the Q65 code from the golden TX vectors (tests/golden/q65/tx): data only, no implementation read.
import json
d=json.load(open('<work>/usb-debug-monitor/tests/golden/q65/tx/tx_expected.json'))
M=[m for m in d['messages'] if 'payload' in m]
SYNC=[i for i in range(85) if all(m['tones'][i]==0 for m in M)]
DATA=[i for i in range(85) if i not in SYNC]
def info(m):
    p=int(m['payload'],16); bits=bin(p)[2:].zfill(80)[:78]
    return [int(bits[6*k:6*k+6],2) for k in range(13)]
def cw(m): return [m['tones'][i]-1 for i in DATA]
X=[info(m) for m in M]; C=[cw(m) for m in M]
def gf(poly):
    exp=[0]*126; log=[0]*64; v=1
    for i in range(63):
        exp[i]=v; log[v]=i; v<<=1
        if v&64: v^=poly
    for i in range(63,126): exp[i]=exp[i-63]
    if len(set(exp[:63]))!=63: return None
    def mul(a,b): return 0 if a==0 or b==0 else exp[log[a]+log[b]]
    def div(a,b): return 0 if a==0 else exp[(log[a]-log[b])%63]
    return mul,div
