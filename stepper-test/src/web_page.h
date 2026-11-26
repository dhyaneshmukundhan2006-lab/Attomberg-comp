// -----------------------------------------------------------------------------
// TargetSweep stepper test - the whole web UI, as one PROGMEM string.
//
// No CDN, no framework, no build step: the ESP32 serves this exactly as stored.
// Buttons are tap-to-nudge and hold-to-run, which is the useful pair when a
// gearbox hides small movements.
// -----------------------------------------------------------------------------
#pragma once

#include <Arduino.h>

static const char PAGE_HTML[] PROGMEM = R"rawliteral(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>TargetSweep &middot; stepper test</title>
<style>
  :root {
    --bg:#0b0f14; --panel:#121923; --line:#1f2b3a;
    --text:#e6edf3; --dim:#7d8da1; --accent:#4cc2ff; --warn:#ffb454;
  }
  * { box-sizing:border-box; }
  body {
    margin:0; min-height:100vh; background:var(--bg); color:var(--text);
    font:15px/1.4 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
    display:flex; justify-content:center; padding:18px;
    -webkit-user-select:none; user-select:none;
  }
  main { width:100%; max-width:520px; }
  h1 { font-size:15px; font-weight:600; letter-spacing:.14em; text-transform:uppercase; margin:0 0 2px; }
  .sub { color:var(--dim); font-size:12px; margin-bottom:16px; }
  .panel {
    background:var(--panel); border:1px solid var(--line); border-radius:12px;
    padding:14px; margin-bottom:12px;
  }
  .stat { display:grid; grid-template-columns:repeat(3,1fr); gap:10px; }
  .stat div { text-align:center; }
  .k { color:var(--dim); font-size:11px; letter-spacing:.08em; text-transform:uppercase; }
  .v { font-size:20px; margin-top:2px; font-variant-numeric:tabular-nums; }
  .v.on  { color:var(--accent); }
  .v.off { color:var(--warn); }
  .pad { display:grid; grid-template-columns:1fr 1fr; gap:10px; margin-top:12px; }
  button {
    appearance:none; border:1px solid var(--line); background:#172231; color:var(--text);
    border-radius:10px; padding:18px 10px; font:inherit; font-size:16px;
    -webkit-tap-highlight-color:transparent; cursor:pointer; touch-action:none;
  }
  button:active, button.held { background:#1e2c3e; transform:translateY(1px); }
  button.primary { border-color:#2b5f80; background:#123246; color:#cfeaff; }
  button.warn    { border-color:#5f4a2b; background:#33260f; color:#ffd9a3; }
  button.wide    { grid-column:1 / -1; }
  .hint { color:var(--dim); font-size:11px; text-align:center; margin-top:8px; }
  label { display:flex; justify-content:space-between; color:var(--dim);
          font-size:12px; letter-spacing:.06em; text-transform:uppercase; margin-bottom:6px; }
  input[type=range] { width:100%; accent-color:var(--accent); }
  .field { margin-bottom:14px; }
  .field:last-child { margin-bottom:0; }
  footer { color:var(--dim); font-size:11px; text-align:center; margin-top:4px; }
</style>
</head>
<body>
<main>
  <h1>TargetSweep</h1>
  <div class="sub">stepper bench test &middot; <span id="link">connecting&hellip;</span></div>

  <div class="panel">
    <div class="stat">
      <div><div class="k">position</div><div class="v" id="pos">0</div></div>
      <div><div class="k">target</div><div class="v" id="target">0</div></div>
      <div><div class="k">state</div><div class="v" id="state">&ndash;</div></div>
    </div>
  </div>

  <div class="panel">
    <div class="pad">
      <button id="left">&larr; Run</button>
      <button id="right">Run &rarr;</button>
      <button id="demo" class="primary">Demo sweep</button>
      <button id="stop" class="warn">Stop</button>
      <button id="zero" class="wide">Set zero</button>
    </div>
    <div class="hint">tap = nudge by the step distance &middot; hold = run continuously</div>
  </div>

  <div class="panel">
    <div class="field">
      <label>Step rate <span id="spsv">800</span> steps/s</label>
      <input type="range" id="sps" min="50" max="4000" step="50" value="800">
    </div>
    <div class="field">
      <label>Nudge distance <span id="stepsv">400</span> steps</label>
      <input type="range" id="stepsn" min="50" max="20000" step="50" value="400">
    </div>
  </div>

  <footer>PUL+ 26 &middot; DIR+ 27 &middot; ENA unwired &middot; all minus pins to GND</footer>
</main>
<script>
const el = (id) => document.getElementById(id);
const st = { pos:0, target:0, moving:false, sps:800, demo:false, spin:0, jog:400, ip:"" };
let editing = false;

function send(cmd, extra) {
  const q = new URLSearchParams(Object.assign({ cmd }, extra || {}));
  return fetch("/api?" + q.toString(), { cache: "no-store" })
    .then((r) => r.json()).then(apply).catch(() => {});
}

function apply(j) {
  Object.assign(st, j);
  el("pos").textContent = j.pos;
  el("target").textContent = j.target;
  el("state").textContent = j.spin ? (j.spin > 0 ? "run \u2192" : "\u2190 run")
                                   : (j.moving ? "move" : "idle");
  el("state").className = "v " + (j.moving || j.spin ? "on" : "");
  el("link").textContent = j.ip + (j.demo ? " \u00b7 demo" : "");
  if (!editing) {
    el("sps").value = j.sps;       el("spsv").textContent = j.sps;
    el("stepsn").value = j.jog;    el("stepsv").textContent = j.jog;
  }
}

function bindRun(btn, dir) {
  let timer = null, running = false;
  btn.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    btn.setPointerCapture(e.pointerId);
    btn.classList.add("held");
    running = false;
    timer = setTimeout(() => { running = true; send("spin", { dir }); }, 250);
  });
  const end = () => {
    clearTimeout(timer);
    btn.classList.remove("held");
    if (running) { running = false; send("stop"); }
    else { send(dir, { steps: el("stepsn").value }); }
  };
  btn.addEventListener("pointerup", (e) => { e.preventDefault(); end(); });
  btn.addEventListener("pointercancel", () => { clearTimeout(timer);
    btn.classList.remove("held"); if (running) { running = false; send("stop"); } });
}

bindRun(el("left"), "left");
bindRun(el("right"), "right");
el("demo").onclick  = () => send("demo");
el("stop").onclick  = () => send("stop");
el("zero").onclick  = () => send("zero");

let t = 0;
el("sps").oninput = () => { el("spsv").textContent = el("sps").value; editing = true;
  clearTimeout(t); t = setTimeout(() => { editing = false; send("speed", { sps: el("sps").value }); }, 150); };
el("stepsn").oninput = () => { el("stepsv").textContent = el("stepsn").value; editing = true;
  clearTimeout(t); t = setTimeout(() => { editing = false; send("steps", { steps: el("stepsn").value }); }, 250); };

setInterval(() => send("status"), 400);
send("status");
</script>
</body>
</html>
)rawliteral";
