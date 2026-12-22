#!/usr/bin/env bash
# Builds the device's map renderer (src/helpers/ui/companion-new/MapView.h) for the browser:
#
#   tools/web-preview/build.sh OUTDIR
#
# writes OUTDIR/mapview.wasm and OUTDIR/mapview.js. Needs clang with the WebAssembly target and wasm-ld (lld); on
# Ubuntu: sudo apt-get install clang lld. CLANG can be set, e.g. CLANG=clang-18.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
out="${1:?usage: build.sh OUTDIR}"
CLANG="${CLANG:-clang}"

fail() { echo "build.sh: $*" >&2; exit 1; }
command -v "$CLANG" >/dev/null || fail "$CLANG not found. On Ubuntu: sudo apt-get install clang lld"
"$CLANG" -print-targets 2>/dev/null | grep -q wasm32 || fail "$CLANG can't build for wasm32"
# the linker: wasm-ld, or wasm-ld-NN as Ubuntu's lld-NN packages name it. WASM_LD can be set
if [[ -z "${WASM_LD:-}" ]]; then
  WASM_LD="$(command -v wasm-ld || true)"
  [[ -n "$WASM_LD" ]] || WASM_LD="$(ls /usr/bin/wasm-ld-* /usr/lib/llvm-*/bin/wasm-ld 2>/dev/null | sort -V | tail -n 1 || true)"
fi
[[ -n "$WASM_LD" && -x "$WASM_LD" ]] || fail "wasm-ld not found. On Ubuntu: sudo apt-get install lld (or lld-NN for clang-NN)"

mkdir -p "$out"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
res="$("$CLANG" -print-resource-dir)"
flags=(--target=wasm32 -mnontrapping-fptoint -O2 -nostdinc -isystem "$res/include" -isystem "$here/libc/include" -fno-exceptions
       -fvisibility=hidden -Wall -Wno-unused-function)

"$CLANG" "${flags[@]}" -fno-builtin -c "$here/libc/libc.c" -o "$tmp/libc.o"
"$CLANG" "${flags[@]}" -fno-builtin -c "$here/libc/mathf.c" -o "$tmp/mathf.o"
"$CLANG" "${flags[@]}" -x c++ -std=c++17 -fno-rtti -fno-threadsafe-statics -DMAP_OVERLAY=1 -Wno-switch \
  -I "$repo/src/helpers/ui/companion-new" -c "$here/mapview_wasm.cpp" -o "$tmp/mapview.o"
"$WASM_LD" --no-entry --strip-all -z stack-size=262144 --initial-memory=1048576 \
  "$tmp/mapview.o" "$tmp/libc.o" "$tmp/mathf.o" -o "$out/mapview.wasm"
cp "$here/mapview.js" "$out/mapview.js"
echo "built $out/mapview.wasm ($(wc -c < "$out/mapview.wasm") bytes) and $out/mapview.js"
