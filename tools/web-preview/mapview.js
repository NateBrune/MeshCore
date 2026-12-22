// The device's map renderer (src/helpers/ui/companion-new/MapView.h) compiled to WebAssembly: the screens of the map
// page and of the screensavers, pixel for pixel as the firmware draws them. Built by tools/web-preview/build.sh, used
// by docs/map_maker.html. Works in browsers (as a plain <script>, it sets window.MapViewWasm) and in Node.js
// (require). See tools/web-preview/README.md.
//
//   const mv = await MapViewWasm.load();          // mapview.wasm next to this file, or pass a URL or the bytes
//   mv.setMap(packBytes);                         // what packMap() makes: the file the device reads
//   mv.settings({ lat, lon });                    // where we are, default: the middle of the first area
//   mv.setNodes(MapViewWasm.SAMPLE_NODES);        // made-up nodes around there, or [] for none
//   mv.startPage(); mv.key("enter"); frame = mv.step();   // a frame each 50 ms of device time
//   mv.startSaver(mv.SAVERS.LIVE); frame = mv.step();
//   frame = mv.renderMap(lat, lon, 45);           // the map alone, at 45 metres per pixel
//   MapViewWasm.paint(canvas.getContext("2d"), frame, { scale: 6 });
//
// Frames are 1024 bytes: 64 rows of 16 bytes, the leftmost pixel in the top bit, 1 = lit.
(function (root) {
  "use strict";

  const SAVERS = { SHOW: 0, RADAR: 1, TOUR: 2, LIVE: 3, NAMES: 4, CLOCK: 5, LIVE_RADAR: 7 };   // MapView::Saver
  const KEYS = { next: 1, prev: 2, enter: 3 };                                                 // MapView::Key
  // Metres per pixel that the firmware uses: the close-up, Live, the tour's node, our surroundings, the overview
  // (at least 90, more to fit all nodes), the overview without nodes. The map page fits its overview between them
  const ZOOM_STEPS = [
    { mpp: 13, name: "close-up" }, { mpp: 15, name: "place in the show" }, { mpp: 24, name: "node in the show" },
    { mpp: 45, name: "around you" }, { mpp: 90, name: "overview, nodes close by" }, { mpp: 250, name: "overview, no nodes" },
    { mpp: 500, name: "overview, nodes farther away" }, { mpp: 1200, name: "overview, nodes far away" },
  ];
  // Made-up nodes, as offsets in degrees from where we are. Not real people or places
  const SAMPLE_NODES = [
    { name: "Hilltop Rptr", lat: 0.012, lon: -0.004, age: 40, fav: true },
    { name: "River Bend", lat: 0.026, lon: 0.034, age: 130 },
    { name: "Westgate", lat: 0.016, lon: -0.062, age: 300 },
    { name: "Old Mill", lat: -0.007, lon: -0.022, age: 75 },
    { name: "North Ridge Tower", lat: 0.083, lon: -0.064, age: 900 },
    { name: "Lakeside", lat: 0.096, lon: 0.096, age: 1500, fav: true },
    { name: "Orchard", lat: 0.088, lon: -0.015, age: 420 },
    { name: "Harbour Repeater", lat: 0.002, lon: 0.05, age: 200000, fav: true },
    { name: "Far Valley", lat: -0.008, lon: 0.14, age: 9000 },
    { name: "Pine Camp", lat: -0.02, lon: -0.23, age: 3000 },
  ];

  const isNode = typeof process === "object" && process.versions && process.versions.node && typeof window === "undefined";
  const here = !isNode && typeof document === "object" && document.currentScript ? document.currentScript.src : null;

  async function fetchBytes(source) {
    if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) return source;
    if (isNode && (!source || !/^https?:/.test(source))) {
      return require("fs").readFileSync(source || require("path").join(__dirname, "mapview.wasm"));
    }
    const url = source || (here ? new URL("mapview.wasm", here).href : "mapview.wasm");
    const r = await fetch(url);
    if (!r.ok) throw new Error("mapview.wasm: " + r.status);
    return r.arrayBuffer();
  }

  async function load(source) {
    const env = { atan2: Math.atan2, asin: Math.asin, log10: Math.log10, fmod: (a, b) => a % b, acos: Math.acos, atan: Math.atan, tan: Math.tan };
    const { instance } = await WebAssembly.instantiate(await fetchBytes(source), { env });
    return new Renderer(instance.exports);
  }

  class Renderer {
    constructor(x) {
      this.x = x;
      this.SAVERS = SAVERS;
      this.KEYS = KEYS;
      this.ZOOM_STEPS = ZOOM_STEPS;
      this.areas = 0;
      this.settings({});
    }
    bytes(ptr, n) { return new Uint8Array(this.x.memory.buffer, ptr, n); }
    text(s) {
      const b = new TextEncoder().encode(String(s)).slice(0, 63), t = this.bytes(this.x.mv_text(), 64);
      t.fill(0);
      t.set(b);
    }
    frame(ptr) { return this.bytes(ptr, 1024).slice(); }

    // The map pack, as packMap() makes it. Returns the number of areas, 0 if it isn't one
    setMap(bytes) {
      bytes = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
      const p = this.x.mv_buffer(bytes.length);
      this.bytes(p, bytes.length).set(bytes);
      return (this.areas = this.x.mv_open(bytes.length));
    }
    // lat, lon: where we are (undefined: the middle of the first area). epoch: the local time at the start, in
    // seconds since 1970, as the clock shows it. date: as the clock screensaver shows it, e.g. "Mon 21 Dec"
    settings({ lat, lon, miles = true, h12 = false, packets = true, epoch = 1797863820, date = "Mon 21 Dec" } = {}) {
      const pos = typeof lat === "number" && typeof lon === "number";
      this.x.mv_settings(pos ? 1 : 0, pos ? lat : 0, pos ? lon : 0, miles ? 1 : 0, h12 ? 1 : 0, packets ? 1 : 0, epoch >>> 0);
      this.text(date);
      this.x.mv_date();
    }
    // [{ name, lat, lon, age = 60 (seconds since heard), fav = false }], placed at where we are + (lat, lon) - ref.
    // "default": the nodes of tools/ui-preview (made-up, around Philadelphia)
    setNodes(list, ref = [0, 0]) {
      if (list === "default") return this.x.mv_nodes_default();
      this.x.mv_nodes_clear(ref[0], ref[1]);
      for (const n of list || []) {
        this.text(n.name);
        this.x.mv_node_add(n.lat, n.lon, n.age ?? 60, n.fav ? 1 : 0);
      }
    }
    // A screensaver, from its start. tool: Live opened as a tool, which replays the last half hour. frames: of the
    // whole run, the last quarter with a message waiting (0: none)
    startSaver(saver, { tool = false, frames = 0 } = {}) { this.x.mv_saver(saver, tool ? 1 : 0, frames); }
    // The map page, as when it's opened: the overview. page, pages: the dots at the bottom left
    startPage({ page = 1, pages = 3 } = {}) { this.x.mv_page(page, pages); }
    // A button on the map page: "enter" zooms in on what's chosen, "next" and "prev" choose another node
    key(k) { this.x.mv_key(typeof k === "number" ? k : KEYS[k]); }
    setUnread(on) { this.x.mv_unread(on ? 1 : 0); }
    // 50 ms of device time on, and the frame then
    step() { return this.frame(this.x.mv_step()); }
    // The map alone at 'mpp' metres per pixel, centred on lat, lon. panel: as on the map page, with the text at the
    // left. names: the names and symbols that fit, as the device places them. ms: for the waves on the water
    renderMap(lat, lon, mpp, { panel = false, names = true, ms = 0 } = {}) {
      return this.frame(this.x.mv_map(lat, lon, mpp, panel ? 1 : 0, names ? 1 : 0, ms >>> 0));
    }
    zoom() { return this.x.mv_zoom(); }   // of the map page: 0 = overview .. 4
    mpp() { return this.x.mv_mpp(); }     // metres per pixel of the last frame
    ms() { return this.x.mv_ms(); }       // device time of the next frame
  }

  // Draws a frame on a 2D canvas context: lit pixels in 'on', others in 'off', 'gap' pixels between them
  function paint(ctx, frame, { scale = 4, on = "#eef5ff", off = "#000", gap = 0, x = 0, y = 0 } = {}) {
    ctx.fillStyle = off;
    ctx.fillRect(x, y, 128 * scale, 64 * scale);
    ctx.fillStyle = on;
    const s = scale - gap;
    for (let r = 0; r < 64; r++) {
      for (let c = 0; c < 128; c++) {
        if (frame[r * 16 + (c >> 3)] & (0x80 >> (c & 7))) ctx.fillRect(x + c * scale, y + r * scale, s, s);
      }
    }
  }
  const pixel = (frame, c, r) => (frame[r * 16 + (c >> 3)] >> (7 - (c & 7))) & 1;

  const api = { load, paint, pixel, SAVERS, KEYS, ZOOM_STEPS, SAMPLE_NODES };
  if (typeof module === "object" && module.exports) module.exports = api;
  else root.MapViewWasm = api;
})(typeof globalThis !== "undefined" ? globalThis : this);
