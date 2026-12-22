#!/usr/bin/env bash
# Builds the preview renderer and renders the Companion 2.0 screens to PNG contact sheets.
#
#   tools/ui-preview/render.sh [MAP_FILE] [preview options...]
#
# Without a map file everything is rendered once, into $OUT/nomap (the map scenes fall back to radar). With one, the
# screensavers are rendered again on the map, into $OUT/map. Options after the map file go to preview (see
# preview.cpp), e.g. --lat 39.95 --lon -75.16 --h12 --km --seconds 20 --only saver_3_live,status
# OUT defaults to ${TMPDIR:-/tmp}/meshcore-ui-preview. CXX and PYTHON can be set too.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/meshcore-ui-preview}"
CXX="${CXX:-g++}"
PYTHON="${PYTHON:-python3}"

map=""
if [[ $# -gt 0 && "$1" != -* ]]; then map="$(realpath "$1")"; shift; fi

mkdir -p "$OUT"
echo "building $OUT/preview"
"$CXX" -std=c++17 -O1 -Wall -Wno-switch -Wno-misleading-indentation -Wno-format-truncation -DMAP_OVERLAY=1 \
  -I "$repo/src/helpers/ui/companion-new" "$here/preview.cpp" -o "$OUT/preview"

render() {   # DIR [preview args]
  local dir="$1"; shift
  rm -rf "$dir"; mkdir -p "$dir/bin"
  "$OUT/preview" "$@" "$dir/bin"
  for b in "$dir"/bin/saver_*.bin "$dir"/bin/live_tool*.bin; do
    [[ -e "$b" ]] || continue
    "$PYTHON" "$here/sheet.py" "$dir/$(basename "$b" .bin).png" 5 "$b"
  done
  local screens=()
  for s in status home inbox chat; do [[ -e "$dir/bin/$s.bin" ]] && screens+=("$dir/bin/$s.bin"); done
  if [[ ${#screens[@]} -gt 0 ]]; then
    "$PYTHON" "$here/sheet.py" "$dir/screens.png" 4 "${screens[@]}"
    for b in "${screens[@]}"; do "$PYTHON" "$here/sheet.py" "$dir/$(basename "$b" .bin).png" 4 "$b"; done
  fi
}

render "$OUT/nomap" "$@"
if [[ -n "$map" ]]; then
  only=(--only saver_0_show,saver_1_radar,saver_2_tour,saver_3_live,saver_4_names,saver_5_clock,saver_7_live_radar,live_tool,live_tool_radar)
  [[ " $* " == *" --only "* ]] && only=()   # the caller chose
  render "$OUT/map" --map "$map" "$@" "${only[@]}"
fi

echo
echo "PNGs:"
find "$OUT" -name '*.png' | sort
