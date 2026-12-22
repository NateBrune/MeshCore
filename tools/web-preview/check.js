// Renders scenarios.txt with mapview.wasm (through mapview.js, as the map maker uses it) and compares the frames byte
// for byte with those of the native build, and the screensavers with those of tools/ui-preview/preview. Run by check.sh.
//
//   node check.js MAP_FILE SCENARIOS WASM_DIR NATIVE_DIR PREVIEW_DIR SECONDS OUT_DIR
"use strict";
const fs = require("fs"), path = require("path");
const [mapFile, scenFile, wasmDir, nativeDir, previewDir, seconds, outDir] = process.argv.slice(2);
const M = require(path.resolve(wasmDir, "mapview.js"));
const f32 = Math.fround;

function same(name, a, b) {
  if (!b) { console.log(`  ${name}: missing`); return false; }
  if (a.length !== b.length) { console.log(`  ${name}: ${a.length / 1024} frames, expected ${b.length / 1024}`); return false; }
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) {
      let px = 0;
      for (let j = i - (i % 1024); j < a.length; j++) { let d = a[j] ^ b[j]; while (d) { px += d & 1; d >>= 1; } }
      console.log(`  ${name}: DIFFERENT from frame ${Math.floor(i / 1024)} on, ${px} pixels`);
      return false;
    }
  }
  return true;
}

(async () => {
  const mv = await M.load(path.resolve(wasmDir, "mapview.wasm"));
  const pack = fs.readFileSync(mapFile);
  if (!mv.setMap(pack)) throw new Error("not a map pack: " + mapFile);
  const dv = new DataView(pack.buffer, pack.byteOffset), areaLat = dv.getFloat32(32, true), areaLon = dv.getFloat32(36, true);
  let ok = 0, bad = 0, frames = 0;

  console.log("mapview.wasm against the native build:");
  for (const line of fs.readFileSync(scenFile, "utf8").split("\n")) {
    const t = line.trim().split(/\s+/);
    if (!line.trim() || line[0] === "#") continue;
    const [name, kind] = t, o = { saver: 0, frames: 0, every: 1, tool: 0, panel: 0, names: 1, dlat: 0, dlon: 0, mpp: 45, ms: 0, miles: 1, h12: 0, packets: 1, nodes: "default", keys: "" };
    for (const kv of t.slice(2)) { const [k, v] = kv.split("="); o[k] = isNaN(+v) || k === "keys" ? v : +v; }
    const lat = f32(areaLat + f32(o.dlat)), lon = f32(areaLon + f32(o.dlon)), moved = o.dlat !== 0 || o.dlon !== 0;
    mv.settings({ lat: moved ? lat : undefined, lon: moved ? lon : undefined, miles: !!o.miles, h12: !!o.h12, packets: !!o.packets });
    mv.setNodes(o.nodes === "none" ? [] : "default");
    const out = [];
    if (kind === "map") {
      out.push(mv.renderMap(lat, lon, o.mpp, { panel: !!o.panel, names: !!o.names, ms: o.ms }));
    } else {
      if (kind === "saver") mv.startSaver(o.saver, { tool: !!o.tool, frames: o.frames }); else mv.startPage();
      const keys = String(o.keys || "").split(",").filter(Boolean).map(k => k.split(":").map(Number));
      for (let i = 0; i < o.frames; i++) {
        for (const [at, k] of keys) if (at === i) mv.key(k);
        const fr = mv.step();
        if (i % o.every === o.every - 1) out.push(fr);
      }
    }
    const all = Buffer.concat(out);
    fs.writeFileSync(path.join(outDir, name + ".bin"), all);
    const want = fs.existsSync(path.join(nativeDir, name + ".bin")) ? fs.readFileSync(path.join(nativeDir, name + ".bin")) : null;
    frames += out.length;
    if (same(name, all, want)) ok++; else bad++;
  }
  console.log(`  ${ok} of ${ok + bad} scenarios the same, ${frames} frames`);

  console.log(`mapview.wasm against tools/ui-preview/preview (${seconds} s of each screensaver):`);
  const savers = [["saver_0_show", 0], ["saver_1_radar", 1], ["saver_2_tour", 2], ["saver_3_live", 3], ["saver_4_names", 4],
                  ["saver_5_clock", 5], ["saver_7_live_radar", 7], ["live_tool", 3, true], ["live_tool_radar", 7, true]];
  let ok2 = 0, bad2 = 0, frames2 = 0;
  mv.settings({});
  mv.setNodes("default");
  for (const [name, s, tool] of savers) {
    const n = seconds * 20, out = [];
    mv.startSaver(s, { tool: !!tool, frames: n });
    for (let i = 0; i < n; i++) { const fr = mv.step(); if (i % 20 === 19) out.push(fr); }
    frames2 += out.length;
    const p = path.join(previewDir, name + ".bin");
    if (same(name, Buffer.concat(out), fs.existsSync(p) ? fs.readFileSync(p) : null)) ok2++; else bad2++;
  }
  console.log(`  ${ok2} of ${ok2 + bad2} screensavers the same, ${frames2} frames`);
  process.exit(bad || bad2 ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
