# Companion 2.0 screen preview

A development aid: renders the Companion 2.0 screens (`src/helpers/ui/companion-new`) on a PC with made-up data and
turns them into PNG contact sheets, so changes to the 128x64 UI can be looked at without flashing a device.
It's for working on this branch only, and isn't meant to be part of an upstream pull request.

## Run

From the repo root:

```sh
tools/ui-preview/render.sh                      # no map: the map scenes fall back to radar
tools/ui-preview/render.sh path/to/area.map     # also renders the screensavers on that map
tools/ui-preview/render.sh area.map --h12 --km  # options after the map go to the renderer
```

It takes a few seconds. You need `g++` (C++17) and `python3`. `sheet.py` uses only the standard library (zlib),
so there is nothing to `pip install`.

PNGs go to `$OUT`, by default `${TMPDIR:-/tmp}/meshcore-ui-preview`:

| File | What |
|------|------|
| `nomap/saver_0_show.png` .. `nomap/saver_7_live_radar.png` | every screensaver of `enum MapView::Saver`, 40 s each, a frame a second |
| `nomap/live_tool.png`, `nomap/live_tool_radar.png` | Live opened as a tool after 10 quiet minutes: the replay of the last half hour |
| `nomap/status.png`, `home.png`, `inbox.png`, `chat.png` | `ui2::drawStatus`, `ui2::drawHome`, `ui2::drawInbox`, `ui2::drawChat`, a few states each |
| `nomap/screens.png` | those four on one sheet |
| `map/*.png` | the screensavers again on the map, if a map file was given (`saver_6_status` is the same without a map, so it's skipped) |
| `*/bin/*.bin` | the raw frames |

Frames go left to right, then down; lit pixels are white.

The screensavers get a packet every 4 seconds, along made-up paths through ten made-up nodes around where we are. With
a map, "where we are" is the middle of its first area, unless `--lat`/`--lon` say otherwise. Map packs are made with
`docs/map_maker.html`; don't commit them here.

## Pieces

- `preview.cpp` renders everything into `.bin` files of 1024-byte frames (the byte order of `MapCanvas::copyTo()`).
  Options: `--map FILE`, `--lat X --lon Y`, `--seconds S`, `--every MS`, `--h12`, `--km`, `--only name,name`.
  The names are those of the `.bin` files, e.g. `--only saver_3_live,status`.
- `sheet.py OUT.png COLUMNS IN.bin [IN.bin ...] [--frames 0,3,7] [--scale N]` makes one sheet of the frames of
  all inputs.
- `render.sh` builds `preview` into `$OUT` and runs both. `CXX` and `PYTHON` can be set.

To try a single saver quickly:

```sh
OUT=/tmp/p tools/ui-preview/render.sh --only saver_7_live_radar --seconds 20
```

The renderer drives `MapView` the way `UITask` does (`setSaver`, `setLiveTool`, `liveReset`, `renderIdle`, and
`drawStatus` for the status saver), so if that API changes, `preview.cpp` needs to follow.

## Screens for the web site

`shots.cpp` renders the screens shown on the fork's site (`web/`): single screens and short animations driven the
way `UITask` drives them (glides, `Motion` transitions, the tap dots), with made-up names around central London.
`anim.py` turns them into PNGs and animated PNGs that look like the OLED up close (4x, with the pixel grid), merging
frames that don't change and storing only what changed, so they stay small. `mapmaker.mjs` makes a map pack from the
command line with the map maker's own code (node 18+, network).

```sh
node tools/ui-preview/mapmaker.mjs /tmp/london.map London 51.5072 -0.1276
tools/ui-preview/shots.sh /tmp/shots /tmp/london.map             # every shot, to PNGs
tools/ui-preview/shots.sh /tmp/shots /tmp/london.map --only tour,home
python3 tools/ui-preview/anim.py --bin some.bin out.png --every 50   # any .bin of frames, e.g. from preview
```

`web/make-images.sh` does all of this for the images the page uses.
