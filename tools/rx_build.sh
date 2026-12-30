#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# The A2DP sink build (docs/BT_SBC_LIFT.md): SBC only, 44.1 kHz only, decode on CPU0. base/ is never edited and
# tools/build.py is not patched. This exports base/ at its pin (and its bsp submodule) into build/rx/base, applies
# platform/[0-9]*.patch, drops in the lifted receiver (platform/receiver/), and builds a receiver copy of app/
# (build/rx/app: APP_BT_RECEIVER in app.h, fm1.toml bt_audio, sbc_dec as o2 units with -fwrapv) with the export's
# build.py. The committed app/ stays receiver-off, so ./build.sh and ./tests/run_tests.sh are unchanged.
#   tools/rx_build.sh [build.py flags]     e.g. --host, or nothing for the device image
#   tools/rx_build.sh --export-only        stop after the export (for patch work: diff against base/)
#   RX_SPK_USB=1 tools/rx_build.sh         a dev image: the USB recording left SPEAKER EQ (BASS+), right dry, headphones in or not,
#                                          to record and measure it (app.h APP_SPK_USB_TEST); never for a release
#   RX_SPEECH_HDR=FILE tools/rx_build.sh   embed FILE's speech callouts (a local, untracked bake; the CC 43 audition
#                                          only with RX_SPEECH_AUDITION=1, for QA images)
set -eu
cd "$(dirname "$0")/.."
PIN=0dfcbf5
rx=build/rx
[ "$(git -C base rev-parse --short=7 HEAD)" = "$PIN" ] || { echo "rx: base/ is not at $PIN"; exit 1; }
git -C base diff --quiet HEAD -- || { echo "rx: base/ has local edits (never edit base/: platform/*.patch)"; exit 1; }
rm -rf "$rx/base" && mkdir -p "$rx/base/bsp"
git -C base archive "$PIN" | tar -x -C "$rx/base"
git -C base/bsp archive "$(git -C base rev-parse "$PIN:bsp")" | tar -x -C "$rx/base/bsp"
for p in platform/[0-9]*.patch; do         # (patch, not git apply: the export sits inside DUB CLASH's work tree)
    patch -s -p1 -N --no-backup-if-mismatch -d "$rx/base" <"$p" || { echo "rx: $p does not apply at $PIN"; exit 1; }
done
cp -R "$rx/base/tests/bt/ref/sbc_dec" "$rx/base/bt/br/sbc_dec"   # AOSP SBC decoder (Apache-2.0) + 0003's two hunks
for f in platform/receiver/bt_receiver*.[ch]; do
    case "$f" in */bt_receiver_device.c) cp "$f" "$rx/base/device/" ;; *) cp "$f" "$rx/base/bt/br/" ;; esac
done
[ "${1:-}" = "--export-only" ] && { echo "rx: exported to $rx/base"; exit 0; }
rm -rf "$rx/app" && mkdir -p "$rx/app"
(cd app && tar -c --exclude ./build .) | tar -x -C "$rx/app"
if [ -n "${RX_SPEECH_HDR:-}" ]; then           # baked callouts (.staging/speech/encode.py's callouts.h) for this image only:
    cp "$RX_SPEECH_HDR" "$rx/app/engine/speech_local.h"   # its copy of speech_cfg.h turns them (and the CC 43 audition,
    a=${RX_SPEECH_AUDITION:-0}                            # RX_SPEECH_AUDITION=1: on, for QA) on; the committed app/ says nothing
    "${PYTHON:-python3}" - "$rx/app/engine/speech_cfg.h" "$a" <<'EOF'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text()
hdr, aud = '/* #define SC_SPEECH_HDR "speech_local.h" */', '/* #define SC_SPEECH_AUDITION 1 */'
assert s.count(hdr) == 1 and s.count(aud) == 1, "speech_cfg.h: a switch line is missing"
s = s.replace(hdr, hdr[3:-3])
if sys.argv[2] == "1": s = s.replace(aud, aud[3:-3])
p.write_text(s)
EOF
    echo "rx: callouts from $RX_SPEECH_HDR (audition CC 43: ${a})"
fi
if [ "${RX_MON:-0}" = "1" ]; then               # dev: the load monitor (app.h's switch line, this copy only; app.c APP_MON)
    "${PYTHON:-python3}" - "$rx/app/app.h" <<'EOF'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text(); on = "#define APP_MON"
assert s.count("/* " + on + " */") == 1, "app.h: the APP_MON switch line is missing"
p.write_text(s.replace("/* " + on + " */", on))
EOF
    echo "rx: DEV IMAGE: load monitor on USB MIDI ch 16 (RX_MON=1)"
fi
if [ "${RX_SPK_USB:-0}" = "1" ]; then           # dev: SPEAKER EQ on the USB recording (app.h's switch line, this copy only)
    "${PYTHON:-python3}" - "$rx/app/app.h" <<'EOF'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text(); on = "#define APP_SPK_USB_TEST"
assert s.count("/* " + on + " */") == 1, "app.h: the APP_SPK_USB_TEST switch line is missing"
p.write_text(s.replace("/* " + on + " */", on))
EOF
    echo "rx: DEV IMAGE: SPEAKER EQ on the USB recording (RX_SPK_USB=1)"
fi
if [ "${RX_RESET:-0}" = "1" ]; then             # one-shot: the boot resets the settings and the unlocks (install the normal image after)
    "${PYTHON:-python3}" - "$rx/app/app.h" <<'EOF'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text(); on = "#define APP_RESET"
assert s.count("/* " + on + " */") == 1, "app.h: the APP_RESET switch line is missing"
p.write_text(s.replace("/* " + on + " */", on))
EOF
    echo "rx: RESET IMAGE: the settings and the NPCs beaten reset at every boot (RX_RESET=1): install the normal image after"
fi
if [ "${RX_RELOCK:-0}" = "1" ]; then            # test: every boot forgets the NPCs beaten (app.h's switch line, this copy only)
    "${PYTHON:-python3}" - "$rx/app/app.h" <<'EOF'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text(); on = "#define APP_RELOCK"
assert s.count("/* " + on + " */") == 1, "app.h: the APP_RELOCK switch line is missing"
p.write_text(s.replace("/* " + on + " */", on))
EOF
    echo "rx: TEST IMAGE: the NPCs beaten forgotten at every boot (RX_RELOCK=1)"
fi
"${PYTHON:-python3}" - "$rx/app" <<'EOF'
import pathlib, re, sys
app = pathlib.Path(sys.argv[1])
h = app / "app.h"; s = h.read_text()
on = "#define APP_BT_RECEIVER"
assert s.count("/* " + on + " */") == 1, "app.h: the APP_BT_RECEIVER switch line is missing"
h.write_text(s.replace("/* " + on + " */", on))
t = app / "fm1.toml"; s = t.read_text()
s, n = re.subn(r'^o2 = \[', 'o2 = ["../base/bt/br/sbc_dec/*.c", ', s, count=1, flags=re.M); assert n == 1, "fm1.toml: o2"
assert not re.search(r'^bt_audio\s*=', s, re.M), "fm1.toml: bt_audio already set"
if re.search(r'^o2_cflags\s*=\s*\[', s, re.M):   # the app's own (engine/hot.h SC_RAM_HOT): -fwrapv joins them
    s, n = re.subn(r'^o2_cflags\s*=\s*\[', 'o2_cflags = ["-fwrapv", ', s, count=1, flags=re.M); assert n == 1
    s = s.replace('\nble_stack = "own"', '\nble_stack = "own"\nbt_audio = true                # rx_build.sh: the A2DP sink', 1)
else:
    s = s.replace('\nble_stack = "own"', '\nble_stack = "own"\nbt_audio = true                # rx_build.sh: the A2DP sink\n'
                  'o2_cflags = ["-fwrapv"]       # rx_build.sh: sbc_dec relies on wrapping arithmetic', 1)
assert "bt_audio = true" in s, "fm1.toml: ble_stack line"
s, n = re.subn(r'^(credits = ".*)"', r'\1 A2DP sink: FM-1 Audio Router by MAX RAVE (MPL-2.0); SBC decoder: Open Interface / AOSP (Apache-2.0)."',
              s, count=1, flags=re.M); assert n == 1, "fm1.toml: credits"
t.write_text(s)
EOF
exec "${PYTHON:-python3}" "$rx/base/tools/build.py" "$rx/app" "$@"
