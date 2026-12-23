#!/bin/sh
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Host tests that need no Icom firmware. With BICATPATCH_DAT=/path/705E140.dat more checks run on your own file.
#   sh test.sh
cd "$(dirname "$0")"
mkdir -p build
rc=0
t() {
  echo "== $*"
  if "$@" > build/test.log 2>&1; then tail -1 build/test.log; else tail -20 build/test.log; echo "FAILED: $*"; rc=1; fi
}
t python3 tests/bicatpatch/test_bicatpatch.py
t python3 tests/cfgschema/test_schema.py
t python3 tests/cfgschema/test_cfgwrite.py
t python3 tests/cfgschema/test_cardtools.py
t python3 tests/installer/test_installer_js.py
t python3 tests/installer/test_bootcheck.py
t python3 tests/bootkey/test_bootkey.py
if [ -f installer/site/components/ic705/wizard/cfgwrite.ts ]; then t python3 tests/cfgschema/test_twin.py
else echo "== SKIP tests/cfgschema/test_twin.py (no installer/site)"; fi
t sh apps/beast/test/run.sh
t sh apps/cwdx/test/run.sh
if [ $rc -eq 0 ]; then echo "test.sh: ALL PASSED"; else echo "test.sh: FAILED"; fi
exit $rc
