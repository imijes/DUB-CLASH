#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# DUB CLASH's tests: build the host simulator, then run the app's scripted checks
# (as base/template/README.md shows). Called by .github/workflows/release.yml.
set -eu
cd "$(dirname "$0")/.."
"${PYTHON:-python3}" tools/check_identity.py      # FM-1_24 + version (tools/check_identity.py)
./build.sh --host
host=app/build/host/dubclash_host
"${PYTHON:-python3}" - <<'PY'   # usbroute.txt's tone: 1 kHz at -12 dBFS, stereo 16-bit 44.1 kHz, 16 s
import math, struct, wave
w = wave.open("app/build/host/usbtone.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b"".join(struct.pack("<hh", v, v) for v in (round(8231 * math.sin(2 * math.pi * 1000 * i / 44100)) for i in range(705600))))
w.close()
w = wave.open("app/build/host/usbbass.wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)   # satta.txt's bass: A2 / E2 a second each (R+5ths), 24 s
fr = []; ph = 0.0
for i in range(1058400):
    f = 110.0 if (i // 44100) % 2 == 0 else 82.407; ph += 2 * math.pi * f / 44100; v = round(8231 * (math.sin(ph) + 0.3 * math.sin(2 * ph)))
    fr.append(struct.pack("<hh", v, v))
w.writeframes(b"".join(fr)); w.close()
PY
for t in app/tests/basic.txt app/tests/companion.txt app/tests/clash.txt app/tests/clashmode.txt app/tests/btin.txt app/tests/preamp.txt app/tests/usbroute.txt app/tests/usbrec.txt app/tests/stage.txt app/tests/attack.txt app/tests/combo.txt app/tests/home.txt app/tests/bpmui.txt app/tests/gesture.txt app/tests/gestcool.txt app/tests/clashgest.txt app/tests/presets.txt app/tests/backup.txt app/tests/bootgest.txt app/tests/tips.txt app/tests/intro.txt app/tests/clashcap.txt app/tests/effects.txt app/tests/siren.txt app/tests/melodica.txt app/tests/clashbg.txt app/tests/approach.txt app/tests/lineup.txt app/tests/slide.txt app/tests/slam.txt app/tests/tubby.txt app/tests/smoke.txt app/tests/final1.txt app/tests/final2.txt app/tests/final3.txt app/tests/venuespot.txt app/tests/arp.txt app/tests/npcatk.txt app/tests/npcatk2.txt app/tests/npchit.txt app/tests/npcfreeze.txt app/tests/camrule.txt app/tests/camcool.txt app/tests/vsturn.txt app/tests/callmute.txt app/tests/satta.txt app/tests/map.txt app/tests/melguide.txt app/tests/btnleds.txt app/tests/dubvis.txt app/tests/energy.txt app/tests/homeguide.txt app/tests/storequiet.txt app/tests/militant.txt app/tests/mega.txt app/tests/unlocks.txt; do
    echo "== $t"
    "$host" "$t" app/build/host
done
echo "== render path: btin + asrc + clocksrc call nothing outside the engine (no heap, logging, waits, locks or store writes)"
mkdir -p app/build/host
for f in asrc btin clocksrc; do "${CC:-cc}" -std=c11 -O2 -fno-stack-protector -c "app/engine/$f.c" -o "app/build/host/rp_$f.o"; done
ext=$(nm -u app/build/host/rp_asrc.o app/build/host/rp_btin.o app/build/host/rp_clocksrc.o | grep -v ':$' | sed 's/^ *U //; s/^_//' | grep -v '^sc_asrc_\|^sc_clock_' | grep -v '^$' || true)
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
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Ibase/include -o app/build/host/test_engine \
    -DSC_SPEECH_TEST -DSC_SPEECH_AUDITION=1 \
    app/tests/test_engine.c app/engine/*.c app/midi/*.c -lm
app/build/host/test_engine
echo "== app/tests/test_art_fx.c (the zoomed stage's effects pass, pixel for pixel)"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Iapp/ui -Iapp -Ibase/include \
    -o app/build/host/test_art_fx app/tests/test_art_fx.c
app/build/host/test_art_fx
echo "== app/tests/test_inflate.c (every art stream, byte for byte as the bit-at-a-time decoder, CRCs)"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Iapp/ui -Iapp -Ibase/include \
    -o app/build/host/test_inflate app/tests/test_inflate.c app/tests/inflate_ref.c app/engine/inflate.c
app/build/host/test_inflate
echo "== app/tests/test_fx.c (the coded effects' fast paths: every pixel as before)"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Iapp/ui -Iapp -Ibase/include -Iapp/tests \
    -o app/build/host/test_fx app/tests/test_fx.c
app/build/host/test_fx
echo "== app/tests/test_smk.c (the smoke-out's overlay in RAM code: every strip as before)"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Iapp/engine \
    -o app/build/host/test_smk app/tests/test_smk.c app/engine/smk_px.c
app/build/host/test_smk
echo "== the A2DP sink build (tools/rx_build.sh: base export + platform/*.patch + platform/receiver, receiver host sim)"
tools/rx_build.sh --host >/dev/null
for t in app/tests/basic.txt app/tests/btin.txt app/tests/btrx.txt app/tests/btpause.txt; do
    echo "== rx $t"
    build/rx/app/build/host/dubclash_host "$t" build/rx/app/build/host
done
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -Ibuild/rx/base/bt/br -o build/rx/test_rx_profile \
    app/tests/test_rx_profile.c
build/rx/test_rx_profile
