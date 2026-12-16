#!/usr/bin/env bash
# Build the real firmware UI against fake hardware and run every scenario.
#   test/native/run.sh            all scenarios
#   test/native/run.sh approve    one scenario
# Needs the PlatformIO lib deps once:  pio pkg install -e waveshare-esp32s3-touch-amoled-2-16
set -euo pipefail
cd "$(dirname "$0")"
LIB=${LIBDEPS:-../../.pio/libdeps/waveshare-esp32s3-touch-amoled-2-16}
GFX="$LIB/GFX Library for Arduino/src"
[ -d "$GFX" ] || { echo "missing $GFX"; echo "run: pio pkg install -e waveshare-esp32s3-touch-amoled-2-16"; exit 2; }
CXX=${CXX:-c++}
FLAGS=(-std=c++17 -O1 -w -DU8G2_USE_LARGE_FONTS -DBOARD_WAVESHARE_ESP32S3_TOUCH_AMOLED_2_16 -DPANEL_SELFTEST
       -Ishim -I../../src -I"$GFX" -I"$LIB/ArduinoJson/src")
mkdir -p build out

# Arduino_GFX is big and never changes: compile once, reuse.
libobjs=()
for f in Arduino_GFX.cpp Arduino_G.cpp canvas/Arduino_Canvas.cpp; do
  o="build/$(basename "$f").o"; libobjs+=("$o")
  [ "$o" -nt "$GFX/$f" ] || "$CXX" "${FLAGS[@]}" -c "$GFX/$f" -o "$o"
done
"$CXX" "${FLAGS[@]}" ../../src/main.cpp ../../src/buddy.cpp ../../src/buddies/*.cpp \
  fake_hw.cpp test_ui.cpp "${libobjs[@]}" -o build/test_ui

names=("${@:-$(build/test_ui --list)}")
[ $# -gt 0 ] || names=($(build/test_ui --list))
pass=0; fail=0
for n in "${names[@]}"; do
  if build/test_ui "$n" >build/"$n".log 2>&1; then echo "PASS $n"; pass=$((pass+1))
  else echo "FAIL $n"; sed 's/^/     /' build/"$n".log; fail=$((fail+1)); fi
done
echo "$pass passed, $fail failed — screenshots in test/native/out/"
[ "$fail" -eq 0 ]
