#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Soundclash's build: fm1-base's tools/build.py on app/. Flags pass through
# (--host, --web, --rfm1, --release X.Y, --no-ble). Set PYTHON for a Pillow with raqm.
set -eu
cd "$(dirname "$0")"
exec "${PYTHON:-python3}" base/tools/build.py app "$@"
