#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Soundclash's tests: build the host simulator, then run the app's scripted checks
# (as base/template/README.md shows). Called by .github/workflows/release.yml.
set -eu
cd "$(dirname "$0")/.."
./build.sh --host
host=$(ls app/build/host/*_host | head -1)
for t in app/tests/basic.txt app/tests/companion.txt; do
    echo "== $t"
    "$host" "$t" app/build/host
done
