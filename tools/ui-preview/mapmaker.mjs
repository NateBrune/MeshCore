// Makes a map pack from the command line with the map maker's own code (script#mapmaker in docs/map_maker.html):
// the same tiles, the same steps and the same file as the page makes. Needs node 18 or later (fetch) and the network.
//
//   node tools/ui-preview/mapmaker.mjs OUT.map "Name" LAT LON ["Name" LAT LON ...]
//
// e.g. node tools/ui-preview/mapmaker.mjs /tmp/london.map London 51.5072 -0.1276
// The .map is what the page packs into its .uf2; preview and shots take it with --map. Don't commit map packs.
import fs from "fs";
import path from "path";
import { fileURLToPath } from "url";

const [out, ...rest] = process.argv.slice(2);
if (!out || rest.length < 3 || rest.length % 3) {
  console.error('usage: node mapmaker.mjs OUT.map "Name" LAT LON ["Name" LAT LON ...]');
  process.exit(2);
}
const places = [];
for (let i = 0; i < rest.length; i += 3) places.push({ name: rest[i], lat: +rest[i + 1], lon: +rest[i + 2] });

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const html = fs.readFileSync(path.join(repo, "docs/map_maker.html"), "utf8");
const code = html.match(/<script id="mapmaker">([\s\S]*?)<\/script>/);
if (!code) { console.error("docs/map_maker.html: no script#mapmaker"); process.exit(1); }
const { makeAreas, packMap } = new Function(code[1] + "\nreturn { makeAreas, packMap };")();

const areas = await makeAreas(places);
const data = packMap(areas);
fs.writeFileSync(out, Buffer.from(data));
console.log(`${out}: ${data.length} bytes, ${areas.map(a => `${a.name} (${a.features.length} features, ${a.symbols.length} symbols)`).join(", ")}`);
