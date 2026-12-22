#!/bin/sh
# Usage: sh tests/remote/run.sh path/to/a/240x240-dashboard.png
set -eu
image=$(realpath "$1")
cd "$(dirname "$0")/../.."
libs=${PIO_LIBDEPS:-.pio/libdeps/smalltv_c2_sdc2}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -O2 -Dmemcpy_P=memcpy -Itools/rain_fwtest -Isrc/features/remote \
  tests/remote/test_frame.cpp -o "$tmp/frame"
magick "$image" -depth 8 RGB:"$tmp/reference.rgb"
"$tmp/frame" "$image" "$tmp/reference.rgb"
python3 tests/remote/png_cases.py "$tmp"
"$tmp/frame" "$tmp/filters.png" "$tmp/filters.rgb"
"$tmp/frame" "$tmp/bad-checksum.png" "$tmp/filters.rgb" reject
"$tmp/frame" "$tmp/extra-row.png" "$tmp/filters.rgb" reject
"$tmp/frame" "$tmp/truncated.png" "$tmp/filters.rgb" reject
c++ -std=c++11 -Wall -Wextra -Werror -Wno-unused-parameter -DSMALLTV_ESP8266 -DSMALLTV_C2_SDC2 \
  -DARDUINOJSON_USE_DOUBLE=0 -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 \
  -Itests/fuzz/shim -Isrc -I"$libs/ArduinoJson/src" \
  tests/remote/test_settings.cpp src/Settings.cpp -o "$tmp/settings"
"$tmp/settings"
python3 tools/gzip_webui.py --check
node -e 'const html=require("fs").readFileSync("src/webui.html","utf8");for(const m of html.matchAll(/<script>([\s\S]*?)<\/script>/g))new Function(m[1]);'
