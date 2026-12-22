#!/usr/bin/env bash
# Checks that the browser's map renderer draws what the device draws:
#
#   tools/web-preview/check.sh [MAP_FILE]
#
# Builds mapview.wasm (build.sh), the same harness natively with g++ (native.cpp), and tools/ui-preview/preview, renders
# scenarios.txt and every screensaver with them and compares the frames byte for byte. Without a map file it uses a
# made-up town, packed by docs/map_maker.html's own packMap() (test_map.js). Needs clang + lld, g++, node and python3
# (python only for the PNG sheets). Takes a few seconds. OUT (default ${TMPDIR:-/tmp}/meshcore-web-preview) gets the
# frames and PNG sheets of what mapview.wasm drew.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/meshcore-web-preview}"
CXX="${CXX:-g++}"
SECONDS_EACH="${SECONDS_EACH:-20}"
rm -rf "$OUT"
mkdir -p "$OUT/web" "$OUT/wasm" "$OUT/native" "$OUT/preview" "$OUT/png"

map="${1:-}"
if [[ -z "$map" ]]; then
  map="$OUT/test.map"
  node "$here/test_map.js" "$repo/docs/map_maker.html" "$map"
else
  map="$(realpath "$map")"
fi

"$here/build.sh" "$OUT/web"
cxxflags=(-std=c++17 -O1 -Wall -Wno-switch -Wno-misleading-indentation -Wno-format-truncation -DMAP_OVERLAY=1
          -I "$repo/src/helpers/ui/companion-new")
echo "building the native harness and tools/ui-preview/preview"
"$CXX" "${cxxflags[@]}" "$here/native.cpp" -o "$OUT/native-harness" & a=$!
"$CXX" "${cxxflags[@]}" "$repo/tools/ui-preview/preview.cpp" -o "$OUT/preview-tool" & b=$!
wait $a; wait $b

"$OUT/native-harness" "$map" "$here/scenarios.txt" "$OUT/native"
"$OUT/preview-tool" --map "$map" --seconds "$SECONDS_EACH" \
  --only saver_0_show,saver_1_radar,saver_2_tour,saver_3_live,saver_4_names,saver_5_clock,saver_7_live_radar,live_tool,live_tool_radar \
  "$OUT/preview" 2>/dev/null
status=0
node "$here/check.js" "$map" "$here/scenarios.txt" "$OUT/web" "$OUT/native" "$OUT/preview" "$SECONDS_EACH" "$OUT/wasm" || status=$?

if command -v python3 >/dev/null; then
  for b in "$OUT"/wasm/*.bin; do python3 "$repo/tools/ui-preview/sheet.py" "$OUT/png/$(basename "$b" .bin).png" 6 "$b" --scale 2; done
  echo "PNG sheets of the wasm frames in $OUT/png"
fi
[[ $status == 0 ]] && echo "PASS: mapview.wasm draws the same as the device code" || echo "FAIL"
exit $status
