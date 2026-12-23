#!/usr/bin/env python3
"""Compare BillyBEAST's parser with Dire Wolf's decode_aprs on the same frames (hex, one per line).
usage: compare_dw.py FRAMES.hex [DIREWOLF_DIR]   (needs test/beast_decode built; Dire Wolf's decode_aprs in DIREWOLF_DIR)"""
import sys, re, subprocess, os
H = os.path.dirname(os.path.abspath(__file__))
hexf = sys.argv[1]; DW = sys.argv[2] if len(sys.argv) > 2 else '<scratch>'
ours = subprocess.run([f'{H}/beast_decode', '-n', '-d', f'{H}/../BEASTDEV.TXT'], stdin=open(hexf), capture_output=True, text=True).stdout.splitlines()
dw = subprocess.run([f'{DW}/decode_aprs'], stdin=open(hexf), capture_output=True, cwd=DW).stdout.decode('latin-1')
dw = re.sub(r'\x1b\[[0-9;]*[mJ]', '', dw)
blocks = re.split(r'\n(?=[0-9a-f]{2}( [0-9a-f]{2})+\n)', '\n' + dw)
blocks = [b for b in dw.split('\n\n') if '--- AX.25 frame ---' in b]
pos_re = re.compile(r'^([NS]) (\d+) ([\d.]+), ([EW]) (\d+) ([\d.]+)(.*)$', re.M)
def dwfields(b):
    m = pos_re.search(b); r = {}
    if m:
        la = (int(m.group(2)) + float(m.group(3)) / 60) * (1 if m.group(1) == 'N' else -1)
        lo = (int(m.group(5)) + float(m.group(6)) / 60) * (1 if m.group(4) == 'E' else -1)
        r['pos'] = (la, lo); rest = m.group(7)
        s = re.search(r'(\d+) km/h', rest); c = re.search(r'course (\d+)', rest); a = re.search(r'alt (-?\d+) m', rest)
        if s: r['spd'] = int(s.group(1))
        if c: r['crs'] = int(c.group(1)) % 360
        if a: r['alt'] = int(a.group(1))
    return r
stats = dict(frames=0, pos_both=0, pos_only_dw=0, pos_only_ours=0, pos_diff=0, spd_diff=0, crs_diff=0, alt_diff=0, alt_only_dw=0, alt_only_ours=0)
issues = []
for i, (o, b) in enumerate(zip(ours, blocks)):
    stats['frames'] += 1
    f = o.split('|'); d = dwfields(b); tnc2 = next((l for l in b.splitlines() if '>' in l and ':' in l and not l.startswith(' ')), '')
    have = bool(f[2])
    if have and 'pos' in d:
        stats['pos_both'] += 1
        def parse(s):
            h, dg, mn = s.split(); v = int(dg) + float(mn) / 60; return v if h in 'NE' else -v
        la, lo = parse(f[2]), parse(f[3])
        if abs(la - d['pos'][0]) > 2e-5 or abs(lo - d['pos'][1]) > 2e-5: stats['pos_diff'] += 1; issues.append(('pos', tnc2, f[2:4], d['pos']))
        if 'spd' in d and f[4] and abs(int(f[4]) - d['spd']) > 1: stats['spd_diff'] += 1; issues.append(('spd', tnc2, f[4], d['spd']))
        if 'crs' in d and f[5] and int(f[5]) % 360 != d['crs']: stats['crs_diff'] += 1; issues.append(('crs', tnc2, f[5], d['crs']))
        if 'alt' in d and f[6] and abs(int(f[6]) - d['alt']) > 1: stats['alt_diff'] += 1; issues.append(('alt', tnc2, f[6], d['alt']))
        if 'alt' in d and not f[6]: stats['alt_only_dw'] += 1; issues.append(('alt only DW', tnc2, '', d['alt']))
        if 'alt' not in d and f[6]: stats['alt_only_ours'] += 1; issues.append(('alt only ours', tnc2, f[6], ''))
    elif 'pos' in d: stats['pos_only_dw'] += 1; issues.append(('pos only DW', tnc2, f[1], d['pos']))
    elif have: stats['pos_only_ours'] += 1; issues.append(('pos only ours', tnc2, f[2:4], ''))
    m = re.search(r'^MIC-E, .*$', b, re.M)
    if m and f[1] == 'Mic-E':
        dwmsg = next((x for x in ['Off Duty','En Route','In Service','Returning','Committed','Special','Priority','Emergency'] if x in m.group(0)), 'Custom' if 'Custom' in m.group(0) else '')
        stats['mice'] = stats.get('mice', 0) + 1
        if dwmsg != f[9]: stats['mice_msg_diff'] = stats.get('mice_msg_diff', 0) + 1; issues.append(('mice msg', tnc2, f[9], dwmsg))
        dev = [x.strip() for x in m.group(0).split(',')[2:3]]
        if dev and f[8] and dev[0].replace('  ', ' ') not in f[8] and f[8] not in dev[0]: stats['dev_diff'] = stats.get('dev_diff', 0) + 1; issues.append(('mice dev', tnc2, f[8], dev[0]))
print(stats)
from collections import Counter
print(Counter(x[0] for x in issues))
seen = Counter()
for x in issues:
    if seen[x[0]] < 4: print(x); seen[x[0]] += 1
