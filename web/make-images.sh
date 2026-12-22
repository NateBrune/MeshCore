#!/usr/bin/env bash
# Renders the screens shown on index.html into web/img, with tools/ui-preview/shots.sh.
#
#   web/make-images.sh [MAP_FILE]
#
# The map shots need a map pack of central London: without MAP_FILE one is made with the map maker's code
# (tools/ui-preview/mapmaker.mjs: node 18+ and the network). The pack isn't kept; only the images are committed.
# Only the images that index.html uses are made, and others in web/img are removed.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

map="${1:-}"
if [[ -z "$map" ]]; then
  map="$work/london.map"
  node "$repo/tools/ui-preview/mapmaker.mjs" "$map" London 51.5072 -0.1276
fi
names=$(grep -o 'img/[a-z0-9_]*\.png' "$here/index.html" | sed 's|img/||; s|\.png||' | sort -u | paste -sd, -)
mkdir -p "$here/img"
WORK="$work" "$repo/tools/ui-preview/shots.sh" "$here/img" "$map" --only "$names"
for f in "$here"/img/*.png; do
  n="$(basename "$f" .png)"
  [[ ",$names," == *",$n,"* ]] || { echo "removing unused $f"; rm -f "$f"; }
done
du -ch "$here"/img/*.png | tail -1
