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
      '(@MYCALL). Without an SSID: BillyBEAST adds its own (ssid=). BillyBEAST keeps 9 characters: with it, 9 at most.', cls='id', radio=R_ST, src='bicat/runtime/cfg.c:49',
      maxlen=10, blank=True, refuse=['N0CALL']),
    K('locator', 'text', '', 'Locator', 'Your Maidenhead grid square, 4 or 6 characters in capitals (EM73 or EM73AB). '
      'FT8 and WSPR messages carry it (@MYLOC); FT4, Q65 and JS8 send it as written, so capitals only.', cls='id',
      radio=R_ST, src='bicat/runtime/cfg.c:50', maxlen=6, blank=True, widget='locator', upper=True,
      pattern='^[A-R]{2}[0-9]{2}([A-X]{2})?$', pattern_msg='4 or 6 characters, like EM73 or EM73AB'),
    B('gpsloc', '0', 'Locator from GPS', "On: the locator follows the radio's own GPS fix (GPS must be on). Off: the "
      'locator above is used.', cls='id', radio=R_ST, src='bicat/runtime/cfg.c:53'),
    B('tx', '0', 'Apps may transmit', 'Apps may key the radio (USB-D or FM-D, DATA MOD = WLAN). Use a dummy load first. '
      'Off: no app can transmit.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:46'),
    I('txmax', '120', 5, 600, 'TX time limit (s)', 'B-ICAT unkeys any app transmission after this many seconds, whatever '
      'the app does. 5 to 600.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:48'),
    I('txgain', '100', 1, 100, 'TX audio level (%)', 'Level of the app audio sent to the transmitter, 1 to 100 %. Lower '
      'it if the ALC meter rises.', cls='safe', radio=R_TX, src='bicat/runtime/cfg.c:47'),
    K('run', 'text', '', 'Start at power-on', 'App started when the radio powers on with this card (e.g. FT8.APP). '
      'Empty: the radio starts like stock.', radio=R_AP, src='bicat/runtime/cfg.c:41', maxlen=12, blank=True, widget='app',
      upper=True, pattern='^[A-Z0-9_~-]{1,8}\\.APP$', pattern_msg='an app file name, like FT8.APP'),
    B('t2exec', '0', 'Module region', 'Needed for FRANKEN voice and CWDX engines, FT8 / WSPR decoders and every full '
      'screen, the SETTINGS screen too. Development setting: not yet proven on a real radio.', cls='safe', radio=R_AP,
      src='bicat/runtime/cfg.c:45'),
    C('hfview', '0', [['0', 'Half screen'], ['1', 'Full screen']], 'HF apps start in', 'FT8, JT4, PI4, WSPR: the decode '
      "list under Icom's screen, or the full screen (needs the module region).", radio=R_AP, src='bicat/runtime/cfg.c:57'),
    C('rate', '8000', [['8000', '8 kHz'], ['24000', '24 kHz'], ['48000', '48 kHz']], 'Audio rate at start',
      'Receive audio rate before an app chooses its own. Apps set what they need; leave 8 kHz.', radio=R_AP,
      src='bicat/runtime/cfg.c:68'),
    C('uistyle', '0', [['0', 'B-ICAT launcher'], ['1', 'Icom-integrated'], ['2', 'Both']], 'UI style', 'Launcher: MENU '
      '› HOMEBREW. Icom-integrated: QUICK › B-ICAT, and hold the mode box for the digital modes. Both: all of them.',
      radio=R_SC, src='bicat/runtime/cfg.c:60', card='2'),
    B('overlay', '0', 'B-ICAT panel', "The 120-line app panel on Icom's main screen (app text, decode lists). It always "
      'steps aside for Icom.', radio=R_SC, src='bicat/runtime/cfg.c:44', card='1'),
    B('strip', '1', 'SYSMON strip', "One line of CPU, card and app state in Icom's top row. It steps aside whenever "
      'Icom draws there.', radio=R_SC, src='bicat/runtime/cfg.c:52'),
    B('scopeal', '1', 'Scope auto level', 'On: the scope keeps the noise floor near the bottom on every band, REF sets '
      "its height. Off: Icom's REF only.", radio=R_SC, src='bicat/runtime/cfg.c:61'),
    B('log', '1', 'Decoded messages', 'Every decode of every app goes to LOGS\\YYMMDD.TXT with time and frequency.',
      radio=R_LG, src='bicat/runtime/cfg.c:54'),
    B('txlog', '1', 'Transmissions', 'Each transmission (start, end, length, why it ended) goes into the same daily log.',
      radio=R_LG, src='bicat/runtime/cfg.c:55'),
    B('spots', '1', 'Spots', 'Stations the decoders hear go to LOGS\\SPOTS.TXT (call, mode, frequency, time).',
      radio=R_LG, src='bicat/runtime/cfg.c:56'),
    I('sysmon', '0', 0, 9999, 'SYSMON log (s)', 'Every N seconds a line of system state (CPU, memory, card) to '
      'LOGS\\SYSMON.CSV. 0 = off.', radio=R_LG, src='bicat/runtime/cfg.c:51'),
    C('region', 'jp', [['jp', 'Japan'], ['us', 'USA'], ['eu', 'Europe']], 'Band plan', 'Japanese radio (J140 / J141) '
      'only: the USA or Europe band plan Icom ships for those versions (no out-of-band TX). E140 / E141 ignore it.',
      cls='safe', radio=R_EX, src='bicat/runtime/cfg.c:63', fw=['J140', 'J141']),
    C('rxwide', '0', [['0', 'Off'], ['1', 'VHF/UHF wide'], ['2', 'Wide + LF']], 'Extended receive', 'Experimental: '
      'receive 200-225 and 470-510 MHz (Wide + LF: also down to 10 kHz). Receive only.', cls='safe', radio=R_EX,
      src='bicat/runtime/cfg.c:59'),
    B('dev', '0', 'Developer link', 'Lets a PC write radio memory over CI-V (12 2d). Development only: keep it Off.',
      cls='safe', radio=R_EX, src='bicat/runtime/cfg.c:58'),
]

# ---------------------------------------------------------------- LAUNCH.CFG (apps/launch/launch.c cfg_load)
LAUNCH = [
    C('sort', 'name', [['name', 'A - Z'], ['date', 'Newest first']], 'Launcher order', 'Order of the app tiles in '
      'MENU › HOMEBREW.', radio='HOMEBREW launcher › title-bar button (A - Z / NEWEST)', src='apps/launch/launch.c:90'),
]

# ---------------------------------------------------------------- FRNK.CFG (FRANKEN 2: apps/franken2/franken2.c FLD / KEY, cfg_load)
R_F = 'FRANKEN › touch the title bar › SETUP › '
FS = 'apps/franken2/franken2.c:'
FRNK = [
    K('call', 'call', 'N0CALL', 'Call sign', 'Station call for DMR text, YSF and M17: the same as BICAT.CFG mycall. '
      'N0CALL: transmit refused.', cls='id', radio=R_F + 'STATION', src=FS + '78', maxlen=10, blank=True,
      link=['BICAT.CFG', 'mycall'], refuse=['N0CALL'], card=''),
    K('dmrid', 'digits', '1234567', 'DMR ID', 'Your DMR radio ID from RadioID.net (1 to 16776415). Empty or the '
      'placeholder 1234567: DMR transmit refused.', cls='id', radio=R_F + 'DMR', src=FS + '78', maxlen=8, min=1,
      max=16776415, blank=True, card='', refuse=['1234567'], **ID_NUM),
    K('tg', 'digits', '9', 'DMR talkgroup', 'Talkgroup DMR (and P25 / NXDN when theirs are empty) transmits to.',
      radio=R_F + 'DMR', src=FS + '78', maxlen=8, min=0, max=16777215),
    K('dmrcc', 'digits', '', 'DMR colour code', 'TX colour code 0 to 15. Empty: the one heard (else 1).', radio=R_F + 'DMR',
      src=FS + '78', maxlen=2, min=0, max=15, blank=True),
    C('slot', '2', [['1', 'TS1'], ['2', 'TS2']], 'DMR slot', 'Time slot when no FRNKCH.CSV row or heard slot says '
      'otherwise.', radio=R_F + 'DMR', src=FS + '78'),
    K('ysfcall', 'call', '', 'YSF call sign', 'Call sign YSF sends. Empty: the call sign above.', cls='id',
      radio=R_F + 'YSF', src=FS + '78', maxlen=10, blank=True),
    K('dgid', 'digits', '', 'YSF DG-ID', 'TX DG-ID 0 to 99. Empty: the one heard (else 0).', radio=R_F + 'YSF',
      src=FS + '78', maxlen=2, min=0, max=99, blank=True),
    K('p25id', 'digits', '', 'P25 unit ID', 'Your P25 unit ID. Empty: the DMR ID.', cls='id', radio=R_F + 'P25',
      src=FS + '78', maxlen=8, min=1, max=16777215, blank=True, **ID_NUM),
    K('p25tg', 'digits', '', 'P25 talkgroup', 'P25 talkgroup 0 to 65535. Empty: the DMR talkgroup.', radio=R_F + 'P25',
      src=FS + '78', maxlen=5, min=0, max=65535, blank=True),
    K('p25nac', 'hex', '', 'P25 NAC', 'Network access code, hex 000 to FFF. Empty: the one heard (else 293).',
      radio=R_F + 'P25', src=FS + '79', maxlen=3, blank=True),
    K('nxdnid', 'digits', '1', 'NXDN unit ID', 'Your NXDN unit ID, 1 to 65519 (65520 and up are reserved; transmit is '
      'refused outside the range).', cls='id', radio=R_F + 'NXDN', src=FS + '79', maxlen=5, min=1, max=65519, **ID_NUM),
    K('nxdntg', 'digits', '', 'NXDN talkgroup', 'NXDN talkgroup 0 to 65535. Empty: the DMR talkgroup.',
      radio=R_F + 'NXDN', src=FS + '79', maxlen=5, min=0, max=65535, blank=True),
    K('ran', 'digits', '1', 'NXDN RAN', 'Radio access number 0 to 63.', radio=R_F + 'NXDN', src=FS + '79', maxlen=2,
      min=0, max=63),
    K('can', 'digits', '', 'M17 CAN', 'Channel access number 0 to 15. Empty: the one heard (else 0).',
      radio=R_F + 'M17', src=FS + '79', maxlen=2, min=0, max=15, blank=True),
    B('voice', '1', 'Decode voice', 'Play the voice of the digital modes.', radio=R_F + 'VOICE', src=FS + '79'),
    B('voicetx', '0', 'PTT sends voice', 'The PTT transmits your voice in the TX mode below (needs Apps may transmit '
      'and t2exec=1). Not yet measured on the air.', cls='auto', radio=R_F + 'VOICE', src=FS + '79'),
    C('txmode', '0', [['0', 'Auto (last heard)'], ['1', 'NXDN'], ['2', 'YSF'], ['3', 'P25'], ['4', 'DMR'], ['5', 'M17']],
      'TX mode', 'Mode the PTT transmits in. Auto: the FRNKCH.CSV row or the mode heard last.', cls='auto',
      radio=R_F + 'VOICE', src=FS + '79'),
    C('mute', '1', [['0', 'Heard'], ['1', 'Muted'], ['2', 'Muted while voice']], 'Receiver hiss', 'What you hear of the '
      'receiver between calls.', radio=R_F + 'VOICE', src=FS + '79'),
    B('record', '0', 'Record calls', 'Kept in the file; FRANKEN 2 does not record yet.', radio=R_F + 'RECORDING',
      src=FS + '79'),
    B('log', '1', 'Heard list', 'Every call heard goes to LOG.CSV.', radio=R_F + 'RECORDING', src=FS + '79'),
    B('icomrec', '1', 'Pause Icom REC', "Pause Icom's QSO recorder while FRANKEN runs.", radio=R_F + 'RECORDING',
      src=FS + '79'),
    B('dstar', '1', 'D-STAR heard → DV', "When D-STAR is heard, hand the radio over to Icom's own DV mode.",
      radio=R_F + 'D-STAR', src=FS + '79'),
    I('modes', '31', 1, 31, 'Receivers', 'Bit mask of the receivers to run: 1 NXDN, 2 YSF, 4 P25, 8 DMR, 16 M17; 31 = '
      'all. 0 is refused: with 0 FRANKEN 2 runs no receiver at all (cfg_apply turns 0 into all, then sets the '
      'receivers again from the raw 0; a bug in franken2.c).', src=FS + '109'),
    B('txtest', '0', 'Test burst', 'A test transmission every 20 s. Dummy load only.', cls='auto', src=FS + '110'),
    B('bench', '0', 'Bench (placeholders)', 'Allows transmit with N0CALL / 1234567: dummy load and emulator only.',
      cls='safe', src=FS + '111'),
    I('dmradj', '0', -720, 720, 'DMR timing (samples)', 'DMR repeater timing correction in 24 kHz samples (radio-day '
      'value); the code has no limit, the wizard keeps it within one slot (30 ms).', cls='safe', src=FS + '112'),
    I('txlevel', '100', 25, 200, 'TX deviation (%)', 'Transmit deviation, 25 to 200 %.', cls='safe', src=FS + '113'),
    B('txinv', '0', 'Invert TX', 'Invert the transmitted 4FSK.', cls='safe', src=FS + '114'),
    C('rxpol', '0', [['0', 'Auto (inferred)'], ['1', 'Normal'], ['2', 'Inverted']], 'RX polarity', 'Receive polarity of '
      'DMR and M17 (radio-day value). Auto infers it from a DMR data burst or an M17 LSF, so a call joined after its '
      'header is not heard until its terminator; Normal / Inverted pin it, and such a call is heard from its next '
      'superframe. The wrong one hears nothing of DMR and M17 (no IDs, noise in the speaker): leave it on Auto until '
      'your radio is measured.', src=FS + '115'),
]

# ---------------------------------------------------------------- BEAST.CFG (apps/beast/beast.c SKEY, cfg_load, cfg_set, cfg_extra)
R_B = 'BillyBEAST › BEACON tab › SETTINGS'
BS = 'apps/beast/beast.c:'
BEAST = [
    K('symbol', 'text', '/>', 'APRS symbol', 'Two characters: table and symbol (/> car, /- house, /[ walker).',
      cls='id', radio=R_B + ' (page 1)', src=BS + '236', maxlen=2, minlen=2, widget='aprssym'),
    K('comment', 'text', 'BillyBEAST', 'Beacon comment', 'Text after your position, up to 43 characters.', cls='id',
      radio=R_B + ' (page 1)', src=BS + '237', maxlen=43, blank=True),
    K('path', 'text', 'WIDE1-1,WIDE2-1', 'Digipeater path', 'A-Z, 0-9, - and , only. Empty: direct.',
      radio=R_B + ' (page 1)', src=BS + '237', maxlen=39, blank=True, widget='path', upper=True,
      pattern='^[A-Z0-9,-]*$', pattern_msg='A-Z, 0-9, - and , only'),
    C('beacon', '0', [['0', 'Off'], ['1', 'Fixed interval'], ['2', 'SmartBeaconing']], 'Position beacon',
      'Sends your position by itself.', cls='auto', radio=R_B + ' (page 1)', src=BS + '239'),
    I('interval', '600', 60, 86400, 'Fixed interval (s)', 'Seconds between fixed beacons, 60 and up.',
      radio=R_B + ' (page 1)', src=BS + '239'),
    B('compressed', '1', 'Compressed position', '1 compressed, 0 plain.', radio=R_B + ' (page 1)', src=BS + '240'),
    I('txdelay', '300', 100, 1000, 'TX delay (ms)', 'Flags before the packet, 100 to 1000 ms.', radio=R_B + ' (page 1)',
      src=BS + '240'),
    K('email', 'text', 'EMAIL', 'E-mail gateway', 'Addressee of the e-mail gateway, 1 to 9 characters.',
      radio=R_B + ' (page 1)', src=BS + '238', maxlen=9, minlen=1),
    K('winlink', 'text', 'WLNK-1', 'Winlink gateway', 'Addressee of the Winlink gateway, 1 to 9 characters.',
      radio=R_B + ' (page 1)', src=BS + '238', maxlen=9, minlen=1),
    I('ant', '2', 0, 300, 'Antenna height (m)', 'Antenna above ground, 0 to 300 m (line of sight to repeaters).',
      radio=R_B + ' (page 1)', src=BS + '241'),
    B('voice', '0', 'NAV voice', 'Spoken NAV prompts (VOICE.PAK).', radio=R_B + ' (page 1)', src=BS + '242'),
    K('status', 'text', '', 'Status text', 'Status packet text, up to 43 characters.', radio=R_B + ' › MORE (page 2)',
      src=BS + '253', maxlen=43, blank=True),
    I('statint', '0', 0, 1440, 'Status every (min)', 'Sends the status text by itself every N minutes. 0 = off.',
      cls='auto', radio=R_B + ' › MORE (page 2)', src=BS + '253'),
    K('home', 'latlon', '', 'Home position', 'Latitude,longitude in decimal degrees (e.g. 34.7300,-86.5861), used '
      'without a GPS fix. Empty: none.', cls='id', radio=R_B + ' › MORE (page 2)', src=BS + '253', maxlen=22, blank=True),
    B('alert', '1', 'Alert beep', 'Beep on alerts.', radio=R_B + ' › MORE (page 2)', src=BS + '253'),
    I('prox', '0', 0, 2000, 'Proximity alert (km)', 'Alert when a station comes within N km. 0 = off.',
      radio=R_B + ' › MORE (page 2)', src=BS + '253'),
    B('query', '1', 'Answer queries', 'Answers ?APRS queries by itself.', cls='auto', radio=R_B + ' › MORE (page 2)',
      src=BS + '253', card='0'),
    B('digi', '0', 'Fill-in digipeater', 'Repeats WIDE1-1 packets by itself.', cls='auto',
      radio=R_B + ' › MORE (page 2)', src=BS + '253'),
    K('objsym', 'text', '/E', 'Object symbol', 'Two characters, e.g. /E.', radio=R_B + ' › MORE (page 2)', src=BS + '253',
      maxlen=2, minlen=2, widget='aprssym'),
    B('ppath', '0', 'Proportional path', 'Alternates direct, WIDE1-1 and the full path.', radio=R_B + ' › MORE (page 2)',
      src=BS + '253'),
    B('decay', '0', 'Slow when parked', 'Fixed beacons slow down while you are parked.', radio=R_B + ' › MORE (page 2)',
      src=BS + '253'),
    I('range', '0', 0, 2000, 'Hide beyond (km)', 'Stations farther than N km are hidden. 0 = show all.',
      radio=R_B + ' › MORE (page 2)', src=BS + '253'),
    K('freq', 'freqlist', '144.390', 'APRS frequencies (MHz)', 'Comma list, e.g. 144.390,144.800. BillyBEAST tunes the '
      'radio to the first one when it starts.', cls='safe', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '253',
      maxlen=43),
    I('busy', '0', 0, 65535, 'Busy threshold', 'Automatic beacons wait while the S-meter (raw, as SYSMON shows it) is at '
      'or above N. 0 = only packets count.', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '253'),
    B('is', '0', 'APRS-IS feed', 'Stations from the internet (needs Wi-Fi).', radio=R_B + ' › MORE › MORE (page 3)',
      src=BS + '254'),
    K('isserver', 'hostport', 'rotate.aprs2.net:14580', 'APRS-IS server', 'host:port.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254', maxlen=39),
    K('passcode', 'digits', '', 'APRS-IS passcode', 'Your own passcode for your call (up to 5 digits; this page never '
      'computes one). Empty: receive only.', cls='id', radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254', maxlen=5,
      blank=True, secret=True),
    I('isrange', '50', 5, 500, 'APRS-IS radius (km)', 'Filter radius around you, 5 to 500 km.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    B('igate', '0', 'RF → IS gate', 'Gates packets heard on the air to APRS-IS (needs the passcode).',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    I('sbfast', '90', 20, 200, 'SmartBeaconing fast (km/h)', 'Speed for the fast rate.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    I('sbslow', '5', 1, 30, 'SmartBeaconing slow (km/h)', 'Speed for the slow rate.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    I('sbfrate', '60', 30, 600, 'Fast rate (s)', 'Beacon every N s at the fast speed.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    I('sbsrate', '1800', 300, 3600, 'Slow rate (s)', 'Beacon every N s at the slow speed.',
      radio=R_B + ' › MORE › MORE (page 3)', src=BS + '254'),
    I('sbturn', '28', 5, 90, 'Corner: min turn (deg)', 'Smallest turn that sends a beacon.',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '254'),
    I('sbslope', '26', 1, 255, 'Corner: turn slope', 'Turn slope (deg x mph).', radio=R_B + ' › MORE › MORE › MORE (page 4)',
      src=BS + '254'),
    I('sbttime', '30', 5, 300, 'Corner: min time (s)', 'Least time between corner beacons.',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '254'),
    B('igtx', '0', 'IS → RF', 'Sends APRS-IS messages for stations heard on the air over the air.', cls='auto',
      radio=R_B + ' › MORE › MORE › MORE (page 4)', src=BS + '254'),
    K('ssid', 'digits', '', 'APRS SSID', 'Sent as your call + "-SSID" (N0TEST-9). Blank or 0: your call as it is in '
      'BICAT.CFG (an SSID written there still works).', cls='id', radio=R_B + ' › MORE › MORE › MORE (page 4)',
      src=BS + '254', maxlen=2, min=0, max=15, blank=True, pattern='^(0|[1-9][0-9]*)$', pattern_msg='no leading zero'),
    C('maplayer', '0', [['0', 'Layer 1'], ['1', 'Layer 2'], ['2', 'Layer 3'], ['3', 'Layer 4'], ['4', 'Layer 5']],
      'Map layer', 'The map layer shown (MAP › LAYER).', radio='BillyBEAST › MAP › LAYER', src=BS + '243'),
    C('roads', '0', [['0', 'Towers'], ['1', 'Roads + towers'], ['2', 'No overlay'], ['3', 'Roads']], 'Map overlay',
      'What is drawn over the map.', radio='BillyBEAST › MAP › overlay button', src=BS + '244'),
    C('trail', '3', [['1', '1 h'], ['3', '3 h'], ['6', '6 h'], ['12', '12 h'], ['24', '24 h'], ['120', '120 h']],
      'Trail window', 'How long station trails stay on the map.', radio='BillyBEAST › MAP › TRAIL', src=BS + '247'),
    C('symbols', '1', [['0', 'Coloured dots'], ['1', 'BillyBEAST set'], ['2', 'aprs.fi set']], 'Map symbols',
      'Symbol set on the map (SYMBILLY.PAK / SYMAPRS.PAK).', radio=R_B + ' › SYM button', src=BS + '246'),
    B('mapms', '0', 'Tile draw time', 'Shows the map tile draw time (development).', src=BS + '245'),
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
          'before the automation (manual, 8 tries, no extras).', radio=R, src=AS + '187'),
        C('auto', '0', [['0', 'Manual'], ['1', 'Semi-auto'], ['2', 'Full auto']], 'Mode', 'Semi-auto answers and '
          'finishes QSOs; full auto also picks stations and calls CQ by itself.', cls='auto', radio=R, src=AS + '185'),
        I('tries', '5', 1, 15, 'Attempts', 'Tries per step before giving up, 1 to 15.', radio=R, src=AS + '185'),
        C('after', '0', [['0', 'Next station'], ['1', 'Call CQ'], ['2', 'Stop']], 'After no answer',
          'What full auto does when a station does not answer.', radio=R, src=AS + '185'),
        B('queue', '1', 'QSO queue', 'Stations that call during a QSO are worked next.', radio=R, src=AS + '187'),
        C('pri', '0', [['0', 'Order heard'], ['1', 'Strongest'], ['2', 'Farthest']], 'Priority', 'Which CQ full auto '
          'answers first.', radio=R, src=AS + '185'),
        K('inc', 'text', '', 'Only prefixes', 'Full auto calls only these prefixes / calls (space separated).',
          radio=R, src=AS + '199', maxlen=30, blank=True),
        K('exc', 'text', '', 'Skip prefixes', 'Full auto never calls these prefixes / calls.', radio=R, src=AS + '199',
          maxlen=30, blank=True),
        K('cqw', 'text', '', 'Only CQ words', 'Full auto answers only CQs with one of these words (POTA SOTA; CQ = '
          'plain).', radio=R, src=AS + '200', maxlen=22, blank=True),
        C('cool', '1', [['0', 'Rest of day'], ['1', '10 min'], ['2', '30 min'], ['3', '60 min']], 'Cooldown, no answer',
          'How long a station that did not answer is left alone.', radio=R, src=AS + '185'),
        C('band', '1', [['0', 'Any band'], ['1', 'Per band']], 'Cooldown / worked', 'Per band: the same station on another '
          'band is a new one.', radio=R, src=AS + '187'),
        K('watch', 'text', '', 'Watch list', 'Calls / prefixes that give an alert line.', radio=R, src=AS + '199',
          maxlen=30, blank=True),
        B('alert', '1', 'Alert + call first', 'A watched station is announced, and full auto calls it first.', radio=R,
          src=AS + '188'),
        I('sched', '0', 0, 240, 'CQ every (min)', 'Automatic CQ windows every N minutes. 0 = off.', cls='auto',
          radio=R, src=AS + '187'),
        I('slen', '5', 1, 240, 'CQ window (min)', 'Length of each CQ window.', radio=R, src=AS + '187'),
        I('run', '0', 0, 240, 'Run (min)', 'After N minutes of automatic operation, rest. 0 = off.', radio=R,
          src=AS + '186'),
        I('rest', '5', 1, 60, 'Rest (min)', 'Receive-only rest after a run.', radio=R, src=AS + '186'),
        B('strip', '1', 'TX state strip', 'Next TX slot, step, attempt, refusals on the app screen.', radio=R,
          src=AS + '188'),
        B('qline', '1', 'QSO line in the log', 'A line per QSO in the daily log next to the ADIF record.', radio=R,
          src=AS + '188'),
        B('stats', '1', 'Statistics', 'QSO / call / no-answer / TX / rest counts.', radio=R, src=AS + '188'),
        I('dx', '3000', 0, 20000, 'DX marker from (km)', 'Stations at least this far get a DX mark.', radio=R,
          src=AS + '186'),
        I('hzlo', '200', 200, 2800, 'TX audio low (Hz)', 'Lowest TX audio frequency.', cls='safe', radio=R,
          src=AS + '186'),
        I('hzhi', '2800', 200, 2800, 'TX audio high (Hz)', 'Highest TX audio frequency, at least low + 100.',
          cls='safe', radio=R, src=AS + '186'),
    ]
    for n in range(1, 9):
        keys.append(K(f'slot{n}', 'text', '', f'Slot {n}', sl['help'], radio=R, src='apps/common/autoseq.h:770',
                      maxlen=sl['maxlen'], blank=True, upper=True, pattern=sl['pattern'], pattern_msg=sl['pattern_msg']))
    keys += [
        C('cqslot', '0', [['0', 'Plain CQ']] + [[str(n), f'Slot {n}'] for n in range(1, 9)], 'CQ uses',
          'Our CQ is "CQ <word>" with the word of this slot (CQ POTA).', radio=R, src=AS + '189'),
        C('endslot', '0', [['0', '73']] + [[str(n), f'Slot {n}'] for n in range(1, 9)], 'Closing 73 uses',
          'Our closing 73 is this slot\'s text.', radio=R, src=AS + '189'),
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
JS8 = [B('dec', '0', 'JS8C decoder', 'Starts JS8C.APP instead (only when JS8C.APP is on the card; this release does '
         'not ship it).', radio='JS8 › SET › Decoder', src='apps/js8/js8.c:260'),
       C('speed', '0', [['0', 'Normal'], ['1', 'Fast'], ['2', 'Turbo']], 'Speed', 'JS8 speed at start.',
         radio='JS8 › MODE button', src='apps/js8/js8.c:518'),
       I('txhz', '1500', 300, 2700, 'TX audio (Hz)', 'TX audio frequency.', radio='JS8 screen', src='apps/js8/js8.c:517'),
       ] + automation('js8', 'JS8: SET › AUTO SEQUENCE', 'js8')

# ---------------------------------------------------------------- WSPR.CFG (apps/wspr/wspr.c read_cfg)
WSPR = [
    C('dbm', '37', [[str(d), f'{d} dBm'] for d in range(0, 61) if d % 10 in (0, 3, 7)], 'Reported power (dBm)',
      'The power your WSPR beacon reports.', src='apps/wspr/wspr.c:287'),
    I('txhz', '1500', 1410, 1590, 'TX audio (Hz)', 'TX audio frequency of the beacon (a waterfall touch changes it for '
      'the session).', src='apps/wspr/wspr.c:288'),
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
    I('lo', '300', 100, 2900, 'Low edge (Hz)', 'Lower edge of the decode window, 100 and up.', radio=R_CW, src=CW + '68'),
    I('hi', '2700', 200, 3000, 'High edge (Hz)', 'Upper edge of the decode window, up to 3000, at least low + 100.',
      radio=R_CW, src=CW + '69'),
    I('det', '6', 0, 99, 'Find threshold (dB)', 'A signal this far above the noise is decoded.', radio=R_CW,
      src=CW + '70'),
    I('sql', '12', 0, 99, 'Squelch (dB)', 'Squelch of the decoded text.', radio=R_CW, src=CW + '71'),
    I('maxch', '24', 1, 24, 'Signals at once', 'Signals decoded at once, 1 to 24.', radio=R_CW, src=CW + '72'),
    C('eng', 'NN', [['NN', 'NN'], ['FIT', 'FIT'], ['MF', 'MF'], ['OFF', 'OFF']], 'Second decoder', 'Engine on the '
      'selected signal (exact upper case).', radio=R_CW, src=CW + '76'),
    I('tag', '12', 4, 24, 'Letters per tag', 'Letters shown per signal tag, 4 to 24.', radio=R_CW, src=CW + '73'),
    K('pitch', 'digits', '', 'CW pitch (Hz)', "200 to 1500. Empty: the radio's own CW pitch (600 if it has none).",
      radio=R_CW, src=CW + '74', maxlen=4, min=200, max=1500, blank=True),
    B('spots', '1', 'CQ / TEST to SPOTS.TXT', 'Stations calling CQ / TEST go to SPOTS.TXT.', radio=R_CW, src=CW + '75'),
]

# ---------------------------------------------------------------- NIXIE.CFG (apps/nixie/nixie.c cfg_load, the form F[]; utcoff: nxcfg.h)
NX, R_NX = 'apps/nixie/nixie.c:', 'NIXIE › hold the screen 0.7 s and release'
NIXIE = [
    C('theme', '0', [['0', 'Classic neon'], ['1', 'Ice blue'], ['2', 'Phosphor'], ['3', 'Violet argon'], ['4', 'Red alert'],
                     ['5', 'Custom (the colours below)']], 'Theme', 'Tube colours.', radio=R_NX, src=NX + '59'),
    C('start', 'half', [['half', 'Half screen'], ['full', 'Full screen'], ['map', 'World map']], 'Start in',
      'View at start. World map: the gray-line map with the stations heard (full screen).', radio=R_NX, src=NX + '60'),
    K('idle', 'digits', '0', 'Full after idle (s)', 'Goes full screen after N idle seconds (the world map when it is '
      'the start view). 0 = never.', radio=R_NX, src=NX + '61', maxlen=5, min=0, max=99999),
    C('shows', '0', [['0', 'HH:MM big'], ['1', 'HH:MM:SS']], 'Full screen shows', 'Big HH:MM or six tubes.', radio=R_NX,
      src=NX + '62'),
    C('h12', '0', [['0', '24 h'], ['1', '12 h']], 'Hours', '24 or 12 hour clock.', radio=R_NX, src=NX + '63'),
    C('maphours', '3', [['1', '1 h'], ['3', '3 h'], ['12', '12 h'], ['24', '24 h']], 'Map: stations of the last',
      'The world map shows the stations heard in this many hours (read from the logs on the card).', radio=R_NX,
      src=NX + '64'),
    C('mapmodes', '0', [['0', 'All'], ['1', 'FT8 / FT4'], ['2', 'WSPR'], ['3', 'JS8'], ['4', 'APRS'], ['5', 'All but APRS']],
      'Map: stations shown', 'Which stations the world map shows (APRS: BillyBEAST\'s position log).', radio=R_NX,
      src=NX + '65'),
    K('utcoff', 'text', '0', "Map: clock ahead of UTC (h)", "Hours the radio's clock is ahead of UTC: -5 for US "
      "Eastern standard time, 5.5 for India, 0 when the clock is set to UTC. With a GPS fix the map takes UTC from the "
      "GPS. Empty: 0.", radio=R_NX, src=NX + '66', maxlen=6, blank=True,
      pattern='^(-?(0?[0-9]|1[01])(\\.(0|25|5|75))?|-12(\\.0)?|1[23](\\.(0|25|5|75))?|14(\\.0)?)$',
      pattern_msg='hours from -12 to 14, quarter hours as .25, .5 or .75 (like -5 or 5.5)'),
] + [K(k, 'hex', d, l, 'RRGGBB colour of the custom theme (theme 5).', src=NX + '38', maxlen=6, minlen=6)
     for k, d, l in (('custom_core', 'ffecc4', 'Custom: core'), ('custom_hot', 'ffb25c', 'Custom: hot'),
                     ('custom_neon', 'ff7a1e', 'Custom: neon'), ('custom_halo', 'ff6010', 'Custom: halo'),
                     ('custom_cathode', '4a3426', 'Custom: cathode'), ('custom_glass', '100c0a', 'Custom: glass'),
                     ('custom_bg', '111111', 'Custom: background'))]

# ---------------------------------------------------------------- SCOPE3D.CFG (apps/scope3d/scope3d.c cfg_load, the settings strip)
S3, R_S3 = 'apps/scope3d/scope3d.c:', 'SCOPE3D › hold the panel 0.7 s and release'
SCOPE3D = [
    C('mode', 'FT8', [['FT8', 'FT8'], ['FT4', 'FT4']], 'Calls from', 'Decoder whose call signs float over their signals.',
      radio=R_S3, src=S3 + '66'),
    C('tilt', '2', [['1', 'Low'], ['2', 'Middle'], ['3', 'High']], 'Tilt', 'View angle of the 3D stack (also a touch on '
      'the left third).', radio='SCOPE3D › touch the left third', src=S3 + '67'),
    C('depth', '40', [['20', '20 sweeps (2.6 s)'], ['40', '40 sweeps (5.1 s)'], ['60', '60 sweeps (7.7 s)']], 'Depth',
      'Sweeps shown, 128 ms each (also a touch on the right third).', radio='SCOPE3D › touch the right third', src=S3 + '68'),
    C('colours', '0', [['0', 'Ember'], ['1', 'Phosphor'], ['2', 'Ice']], 'Colours', 'Colour scheme of the stack.',
      radio=R_S3, src=S3 + '69'),
]

# ---------------------------------------------------------------- SSTV.CFG (apps/sstv/sstv.c cfg_load; modes apps/common/sstv_rx.h)
SSTV_MODES = ['Martin M1', 'Martin M2', 'Scottie S1', 'Scottie S2', 'Scottie DX', 'Robot 36', 'PD 90', 'PD 120', 'PD 180',
              'Martin M3', 'Martin M4', 'Scottie S3', 'Scottie S4', 'Robot 12', 'Robot 24', 'Robot 72', 'PD 50', 'PD 160',
              'PD 240', 'PD 290', 'Wraase SC2-180', 'Pasokon P3', 'Pasokon P5', 'Pasokon P7', 'Robot BW 8',
              'Robot BW 12', 'Robot BW 24', 'AVT 90']
SSTV = [
    C('mode', 'Martin M1', [[m, m] for m in SSTV_MODES], 'TX mode', 'SSTV mode for sending.',
      radio='SSTV › TX mode list', src='apps/sstv/sstv.c:414'),
    C('save', 'jpg', [['jpg', 'JPEG'], ['bmp', 'BMP'], ['both', 'Both']], 'Save received pictures as', 'File type of '
      'received pictures.', radio='SSTV › RX › SAVE', src='apps/sstv/sstv.c:415'),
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
      'command refused). The PIN itself is in DTMF.KEY, which the wizard never writes.', cls='safe', src=DT + '120'),
    I('lockmin', '10', 1, 60, 'Lock (min)', 'Minutes the lock holds after the wrong PINs.', cls='safe', src=DT + '121'),
    I('gap', '3', 1, 9, 'Gap between keys (s)', 'An entry with no key for this many seconds is dropped.',
      src=DT + '122'),
    I('again', '5', 0, 60, 'Same code again after (s)', 'The same code sent again within this many seconds is refused '
      '(an accidental double send). 0 = never refused.', src=DT + '123'),
    I('tmo', '5', 1, 30, 'Webhook timeout (s)', 'Seconds DTMF.APP waits for the webhook (http://, no TLS) to answer.',
      src=DT + '124'),
]
# ---------------------------------------------------------------- MAIL.CFG / MAIL.KEY (apps/mail/mail.c CK[], cfg_load, cfg_clamp, key_present)
ML, R_ML = 'apps/mail/mail.c:', 'MAIL › SETUP'
MAIL = [
    K('mailssid', 'text', '', 'Mail SSIDs', 'Which SSIDs of your call count as yours for mail heard on the channel, e.g. '
      '"0 7 10" (0 to 15, spaces or commas). Empty: every SSID.', radio=R_ML, src=ML + '81', maxlen=23, blank=True, widget='ssidlist',
      pattern='^([0-9]|1[0-5])?([ ,]+([0-9]|1[0-5]))*[ ,]*$', pattern_msg='SSIDs 0 to 15, separated by spaces or commas'),
    K('bbs', 'text', '', 'Link: BBS or node', 'The station LINK connects to (CALL or CALL-SSID). Empty: type it on the '
      'radio.', radio=R_ML, src=ML + '81', maxlen=9, blank=True, upper=True, widget='ax25call',
      pattern='^[A-Z0-9]{1,6}(-([0-9]|1[0-5]))?$', pattern_msg='a call of 1 to 6 letters and digits, -SSID 0 to 15'),
    K('path', 'text', '', 'Link: via', 'Digipeaters on the way to the BBS, in order (N0DIG WIDE2-1). Empty: direct.',
      radio=R_ML, src=ML + '81', maxlen=39, blank=True, upper=True, pattern='^[A-Z0-9 ,-]*$',
      pattern_msg='calls (A-Z, 0-9, -SSID) separated by spaces or commas'),
    I('t1', '6', 2, 30, 'T1 retry time (s)', 'Seconds MAIL waits for an answer before it asks again, 2 to 30. Slow '
      'digipeater paths need more.', radio=R_ML, src=ML + '82'),
    I('n2', '10', 1, 20, 'N2 retries', 'Tries before the link gives up, 1 to 20.', radio=R_ML, src=ML + '82'),
    I('paclen', '128', 32, 256, 'Packet length', 'Bytes of text per frame, 32 to 256.', radio=R_ML, src=ML + '82'),
    I('maxframe', '4', 1, 7, 'Frames per turn', 'Frames sent before waiting for the answer (k), 1 to 7.', radio=R_ML,
      src=ML + '83'),
    I('txdelay', '300', 100, 1000, 'TX delay (ms)', 'Flags before the first frame of a transmission, 100 to 1000 ms.',
      radio=R_ML, src=ML + '83'),
    K('wlhost', 'text', 'server.winlink.org', 'Winlink server', "The Winlink telnet server (the Winlink system's own "
      'address is the default).', radio=R_ML, src=ML + '83', maxlen=39, pattern='^[A-Za-z0-9.-]+$',
      pattern_msg='a host name: letters, digits, dots and hyphens'),
    I('wlport', '8772', 1, 65535, 'Winlink port', 'TCP port of the Winlink telnet server.', radio=R_ML, src=ML + '84'),
]
MAILKEY = [
    K('password', 'text', '', 'Winlink password', 'Your own Winlink account password (the one of your call sign). It '
      'stays in MAIL.KEY on the card: the radio never shows or logs it, and this page shows it only while you type it. '
      'Keep the card and SETUP.JSON to yourself. Empty: no Winlink.', cls='id', radio='not on the radio (MAIL.KEY only)',
      src=ML + '125', maxlen=64, blank=True, secret=True),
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
    'DTMF.CFG': dict(title='DTMF automation', reader='apps/dtmf/dtmf.c', limit=255, dup='first', header=True,
                     apps=['dtmf'], write='all', rules=[], keys=DTMF),
    'MAIL.CFG': dict(title='MAIL', reader='apps/mail/mail.c', limit=511, dup='last', header=True, apps=['mail'],
                     write='all', rules=[], keys=MAIL, cr_eol=True),
    # the password apart from the settings, so MAIL.CFG can be shown or shared; no header line: the reader looks at 79 bytes
    'MAIL.KEY': dict(title='MAIL password', reader='apps/mail/mail.c', limit=79, dup='first', header=False, apps=['mail'],
                     write='all', rules=[], keys=MAILKEY),
}
EOL = '\r\n'
TRANSMIT = ['tx', 'txmax', 'txgain', 't2exec']           # BICAT.CFG keys asked in step 5 (transmit and safety)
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
    'TXMEM.TXT': 'TX memories of HELL, SSTV and B-BIT 2: [Group] lines, then messages ({CALL} {LOC} {DX}; B-BIT 2 also {RST} {SNR}). Copied from the release.',
    'FRNKCH.CSV': "FRANKEN's channel plan (RX,Route,Dest,Name), made by tools/frankplan.py; not written by the wizard.",
    'DMRID.BIN': "FRANKEN's contacts (other people's DMR IDs), made by tools/mkdmrid.py; not written by the wizard.",
    'DTMF.TXT': 'DTMF codes, one line each: code=21 name=Porch light on http=POST http://<server>:8123/api/webhook/porch_on '
                '(http only, no TLS; optional body= and hours=7-23). Written by you on a PC; not written by the wizard.',
    'DTMF.KEY': "DTMF.APP's PIN: 4 digits on line 1. Written by you on a PC, never by the wizard; never shown or logged. "
                'Without it DTMF.APP refuses every command.',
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
