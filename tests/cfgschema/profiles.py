# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Test profiles (SETUP.JSON shape) for the writer tests, the TypeScript twin test and e2e_site.py. N0-style calls
only; DMR ID 9990001 is outside the ranges RadioID.net assigns and is not the placeholder 1234567; the APRS-IS
passcode 12345 is a test value, not computed from any call."""
import re

TEST = {
    'version': 1, 'release': 'TEST', 'date': '2026-12-21', 'firmware': 'E140',
    'apps': ['launch', 'franken', 'beast', 'ft8', 'ft4', 'q65', 'jt4', 'jt65', 'jt9', 'js8', 'wspr', 'bbit2', 'cwdx', 'nixie', 'sstv',
             'freedv', 'scope3d', 'dtmf', 'hotspot', 'sat', 'fox', 'scout', 'morse', 'contest', 'dxclus',
             'billyspot', 'wx', 'swlist'],
    'files': {
        'BICAT.CFG': {'mycall': 'N0TEST', 'locator': 'EM73AB', 'tx': '1', 'txmax': '90', 'txgain': '80',
                      'run': 'FT8.APP', 't2exec': '1', 'hfview': '1', 'sysmon': '60', 'region': 'us'},
        'LAUNCH.CFG': {'sort': 'date'},
        'FRNK.CFG': {'dmrid': '9990001', 'tg': '91', 'dmrcc': '1', 'slot': '1', 'nxdnid': '4242', 'p25nac': '293',
                     'mute': '2', 'modes': '15', 'dmradj': '-12', 'txlevel': '150', 'rxpol': '2'},
        'BEAST.CFG': {'ssid': '10', 'symbol': '/>', 'comment': 'N0TEST test', 'beacon': '1', 'interval': '900',
                      'home': '34.7300,-86.5861', 'freq': '144.390,145.825', 'is': '1', 'passcode': '12345',
                      'isrange': '100', 'trail': '6', 'symbols': '2'},
        'FT8.CFG': {'auto': '1', 'tries': '7', 'inc': 'K W', 'cqw': 'POTA', 'slot1': 'CQ POTA', 'cqslot': '1',
                    'hzlo': '500', 'hzhi': '2500', 'dx': '5000'},
        'FT4.CFG': {'after': '2', 'pri': '1', 'watch': 'N0TEST'},
        'Q65.CFG': {'q65mode': '4', 'wide': '1', 'marker': '1200', 'cool': '3'},
        'JT4.CFG': {'sub': 'B', 'classic': '1'},
        'JT65.CFG': {'sub': 'B', 'auto': '1'}, 'JT9.CFG': {'sub': 'A', 'slot1': 'TNX 73 GL'},   # work/jtk
        'JS8.CFG': {'speed': '1', 'txhz': '1200', 'slot1': 'HELLO FROM N0TEST', 'endslot': '1'},
        'WSPR.CFG': {'dbm': '23', 'txhz': '1450'},
        'BBIT.CFG': {'mode': '1', 'hz': '1500', 'baud': '50', 'cqn': '3', 'hzlo': '400', 'hzhi': '2600', 'dex': '22',
                     'rstmode': '1', 'rstfix': '579'},
        'CWDX.CFG': {'lo': '400', 'hi': '1200', 'eng': 'FIT', 'pitch': '650', 'spots': '0'},
        'NIXIE.CFG': {'theme': '5', 'start': 'full', 'idle': '30', 'custom_bg': '000000'},
        'SCOPE3D.CFG': {'mode': 'FT4', 'depth': '60', 'colours': '2'},
        'SSTV.CFG': {'mode': 'Scottie S1', 'save': 'both'},
        'FREEDV.CFG': {'mode': '700D'},
        'DTMF.CFG': {'tries': '5', 'lockmin': '30', 'again': '0'},
        'HOTSPOT.CFG': {'host': 'm17.example.net', 'port': '17001', 'module': 'C', 'listen': '1', 'jitter': '600', 'mute': '1'},
        # BillySpot (work/billyspot): a bridge profile with every limit changed from its default (example.net hosts only)
        'BILLYSPT.CFG': {'dmrid': '9990001', 'essid': '01', 'nxdnid': '4242', 'mode': 'P25', 'dmr_net': 'TGIF', 'dmr_host': 'dmr.example.net',
                         'dmr_tg': '3100', 'dmr_ts2': '91 3100', 'p25_host': 'p25.example.net', 'p25_tg': '10200', 'p25_nac': '293',
                         'rfside': '1', 'rftx_on': '1', 'rfmhz': '446.55000', 'pwrcap': '5', 'satguard': '1', 'noband': '430.0-431.0',
                         'cwid': '15', 'cwidwpm': '25', 'attend': '1', 'presmin': '30', 'tot': '120', 'callsph': '30', 'netrun': '5'},
        'BILLYSPT.KEY': {'tgif': 'test-password'},
        'SWLIST.CFG': {'utcoff': '-300', 'am': '0'},
        # WX (work/bfgap): on, a test server, a locator, imperial units
        'WX.CFG': {'on': '1', 'url': 'http://wx.example.org:8080/v1/forecast', 'pos': 'EM73', 'temp': 'f', 'wind': 'mph', 'rain': 'in', 'press': 'inhg', 'sol': 'swpc', 'solurl': 'ftp://ftp.example.org:2121/pub/latest/wwv.txt'},
        'SAT.CFG': {'minel': '10', 'utcoff': '-300', 'alt': '190'},
        'FOX.CFG': {'hold': '8', 'log': '0'},
        'SCOUT.CFG': {'dwell': '45', 'rounds': '3'},
        'MORSE.CFG': {'wpm': '25', 'eff': '12', 'lesson': '7'},
        'CONTEST.CFG': {'contest': 'WFD', 'exch': '2O AL', 'power': '5', 'dupe': 'b', 'cat_power': 'QRP', 'operators': 'N0TEST N0OPER'},
        'DXCLUS.CFG': {'host': 'dxc.example.org', 'port': '7373', 'cmd': 'sh/dx 20', 'band': '20m', 'tune': '0'},
    },
}
J140 = dict(TEST, firmware='J140')
EMPTY = {'version': 1, 'release': 'TEST', 'date': '2026-12-21', 'firmware': 'E140', 'apps': [], 'files': {}}


def longest(k):
    """the longest valid value of schema key k; of choices (bool too) of the same length, one that is not the default,
    so a round trip that loses a line sees it (the reader would give the default back)"""
    t, n = k['type'], k['maxlen']
    if t in ('bool', 'choice'): return max((c[0] for c in k['choices']), key=lambda c: (len(c), c != k['default']))
    if k['widget'] == 'locator': return 'RR99XX'
    if k['widget'] == 'app': return 'W' * (n - 4) + '.APP'
    if k['widget'] == 'ssidlist': return ('15 ' * n)[:n].rstrip(' ')            # MAIL mailssid: "15 15 ... 15"
    if k['widget'] == 'ax25call': return 'W' * (n - 3) + '-15'                 # MAIL bbs: CALL-SS
    if t == 'int': return max(str(k['min']), str(k['max']), key=len)
    if t == 'latlon': return '-89.123456,-179.123456'
    if t == 'digits': return str(k['max'])[:n] if k['max'] is not None else '9' * n
    if t == 'hex': return 'F' * n
    if t == 'freqlist': return ('144.390,' * 8)[:n].rstrip(',.')
    if t == 'hostport': return 'a' * (n - 6) + ':14580'
    if k['key'] == 'utcoff': return '-11.75'                # NIXIE.CFG: hours ahead of UTC (its pattern), 6 characters
    # BillySpot (BILLYSPT.CFG): the longest values of its patterned text keys
    if k['key'] == 'dmr_key': return 'w' * n
    if k['key'] in ('dmr_ts1', 'dmr_ts2'): return ('9999 ' * n)[:n].rstrip(' ')
    if k['key'] == 'rfmhz': return '446.550000'
    if k['key'] == 'noband': return '430.0000-431.0000 432.0000-433.0000'
    if k['key'] == 'allow': return ('99999999 ' * 5).rstrip(' ')
    # WX (WX.CFG): the longest values of its patterned text keys
    if k['key'] == 'url' and k['default'].startswith('http://api.open-meteo'): return ('http://wx.example.org:65535/' + 'v' * n)[:n]
    if k['key'] == 'solurl': return ('ftp://ftp.example.org:2121/' + 'w' * n)[:n]
    if k['key'] == 'pos' and k['maxlen'] == 23: return '-33.865143,-151.209900'[:n] if n < 22 else '-33.8651434,-151.209900'[:n]
    return 'W' * n                                          # call, text


def worst(schema, only=None):
    """a profile with every key at its longest valid value (rules kept: a = b - gap where needed); with only, also
    the length limits file only's cross rules put on another file's key (BEAST.CFG: mycall at most 9)"""
    files = {}
    for f, d in schema.FILES.items():
        v = {k['key']: longest(k) for k in d['keys'] if not k['link']}
        for a, b, gap in d['rules']:
            if int(v[b]) < int(v[a]) + gap: v[a] = str(int(v[b]) - gap)
        for a, b, mx in d['limits']:
            if int(v[a]) > mx[v[b]]: v[a] = str(mx[v[b]])
        files[f] = v
    for _a, _when, f2, b, must, _msg in schema.FILES[only]['cross'] if only else []:
        m = re.fullmatch(r'\^\.\{0,(\d+)\}\$', must)
        if m: files[f2][b] = files[f2][b][:int(m.group(1))]
    return {'version': 1, 'release': 'TEST', 'date': '2026-12-21', 'firmware': 'J140', 'apps': [], 'files': files}
