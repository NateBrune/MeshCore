# Companion 2.0 web site

**This folder and `.github/workflows/companion-v2-pages.yml` are for the fork's own site
(https://natebrune.github.io/MeshCore/) and are not meant for an upstream pull request.** The workflow builds the
firmware on every push to `feature/companion-v2`, assembles the site and deploys it with GitHub Pages.

- `index.html`, `style.css`: the page. Plain HTML and CSS, no scripts. `@NAME@` placeholders are filled in by `build.sh`.
- `img/`: the screens, rendered from the firmware's drawing code by `tools/ui-preview` (`make-images.sh`).
- `build.sh OUT_DIR [--rak FILE.uf2] [--t114 FILE.uf2]`: assembles the site: the page with the firmware's size,
  checksum, date and commit, `firmware/*.uf2` and `firmware/firmware.json`, the map maker as `map/index.html`, and
  `tools/web-preview/build.sh OUT_DIR/map` if that exists. The firmware defaults to `.pio/build/<env>/firmware.uf2`.
- `make-images.sh [MAP_FILE]`: renders the images that `index.html` uses. The map shots use a map pack of central
  London, made with the map maker's code if none is given (node 18+, network). Don't commit map packs.
- `check-links.py URL`: checks a served copy for broken links and anchors.

Locally:

```sh
pio run -e RAK_4631_companion_v2 -t create_uf2
pio run -e Heltec_t114_companion_v2 -t create_uf2
web/build.sh /tmp/site
python3 -m http.server -d /tmp/site 8099 &
web/check-links.py http://localhost:8099/
```
