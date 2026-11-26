import io, re, os, sys

root = os.path.dirname(os.path.abspath(__file__))
src  = os.path.join(root, "src", "web_page.h")
out  = os.path.join(root, "preview.html")

text = io.open(src, encoding="utf-8").read()

m = re.search(r'R"TSHTML\((.*)\)TSHTML"', text, re.S)
if not m:
    sys.exit("could not find the R\"TSHTML( ... )TSHTML\" literal")

html = m.group(1)

MOCK = r'''
<script>
(function () {
  "use strict";
  const T0 = performance.now();
  const now = () => performance.now() - T0;

  /* ---------------- oscillator ---------------- */
  let oscOn = 1, oscLeft = -30, oscRight = 30, oscSpeed = 600;
  let oscZones = [];

  /* ---------------- pan / tracking ---------------- */
  let panDeg = 0, panDir = 1, panSps = 0, panMode = "auto";
  let dwellUntil = 0;

  /* ---------------- fan ---------------- */
  let fanOn = 0, fanPct = 25, fanUs = 1000;

  /* ---------------- misc ---------------- */
  let frames = 0;
  let personSel = 0;
  let lastTarget = -1e9;

  /* Simulated people: bearing in degrees (+ = right), range in metres.
     All bearings stay inside the default -30..+30 swing range, so the blips
     live inside the sweep. Each person takes a turn out of the room, which
     is what makes the sweep resume. */
  const FOV = 60;
  const PERSONS = [
    { n: "p1", b: t => 26 * Math.sin(t / 6500),
      r: t => 1.9 + 0.35 * Math.sin(t / 9000), s: 55,
      away: t => { const k = t % 30000; return k > 14000 && k < 22000; } },
    { n: "p2", b: t => -22 + 8 * Math.sin(t / 8200 + 1.1),
      r: t => 3.1 + 0.30 * Math.sin(t / 11000), s: 35 },
    { n: "p3", b: t => 24 * Math.sin(t / 4300 + 2.0),
      r: t => 1.4 + 0.25 * Math.sin(t / 7000), s: 70,
      away: t => (t % 30000) > 18000 }
  ];

  function visible(t) {
    const out = [];
    PERSONS.forEach((p, i) => {
      if (p.away && p.away(t)) return;
      const b = p.b(t), r = p.r(t);
      if (Math.abs(b) <= FOV && r >= 0.3 && r <= 6.0) {
        out.push({ i: i, n: p.n, b: b, r: r, s: p.s });
      }
    });
    return out;
  }

  const MAX_DPS = 1200 / 17.78;     /* 67.5 deg/s at full step rate */
  const IDLE_MS = 3000;             /* no target this long -> sweep resumes */
  const END_PAUSE = 250;            /* dwell at each end of the arc */

  /* 20 Hz physics tick: runs on its own timer, independent of page polls. */
  function step() {
    const t = now();
    const vis = visible(t);
    const me = vis.find(v => v.i === personSel);
    const dt = 0.05;

    if (me && panMode === "auto") {
      /* --- tracking: slew toward the selected person's bearing --- */
      lastTarget = t;
      const err = me.b - panDeg;
      const move = Math.max(-MAX_DPS * dt, Math.min(MAX_DPS * dt, err));
      panDeg += move;
      panSps = Math.abs(err) < 0.3
        ? 0
        : Math.min(1200, Math.round(Math.abs(move) / dt * 17.78));
    } else if (panMode === "manual") {
      if (panDir !== 0) panDeg += panDir * (panSps / 17.78) * dt;
    } else if (oscOn && (t - lastTarget) > IDLE_MS && t >= dwellUntil) {
      /* --- sweeping: limits, end dwell, slow zones --- */
      if (panDeg < oscLeft) panDeg = oscLeft;   /* pull into range first */
      if (panDeg > oscRight) panDeg = oscRight;
      let sps = oscSpeed;
      const z = oscZones.find(z => panDeg >= z.a && panDeg <= z.b);
      if (z) sps = Math.round(oscSpeed * z.p / 100);
      panSps = sps;
      panDeg += panDir * (sps / 17.78) * dt;
      if (panDir > 0 && panDeg >= oscRight) {
        panDeg = oscRight; panDir = -1; dwellUntil = t + END_PAUSE;
      }
      if (panDir < 0 && panDeg <= oscLeft) {
        panDeg = oscLeft; panDir = 1; dwellUntil = t + END_PAUSE;
      }
    } else {
      panSps = 0;
    }

    if (panDeg > 75) panDeg = 75;
    if (panDeg < -75) panDeg = -75;
  }
  setInterval(step, 50);

  /* ---------------- payloads ---------------- */
  function panPayload() {
    return { p: Math.round(panDeg * 17.78), g: Math.round(panDeg),
             d: panDir, s: panSps, m: panMode };
  }
  function fanPayload() {
    return { on: fanOn, t: fanPct, p: fanPct, us: fanUs, arm: 1 };
  }
  function sweeping() {
    return panMode === "auto" && oscOn && (now() - lastTarget) > IDLE_MS;
  }
  function oscPayload() {
    return { on: oscOn, l: oscLeft, r: oscRight, s: oscSpeed,
             z: oscZones.map(z => ({ a: z.a, b: z.b, p: z.p })),
             active: sweeping() ? 1 : 0,
             person: personSel };
  }

  function json(obj) {
    return Promise.resolve(new Response(JSON.stringify(obj), {
      status: 200, headers: { "Content-Type": "application/json" }
    }));
  }

  /* ---------------- fake board API ---------------- */
  const realFetch = window.fetch.bind(window);
  window.fetch = function (url, opts) {
    const u = String(url);
    if (u.indexOf("/api") !== 0) return realFetch(url, opts);

    const qs = u.split("?")[1] || "";
    const q = new URLSearchParams(qs);
    const cmd = q.get("cmd") || "";

    if (u.indexOf("/api/pan") === 0) {
      if (cmd === "left")  { panMode = "manual"; panDir = -1; panSps = 600; }
      if (cmd === "right") { panMode = "manual"; panDir =  1; panSps = 600; }
      if (cmd === "stop")  { panMode = "manual"; panDir =  0; panSps = 0; }
      if (cmd === "auto")  { panMode = "auto"; }
      if (cmd === "zero")  { panDeg = 0; }
      return json(panPayload());
    }

    if (u.indexOf("/api/fan") === 0) {
      const pct = Math.max(0, Math.min(100, parseInt(q.get("pct") || "0", 10) || 0));
      if (cmd === "on")  { fanPct = pct > 0 ? pct : fanPct; fanOn = 1; fanUs = 1000 + 10 * fanPct; }
      if (cmd === "set") { fanPct = pct; fanOn = pct > 0 ? 1 : 0; fanUs = 1000 + 10 * fanPct; }
      if (cmd === "off" || cmd === "stop") { fanOn = 0; fanUs = 1000; }
      return json(fanPayload());
    }

    if (u.indexOf("/api/osc") === 0) {
      if (cmd === "on")  oscOn = 1;
      if (cmd === "off") oscOn = 0;
      if (cmd === "set") {
        if (q.get("left"))  oscLeft = Math.max(-75, Math.min(75, parseFloat(q.get("left"))));
        if (q.get("right")) oscRight = Math.max(-75, Math.min(75, parseFloat(q.get("right"))));
        if (oscRight - oscLeft < 15) oscRight = Math.min(75, oscLeft + 15);
        if (q.get("speed")) oscSpeed = Math.max(100, Math.min(1200, parseInt(q.get("speed"), 10)));
        oscZones = [];
        if (q.get("z1a") && q.get("z1b") && q.get("z1a") !== "") {
          oscZones.push({ a: parseFloat(q.get("z1a")), b: parseFloat(q.get("z1b")),
                          p: parseInt(q.get("z1p") || "35", 10) });
        }
        if (q.get("z2a") && q.get("z2b") && q.get("z2a") !== "") {
          oscZones.push({ a: parseFloat(q.get("z2a")), b: parseFloat(q.get("z2b")),
                          p: parseInt(q.get("z2p") || "35", 10) });
        }
        /* person selection: person=N chooses which fake target to follow */
        const ps = parseInt(q.get("person") || "", 10);
        if (!isNaN(ps) && ps >= 0 && ps <= 2) {
          if (ps !== personSel) { personSel = ps; lastTarget = -1e9; }
        }
      }
      return json(oscPayload());
    }

    /* ---------------- /api : synthetic radar frame ---------------- */
    frames++;
    const t = now();
    const vis = visible(t);
    const targets = vis
      .slice()
      .sort((a, b) => (b.i === personSel) - (a.i === personSel))
      .map(v => ({
        x: Math.round(v.r * 1000 * Math.sin(v.b * Math.PI / 180)),
        y: Math.round(v.r * 1000 * Math.cos(v.b * Math.PI / 180)),
        v: 1, s: v.s, p: v.i === personSel ? 1 : 0, n: v.n
      }));

    return json({
      ms: Math.round(t), age: 38, frames: frames, bad: 0,
      rx: frames * 32, lvl: 98, baud: 256000, pin: 16,
      phase: "locked", count: targets.length,
      mode: "AP", ip: "192.168.4.1", person: personSel,
      pan: panPayload(), fan: fanPayload(), targets: targets, osc: oscPayload()
    });
  };

  /* ---------------- radar scope (preview only) ----------------
     A PPI-style sweep drawn entirely from the simulator state: the wedge
     is the current swing range, the beam is the pan angle, and a person
     only shows up while it is inside the swing range. */
  const RAD = Math.PI / 180;
  const RADAR_MAX_M = 4;
  let radarCanvas = null, radarInfo = null;
  const glow = [0, 0, 0];

  function mountRadar() {
    const arcWrap = document.getElementById("arcWrap");
    if (!arcWrap || document.getElementById("radarCard")) return;
    const host = arcWrap.closest(".card");
    const card = document.createElement("div");
    card.className = "card";
    card.id = "radarCard";
    card.innerHTML =
      '<h2>Radar</h2>' +
      '<canvas id="radar" width="400" height="252" style="display:block;width:100%;height:auto"></canvas>' +
      '<div class="arcInfo">' +
      '<span style="font-size:12px">simulated</span>' +
      '<span class="mid" id="radarInfo" style="font-size:12px">-</span>' +
      '<span style="font-size:12px">4 m</span></div>';
    host.parentNode.insertBefore(card, host.nextSibling);
    radarCanvas = document.getElementById("radar");
    radarInfo = document.getElementById("radarInfo");
    drawRadar();
  }

  function drawRadar() {
    if (!radarCanvas) return;
    const g = radarCanvas.getContext("2d");
    const W = radarCanvas.width, H = radarCanvas.height;
    const cx = W / 2, cy = H - 12;
    const R = Math.min(cx - 8, cy - 8);
    const px = R / RADAR_MAX_M;                 /* pixels per metre */
    const lo = Math.min(oscLeft, oscRight), hi = Math.max(oscLeft, oscRight);
    const ang = d => (d - 90) * RAD;            /* bearing -> canvas angle */
    const P = (a, r) => [cx + r * Math.sin(a * RAD), cy - r * Math.cos(a * RAD)];
    g.clearRect(0, 0, W, H);

    /* the scanned sector IS the swing range */
    g.beginPath(); g.moveTo(cx, cy); g.arc(cx, cy, R, ang(lo), ang(hi)); g.closePath();
    g.fillStyle = "rgba(255,204,0,0.08)"; g.fill();
    g.strokeStyle = "#efe6c4"; g.lineWidth = 1; g.stroke();

    /* range rings (1..4 m) clipped to the sector by the arc itself */
    g.strokeStyle = "#ececec"; g.lineWidth = 1;
    for (let m = 1; m <= RADAR_MAX_M; m++) {
      g.beginPath(); g.arc(cx, cy, m * px, ang(lo), ang(hi)); g.stroke();
    }
    /* faint radial grid every 10 deg */
    g.strokeStyle = "#f3f3f3";
    for (let a = Math.ceil(lo / 10) * 10; a <= hi; a += 10) {
      const e = P(a, R);
      g.beginPath(); g.moveTo(cx, cy); g.lineTo(e[0], e[1]); g.stroke();
    }

    /* slow zones, intersected with the swing range */
    oscZones.forEach(z => {
      const a0 = Math.max(lo, Math.min(z.a, z.b));
      const a1 = Math.min(hi, Math.max(z.a, z.b));
      if (a1 <= a0) return;
      g.beginPath(); g.moveTo(cx, cy); g.arc(cx, cy, R, ang(a0), ang(a1)); g.closePath();
      g.fillStyle = "rgba(255,204,0,0.20)"; g.fill();
    });

    /* sector edges */
    g.strokeStyle = "#dcdcdc"; g.lineWidth = 1.5;
    [lo, hi].forEach(a => { const e = P(a, R); g.beginPath(); g.moveTo(cx, cy); g.lineTo(e[0], e[1]); g.stroke(); });

    /* beam: the pan angle, always kept inside the swing range */
    const beam = Math.max(lo, Math.min(hi, panDeg));
    for (let k = 0; k < 12; k++) {
      g.beginPath(); g.moveTo(cx, cy); g.arc(cx, cy, R, ang(beam - (k + 1) * 1.4), ang(beam - k * 1.4)); g.closePath();
      g.fillStyle = "rgba(255,204,0," + (0.045 + 0.19 * (1 - k / 12)) + ")"; g.fill();
    }
    const tip = P(beam, R);
    g.strokeStyle = "#e0a800"; g.lineWidth = 2;
    g.beginPath(); g.moveTo(cx, cy); g.lineTo(tip[0], tip[1]); g.stroke();

    /* people: visible only while inside the swing range */
    const t = now();
    let inScan = 0;
    PERSONS.forEach((p, i) => {
      const live = !(p.away && p.away(t));
      const b = p.b(t), r = p.r(t);
      const within = live && b >= lo && b <= hi && r <= RADAR_MAX_M;
      /* afterglow: brighten as the beam sweeps past the blip, fade slowly */
      const dAng = Math.abs(((b - beam + 540) % 360) - 180);
      glow[i] = (within && dAng < 3.5) ? 1 : Math.max(0.22, glow[i] * 0.985);
      if (!within) return;
      inScan++;
      const xy = P(b, r * px);
      const x = xy[0], y = xy[1];
      const on = i === personSel;
      const halo = g.createRadialGradient(x, y, 0, x, y, 16);
      halo.addColorStop(0, "rgba(255,204,0," + (0.50 * glow[i]) + ")");
      halo.addColorStop(1, "rgba(255,204,0,0)");
      g.fillStyle = halo; g.beginPath(); g.arc(x, y, 16, 0, 2 * Math.PI); g.fill();
      g.beginPath(); g.arc(x, y, on ? 5 : 4, 0, 2 * Math.PI);
      g.fillStyle = on ? "#1a1a1a" : "#7a6000"; g.fill();
      g.strokeStyle = "#FFCC00"; g.lineWidth = 2; g.stroke();
      g.fillStyle = on ? "#000" : "#595959";
      g.font = (on ? "700 " : "600 ") + "11px system-ui,sans-serif";
      g.fillText(p.n + " " + r.toFixed(1) + "m", x + 9, y - 5);
    });

    if (radarInfo) {
      const hidden = PERSONS.length - inScan;
      radarInfo.textContent = lo + "\u00b0 to " + hi + "\u00b0 \u00b7 " + inScan + " in scan" +
        (hidden ? " \u00b7 " + hidden + " outside" : "") +" \u00b7 " +
        (sweeping() ? "sweeping" : "tracking");
    }
  }

  function radarFrame() { drawRadar(); requestAnimationFrame(radarFrame); }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", () => { mountRadar(); radarFrame(); });
  } else {
    mountRadar(); radarFrame();
  }
})();
</script>
'''

if "</head>" not in html:
    sys.exit("no </head> in the extracted page")

html = html.replace("</head>", MOCK + "\n</head>", 1)

io.open(out, "w", encoding="utf-8", newline="\n").write(html)
print("wrote", out, len(html), "bytes")
