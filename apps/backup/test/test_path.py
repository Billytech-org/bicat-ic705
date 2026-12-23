#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Host test of the runtime's BACKUP path rule (bicat/runtime/backup.c rt_backup_path, API 29): the function is cut
out of the source unchanged and compiled with gcc. Exit 0 = every case as expected."""
import os, re, subprocess, sys, tempfile
from pathlib import Path
src = (Path(__file__).resolve().parents[3] / 'bicat/runtime/backup.c').read_text()
fn = re.search(r'int rt_backup_path\(const char \*name, char \*path\)\n\{.*?\n\}\n', src, re.S).group(0)
cases = [  # name, expected path or error
    ('BACKUP\\INDEX.TXT', 'C:\\IC-705\\BACKUP\\INDEX.TXT'),
    ('backup/20261206_A1B2/FLASH.BIN', 'C:\\IC-705\\BACKUP\\20261206_A1B2\\FLASH.BIN'),
    ('BACKUP\\20261206_A1B2_9\\MANIFEST.TXT', 'C:\\IC-705\\BACKUP\\20261206_A1B2_9\\MANIFEST.TXT'),
    ('FT8.APP', 0), ('LOGS\\X.TXT', 0), ('BACKUPX\\A', 0), ('BACK', 0), ('', 0),
    ('BACKUP\\', -4), ('BACKUP\\A\\B\\C.TXT', -4), ('BACKUP\\\\A', -4), ('BACKUP\\A\\', -4),
    ('BACKUP\\1234567890123456', -4), ('BACKUP\\C:X', -4), ('BACKUP\\*.*', -4),
    ('BACKUP\\123456789012345\\MANIFEST.TXT', 'C:\\IC-705\\BACKUP\\123456789012345\\MANIFEST.TXT'),
]
c = '#include <stdio.h>\n#include <string.h>\n#define ICAP_E_NAME (-4)\n' + fn + r'''
int main(int argc, char **argv) { char p[64]; memset(p, 'Z', sizeof p); int r = rt_backup_path(argv[1], p);
  if (r > 0) { if ((int)strlen(p) != r || p[47 + 1] != 'Z') return 99; printf("%s\n", p); } else printf("%d\n", r); return 0; }
'''
d = tempfile.mkdtemp(); open(f'{d}/t.c', 'w').write(c)
subprocess.run(['gcc', '-Wall', '-O1', '-o', f'{d}/t', f'{d}/t.c'], check=True)
bad = 0
for name, want in cases:
    r = subprocess.run([f'{d}/t', name], capture_output=True, text=True)
    got = r.stdout.strip()
    exp = want if isinstance(want, str) else str(want)
    if r.returncode or got != exp:
        bad += 1; print(f'FAIL {name!r}: got {got!r} rc {r.returncode}, want {exp!r}')
print(f'{len(cases)} cases, {bad} failures'); sys.exit(1 if bad else 0)
