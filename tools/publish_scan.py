#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Pre-publication scan of a publication repository (docs/superpowers/specs/2026-12-22-public-github-release-design.md,
sections 3 and 7). Fails closed.

    tools/publish_scan.py REPO [--allow FILE] [--private FILE] [--deny FILE] [--require-deny] [--report FILE]
                               [--no-ocr] [--no-gitleaks]
    tools/publish_scan.py --sweep DIR ... [--allow FILE] [--private FILE] [--deny FILE] [--require-deny] [--report FILE]

REPO: every blob reachable from any ref, every path any commit had, every commit's author, committer and message, the
HEAD tree's modes and size, gitleaks over the history (--log-opts=--all) and over the HEAD tree (dir mode).
--sweep: plain folders (a built site): the text rules without the call-sign rule, printable strings of binaries.

Rules
  deny         generic: gmail addresses, development-machine paths, tokens; .local / .lan / .internal / .home.arpa
               host names in docs. Private: every entry of the private deny list (DENY_FILE, outside every
               repository; one regex per line, case-insensitive, optional TAB label): the account, the owner's call
               sign, internal hosts and services, held-chapter names and the like. This file names none of them. A
               private hit is named by its label and number, never printed. Without the file the scan says so in one
               line and runs the generic rules; with --require-deny (tools/mkrepo_public.py, tools/push_repos.sh) it
               refuses (exit 2). Also on paths and commit messages.
  private      every pattern of the owner's private list (PRIVATE_FILE, outside every repository; first column); a hit is named
               "private item #N", never printed. Without the list (a public clone) the scan says so in one line and
               runs the other rules; with --require-deny it refuses (exit 2), as without the deny list.
  e-mail       only billy@billytech.org (and allow-list "emails").
  IPv4         only 127.0.0.1, 0.0.0.0, 255.255.255.255 and the RFC 5737 documentation ranges (and allow-list "ips").
  call sign    upper-case call shapes: N0 + 1-4 letters pass (test calls), so do the allow-list's tech / credits /
               vectors; its "owner" entries ask for review; any other call fails.
  third party  files listed in third_party/README.md (first table column, `path`) skip the e-mail, IPv4 and call
               rules; the deny and private rules still apply.
  AMBE         AMBE in a path, vambe_* or vox_ambe2*.h in C outside #if VOXOWN_AMBE2, AMBE symbols in binaries.
               Exempt from the path rule: SLOT_PUBLIC, the own-code documents of FRANKEN's bring-your-own slot.
  private vocoder  the owner's private AMBE+2 receive module and mbelib (2026-12-25): a path naming AMBE2RX or mbelib,
               a .MOD whose export table says "A2RX" (FRANKEN's slot: no release carries any module for it), mbelib
               code in C (an mbelib include, a call of an mbe_ decoder or encoder function), "mbelib" or an mbe_
               symbol in a binary. FRANKEN's slot itself (a2rx_*, the stub, the ABI document) passes.
  firmware     forbidden file types (.dat .img .elf .hex .exe .o .out .iq .env, flash*.bin, main*.bin), Icom's .dat
               container magic, the MD5s of Icom's official files and main images (bicat/bind/fwaddr.py).
  size         a file over 2 MiB, a binary over 1 MiB, a HEAD tree over 60 MiB.
  binaries     printable strings (6+ characters) through the deny and private rules; PDF text (PyMuPDF) and PNG / JPEG
               / BMP / GIF OCR (tesseract) through all text rules (from OCR only deny / private hits fail, the rest is
               listed for review).
  repository   a clean working tree; neutral authors and committers; scripts (#!) are 100755 and nothing else is; no
               submodules.

Exit 0 "publish_scan: clean (...)" (REVIEW lines are listed for the owner); exit 1 one "FAIL where: rule: text" line
per problem; exit 2 refused (--require-deny and a private list missing; not a repository with a commit)."""
import argparse, fnmatch, hashlib, io, json, os, re, shutil, subprocess, sys, tarfile, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MAIN = os.path.dirname(HERE)
ALLOW_FILE = os.path.join(HERE, 'publish_allow.json')
PRIVATE_FILE = os.path.expanduser(os.path.join('~', '.' 'claude', 'ic705-redact.tsv'))
DENY_FILE = os.path.expanduser(os.path.join('~', '.' 'claude', 'private', 'ic705_denylist.txt'))
AUTHORS = frozenset({'B-ICAT contributors <noreply@invalid>', 'IC-705 emulator contributors <noreply@invalid>'})
EMAIL_OK = frozenset({'billy@billytech.org'})
IP_OK = frozenset({'127.0.0.1', '0.0.0.0', '255.255.255.255'})
IP_DOC = re.compile(r'(?:192\.0\.2|198\.51\.100|203\.0\.113)\.\d{1,3}')       # RFC 5737
MAX_FILE, MAX_BINARY, MAX_TREE = 2 << 20, 1 << 20, 60 << 20
ALLOW_KEYS = ('tech', 'credits', 'vectors', 'owner', 'emails', 'ips')

TOKENS = re.compile(r'(?<![A-Za-z0-9])(?:gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|sk-ant-[\w-]{16,}|'
                    r'sk-[A-Za-z0-9_-]{20,}|xox[abpers]-[A-Za-z0-9-]{10,}|\d{8,10}:AA[\w-]{30,}|(?:AKIA|ASIA)[A-Z0-9]{16})')
# The generic rules only. Private words (account, call sign, hosts, held chapters) are in DENY_FILE, never here. The
# path patterns are written in pieces ('/work' 'space/') so that this file does not hit its own rules.
DENY = [
    (re.compile(r'@gm' r'ail\.com', re.I), 'private e-mail'),
    (re.compile(r'/work' r'space/|/home/[a-z]|/tmp/cl' r'aude-|~/\.cl' r'aude|(?<![\w.-])\.cl' r'aude/|'
                r'C:\\Users\\(?!<you>)', re.I), 'private path'),
    (TOKENS, 'token or key'),
]
QUIET = {'private e-mail', 'token or key'}                 # rule only, never the text
DOC_HOST = re.compile(r'(?<![\w.-])[a-z0-9][a-z0-9-]*\.(?:local|lan|internal|home\.arpa)\b', re.I)
DOC_EXT = ('.md', '.txt', '.html', '.htm', '.rst')
EMAIL = re.compile(r'[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}')
NUM_L, NUM_R = r'(?<!\d)(?<!\d\.)', r'(?!\.?\d)'
IP = re.compile(NUM_L + r'(?:\d{1,3}\.){3}\d{1,3}' + NUM_R)
CALL = re.compile(r'(?<![A-Za-z0-9])((?:[A-Z]{1,2}|[0-9][A-Z]{1,2}|[A-Z][0-9])[0-9][A-Z]{1,4})(?:-[0-9]{1,2})?(?![A-Za-z0-9])')
TEST_CALL = re.compile(r'N0[A-Z]{1,4}')
C_EXT = ('.c', '.h', '.S', '.s', '.cpp', '.hpp')
AMBE_CODE = re.compile(r'\bvambe_\w+|vox_ambe2\w*\.h')
# FRANKEN's bring-your-own AMBE+2 slot (own code, public): its ABI document may carry "AMBE" in its name
SLOT_PUBLIC = frozenset({'docs/AMBE2_BYO_MODULE.md'})
# the owner's private AMBE2RX.MOD (mbelib-neo, kept in a private folder outside every repository) and mbelib
# itself: never published
PRIVATE_VOCODER_PATH = re.compile(r'ambe2rx|mbelib|(?:^|/)mbe[-_]neo', re.I)
MBELIB_CODE = re.compile(r'#\s*include\s*[<"][^>"]*mbelib|\bmbe_(?:process|decode|ecc|demodulate|initMbeParms|moveMbeParms|'
                         r'encode|synthesize|setThreadRngSeed|initProcessResult)\w*\s*\(')
MBELIB_BIN = re.compile(rb'(?i:mbelib)|(?<![A-Za-z0-9_])mbe_[a-z][A-Za-z0-9_]{3,}')
A2RX_MAGIC_LE = b'A2RX'                                 # apps/common/a2rx_abi.h A2RX_MAGIC, as it sits in memory


def a2rx_module(data):
    """True when data is a B-ICAT code module (tools/mkmod_own.py) whose export table starts with the A2RX magic"""
    if len(data) < 64 or data[:4] != b'ICAP' or not int.from_bytes(data[56:60], 'little') & 0x80000000:
        return False
    entry = int.from_bytes(data[24:28], 'little')          # header: magic abi hsz models _ img bss entry ...
    return data[64 + entry:64 + entry + 4] == A2RX_MAGIC_LE


def private_vocoder(path, data):
    """the private-vocoder rule on one file: a list of reasons (empty = passes). Used by this scan and by
    tools/mkrepo_public.py, tools/mkrelease_prj.py and tools/mksite_ic705.py, which refuse on any reason."""
    why = []
    if PRIVATE_VOCODER_PATH.search(path):
        why.append('the private AMBE+2 module or mbelib named in the path')
    if a2rx_module(data):
        why.append('an AMBE2RX module (export table "A2RX")')
    text = None if b'\0' in data[:65536] else data.decode('utf-8', 'replace')
    if text is not None:
        if path.endswith(C_EXT):
            m = MBELIB_CODE.search(text)
            if m:
                why.append('mbelib code: ' + m.group(0).strip()[:40])
    else:
        m = MBELIB_BIN.search(data)
        if m:
            why.append('mbelib symbol in a binary: ' + m.group(0).decode('ascii', 'replace')[:40])
    return why
DIRECTIVE = re.compile(r'\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)')


class Refused(Exception):
    """the scan cannot run (exit 2)"""


class Result:
    def __init__(self):
        self.fails, self.reviews, self.stats = [], [], {}

    def fail(self, where, rule, text=''):
        self.fails.append(f'FAIL {where}: {rule}' + (f': {text}' if text else ''))

    def review(self, where, rule, text=''):
        self.reviews.append(f'REVIEW {where}: {rule}' + (f': {text}' if text else ''))

    @property
    def ok(self):
        return not self.fails


class Rules:
    """the allow-list (dict as in tools/publish_allow.json), the owner's private patterns, third-party paths"""
    def __init__(self, allow, private, third_party=(), deny=()):
        self.allow = {k: dict(allow.get(k, {})) for k in ALLOW_KEYS}
        self.private = list(private)
        self.deny = list(deny)                           # [(regex, label)] of the private deny list
        self.third_party = list(third_party)
        self.calls_ok = set(self.allow['tech']) | set(self.allow['credits']) | set(self.allow['vectors'])

    def is_third_party(self, path):
        return any(fnmatch.fnmatch(path, p) or (p.endswith('/') and path.startswith(p)) for p in self.third_party)

    def known_bad(self, s):
        """already failed by a deny or private rule (so the e-mail / call rules do not print it again)"""
        return (any(rx.search(s) for rx, _ in DENY) or any(rx.search(s) for rx in self.private)
                or any(rx.search(s) for rx, _ in self.deny))


def load_private(path=PRIVATE_FILE):
    """the owner's private list (regex TAB replacement; the first column is used); None if the file is missing"""
    if not os.path.exists(path):
        return None
    return [re.compile(line.split('\t', 1)[0]) for line in open(path, encoding='utf-8').read().splitlines()
            if line.strip() and not line.startswith('#')]


def load_deny(path=DENY_FILE):
    """the private deny list: [(regex, label)] (regex TAB label per line, label optional, case-insensitive; # and
    blank lines skipped); None if the file is missing"""
    if not os.path.exists(path):
        return None
    out = []
    for line in open(path, encoding='utf-8').read().splitlines():
        if line.strip() and not line.startswith('#'):
            pat, _, label = line.partition('\t')
            out.append((re.compile(pat, re.I), label.strip()))
    return out


def load_allow(path=ALLOW_FILE):
    a = json.load(open(path, encoding='utf-8'))
    bad = set(a) - set(ALLOW_KEYS) - {'_note'}
    if bad:
        raise ValueError(f'{path}: unknown keys {sorted(bad)}')
    return a


def third_party_paths(readme):
    """the `path` items of the first column of third_party/README.md's table"""
    out = []
    for line in readme.splitlines():
        if line.startswith('|') and line.count('|') >= 3:
            out += re.findall(r'`([^`]+)`', line.split('|')[1])
    return out


def deny(line, at, rules, res):
    """the deny rules and the owner's private list on one line (also used on paths and binary strings)"""
    for rx, rule in DENY:
        for m in rx.finditer(line):
            res.fail(at, rule, '' if rule in QUIET else m.group(0))
    for i, rx in enumerate(rules.private):
        if rx.search(line):
            res.fail(at, f'private item #{i + 1}')
    for i, (rx, label) in enumerate(rules.deny):
        if rx.search(line):
            res.fail(at, f'{label} (private deny #{i + 1})' if label else f'private deny #{i + 1}')


def scan_text(text, path, rules, res, source='text'):
    """every text rule on one text. source: text (a tracked file), commit (a message), pdf, ocr (read from a picture:
    deny / private hits fail, the rest asks for review), strings (of a binary: deny / private only), sweep (a plain
    folder: no call-sign rule)"""
    soft = res.review if source == 'ocr' else res.fail
    third = rules.is_third_party(path)
    doc = path.lower().endswith(DOC_EXT)
    c_src = source == 'text' and path.endswith(C_EXT)
    calls = source in ('text', 'commit', 'pdf', 'ocr')
    guard = []                                          # preprocessor stack: True = inside #if VOXOWN_AMBE2
    for no, line in enumerate(text.splitlines(), 1):
        at = f'{path}:{no}'
        deny(line, at, rules, res)
        if source == 'strings':
            continue
        if doc:
            for m in DOC_HOST.finditer(line):
                res.fail(at, 'internal host name', m.group(0))
        if c_src:
            d = DIRECTIVE.match(line)
            if d:
                k = d.group(1)
                if k.startswith('if'):
                    guard.append(k == 'if' and re.match(r'\s*VOXOWN_AMBE2\b', d.group(2)) is not None)
                elif k in ('elif', 'else') and guard:
                    guard[-1] = False
                elif k == 'endif' and guard:
                    guard.pop()
            elif not any(guard):
                for m in AMBE_CODE.finditer(line):
                    res.fail(at, 'AMBE code outside #if VOXOWN_AMBE2', m.group(0))
        if third:
            continue
        for m in EMAIL.finditer(line):
            e = m.group(0)
            if e.lower() not in EMAIL_OK and e not in rules.allow['emails'] and not rules.known_bad(e):
                soft(at, 'e-mail address', e)
        for m in IP.finditer(line):
            ip = m.group(0)
            if (all(int(x) <= 255 for x in ip.split('.')) and ip not in IP_OK and not IP_DOC.fullmatch(ip)
                    and ip not in rules.allow['ips'] and not rules.known_bad(ip)):
                soft(at, 'IPv4 address', ip)
        if calls:
            for m in CALL.finditer(line):
                c = m.group(1)
                if TEST_CALL.fullmatch(c) or c in rules.calls_ok or rules.known_bad(c):
                    continue
                if c in rules.allow['owner'] or source == 'ocr':
                    res.review(at, 'call sign (owner check)', c)
                else:
                    res.fail(at, 'call sign not in the allow-list', c)


FORBID_NAME = re.compile(r'\.(?:dat|img|elf|hex|exe|o|out|iq|env)$|flash[^/]*\.bin$|main[^/]*\.bin$|credentials', re.I)
AMBE_NAME = re.compile(r'ambe|_PRIVATE', re.I)
AMBE_BIN = re.compile(rb'(?i)ambe2|vambe_')
ICOM_MAGIC = b'D\x00wU'                                 # Icom's .dat container, then the version ("4.52-E00")
IMAGE_EXT = ('.png', '.jpg', '.jpeg', '.bmp', '.gif')
SKIP_DIRS = {'.git', 'node_modules', '.next', '__pycache__'}


def icom_md5s(*roots):
    """MD5s of Icom's official files and main images (bicat/bind/fwaddr.py): neither may slip in under any name"""
    out = set()
    for r in roots:
        p = os.path.join(r, 'bicat', 'bind', 'fwaddr.py')
        if os.path.exists(p):
            out |= set(re.findall(r"(?:dat|main)_md5='([0-9a-f]{32})'", open(p, encoding='utf-8').read()))
    return frozenset(out)


def as_text(data):
    """the text of a file, or None for a binary (UTF-8, else Latin-1 when 95 % is printable ASCII)"""
    if b'\0' in data[:65536]:
        return None
    try:
        return data.decode('utf-8')
    except UnicodeDecodeError:
        head = data[:65536]
        printable = sum(32 <= b < 127 or b in (9, 10, 13) for b in head)
        return data.decode('latin-1') if printable >= 0.95 * len(head) else None


def strings_of(data, n=6):
    return '\n'.join(m.decode('ascii') for m in re.findall(rb'[\x20-\x7e]{%d,}' % n, data))


def pdf_text(data):
    import fitz                                         # PyMuPDF
    with fitz.open(stream=data, filetype='pdf') as doc:
        return '\n'.join(page.get_text() for page in doc)


def ocr_text(data, suffix):
    exe = shutil.which('tesseract')
    if not exe:
        raise RuntimeError('tesseract not installed')
    with tempfile.NamedTemporaryFile(suffix=suffix) as f:
        f.write(data); f.flush()
        r = subprocess.run([exe, f.name, 'stdout'], capture_output=True, text=True, timeout=180)
    return r.stdout                                     # a picture too small to read gives no text (and no error)


def scan_path(p, rules, res, history=False):
    tag = ' (history)' if history else ''
    if FORBID_NAME.search(p):
        res.fail(p, 'forbidden file type' + tag)
    if AMBE_NAME.search(p) and p not in SLOT_PUBLIC:
        res.fail(p, 'AMBE material (file name)' + tag)
    if PRIVATE_VOCODER_PATH.search(p):
        res.fail(p, 'private vocoder (file name)' + tag)
    deny(p, p, rules, res)


def scan_blob(path, data, rules, res, icom_md5=frozenset(), ocr=True):
    """every rule on one file; returns its kind (text, pdf, image, binary)"""
    scan_path(path, rules, res)
    for why in private_vocoder(path, data):
        if not why.startswith('the private AMBE+2 module or mbelib named'):     # scan_path said that already
            res.fail(path, 'private vocoder', why)
    if len(data) > MAX_FILE:
        res.fail(path, f'file over 2 MiB ({len(data)} bytes)')
    if data[:4] == ICOM_MAGIC:
        res.fail(path, 'Icom firmware container')
    if hashlib.md5(data).hexdigest() in icom_md5:
        res.fail(path, 'Icom firmware image (MD5)')
    low = path.lower()
    text = None if low.endswith('.pdf') else as_text(data)     # a PDF is read by PyMuPDF even when it is plain ASCII
    if text is not None:
        scan_text(text, path, rules, res)
        return 'text'
    if len(data) > MAX_BINARY:
        res.fail(path, f'binary over 1 MiB ({len(data)} bytes)')
    if AMBE_BIN.search(data):
        res.fail(path, 'AMBE symbol in a binary')
    scan_text(strings_of(data), path, rules, res, source='strings')
    if low.endswith('.pdf'):
        try:
            scan_text(pdf_text(data), path, rules, res, source='pdf')
        except ImportError:
            res.fail(path, 'PDF not checked (PyMuPDF missing)')
        return 'pdf'
    if low.endswith(IMAGE_EXT):
        if ocr:
            try:
                scan_text(ocr_text(data, os.path.splitext(low)[1]), path, rules, res, source='ocr')
            except RuntimeError as e:
                res.fail(path, f'picture not OCR-checked ({e})')
        return 'image'
    return 'binary'


def git(repo, *args, data=None):
    r = subprocess.run(['git', '-C', repo, *args], input=data, capture_output=True)
    if r.returncode:
        raise Refused(f'git {" ".join(args)}: {r.stderr.decode(errors="replace").strip()[:200]}')
    return r.stdout


def objects(repo):
    """({blob sha: first path} of every blob reachable from any ref, every path any commit had)"""
    first, paths = {}, set()
    for line in git(repo, 'rev-list', '--objects', '--all').decode().splitlines():
        sha, _, p = line.partition(' ')
        if p:
            first.setdefault(sha, p); paths.add(p)
    if not first:
        return {}, paths
    kinds = git(repo, 'cat-file', '--batch-check=%(objectname) %(objecttype)', data=('\n'.join(first) + '\n').encode())
    blobs = {s for s, t in (ln.split() for ln in kinds.decode().splitlines()) if t == 'blob'}
    return {s: p for s, p in first.items() if s in blobs}, paths


def read_blobs(repo, shas):
    if not shas:
        return
    out = git(repo, 'cat-file', '--batch', data=('\n'.join(shas) + '\n').encode())
    i = 0
    while i < len(out):
        j = out.index(b'\n', i)
        sha, _, size = out[i:j].decode().split()
        n = int(size)
        yield sha, out[j + 1:j + 1 + n]
        i = j + 1 + n + 1


def _gitleaks(args, res, where):
    exe = shutil.which('gitleaks')
    if not exe:
        res.fail(where, 'gitleaks not installed'); return
    r = subprocess.run([exe, *args, '--redact', '--no-banner', '-l', 'error', '--report-format', 'json',
                        '--report-path', '-'], capture_output=True, text=True)
    if r.returncode not in (0, 1):
        res.fail(where, f'gitleaks exit {r.returncode}', r.stderr.strip()[-200:]); return
    try:
        found = json.loads(r.stdout or '[]') or []
    except ValueError:
        res.fail(where, 'gitleaks report unreadable'); return
    for f in found:
        res.fail(f"{where} {f.get('File', '?')}:{f.get('StartLine', '?')}", f"gitleaks {f.get('RuleID', '?')}")
    if r.returncode == 1 and not found:
        res.fail(where, 'gitleaks reported a leak')


def gitleaks_git(repo, res):
    _gitleaks(['git', repo, '--log-opts=--all'], res, 'history')


def gitleaks_dir(path, res, where='tree'):
    _gitleaks(['dir', path], res, where)


def scan_repo(repo, rules, ocr=True, run_gitleaks=True, icom_md5=None):
    if not os.path.isdir(repo) or subprocess.run(['git', '-C', repo, 'rev-parse', '--verify', '-q', 'HEAD'],
                                                 capture_output=True).returncode:
        raise Refused(f'{repo}: not a git repository with a commit')
    res = Result()
    icom = icom_md5s(MAIN, repo) if icom_md5 is None else icom_md5
    try:
        rules.third_party += third_party_paths(git(repo, 'show', 'HEAD:third_party/README.md').decode('utf-8', 'replace'))
    except Refused:
        pass                                            # no third-party files
    for line in git(repo, 'status', '--porcelain', '--untracked-files=all').decode().splitlines():
        res.fail(line[3:], 'not committed (the working tree must be clean)')
    blobs, paths = objects(repo)
    for p in sorted(paths - set(blobs.values())):
        scan_path(p, rules, res, history=True)
    kinds, heads = {}, {}
    for sha, data in read_blobs(repo, list(blobs)):
        heads[sha] = data[:2]
        k = scan_blob(blobs[sha], data, rules, res, icom, ocr)
        kinds[k] = kinds.get(k, 0) + 1
    commits = 0
    for rec in git(repo, 'log', '--all', '--format=%H%x00%an <%ae>%x00%cn <%ce>%x00%B%x01').decode().split('\x01'):
        rec = rec.strip('\n')
        if not rec:
            continue
        h, author, committer, body = rec.split('\x00', 3)
        commits += 1
        if {author, committer} - AUTHORS:
            res.fail(f'commit {h[:12]}', 'author or committer not neutral')
        scan_text(body, f'commit {h[:12]} message', rules, res, source='commit')
    files = total = 0
    for line in git(repo, 'ls-tree', '-r', '-l', '--full-tree', 'HEAD').decode().splitlines():
        meta, p = line.split('\t', 1)
        mode, typ, sha, size = meta.split()
        if typ == 'commit':
            res.fail(p, 'submodule (the public tree has none)'); continue
        files += 1; total += int(size)
        script = heads.get(sha, b'') == b'#!'
        if script and mode != '100755':
            res.fail(p, 'script (#!) not committed 100755')
        if mode == '100755' and not script:
            res.fail(p, 'executable mode without #!')
    if total > MAX_TREE:
        res.fail('HEAD', f'tree over 60 MiB ({total} bytes)')
    if run_gitleaks:
        gitleaks_git(repo, res)
        with tempfile.TemporaryDirectory() as t:
            tarfile.open(fileobj=io.BytesIO(git(repo, 'archive', '--format=tar', 'HEAD'))).extractall(t, filter='data')
            gitleaks_dir(t, res, 'HEAD tree')
    else:
        res.review('gitleaks', 'not run (--no-gitleaks)')
    if not ocr and kinds.get('image'):
        res.review('pictures', f"{kinds['image']} not OCR-checked (--no-ocr)")
    res.stats.update(blobs=len(blobs), commits=commits, files=files, bytes=total, **kinds)
    return res


def sweep(dirs, rules):
    """plain folders: paths, text rules without calls, printable strings of binaries"""
    res = Result(); n = 0
    for d in dirs:
        for root, ds, fs in os.walk(d):
            ds[:] = sorted(x for x in ds if x not in SKIP_DIRS)
            for f in sorted(fs):
                p = os.path.join(root, f)
                if os.path.islink(p):
                    continue
                rp = os.path.relpath(p, d); data = open(p, 'rb').read(); n += 1
                deny(rp, rp, rules, res)
                for why in private_vocoder(rp, data):
                    res.fail(rp, 'private vocoder', why)
                t = as_text(data)
                if t is None:
                    scan_text(strings_of(data), rp, rules, res, source='strings')
                else:
                    scan_text(t, rp, rules, res, source='sweep')
    res.stats['files'] = n
    return res


def main(argv=None):
    ap = argparse.ArgumentParser(description='pre-publication scan (see the module text)')
    ap.add_argument('repo', nargs='?')
    ap.add_argument('--sweep', nargs='+', metavar='DIR')
    ap.add_argument('--allow', default=ALLOW_FILE)
    ap.add_argument('--private', default=PRIVATE_FILE)
    ap.add_argument('--deny', default=DENY_FILE)
    ap.add_argument('--require-deny', action='store_true',
                    help="refuse without the private deny list or the owner's private list (our pipeline)")
    ap.add_argument('--report')
    ap.add_argument('--no-ocr', action='store_true')
    ap.add_argument('--no-gitleaks', action='store_true')
    a = ap.parse_args(argv)
    private = load_private(a.private)
    if private is None:
        if a.require_deny:
            print(f"publish_scan: refused: {a.private} missing (the owner's private list)"); return 2
        print(f"publish_scan: the owner's private list not found ({a.private}): its rules skipped"); private = []
    deny = load_deny(a.deny)
    if deny is None:
        if a.require_deny:
            print(f'publish_scan: refused: {a.deny} missing (the private deny list)'); return 2
        print(f'publish_scan: private deny list not found ({a.deny}): generic rules only'); deny = []
    rules = Rules(load_allow(a.allow), private, deny=deny)
    try:
        if a.sweep:
            res = sweep(a.sweep, rules)
        elif a.repo:
            res = scan_repo(a.repo, rules, ocr=not a.no_ocr, run_gitleaks=not a.no_gitleaks)
        else:
            ap.error('give REPO or --sweep DIR ...')
    except Refused as e:
        print(f'publish_scan: refused: {e}'); return 2
    fails, reviews = list(dict.fromkeys(res.fails)), list(dict.fromkeys(res.reviews))
    stats = ', '.join(f'{k} {v}' for k, v in sorted(res.stats.items()))
    summary = (f'publish_scan: clean ({stats}; {len(reviews)} to review)' if res.ok
               else f'publish_scan: {len(fails)} problems ({stats}; {len(reviews)} to review)')
    for line in fails + reviews + [summary]:
        print(line)
    if a.report:
        with open(a.report, 'w', encoding='utf-8') as f:
            f.write('\n'.join(fails + reviews + [summary]) + '\n')
    return 0 if res.ok else 1


if __name__ == '__main__':
    sys.exit(main())
