#!/usr/bin/env node
// Builds tools/giant_lab/giant_lab.html (Giant Lab: irradiated giant zombies, PREVIEW ONLY) from the APPROVED military library +
// renderer (verbatim), the R20 Lab core / page / style (scene registry, panel, loop) and the giant modules.
// usage: node tools/giant_lab/build_page.mjs [--out FILE]   -> giant_lab.html (+ giant_lab_publish.html, docs/previews/giants/)
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
const here = path.dirname(fileURLToPath(import.meta.url)), root = path.resolve(here, "../.."), r20 = path.join(root, "tools/r20_lab");
const mil = fs.readFileSync(path.join(root, "tools/military_lab/military_lab_v1.html"), "utf8").split("\n");
const find = (re, from = 0) => { for (let i = from; i < mil.length; i++) if (re.test(mil[i])) return i; throw new Error("marker not found: " + re); };
const styleEnd = find(/<\/style><\/head><body>/), libBegin = find(/=== MILITARY LIBRARY BEGIN ===/), libEnd = find(/=== MILITARY LIBRARY END ===/);
const uiStart = find(/^const groupsUI = /, libEnd), scriptOpen = find(/^<script>$/);
const argv = process.argv.slice(2), outFile = argv.includes("--out") ? argv[argv.indexOf("--out") + 1] : null;
const read = (f, dir = here) => fs.readFileSync(path.join(dir, f), "utf8");
// bake the giants in node (same library code, stub voxel set / palette), --tiers 1,2 to bake fewer while iterating
const tiers = argv.includes("--tiers") ? argv[argv.indexOf("--tiers") + 1].split(",").map(Number) : [1, 2, 3];
const bakeSrc = `const V_M = 1.7 / 18, PAL = {}, PALETTE = []; function pal(n) { PAL[n] = PALETTE.length; PALETTE.push(n); }
const vkey = (x, y, z) => Math.round(x * 4) + "," + Math.round(y * 4) + "," + Math.round(z * 4);
function makeSet(size) { const map = new Map(); return { size, map, set(x, y, z, m) { map.set(vkey(x, y, z), { x, y, z, m }); } }; }
const ALL = {};
${read("giant_model.js")}
return GIANT_TIERS.map((T, i) => tiers.includes(T.tier) ? giantBake(buildGiant(T)) : null);`;
const t0 = Date.now(), baked = new Function("tiers", "Buffer", bakeSrc)(tiers, Buffer);
console.log("baked tiers", tiers.join(","), "in", ((Date.now() - t0) / 1000).toFixed(1), "s");
let head = mil.slice(0, styleEnd).join("\n").replace("<title>Military Lab</title>", "<title>Giant Lab</title>");
head += "\n" + read("r20_style.css", r20) + "\n</style></head><body>\n";
const out = [head, read("giant_panel.html"),
  '<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>',
  '<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js"></script>',
  mil.slice(scriptOpen, libBegin).join("\n"), mil.slice(libBegin, libEnd + 1).join("\n"),
  "/* === GIANT LIBRARY BEGIN === */", "const GIANT_BAKED = " + JSON.stringify(baked) + ";", read("giant_model.js"), "/* === GIANT LIBRARY END === */",
  mil.slice(libEnd + 1, uiStart).join("\n"),
  "/* === GIANT LAB (preview only) === */", read("r20_core.js", r20), read("giant_scene.js"), read("r20_page.js", r20),
  "})();", "</script>", "</body></html>"].join("\n");
if (outFile) { fs.writeFileSync(outFile, out); console.log("wrote", outFile); process.exit(0); }
fs.writeFileSync(path.join(here, "giant_lab.html"), out);
const pub = out.replace(/^<!doctype html><html><head>/i, "").replace("</style></head><body>", "</style>").replace(/<\/body><\/html>\s*$/i, "");
fs.writeFileSync(path.join(here, "giant_lab_publish.html"), pub);
const docs = path.join(root, "docs/previews/giants"); fs.mkdirSync(docs, { recursive: true }); fs.writeFileSync(path.join(docs, "giant_lab.html"), out);
console.log("wrote tools/giant_lab/giant_lab.html", (out.length / 1024).toFixed(0) + " KB");
