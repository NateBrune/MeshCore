// Makes a map pack of a made-up town with docs/map_maker.html's own packMap(), so that check.sh doesn't need the
// network. Also prints a checksum of packs made from fixed inputs, to see that packMap() still makes the same files.
//
//   node test_map.js MAP_MAKER_HTML OUT_FILE
"use strict";
const fs = require("fs"), vm = require("vm"), crypto = require("crypto");
const [html, outFile] = process.argv.slice(2);

function loadMapMaker(file) {
  const src = fs.readFileSync(file, "utf8").match(/<script id="mapmaker">([\s\S]*?)<\/script>/)[1];
  const ctx = vm.createContext({ TextEncoder, TextDecoder, Math, Map, Set, Uint8Array, DataView, ArrayBuffer, console });
  vm.runInContext(src + "\n;globalThis.packMap = packMap; globalThis.toUF2 = toUF2; globalThis.STEP = STEP;", ctx);
  return ctx;
}

// A town by a lake, at a place that doesn't matter (the open sea west of Africa). Coordinates in steps of 8 m
// (64 m for the coarse layer) from the middle
function town(name, lat, lon, seed) {
  let s = seed;
  const rnd = () => (s = (s * 1103515245 + 12345) % 2147483648) / 2147483648;
  const ring = (cx, cy, r, n, wob) => {
    const p = [];
    for (let i = 0; i < n; i++) { const a = i / n * 2 * Math.PI, q = r * (1 + wob * (rnd() - 0.5)); p.push([Math.round(cx + q * Math.cos(a)), Math.round(cy + q * Math.sin(a))]); }
    p.push(p[0].slice());
    return p;
  };
  const line = (x0, y0, x1, y1, n, wob) => {
    const p = [];
    for (let i = 0; i <= n; i++) p.push([Math.round(x0 + (x1 - x0) * i / n + wob * (rnd() - 0.5)), Math.round(y0 + (y1 - y0) * i / n + wob * (rnd() - 0.5))]);
    return p;
  };
  const f = [];
  for (const [lod, k] of [[0, 1], [1, 8], [2, 1]]) {   // fine, coarse, close: k = steps per fine step
    const span = lod === 1 ? 2000 : lod === 0 ? 3800 : 1400;
    f.push({ kind: 0, lod, parts: [ring(-span * 0.35, span * 0.2, span * 0.22, 40, 0.3)] });   // the lake
    f.push({ kind: 0, lod, parts: [[[-span, -span * 0.1], [span, -span * 0.25], [span, -span * 0.2], [-span, -span * 0.05], [-span, -span * 0.1]]] });   // a river
    f.push({ kind: 1, lod, parts: [line(-span, -span * 0.6, span, span * 0.5, 30, 20 / k)] });   // a motorway
    if (lod !== 1) {
      const roads = [], streets = [];
      for (let i = -4; i <= 4; i++) roads.push(line(i * span / 5, -span * 0.8, i * span / 5 + 40, span * 0.8, 12, 10));
      for (let i = -6; i <= 6; i++) streets.push(line(-span * 0.7, i * span / 7, span * 0.7, i * span / 7 + 30, 16, 6));
      f.push({ kind: 2, lod, parts: roads }, { kind: 3, lod, parts: streets });
    }
    if (lod === 2) f.push({ kind: 4, lod, parts: [line(-900, 600, 200, 1300, 40, 30), line(300, -1200, 1300, -300, 30, 30)] });   // trails
  }
  const symbols = [
    { kind: 16, name: name, x: 300, y: 900 }, { kind: 17, name: "Town Museum", x: -2500, y: 1500 },
    { kind: 18, name: "Water Tower", x: 4200, y: -3100 }, { kind: 19, name: "Lakeside Stadium", x: -6000, y: 4800 },
    { kind: 20, name: "University of Testing", x: 7000, y: 5200 }, { kind: 21, name: "Central Park", x: 1500, y: -2200 },
    { kind: 22, name: "Long Bridge", x: -3600, y: -800 }, { kind: 23, name: "Central Station", x: 2400, y: 600 },
    { kind: 24, name: "Old Castle", x: -9000, y: -7000 }, { kind: 25, name: "Field Airport", x: 18000, y: -14000 },
    { kind: 26, name: "Grey Peak", x: -15000, y: 16000 }, { kind: 16, name: "Northfield", x: 3000, y: 12000 },
    { kind: 16, name: "Southport", x: -4000, y: -11000 }, { kind: 27, name: "Ridge Trail", x: -3500, y: 7200 },
  ];
  return { name, lat, lon, detail: 1, close: 12000, half: [4000, 16250, 1500], features: f, symbols };
}

const mm = loadMapMaker(html);
const one = mm.packMap([town("Testville", 10.5, -30.25, 7)]);
fs.writeFileSync(outFile, one);
const two = mm.packMap([town("Testville", 10.5, -30.25, 7), town("Otherton, Somewhere", -33.2, 151.9, 11)]);
const sum = crypto.createHash("sha256").update(one).update(two).update(mm.toUF2(two)).digest("hex").slice(0, 16);
console.log(`test map: ${one.length} bytes; packMap() and toUF2() checksum ${sum}`);
