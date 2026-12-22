#!/usr/bin/env bash
# Builds shots (shots.cpp) and renders the web site's screens to PNGs and animated PNGs (anim.py).
#
#   tools/ui-preview/shots.sh OUT_DIR [MAP_FILE] [shots options...]
#
# Without a map file the map shots are left out. Options after the map go to shots, e.g. --only home,tour --km
# The .bin frames go to $WORK (default ${TMPDIR:-/tmp}/meshcore-shots). CXX and PYTHON can be set.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
WORK="${WORK:-${TMPDIR:-/tmp}/meshcore-shots}"
CXX="${CXX:-g++}"
PYTHON="${PYTHON:-python3}"

[[ $# -ge 1 ]] || { echo "usage: $0 OUT_DIR [MAP_FILE] [shots options...]" >&2; exit 2; }
out="$1"; shift
map=()
if [[ $# -gt 0 && "$1" != -* ]]; then map=(--map "$(realpath "$1")"); shift; fi

mkdir -p "$WORK"
"$CXX" -std=c++17 -O1 -Wall -Wno-switch -Wno-misleading-indentation -Wno-format-truncation -DMAP_OVERLAY=1 \
  -I "$repo/src/helpers/ui/companion-new" "$here/shots.cpp" -o "$WORK/shots"
rm -rf "$WORK/bin"; mkdir -p "$WORK/bin"
"$WORK/shots" "${map[@]}" "$@" "$WORK/bin"
"$PYTHON" "$here/anim.py" "$WORK/bin" "$out"
