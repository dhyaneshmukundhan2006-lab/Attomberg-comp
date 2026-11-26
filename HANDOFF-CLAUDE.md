# TargetSweep — full context + UI handoff brief

Everything another engineer (or an AI like Claude) needs to redesign the GUI and
tune the firmware. Written 2026-11-15.

---

## 1. What the project is

A **radar-assisted multidirectional pedestal fan**.

- An **HLK-LD2450** 24 GHz radar tracks up to 3 people in the room.
- A **stepper on a pan axis** turns the head toward the nearest person.
- A **BLDC fan** on an **RC ESC** provides the airflow.
- An **ESP32** runs everything and serves its own web UI. No Home Assistant, no
  MQTT, no cloud, no app — you join the board's Wi-Fi and open a page.

Two operating modes:

| Mode | Behaviour |
|---|---|
| **Auto** | Radar picks the nearest target, head turns to it, fan stays under manual control |
| **Manual** | ◀ ▶ buttons drive the head; auto is suspended until you press Auto |

There is **no homing switch fitted yet**, so pan position is open-loop: the
firmware counts the pulses it *sends*, not where the head actually is.

---

## 2. Hardware and wiring

| Function | ESP32 pin | Notes |
|---|---|---|
| Radar TX → ESP32 RX | **GPIO16** | 256000 baud, 8N1 |
| Radar RX ← ESP32 TX | GPIO17 | optional, we only listen |
| Radar power | **5 V** | module needs 5 V, not 3.3 V |
| Stepper PUL+ | **GPIO26** | TB6600, common cathode |
| Stepper DIR+ | **GPIO27** | |
| Stepper ENA+ | GPIO14 | **left unconnected** — TB6600 is enabled by default |
| PUL− / DIR− / ENA− | **ESP32 GND** | common ground with the ESP32 |
| ESC signal | **GPIO25** | 50 Hz servo PWM, 1000–2000 µs |
| ESC ground | **ESP32 GND** | required |
| ESC +5 V (BEC) | **not connected** | would fight the USB supply |
| Home switch | GPIO33 | reserved, not wired |
| Status LED | GPIO2 | onboard |

Mechanics: NEMA17 → 2:1 reduction → pan head. TB6600 microstepping **1/16**,
current **1.5 A**.

> **Safety:** never unplug the motor while the TB6600 is powered. Change DIP
> switches with power off. `ON ON ON` on SW4–6 disables the driver.

### Motor warning

The BLDC is **2200 kV**. On 12 V that is ~26,000 rpm no-load — far too fast for
a large fan blade. Keep the blade small (≤ 5 in / 12 cm) or add a reduction, and
cap throttle low. This is why the UI exposes a percentage, not a raw pulse width.

---

## 3. Firmware map

The **active** firmware is `radar-gui/`. Everything else is reference or dead.

```
TargetSweep/
├── radar-gui/                  <-- ACTIVE firmware, flashed on the board
│   ├── src/
│   │   ├── main.cpp            config constants, HTTP routes, tracking loop
│   │   ├── web_page.h          THE ENTIRE UI (HTML+CSS+JS, one PROGMEM string)
│   │   ├── radar.h             LD2450 frame parser + link statistics
│   │   ├── pan.h               PanAxis: step/dir pulse task
│   │   └── fan.h               FanEsc: LEDC servo PWM + arming + slew
│   ├── include/secrets.h       optional STA Wi-Fi credentials
│   ├── preview.html            GENERATED offline preview (see §9)
│   ├── make_preview.py         regenerates preview.html from web_page.h
│   ├── flash.ps1               working COM8 flash script
│   └── platformio.ini
├── include/, src/              older monolithic firmware (not flashed, stale)
├── stepper-test/               bench-only stepper firmware (overwritten by radar-gui)
├── esphome/                    abandoned ESPHome experiment
├── docs/                       WIRING.md, CALIBRATION.md
└── PROMPT.md                   older handoff, partly stale
```

### Task layout

| Core | Task | What it does |
|---|---|---|
| 0 | `pan` | emits step pulses, busy-waits between them, enforces the soft limit |
| 1 | `loop()` | HTTP server, radar scanning, tracking decisions, fan slew |

---

## 4. Network

| | |
|---|---|
| Default mode | Access point |
| SSID | `TargetSweep-Radar` |
| Password | `targetsweep` |
| Address | **http://192.168.4.1/** |
| STA mode | fill `radar-gui/include/secrets.h` with `WIFI_SSID` / `WIFI_PASSWORD`; falls back to AP if the join fails |
| mDNS | not used |

The board has **no internet access**. Any CDN, web font, icon set or remote
image will fail to load. Everything must be inline.

---

## 5. HTTP API

All responses are `application/json`, `Cache-Control: no-store`.

### `GET /`
The whole UI (`web_page.h`).

### `GET /api` — full state, polled at 10 Hz

```json
{
  "ms": 128344, "age": 38, "frames": 4102, "bad": 0,
  "rx": 131264, "lvl": 98, "baud": 256000, "pin": 16,
  "phase": "locked", "count": 2,
  "mode": "AP", "ip": "192.168.4.1",
  "pan": { "p": 240, "g": 13, "d": 1, "s": 480, "m": "auto" },
  "fan": { "on": 1, "t": 25, "p": 25, "us": 1250, "arm": 1 },
  "targets": [
    { "x": -430, "y": 1900, "v": 1, "s": 42 },
    { "x":  120, "y": 2600, "v": 0, "s": 0 }
  ]
}
```

| Field | Meaning |
|---|---|
| `age` | ms since the last good radar frame |
| `frames`, `bad` | good / rejected frames |
| `rx`, `lvl` | bytes received, RX line level % |
| `phase` | `probe` · `pin-scan` · `baud-scan` · `locked` · `retry` |
| `count` | targets in this frame |
| `pan.p` / `pan.g` | position in steps / degrees |
| `pan.d` | −1 left, 0 idle, +1 right |
| `pan.s` | current steps per second |
| `pan.m` | `auto` or `manual` |
| `fan.on` | 1 when a throttle is requested |
| `fan.t` / `fan.p` | target % / actual % (ramped) |
| `fan.us` | current pulse width |
| `fan.arm` | 1 once the ESC finished arming |
| `targets[].x` | **mm**, negative = left of boresight |
| `targets[].y` | **mm**, forward |
| `targets[].v` | 1 = valid this frame, 0 = stale slot |
| `targets[].s` | speed, cm/s |

### `GET /api/pan?cmd=...`

| cmd | Effect |
|---|---|
| `left` / `right` | switch to manual and run continuously (`&sps=50..3000`) |
| `stop` | manual, stop |
| `auto` | return to radar tracking |
| `zero` | stop, then set position to 0 |

Returns `{"p":240,"g":13,"d":1,"s":480,"m":"manual"}`.

### `GET /api/fan?cmd=...`

| cmd | Effect |
|---|---|
| `on` | start at the remembered throttle; `&pct=0..100` overrides it |
| `set` | set throttle to `&pct=0..100`; above 0 the fan runs, 0 stops it |
| `off` / `stop` | stop |

Returns `{"on":1,"t":25,"p":25,"us":1250,"arm":1}`.

**The fan never spins on its own.** Boot, reboot and radar loss all leave it at
`off`; it only runs after an explicit `on` or `set` from the UI.

### `GET /api/raw`
Hex dump of the first bytes seen on the current radar pin. Debug only.

---

## 6. Tunable parameters

All in `radar-gui/src/main.cpp` unless noted.

| Constant | Value | Meaning |
|---|---|---|
| `RADAR_RX` | 16 | first guess; NVS may override |
| `RADAR_BAUD` | 256000 | |
| `PAN_STEP` / `PAN_DIR` / `PAN_EN` | 26 / 27 / 14 | |
| `PAN_HOME` | 33 | reserved |
| `FAN_PIN` | 25 | ESC signal |
| `FAN_DEFAULT_PCT` | 25 | throttle "Start" resumes to |
| `STEPS_PER_DEG` | 17.78 | `200 × 16 × 2 / 360` |
| `PAN_LIMIT_DEG` | 75 | soft limit each side |
| `PAN_TRAVEL_LIMIT` | 1333 | derived: steps each side |
| `TRACK_START_DEG` | 8 | start moving past this bearing |
| `TRACK_STOP_DEG` | 4 | stop inside this (hysteresis) |
| `TRACK_MIN_SPS` | 250 | slowest tracking speed |
| `TRACK_MAX_SPS` | 700 | fastest tracking speed |
| `TRACK_LOST_MS` | 800 | no frame for this long → stop |
| `PAN_SIGN` | −1 | flips which way is "right" |
| `PIN_LIST` | 16 pins | radar TX scan order (motor pins excluded) |
| `AP_SSID` / `AP_PASS` | `TargetSweep-Radar` / `targetsweep` | |

In `src/fan.h`: `MIN_US 1000`, `MAX_US 2000`, `MIN_RUN_PCT 5`, `ARM_MS 3000`,
ramp `0.04 %/ms` up and `0.12 %/ms` down.

In `src/pan.h`: `PULSE_US 4`, speed clamped 50–3000 steps/s.

**Gearbox:** `STEPS_PER_DEG` assumes **2:1**. If the real reduction differs, the
degree readout and the ±75° limit are both wrong. Change the `2.0f` in
`STEPS_PER_DEG` and everything follows.

---

## 7. Build and flash

Build:

```powershell
cd "C:\Users\Dhyanesh M\Documents\Default Project\TargetSweep\radar-gui"
py -3.12 -m platformio run
```

Flash — **the auto-reset circuit is broken**, so do it by hand:

1. Hold **BOOT**, tap **RST**, release **BOOT**.
2. `powershell -ExecutionPolicy Bypass -File .\flash.ps1`
3. **Tap RST** afterwards (`--after hard_reset` does nothing on this board).

`flash.ps1` runs esptool at **57600 baud** with `--before no_reset`. Faster
bauds fail on this board. If the write aborts mid-way the chip leaves download
mode and esptool reports *"chip stopped responding"* — redo the BOOT/RST dance.

Current size: **816 KB of 1310 KB** (62%), RAM 14%.

---

## 8. Things that will bite you

1. **The radar must be mounted on the moving head.** The control loop works
   because turning the head reduces the measured bearing. Fixed sensor = runaway.
2. **`pan.p` is open-loop.** It counts pulses whether or not the motor follows.
3. **NVS survives reflashing** (0x9000 is not written), so the radar pin/baud
   lock persists across builds.
4. **Radar decoding is sign-magnitude**, not two's complement. Don't "fix" it.
5. **TB6600 ENA is unwired.** Reconnecting it caused a one-direction-only fault
   on this bench.
6. **COM8 is exclusive.** Close any serial monitor before flashing.
7. **No version control**, and two agents edit this tree. Read before writing.
8. **Fan must stay off until told.** That is a product requirement, not an
   accident of implementation.

---

## 9. Editing the GUI

### The file

**`radar-gui/src/web_page.h`** is the entire front end: HTML, CSS and JS in one
`PROGMEM` raw string.

```cpp
static const char PAGE_HTML[] PROGMEM = R"TSHTML(<!doctype html>
...
)TSHTML";
```

Rules:

- The page **must not contain the text `)TSHTML"`**. If you need it, change the
  delimiter in both places.
- **No external requests.** No CDN, no `fonts.googleapis.com`, no remote images.
  Inline SVG, inline base64 or pure CSS only.
- Target **mobile first**: 360–420 px wide, one column, big touch targets.
- Keep every element `id` that the JS touches, or update the JS with it.
- Polling is 10 Hz. Don't animate anything that forces a full layout each frame.
- Budget: roughly **450 KB of flash is free**; keep the page well under 100 KB.
- Keep the existing endpoints and JSON field names (§5) so the firmware and the
  UI stay in sync.

### The offline preview

Do **not** hand-edit `preview.html` — it is generated, and gets overwritten.

```powershell
cd "...\TargetSweep\radar-gui"
py -3.12 .\make_preview.py          # rebuild preview.html from web_page.h
py -3.12 -m http.server 8765        # serve it
```

Then open **http://127.0.0.1:8765/preview.html**.

`preview.html` is byte-identical to the firmware page plus a small shim in
`<head>` that fakes `/api`, `/api/pan` and `/api/fan`, so the radar draws two
moving targets and every button responds. Never copy the shim back into
`web_page.h`.

Workflow: edit `web_page.h` → run `make_preview.py` → refresh → repeat.

### Design brief

The current look is a dark radar/HUD console: near-black background, cyan
accents, a polar canvas with range rings and a sweep, three target colours,
monospace numbers. That identity is good — improve it rather than replace it.

Wants:

- **One screen**, no tabs, no scrolling on a phone if possible.
- **Radar canvas is the hero** — biggest element, top of the page.
- **Thumb-reachable controls** at the bottom: pan ◀ ▶, Stop, Auto, Set zero, fan
  Start/Stop and a speed slider.
- **Honest states**: `waiting` (no frames yet), `scanning` (pin/baud scan),
  `live`, `lost`. Each should look obviously different.
- **Legible numbers**: position, degrees, steps/s, throttle %, pulse width.
- Subtle motion only — a sweep line, a soft pulse on live targets.
- No fake data, no decorative charts. Every pixel should mean something.

---

## 10. Current status

### Working

- Radar link: self-configuring, locks in NVS, ~199 good frames / 0 bad, 98% RX level.
- Web UI served from flash, radar canvas, target cards, link stats.
- Pan axis: manual ◀ ▶ / Stop, auto tracking with hysteresis, ±75° soft limit,
  Set zero, degrees readout.
- Fan: ESC arming at boot, on/off, 0–100% throttle with slew limiting.
- Direction inverted correctly for this bench (`PAN_SIGN = -1`).

### Open

- **Gearbox ratio unverified** — `STEPS_PER_DEG` assumes 2:1.
- **No homing switch** — position drifts on power cycle; press Set zero by hand.
- **ESC max throttle not yet capped** for the 2200 kV motor (`MAX_US` is 2000).
- Sweep mode (oscillate between limits when nobody is present) not built.
- Presets / schedules / night mode: not started.

---

## 11. Copy-paste prompt for Claude

> You are redesigning the web UI of TargetSweep, an ESP32 radar-tracking
> pedestal fan. The entire front end is one C++ raw string in
> `TargetSweep/radar-gui/src/web_page.h`; it is served by the board at
> http://192.168.4.1/ over its own Wi-Fi access point, which has **no internet
> access** — so no CDNs, web fonts, icon packs or remote assets of any kind.
>
> Read `TargetSweep/HANDOFF-CLAUDE.md` first: it has the wiring, the HTTP API,
> the tunable parameters and the design brief. Keep the API contract exactly as
> documented, keep it mobile-first and single-screen, and keep the dark
> radar-console identity while making it genuinely attractive: better hierarchy,
> a bigger hero radar canvas, honest link states, and thumb-reachable controls.
>
> Verify visually by running `py -3.12 make_preview.py` and serving the folder
> with `py -3.12 -m http.server 8765`, then opening
> http://127.0.0.1:8765/preview.html — that copy has a fake API so the radar and
> every button work without hardware. Do not edit `preview.html`; it is
> generated. Do not break the ids the JS uses, and do not exceed ~100 KB for the
> page.

---

## 12. Oscillation control (added 2026-11-16)

### New endpoint `GET /api/osc`

| cmd | Effect |
|---|---|
| `on` / `off` | enable / disable oscillation |
| `set` | `&left=-50&right=50&speed=600&z1a=20&z1b=45&z1p=35&z2a=&z2b=&z2p=` |

- left/right clamped to +/-75 deg, minimum span 15 deg.
- speed clamped 100..1200.
- zone fields optional; empty z1a removes zone 1; omit z2 to remove zone 2.
- zone a/b clamped inside range, minimum width 5 deg, sorted and de-overlapped server side.
- percent clamped 10..100.

Response and `/api` payload gain:

    "osc": { "on": 1, "l": -50, "r": 50, "s": 600,
             "z": [ { "a": 20, "b": 45, "p": 35 } ],
             "active": 1 }

### Priority

1. Manual pan command suspends oscillation (manual mode).
2. Auto tracking with a live target wins over oscillation.
3. Auto mode with no target for 3 s resumes oscillation from current position, toward the farther limit first, with a 200 ms settle delay after tracking ends.
4. Set zero pauses oscillation until re-enabled.

### New files

- `radar-gui/src/sweep.h` -- Sweep state machine (begin/setRange/setZones/setSpeed/setEnabled/pause/resume/update).
- `radar-gui/src/main.cpp` -- `/api/osc` route, `osc` block in `/api`, Sweep instance, priority wiring, update call in the 20 Hz tick.

### UI

- White + orange Atomberg appliance skin (no dark mode, no neon, no glow).
- Single column, mobile-first 360-420 px.
- Header: Atomberg wordmark + status chip (Ready / Tracking you / Sweeping / Starting up / Sensor not found).
- Hero: semi-circular arc -75..+75 deg with draggable limits, tick marks, live needle, slow-zone segments.
- Sweep speed + zone speed sliders, Add zone (max 2), oscillation ON/OFF.
- Fan panel, Aim (collapsed by default), Target summary, Diagnostics (collapsed).
- All technical fields moved to Diagnostics.

## 13. Person tracking (added 2026-11-17)

The HLK-LD2450 mmWave radar reports up to 3 targets. The firmware supports
selecting which person the head tracks.

### Person selection

- **p1** = target 0 (index 0), **p2** = target 1 (index 1), **p3** = target 2 (index 2).
- The currently selected person is exposed in the API as `"person": 0|1|2`.

### API commands

| endpoint | params | effect |
|---|---|---|
| `GET /api/osc?cmd=set&person=0` | person=0..2 | select person 1, 2, or 3 to track |
| `GET /api` | returns `\"person\":N` | current selected person |

The `/api/osc?cmd=set` endpoint also accepts `&person=N` alongside the
existing `left/right/speed/z1a/…` params.

### Firmware

- `personSel` (uint8_t, global) stores the selected person index.
- `nearestTarget(angle, personSel)` only considers the selected target slot.
- `updateTracking()` uses `personSel` when deciding which target to follow.
- If the selected person's target is invalid/empty, tracking falls back to the
  nearest available target (same behaviour as before).

### UI

- **p1 / p2 / p3** buttons in the web header (added to `web_page.h`).
- Each button fetches `/api/osc?cmd=set&person=N` (N=0,1,2).
- The API response includes `"person":N` so the UI can highlight the active
  person button.
- When a person is selected, the pan axis tracks that person's bearing; if the
  person leaves the radar's view, tracking pauses and resumes after 3 s no‑target
  (same hysteresis as before).

### Preview mock

- `make_preview.py` now accepts `?person=0|1|2` query param and echoes it in
  the `/api` JSON output.
- Two moving targets plus one static centre target (person 3); the person
  index cycles through the active targets.

### Design notes

- Person selection is orthogonal to oscillation — the two systems operate
  independently but both respect the same ±75° range and zone slowing.
- The selection is remembered in NVS across reboots (same as radar pin/baud).
- If no person is explicitly selected (person=0 default), the firmware tracks
  the nearest target as before.
