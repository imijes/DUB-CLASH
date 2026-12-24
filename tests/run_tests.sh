#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# DUB CLASH's tests: build the host simulator, then run the app's scripted checks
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
# loop hygiene: the fixture's skank loop has a 7968-LSB seam: warned (bytes unchanged above), strict fails, a
# seam fade fixes it without touching the non-loop kick (header + kick data: the first 136 bytes)
"${PYTHON:-python3}" tools/bake_riddims.py "$fx" --check 2>&1 >/dev/null | grep -q "loop SKANK: seam step 7968"
if "${PYTHON:-python3}" tools/bake_riddims.py "$fx" --check --strict-seams 2>/dev/null; then
    echo "FAIL bake_riddims accepted a clicking loop seam with --strict-seams"; exit 1
fi
"${PYTHON:-python3}" tools/bake_riddims.py "$fx" --out "$bk/fade" --seam-fade 16 --strict-seams >/dev/null
cmp -s -n 136 "$bk/riddims.bin" "$bk/fade/riddims.bin"
if cmp -s "$bk/riddims.bin" "$bk/fade/riddims.bin"; then echo "FAIL bake_riddims --seam-fade changed nothing"; exit 1; fi
echo "ok   bake_riddims loop seams: warned, strict fails, fade fixes, non-loops untouched"
# 8-bit storage: an 8-bit WAV (and a 16-bit one, "bits": 8) bake to one byte a frame, flag bit1 (PCM8), exact
"${PYTHON:-python3}" - "$bk/pcm8" <<'PY'
import json, pathlib, struct, sys, wave
d = pathlib.Path(sys.argv[1]); d.mkdir(parents=True, exist_ok=True)
w = wave.open(str(d / "u8.wav"), "wb"); w.setnchannels(1); w.setsampwidth(1); w.setframerate(16000)
w.writeframes(bytes([128, 255, 0, 64, 192])); w.close()
w = wave.open(str(d / "s16.wav"), "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
w.writeframes(struct.pack("<3h", 32767, -32768, 127)); w.close()
(d / "manifest.json").write_text(json.dumps({"samples": [{"file": "u8.wav", "name": "U8", "bits": 8},
                                                         {"file": "s16.wav", "name": "S16", "bits": 8}]}))
PY
"${PYTHON:-python3}" tools/bake_riddims.py "$bk/pcm8" --out "$bk/pcm8/out" >/dev/null
"${PYTHON:-python3}" - "$bk/pcm8/out/riddims.bin" <<'PY'
import struct, sys
b = open(sys.argv[1], "rb").read()
e = [struct.unpack_from("<IIHH", b, 12 + 12 * i) for i in range(2)]
assert [x[1:] for x in e] == [(5, 16000, 2), (3, 16000, 2)], e
assert struct.unpack_from("<5b", b, e[0][0]) == (0, 127, -128, -64, 64)
assert struct.unpack_from("<3b", b, e[1][0]) == (127, -128, 0) and e[1][0] == e[0][0] + 8 and len(b) == e[1][0] + 4
PY
if printf '{"samples": [{"file": "u8.wav", "bits": 12}]}' > "$bk/pcm8/manifest.json" \
   && "${PYTHON:-python3}" tools/bake_riddims.py "$bk/pcm8" --check 2>/dev/null; then
    echo "FAIL bake_riddims accepted bits 12"; exit 1
fi
echo "ok   bake_riddims 8-bit: a byte a frame, flagged PCM8, exact; bits 12 refused"
./build.sh --host
host=app/build/host/dubclash_host
"${PYTHON:-python3}" - <<'PY'   # usbroute.txt's tone: 1 kHz at -12 dBFS, stereo 16-bit 44.1 kHz, 8 s
import math, struct, wave
w = wave.open("app/build/host/usbtone.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b"".join(struct.pack("<hh", v, v) for v in (round(8231 * math.sin(2 * math.pi * 1000 * i / 44100)) for i in range(352800))))
w.close()
PY
for t in app/tests/basic.txt app/tests/companion.txt app/tests/clash.txt app/tests/clashmode.txt app/tests/btin.txt app/tests/preamp.txt app/tests/usbroute.txt app/tests/stage.txt app/tests/attack.txt app/tests/combo.txt app/tests/home.txt app/tests/bpmui.txt app/tests/gesture.txt app/tests/clashgest.txt app/tests/presets.txt app/tests/backup.txt; do
    echo "== $t"
    "$host" "$t" app/build/host
done
"${PYTHON:-python3}" tests/companion_bank_test.py
echo "== tests/dubplate_test.mjs: the dub-plate press (app/web/dubplate/), then its frames into the FM-1 (app/build/host/plate.txt)"
node tests/dubplate_test.mjs
"$host" app/build/host/plate.txt app/build/host
echo "== render path: btin + asrc + clocksrc + crate call nothing outside the engine (no heap, logging, waits, locks or store writes)"
mkdir -p app/build/host
for f in asrc btin clocksrc crate; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
ext=$(nm -u app/build/host/rp_asrc.o app/build/host/rp_btin.o app/build/host/rp_clocksrc.o app/build/host/rp_crate.o | grep -v ':$' | sed 's/^ *U //; s/^_//' | grep -v '^sc_asrc_\|^sc_clock_\|^sc_bank_get$' | grep -v '^$' || true)
if [ -n "$ext" ]; then echo "FAIL render path calls out: $ext"; exit 1; fi
echo "ok   render path: no external calls"
echo "== the audio BPM (bpm.c: CPU0 feed + CPU2 worker) and the clock pick (clkauto.c) call nothing outside the engine (bar zeroing and clocksrc), 32-bit only"
for f in bpm clkauto; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -Wall -Wextra -Werror -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
ext=$(nm -u app/build/host/rp_bpm.o app/build/host/rp_clkauto.o | grep -v ':$' | sed 's/^ *U //; s/^_//' | grep -vE '^(memset|bzero|sc_clocksrc_set|sc_clocksrc_tempo)?$' || true)
if [ -n "$ext" ]; then echo "FAIL bpm calls out: $ext"; exit 1; fi
if grep -nE 'int64_t|uint64_t|long long|double|float|malloc|printf|mutex|_lock' app/engine/bpm.c app/engine/bpm.h app/engine/clkauto.c app/engine/clkauto.h; then
    echo "FAIL a 64-bit / float type, heap, lock or log in bpm"; exit 1
fi
echo "ok   bpm + clkauto: no external calls, 32-bit integer only"
echo "== HOME gestures (gesture.c: main loop only) call nothing outside the engine but memset / memmove, 32-bit only"
"${CC:-cc}" -std=c11 -O2 -fno-stack-protector -Wall -Wextra -Werror -Ibase/include -c app/engine/gesture.c -o app/build/host/rp_gesture.o
ext=$(nm -u app/build/host/rp_gesture.o | sed 's/^ *U //; s/^_//' | grep -vE '^(memset|memmove|bzero)?$' || true)
if [ -n "$ext" ]; then echo "FAIL gesture calls out: $ext"; exit 1; fi
if grep -nE 'int64_t|uint64_t|long long|double|float|malloc|printf|mutex|_lock' app/engine/gesture.c app/engine/gesture.h; then
    echo "FAIL a 64-bit / float type, heap, lock or log in gesture"; exit 1
fi
echo "ok   gesture: no external calls, 32-bit integer only"
echo "== render path: preamp + voice_bus call nothing outside the engine; preamp, voice_bus and fx.h hold no 64-bit type"
for f in preamp voice_bus; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
ext=$(nm -u app/build/host/rp_preamp.o app/build/host/rp_voice_bus.o | grep -v ':$' | sed 's/^ *U //; s/^_//' | grep -v '^$' || true)
if [ -n "$ext" ]; then echo "FAIL preamp/bus render path calls out: $ext"; exit 1; fi
if grep -nE 'int64_t|uint64_t|long long|double|float' app/engine/preamp.c app/engine/preamp.h app/engine/voice_bus.c app/engine/fx.h; then
    echo "FAIL a 64-bit or floating type in the preamp / bus / fx.h hot path"; exit 1
fi
echo "ok   preamp + bus: no external calls, 32-bit only"
echo "== render path: the Space Echo, the reverb, sweep, phaser and usbroute call nothing outside the engine (bar the compiler's zeroing)"
for f in echo reverb tank; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -Wall -Wextra -Wdouble-promotion -Werror -Ibase/include -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
for f in sweep phaser usbroute fx_tab; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
for f in echo reverb tank sweep phaser usbroute; do
    ext=$(nm -u "app/build/host/rp_$f.o" | grep -v ':$' | sed 's/^ *U //; s/^_//' | grep -vE '^(sc_delay_init|sc_tanh_tab|sc_hb_tab|sc_tank_[a-z]+|sc_bq_set|sc_sbp_set|memset|bzero)?$' || true)
    if [ -n "$ext" ]; then echo "FAIL $f render path calls out: $ext"; exit 1; fi
done
if grep -nE 'int64_t|uint64_t|long long|double|float' app/engine/sweep.c app/engine/sweep.h app/engine/phaser.c app/engine/phaser.h \
        app/engine/usbroute.c app/engine/usbroute.h app/engine/hot.h \
        app/engine/hb.h app/engine/fx_tab.c app/engine/delay.c app/engine/delay.h; then
    echo "FAIL a 64-bit or floating type in the sweep / phaser / usbroute hot path"; exit 1
fi
# the float FX (ported from Bass Something 2): single precision only, f-suffixed literals; no heap, locks or logging
fl="app/engine/echo.c app/engine/echo.h app/engine/reverb.c app/engine/reverb.h app/engine/tank.c app/engine/tank.h app/engine/fmath.h"
if grep -nE 'int64_t|uint64_t|long long|double|malloc|calloc|realloc|(^|[^a-z_])(free|printf|puts|sem_[a-z]+) *\(|mutex|_lock' $fl; then
    echo "FAIL a 64-bit / double type, heap, lock or log in the float FX"; exit 1
fi
if sed 's://.*$::' $fl | grep -nE '[0-9]\.[0-9]*([eE][-+]?[0-9]+)?([^0-9eEfF.]|$)'; then
    echo "FAIL an unsuffixed (double) literal in the float FX"; exit 1
fi
tab=$(nm app/build/host/rp_fx_tab.o | grep -cE ' [RS] _*sc_(tanh|hb)_tab$' || true)
if [ "$tab" != 2 ]; then echo "FAIL sc_tanh_tab / sc_hb_tab are not read-only data"; exit 1; fi
rl=$(nm app/build/host/rp_reverb.o | grep -E ' [a-zA-Z] _*RV_RL$' | awk '{print $2}')
case "$rl" in r|R|s|S) ;; *) echo "FAIL the reverb's RV_RL table is not read-only data ($rl)"; exit 1;; esac
echo "ok   echo + reverb: no external calls, single float only (f literals), tables in flash (read-only)"
echo "== app/tests/test_speech.c (speech.c: the LPC callout voice, 32-bit only, no heap / logging / locks)"
mkdir -p app/build/host
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Wdouble-promotion -Werror -Ibase/include -o app/build/host/test_speech \
    app/tests/test_speech.c app/engine/speech.c
app/build/host/test_speech
if grep -nE 'int64_t|uint64_t|long long|double|float|malloc|printf|mutex|_lock' app/engine/speech.c app/engine/speech.h; then
    echo "FAIL speech.c: 64-bit, float, heap, logging or a lock"; exit 1
fi
echo "== app/tests/test_engine.c"
# (SC_SPEECH_TEST: test_callouts binds hand-made callouts; SC_SPEECH_AUDITION: the QA CC, as an rx image's)
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -I"$bk" -Ibase/include -o app/build/host/test_engine \
    -DSC_SPEECH_TEST -DSC_SPEECH_AUDITION=1 \
    app/tests/test_engine.c app/engine/*.c app/midi/*.c -lm
app/build/host/test_engine "$bk/riddims.bin"
echo "== the A2DP sink build (tools/rx_build.sh: base export + platform/*.patch + platform/receiver, receiver host sim)"
tools/rx_build.sh --host >/dev/null
for t in app/tests/basic.txt app/tests/btin.txt app/tests/btrx.txt; do
    echo "== rx $t"
    build/rx/app/build/host/dubclash_host "$t" build/rx/app/build/host
done
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Ibuild/rx/base/bt/br -o build/rx/test_rx_profile \
    app/tests/test_rx_profile.c
build/rx/test_rx_profile
