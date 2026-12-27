#!/usr/bin/env python3
"""Assemble an SD card folder for B-ICAT (docs/INSTALL_INVENTORY.md section 4).

usage: mkcard.py OUTDIR [--profile minimal|full|dev] [--contacts user.csv] [--frnk FRNK.CFG] [--tx] [--no-t2exec] [--uistyle 0|1|2]
       [--run APP] [--mycall CALL[-SSID]] [--locator LOC]

Writes OUTDIR/IC-705/Apps/ with the built apps and modules of the chosen profile, BICAT.CFG (safe default: tx=0) and
BEAST.CFG by tools/cfgwrite.py (the site wizard's writer: every key, the wizard's start values; --mycall N0TEST-10
puts 10 into BEAST.CFG ssid=), FRNK.CFG (given, or a starter file), DMRID.BIN (with --contacts) and MANIFEST.TXT
(name, size, CRC-32, role).
Copy OUTDIR/IC-705 to the root of the card. Missing build outputs are reported and stop the build."""
import argparse, datetime, os, shutil, subprocess, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cfgwrite                                      # noqa: E402  (BICAT.CFG and BEAST.CFG: the site wizard's writer)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
A = lambda *p: os.path.join(ROOT, 'apps', *p)
I = lambda *p: os.path.join(os.path.dirname(ROOT), 'icap-sdk', 'apps', *p)   # sq6emm ICAP apps (GPL-3.0+), built by their build.sh

# name -> (source, role); the profile lists say which go on the card
FILES = {
    'LAUNCH.APP':  (A('launch', 'LAUNCH.APP'), 'HOMEBREW launcher (MENU > HOMEBREW button)'),
    'FRANKEN.APP': (A('franken-verter', 'FRANKEN.APP'), 'main app: FRANKEN-Verter (NXDN / YSF / P25 / DMR / M17, voice RX + PTT TX)'),
    'VOCDEC.MOD':  (A('vocoder', 'VOCDEC.MOD'), 'voice RX: AMBE+2 and IMBE decoders'),
    'AMBE2E.MOD':  (A('vocoder', 'AMBE2E.MOD'), 'voice TX: AMBE+2 encoder (DMR/NXDN/YSF)'),
    'C2ENC.MOD':   (A('vocoder', 'C2ENC.MOD'), 'voice TX: Codec 2 3200 encoder (M17)'),
    'IMBEE.MOD':   (A('vocoder', 'IMBEE.MOD'), 'voice TX: IMBE encoder (P25)'),
    'AMBE2.MOD':   (A('vocoder', 'AMBE2.MOD'), 'fallback: AMBE+2 combined codec'),
    'IMBE.MOD':    (A('vocoder', 'IMBE.MOD'), 'fallback: IMBE combined codec'),
    'NIXIE.APP':   (A('nixie', 'NIXIE.APP'), 'app: nixie tube clock with the gray-line world map (MAP face)'),
    'NIXWORLD.BIC': (A('nixie', 'NIXWORLD.BIC'), 'NIXIE MAP world map, 480 x 240 (tools/mkworld.py, Natural Earth 1:110m, public domain)'),
    'NIXTZ.BIN':   (A('nixie', 'NIXTZ.BIN'), 'NIXIE local time zones, 0.25 degree (tools/mktz.py, Natural Earth + IANA tz, public domain)'),
    'SCOPE3D.APP': (A('scope3d', 'SCOPE3D.APP'), 'RX app: 3D band scope of the receive audio, FT8 / FT4 call signs over their signals (t2exec=1)'),
    'DTMF.APP':    (A('dtmf', 'DTMF.APP'), 'RX app: DTMF automation (* PIN CODE # -> HTTP webhook; clear text on air: lights / pings only)'),
    'POTA.APP':    (A('pota', 'POTA.APP'), 'app: Parks and Summits on the Air log (POTA/SOTA: activator / hunter / chaser, ADIF per park or summit and UTC day; full screen)'),
    'CONTEST.APP': (A('contest', 'CONTEST.APP'), 'app: contest log (Field Day, serial, state, zone, grid; dupes, score, rate; Cabrillo 3.0 + ADIF; full screen)'),
    'DXCLUS.APP':  (A('dxclus', 'DXCLUS.APP'), 'app: DX cluster client over Wi-Fi (spots by band / mode, a touch tunes; sends no spots; full screen)'),
    'WX.APP':      (A('wx', 'WX.APP'), 'app: weather now + 6 hours over Wi-Fi, plain HTTP (Open-Meteo by default; off until turned on; full screen)'),   # work/bfgap G45
    'SWLIST.APP':  (A('swlist', 'SWLIST.APP'), 'app: shortwave broadcasts on the air now from EiBi (SWLIST.BIN: tools/mkswlist.py), touch tunes AM; full screen'),   # work/bfgap G56
    'SAT.APP':     (A('sat', 'SAT.APP'), 'RX app: satellite passes and Doppler from TLE.TXT (yours: no element sets ship), TRACK tunes the RX'),
    'FOX.APP':     (A('fox', 'FOX.APP'), 'RX app: fox hunting - S-meter chart, MARK / SWEEP bearings, crossings (full screen)'),
    'SCOUT.APP':   (A('scout', 'SCOUT.APP'), 'RX app: band watch - hops a band list, S-meter / audio activity, FT8 decodes (t2exec=1)'),
    'MORSE.APP':   (A('morse', 'MORSE.APP'), 'app: Morse trainer - Koch, Farnsworth, copy score; speaker only, never transmits (full screen)'),
    'SSTV.APP':    (A('sstv', 'SSTV.APP'), 'SSTV: receive + send in 9 modes (Martin, Scottie, Robot 36, PD); cards SSTV1..5.BMP'),
    'HELL.APP':    (A('hell', 'HELL.APP'), 'TX app: Feld-Hellschreiber (TXMEM.TXT, keyboard)'),
    'NAVTEX.APP':  (A('navtex', 'NAVTEX.APP'), 'RX app: NAVTEX / SITOR-B maritime safety messages'),
    'WEFAX.APP':   (A('wefax', 'WEFAX.APP'), 'RX app: HF weather fax charts (FAXnnn.BMP)'),
    'POCSAG.APP':  (A('pocsag', 'POCSAG.APP'), 'RX app: POCSAG pagers 512 / 1200 / 2400 Bd (text hidden by default)'),
    'ACARS.APP':   (A('acars', 'ACARS.APP'), 'RX app: VHF ACARS, airband AM (messages, flights, radar, ADS-C); tunes the ACARS channels (API 31)'),
    'JS8.APP':     (A('js8', 'JS8.APP'), 'JS8 (JS8Call-compatible) chat: Normal / Fast / Turbo'),
    'JS8.DIC':     (A('js8', 'JS8.DIC'), 'JS8 JSC dictionary (262144 words, 3 MB) for JS8C.APP'),
    'JS8C.APP':    (A('js8_v01', 'JS8C.APP'), 'JS8 0.1, GPL-3.0+: the "Compressed text" decoder (JSC words with JS8.DIC); JS8 > SET > Decoder switches'),
    'AUTOSET.APP': (A('autoset', 'AUTOSET.APP'), 'QSO automation settings of FT8 / FT4 / Q65 / JT4 / JS8 (started by their SET; edits <APP>.CFG)'),
    'Q65.APP':     (A('q65', 'Q65.APP'), 'Q65 weak-signal QSOs: 15 / 30 / 60 s, submodes A..C'),
    'FREEDV.APP':  (A('freedv2', 'FREEDV.APP'), 'FreeDV 1600 / 700D / 700E HF digital voice (own modem + Codec 2; apps/freedv2, 2026-12-13; was apps/freedv)'),
    'FDV700C.BIN': (A('freedv2', 'FDV700C.BIN'), 'Codec 2 700C VQ tables for FreeDV 700D / 700E (own FREEDV app, apps/freedv2; measured data, provenance pending)'),
    'FT4.APP':     (A('ft4', 'FT4.APP'), 'FT4 (7.5 s slots): receive, CQ, reply with the automatic sequence'),
    'BBIT.APP':    (A('bbit', 'BBIT.APP'), 'B-Bit: PSK31 / RTTY / CW terminal (waterfall, keyboard, TXMEM macros)'),
    'PARROT.APP':  (A('parrot', 'PARROT.APP'), 'test: microphone record / playback'),
    'MICPROBE.APP': (A('micprobe', 'MICPROBE.APP'), 'test: microphone path probe (docs/MIC_PATH.md 8; radio_bench.py --micprobe)'),
    'VOXTEST.APP': (A('voxtest', 'VOXTEST.APP'), 'test: AMBE+2 voice loop'),
    'PTTSCAN.APP': (A('pttscan', 'PTTSCAN.APP'), 'diagnostic: PTT input scan'),
    'TXTEST.APP':  (A('txtest', 'TXTEST.APP'), 'test: TX tone bursts (dummy load)'),
    'SDWTEST.APP': (A('sdwtest', 'SDWTEST.APP'), 'test: SD write self-test'),
    'SEEKT.APP':   (A('seekt', 'SEEKT.APP'), 'test: SD seek cost in a big file (ROUTE.NAV), SEEKT.TXT'),
    'CRASHD.APP':  (A('crashtest', 'CRASHD.APP'), 'test: deliberate data abort (crash isolation must stop only the app)'),
    'CRASHP.APP':  (A('crashtest', 'CRASHP.APP'), 'test: deliberate prefetch abort (crash isolation)'),
    'CRASHU.APP':  (A('crashtest', 'CRASHU.APP'), 'test: deliberate undefined instruction (crash isolation)'),
    'HANG.APP':    (A('crashtest', 'HANG.APP'), 'test: endless loop (forced stop after 3 s)'),
    'SVCDUMP.APP': (A('svcdump', 'SVCDUMP.APP'), 'research: where the service functions live'),
    'FRNKTEST.APP': (A('frnktest', 'FRNKTEST.APP'), 'test: FRNK mode + TX path - KEYS THE RADIO (1 kHz bursts every ~4 s): dummy load'),
    'AUDMON.APP':  (A('audmon', 'AUDMON.APP'), 'tool: receive audio monitor'),
    'SYSMON.APP':  (A('sysmon', 'SYSMON.APP'), 'tool: memory / CPU report'),
    'BACKUP.APP':  (A('backup', 'BACKUP.APP'), 'tool: copy the radio firmware flash + settings EEPROM to \\IC-705\\BACKUP (read-only, B-ICAT API 29)'),
    'CWMF.APP':    (A('cwlab', 'CWMF.APP'), 'CW decoder 1: classic matched filter (CW lab)'),
    'CWFIT.APP':   (A('cwlab', 'CWFIT.APP'), 'CW decoder 2: window fit of speed and threshold (CW lab)'),
    'CWSKIM.APP':  (A('cwlab', 'CWSKIM.APP'), 'CW decoder 3: skim-ic705 core by EA5JLJ, MIT (CW lab)'),
    'CWBAYES.APP': (A('cwlab', 'CWBAYES.APP'), 'CW decoder 4: duration HMM + beam search (CW lab)'),
    'CWNN.APP':    (A('cwlab', 'CWNN.APP'), 'CW decoder 5: small neural network, CTC (CW lab)'),
    'CWNN.BIN':    (A('cwlab', 'CWNN.BIN'), 'CW decoder 5 weights (int8, loaded into the app heap)'),
    'CWDX.APP':    (A('cwdx', 'CWDX.APP'), 'CWDX: multi-signal CW decoder, best CW-lab engine on the selected signal (overlay)'),
    'BEAST.APP':   (A('beast', 'BEAST.APP'), 'BillyBEAST APRS Decoder (full screen): heard, stations, messages'),
    'NAV.OVL':     (A('beast', 'NAV.OVL'), 'BillyBEAST-NAV route planner and place search (BEAST.APP loads it when used)'),
    'BFONT.PAK':   (A('beast', 'BFONT.PAK'), 'BillyBEAST screen fonts and icons (Atkinson Hyperlegible, OFL 1.1; tools/mkui.py)'),
    'BFONTL.PAK':  (A('beast', 'BFONTL.PAK'), 'BillyBEAST large text fonts and icons (fontsize=2; Atkinson Hyperlegible, OFL 1.1)'),
    'BFONT.TXT':   (A('beast', 'BFONT.TXT'), 'BillyBEAST fonts: the SIL Open Font License 1.1 and the font copyright'),
    'BEASTDEV.TXT': (A('beast', 'BEASTDEV.TXT'), 'BillyBEAST device names (APRS device list by OH7LZB / aprs.fi, CC BY-SA 2.0)'),
    'SYMBILLY.PAK': (A('beast', 'SYMBILLY.PAK'), 'BillyBEAST APRS map symbols, own Hellbilly set (182 images, tools/mksym.py)'),
    'SYMAPRS.PAK':  (A('beast', 'SYMAPRS.PAK'), 'APRS map symbols, aprs.fi set by OH7LZB (github.com/hessu/aprs-symbols; SETTINGS > SYM)'),
    'SYMAPRS.TXT':  (A('beast', 'SYMAPRS.TXT'), 'aprs.fi symbol set: sources and licences of each symbol (its COPYRIGHT.md)'),
    'CWDXSET.APP': (A('cwdx', 'CWDXSET.APP'), 'CWDX settings form (started by CWDX SET; edits CWDX.CFG)'),
    'FT8.APP':     (A('ft8', 'FT8.APP'), 'FT8 (own code, apps/ft8 on the own FT8/FT4 core): decoder panel + QSO automation (AUTOSET); owner switch 2026-12-08'),
    'JT4.APP':     (A('jt4pi4', 'JT4.APP'), 'JT4 A-G (own code, apps/jt4pi4): decoder panel + QSO automation (AUTOSET); owner switch 2026-12-08'),
    'PI4.APP':     (A('jt4pi4', 'PI4.APP'), 'PI4 beacon RX / TX (own code, apps/jt4pi4); owner switch 2026-12-10'),
    'JT65.APP':    (A('jt65', 'JT65.APP'), 'JT65 A-C (own code, apps/jt65): decoder panel + QSO automation (AUTOSET); RX, TX behind the gates (t2exec=1)'),   # work/jtk G4
    'JT9.APP':     (A('jt65', 'JT9.APP'), 'JT9 A-H (own code, apps/jt65): decoder panel + QSO automation (AUTOSET); RX, TX behind the gates (t2exec=1)'),   # work/jtk G4
    'MAIL.APP':    (A('mail', 'MAIL.APP'), 'MAIL: packet BBS mailbox + Winlink over telnet + KISS TNC over Wi-Fi (1.2), 1200 / HF 300 Bd (full screen; connect out needs tx=1)'),
    'HOTSPOT.APP': (A('hotspot', 'HOTSPOT.APP'), 'HOTSPOT: M17 reflector listener over Wi-Fi (needs B-ICAT API 34; never transmits on RF)'),
    # BillySpot (work/billyspot, 2026-12-25)
    'BILLYSPT.APP': (A('billyspot', 'BILLYSPT.APP'), 'BillySpot: DMR / YSF / P25 / NXDN / M17 hotspot and bridge over Wi-Fi (API 34; 705 only = never transmits, the default)'),
    'WSPR.APP':    (A('wspr', 'WSPR.APP'), 'WSPR-2 RX + beacon (own code, apps/wspr; RX 16/16 + TX round trip, TX campaign 2026-12-11); owner switch 2026-12-11'),
}
PROFILES = {
    'minimal': ['LAUNCH.APP', 'FRANKEN.APP', 'VOCDEC.MOD', 'AMBE2E.MOD', 'IMBEE.MOD', 'C2ENC.MOD'],
    'full':    ['LAUNCH.APP', 'FRANKEN.APP', 'VOCDEC.MOD', 'AMBE2E.MOD', 'IMBEE.MOD', 'C2ENC.MOD', 'AMBE2.MOD', 'IMBE.MOD', 'NIXIE.APP', 'NIXWORLD.BIC', 'NIXTZ.BIN',
                'AUDMON.APP', 'SYSMON.APP', 'FT8.APP', 'JT4.APP', 'PI4.APP', 'WSPR.APP', 'SSTV.APP', 'HELL.APP', 'BBIT.APP', 'NAVTEX.APP', 'FT4.APP', 'WEFAX.APP', 'POCSAG.APP', 'ACARS.APP', 'JS8.APP', 'JS8.DIC', 'Q65.APP', 'FREEDV.APP', 'SCOPE3D.APP',
                'DTMF.APP', 'POTA.APP', 'CONTEST.APP', 'DXCLUS.APP', 'WX.APP', 'SWLIST.APP', 'JT65.APP', 'JT9.APP',
                'HOTSPOT.APP', 'SAT.APP', 'FOX.APP', 'SCOUT.APP', 'MORSE.APP',
                'BILLYSPT.APP'],   # BillySpot (work/billyspot)
}
PROFILES['digi'] = ['LAUNCH.APP', 'BBIT.APP', 'FT8.APP', 'JT4.APP', 'PI4.APP', 'WSPR.APP', 'SSTV.APP', 'HELL.APP', 'NIXIE.APP', 'NIXWORLD.BIC', 'NIXTZ.BIN', 'AUDMON.APP']
PROFILES['cwlab'] = ['CWDX.APP', 'CWDXSET.APP', 'CWMF.APP', 'CWFIT.APP', 'CWSKIM.APP', 'CWBAYES.APP', 'CWNN.APP', 'CWNN.BIN']
# public: what a public release carries (owner decisions 2026-12-04, docs/PUBLIC_RELEASE_PLAN.md): no FRANKEN / vocoder
# modules (source only, the user builds them), no utilities except SYSMON (no AUDMON, no CW lab engines, no bench apps).
PROFILES['public'] = ['LAUNCH.APP', 'NIXIE.APP', 'NIXWORLD.BIC', 'NIXTZ.BIN', 'SYSMON.APP', 'FT8.APP', 'JT4.APP', 'PI4.APP', 'WSPR.APP',
                      'SSTV.APP', 'HELL.APP', 'BBIT.APP', 'NAVTEX.APP', 'FT4.APP', 'WEFAX.APP', 'POCSAG.APP', 'ACARS.APP', 'JS8.APP', 'JS8.DIC',
                      'Q65.APP', 'FREEDV.APP', 'BEAST.APP', 'NAV.OVL', 'BFONT.PAK', 'BFONTL.PAK', 'BFONT.TXT', 'BEASTDEV.TXT', 'SYMBILLY.PAK', 'CWDX.APP', 'CWDXSET.APP', 'CWNN.BIN', 'SCOPE3D.APP', 'DTMF.APP', 'POTA.APP', 'HOTSPOT.APP',
                      'SAT.APP', 'FOX.APP', 'SCOUT.APP', 'MORSE.APP', 'CONTEST.APP', 'DXCLUS.APP', 'WX.APP', 'SWLIST.APP', 'JT65.APP', 'JT9.APP',
                      'BILLYSPT.APP']   # BillySpot (work/billyspot)
# owner: the owner's own radio - everything that works on it (full + BillyBEAST + the CW decoders), no bench tests
PROFILES['owner'] = PROFILES['full'] + ['FT4.APP', 'WEFAX.APP', 'POCSAG.APP', 'ACARS.APP', 'JS8.APP', 'JS8.DIC', 'Q65.APP', 'FREEDV.APP', 'NAVTEX.APP',
                                        'BEAST.APP', 'NAV.OVL', 'BFONT.PAK', 'BFONTL.PAK', 'BFONT.TXT', 'BEASTDEV.TXT', 'SYMBILLY.PAK', 'SYMAPRS.PAK', 'SYMAPRS.TXT', 'MAIL.APP', 'HOTSPOT.APP',
                                        'BILLYSPT.APP'] + PROFILES['cwlab']   # BillySpot (work/billyspot)
PROFILES['owner'] = list(dict.fromkeys(PROFILES['owner']))
for _p in ('full', 'public', 'owner'):                     # BACKUP.APP: every card gets the backup tool (2026-12-06)
    PROFILES[_p].append('BACKUP.APP')
for _p in ('full', 'public', 'owner'):                     # JS8C (decoder switch) + AUTOSET (QSO automation settings), 2026-12-08
    PROFILES[_p] += [x for x in ('JS8C.APP', 'AUTOSET.APP') if x not in PROFILES[_p]]
for _p in ('full', 'owner'):                               # FreeDV 700D / 700E tables (not public until the owner decides, provenance.json)
    PROFILES[_p].append('FDV700C.BIN')
# bench: every test / research app (TXTEST and FRNKTEST key the radio; CRASH* fault on purpose)
PROFILES['bench'] = ['PARROT.APP', 'VOXTEST.APP', 'PTTSCAN.APP', 'TXTEST.APP', 'SDWTEST.APP', 'SEEKT.APP', 'CRASHD.APP', 'CRASHP.APP',
                     'CRASHU.APP', 'HANG.APP', 'SVCDUMP.APP', 'FRNKTEST.APP', 'MICPROBE.APP']
PROFILES['ownerbench'] = PROFILES['owner'] + PROFILES['bench']
PROFILES['dev'] = PROFILES['full'] + ['BEAST.APP', 'NAV.OVL', 'BFONT.PAK', 'BFONTL.PAK', 'BFONT.TXT', 'BEASTDEV.TXT', 'SYMBILLY.PAK', 'SYMAPRS.PAK', 'SYMAPRS.TXT'] + ['PARROT.APP', 'VOXTEST.APP', 'PTTSCAN.APP', 'TXTEST.APP', 'SDWTEST.APP', 'SEEKT.APP'] + PROFILES['cwlab']

TXMEM_STARTER = """# B-ICAT TX memories (HELL, SSTV, B-Bit). [Group], then one message per line.
# {CALL} = BICAT.CFG mycall=, {LOC} = locator=, {DX} = the station you work (typed in the app).
# B-BIT 2 also fills {RST} (report measured from the signal) and {SNR} (dB); B-Bit 1, HELL, SSTV send them as typed.
[CQ]
CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K
CQ HELL DE {CALL} {LOC} K
[QSO]
{DX} DE {CALL} TNX FER CALL UR 599 QTH {LOC} BK
{DX} DE {CALL} TNX QSO 73 SK
[SSTV]
{CALL} {LOC}
DE {CALL} B-ICAT SSTV
[B-Bit]
CQ CQ CQ DE {CALL} {CALL} {CALL} PSE K
{DX} DE {CALL} UR 599 599 QTH {LOC} BK
TNX QSO 73 DE {CALL} SK
RYRYRYRY THE QUICK BROWN FOX 0123456789
"""

DTMF_STARTER = """# DTMF.APP codes: * PIN CODE # sent from a handheld calls that code's webhook over the radio's WLAN.
# One line per code; delete the # in front of a line to use it. http:// only (no TLS); optional body= and hours=7-23.
# DTMF goes over the air IN THE CLEAR: lights and status pings only - never locks, alarms or garage doors.
# The PIN goes in DTMF.KEY (4 digits on line 1, written by you); without it every command is refused.
#code=21 name=Porch light on http=POST http://<server>:8123/api/webhook/porch_on
#code=20 name=Porch light off http=POST http://<server>:8123/api/webhook/porch_off
#code=7 name=Status ping http=GET http://<server>:1880/ping hours=7-23
"""

FRNK_STARTER = """# FRANKEN-Verter settings (also edited by the SETUP screen: touch the FRANKEN title bar)
# TX is refused until call= and dmrid= are your own (2.1). Per-frequency routes: FRNKCH.CSV (tools/frankplan.py).
call=N0CALL
dmrid=1234567
tg=9
voice=1
voicetx=0
txmode=0
mute=1
record=0
log=1
icomrec=1
"""

def card_profile(a):
    """the tools/cfgwrite.py profile (SETUP.JSON shape) of the card: BICAT.CFG from the options, every other key at the
    site wizard's start value. --mycall CALL-N: N goes to BEAST.CFG ssid= (BICAT.CFG mycall takes no '-')."""
    b = {'run': a.run, 'overlay': '1', 'tx': '1' if a.tx else '0', 't2exec': '0' if a.no_t2exec else '1',
         'uistyle': str(a.uistyle)}
    files = {'BICAT.CFG': b}
    if a.mycall:
        call, _, ssid = a.mycall.upper().partition('-')
        b['mycall'] = call
        if ssid: files['BEAST.CFG'] = {'ssid': ssid}
    if a.locator: b['locator'] = a.locator.upper()                   # as the wizard's field: capitals (FT4, Q65 send it raw)
    return {'version': 1, 'release': 'mkcard', 'date': datetime.date.today().isoformat(), 'firmware': 'E140',
            'apps': [], 'files': files}


def write_cfgs(apps, names, a):
    """the settings and data files of the card (BICAT.CFG, FRNK.CFG, JT4.CFG, TXMEM.TXT, BEAST.CFG); their MANIFEST rows"""
    prof, rows = card_profile(a), []
    try:
        cfg = {f: cfgwrite.render(prof, f) for f in ('BICAT.CFG', 'BEAST.CFG', 'DTMF.CFG', 'CONTEST.CFG', 'DXCLUS.CFG', 'HOTSPOT.CFG', 'WX.CFG',
                                                      'BILLYSPT.CFG')}   # BILLYSPT.CFG: BillySpot (work/billyspot)
    except cfgwrite.CfgError as e:
        sys.exit(f'mkcard: {e}')
    with open(os.path.join(apps, 'BICAT.CFG'), 'wb') as f: f.write(cfg['BICAT.CFG'])
    rows.append(('BICAT.CFG', 'settings: ' + ' '.join(f'{k}={v}' for k, v in prof['files']['BICAT.CFG'].items())))
    if a.frnk: shutil.copyfile(a.frnk, os.path.join(apps, 'FRNK.CFG'))
    else:
        with open(os.path.join(apps, 'FRNK.CFG'), 'w', newline='\r\n') as f: f.write(FRNK_STARTER)
    if os.path.exists(os.path.join(apps, 'JT4.APP')) and not os.path.exists(os.path.join(apps, 'JT4.CFG')):
        with open(os.path.join(apps, 'JT4.CFG'), 'w', newline='\r\n') as f:   # owner 2026-11-30: HF default
            f.write("# JT4 settings. sub=A..G: A for HF; G is for microwave beacons.\nsub=A\n")
        rows.append(('JT4.CFG', 'JT4 settings (starter: submode A for HF)'))
    if not os.path.exists(os.path.join(apps, 'TXMEM.TXT')):
        with open(os.path.join(apps, 'TXMEM.TXT'), 'w', newline='\r\n') as f: f.write(TXMEM_STARTER)
    rows.append(('TXMEM.TXT', 'TX memories (groups) for HELL / SSTV / B-Bit'))
    if 'BEAST.APP' in names:
        if not os.path.exists(os.path.join(apps, 'BEAST.CFG')):
            with open(os.path.join(apps, 'BEAST.CFG'), 'wb') as f: f.write(cfg['BEAST.CFG'])
        rows.append(('BEAST.CFG', 'BillyBEAST settings (every key; your call comes from BICAT.CFG mycall=)'))
    if 'DTMF.APP' in names:                              # the rules (the wizard's start values) and the code list starter
        if not os.path.exists(os.path.join(apps, 'DTMF.CFG')):
            with open(os.path.join(apps, 'DTMF.CFG'), 'wb') as f: f.write(cfg['DTMF.CFG'])
        if not os.path.exists(os.path.join(apps, 'DTMF.TXT')):
            with open(os.path.join(apps, 'DTMF.TXT'), 'w', newline='\r\n') as f: f.write(DTMF_STARTER)
        rows += [('DTMF.CFG', 'DTMF rules (wrong PINs, lock, gaps, timeout)'), ('DTMF.TXT', 'DTMF codes (starter: every example commented out; no DTMF.KEY = disabled)')]
    if 'HOTSPOT.APP' in names and not os.path.exists(os.path.join(apps, 'HOTSPOT.CFG')):   # call from mycall; no reflector set
        with open(os.path.join(apps, 'HOTSPOT.CFG'), 'wb') as f: f.write(cfg['HOTSPOT.CFG'])
        rows.append(('HOTSPOT.CFG', 'HOTSPOT settings (your call from BICAT.CFG mycall=; set the reflector in SETUP)'))
    # ---- BillySpot (work/billyspot): the wizard's start values (705 only, every limit on); no BILLYSPT.KEY (yours to write)
    if 'BILLYSPT.APP' in names and not os.path.exists(os.path.join(apps, 'BILLYSPT.CFG')):
        with open(os.path.join(apps, 'BILLYSPT.CFG'), 'wb') as f: f.write(cfg['BILLYSPT.CFG'])
        rows.append(('BILLYSPT.CFG', 'BillySpot settings (705 only: never transmits; set the network and the hotspot frequency in SETUP)'))
    for app, f, what in (('CONTEST.APP', 'CONTEST.CFG', 'CONTEST settings (kind, your exchange, Cabrillo header values)'),
                         ('DXCLUS.APP', 'DXCLUS.CFG', 'DX cluster settings (node empty: type it in SETUP)'),   # 2026-12-25 w1log
                         ('WX.APP', 'WX.CFG', 'WX settings (off until TURN ON; position rounded to 0.1 degree)')):   # work/bfgap G45
        if app in names:
            if not os.path.exists(os.path.join(apps, f)):
                with open(os.path.join(apps, f), 'wb') as fp: fp.write(cfg[f])
            rows.append((f, what))
    # SWLIST (work/bfgap G56): the season's schedule when it was built (tools/mkswlist.py; EiBi allows copying)
    swl = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'apps', 'swlist', 'SWLIST.BIN')
    if 'SWLIST.APP' in names and os.path.exists(swl) and not os.path.exists(os.path.join(apps, 'SWLIST.BIN')):
        shutil.copyfile(swl, os.path.join(apps, 'SWLIST.BIN'))
        rows.append(('SWLIST.BIN', 'SWLIST schedule (EiBi, eibispace.de; free to copy and distribute; tools/mkswlist.py)'))
    rows.append(('FRNK.CFG', 'FRANKEN settings' + (' (given)' if a.frnk else ' (starter: set call / IDs in SETUP)')))
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('outdir')
    ap.add_argument('--profile', choices=sorted(PROFILES), default='full')  # minimal / full: FRANKEN; digi: FT8 JT4 PI4 WSPR
    ap.add_argument('--contacts', help='RadioID user.csv (or id,call,name CSV) -> DMRID.BIN')
    ap.add_argument('--frnk', help='FRNK.CFG to copy instead of the starter file')
    ap.add_argument('--run', default='', help='app started at power-on (BICAT.CFG run=); default none: the radio starts like stock')
    ap.add_argument('--tx', action='store_true', help='BICAT.CFG tx=1: apps may key the radio (owner decision)')
    ap.add_argument('--mycall', help='BICAT.CFG mycall= (@MYCALL for the ICAP decoders)')
    ap.add_argument('--locator', help='BICAT.CFG locator= (@MYLOC, 6-character Maidenhead)')
    ap.add_argument('--no-t2exec', action='store_true', help='t2exec=0: no module region (no voice, no setup screen)')
    ap.add_argument('--uistyle', type=int, choices=(0, 1, 2), default=2,
                    help='BICAT.CFG uistyle=: 0 B-ICAT launcher (MENU > HOMEBREW), 1 Icom-integrated (QUICK > B-ICAT, hold '
                         'the mode box), 2 both (default for new cards; docs/UI_STYLES.md)')
    a = ap.parse_args()

    apps = os.path.join(a.outdir, 'IC-705', 'Apps')
    names = PROFILES[a.profile]
    missing = [n for n in names if not os.path.exists(FILES[n][0])]
    if missing:
        sys.exit('not built: ' + ', '.join(missing) + ' (run the build.sh of those apps first)')
    if a.run and a.run not in names:
        sys.exit(f'--run {a.run} is not in profile {a.profile}')
    os.makedirs(apps, exist_ok=True)
    rows = []
    for n in names:
        shutil.copyfile(FILES[n][0], os.path.join(apps, n)); rows.append((n, FILES[n][1]))
    art = os.path.join(ROOT, 'art', 'radio')          # Hellbilly art (docs/graphics_assets.json, art/README.md)
    for b in [os.path.splitext(n)[0] + '.BIC' for n in names] + ['B-ICAT.BIC', 'STATUS.BIC', 'ABOUT.BIC']:
        if os.path.exists(os.path.join(art, b)):
            shutil.copyfile(os.path.join(art, b), os.path.join(apps, b)); rows.append((b, 'launcher icon (64 x 40)'))
    if 'FRANKEN.APP' in names:                         # FRANKEN header logo + mode badges (FRANKEN v0.21)
        for b in ('FRANKLOG.BIC', 'FRNK.BIC', 'NXDN.BIC', 'YSF.BIC', 'P25.BIC', 'DMR.BIC', 'DSTAR.BIC', 'M17.BIC'):
            if os.path.exists(os.path.join(art, b)):
                shutil.copyfile(os.path.join(art, b), os.path.join(apps, b)); rows.append((b, 'FRANKEN header art'))
    if 'SSTV.APP' in names:
        for i in range(1, 6):
            b = f'SSTV{i}.BMP'
            if os.path.exists(os.path.join(art, b)):
                shutil.copyfile(os.path.join(art, b), os.path.join(apps, b)); rows.append((b, 'SSTV picture (Hellbilly card, 320 x 256)'))

    rows += write_cfgs(apps, names, a)

    if a.contacts:
        subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'mkdmrid.py'), a.contacts,
                        os.path.join(apps, 'DMRID.BIN')], check=True)
        rows.append(('DMRID.BIN', 'contacts: DMR/P25 ID -> call + name'))

    os.makedirs(os.path.join(apps, 'LOGS'), exist_ok=True)          # all logs go here (B-ICAT API 13)
    with open(os.path.join(apps, 'LOGS', 'README.TXT'), 'w', newline='\r\n') as f:
        f.write('B-ICAT logs: YYMMDD.TXT (one per day: decoded messages and transmissions of every app),\n'
                'SPOTS.TXT (decoder spots), ICAPQSO.ADI (QSOs, ADIF), HEARD.CSV (FRANKEN heard list).\n')
    rows.append(('LOGS/README.TXT', 'the LOGS folder (daily logs, spots, QSOs, heard list)'))
    total = 0
    with open(os.path.join(a.outdir, 'MANIFEST.TXT'), 'w', newline='\r\n') as m:
        m.write(f'B-ICAT SD card, profile {a.profile}. Copy the IC-705 folder to the card root.\n\n')
        m.write(f'{"file":14} {"bytes":>9}  {"crc32":8}  role\n')
        for n, role in rows:
            d = open(os.path.join(apps, n), 'rb').read(); total += len(d)
            m.write(f'{n:14} {len(d):9}  {zlib.crc32(d):08x}  {role}\n')
        m.write(f'\n{"total":14} {total:9}\n')
    print(open(os.path.join(a.outdir, 'MANIFEST.TXT')).read())
    if a.profile == 'digi' and a.no_t2exec:
        print('warning: FT8/WSPR need t2exec=1 (their decoders need the 248 KB heap)')
    if not a.no_t2exec:
        print('note: t2exec=1 enables the module region (voice, setup screen): owner decision on the real radio')

if __name__ == '__main__':
    main()
