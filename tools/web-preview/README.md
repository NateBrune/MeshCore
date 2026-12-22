# Map preview for the browser

The Companion 2.0 map renderer (`src/helpers/ui/companion-new/MapView.h` and the headers it includes) compiled to
WebAssembly, so that `docs/map_maker.html` shows a map exactly as the device will: the map page, the screensavers and
the map alone, pixel for pixel. Nothing in `src/` is changed for it; the headers are compiled as they are.

## Build

```sh
tools/web-preview/build.sh OUTDIR
```

writes `OUTDIR/mapview.wasm` (about 140 KB) and `OUTDIR/mapview.js`, in a second or two. Put both next to
`map_maker.html`; the page uses them when it finds them and falls back to its own rough preview when it doesn't (as on
the MkDocs site, which only has the HTML file).

It needs clang with the WebAssembly target and `wasm-ld` from lld. There's no Emscripten or WASI SDK: `libc/` has the
little C library that MapView needs. On Ubuntu (also `ubuntu-latest` in GitHub Actions, where clang is there but lld
may not be):

```sh
sudo apt-get install -y clang lld
```

`CLANG` and `WASM_LD` can be set, e.g. `CLANG=clang-18 WASM_LD=wasm-ld-18`. Without them it uses `clang`, and
`wasm-ld` or the newest `wasm-ld-NN`. If something is missing it says so and stops with an error.

## Check

```sh
tools/web-preview/check.sh [MAP_FILE]
```

builds `mapview.wasm`, the same harness natively with g++ (`native.cpp`), and `tools/ui-preview/preview`, renders the
inputs of `scenarios.txt` (the map page with key presses, the screensavers, the map alone at the device's zoom steps)
and every screensaver, and compares the frames byte for byte: wasm against native, and wasm against the preview tool.
It ends with `PASS` or `FAIL` and takes a few seconds. Without a map file it uses a made-up town, packed by the map
maker's own `packMap()` (`test_map.js`, which also prints a checksum of `packMap()` and `toUF2()` output for fixed
inputs). PNG sheets of what the wasm drew go to `$OUT/png` (default `${TMPDIR:-/tmp}/meshcore-web-preview`). Needs
node and g++ besides clang and lld.

To be the same bit for bit, `libc/mathf.c` computes `sinf`, `cosf`, `expf`, `logf` and `powf` with the algorithms and
tables of Arm's optimized-routines, as glibc does (tried against x86-64 glibc on every float: sinf, cosf and logf
always match, expf in all but two cases, far from what MapView uses), and
`snprintf("%.1f")` rounds the exact value as glibc does. On the device, newlib's math can differ from both in the last
bit, which could move a pixel now and then.

## mapview.js

Works as a plain `<script>` (sets `window.MapViewWasm`) and with `require()` in Node.

```js
const mv = await MapViewWasm.load();        // mapview.wasm next to mapview.js, or load(url) / load(bytes)
mv.setMap(packBytes);                       // the bytes packMap() makes. Returns the number of areas, 0 if invalid
mv.settings({ lat, lon, miles, h12, packets, epoch, date });   // where we are (default: middle of the first area),
                                            // units, clock, a made-up packet every 4 s, local time in s since 1970
mv.setNodes(MapViewWasm.SAMPLE_NODES);      // made-up nodes as offsets from where we are; [] for none,
                                            // "default" for those of tools/ui-preview
mv.startPage();                             // the map page from its overview
mv.key("enter");                            // or "next", "prev": the device's buttons on the map page
mv.startSaver(mv.SAVERS.LIVE);              // SHOW, RADAR, TOUR, LIVE, NAMES, CLOCK, LIVE_RADAR
const frame = mv.step();                    // 50 ms of device time on: a Uint8Array of 1024 bytes
mv.renderMap(lat, lon, 45, { panel: false, names: true, ms: 0 });   // the map alone, at 45 m per pixel
mv.zoom(); mv.mpp(); mv.ms();               // zoom level of the map page, metres per pixel, device time
MapViewWasm.paint(ctx2d, frame, { scale: 6 });   // draws a frame on a canvas
MapViewWasm.ZOOM_STEPS                      // metres per pixel that the firmware uses, with what for
```

Frames are 64 rows of 16 bytes, the leftmost pixel in the top bit, 1 = lit: what `MapCanvas::copyTo()` gives and
`tools/ui-preview/sheet.py` reads.

## Pieces

- `harness.h`: drives MapView as the firmware does (`UITask`) and as `tools/ui-preview/preview.cpp` does, with
  made-up nodes and packets. `renderMap()` uses MapView's own drawing steps with a camera of its choice, through
  `#define private public` around the include.
- `mapview_wasm.cpp`: the exports that `mapview.js` calls.
- `native.cpp`, `check.js`, `check.sh`, `scenarios.txt`, `test_map.js`: the check.
- `libc/`: headers and code for what MapView uses of the C library.
