#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""Test of the drift test: changes every default, range, length and choice list of tools/cfgschema.py, one at a time,
and runs tests/cfgschema/test_schema.py on each change. A change no test fails on is a schema value nobody compares
with the C (add a check that reads it from the C, or a SCHEMA_ONLY row with the reason the C does not state it).

    python3 tests/cfgschema/sweep_schema.py         (about a minute; exit 1 if a change is not caught)
"""
import contextlib, io, os, sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path[:0] = [os.path.join(REPO, 'tools'), os.path.join(REPO, 'tests', 'cfgschema')]
import cfgschema as S, test_schema as T                    # noqa: E402

if __name__ == '__main__':
    miss = n = 0
    for f, d in S.FILES.items():
        for k in d['keys']:
            muts = [('default', 'zz' if k['default'] != 'zz' else 'yy')]
            if k['type'] in ('int', 'digits') and k['max'] is not None: muts += [('max', k['max'] + 1), ('min', k['min'] - 1)]
            if k['maxlen']: muts.append(('maxlen', k['maxlen'] + 1))
            if k['type'] == 'choice': muts.append(('choices', k['choices'] + [['zz', 'zz']]))
            for fld, v in muts:
                old, k[fld] = k[fld], v
                with contextlib.redirect_stdout(io.StringIO()): r = T.run([])
                k[fld] = old; n += 1
                if r == 0: miss += 1; print(f'not caught: {f} {k["key"]} {fld} {old!r} -> {v!r}')
    print(f'sweep_schema.py: {n} changes, ' + (f'{miss} NOT CAUGHT' if miss else 'every one caught'))
    sys.exit(1 if miss else 0)
