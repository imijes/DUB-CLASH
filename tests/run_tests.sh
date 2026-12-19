#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Soundclash's tests: build the host simulator, then run the app's scripted checks
# (as base/template/README.md shows). Called by .github/workflows/release.yml.
set -eu
cd "$(dirname "$0")/.."
"${PYTHON:-python3}" tools/check_identity.py      # FM-1_24 + version (tools/check_identity.py)
./build.sh --host
host=app/build/host/soundclash_host
for t in app/tests/basic.txt app/tests/companion.txt; do
    echo "== $t"
    "$host" "$t" app/build/host
done
