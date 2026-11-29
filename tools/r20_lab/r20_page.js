// R20 Lab page: scene picker, per-scene controls, lighting, loop. Scenes come from the content modules (R20.scene).
const sceneSeg = $("sceneSeg");
function renderControls() {
  const box = $("sceneControls"); box.innerHTML = "";
  const S = R20.cur; if (!S) return;
  for (const c of S.controls || []) {
    const sec = document.createElement("div"); sec.className = "sec";
    const lab = document.createElement("div"); lab.className = "label"; lab.textContent = c.label || ""; sec.appendChild(lab);
    if (c.type === "seg") {
      const seg = document.createElement("div"); seg.className = "seg";
      for (const [v, t] of c.options) { const b = document.createElement("button"); b.textContent = t; b.setAttribute("aria-pressed", String(R20.opt[c.key] === v)); b.onclick = () => { R20.opt[c.key] = v; seg.querySelectorAll("button").forEach(x => x.setAttribute("aria-pressed", String(x === b))); S.onChange && S.onChange(c.key, v); updateInfo(); }; seg.appendChild(b); }
      sec.appendChild(seg);
    } else if (c.type === "buttons") {
      const row = document.createElement("div"); row.className = "row";
      for (const [id, t, fn] of c.buttons) { const b = document.createElement("button"); b.className = "btn"; b.id = id; b.textContent = t; b.onclick = () => { fn(); updateInfo(); }; row.appendChild(b); }
      sec.appendChild(row);
    } else if (c.type === "check") {
      const l = document.createElement("label"); l.className = "check"; const i = document.createElement("input"); i.type = "checkbox"; i.checked = !!R20.opt[c.key];
      i.onchange = () => { R20.opt[c.key] = i.checked; S.onChange && S.onChange(c.key, i.checked); }; l.appendChild(i); l.appendChild(document.createTextNode(" " + (c.text || ""))); sec.appendChild(l);
    }
    box.appendChild(sec);
  }
}
function updateInfo() {
  const S = R20.cur, rows = S && S.info ? S.info() : [];
  $("info").innerHTML = rows.map(([k, v]) => "<dt>" + k + "</dt><dd>" + v + "</dd>").join("");
  $("notes").innerHTML = (S && S.notes || []).map(([k, v]) => "<li><b>" + k + ".</b> <span>" + v + "</span></li>").join("");
}
function setScene(id) {
  if (R20.cur && R20.cur.exit) R20.cur.exit();
  clearOwned(); clearActors(); $("overlay").innerHTML = ""; $("labels").innerHTML = "";
  R20.cur = R20.scenes.find(s => s.id === id) || R20.scenes[0];
  sceneSeg.querySelectorAll("button").forEach(b => b.setAttribute("aria-pressed", String(b.dataset.v === R20.cur.id)));
  R20.t = 0;
  R20.cur.enter && R20.cur.enter();
  renderControls(); updateInfo();
}
for (const s of R20.scenes) { const b = document.createElement("button"); b.dataset.v = s.id; b.textContent = s.label; b.onclick = () => setScene(s.id); sceneSeg.appendChild(b); }
document.querySelectorAll('.seg[data-group="light"]').forEach(seg => seg.addEventListener("click", e => {
  const b = e.target.closest("button"); if (!b) return;
  seg.querySelectorAll("button").forEach(x => x.setAttribute("aria-pressed", String(x === b)));
  R20.light = b.dataset.v; setLight(R20.light); R20.cur && R20.cur.onLight && R20.cur.onLight(R20.light);
}));
$("restart").onclick = () => setScene(R20.cur.id);
$("pause").onclick = () => { R20.paused = !R20.paused; $("pause").textContent = R20.paused ? "Play" : "Pause"; };
$("spin").onchange = e => { R20.spin = e.target.checked; };
$("slow").onchange = e => { R20.slow = e.target.checked; };
function tick(dt) {
  if (R20.slow) dt *= 0.25;
  if (R20.paused) dt = 0;
  R20.t += dt;
  if (R20.cur && R20.cur.update) R20.cur.update(dt);
}
function resize() { const w = stageEl.clientWidth, h = stageEl.clientHeight; renderer.setSize(w, h, false); camera.aspect = w / h; camera.updateProjectionMatrix(); }
window.addEventListener("resize", resize);
let lastFrameT = performance.now(), infoT = 0;
function loop() {
  const now = performance.now(), dt = Math.min(0.05, (now - lastFrameT) / 1000); lastFrameT = now;
  tick(dt);
  if ((infoT += dt) > 0.5) { infoT = 0; if (R20.cur && R20.cur.liveInfo) updateInfo(); }
  controls.update();
  const c = controls.target; key.position.set(c.x + 6, c.y + 10, c.z + 5); key.target.position.copy(c); fill.position.set(c.x - 6, c.y + 3, c.z - 5); lamp.position.set(c.x + 1.5, c.y + 2.5, c.z + 1.5);
  const span = Math.max(6, camera.position.distanceTo(c) * 0.7), sc = key.shadow.camera; sc.left = sc.bottom = -span; sc.right = sc.top = span; sc.near = 0.1; sc.far = 200; sc.updateProjectionMatrix();
  if (R20.cur && R20.cur.afterRender) R20.cur.beforeRender && R20.cur.beforeRender();
  renderer.render(scene, camera);
  if (R20.cur && R20.cur.afterRender) R20.cur.afterRender();
  requestAnimationFrame(loop);
}
grid.visible = false;
resize(); setLight("neutral");
const first = (location.hash || "").replace("#", "");
setScene(R20.scenes.some(s => s.id === first) ? first : R20.scenes[0].id);
loop();
window.__r20 = { R20, setScene, tick, camera, controls, render: () => { controls.update(); renderer.render(scene, camera); }, ready: true };
