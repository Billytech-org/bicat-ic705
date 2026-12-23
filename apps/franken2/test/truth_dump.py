#!/usr/bin/env python3
"""Dump the golden truth frames as text lines: program index mode type hex   (input for the frame-level host tests)."""
import json, sys
G = json.load(open(sys.argv[1]))
for p, T in G['truth'].items():
    if p == 'multi': continue
    for t in T: print(p, t['i'], t['mode'], t['type'], t['air'])
