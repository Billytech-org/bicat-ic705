# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Clean-room measurement of the Q65 code from the golden TX vectors (tests/golden/q65/tx): data only, no implementation read.
from q65load import *
mul,div=gf(0x43)
P=[c[13:] for c in C]
def crc12(x):  # reflected, poly 0xF01, symbols LSB first
    r=0
    for s in x:
        for j in range(6):
            fb=(r^(s>>j))&1; r>>=1
            if fb: r^=0xF01
    return r
XX=[x+[crc12(x)&63, crc12(x)>>6] for x in X]
tab=[]
for k in range(50):
    dk=[P[m][k]^(P[m][k-1] if k>0 else 0) for m in range(len(M))]
    found=[]
    for i in range(15):
        r=set(div(dk[m],XX[m][i]) if XX[m][i] else ('z' if dk[m]==0 else 'bad') for m in range(len(M)))
        r.discard('z')
        if len(r)==1 and 'bad' not in r: found.append((i,r.pop()))
    assert len(found)==1,(k,found)
    tab.append(found[0])
print(tab)
def enc(x):
    xx=x+[crc12(x)&63, crc12(x)>>6]; p=0; out=list(x)
    for i,w in tab: p^=mul(w,xx[i]); out.append(p)
    return out
assert all(enc(X[m])==C[m] for m in range(len(M)))
print('encoder ok')
import collections
print(sorted(collections.Counter(i for i,w in tab).items()))
