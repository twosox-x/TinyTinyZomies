#!/usr/bin/env node
// Builds tools/vehicle_lab/vehicle_lab_v1.html (Vehicle Lab: Humvee preview) from
//   1. the APPROVED military library and renderer in tools/military_lab/military_lab_v1.html (copied verbatim, so the
//      soldiers, clips, canopies, palette, mesher and lighting are exactly the approved ones),
//   2. the vehicle library (humvee_model.js + humvee_motion.js) between VEHICLE LIBRARY markers (renderer-free, so a
//      later converter can cut it out exactly like the military library),
//   3. the vehicle scene + panel (vehicle_page.js, vehicle_panel.html).
// usage: node tools/vehicle_lab/build_page.mjs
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
const uiStart = find(/^const groupsUI = /, libEnd);          // military lab panel wiring starts here: not copied
const scriptOpen = find(/^<script>$/);                        // IIFE + THREE check follow
const read = f => fs.readFileSync(path.join(here, f), "utf8");

let head = mil.slice(0, styleEnd).join("\n")
  .replace("<title>Military Lab</title>", "<title>Humvee Vehicle Lab</title>");
head += "\n" + read("vehicle_style.css") + "\n</style></head><body>\n";

const out = [
  head,
  read("vehicle_panel.html"),
  '<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>',
  '<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js"></script>',
  mil.slice(scriptOpen, libBegin).join("\n"),                 // <script> (function () { "use strict"; THREE check
  mil.slice(libBegin, libEnd + 1).join("\n"),                 // MILITARY LIBRARY (verbatim)
  "/* === VEHICLE LIBRARY BEGIN === */",
  read("humvee_model.js"),
  read("humvee_motion.js"),
  "/* === VEHICLE LIBRARY END === */",
  mil.slice(libEnd + 1, uiStart).join("\n"),                  // military lab renderer: mesher, scene, lights, actors, clips, canopies
  "/* === VEHICLE LAB (preview only) === */",
  read("vehicle_page.js"),
  "})();",
  "</script>",
  "</body></html>",
].join("\n");
fs.writeFileSync(path.join(here, "vehicle_lab_v1.html"), out);
// artifact copy: the host wraps the page in its own document shell, so drop doctype / html / head / body wrappers
const pub = out.replace(/^<!doctype html><html><head>/i, "").replace("</style></head><body>", "</style>").replace(/<\/body><\/html>\s*$/i, "");
fs.writeFileSync(path.join(here, "vehicle_lab_publish.html"), pub);
console.log("wrote tools/vehicle_lab/vehicle_lab_v1.html", (out.length / 1024).toFixed(0) + " KB");
