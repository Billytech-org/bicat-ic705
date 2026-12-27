#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""The settings schema: every key of every card settings file the billytech.org setup wizard writes, with the code's
defaults and ranges (docs/superpowers/specs/2026-12-21-site-setup-wizard-design.md section 1).

    python3 tools/cfgschema.py --json OUT      the schema as JSON (the site's settings.json, the manual builders)
    python3 tools/cfgschema.py --check         the schema's own rules (types, defaults valid, choices, classes)

Values are strings, exactly as they stand in the file after "key=". Every default, range and length is the code's;
src names the line that reads the key. tests/cfgschema/test_schema.py parses the C sources and fails on a difference;
the few bounds the C does not state (FRNK ID widths, BEAST interval max, home length) are in its SCHEMA_ONLY table.
Text lengths are the shorter of the reader's buffer and the radio's own editor, so both keep the whole value."""
import json, re, sys

VERSION = 1
TYPES = ('call', 'int', 'bool', 'choice', 'text', 'hex', 'latlon', 'freqlist', 'hostport', 'digits')
CLASSES = ('id', 'safe', 'auto', 'ord')     # identity; transmit / safety; makes the app transmit by itself; ordinary
HEADER = '# {file} made by the billytech.org setup wizard {date}; see the manual'


def K(key, type, default, label, help, cls='ord', radio=None, src=None, min=None, max=None, maxlen=None, minlen=0,
      choices=None, blank=False, card=None, link=None, widget=None, refuse=None, fw=None, pattern=None, pattern_msg=None,
      upper=False, dup=None, window=None, secret=False):
    """one key. default: the code's value when the key is missing; card: what the wizard starts with (default: the
    same); blank: an empty value is allowed (help says what it means); link: (file, key) whose value this key always
    takes (not asked twice); refuse: values the code refuses although they look valid (placeholders); fw: the firmware
    versions whose B-ICAT reads the key (None: all), the writer leaves it out for the others; pattern: a regular
    expression (the same in Python and JavaScript) a non-empty value must match, pattern_msg the refusal; upper: the
    wizard upper-cases what is typed (call keys always); dup: which of two lines of this key counts, where its reader
    is not the file's (None: the file's dup); window: the bytes from the file's start its own reader reads, where that
    is fewer than the file's (None: the whole file); secret: a password or passcode: the wizard never shows the value
    once typed (summary and kept-settings lines show dots) and says that SETUP.JSON holds it. step (set below for every
    key): the wizard step that asks it."""
    if type == 'bool': choices = [['0', 'Off'], ['1', 'On']]
    return dict(key=key, type=type, default=default, card=default if card is None else card, min=min, max=max,
                maxlen=maxlen, minlen=minlen, choices=choices, label=label, help=help, cls=cls, radio=radio, src=src,
                blank=blank, link=link, widget=widget, refuse=refuse or [], fw=fw, pattern=pattern,
                pattern_msg=pattern_msg, upper=upper, dup=dup, window=window, secret=secret, step=None)


def char_class(chars):
    """a regex character class of exactly these characters (sorted, so the order of the C string does not matter;
    the same text in Python and JavaScript)"""
    return '[' + ''.join('\\' + c if c in '\\]^-' else c for c in sorted(set(chars))) + ']'


ID_NUM = dict(pattern='^[1-9][0-9]*$', pattern_msg='no leading zero')   # FRANKEN compares IDs as text: 01234567 != 1234567


def B(key, default, label, help, **kw): return K(key, 'bool', default, label, help, **kw)
def I(key, default, lo, hi, label, help, **kw): return K(key, 'int', default, label, help, min=lo, max=hi, **kw)
def C(key, default, choices, label, help, **kw): return K(key, 'choice', default, label, help, choices=choices, **kw)


# ---------------------------------------------------------------- BICAT.CFG (bicat/runtime/cfg.c; editor apps/launch/launch.c SK[])
R_ST, R_TX, R_AP = 'MENU › HOMEBREW › SETTINGS › STATION', 'MENU › HOMEBREW › SETTINGS › TRANSMIT', 'MENU › HOMEBREW › SETTINGS › APPS AND MEMORY'
R_SC, R_LG, R_EX = 'MENU › HOMEBREW › SETTINGS › SCREEN', 'MENU › HOMEBREW › SETTINGS › LOGGING', 'MENU › HOMEBREW › SETTINGS › EXPERT'
BICAT = [
    K('mycall', 'call', '', 'Call sign', 'Your call sign. FT8, FT4, JS8, WSPR, Q65, BillyBEAST and the logs send and record it '
      '(@MYCALL). Without an SSID: BillyBEAST adds its own (ssid=). BillyBEAST keeps 9 characters: with it, 9 at most.', cls='id', radio=R_ST, src='bicat/runtime/cfg.c:63',
      maxlen=10, blank=True, refuse=['N0CALL']),
    K('locator', 'text', '', 'Locator', 'Your Maidenhead grid square, 4 or 6 characters in capitals (EM73 or EM73AB). '
      'FT8 and WSPR messages carry it (@MYLOC); FT4, Q65 and JS8 send it as written, so capitals only.', cls='id',
      radio=R_ST, src='bicat/runtime/cfg.c:64', maxlen=6, blank=True, widget='locator', upper=True,
      pattern='^[A-R]{2}[0-9]{2}([A-X]{2})?$', pattern_msg='4 or 6 characters, like EM73 or EM73AB'),
    B('gpsloc', '0', 'Locator from GPS', "On: the locator follows the radio's own GPS fix (GPS must be on). Off: the "
      'locator above is used.', cls='id', radio=R_ST, src='bicat/runtime/cfg.c:67'),
    B('tx', '0', 'Apps may transmit', 'Apps may key the radio (USB-D or FM-D, DATA MOD = WLAN). Use a dummy load first. '
      'Off: no app can transmit.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:56'),
    I('txmax', '120', 5, 600, 'TX time limit (s)', 'B-ICAT unkeys any app transmission after this many seconds, whatever '
      'the app does. 5 to 600.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:62'),
    I('txgain', '100', 1, 100, 'TX audio level (%)', 'Level of the app audio sent to the transmitter, 1 to 100 %. Lower '
      'it if the ALC meter rises.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:61'),
    C('txboot', 'keep', [['keep', 'Keep tx'], ['off', 'Off at power-on']], 'Transmit at power-on', 'Off at power-on: '
      'whatever "Apps may transmit" says, no app can transmit after the radio is switched on until you open SETTINGS and '
      'touch SAVE (it arms transmit until the radio is switched off). Keep: "Apps may transmit" holds from power-on. The '
      'wizard starts new cards with Off at power-on.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:57', card='off'),
    I('txpwr', '100', 1, 100, 'TX power ceiling (%)', "B-ICAT refuses every app transmission while Icom's RF POWER for "
      'the band is above this many per cent, and unkeys if it is raised while keyed. It never changes RF POWER: turn it '
      'down yourself. 100 = no ceiling.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:58'),
    I('txidle', '0', 0, 600, 'Idle operator (min)', 'Refuse transmissions an app starts by itself (beacons, automatic '
      'replies, auto-sequencing) when nobody has touched the radio, pressed a key or the PTT for this many minutes. Your '
      'own PTT always works. 0 = off: BillyBEAST beacons and AUTOSET full auto may run unattended.', cls='safe',
      radio=R_TX, src='bicat/runtime/cfg.c:59'),
    K('run', 'text', '', 'Start at power-on', 'App started when the radio powers on with this card (e.g. FT8.APP). '
      'Empty: the radio starts like stock.', radio=R_AP, src='bicat/runtime/cfg.c:51', maxlen=12, blank=True, widget='app',
      upper=True, pattern='^[A-Z0-9_~-]{1,8}\\.APP$', pattern_msg='an app file name, like FT8.APP'),
    B('t2exec', '0', 'Module region', 'Needed for FRANKEN voice and CWDX engines, FT8 / WSPR decoders and every full '
      'screen, the SETTINGS screen too. Development setting: not yet proven on a real radio.', cls='safe', radio=R_AP,
      src='bicat/runtime/cfg.c:55'),
    C('hfview', '0', [['0', 'Half screen'], ['1', 'Full screen']], 'HF apps start in', 'FT8, JT4, PI4, WSPR: the decode '
      "list under Icom's screen, or the full screen (needs the module region).", radio=R_AP, src='bicat/runtime/cfg.c:71'),
    C('rate', '8000', [['8000', '8 kHz'], ['24000', '24 kHz'], ['48000', '48 kHz']], 'Audio rate at start',
      'Receive audio rate before an app chooses its own. Apps set what they need; leave 8 kHz.', radio=R_AP,
      src='bicat/runtime/cfg.c:82'),
    C('uistyle', '0', [['0', 'B-ICAT launcher'], ['1', 'Icom-integrated'], ['2', 'Both']], 'UI style', 'Launcher: MENU '
      '› HOMEBREW. Icom-integrated: QUICK › B-ICAT, and hold the mode box for the digital modes. Both: all of them.',
      radio=R_SC, src='bicat/runtime/cfg.c:74', card='2'),
    B('overlay', '0', 'B-ICAT panel', "The 120-line app panel on Icom's main screen (app text, decode lists). It always "
      'steps aside for Icom.', radio=R_SC, src='bicat/runtime/cfg.c:54', card='1'),
    B('strip', '1', 'SYSMON strip', "One line of CPU, card and app state in Icom's top row. It steps aside whenever "
      'Icom draws there.', radio=R_SC, src='bicat/runtime/cfg.c:66'),
    B('scopeal', '1', 'Scope auto level', 'On: the scope keeps the noise floor near the bottom on every band, REF sets '
      "its height. Off: Icom's REF only.", radio=R_SC, src='bicat/runtime/cfg.c:75'),
    B('log', '1', 'Decoded messages', 'Every decode of every app goes to LOGS\\YYMMDD.TXT with time and frequency.',
      radio=R_LG, src='bicat/runtime/cfg.c:68'),
    B('txlog', '1', 'Transmissions', 'Each transmission (start, end, length, why it ended) goes into the same daily log.',
      radio=R_LG, src='bicat/runtime/cfg.c:69'),
    B('spots', '1', 'Spots', 'Stations the decoders hear go to LOGS\\SPOTS.TXT (call, mode, frequency, time).',
      radio=R_LG, src='bicat/runtime/cfg.c:70'),
    I('sysmon', '0', 0, 9999, 'SYSMON log (s)', 'Every N seconds a line of system state (CPU, memory, card) to '
      'LOGS\\SYSMON.CSV. 0 = off.', radio=R_LG, src='bicat/runtime/cfg.c:65'),
    C('region', 'jp', [['jp', 'Japan'], ['us', 'USA'], ['eu', 'Europe']], 'Band plan', 'Japanese radio (J140 / J141) '
      'only: the USA or Europe band plan Icom ships for those versions (no out-of-band TX). E140 / E141 ignore it.',
      cls='safe', radio=R_EX, src='bicat/runtime/cfg.c:77', fw=['J140', 'J141']),
    C('rxwide', '0', [['0', 'Off'], ['1', 'VHF/UHF wide'], ['2', 'Wide + LF']], 'Extended receive', 'Experimental: '
      'receive 200-225 and 470-510 MHz (Wide + LF: also down to 10 kHz). Receive only.', cls='safe', radio=R_EX,
      src='bicat/runtime/cfg.c:73'),
    B('dev', '0', 'Developer link', 'Lets a PC write radio memory over CI-V (12 2d). Development only: keep it Off.',
      cls='safe', radio=R_EX, src='bicat/runtime/cfg.c:72'),
    B('miclisten', '0', 'Mic listen for apps', "Experimental: apps such as BillySpot's TALK may hear the hand mic while "
      'the radio receives (the radio never transmits for it, and not with VOX on). Not yet checked on a real radio: '
      'keep it Off until the radio check.', cls='safe', radio=R_EX, src='bicat/runtime/cfg.c:60'),
]

# ---------------------------------------------------------------- LAUNCH.CFG (apps/launch/launch.c cfg_load)
LAUNCH = [
    C('sort', 'name', [['name', 'A - Z'], ['date', 'Newest first']], 'Launcher order', 'Order of the app tiles in '
      'MENU › HOMEBREW.', radio='HOMEBREW launcher › title-bar button (A - Z / NEWEST)', src='apps/launch/launch.c:95'),
]

# ---------------------------------------------------------------- FRNK.CFG (FRANKEN 2: apps/franken2/franken2.c FLD / KEY, cfg_load)
R_F = 'FRANKEN › touch the title bar › SETUP › '
FS = 'apps/franken2/franken2.c:'
FRNK = [
    K('call', 'call', 'N0CALL', 'Call sign', 'Station call for DMR text, YSF and M17: the same as BICAT.CFG mycall. '
      'N0CALL: transmit refused.', cls='id', radio=R_F + 'STATION', src=FS + '85', maxlen=10, blank=True,
      link=['BICAT.CFG', 'mycall'], refuse=['N0CALL'], card=''),
    K('dmrid', 'digits', '1234567', 'DMR ID', 'Your DMR radio ID from RadioID.net (1 to 16776415). Empty or the '
      'placeholder 1234567: DMR transmit refused.', cls='id', radio=R_F + 'DMR', src=FS + '85', maxlen=8, min=1,
      max=16776415, blank=True, card='', refuse=['1234567'], **ID_NUM),
    K('tg', 'digits', '9', 'DMR talkgroup', 'Talkgroup DMR (and P25 / NXDN when theirs are empty) transmits to.',
      radio=R_F + 'DMR', src=FS + '85', maxlen=8, min=0, max=16777215),
    K('dmrcc', 'digits', '', 'DMR colour code', 'TX colour code 0 to 15. Empty: the one heard (else 1).', radio=R_F + 'DMR',
      src=FS + '85', maxlen=2, min=0, max=15, blank=True),
    C('slot', '2', [['1', 'TS1'], ['2', 'TS2']], 'DMR slot', 'Time slot when no FRNKCH.CSV row or heard slot says '
      'otherwise.', radio=R_F + 'DMR', src=FS + '85'),
    K('rxcc', 'digits', '', 'DMR: RX only CC', 'The receive filter (FRANKEN 2.4): only calls on this colour code (0 to 15) are played; others show '
      'FILTERED and stay in the heard list. Empty: every call.', radio=R_F + 'DMR', src=FS + '85', maxlen=2, min=0, max=15,
      blank=True),
    K('ysfcall', 'call', '', 'YSF call sign', 'Call sign YSF sends. Empty: the call sign above.', cls='id',
      radio=R_F + 'YSF', src=FS + '85', maxlen=10, blank=True),
    K('dgid', 'digits', '', 'YSF DG-ID', 'TX DG-ID 0 to 99. Empty: the one heard (else 0).', radio=R_F + 'YSF',
      src=FS + '85', maxlen=2, min=0, max=99, blank=True),
    K('rxdg', 'digits', '', 'YSF: RX only DG-ID', 'The receive filter (FRANKEN 2.4): only calls with this DG-ID (0 to 99) are played. Empty: every '
      'call.', radio=R_F + 'YSF', src=FS + '85', maxlen=2, min=0, max=99, blank=True),
    K('p25id', 'digits', '', 'P25 unit ID', 'Your P25 unit ID. Empty: the DMR ID.', cls='id', radio=R_F + 'P25',
      src=FS + '85', maxlen=8, min=1, max=16777215, blank=True, **ID_NUM),
    K('p25tg', 'digits', '', 'P25 talkgroup', 'P25 talkgroup 0 to 65535. Empty: the DMR talkgroup.', radio=R_F + 'P25',
      src=FS + '86', maxlen=5, min=0, max=65535, blank=True),
    K('p25nac', 'hex', '', 'P25 NAC', 'Network access code, hex 000 to FFF. Empty: the one heard (else 293).',
      radio=R_F + 'P25', src=FS + '86', maxlen=3, blank=True),
    K('rxnac', 'hex', '', 'P25: RX only NAC', 'The receive filter (FRANKEN 2.4): only calls with this network access code (hex 000 to FFF) are '
      'played. Empty: every call.', radio=R_F + 'P25', src=FS + '86', maxlen=3, blank=True),
    K('nxdnid', 'digits', '1', 'NXDN unit ID', 'Your NXDN unit ID, 1 to 65519 (65520 and up are reserved; transmit is '
      'refused outside the range).', cls='id', radio=R_F + 'NXDN', src=FS + '86', maxlen=5, min=1, max=65519, **ID_NUM),
    K('nxdntg', 'digits', '', 'NXDN talkgroup', 'NXDN talkgroup 0 to 65535. Empty: the DMR talkgroup.',
      radio=R_F + 'NXDN', src=FS + '86', maxlen=5, min=0, max=65535, blank=True),
    K('ran', 'digits', '1', 'NXDN RAN', 'Radio access number 0 to 63.', radio=R_F + 'NXDN', src=FS + '86', maxlen=2,
      min=0, max=63),
    K('rxran', 'digits', '', 'NXDN: RX only RAN', 'The receive filter (FRANKEN 2.4): only calls with this radio access number (0 to 63) are played. '
      'Empty: every call.', radio=R_F + 'NXDN', src=FS + '86', maxlen=2, min=0, max=63, blank=True),
    K('can', 'digits', '', 'M17 CAN', 'Channel access number 0 to 15. Empty: the one heard (else 0).',
      radio=R_F + 'M17', src=FS + '86', maxlen=2, min=0, max=15, blank=True),
    K('rxcan', 'digits', '', 'M17: RX only CAN', 'The receive filter (FRANKEN 2.4): only calls with this channel access number (0 to 15) are played. '
      'Empty: every call.', radio=R_F + 'M17', src=FS + '86', maxlen=2, min=0, max=15, blank=True),
    B('voice', '1', 'Decode voice', 'Play the voice of the digital modes.', radio=R_F + 'VOICE', src=FS + '86'),
    B('voicetx', '0', 'PTT sends voice', 'The PTT transmits your voice in the TX mode below (needs Apps may transmit '
      'and t2exec=1). Not yet measured on the air.', cls='auto', radio=R_F + 'VOICE', src=FS + '86'),
    C('txmode', '0', [['0', 'Auto (last heard)'], ['1', 'NXDN'], ['2', 'YSF'], ['3', 'P25'], ['4', 'DMR'], ['5', 'M17']],
      'TX mode', 'Mode the PTT transmits in. Auto: the FRNKCH.CSV row or the mode heard last.', cls='auto',
      radio=R_F + 'VOICE', src=FS + '86'),
    C('mute', '1', [['0', 'Heard'], ['1', 'Muted'], ['2', 'Muted while voice']], 'Receiver hiss', 'What you hear of the '
      'receiver between calls.', radio=R_F + 'VOICE', src=FS + '86'),
    B('record', '0', 'Record calls', 'Kept in the file; FRANKEN 2 does not record yet.', radio=R_F + 'RECORDING',
      src=FS + '86'),
    B('log', '1', 'Heard list', 'Every call heard goes to LOG.CSV.', radio=R_F + 'RECORDING', src=FS + '86'),
    B('icomrec', '1', 'Pause Icom REC', "Pause Icom's QSO recorder while FRANKEN runs.", radio=R_F + 'RECORDING',
      src=FS + '86'),
    B('dstar', '1', 'D-STAR heard → DV', "When D-STAR is heard, hand the radio over to Icom's own DV mode.",
      radio=R_F + 'D-STAR', src=FS + '86'),
    I('modes', '31', 1, 31, 'Receivers', 'Bit mask of the receivers to run: 1 NXDN, 2 YSF, 4 P25, 8 DMR, 16 M17; 31 = '
      'all. 0 is refused: with 0 FRANKEN 2 runs no receiver at all (cfg_apply turns 0 into all, then sets the '
      'receivers again from the raw 0; a bug in franken2.c).', src=FS + '116'),
    B('txtest', '0', 'Test burst', 'A test transmission every 20 s. Dummy load only.', cls='auto', src=FS + '117'),
    B('bench', '0', 'Bench (placeholders)', 'Allows transmit with N0CALL / 1234567: dummy load and emulator only.',
      cls='safe', src=FS + '118'),
    I('dmradj', '0', -720, 720, 'DMR timing (samples)', 'DMR repeater timing correction in 24 kHz samples (radio-day '
      'value); the code has no limit, the wizard keeps it within one slot (30 ms).', cls='safe', src=FS + '119'),
    I('txlevel', '100', 25, 200, 'TX deviation (%)', 'Transmit deviation, 25 to 200 %.', cls='safe', src=FS + '120'),
    B('txinv', '0', 'Invert TX', 'Invert the transmitted 4FSK.', cls='safe', src=FS + '121'),
    C('rxpol', '0', [['0', 'Auto (inferred)'], ['1', 'Normal'], ['2', 'Inverted']], 'RX polarity', 'Receive polarity of '
      'DMR and M17 (radio-day value). Auto infers it from a DMR data burst or an M17 LSF, so a call joined after its '
      'header is not heard until its terminator; Normal / Inverted pin it, and such a call is heard from its next '
      'superframe. The wrong one hears nothing of DMR and M17 (no IDs, noise in the speaker): leave it on Auto until '
      'your radio is measured.', src=FS + '122'),
]

# ---------------------------------------------------------------- BEAST.CFG (apps/beast/beast.c SKEY, cfg_load, cfg_set, cfg_extra)
R_B = 'BillyBEAST › BEACON tab › SETTINGS'
BS = 'apps/beast/beast.c:'
BEAST = [
    K('symbol', 'text', '/>', 'APRS symbol', 'Two characters: table and symbol (/> car, /- house, /[ walker).',
      cls='id', radio=R_B + ' (page 1)', src=BS + '264', maxlen=2, minlen=2, widget='aprssym'),
    K('comment', 'text', 'BillyBEAST', 'Beacon comment', 'Text after your position, up to 43 characters.', cls='id',
      radio=R_B + ' (page 1)', src=BS + '265', maxlen=43, blank=True),
    K('path', 'text', 'WIDE1-1,WIDE2-1', 'Digipeater path', 'A-Z, 0-9, - and , only. Empty: direct.',
      radio=R_B + ' (page 1)', src=BS + '265', maxlen=39, blank=True, widget='path', upper=True,
      pattern='^[A-Z0-9,-]*$', pattern_msg='A-Z, 0-9, - and , only'),
    C('beacon', '0', [['0', 'Off'], ['1', 'Fixed interval'], ['2', 'SmartBeaconing']], 'Position beacon',
      'Sends your position by itself.', cls='auto', radio=R_B + ' (page 1)', src=BS + '267'),
    I('interval', '600', 60, 86400, 'Fixed interval (s)', 'Seconds between fixed beacons, 60 and up.',
      radio=R_B + ' (page 1)', src=BS + '267'),
    B('compressed', '1', 'Compressed position', '1 compressed, 0 plain.', radio=R_B + ' (page 1)', src=BS + '268'),
    I('txdelay', '300', 100, 1000, 'TX delay (ms)', 'Flags before the packet, 100 to 1000 ms.', radio=R_B + ' (page 1)',
      src=BS + '268'),
    K('email', 'text', 'EMAIL', 'E-mail gateway', 'Addressee of the e-mail gateway, 1 to 9 characters.',
      radio=R_B + ' (page 1)', src=BS + '266', maxlen=9, minlen=1),
    K('winlink', 'text', 'WLNK-1', 'Winlink gateway', 'Addressee of the Winlink gateway, 1 to 9 characters.',
      radio=R_B + ' (page 1)', src=BS + '266', maxlen=9, minlen=1),
    I('ant', '2', 0, 300, 'Antenna height (m)', 'Antenna above ground, 0 to 300 m (line of sight to repeaters).',
      radio=R_B + ' (page 1)', src=BS + '269'),
    B('voice', '0', 'NAV voice', 'Spoken NAV prompts (VOICE.PAK).', radio=R_B + ' (page 1)', src=BS + '270'),
    K('status', 'text', '', 'Status text', 'Status packet text, up to 43 characters.', radio=R_B + ' › MORE (page 2)',
      src=BS + '285', maxlen=43, blank=True),
    I('statint', '0', 0, 1440, 'Status every (min)', 'Sends the status text by itself every N minutes. 0 = off.',
      cls='auto', radio=R_B + ' › MORE (page 2)', src=BS + '285'),
    K('home', 'latlon', '', 'Home position', 'Latitude,longitude in decimal degrees (e.g. 34.7300,-86.5861), used '
      'without a GPS fix. Empty: none.', cls='id', radio=R_B + ' › MORE (page 2)', src=BS + '285', maxlen=22, blank=True),
    B('alert', '1', 'Alert beep', 'Beep on alerts.', radio=R_B + ' › MORE (page 2)', src=BS + '285'),
    I('prox', '0', 0, 2000, 'Proximity alert (km)', 'Alert when a station comes within N km. 0 = off.',
      radio=R_B + ' › MORE (page 2)', src=BS + '285'),
    B('query', '1', 'Answer queries', 'Answers ?APRS queries by itself.', cls='auto', radio=R_B + ' › MORE (page 2)',
      src=BS + '285', card='0'),
    B('digi', '0', 'Fill-in digipeater', 'Repeats WIDE1-1 packets by itself.', cls='auto',
      radio=R_B + ' › MORE (page 2)', src=BS + '285'),
    K('objsym', 'text', '/E', 'Object symbol', 'Two characters, e.g. /E.', radio=R_B + ' › MORE (page 2)', src=BS + '285',
      maxlen=2, minlen=2, widget='aprssym'),
    B('ppath', '0', 'Proportional path', 'Alternates direct, WIDE1-1 and the full path.', radio=R_B + ' › MORE (page 2)',
      src=BS + '285'),
    B('decay', '0', 'Slow when parked', 'Fixed beacons slow down while you are parked.', radio=R_B + ' › MORE (page 2)',
      src=BS + '285'),
    I('range', '0', 0, 2000, 'Hide beyond (km)', 'Stations farther than N km are hidden. 0 = show all.',
      radio=R_B + ' › MORE (page 2)', src=BS + '285'),
    K('freq', 'freqlist', '144.390', 'APRS frequencies (MHz)', 'Comma list, e.g. 144.390,144.800. BillyBEAST tunes the '
      'radio to the first one when it starts.', cls='safe', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '285',
      maxlen=43),
    I('busy', '0', 0, 65535, 'Busy threshold', 'Automatic beacons wait while the S-meter (raw, as SYSMON shows it) is at '
      'or above N. 0 = only packets count.', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '285'),
    B('is', '0', 'APRS-IS feed', 'Stations from the internet (needs Wi-Fi).', radio=R_B + ' › MORE › MORE (page 3)',
      src=BS + '286'),
    K('isserver', 'hostport', 'rotate.aprs2.net:14580', 'APRS-IS server', 'host:port.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286', maxlen=39),
    K('passcode', 'digits', '', 'APRS-IS passcode', 'Your own passcode for your call (up to 5 digits; this page never '
      'computes one). Empty: receive only.', cls='id', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286', maxlen=5,
      blank=True, secret=True),
    I('isrange', '50', 5, 500, 'APRS-IS radius (km)', 'Filter radius around you, 5 to 500 km.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    B('igate', '0', 'RF → IS gate', 'Gates packets heard on the air to APRS-IS (needs the passcode).',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    I('sbfast', '90', 20, 200, 'SmartBeaconing fast (km/h)', 'Speed for the fast rate.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    I('sbslow', '5', 1, 30, 'SmartBeaconing slow (km/h)', 'Speed for the slow rate.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    I('sbfrate', '60', 30, 600, 'Fast rate (s)', 'Beacon every N s at the fast speed.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    I('sbsrate', '1800', 300, 3600, 'Slow rate (s)', 'Beacon every N s at the slow speed.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '286'),
    I('sbturn', '28', 5, 90, 'Corner: min turn (deg)', 'Smallest turn that sends a beacon.',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '286'),
    I('sbslope', '26', 1, 255, 'Corner: turn slope', 'Turn slope (deg x mph).', radio=R_B + ' › MORE › MORE › MORE (page 4)',
      src=BS + '286'),
    I('sbttime', '30', 5, 300, 'Corner: min time (s)', 'Least time between corner beacons.',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '286'),
    B('igtx', '0', 'IS → RF', 'Sends APRS-IS messages for stations heard on the air over the air.', cls='auto',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '286'),
    K('ssid', 'digits', '', 'APRS SSID', 'Sent as your call + "-SSID" (N0TEST-9). Blank or 0: your call as it is in '
      'BICAT.CFG (an SSID written there still works).', cls='id', radio=R_B + ' › MORE › MORE › MORE (page 4)',
      src=BS + '286', maxlen=2, min=0, max=15, blank=True, pattern='^(0|[1-9][0-9]*)$', pattern_msg='no leading zero'),
    C('maplayer', '0', [['0', 'Layer 1'], ['1', 'Layer 2'], ['2', 'Layer 3'], ['3', 'Layer 4'], ['4', 'Layer 5']],
      'Map layer', 'The map layer shown (MAP › LAYER).', radio='BillyBEAST › MAP › LAYER', src=BS + '271'),
    C('roads', '0', [['0', 'Towers'], ['1', 'Roads + towers'], ['2', 'No overlay'], ['3', 'Roads']], 'Map overlay',
      'What is drawn over the map.', radio='BillyBEAST › MAP › overlay button', src=BS + '272'),
    C('trail', '3', [['1', '1 h'], ['3', '3 h'], ['6', '6 h'], ['12', '12 h'], ['24', '24 h'], ['120', '120 h']],
      'Trail window', 'How long station trails stay on the map.', radio='BillyBEAST › MAP › TRAIL', src=BS + '275'),
    C('symbols', '1', [['0', 'Coloured dots'], ['1', 'BillyBEAST set'], ['2', 'aprs.fi set']], 'Map symbols',
      'Symbol set on the map (SYMBILLY.PAK / SYMAPRS.PAK).', radio=R_B + ' › SYM button', src=BS + '274'),
    B('mapms', '0', 'Tile draw time', 'Shows the map tile draw time (development).', src=BS + '273'),
    C('theme', '0', [['0', 'Dark'], ['1', 'Day (sunlight)'], ['2', 'Night (red)'], ['3', 'Auto']], 'Colour theme',
      'BillyBEAST\'s colours: dark, a bright day theme for sunlight, red night colours, or auto (night colours after dark). '
      'The restyle (BFONT.PAK); touch the theme chip at the top right to change it.', radio='BillyBEAST › status strip › theme chip', src=BS + '277'),
    C('fontsize', '1', [['0', 'Built-in font'], ['1', 'Normal (BFONT.PAK)'], ['2', 'Large (BFONTL.PAK)']], 'Text size',
      'The restyle\'s fonts from the card: normal, large, or B-ICAT\'s built-in font (also used when the pack is missing).',
      radio=None, src=BS + '278'),
    C('rows', '0', [['0', 'Normal (22 px, 8 rows)'], ['1', 'Dense (16 px, 10 rows)']], 'List rows',
      'Row height of BillyBEAST\'s lists: normal rows are easier to touch, dense ones show more.',
      radio=None, src=BS + '279'),
]

# ---------------------------------------------------------------- the QSO automation keys (apps/common/autoseq.h AS_KEYS, as_cfg_default)
AS = 'apps/common/autoseq.h:'
# the user slots (apps/common/autoslot.h sl_check): what each protocol can send. The apps read a slot as it is
# (autoseq.h as__slots: no upper-casing, no check), so the wizard checks what AUTOSET would.
FT_CHARS = ' 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-./?'        # ftx_pack.h FTX_C42: FT8 / FT4 / Q65 free text
JT4_CHARS = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?'       # jt4_msg.h jt4_txt: JT4 free text
FT_TEXT = 13                                                   # free text: 13 characters (FT and JT4)
JS8_CHARS = ' EATRHSNIOGFWMUCLD532Q1J0X!?+-.KVB/7689' + '4@'    # js8_proto.h JS8_HUFF (known codes), and @ (sl_check)
JS8_CQ = ['CQ CQ CQ', 'CQ DX', 'CQ CQ']                        # js8_proto.h JS8_CQ of this (own-code) line
JS8_GROUPS = ['@ALLCALL', '@APRSIS']                           # js8_proto.h JS8_GROUPS
JS8_MAX, JS8_ENDT = 31, 23                                     # SL_MAX; autoseq.h endt[24] (the closing text) keeps 23
_JS8_NO = ''.join(c for c in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ' if c not in JS8_CHARS)
SLOT = {
    'ft': dict(maxlen=FT_TEXT, pattern='^(CQ ([A-Z]{1,4}|[0-9]{3})|(?!CQ )' + char_class(FT_CHARS) + '{1,%d})$' % FT_TEXT,
               pattern_msg='"CQ" and one word (1-4 letters or 3 digits), or 13 characters of A-Z 0-9 space + - . / ?',
               help='A message of your own, in capitals: "CQ" and one word (CQ POTA, CQ DX, CQ 145) for "CQ uses", or '
                    'free text of up to 13 characters of A-Z 0-9 space + - . / ? (TNX 73 GL) for "Closing 73 uses". The '
                    'apps send a slot as it stands in the file; the wizard checks the characters and the length. AUTOSET '
                    'on the radio also takes longer standard messages and checks them in full. Empty: AUTOSET shows its '
                    'starter texts while every slot is empty.'),
    'jt4': dict(maxlen=FT_TEXT, pattern='^(?!CQ )' + char_class(JT4_CHARS) + '{1,%d}$' % FT_TEXT,
                pattern_msg='13 characters of A-Z 0-9 space + - . / ?, and no "CQ " (JT4 has no CQ words)',
                help='A message of your own, in capitals: free text of up to 13 characters of A-Z 0-9 space + - . / ? '
                     '(TNX 73 GL) for "Closing 73 uses"; JT4 has no CQ words. The app sends a slot as it stands in the '
                     'file; the wizard checks the characters and the length, AUTOSET on the radio also takes standard '
                     'messages. Empty: AUTOSET shows its starter texts while every slot is empty.'),
    'js8': dict(maxlen=JS8_MAX, pattern='^(' + '|'.join(JS8_CQ) + '|(?!CQ( |$))(?!@(?!(' + '|'.join(g[1:] for g in JS8_GROUPS)
                + ')( |$)))' + char_class(JS8_CHARS) + '{1,%d})$' % JS8_MAX,
                pattern_msg=f'{", ".join(JS8_CQ[:-1])} or {JS8_CQ[-1]}, or up to {JS8_MAX} characters JS8 can send '
                            f'(A-Z without {" ".join(_JS8_NO)}, 0-9, space ! ? + - . / @; @ only as '
                            f'{" or ".join(JS8_GROUPS)})',
                help=f'A message of your own, in capitals: a CQ form this JS8 knows ({", ".join(JS8_CQ)}) for "CQ uses", '
                     f'"CALL text" or "@ALLCALL text", or plain text, up to {JS8_MAX} characters JS8 has codes for (no '
                     f'{", ".join(_JS8_NO)}). As the closing 73 ("Closing 73 uses") only the first {JS8_ENDT} characters '
                     'are sent. The app sends a slot as it stands in the file; AUTOSET on the radio also checks that a '
                     'directed message fits 6 JS8 frames with your call. Empty: AUTOSET shows its starter texts while '
                     'every slot is empty.'),
}


def automation(app, radio, proto='ft'):
    R = 'AUTOSET (' + radio + ')'
    sl = SLOT[proto]
    keys = [
        C('classic', '0', [['0', 'Automation'], ['1', 'Classic (as before)']], 'Style', 'Classic: the app as it was '
          'before the automation (manual, 8 tries, no extras).', radio=R, src=AS + '195'),
        C('auto', '0', [['0', 'Manual'], ['1', 'Semi-auto'], ['2', 'Full auto']], 'Mode', 'Semi-auto answers and '
          'finishes QSOs; full auto also picks stations and calls CQ by itself.', cls='auto', radio=R, src=AS + '193'),
        I('tries', '5', 1, 15, 'Attempts', 'Tries per step before giving up, 1 to 15.', radio=R, src=AS + '193'),
        C('after', '0', [['0', 'Next station'], ['1', 'Call CQ'], ['2', 'Stop']], 'After no answer',
          'What full auto does when a station does not answer.', radio=R, src=AS + '193'),
        B('queue', '1', 'QSO queue', 'Stations that call during a QSO are worked next.', radio=R, src=AS + '195'),
        C('pri', '0', [['0', 'Order heard'], ['1', 'Strongest'], ['2', 'Farthest']], 'Priority', 'Which CQ full auto '
          'answers first.', radio=R, src=AS + '193'),
        K('inc', 'text', '', 'Only prefixes', 'Full auto calls only these prefixes / calls (space separated).',
          radio=R, src=AS + '207', maxlen=30, blank=True),
        K('exc', 'text', '', 'Skip prefixes', 'Full auto never calls these prefixes / calls.', radio=R, src=AS + '207',
          maxlen=30, blank=True),
        K('cqw', 'text', '', 'Only CQ words', 'Full auto answers only CQs with one of these words (POTA SOTA; CQ = '
          'plain).', radio=R, src=AS + '208', maxlen=22, blank=True),
        C('cool', '1', [['0', 'Rest of day'], ['1', '10 min'], ['2', '30 min'], ['3', '60 min']], 'Cooldown, no answer',
          'How long a station that did not answer is left alone.', radio=R, src=AS + '193'),
        C('band', '1', [['0', 'Any band'], ['1', 'Per band']], 'Cooldown / worked', 'Per band: the same station on another '
          'band is a new one.', radio=R, src=AS + '195'),
        K('watch', 'text', '', 'Watch list', 'Calls / prefixes that give an alert line.', radio=R, src=AS + '207',
          maxlen=30, blank=True),
        B('alert', '1', 'Alert + call first', 'A watched station is announced, and full auto calls it first.', radio=R,
          src=AS + '196'),
        I('sched', '0', 0, 240, 'CQ every (min)', 'Automatic CQ windows every N minutes. 0 = off.', cls='auto',
          radio=R, src=AS + '195'),
        I('slen', '5', 1, 240, 'CQ window (min)', 'Length of each CQ window.', radio=R, src=AS + '195'),
        I('run', '0', 0, 240, 'Run (min)', 'After N minutes of automatic operation, rest. 0 = off.', radio=R,
          src=AS + '194'),
        I('rest', '5', 1, 60, 'Rest (min)', 'Receive-only rest after a run.', radio=R, src=AS + '194'),
        B('strip', '1', 'TX state strip', 'Next TX slot, step, attempt, refusals on the app screen.', radio=R,
          src=AS + '196'),
        B('qline', '1', 'QSO line in the log', 'A line per QSO in the daily log next to the ADIF record.', radio=R,
          src=AS + '196'),
        B('stats', '1', 'Statistics', 'QSO / call / no-answer / TX / rest counts.', radio=R, src=AS + '196'),
        I('dx', '3000', 0, 20000, 'DX marker from (km)', 'Stations at least this far get a DX mark.', radio=R,
          src=AS + '194'),
        I('hzlo', '200', 200, 2800, 'TX audio low (Hz)', 'Lowest TX audio frequency.', cls='safe', radio=R,
          src=AS + '194'),
        I('hzhi', '2800', 200, 2800, 'TX audio high (Hz)', 'Highest TX audio frequency, at least low + 100.',
          cls='safe', radio=R, src=AS + '194'),
    ]
    for n in range(1, 9):
        keys.append(K(f'slot{n}', 'text', '', f'Slot {n}', sl['help'], radio=R, src='apps/common/autoseq.h:778',
                      maxlen=sl['maxlen'], blank=True, upper=True, pattern=sl['pattern'], pattern_msg=sl['pattern_msg']))
    keys += [
        C('cqslot', '0', [['0', 'Plain CQ']] + [[str(n), f'Slot {n}'] for n in range(1, 9)], 'CQ uses',
          'Our CQ is "CQ <word>" with the word of this slot (CQ POTA).', radio=R, src=AS + '197'),
        C('endslot', '0', [['0', '73']] + [[str(n), f'Slot {n}'] for n in range(1, 9)], 'Closing 73 uses',
          'Our closing 73 is this slot\'s text.', radio=R, src=AS + '197'),
    ]
    return keys


FT8 = automation('ft8', 'FT8: touch the SET: line')
FT4 = automation('ft4', 'FT4: SET')
Q65 = [C('q65mode', '3', [[str(i), f'{p}{s}'] for i, (p, s) in enumerate((p, s) for p in ('15', '30', '60') for s in 'ABC')],
         'Mode', 'Period (15 / 30 / 60 s) and submode A / B / C.', radio='Q65 › MODE', src='apps/q65/q65.c:199'),
       B('wide', '0', 'WIDE', 'Off: DEEP search; on: WIDE.', radio='Q65 › DEEP / WIDE button', src='apps/q65/q65.c:200'),
       I('marker', '1000', 200, 2900, 'TX marker (Hz)', 'TX audio frequency marker, at most 3500 - 65 x the tone '
         'spacing of the mode: 2900 Hz, but 2633 for 15B and 30C, 1766 for 15C (the app would move it down).',
         radio='Q65 › touch the waterfall', src='apps/q65/q65.c:201'),
       ] + automation('q65', 'Q65: SET')
JT4 = [C('sub', 'G', [[c, c] for c in 'ABCDEFG'], 'Submode', 'JT4 submode: A for HF, G for microwave beacons.',
         src='apps/jt4pi4/digi4.c:332', card='A', dup='last', window=511),
       ] + automation('jt4', 'JT4: touch the SET: line', 'jt4')
JT65 = [C('sub', 'A', [[c, c] for c in 'ABC'], 'Submode', 'JT65 submode: A for HF, B / C (2 x / 4 x the tone spacing) '
          'for VHF and EME.', src='apps/jt65/jt65.c:306', card='A', dup='last', window=511),
        ] + automation('jt65', 'JT65: touch the SET: line', 'jt4')       # work/jtk: 72-bit messages as JT4
JT9 = [C('sub', 'A', [[c, c] for c in 'ABCDEFGH'], 'Submode', 'JT9 submode: A for HF (15.6 Hz wide); B..H: the slow '
         'submodes with 2 to 128 x the tone spacing.', src='apps/jt65/jt65.c:306', card='A', dup='last', window=511),
       ] + automation('jt9', 'JT9: touch the SET: line', 'jt4')
JS8 = [B('dec', '0', 'JS8C decoder', 'Starts JS8C.APP instead (only when JS8C.APP is on the card; this release does '
         'not ship it).', radio='JS8 › SET › Decoder', src='apps/js8/js8.c:260'),
       C('speed', '0', [['0', 'Normal'], ['1', 'Fast'], ['2', 'Turbo']], 'Speed', 'JS8 speed at start.',
         radio='JS8 › MODE button', src='apps/js8/js8.c:518'),
       I('txhz', '1500', 300, 2700, 'TX audio (Hz)', 'TX audio frequency.', radio='JS8 screen', src='apps/js8/js8.c:517'),
       ] + automation('js8', 'JS8: SET › AUTO SEQUENCE', 'js8')

# ---------------------------------------------------------------- WSPR.CFG (apps/wspr/wspr.c read_cfg)
WSPR = [
    C('dbm', '37', [[str(d), f'{d} dBm'] for d in range(0, 61) if d % 10 in (0, 3, 7)], 'Reported power (dBm)',
      'The power your WSPR beacon reports.', src='apps/wspr/wspr.c:318'),
    I('txhz', '1500', 1410, 1590, 'TX audio (Hz)', 'TX audio frequency of the beacon (a waterfall touch changes it for '
      'the session).', src='apps/wspr/wspr.c:319'),
]

# ---------------------------------------------------------------- BBIT.CFG (B-BIT 2: apps/bbit2/bbit2.c cfg_load, KEYS, the SET form FR[])
BB, R_BB = 'apps/bbit2/bbit2.c:', 'B-BIT 2 › SET (second button page, or F11)'
R_BM = 'B-BIT 2 main screen (kept when you leave)'
BBIT = [
    C('mode', '0', [['0', 'PSK'], ['1', 'RTTY'], ['2', 'CW'], ['3', 'Olivia'], ['4', 'Contestia'], ['5', 'DominoEX'],
                    ['6', 'THOR'], ['7', 'MFSK']], 'Mode', 'Mode at start.', radio=R_BM, src=BB + '248'),
    I('hz', '1000', 200, 2900, 'Audio frequency (Hz)', 'Receive / transmit audio frequency at start.', radio=R_BM,
      src=BB + '248'),
    I('wpm', '20', 5, 60, 'CW speed (WPM)', 'CW speed, 5 to 60.', radio=R_BM, src=BB + '248'),
    B('rev', '0', 'Reverse', 'RTTY reversed.', radio=R_BM, src=BB + '248'),
    B('afc', '1', 'AFC', 'Automatic frequency control.', radio=R_BM, src=BB + '249'),
    C('sql', '1', [['0', 'Off'], ['1', 'Normal'], ['2', 'High']], 'Squelch', 'Squelch level.', radio=R_BM, src=BB + '249'),
    C('psk', '31', [['31', 'PSK31'], ['63', 'PSK63'], ['125', 'PSK125']], 'PSK speed', 'Baud rate of PSK / QPSK.',
      radio=R_BM, src=BB + '249'),
    B('qpsk', '0', 'QPSK', 'QPSK instead of BPSK.', radio=R_BM, src=BB + '249'),
    C('baud', '45', [['45', '45.45 Bd'], ['50', '50 Bd'], ['75', '75 Bd']], 'RTTY baud', 'RTTY speed.', radio=R_BM,
      src=BB + '250'),
    C('shift', '170', [['170', '170 Hz'], ['425', '425 Hz'], ['850', '850 Hz']], 'RTTY shift', 'RTTY shift.',
      radio=R_BM, src=BB + '250'),
    C('olivia', '0', [[str(i), str(i)] for i in range(5)], 'Olivia submode', 'Olivia tones / bandwidth index 0 to 4.',
      radio=R_BM, src=BB + '251'),
    C('contestia', '0', [[str(i), str(i)] for i in range(5)], 'Contestia submode', 'Contestia tones / bandwidth index 0 '
      'to 4.', radio=R_BM, src=BB + '251'),
    C('mfsk', '16', [['16', 'MFSK16'], ['32', 'MFSK32']], 'MFSK speed', 'MFSK16 or MFSK32.', radio=R_BM, src=BB + '251'),
    C('dex', '16', [[str(s), f'DominoEX {s}'] for s in (4, 5, 8, 11, 16, 22)], 'DominoEX speed', 'DominoEX speed.',
      radio=R_BM, src=BB + '252'),
    C('thor', '16', [[str(s), f'THOR {s}'] for s in (4, 5, 8, 11, 16, 22)], 'THOR speed', 'THOR speed.', radio=R_BM,
      src=BB + '252'),
    C('classic', '0', [['0', 'B-BIT 2.2'], ['1', 'Classic (2.1)']], 'Style', 'Classic: the 2.1 screen without the '
      'automation.', radio=R_BB, src=BB + '156'),
    B('bandbtn', '1', 'BAND button', 'Band button on the bottom row.', radio=R_BB, src=BB + '156'),
    C('free', '1', [['0', 'Off'], ['1', 'Move RX+TX'], ['2', 'TX offset only']], 'FREE button', 'What FREE does.',
      radio=R_BB, src=BB + '156'),
    I('guard', '50', 0, 500, 'FREE guard (Hz)', 'Distance FREE keeps from other signals.', radio=R_BB, src=BB + '156'),
    I('hzlo', '300', 200, 2800, 'Audio low (Hz)', 'Lowest TX audio frequency.', cls='safe', radio=R_BB, src=BB + '156'),
    I('hzhi', '2700', 200, 2900, 'Audio high (Hz)', 'Highest TX audio frequency, at least low + 300.', cls='safe',
      radio=R_BB, src=BB + '157'),
    I('cqn', '5', 0, 99, 'CQ calls', 'A CQ repeat stops after N calls without an answer. 0 = no limit (repeats until '
      'answered).', cls='auto', radio=R_BB, src=BB + '157'),
    I('cqgap', '30', 5, 600, 'Listen between (s)', 'Seconds of listening between repeated CQs.', radio=R_BB,
      src=BB + '157'),
    I('cqmac', '0', 0, 12, 'CQ macro', 'TXMEM macro used for CQ (0 = the first CQ).', radio=R_BB, src=BB + '157'),
    I('sched', '0', 0, 240, 'CQ every (min)', 'Automatic CQ windows every N minutes. 0 = off.', cls='auto', radio=R_BB,
      src=BB + '157'),
    I('slen', '5', 1, 240, 'CQ window (min)', 'Length of each CQ window.', radio=R_BB, src=BB + '158'),
    I('run', '0', 0, 240, 'Run (min)', 'After N minutes of automatic operation, rest. 0 = off.', radio=R_BB,
      src=BB + '158'),
    I('rest', '5', 1, 60, 'Rest (min)', 'Receive-only rest after a run.', radio=R_BB, src=BB + '158'),
    C('cool', '1', [['0', 'Rest of day'], ['1', '10 min'], ['2', '30 min'], ['3', '60 min']], 'Cooldown after a QSO',
      'How long a worked station is left alone.', radio=R_BB, src=BB + '158'),
    C('band', '1', [['0', 'Any band'], ['1', 'Per band']], 'Cooldown / worked', 'Per band: the same station on another '
      'band is a new one.', radio=R_BB, src=BB + '158'),
    B('autolog', '1', 'Log on 73 / SK', 'Log the QSO when 73 / SK is sent.', radio=R_BB, src=BB + '159'),
    B('wkd', '1', 'Worked-before marks', 'Mark stations worked before.', radio=R_BB, src=BB + '159'),
    B('strip', '1', 'TX state strip', 'TX state line on the screen.', radio=R_BB, src=BB + '159'),
    B('stats', '1', 'Statistics', 'QSO / CQ counts.', radio=R_BB, src=BB + '159'),
    B('qline', '1', 'QSO line in daily log', 'A line per QSO in the daily log.', radio=R_BB, src=BB + '159'),
    I('scr', '0', 0, 8, 'Script', 'QSO script 1 to 8 (BBITSCR.TXT) that answers by itself. 0 = off.', cls='auto',
      radio=R_BB, src=BB + '160'),
    I('stries', '3', 1, 9, 'Script attempts', 'Tries per script step.', radio=R_BB, src=BB + '160'),
    I('swait', '45', 10, 600, 'Script wait (s)', 'Seconds a script waits for an answer.', radio=R_BB, src=BB + '160'),
    B('eid', '0', 'End-of-TX ID', 'Sends your call at the end of transmissions by itself.', cls='auto', radio=R_BB,
      src=BB + '160'),
    I('eidmin', '10', 1, 30, 'ID every (min)', 'Minutes between IDs.', radio=R_BB, src=BB + '160'),
    C('rstmode', '0', [['0', 'Measured'], ['1', 'Fixed']], 'Report', '{RST}: measured from the signal, or the fixed '
      'report below.', radio=R_BB, src=BB + '161'),
    I('rstfix', '599', 111, 599, 'Fixed report', 'The fixed {RST}.', radio=R_BB, src=BB + '161'),
    C('rsq', '1', [['0', 'RST'], ['1', 'RSQ']], 'PSK / QPSK report', 'Report format for PSK / QPSK.', radio=R_BB,
      src=BB + '161'),
]

# ---------------------------------------------------------------- CWDX.CFG (apps/cwdx/cwdx.c cfg_load; editor apps/cwdx/cwdxset.c SK[])
CW, R_CW = 'apps/cwdx/cwdx.c:', 'CWDX › SET'
CWDX = [
    I('lo', '300', 100, 2900, 'Low edge (Hz)', 'Lower edge of the decode window, 100 and up.', radio=R_CW, src=CW + '79'),
    I('hi', '2700', 200, 3000, 'High edge (Hz)', 'Upper edge of the decode window, up to 3000, at least low + 100.',
      radio=R_CW, src=CW + '80'),
    I('det', '6', 0, 99, 'Find threshold (dB)', 'A signal this far above the noise is decoded.', radio=R_CW,
      src=CW + '81'),
    I('sql', '12', 0, 99, 'Squelch (dB)', 'Squelch of the decoded text.', radio=R_CW, src=CW + '82'),
    I('maxch', '24', 1, 24, 'Signals at once', 'Signals decoded at once, 1 to 24.', radio=R_CW, src=CW + '83'),
    C('eng', 'NN', [['NN', 'NN'], ['FIT', 'FIT'], ['MF', 'MF'], ['OFF', 'OFF']], 'Second decoder', 'Engine on the '
      'selected signal (exact upper case).', radio=R_CW, src=CW + '91'),
    I('tag', '12', 4, 24, 'Letters per tag', 'Letters shown per signal tag, 4 to 24.', radio=R_CW, src=CW + '84'),
    K('pitch', 'digits', '', 'CW pitch (Hz)', "200 to 1500. Empty: the radio's own CW pitch (600 if it has none).",
      radio=R_CW, src=CW + '85', maxlen=4, min=200, max=1500, blank=True),
    B('spots', '1', 'CQ / TEST to SPOTS.TXT', 'Stations calling CQ / TEST go to SPOTS.TXT, once their call is sure '
      '(read twice alike, or confirmed by MASTER.SCP).', radio=R_CW, src=CW + '86'),
    K('alert', 'call', '', 'DX alert: the call', 'CWDX shows this call, blinking, with its frequency in the title as soon as '
      'any signal sends it (a reading one dot or dash off shows with ?). Empty: no alert.', radio=R_CW, src=CW + '90',
      maxlen=10, blank=True),
    B('scp', '1', 'Call list MASTER.SCP', 'Use MASTER.SCP on the card (a sorted list of calls, one per line) to confirm '
      'and correct calls. No file: CWDX works without it.', radio=R_CW, src=CW + '87'),
    B('trust', '1', 'Hide lanes of noise', 'Lanes that print only noise letters stay off the tags and the lane list (the '
      'decoder still reads them).', radio=R_CW, src=CW + '88'),
    B('pile', '0', 'Pile-up line (PILE)', 'The last lane shows where the DX listens: the last reports, the pattern and the '
      'next frequency. The PILE button turns it on and off.', radio=R_CW, src=CW + '89'),
]

# ---------------------------------------------------------------- NIXIE.CFG (apps/nixie/nixie.c cfg_load, the form F[]; utcoff: nxcfg.h)
NX, R_NX = 'apps/nixie/nixie.c:', 'NIXIE › hold the screen 0.7 s and release'
NIXIE = [
    C('theme', '0', [['0', 'Classic neon'], ['1', 'Ice blue'], ['2', 'Phosphor'], ['3', 'Violet argon'], ['4', 'Red alert'],
                     ['5', 'Custom (the colours below)']], 'Theme', 'Tube colours.', radio=R_NX, src=NX + '70'),
    C('start', 'half', [['half', 'Half screen'], ['full', 'Full screen'], ['map', 'World map'], ['ham', 'Ham clock']], 'Start in',
      'View at start. World map: the gray-line map with the stations heard (full screen). Ham clock: UTC and local '
      'time, a small gray-line map, the Sun and the Moon (full screen).', radio=R_NX, src=NX + '71'),
    K('idle', 'digits', '0', 'Full after idle (s)', 'Goes full screen after N idle seconds (the world map when it is '
      'the start view). 0 = never.', radio=R_NX, src=NX + '72', maxlen=5, min=0, max=99999),
    C('shows', '0', [['0', 'HH:MM big'], ['1', 'HH:MM:SS']], 'Full screen shows', 'Big HH:MM or six tubes.', radio=R_NX,
      src=NX + '73'),
    C('h12', '0', [['0', '24 h'], ['1', '12 h']], 'Hours', '24 or 12 hour clock.', radio=R_NX, src=NX + '74'),
    C('maphours', '3', [['1', '1 h'], ['3', '3 h'], ['12', '12 h'], ['24', '24 h']], 'Map: stations of the last',
      'The world map shows the stations heard in this many hours (read from the logs on the card).', radio=R_NX,
      src=NX + '75'),
    C('mapmodes', '0', [['0', 'All'], ['1', 'FT8 / FT4'], ['2', 'WSPR'], ['3', 'JS8'], ['4', 'APRS'], ['5', 'All but APRS']],
      'Map: stations shown', 'Which stations the world map shows (APRS: BillyBEAST\'s position log).', radio=R_NX,
      src=NX + '76'),
    K('utcoff', 'text', '0', "Clock ahead of UTC (h)", "Hours the radio's clock is ahead of UTC: -5 for US "
      "Eastern standard time, 5.5 for India, 0 when the clock is set to UTC. Used when the GPS gives no time (with a "
      "GPS time NIXIE measures the clock's offset itself) and, with Local time from = The offset below, as the local "
      "time. Empty: 0.", radio=R_NX, src=NX + '77', maxlen=6, blank=True,
      pattern='^(-?(0?[0-9]|1[01])(\\.(0|25|5|75))?|-12(\\.0)?|1[23](\\.(0|25|5|75))?|14(\\.0)?)$',
      pattern_msg='hours from -12 to 14, quarter hours as .25, .5 or .75 (like -5 or 5.5)'),
    C('tz', 'auto', [['auto', 'Position (GPS / locator)'], ['manual', 'The offset below']], 'Local time from',
      'Position: the local time zone and daylight saving at the GPS position (else the locator) from NIXIE\'s table '
      'NIXTZ.BIN on the card; at sea the nautical zone. The offset below: the hand-set offset, as before v0.4.',
      radio=R_NX, src=NX + '78'),
] + [K(k, 'hex', d, l, 'RRGGBB colour of the custom theme (theme 5).', src=NX + '49', maxlen=6, minlen=6)
     for k, d, l in (('custom_core', 'ffecc4', 'Custom: core'), ('custom_hot', 'ffb25c', 'Custom: hot'),
                     ('custom_neon', 'ff7a1e', 'Custom: neon'), ('custom_halo', 'ff6010', 'Custom: halo'),
                     ('custom_cathode', '4a3426', 'Custom: cathode'), ('custom_glass', '100c0a', 'Custom: glass'),
                     ('custom_bg', '111111', 'Custom: background'))]

# ---------------------------------------------------------------- SCOPE3D.CFG (apps/scope3d/scope3d.c cfg_load, the settings strip)
S3, R_S3 = 'apps/scope3d/scope3d.c:', 'SCOPE3D › hold the panel 0.7 s and release'
SCOPE3D = [
    C('mode', 'FT8', [['FT8', 'FT8'], ['FT4', 'FT4']], 'Calls from', 'Decoder whose call signs float over their signals.',
      radio=R_S3, src=S3 + '73'),
    C('tilt', '2', [['1', 'Low'], ['2', 'Middle'], ['3', 'High']], 'Tilt', 'View angle of the 3D stack (also a touch on '
      'the left third).', radio='SCOPE3D › touch the left third', src=S3 + '74'),
    C('depth', '40', [['20', '20 sweeps (2.6 s)'], ['40', '40 sweeps (5.1 s)'], ['60', '60 sweeps (7.7 s)']], 'Depth',
      'Sweeps shown, 128 ms each (also a touch on the right third).', radio='SCOPE3D › touch the right third', src=S3 + '75'),
    C('colours', '0', [['0', 'Ember'], ['1', 'Phosphor'], ['2', 'Ice']], 'Colours', 'Colour scheme of the stack.',
      radio=R_S3, src=S3 + '76'),
    C('source', 'AUDIO', [['AUDIO', 'Receive audio (0-3.5 kHz)'], ['RADIO', "Icom's scope sweep"], ['WIDE', 'The whole scope band (stitched)']],
      'Source', "What the stack shows: the receive audio, Icom's own sweep of the scope window, or the scope band of the dial "
      'stitched from 995 kHz windows (B-ICAT API 34; an older runtime falls back to the audio).', radio=R_S3, src=S3 + '77'),
]

# ---------------------------------------------------------------- SSTV.CFG (apps/sstv/sstv.c cfg_load; modes apps/common/sstv_rx.h)
SSTV_MODES = ['Martin M1', 'Martin M2', 'Scottie S1', 'Scottie S2', 'Scottie DX', 'Robot 36', 'PD 90', 'PD 120', 'PD 180',
              'Martin M3', 'Martin M4', 'Scottie S3', 'Scottie S4', 'Robot 12', 'Robot 24', 'Robot 72', 'PD 50', 'PD 160',
              'PD 240', 'PD 290', 'Wraase SC2-180', 'Pasokon P3', 'Pasokon P5', 'Pasokon P7', 'Robot BW 8',
              'Robot BW 12', 'Robot BW 24', 'AVT 90']
SSTV = [
    C('mode', 'Martin M1', [[m, m] for m in SSTV_MODES], 'TX mode', 'SSTV mode for sending.',
      radio='SSTV › TX mode list', src='apps/sstv/sstv.c:453'),
    C('save', 'jpg', [['jpg', 'JPEG'], ['bmp', 'BMP'], ['both', 'Both']], 'Save received pictures as', 'File type of '
      'received pictures.', radio='SSTV › RX › SAVE', src='apps/sstv/sstv.c:454'),
]

# ---------------------------------------------------------------- FREEDV.CFG (apps/freedv2/freedv2.c cfg_load: the first line only)
FREEDV = [
    C('mode', '1600', [['1600', '1600'], ['700D', '700D'], ['700E', '700E']], 'Mode', 'FreeDV mode at start.',
      radio='FreeDV › MODE button', src='apps/freedv2/freedv2.c:149'),
]

# ---------------------------------------------------------------- DTMF.CFG (apps/common/dtmf.h DT_CK, read by dt_rules_init)
DT = 'apps/common/dtmf.h:'
DTMF = [
    I('tries', '3', 1, 9, 'Wrong PINs before the lock', 'After this many wrong PINs in a row DTMF.APP locks (every '
      'command refused). The PIN itself is in DTMF.KEY, which the wizard never writes.', cls='safe', src=DT + '123'),
    I('lockmin', '10', 1, 60, 'Lock (min)', 'Minutes the lock holds after the wrong PINs.', cls='safe', src=DT + '124'),
    I('gap', '3', 1, 9, 'Gap between keys (s)', 'An entry with no key for this many seconds is dropped.',
      src=DT + '125'),
    I('again', '5', 0, 60, 'Same code again after (s)', 'The same code sent again within this many seconds is refused '
      '(an accidental double send). 0 = never refused.', src=DT + '126'),
    I('tmo', '5', 1, 30, 'Answer timeout (s)', 'Seconds DTMF.APP waits for the webhook (http://, no TLS) or the MQTT broker to answer.',
      src=DT + '127'),
    I('mqttka', '60', 10, 255, 'MQTT keep alive (s)', 'Keep alive DTMF.APP puts in its MQTT CONNECT, 10 to 255 seconds. '
      'It connects once per command and leaves at once, so this rarely matters.', src=DT + '128'),
    K('mqtt', 'hostport', '', 'MQTT broker', 'host:port of the MQTT 3.1.1 broker on your LAN for the codes with mqtt= in '
      'DTMF.TXT (e.g. <server>:1883). No TLS: the network service of the radio has none, so the user name and password '
      'cross the LAN in the clear. Empty: no MQTT.', src=DT + '134', maxlen=39, blank=True),
    K('mqttuser', 'text', '', 'MQTT user name', 'User name for the broker. The password goes on line 2 of DTMF.KEY, which '
      'you write on a PC (never the wizard). Empty: connect without a user name.', src=DT + '135', maxlen=23, blank=True,
      pattern='^[A-Za-z0-9._@-]*$', pattern_msg='letters, digits and . _ @ -'),
]
# ---------------------------------------------------------------- MAIL.CFG / MAIL.KEY (apps/mail/mail.c CK[], cfg_load, cfg_clamp, key_present)
ML, R_ML = 'apps/mail/mail.c:', 'MAIL › SETUP'
MAIL = [
    K('mailssid', 'text', '', 'Mail SSIDs', 'Which SSIDs of your call count as yours for mail heard on the channel, e.g. '
      '"0 7 10" (0 to 15, spaces or commas). Empty: every SSID.', radio=R_ML, src=ML + '98', maxlen=23, blank=True, widget='ssidlist',
      pattern='^([0-9]|1[0-5])?([ ,]+([0-9]|1[0-5]))*[ ,]*$', pattern_msg='SSIDs 0 to 15, separated by spaces or commas'),
    K('bbs', 'text', '', 'Link: BBS or node', 'The station LINK connects to (CALL or CALL-SSID). Empty: type it on the '
      'radio.', radio=R_ML, src=ML + '98', maxlen=9, blank=True, upper=True, widget='ax25call',
      pattern='^[A-Z0-9]{1,6}(-([0-9]|1[0-5]))?$', pattern_msg='a call of 1 to 6 letters and digits, -SSID 0 to 15'),
    K('path', 'text', '', 'Link: via', 'Digipeaters on the way to the BBS, in order (N0DIG WIDE2-1). Empty: direct.',
      radio=R_ML, src=ML + '98', maxlen=39, blank=True, upper=True, pattern='^[A-Z0-9 ,-]*$',
      pattern_msg='calls (A-Z, 0-9, -SSID) separated by spaces or commas'),
    I('t1', '6', 2, 30, 'T1 retry time (s)', 'Seconds MAIL waits for an answer before it asks again, 2 to 30. Slow '
      'digipeater paths need more.', radio=R_ML, src=ML + '99'),
    I('n2', '10', 1, 20, 'N2 retries', 'Tries before the link gives up, 1 to 20.', radio=R_ML, src=ML + '99'),
    I('paclen', '128', 32, 256, 'Packet length', 'Bytes of text per frame, 32 to 256.', radio=R_ML, src=ML + '99'),
    I('maxframe', '4', 1, 7, 'Frames per turn', 'Frames sent before waiting for the answer (k), 1 to 7.', radio=R_ML,
      src=ML + '100'),
    I('txdelay', '300', 100, 1000, 'TX delay (ms)', 'Flags before the first frame of a transmission, 100 to 1000 ms.',
      radio=R_ML, src=ML + '100'),
    K('wlhost', 'text', 'server.winlink.org', 'Winlink server', "The Winlink telnet server (the Winlink system's own "
      'address is the default).', radio=R_ML, src=ML + '100', maxlen=39, pattern='^[A-Za-z0-9.-]+$',
      pattern_msg='a host name: letters, digits, dots and hyphens'),
    I('wlport', '8772', 1, 65535, 'Winlink port', 'TCP port of the Winlink telnet server.', radio=R_ML, src=ML + '101'),
    B('pmstx', '0', 'Mailbox answers connects', 'MAIL 1.1: the personal mailbox answers connects to your call with the '
      'SSID below, and transmits by itself (list, read, leave mail for you). Only while Apps may transmit is On, the radio '
      'is in FM-D and DATA MOD is WLAN. Test into a dummy load first. Off: MAIL never answers.', cls='auto', radio=R_ML,
      src=ML + '102'),
    I('pmsssid', '1', 0, 15, 'Mailbox SSID', 'Callers connect to your call with this SSID (N0TEST-1), 0 to 15.',
      radio=R_ML, src=ML + '102'),
    C('fec', '0', [['0', 'AX.25'], ['1', 'FX.25 (16 check)'], ['2', 'FX.25 (32 check)'], ['3', 'FX.25 (64 check)'], ['4', 'IL2P']],
      'Transmit as', 'How MAIL sends its link frames. AX.25: plain packet, every station reads it. FX.25: the same '
      'packet with Reed-Solomon check bytes around it (16, 32 or 64; more corrects more errors and takes longer); '
      'stations without FX.25 still read it. IL2P: a different format with error correction, only stations with IL2P '
      'read it. A frame too long for FX.25 goes as AX.25. MAIL always listens for all three.', radio=R_ML,
      src=ML + '103'),
    B('il2pcrc', '0', 'IL2P trailing CRC', 'On: IL2P frames carry the optional trailing CRC, and IL2P frames heard '
      'must have it (both stations must agree). Takes effect at the next start of MAIL.', radio=R_ML, src=ML + '103'),
    # work/jtk (G53 KISS TNC over TCP, G57 HF packet): MAIL 1.2
    B('kiss', '0', 'KISS TNC over Wi-Fi', 'MAIL 1.2: on, MAIL is a KISS TNC for PC programs (APRSIS32, Xastir, YAAC, Pat, '
      'Winlink Express, Dire Wolf-style clients) on the TCP port below while it runs: every packet heard goes to the PC. '
      'Needs the Wi-Fi connected and B-ICAT API 34 (runtime RA).', radio=R_ML, src=ML + '104'),
    I('kissport', '8001', 1024, 65535, 'KISS TCP port', 'TCP port the KISS TNC listens on (8001 is the usual one), 1024 '
      'to 65535.', radio=R_ML, src=ML + '104'),
    B('kisstx', '0', 'PC may transmit', 'On: packets the PC program sends go on the air, only while Apps may transmit is '
      'On, the radio is in FM-D (USB-D with HF packet) and DATA MOD is WLAN, after the channel is clear; MAIL\'s 20 s '
      'limit and a touch stop it. Off: the PC only listens.', cls='auto', radio=R_ML, src=ML + '104'),
    C('hf', '0', [['0', '1200 Bd (VHF, FM-D)'], ['1', '300 Bd (HF, USB-D)']], 'Modem', '1200 Bd: VHF / UHF packet in '
      'FM-D. 300 Bd: HF packet with 1600 / 1800 Hz tones in USB-D (APRS on 10.1476 MHz). For MONITOR, mail, LINK and the '
      'KISS TNC alike.', radio=R_ML, src=ML + '105'),
]
MAILKEY = [
    K('password', 'text', '', 'Winlink password', 'Your own Winlink account password (the one of your call sign). It '
      'stays in MAIL.KEY on the card: the radio never shows or logs it, and this page shows it only while you type it. '
      'Keep the card and SETUP.JSON to yourself. Empty: no Winlink.', cls='id', radio='not on the radio (MAIL.KEY only)',
      src=ML + '157', maxlen=64, blank=True, secret=True),
]

# ---------------------------------------------------------------- HOTSPOT.CFG (apps/hotspot/hotspot.c CK[], cfg_load, cfg_clamp)
HS, R_HS = 'apps/hotspot/hotspot.c:', 'HOTSPOT › full view › SETUP'
HOTSPOT = [
    K('call', 'call', '', 'Call sign', 'The call HOTSPOT gives the reflector (LSTN / PONG / DISC): the same as BICAT.CFG '
      'mycall. Empty or N0CALL: HOTSPOT does not link.', cls='id', radio=R_HS, src=HS + '50', maxlen=10, blank=True,
      link=['BICAT.CFG', 'mycall'], refuse=['N0CALL']),
    K('host', 'text', '', 'Reflector host or IP', 'The M17 reflector to listen to, by host name or IP address. Empty: '
      'HOTSPOT asks for it (SETUP).', radio=R_HS, src=HS + '50', maxlen=39, blank=True, pattern='^[A-Za-z0-9.-]+$',
      pattern_msg='a host name or IP address: letters, digits, dots and hyphens'),
    I('port', '17000', 1, 65535, 'Reflector UDP port', 'UDP port of the reflector (M17 reflectors use 17000).',
      radio=R_HS, src=HS + '50'),
    C('module', 'A', [[c, c] for c in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'], 'Module', 'The reflector module (A to Z) to listen to.',
      radio=R_HS, src=HS + '51'),
    C('listen', '1', [['1', 'Listen only (LSTN)'], ['0', 'Client (CONN)']], 'Connect as', 'Listen only tells the reflector '
      'that HOTSPOT never talks. Client is for a reflector that refuses listen-only connections; HOTSPOT still never sends '
      'voice in this version.', radio=R_HS, src=HS + '51'),
    I('jitter', '480', 120, 1000, 'Jitter buffer (ms)', 'Voice held back before playing, to ride out a slow or uneven '
      'network (a phone hotspot: 480 or more).', radio=R_HS, src=HS + '51'),
    C('mute', '2', [['0', 'Never'], ['1', 'Always'], ['2', 'While playing']], 'Mute the receiver', "The radio's own "
      'receive audio while HOTSPOT runs: never, always, or only while reflector voice plays.', radio=R_HS, src=HS + '52'),
]
# ---------------------------------------------------------------- BillySpot: BILLYSPT.CFG / BILLYSPT.KEY (work/billyspot, 2026-12-25)
# apps/billyspot/billyspot.c BS_CK[] (kvstr.h); test_billyspot_drift compares. The limits are the owner's 2026-12-25 decision:
# every RF limit a choice, with these defaults shown in the wizard (power cap 10 %, satellite guard on, CW ID 10 min,
# attended, 180 s). The RF side defaults to "705 only" (never transmits).
BS, R_BS = 'apps/billyspot/billyspot.c:', 'BillySpot › full view › SETUP'
HOST = dict(pattern='^[A-Za-z0-9.-]+$', pattern_msg='a host name or IP address: letters, digits, dots and hyphens')
TGS = dict(pattern='^[0-9]+( [0-9]+)*$', pattern_msg='talk group numbers, blank separated')
BILLYSPOT = [
    K('call', 'call', '', 'Call sign', 'The station call BillySpot gives every network (the DMR config packet, YSF, P25, NXDN and M17 links) and sends as its CW ID: the same as BICAT.CFG mycall. Empty or N0CALL: BillySpot does not link.', cls='id', radio=R_BS, src=BS + '65', maxlen=10, blank=True, link=['BICAT.CFG', 'mycall'], refuse=['N0CALL']),
    K('dmrid', 'digits', '', 'DMR ID', 'Your 7-digit RadioID DMR ID. The DMR profile needs it (and P25 uses it unless P25 ID is set). Empty: no DMR.', cls='id', radio=R_BS, src=BS + '65', min=1000000, max=9999999, maxlen=7, blank=True, refuse=['1234567'], **ID_NUM),
    K('essid', 'digits', '', 'Hotspot suffix (DMR)', 'Two digits 01-99 added to the DMR ID for the hotspot ID (3123456 + 01 = 312345601). BrandMeister needs one per hotspot when you run several. Empty: the 7-digit ID.', cls='id', radio=R_BS, src=BS + '65', min=1, max=99, maxlen=2, blank=True),
    I('nxdnid', '0', 0, 65519, 'NXDN ID', 'Your NXDN ID (RadioID registry, 16 bits). 0 = none: the NXDN profile refuses to link without it (an unset ID is dropped silently by the network, a TH-D74 lesson).', cls='id', radio=R_BS, src=BS + '66'),
    K('p25id', 'digits', '', 'P25 ID', 'Your P25 unit ID. Empty: the DMR ID.', cls='id', radio=R_BS, src=BS + '66', min=1, max=16777215, maxlen=8, blank=True, **ID_NUM),
    C('mode', 'DMR', [['DMR', 'DMR'], ['YSF', 'YSF (C4FM)'], ['P25', 'P25'], ['NXDN', 'NXDN'], ['M17', 'M17'], ['DSTAR', 'D-STAR (the radio\'s own gateway)']], 'Active profile', 'The network BillySpot links at start. Each mode has its own profile below; PROFILE on the radio switches between them. D-STAR uses Icom\'s own DV gateway (BillySpot shows the steps).', radio=R_BS, src=BS + '67'),
    B('autolink', '1', 'Link at start', 'On: BillySpot links the active profile when it starts.', radio=R_BS, src=BS + '67'),
    I('netjit', '360', 120, 1000, 'Jitter buffer (ms)', 'Network audio held back before BillySpot keys up, so a slow or uneven network does not leave gaps on the air (a phone hotspot: 480 or more).', radio=R_BS, src=BS + '68'),
    C('dmr_net', 'BM', [['BM', 'BrandMeister'], ['TGIF', 'TGIF'], ['FDMR', 'FreeDMR'], ['DMRPLUS', 'DMR+'], ['XLX', 'XLX'], ['HBP', 'Other Homebrew master']], 'DMR network', 'Which network the DMR profile logs in to (decides the options packet and the password line). BrandMeister reserves its Homebrew login for hotspots with a radio, which BillySpot is.', radio=R_BS, src=BS + '69'),
    K('dmr_host', 'text', '', 'DMR master host or IP', 'The master\'s address (from the network\'s own list; BillySpot ships no host lists). Empty: the DMR profile is not set.', radio=R_BS, src=BS + '69', maxlen=47, blank=True, **HOST),
    I('dmr_port', '62031', 1, 65535, 'DMR master UDP port', 'BrandMeister, TGIF and FreeDMR use 62031, XLX 62030, DMR+ masters vary (often 55555).', radio=R_BS, src=BS + '70'),
    K('dmr_key', 'text', '', 'Password line', 'The name of the line in BILLYSPT.KEY that holds this master\'s password. Empty: the network\'s own name (bm, tgif, fdmr, dmrplus, xlx, hbp).', radio=R_BS, src=BS + '70', maxlen=16, blank=True, pattern='^[a-z0-9]+$', pattern_msg='lower-case letters and digits'),
    K('dmr_tg', 'digits', '', 'DMR talk group', 'The talk group shown and used as the destination (e.g. 3100). Empty: the handheld chooses by keying up on one.', radio=R_BS, src=BS + '70', min=1, max=16777215, maxlen=8, blank=True, **ID_NUM),
    I('dmr_cc', '1', 0, 15, 'Colour code (RF)', 'The colour code BillySpot transmits to the handheld and expects from it. Program the same in the handheld.', radio=R_BS, src=BS + '71'),
    C('dmr_slot', '2', [['1', 'TS1'], ['2', 'TS2']], 'Time slot (RF)', 'A simplex hotspot uses one slot; TS2 is usual. Program the same in the handheld.', radio=R_BS, src=BS + '71'),
    K('dmr_ts1', 'text', '', 'Static talk groups TS1', 'Talk groups the network links for you on TS1, blank separated (TGIF, FreeDMR, DMR+ options). BrandMeister: set statics in its SelfCare instead.', radio=R_BS, src=BS + '71', maxlen=40, blank=True, **TGS),
    K('dmr_ts2', 'text', '', 'Static talk groups TS2', 'As TS1, for TS2 (a simplex hotspot carries everything on TS2).', radio=R_BS, src=BS + '72', maxlen=40, blank=True, **TGS),
    I('dmr_ref', '4000', 4000, 4999, 'DMR+ start reflector', 'DMR+ only: the reflector linked at login (4000 = none).', radio=R_BS, src=BS + '72'),
    B('dmr_bs', '0', 'DMR base-station framing', 'Off: direct-mode framing (as FRANKEN transmits). On: base-station sync. Which one handhelds lock to on a simplex hotspot is radio check R3; leave Off until then.', radio=R_BS, src=BS + '72'),
    K('dmr_loc', 'text', '', 'Location (DMR config)', 'Shown on the network\'s map and lists, up to 20 characters. The position comes from the radio\'s GPS when it has a fix.', radio=R_BS, src=BS + '73', maxlen=20, blank=True),
    K('ysf_host', 'text', '', 'YSF reflector host or IP', 'The YSF reflector (from the public registry; none ship). Empty: the YSF profile is not set.', radio=R_BS, src=BS + '74', maxlen=47, blank=True, **HOST),
    I('ysf_port', '42000', 1, 65535, 'YSF reflector UDP port', 'Most YSF reflectors use 42000.', radio=R_BS, src=BS + '74'),
    I('ysf_dgid', '0', 0, 99, 'DG-ID (RF)', 'The DG-ID BillySpot transmits; 0 = open. Program the same in the handheld.', radio=R_BS, src=BS + '74'),
    K('p25_host', 'text', '', 'P25 reflector host or IP', 'The P25 reflector. Empty: the P25 profile is not set.', radio=R_BS, src=BS + '75', maxlen=47, blank=True, **HOST),
    I('p25_port', '41000', 1, 65535, 'P25 reflector UDP port', 'Most P25 reflectors use 41000.', radio=R_BS, src=BS + '75'),
    I('p25_tg', '0', 0, 65535, 'P25 talk group', 'The reflector number (one talk group per reflector). 0 = not set.', radio=R_BS, src=BS + '75'),
    K('p25_nac', 'hex', '293', 'P25 NAC (RF)', 'The network access code on RF, three hex digits (293 is the usual default). Program the same in the handheld.', radio=R_BS, src=BS + '76', maxlen=3, minlen=3),
    K('nxdn_host', 'text', '', 'NXDN reflector host or IP', 'The NXDN reflector. Empty: the NXDN profile is not set.', radio=R_BS, src=BS + '77', maxlen=47, blank=True, **HOST),
    I('nxdn_port', '41400', 1, 65535, 'NXDN reflector UDP port', 'Most NXDN reflectors use 41400.', radio=R_BS, src=BS + '77'),
    I('nxdn_tg', '0', 0, 65535, 'NXDN talk group', 'The reflector number. 0 = not set.', radio=R_BS, src=BS + '77'),
    I('nxdn_ran', '1', 0, 63, 'NXDN RAN (RF)', 'The radio access number on RF. Program the same in the handheld.', radio=R_BS, src=BS + '78'),
    K('m17_host', 'text', '', 'M17 reflector host or IP', 'The M17 reflector. Empty: the M17 profile is not set.', radio=R_BS, src=BS + '79', maxlen=47, blank=True, **HOST),
    I('m17_port', '17000', 1, 65535, 'M17 reflector UDP port', 'M17 reflectors use 17000.', radio=R_BS, src=BS + '79'),
    C('m17_mod', 'A', [[c, c] for c in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'], 'M17 module', 'The reflector module (A to Z).', radio=R_BS, src=BS + '80'),
    I('m17_can', '0', 0, 15, 'M17 CAN (RF)', 'The channel access number on RF. Program the same in the handheld.', radio=R_BS, src=BS + '80'),
    C('m17_listen', '0', [['0', 'Client (relays the handheld)'], ['1', 'Listen only']], 'M17 connect as', 'Listen only tells the reflector BillySpot never talks: nothing from RF goes to it.', radio=R_BS, src=BS + '81'),
    C('rfside', '0', [['0', '705 only'], ['1', 'Bridge to handheld'], ['2', 'Custom']], 'RF side', '705 only (default): BillySpot never keys the radio and forwards nothing from RF; network audio plays on the 705 and the caller shows on its screen. Bridge to handheld: network calls are transmitted to your handheld and the handheld goes to the network (also needs Apps may transmit and RF transmit armed). Custom: the two toggles below.', cls='safe', radio=R_BS, src=BS + '82'),
    B('hhtx', '0', 'Custom: handheld TX (network to RF)', 'Custom only. On: network calls are transmitted to the handheld. Off: BillySpot never keys.', cls='safe', radio=R_BS, src=BS + '82'),
    B('hhrx', '0', 'Custom: handheld RX (RF to network)', 'Custom only. On: calls heard from your handheld go to the network. Off: nothing heard on RF is forwarded.', cls='safe', radio=R_BS, src=BS + '82'),
    B('rfshow', '1', 'Show RF calls heard', 'Shows calls heard on the hotspot frequency even when they are not forwarded (705 only, or handheld RX off).', radio=R_BS, src=BS + '83'),
    B('rftx_on', '0', 'RF transmit armed', 'The second switch for network-to-RF: with Bridge (or handheld TX) chosen, BillySpot keys only when this is On and Apps may transmit (tx=1) is On. Off on a new card. Test into a dummy load first.', cls='auto', radio=R_BS, src=BS + '83'),
    K('rfmhz', 'text', '', 'Hotspot frequency (MHz)', 'The simplex frequency your handheld uses with BillySpot, e.g. 446.55000. No default: pick a local hotspot frequency; never 145.800-146.000 or 435-438 MHz (satellites). Empty: BillySpot never keys.', cls='safe', radio=R_BS, src=BS + '83', maxlen=10, blank=True, pattern='^(14[4-8]|4[2-4][0-9]|450)(\\.[0-9]{1,6})?$', pattern_msg='a 2 m or 70 cm frequency in MHz, like 446.550'),
    I('txtrim', '0', -3000, 3000, 'TX trim (Hz)', 'Added to the hotspot frequency when keying, to match a handheld that is off frequency (BillySpot shows the offset it measures).', cls='safe', radio=R_BS, src=BS + '84'),
    C('pwrcap', '10', [['0', 'Off'], ['5', '5 %'], ['10', '10 %'], ['25', '25 %'], ['50', '50 %'], ['100', '100 %']], 'Power cap', 'BillySpot refuses to key while RF POWER is above this share. Default 10 % (about 1 W): plenty for a handheld across the room, and a hotspot at 10 W is a bad neighbour. Until the radio\'s power reading is located, you confirm on screen that RF POWER is at or below the cap. BillySpot never changes RF POWER.', cls='safe', radio=R_BS, src=BS + '85'),
    B('satguard', '1', 'Refuse satellite segments', 'On (default): BillySpot never transmits in 145.800-146.000 or 435-438 MHz, where satellites listen and band plans forbid hotspots.', cls='safe', radio=R_BS, src=BS + '85'),
    K('noband', 'text', '', 'Also refuse (MHz-MHz ...)', 'Your own refused ranges, blank separated, up to four (e.g. 430.0-431.0 444.0-444.5). Empty: none.', cls='safe', radio=R_BS, src=BS + '85', maxlen=47, blank=True, pattern='^[0-9]{3}(\\.[0-9]{1,4})?-[0-9]{3}(\\.[0-9]{1,4})?( [0-9]{3}(\\.[0-9]{1,4})?-[0-9]{3}(\\.[0-9]{1,4})?){0,3}$', pattern_msg='ranges like 430.0-431.0, blank separated'),
    C('cwid', '10', [['0', 'Off'], ['5', 'Every 5 min'], ['10', 'Every 10 min'], ['15', 'Every 15 min']], 'CW ID', 'Your call in Morse at the end of a transmission once this long has passed since the last ID. Default every 10 minutes: what US rules (97.119) ask of a station that transmits; the IDs inside the digital data are the far station\'s, not yours.', cls='safe', radio=R_BS, src=BS + '86'),
    C('cwidwpm', '20', [['15', '15 wpm'], ['20', '20 wpm'], ['25', '25 wpm']], 'CW ID speed', 'Morse speed of the ID.', cls='safe', radio=R_BS, src=BS + '86'),
    C('attend', '1', [['1', 'Attended'], ['0', 'Unattended']], 'Operation', 'Attended (default): network calls go out only while you are evidently there (your handheld keyed up, or a touch on the 705, within the presence time). Unattended: no presence needed, but it stops after the inactivity time-out; it needs runtime release RB (the transmit heartbeat) and your licence\'s permission.', cls='safe', radio=R_BS, src=BS + '86'),
    C('presmin', '15', [['5', '5 min'], ['10', '10 min'], ['15', '15 min'], ['30', '30 min']], 'Attended: presence time', 'Network-to-RF pauses when neither your handheld nor a touch on the 705 has been seen for this long; a kerchunk resumes it.', cls='safe', radio=R_BS, src=BS + '87'),
    C('idlemin', '60', [['15', '15 min'], ['30', '30 min'], ['60', '60 min'], ['120', '120 min'], ['240', '240 min']], 'Unattended: inactivity time-out', 'Unattended only: network-to-RF stops when your handheld has not keyed up for this long, so an unwatched hotspot does not fill an empty room all night.', cls='safe', radio=R_BS, src=BS + '87'),
    C('tot', '180', [[v, v + ' s'] for v in ('30', '60', '90', '120', '180', '300', '600')], 'Time-out per over', 'The longest single transmission either way; the over is cut with a proper end. Default 180 s, the usual hotspot value. Kept under BICAT.CFG txmax (raise that for more).', cls='safe', radio=R_BS, src=BS + '88'),
    C('callsph', '60', [['0', 'No limit'], ['30', '30'], ['60', '60'], ['120', '120']], 'Network calls an hour', 'Most network calls transmitted in any hour.', cls='safe', radio=R_BS, src=BS + '88'),
    C('netrun', '10', [['0', 'No limit'], ['5', '5'], ['10', '10'], ['20', '20']], 'Network calls in a row', 'Network-to-RF pauses after this many network calls with no call from your handheld in between.', cls='safe', radio=R_BS, src=BS + '89'),
    B('selfonly', '1', 'Only my IDs to the network', 'On: only calls with your own IDs (and the allowed list) go from RF to the network: a personal hotspot.', cls='safe', radio=R_BS, src=BS + '89'),
    K('allow', 'text', '', 'Also allow', 'IDs allowed through besides yours, blank separated, up to eight.', cls='safe', radio=R_BS, src=BS + '89', maxlen=47, blank=True, pattern='^[0-9]+( [0-9]+){0,7}$', pattern_msg='numeric IDs, blank separated'),
    I('txhang', '1000', 0, 4000, 'TX hang (ms)', 'The carrier held after a network call, so the next one needs no new key-up.', cls='safe', radio=R_BS, src=BS + '90'),
    I('rfhang', '10', 0, 60, 'RF hang (s)', 'After your handheld talks, network calls to other talk groups wait this long (room for the reply).', radio=R_BS, src=BS + '90'),
    I('nethang', '3', 0, 30, 'Network hang (s)', 'Quiet time after a network call.', radio=R_BS, src=BS + '90'),
    B('hear', '1', 'Hear calls on the 705', 'Plays calls on the speaker: P25 and M17 with VOXIMBE.MOD (own vocoders); DMR, NXDN and YSF DN only with a bring-your-own decoder module (else the caller and ID only). Needs t2exec=1.', radio=R_BS, src=BS + '91'),
    C('mute', '2', [['0', 'Never'], ['1', 'Always'], ['2', 'While playing']], 'Mute the receiver', 'The radio\'s own receive audio (the FM-D hiss) while BillySpot runs.', radio=R_BS, src=BS + '91'),
]
BILLYSPOTKEY = [
    K('bm', 'text', '', 'BrandMeister password', 'The BrandMeister hotspot password (SelfCare Hotspot Security password). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
    K('tgif', 'text', '', 'TGIF password', 'The TGIF hotspot password (Hotspot Security Key from TGIF Self Care). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
    K('fdmr', 'text', '', 'FreeDMR password', 'The FreeDMR hotspot password (the master operator gives it). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
    K('dmrplus', 'text', '', 'DMR+ password', 'The DMR+ hotspot password (the master operator gives it). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
    K('xlx', 'text', '', 'XLX password', 'The XLX hotspot password (the master operator gives it). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
    K('hbp', 'text', '', 'other Homebrew master password', 'The other Homebrew master hotspot password (the master operator gives it). It stays in BILLYSPT.KEY on the card: the radio never shows or logs it. Empty: none.', cls='id', radio='not on the radio (BILLYSPT.KEY only)', src=BS + '218', maxlen=64, blank=True, secret=True),
]
# ---------------------------------------------------------------- end BillySpot
# ---------------------------------------------------------------- wave 1 receive apps (2026-12-25, work/w1rx): SAT, FOX, SCOUT, MORSE
# The tables are the apps' own (apps/common/kvcfg.h kv_load: key=value, '#' lines, lines end at LF / CR LF / CR, a value
# outside min..max keeps the default, the last line of a key wins); test_schema.py test_w1rx_drift reads them.
SAT = [
    I('minel', '5', 0, 60, 'Lowest pass (degrees)', 'Passes whose highest point stays under this elevation are not listed.', src='apps/sat/satfile.h:20', radio='SAT.CFG (edit on a PC; RELOAD on the SAT screen)'),
    I('hours', '24', 6, 72, 'Look ahead (hours)', 'How far ahead SAT searches for each satellite\'s next pass.', src='apps/sat/satfile.h:21', radio='SAT.CFG (edit on a PC; RELOAD on the SAT screen)'),
    I('utcoff', '0', -720, 840, 'Clock ahead of UTC (min)', 'Minutes the radio\'s clock is ahead of UTC (-300 for US Eastern '
      'standard time on a local clock). Used only without GPS time; 0 = the clock is UTC.', src='apps/sat/satfile.h:22', radio='SAT.CFG (edit on a PC; RELOAD on the SAT screen)'),
    I('alt', '0', 0, 9000, 'Station height (m)', 'Your height above the ellipsoid in metres (GPS height; sea level is near 0).',
      src='apps/sat/satfile.h:23', radio='SAT.CFG (edit on a PC; RELOAD on the SAT screen)'),
    I('pre', '10', 0, 30, 'TRACK lead-in (min)', 'With TRACK on, SAT holds the frequency of the coming pass\'s AOS from this many '
      'minutes before it.', src='apps/sat/satfile.h:24', radio='SAT.CFG (edit on a PC; RELOAD on the SAT screen)'),
]
FOX = [
    I('hold', '5', 1, 30, 'Peak hold (s)', 'The peak shown (and logged with MARK) is the loudest reading of this many seconds.',
      src='apps/fox/foxcalc.h:24', radio='FOX.CFG (edit on a PC)'),
    I('span', '180', 60, 360, 'Chart (s)', 'Seconds of readings the chart shows.', src='apps/fox/foxcalc.h:25', radio='FOX.CFG (edit on a PC)'),
    I('step', '5', 1, 45, 'Heading step (degrees)', 'Degrees per touch of < and >, and the rounding of a heading set on the rose.',
      src='apps/fox/foxcalc.h:26', radio='FOX.CFG (edit on a PC)'),
    K('log', 'bool', '1', 'Log every reading', 'On: every reading (one a second) goes to LOGS\\FOXLOG.CSV. Off: marks, sweeps and '
      'crossings only.', src='apps/fox/foxcalc.h:27', radio='FOX.CFG (edit on a PC)'),
]
SCOUT = [
    I('dwell', '30', 15, 600, 'Dwell (s)', 'Seconds on an entry of SCOUT.TXT that names no dwell (FT8 entries: whole 15 s slots).',
      src='apps/scout/scout.h:23', radio='SCOUT.CFG (edit on a PC)'),
    K('decode', 'bool', '1', 'Decode FT8', 'On: FT8 entries are decoded (needs t2exec=1). Off: activity only (S-meter, audio).',
      src='apps/scout/scout.h:24', radio='SCOUT.CFG (edit on a PC)'),
    I('rounds', '0', 0, 99, 'Rounds', 'SCOUT stops after this many rounds of the list; 0 = until STOP.', src='apps/scout/scout.h:25', radio='SCOUT.CFG (edit on a PC)'),
]
MORSE = [
    I('wpm', '20', 5, 50, 'Character speed (wpm)', 'Speed of each sign. The Koch method keeps it high (20 or more) from the start.',
      src='apps/morse/morsetrain.h:28', radio='MORSE › SET'),
    I('eff', '10', 3, 50, 'Effective speed (wpm)', 'Farnsworth: longer spaces between signs and words bring the overall speed down '
      'to this; at or above the character speed: standard spacing.', src='apps/morse/morsetrain.h:29', radio='MORSE › SET'),
    I('tone', '600', 300, 1200, 'Tone (Hz)', 'Sidetone pitch on the speaker. MORSE never transmits.', src='apps/morse/morsetrain.h:30', radio='MORSE › SET'),
    I('lesson', '1', 1, 40, 'Koch lesson', 'Lesson 1 = K and M; each lesson adds one sign (41 in all). MORSE moves on by itself at '
      '90 % copy.', src='apps/morse/morsetrain.h:31', radio='MORSE › SET'),
    I('chars', '25', 10, 100, 'Signs per test', 'Signs played in one test.', src='apps/morse/morsetrain.h:32', radio='MORSE › SET'),
    I('group', '5', 2, 8, 'Signs per group', 'The test comes in groups of this many signs.', src='apps/morse/morsetrain.h:33', radio='MORSE › SET'),
    I('vol', '5', 1, 10, 'Level', 'Sidetone level, tenths of full scale (the radio\'s AF gain still sets the loudness).',
      src='apps/morse/morsetrain.h:34', radio='MORSE › SET'),
    I('calls', '25', 5, 100, 'CALLS: calls per drill', 'The CALLS drill plays this many calls, one at a time.',
      src='apps/morse/morsetrain.h:35', radio='MORSE › SET'),
    C('form', '0', [['0', 'N0 calls only'], ['1', 'Every usual form (made up)']], 'CALLS: call form', 'Calls the drill '
      'makes up: N0 and 1-3 letters, or every usual form (prefix, digit, suffix, sometimes /P or /M). Made up at random; '
      'MORSE never transmits.', src='apps/morse/morsetrain.h:36', radio='MORSE › SET'),
]
SWLIST = [   # work/bfgap (G56): apps/swlist/swl.h SWL_CK (kvcfg.h)
    I('utcoff', '0', -720, 840, 'Clock ahead of UTC (min)', 'Minutes the radio\'s clock is ahead of UTC (-300 for US Eastern '
      'standard time on a local clock). Used only without a GPS fix; 0 = the clock is UTC.', src='apps/swlist/swl.h:40', radio='SWLIST.CFG (edit on a PC)'),
    K('tune', 'bool', '1', 'Tune on touch', 'On: a touch on an entry tunes the radio to it. Never while transmitting.',
      src='apps/swlist/swl.h:41', radio='SWLIST.CFG (edit on a PC)'),
    K('am', 'bool', '1', 'Tune in AM', 'On: a touch also sets AM (entries marked LSB / USB keep the mode). Off: the mode stays.',
      src='apps/swlist/swl.h:42', radio='SWLIST.CFG (edit on a PC)'),
    K('irr', 'bool', '1', 'Show irregular entries', 'On: entries EiBi marks irregular, tentative or test (shown grey with *) are listed too.',
      src='apps/swlist/swl.h:43', radio='SWLIST.CFG (edit on a PC)'),
]

# ---------------------------------------------------------------- CONTEST.CFG (apps/contest/contest.c CT_CK, read by apps/common/kvstr.h kvs_get)
CT, R_CT = 'apps/contest/contest.c:', 'CONTEST › SETUP'
CONTEST = [
    C('contest', 'FD', [['FD', 'ARRL Field Day (class + section)'], ['WFD', 'Winter Field Day (class + section)'],
                        ['SERIAL', 'RST + serial number'], ['STATE', 'RST + state / province'], ['CQZ', 'RST + CQ zone'],
                        ['ITUZ', 'RST + ITU zone'], ['GRID', 'Grid square (VHF)']], 'Contest',
      'The kind of contest: what the exchange is, how points and multipliers count. A log keeps its kind; a new one '
      'takes this (NEW on the radio).', radio=R_CT, src=CT + '44'),
    K('exch', 'text', '', 'Your exchange', 'What you send after the report: Field Day your class and section (1B AL), a '
      'state (AL), a zone (4) or your square (EM73). Empty for RST + serial (CONTEST sends the number); empty GRID: '
      'your locator.', radio=R_CT, src=CT + '45', maxlen=15, blank=True, upper=True, pattern='^[A-Z0-9 ]*$',
      pattern_msg='letters, digits and spaces'),
    K('name', 'text', '', 'Contest name (Cabrillo)', "The sponsor's CONTEST name for the Cabrillo file, like CQ-WPX-CW "
      'or ARRL-VHF-JUN. Empty: ARRL-FD, WFD, or the kind.', src=CT + '46', maxlen=31, blank=True, upper=True,
      pattern='^[A-Z0-9-]*$', pattern_msg='letters, digits and hyphens, like CQ-WPX-CW'),
    C('power', '2', [['1', 'x1 (over 100 W)'], ['2', 'x2'], ['5', 'x5 (QRP, natural power)']], 'Field Day power multiplier',
      'Field Day and Winter Field Day multiply the points by this; take it from the year\'s rules.', radio=R_CT,
      src=CT + '47'),
    C('dupe', 'bm', [['bm', 'Band and mode'], ['b', 'Band'], ['1', 'Once per contest']], 'Dupes',
      'When a station worked again is a dupe: on the same band and mode group (CW, phone, data), on the same band, or '
      'at all.', radio=R_CT, src=CT + '48'),
    C('cat_op', 'SINGLE-OP', [['SINGLE-OP', 'Single operator'], ['MULTI-OP', 'Multi-operator'], ['CHECKLOG', 'Check log']],
      'Cabrillo: operator category', 'CATEGORY-OPERATOR in the Cabrillo file.', src=CT + '49'),
    C('cat_assisted', 'NON-ASSISTED', [['NON-ASSISTED', 'Non-assisted'], ['ASSISTED', 'Assisted']], 'Cabrillo: assisted',
      'CATEGORY-ASSISTED (spots from a cluster count as assistance in most contests).', src=CT + '50'),
    C('cat_band', 'ALL', [[b, b] for b in ('ALL', '160M', '80M', '40M', '20M', '15M', '10M', '6M', '2M', '222', '432')],
      'Cabrillo: band category', 'CATEGORY-BAND.', src=CT + '51'),
    C('cat_mode', 'MIXED', [[m, m] for m in ('MIXED', 'CW', 'SSB', 'DIGI', 'RTTY', 'FM')], 'Cabrillo: mode category',
      'CATEGORY-MODE.', src=CT + '52'),
    C('cat_power', 'LOW', [['LOW', 'Low'], ['QRP', 'QRP'], ['HIGH', 'High']], 'Cabrillo: power category',
      'CATEGORY-POWER (the IC-705 is 10 W at most: LOW, or QRP at 5 W and under).', src=CT + '53'),
    C('cat_station', 'FIXED', [[m, m.capitalize()] for m in ('FIXED', 'PORTABLE', 'MOBILE', 'ROVER', 'EXPEDITION', 'HQ', 'SCHOOL')],
      'Cabrillo: station category', 'CATEGORY-STATION.', src=CT + '54'),
    C('cat_tx', 'ONE', [[m, m.capitalize()] for m in ('ONE', 'TWO', 'LIMITED', 'UNLIMITED')], 'Cabrillo: transmitters',
      'CATEGORY-TRANSMITTER.', src=CT + '55'),
    K('location', 'text', '', 'Cabrillo: location', 'LOCATION: your ARRL section, state or DX. Empty: the section or state '
      'of your exchange.', src=CT + '56', maxlen=15, blank=True, upper=True, pattern='^[A-Z0-9 ]*$',
      pattern_msg='letters, digits and spaces'),
    K('operators', 'text', '', 'Cabrillo: operators', 'OPERATORS: the calls of the operators, separated by spaces. Empty: '
      'left out.', src=CT + '57', maxlen=47, blank=True, upper=True, pattern='^[A-Z0-9/ ]*$',
      pattern_msg='call signs separated by spaces'),
    K('club', 'text', '', 'Cabrillo: club', 'CLUB: the club the score counts for. Empty: left out.', src=CT + '58',
      maxlen=31, blank=True),
]
# ---------------------------------------------------------------- DXCLUS.CFG (apps/dxclus/dxclus.c DX_CK, read by apps/common/kvstr.h kvs_get)
DXC, R_DX = 'apps/dxclus/dxclus.c:', 'DXCLUS › SETUP'
DXCLUS = [
    K('host', 'text', '', 'Cluster node', 'The DX cluster node (DX Spider, AR-Cluster, CC Cluster) DXCLUS connects to '
      'over the radio\'s Wi-Fi, by name or address. Empty: none (type it in SETUP).', radio=R_DX, src=DXC + '47',
      maxlen=39, blank=True, pattern='^[A-Za-z0-9.-]+$', pattern_msg='a host name: letters, digits, dots and hyphens'),
    I('port', '7300', 1, 65535, 'Node port', 'Its telnet port (the node\'s page says; DX Spider often 7300 or 7373).',
      radio=R_DX, src=DXC + '48'),
    K('login', 'text', '', 'Login call', 'The call DXCLUS logs in with (a -SSID for a second connection). Empty: your '
      'call sign.', radio=R_DX, src=DXC + '49', maxlen=11, blank=True, upper=True, pattern='^[A-Z0-9/-]*$',
      pattern_msg='a call sign, optionally with -SSID'),
    K('cmd', 'text', 'sh/dx 30', 'Command after login', 'One SHOW or SET command sent after the login (sh/dx 30: the last '
      '30 spots). Anything else (a spot, a message) is never sent. Empty: none.', radio=R_DX, src=DXC + '50',
      maxlen=39, blank=True),
    C('band', 'radio', [['all', 'Every band'], ['radio', "The radio's band"]] +
      [[b, b] for b in ('160m', '80m', '60m', '40m', '30m', '20m', '17m', '15m', '12m', '10m', '6m', '2m', '70cm')],
      'Band filter at start', 'Which spots show when DXCLUS opens (the BAND button steps it).', radio='DXCLUS › BAND',
      src=DXC + '51'),
    C('mode', 'all', [['all', 'All'], ['cw', 'CW'], ['ph', 'Phone'], ['dg', 'Data']], 'Mode filter at start',
      'Which spots show when DXCLUS opens (the MODE button steps it).', radio='DXCLUS › MODE', src=DXC + '52'),
    I('age', '30', 0, 240, 'Keep spots (min)', 'Spots older than this many minutes are dropped. 0: kept until 64 newer '
      'ones push them out.', radio=R_DX, src=DXC + '53'),
    B('tune', '1', 'Tune on touch', 'On: a touch on a spot tunes the radio to it (CW and phone: the frequency only; '
      'FT8 / FT4: the calling frequency in USB-D). Never while transmitting.', radio=R_DX, src=DXC + '54'),
    B('auto', '0', 'Connect at start', 'On: DXCLUS connects to the node when it opens.', radio=R_DX, src=DXC + '55'),
]

# ---------------------------------------------------------------- WX.CFG (work/bfgap, 2026-12-25: G45, owner decision O23; apps/wx/wx.c WX_CK, kvstr.h)
# Off by default: the position leaves the radio only after on=1, rounded to round= decimals. url= lets a commercial
# user point WX at a paid Open-Meteo plan or another server with the same answer (Open-Meteo's free API is for
# non-commercial use only: docs/manual/om/12_utilities.md).
WXS, R_WX = 'apps/wx/wx.c:', 'WX.CFG (edit on a PC; TURN ON / OFF and UNITS on the WX screen)'
WX = [
    B('on', '0', 'Weather on', 'On: WX asks the forecast service for your position (rounded, see below) when it opens and '
      'every few minutes while it runs. Off (default): WX sends nothing; TURN ON on its screen switches it on.',
      radio='WX › TURN ON / TURN OFF', src=WXS + '49'),
    K('url', 'text', 'http://api.open-meteo.com/v1/forecast', 'Forecast service', 'An Open-Meteo style forecast address, '
      'plain http:// only (the radio has no TLS). The default is Open-Meteo\'s free API, for non-commercial use only; '
      'for commercial use point it at a paid plan (its address, with its key as ?apikey=...) or a server with the same '
      'answer.', radio=R_WX, src=WXS + '50', maxlen=47, pattern='^http://[A-Za-z0-9.-]+(:[0-9]{1,5})?/[!-~]*$',
      pattern_msg='an http:// address (no https: the radio has no TLS)'),
    K('pos', 'text', '', 'Position', 'Where the forecast is for: a locator (EM73 or EM73ab) or latitude,longitude in '
      'degrees (34.7,-86.6). Empty: the GPS fix, else the locator of your station settings.', radio=R_WX, src=WXS + '51',
      maxlen=23, blank=True, pattern='^([A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2})?|[-+]?[0-9]{1,2}(\\.[0-9]+)?,[-+]?[0-9]{1,3}(\\.[0-9]+)?)$',
      pattern_msg='a locator (EM73) or lat,lon (34.7,-86.6)'),
    C('round', '1', [['0', '1 degree (about 110 km)'], ['1', '0.1 degree (about 11 km)'], ['2', '0.01 degree (about 1 km)']],
      'Position sent', 'How exactly your position is sent: it is rounded on the radio first. 0.1 degree is plenty for a '
      'forecast and does not give your address away.', radio=R_WX, src=WXS + '52'),
    C('temp', 'c', [['c', '°C'], ['f', '°F']], 'Temperature', 'The unit the service is asked for.', radio='WX › UNITS', src=WXS + '53'),
    C('wind', 'kmh', [['kmh', 'km/h'], ['mph', 'mph'], ['ms', 'm/s'], ['kn', 'knots']], 'Wind speed', 'The unit the service is '
      'asked for.', radio='WX › UNITS', src=WXS + '54'),
    C('rain', 'mm', [['mm', 'mm'], ['in', 'inch']], 'Rain', 'The unit the service is asked for.', radio='WX › UNITS', src=WXS + '55'),
    C('press', 'hpa', [['hpa', 'hPa'], ['inhg', 'inHg']], 'Pressure', 'Sea-level pressure in hPa (as sent) or inHg (converted '
      'on the radio).', radio='WX › UNITS', src=WXS + '56'),
    I('every', '60', 15, 720, 'Ask every (min)', 'How often WX asks again while it runs (the service updates hourly; Open-Meteo\'s '
      'free API allows 10,000 calls a day).', radio=R_WX, src=WXS + '57'),
    C('sol', 'swpc', [['off', 'Off'], ['swpc', 'Fetch (solurl=)'], ['card', "SOLAR.TXT only (DXCLUS's WWV spots)"]], 'Solar numbers',
      'Where the PROP page gets the solar flux, A and K for its own band estimate: fetched from solurl= (NOAA SWPC\'s '
      'wwv.txt), or only SOLAR.TXT, which DXCLUS writes from the cluster\'s WWV spots. Only while weather is on.',
      radio=R_WX, src=WXS + '58'),
    K('solurl', 'text', 'ftp://ftp.swpc.noaa.gov/pub/latest/wwv.txt', 'Solar source', 'A text in the form of NOAA SWPC\'s '
      'Geophysical Alert Message (wwv.txt), by ftp:// (anonymous, the default: SWPC\'s web pages answer https only, which '
      'the radio cannot read yet) or http:// (a mirror). NOAA SWPC data is public domain.', radio=R_WX, src=WXS + '59',
      maxlen=47, pattern='^(ftp|http)://[A-Za-z0-9.-]+(:[0-9]{1,5})?/[!-~]+$', pattern_msg='an ftp:// or http:// address'),
]

def _f32(x):
    import struct
    return struct.unpack('<f', struct.pack('<f', x))[0]


def q65_marker_max():
    """apps/q65/q65.c marker_max() per q65mode 0..8, in the app's float arithmetic: 3500 - 65 x tone spacing (spacing
    8000 / (1200 << (mode / 3)) x (1 << (mode % 3)) Hz), at most 2900"""
    out = {}
    for m in range(9):
        sp = _f32(_f32(8000.0 / _f32(1200 << (m // 3))) * _f32(1 << (m % 3)))
        out[str(m)] = min(int(_f32(3500.0 - _f32(65.0 * sp))), 2900)
    return out


# reader: the code that reads the file; limit: bytes it reads; dup: which of two lines of one key counts; header: the
# wizard's comment line on top (off where the reader cannot skip it); rules: [a, b, gap] = value b >= value a + gap;
# cr_eol: the reader also ends a line at a lone CR (else at LF only);
# limits: [a, b, {value of b: max}] = value a <= the max for the value of b; cross: [a, when, file2, b, must, msg] =
# when value a matches the pattern when, value b of file2 (the profile's, as the writer gives it) must match must;
# a '' (and when ''): whenever the file is written (BEAST.CFG: BillyBEAST ticked)
FILES = {
    'BICAT.CFG': dict(title='B-ICAT', reader='bicat/runtime/cfg.c', limit=511, dup='last', header=True, apps=['*'],
                      write='all', rules=[], keys=BICAT, cr_eol=True),
    'LAUNCH.CFG': dict(title='HOMEBREW launcher', reader='apps/launch/launch.c', limit=63, dup='first', header=False,
                       apps=['launch'], write='all', rules=[], keys=LAUNCH),
    'FRNK.CFG': dict(title='FRANKEN-Verter', reader='apps/franken2/franken2.c', limit=1279, dup='last', header=True,
                     apps=['franken'], write='all', rules=[], keys=FRNK),
    'BEAST.CFG': dict(title='BillyBEAST', reader='apps/beast/beast.c', limit=1023, dup='first', header=True,
                      apps=['beast'], write='all', rules=[], keys=BEAST,
                      cross=[['ssid', '^[1-9]', 'BICAT.CFG', 'mycall', '^[^/]*$',
                              'a call sign with / (like N0TEST/P) takes no SSID: leave the SSID blank or 0'],
                             ['', '', 'BICAT.CFG', 'mycall', '^.{0,9}$',     # beast.c mycall[10]: bc_call keeps 9
                              'BillyBEAST keeps only the first 9 characters of the call sign: use a call sign of 9 '
                              'characters or fewer, or leave BillyBEAST out']]),
    'FT8.CFG': dict(title='FT8', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['ft8'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], keys=FT8),
    'FT4.CFG': dict(title='FT4', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['ft4'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], keys=FT4),
    'Q65.CFG': dict(title='Q65', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['q65'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], limits=[['marker', 'q65mode', q65_marker_max()]], keys=Q65),
    'JT4.CFG': dict(title='JT4', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['jt4'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], keys=JT4),
    'JT65.CFG': dict(title='JT65', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['jt65'],
                     write='all', rules=[['hzlo', 'hzhi', 100]], keys=JT65),   # work/jtk
    'JT9.CFG': dict(title='JT9', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['jt9'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], keys=JT9),
    'JS8.CFG': dict(title='JS8', reader='apps/common/autoseq.h', limit=767, dup='first', header=True, apps=['js8'],
                    write='all', rules=[['hzlo', 'hzhi', 100]], keys=JS8),
    'WSPR.CFG': dict(title='WSPR', reader='apps/wspr/wspr.c', limit=127, dup='last', header=True, apps=['wspr'],
                     write='all', rules=[], keys=WSPR),
    'BBIT.CFG': dict(title='B-BIT 2', reader='apps/bbit2/bbit2.c', limit=639, dup='last', header=True, apps=['bbit2'],
                     write='all', rules=[['hzlo', 'hzhi', 300]], keys=BBIT),
    'CWDX.CFG': dict(title='CWDX', reader='apps/cwdx/cwdx.c', limit=511, dup='first', header=True, apps=['cwdx'],
                     write='all', rules=[['lo', 'hi', 100]], keys=CWDX),
    'NIXIE.CFG': dict(title='NIXIE clock', reader='apps/nixie/nixie.c', limit=1023, dup='last', header=True,
                      apps=['nixie'], write='all', rules=[], keys=NIXIE),
    'SCOPE3D.CFG': dict(title='SCOPE3D 3D scope', reader='apps/scope3d/scope3d.c', limit=255, dup='last', header=True,
                        apps=['scope3d'], write='all', rules=[], keys=SCOPE3D, cr_eol=True),
    'SSTV.CFG': dict(title='SSTV', reader='apps/sstv/sstv.c', limit=127, dup='last', header=True, apps=['sstv'],
                     write='all', rules=[], keys=SSTV),
    'FREEDV.CFG': dict(title='FreeDV', reader='apps/freedv2/freedv2.c', limit=31, dup='first', header=False,
                       apps=['freedv'], write='all', rules=[], keys=FREEDV),
    'DTMF.CFG': dict(title='DTMF automation', reader='apps/dtmf/dtmf.c', limit=511, dup='first', header=True,
                     apps=['dtmf'], write='all', rules=[], keys=DTMF),
    'MAIL.CFG': dict(title='MAIL', reader='apps/mail/mail.c', limit=511, dup='last', header=True, apps=['mail'],
                     write='all', rules=[], keys=MAIL, cr_eol=True),
    'CONTEST.CFG': dict(title='CONTEST log', reader='apps/contest/contest.c', limit=1023, dup='first', header=True,
                        apps=['contest'], write='all', rules=[], keys=CONTEST),
    'DXCLUS.CFG': dict(title='DX cluster', reader='apps/dxclus/dxclus.c', limit=511, dup='first', header=True,
                       apps=['dxclus'], write='all', rules=[], keys=DXCLUS),
    'HOTSPOT.CFG': dict(title='HOTSPOT network terminal', reader='apps/hotspot/hotspot.c', limit=255, dup='last',
                        header=True, apps=['hotspot'], write='all', rules=[], keys=HOTSPOT, cr_eol=True),
    'SAT.CFG': dict(title='SAT passes', reader='apps/sat/sat.c', limit=255, dup='last', header=True, apps=['sat'],
                    write='all', rules=[], keys=SAT, cr_eol=True),
    'FOX.CFG': dict(title='FOX hunting', reader='apps/fox/fox.c', limit=255, dup='last', header=True, apps=['fox'],
                    write='all', rules=[], keys=FOX, cr_eol=True),
    'SCOUT.CFG': dict(title='SCOUT band watch', reader='apps/scout/scout.c', limit=255, dup='last', header=True, apps=['scout'],
                      write='all', rules=[], keys=SCOUT, cr_eol=True),
    'MORSE.CFG': dict(title='MORSE trainer', reader='apps/morse/morse.c', limit=255, dup='last', header=True, apps=['morse'],
                      write='all', rules=[], keys=MORSE, cr_eol=True),
    'SWLIST.CFG': dict(title='SWLIST broadcast list', reader='apps/swlist/swlist.c', limit=255, dup='last', header=True, apps=['swlist'],
                       write='all', rules=[], keys=SWLIST, cr_eol=True),   # work/bfgap G56
    # ---- WX (work/bfgap, 2026-12-25): weather over plain HTTP, off by default
    'WX.CFG': dict(title='WX weather', reader='apps/wx/wx.c', limit=511, dup='first', header=True, apps=['wx'],
                   write='all', rules=[], keys=WX),
    # ---- BillySpot (work/billyspot, 2026-12-25): settings + passwords apart (BILLYSPT.KEY, never shown on the radio)
    'BILLYSPT.CFG': dict(title='BillySpot hotspot and bridge', reader='apps/billyspot/billyspot.c', limit=2559, dup='first', header=True,
                         apps=['billyspot'], write='all', rules=[], keys=BILLYSPOT),
    'BILLYSPT.KEY': dict(title='BillySpot passwords', reader='apps/billyspot/billyspot.c', limit=511, dup='first', header=False,
                         apps=['billyspot'], write='all', rules=[], keys=BILLYSPOTKEY),
    # ---- end BillySpot
    # the password apart from the settings, so MAIL.CFG can be shown or shared; no header line: the reader looks at 79 bytes
    'MAIL.KEY': dict(title='MAIL password', reader='apps/mail/mail.c', limit=79, dup='first', header=False, apps=['mail'],
                     write='all', rules=[], keys=MAILKEY),
}
EOL = '\r\n'
TRANSMIT = ['tx', 'txmax', 'txgain', 'txboot', 'txpwr', 'txidle', 't2exec']           # BICAT.CFG keys asked in step 5 (transmit and safety)
# "Apps may transmit": while this key is not at this value, every key of class auto (makes an app transmit by itself)
# is written at its start value (card), whatever the profile says; the wizard shows them read-only
TX_GATE = ['BICAT.CFG', 'tx', '1']
for _f, _d in FILES.items():
    _d.setdefault('limits', []); _d.setdefault('cross', []); _d.setdefault('cr_eol', False)
    for _k in _d['keys']:      # the wizard step that asks the key: 3 identity, 5 transmit / by itself, 6 the rest, 0 never
        _k['step'] = (0 if _k['link'] else 3 if _k['cls'] == 'id' else
                      5 if (_f == 'BICAT.CFG' and _k['key'] in TRANSMIT) or _k['cls'] == 'auto' else 6)
# data files the wizard describes but does not edit (TXMEM.TXT is copied as today)
DATA_FILES = {
    'TLE.TXT': "SAT.APP's element sets (two- or three-line TLE text, e.g. CelesTrak's amateur group); yours to download and "
               'refresh weekly. No element sets ship; not written by the wizard.',
    'SATS.TXT': "SAT.APP's satellite list (optional): NORAD MHz MODE name per line, e.g. 25544 145.800 FM ISS. Written by you.",
    'SWLIST.BIN': "SWLIST.APP's broadcast schedule, made on a PC by tools/mkswlist.py from EiBi's sked-<season>.csv (eibispace.de; "
                  'free to copy and distribute). Not written by the wizard.',
    'SCOUT.TXT': "SCOUT.APP's band list (optional): MHz MODE [dwell] [label] per line (FT8, USB-D, FM-D, AM, KEEP). Without it: "
                 'the FT8 dial frequencies of 160-6 m. Written by you.',
    'TXMEM.TXT': 'TX memories of HELL, SSTV and B-BIT 2: [Group] lines, then messages ({CALL} {LOC} {DX}; B-BIT 2 also {RST} {SNR}). Copied from the release.',
    'FRNKCH.CSV': "FRANKEN's channel plan (RX,Route,Dest,Name), made by tools/frankplan.py; not written by the wizard.",
    'DMRID.BIN': "FRANKEN's contacts (other people's DMR IDs), made by tools/mkdmrid.py; not written by the wizard.",
    'DTMF.TXT': 'DTMF codes, one line each: code=21 name=Porch light on http=POST http://<server>:8123/api/webhook/porch_on '
                '(http only, no TLS; optional body= and hours=7-23), or code=20 name=Porch off mqtt=home/porch/set OFF '
                '(MQTT 3.1.1 QoS 0 to the broker of DTMF.CFG; optional retain=1). Written by you on a PC; not written by the wizard.',
    'DTMF.KEY': "DTMF.APP's PIN: 4 digits on line 1; line 2 (optional) the MQTT password. Written by you on a PC, never by "
                'the wizard; never shown or logged. Without it DTMF.APP refuses every command.',
    'NXDNID.BIN': "FRANKEN's NXDN contacts (RadioID's NXDN registry, a separate 16-bit one), made by tools/mkdmrid.py; not written by the wizard.",
    'FRNKCC.BIN': "FRANKEN's country table (DMR ID MCCs, ITU call sign series; no RadioID data), made by tools/mkfrankcc.py; copied from the release.",
}

_CALL = re.compile(r'^[A-Z0-9/]*$')
_LATLON = re.compile(r'^(-?\d{1,2}(\.\d{1,6})?),(-?\d{1,3}(\.\d{1,6})?)$')


def check_value(k, v):
    """'' if value v is valid for key k, else the reason (the wizard shows it next to the field)"""
    why = _check_type(k, v)
    if why or v == '' or not k['pattern']: return why
    return '' if re.search(k['pattern'], v) else k['pattern_msg']


def _check_type(k, v):
    if not isinstance(v, str): return 'not text'
    if v == '':
        return '' if k['blank'] else 'needed'
    if v in k['refuse']: return f'{v} is a placeholder'
    t = k['type']
    if any(c in v for c in '\r\n='): return 'no line breaks or ='
    if any(not (' ' <= c <= '~') for c in v): return 'plain ASCII only'
    if t in ('call', 'text', 'hex', 'digits', 'latlon', 'freqlist', 'hostport') and k['maxlen'] and len(v) > k['maxlen']:
        return f'at most {k["maxlen"]} characters'
    if len(v) < k['minlen']: return f'at least {k["minlen"]} characters'
    if t == 'call':
        return '' if _CALL.match(v) else 'A-Z, 0-9 and / only'
    if t == 'int':
        if not re.match(r'^-?\d+$', v) or (len(v) > 1 and v.lstrip('-').startswith('0')): return 'a whole number'
        return '' if k['min'] <= int(v) <= k['max'] else f'{k["min"]} to {k["max"]}'
    if t in ('bool', 'choice'):
        return '' if v in [c[0] for c in k['choices']] else 'one of the choices'
    if t == 'text':
        return 'no space at the start or end' if v != v.strip(' ') else ''
    if t == 'hex':
        return '' if re.match(r'^[0-9A-Fa-f]+$', v) else 'hex digits only'
    if t == 'digits':
        if not v.isdigit(): return 'digits only'
        if k['min'] is not None and not k['min'] <= int(v) <= k['max']: return f'{k["min"]} to {k["max"]}'
        return ''
    if t == 'latlon':
        m = _LATLON.match(v)
        if not m: return 'latitude,longitude in degrees, e.g. 34.7300,-86.5861'
        return '' if abs(float(m.group(1))) <= 90 and abs(float(m.group(3))) <= 180 else 'out of range'
    if t == 'freqlist':
        return '' if re.match(r'^\d{1,4}(\.\d{1,6})?(,\d{1,4}(\.\d{1,6})?)*$', v) else 'MHz values, comma separated'
    if t == 'hostport':
        m = re.match(r'^([A-Za-z0-9.-]+):(\d{1,5})$', v)
        return '' if m and 1 <= int(m.group(2)) <= 65535 else 'host:port'
    return 'unknown type'


def check_rules(f, values):
    """cross-key rules of file f for values {key: value}; '' or the reason"""
    for a, b, gap in FILES[f]['rules']:
        va, vb = values.get(a), values.get(b)
        if va and vb and re.match(r'^-?\d+$', va) and re.match(r'^-?\d+$', vb) and int(vb) < int(va) + gap:
            return f'{b} must be at least {a} + {gap}'
    for a, b, mx in FILES[f]['limits']:
        va, vb = values.get(a), values.get(b)
        if va and isinstance(vb, str) and vb in mx and re.match(r'^-?\d+$', va) and int(va) > mx[vb]:
            return f'{a} must be at most {mx[vb]} with {b}={vb}'
    return ''


def key(f, k):
    return next(x for x in FILES[f]['keys'] if x['key'] == k)


def self_check():
    """the schema's own rules; returns a list of problems"""
    bad = []
    for f, d in FILES.items():
        seen = set()
        for k in d['keys']:
            if k['key'] in seen: bad.append(f'{f} {k["key"]}: twice')
            seen.add(k['key'])
            if k['type'] not in TYPES: bad.append(f'{f} {k["key"]}: type {k["type"]}')
            if k['cls'] not in CLASSES: bad.append(f'{f} {k["key"]}: class {k["cls"]}')
            for what in ('default', 'card'):
                why = check_value(k, k[what])
                if why and not (what == 'default' and k[what] in k['refuse']):
                    bad.append(f'{f} {k["key"]}: {what} {k[what]!r}: {why}')
            if k['link'] and k['link'][0] not in FILES: bad.append(f'{f} {k["key"]}: link {k["link"]}')
            if bool(k['pattern']) != bool(k['pattern_msg']): bad.append(f'{f} {k["key"]}: pattern without its message')
            if k['pattern']: re.compile(k['pattern'])
            if k['window'] is not None and not 0 < k['window'] <= d['limit']: bad.append(f'{f} {k["key"]}: window {k["window"]}')
        if check_rules(f, {k['key']: k['card'] for k in d['keys']}): bad.append(f'{f}: card values break a rule')
        if f == TX_GATE[0] and any(k['cls'] == 'auto' for k in d['keys']): bad.append(f'{f}: an auto key in the gate file')
        names = {k['key']: k for k in d['keys']}
        for a, when, f2, b, must, msg in d['cross']:
            if (a not in names and not (a == '' and when == '')) or f2 not in FILES or b not in {k['key'] for k in FILES[f2]['keys']} or not msg:
                bad.append(f'{f}: cross rule {a} -> {f2} {b} does not name its keys')
            re.compile(when); re.compile(must)
        for a, b, mx in d['limits']:
            if a not in names or b not in names or sorted(mx) != sorted(c[0] for c in names[b]['choices'] or []):
                bad.append(f'{f}: limit {a} by {b} does not name the keys or every value of {b}')
    if not _gate_ok(): bad.append(f'TX_GATE {TX_GATE}: not a key and value of the schema')
    return bad


def _gate_ok():
    k = [x for x in FILES.get(TX_GATE[0], {}).get('keys', []) if x['key'] == TX_GATE[1]]
    return bool(k) and TX_GATE[2] in [c[0] for c in k[0]['choices'] or []]


def as_json():
    return {'version': VERSION, 'header': HEADER, 'eol': EOL, 'tx_gate': TX_GATE, 'files': FILES, 'data_files': DATA_FILES}


def main(argv):
    if argv[:1] == ['--json'] and len(argv) == 2:
        bad = self_check()
        if bad: sys.exit('schema problems:\n  ' + '\n  '.join(bad))
        with open(argv[1], 'w', encoding='utf-8') as fp:
            json.dump(as_json(), fp, indent=1, ensure_ascii=False)
            fp.write('\n')
        print(f'{argv[1]}: {len(FILES)} files, {sum(len(d["keys"]) for d in FILES.values())} keys')
    elif argv == ['--check']:
        bad = self_check()
        print('schema: ' + ('OK' if not bad else 'PROBLEMS\n  ' + '\n  '.join(bad)))
        sys.exit(1 if bad else 0)
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
