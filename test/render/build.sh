#!/usr/bin/env bash
# Build the host screenshot harness. LVGL=/path/to/lvgl-v8.4.0 ARDUINOJSON=/path/to/ArduinoJson/src
set -euo pipefail
cd "$(dirname "$0")"
OUT=${OUT:-build}
mkdir -p "$OUT/obj"
CFLAGS="-O1 -DLV_CONF_INCLUDE_SIMPLE -I. -I$LVGL/.. -I$LVGL"
for f in $(find "$LVGL/src" -name '*.c'); do
  o="$OUT/obj/$(echo "$f" | md5sum | cut -c1-12).o"
  [ -f "$o" ] || gcc $CFLAGS -c "$f" -o "$o" &
done
wait
g++ -std=c++17 $CFLAGS -I"$ARDUINOJSON" render_main.cpp ../../src/ui.cpp ../../src/parse.cpp \
    ../../src/config_model.cpp ../../src/price_signal.cpp ../../src/state.cpp "$OUT"/obj/*.o -o "$OUT/render"
echo "built $OUT/render"
