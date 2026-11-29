#!/usr/bin/env node
// Builds tools/r20_lab/r20_lab.html (R20 Lab: gun Humvee, runner zombies, bombardment abilities; PREVIEW ONLY) from
//   1. the APPROVED military library + renderer (tools/military_lab/military_lab_v1.html, verbatim),
//   2. the APPROVED vehicle library (tools/vehicle_lab/humvee_model.js + humvee_motion.js, verbatim),
//   3. the R20 libraries (renderer-free models / clips: gun_humvee_model.js, runner_model.js, bomber_model.js),
//   4. the R20 core, the content scenes (gun_humvee_scene.js, runner_scene.js, bomber_scene.js) and the page.
// usage: node tools/r20_lab/build_page.mjs   -> r20_lab.html (+ r20_lab_publish.html for the artifact, + docs/previews/r20/)
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "../..");
const mil = fs.readFileSync(path.join(root, "tools/military_lab/military_lab_v1.html"), "utf8").split("\n");
const find = (re, from = 0) => { for (let i = from; i < mil.length; i++) if (re.test(mil[i])) return i; throw new Error("marker not found: " + re); };
const styleEnd = find(/<\/style><\/head><body>/);
const libBegin = find(/=== MILITARY LIBRARY BEGIN ===/);
const libEnd = find(/=== MILITARY LIBRARY END ===/);
const uiStart = find(/^const groupsUI = /, libEnd);
const scriptOpen = find(/^<script>$/);
// --only gun|runner|bomber (comma list): include only those content modules (agents test their own module alone);
// --out FILE: write the page there instead (no publish / docs copies)
const argv = process.argv.slice(2), argOf = k => { const i = argv.indexOf(k); return i >= 0 ? argv[i + 1] : null; };
const only = argOf("--only") ? argOf("--only").split(",") : null, outFile = argOf("--out");
const modOf = f => /^gun_/.test(f) ? "gun" : /^runner_/.test(f) ? "runner" : /^bomber_/.test(f) ? "bomber" : null;
const read = (f, dir = here) => { if (only && modOf(f) && !only.includes(modOf(f))) return "/* " + f + ": skipped (--only) */"; const p = path.join(dir, f); return fs.existsSync(p) ? fs.readFileSync(p, "utf8") : "/* " + f + ": not yet written */"; };
const veh = path.join(root, "tools/vehicle_lab");

let head = mil.slice(0, styleEnd).join("\n").replace("<title>Military Lab</title>", "<title>R20 Lab</title>");
head += "\n" + read("r20_style.css") + "\n</style></head><body>\n";
const out = [
  head,
  read("r20_panel.html"),
  '<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>',
  '<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js"></script>',
  mil.slice(scriptOpen, libBegin).join("\n"),
  mil.slice(libBegin, libEnd + 1).join("\n"),                 // MILITARY LIBRARY (approved, verbatim)
  "/* === VEHICLE LIBRARY BEGIN === */",
  read("humvee_model.js", veh),
  read("humvee_motion.js", veh),
  "/* === VEHICLE LIBRARY END === */",
  "/* === R20 LIBRARY BEGIN === */",
  read("gun_humvee_model.js"),
  read("runner_model.js"),
  read("bomber_model.js"),
  "/* === R20 LIBRARY END === */",
  mil.slice(libEnd + 1, uiStart).join("\n"),                  // military lab renderer (approved, verbatim)
  "/* === R20 LAB (preview only) === */",
  read("r20_core.js"),
  read("gun_humvee_scene.js"),
  read("runner_scene.js"),
  read("bomber_scene.js"),
  read("r20_page.js"),
  "})();",
  "</script>",
  "</body></html>",
].join("\n");
if (outFile) { fs.writeFileSync(outFile, out); console.log("wrote", outFile); process.exit(0); }
fs.writeFileSync(path.join(here, "r20_lab.html"), out);
const pub = out.replace(/^<!doctype html><html><head>/i, "").replace("</style></head><body>", "</style>").replace(/<\/body><\/html>\s*$/i, "");
fs.writeFileSync(path.join(here, "r20_lab_publish.html"), pub);
const docs = path.join(root, "docs/previews/r20");
fs.mkdirSync(docs, { recursive: true });
fs.writeFileSync(path.join(docs, "r20_lab.html"), out);
console.log("wrote tools/r20_lab/r20_lab.html", (out.length / 1024).toFixed(0) + " KB");
