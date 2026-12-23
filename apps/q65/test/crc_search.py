# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Clean-room measurement of the Q65 code from the golden TX vectors (tests/golden/q65/tx): data only, no implementation read.
from q65load import *
mul,div=gf(0x43)
P=[c[13:] for c in C]
def d(k): return [P[m][k]^(P[m][k-1] if k>0 else 0) for m in range(len(M))]
A=[d(7),d(32),d(45)]; B=[d(0),d(23),d(35)]
def bitseqs(m, variant):
    x=X[m]
    if variant=='msb78': return [(s>>(5-j))&1 for s in x for j in range(6)]
    if variant=='msb77': return [(s>>(5-j))&1 for s in x for j in range(6)][:77]
    if variant=='lsb78': return [(s>>j)&1 for s in x for j in range(6)]
    if variant=='msb78r': return [(s>>(5-j))&1 for s in x[::-1] for j in range(6)]
    if variant=='lsb78r': return [(s>>j)&1 for s in x[::-1] for j in range(6)]
def crc(bits, poly, aug):
    r=0
    for b in bits:
        fb=((r>>11)&1)^b if not aug else (r>>11)&1
        r=((r<<1)&0xfff)
        if aug: r|=b
        if fb: r^=poly
    if aug:
        for _ in range(12):
            fb=(r>>11)&1; r=(r<<1)&0xfff
            if fb: r^=poly
    return r
def rev12(v): return int(bin(v)[2:].zfill(12)[::-1],2)
n=len(M)
for var in ['msb78','msb77','lsb78','msb78r','lsb78r']:
    bs=[bitseqs(m,var) for m in range(n)]
    for poly in range(1,4096,2):
        cs=[crc(b,poly,False) for b in bs]
        for ia in range(3):
          for ib in range(3):
            for order in range(4):
                vals=[]
                for m in range(n):
                    a,b=A[ia][m],B[ib][m]
                    if order==0: v=(a<<6)|b
                    elif order==1: v=(b<<6)|a
                    elif order==2: v=rev12((a<<6)|b)
                    else: v=rev12((b<<6)|a)
                    vals.append(v)
                xs=set(vals[m]^cs[m] for m in range(n))
                if len(xs)==1: print('HIT',var,hex(poly),ia,ib,order,hex(xs.pop()))
