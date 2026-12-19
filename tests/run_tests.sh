#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Soundclash's tests: build the host simulator, then run the app's scripted checks
# (as base/template/README.md shows). Called by .github/workflows/release.yml.
set -eu
cd "$(dirname "$0")/.."
"${PYTHON:-python3}" tools/check_identity.py      # FM-1_24 + version (tools/check_identity.py)
"${PYTHON:-python3}" tools/bake_riddims.py --check   # baker contract and cap (budgets.h)
fx=tests/fixtures/riddims; bk=app/build/riddims        # baker v1: fixture bakes to golden bytes, overflow fails
"${PYTHON:-python3}" tools/bake_riddims.py "$fx" --out "$bk"
(cd "$bk" && shasum -a 256 -c "$OLDPWD/$fx/expected.sha256")
if "${PYTHON:-python3}" tools/bake_riddims.py "$fx" --check --max-bytes 64 2>/dev/null; then
    echo "FAIL bake_riddims accepted an over-cap bank"; exit 1
fi
echo "ok   bake_riddims rejects an over-cap bank"
./build.sh --host
host=app/build/host/soundclash_host
for t in app/tests/basic.txt app/tests/companion.txt; do
    echo "== $t"
    "$host" "$t" app/build/host
done
echo "== app/tests/test_engine.c"
mkdir -p app/build/host
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I"$bk" -o app/build/host/test_engine \
    app/tests/test_engine.c app/engine/*.c app/midi/*.c
app/build/host/test_engine "$bk/riddims.bin"
