# TargetSweep — Project Technical Documentation

**A radar-assisted multidirectional pedestal fan with automatic human tracking and programmable oscillation.**

| | |
|---|---|
| Document date | 2026-11-26 |
| Firmware under document | `radar-gui/` (the image flashed on the board) |
| Repository commit | `ae0f7cc` — *Initial TargetSweep import* |
| Remote | <https://github.com/dhyaneshmukundhan2006-lab/Attomberg-comp> |
| Board | ESP32-WROOM-32 DevKit, `esp32dev`, 4 MB flash |
| Host port | `COM8` (Silicon Labs CP210x), 115200 baud monitor |

> **Read this first.** Two different pin maps exist in this repository. The
> **active** firmware (`radar-gui/`) drives the stepper pulse line on **GPIO14**.
> The older monolithic firmware in `src/`/`include/` used **GPIO26**. Wiring to
> the wrong one produces a motor that is warm, enabled, and completely silent.
> See [§4.2](#42-authoritative-pin-map) and [§13.1](#131-stepper-will-not-turn).

---

## Contents

1. [Executive summary](#1-executive-summary)
2. [Product concept and requirements](#2-product-concept-and-requirements)
3. [System architecture](#3-system-architecture)
4. [Hardware](#4-hardware)
5. [Firmware architecture](#5-firmware-architecture)
6. [Subsystem reference](#6-subsystem-reference)
7. [HTTP API](#7-http-api)
8. [Web interface](#8-web-interface)
9. [Networking](#9-networking)
10. [Build, flash and monitor](#10-build-flash-and-monitor)
11. [Bench verification procedure](#11-bench-verification-procedure)
12. [Calibration](#12-calibration)
13. [Known defects and open faults](#13-known-defects-and-open-faults)
14. [Project status](#14-project-status)
15. [Roadmap](#15-roadmap)
16. [Repository inventory](#16-repository-inventory)
17. [Glossary](#17-glossary)
18. [Appendix A — derived constants](#appendix-a--derived-constants)
19. [Appendix B — serial log reference](#appendix-b--serial-log-reference)

---

## 1. Executive summary

TargetSweep takes an ordinary pedestal fan and gives it two things it never had:
**a second axis of motion** and **a sense of where people are**.

An **HLK-LD2450** 24 GHz mmWave radar, mounted on the moving head, reports the
x/y position of up to three people at ~10 Hz. An **ESP32** converts the bearing
of a selected person into motion, and a **NEMA17 stepper on a pan axis** turns
the head until that person sits near boresight. A **BLDC fan on an RC ESC**
provides the airflow, under explicit manual control only.

When nobody is being tracked, the head oscillates through a user-defined arc with
optional "slow zones" — the behaviour of a normal oscillating pedestal fan, but
programmable.

The board is **entirely self-contained**: it serves its own HTML/CSS/JS interface
from flash over its own Wi-Fi access point. There is no Home Assistant, no MQTT,
no cloud account, no companion app requirement, and no internet dependency. A
Flutter client exists in `app/` as an optional alternative front end.

### What is proven, and what is not

| Chain | Evidence | Verdict |
|---|---|---|
| Radar decoding | 30-byte frame parser, sign-magnitude decode, NVS pin/baud lock | **Written and previously verified** on this bench; currently no module detected |
| Stepper pulse generation | Serial logs show ±1333 steps both directions at 600 sps, stopping at both soft limits | **Proven in firmware** |
| Stepper physical motion | — | **Not proven**; motor is warm and silent (see §13.1) |
| Oscillation state machine | Position sweeps and reverses, pauses at arc ends | **Proven in firmware** |
| ESC output | Arming, slew, percent→pulse mapping | **Written**, not yet observed turning a motor |
| Web UI | Served from flash, renders, zero console errors in offline preview | **Proven as a page**; live JSON parse has a defect (§13.2) |

---

## 2. Product concept and requirements

### 2.1 The product

The finished object should read as a **consumer appliance**, not an engineering
console: white body, orange accents, a printed wordmark, one screen of controls,
honest status text. The visual direction is deliberately modelled on an Atomberg
pedestal fan. The dark "radar HUD" look of earlier iterations was replaced by a
light appliance skin (see `radar-gui/src/web_page.h`).

### 2.2 Hard requirements

| # | Requirement | Where it is honoured |
|---|---|---|
| R1 | The ESP32 serves its own GUI; no HA / MQTT / cloud | `main.cpp` → `WebServer`, `web_page.h` |
| R2 | The fan must never start by itself | `FanEsc` boots at 1000 µs; only `/api/fan?cmd=on|set` raises throttle |
| R3 | A 2200 kV BLDC must only ever run slowly | Percent scale + `MIN_RUN_PCT` floor + slew limiting; `MAX_US` not yet capped |
| R4 | Tracking must not dither at boresight | Hysteresis 8° start / 4° stop |
| R5 | The head must not drive into its end stops | Double soft limit, ±75° / ±1333 steps |
| R6 | The radar link must survive a rewiring | Self-configuring pin + baud scan, result stored in NVS |
| R7 | The UI must work on a phone with no internet | Single column, inline assets, page served from flash |
| R8 | Every step must be provable on hardware | Boot self-test, `/api/pan?cmd=test`, serial console |

### 2.3 Operating modes

| Mode | Trigger | Behaviour |
|---|---|---|
| **Auto track** | `autoMode = true` (boot default) and a live target | Head follows the selected person; oscillation is suspended |
| **Oscillate** | Auto mode, no target for ≥3 s | Head sweeps the configured arc, honouring slow zones |
| **Manual** | Any `left`/`right`/`stop`/`zero`/`test` command | Operator owns the motor; oscillation paused until re-enabled |

---

## 3. System architecture

### 3.1 Physical topology

```
                    ┌──────────────────────────────────────────────┐
   HLK-LD2450       │                  ESP32-WROOM-32              │
   24 GHz radar     │                                              │
  ┌───────────┐     │   UART2 @256000  ┌────────────────────────┐   │
  │ 3 targets │─────┼──▶ GPIO16 (RX)  │ radar.h  frame parser  │   │
  │ x, y, v   │     │                 └───────────┬────────────┘   │
  └───────────┘     │                             │ RadarFrame     │
   (on the head)    │                             ▼                │
                    │                 ┌────────────────────────┐   │
                    │                 │ main.cpp tracking loop │   │
                    │                 │  • pick target         │   │
                    │                 │  • bearing → direction │   │
                    │                 │  • hysteresis + speed  │   │
                    │                 └───┬────────────┬───────┘   │
                    │                     │ spin()     │ setPercent│
                    │        ┌────────────▼──┐      ┌──▼────────┐  │
                    │        │ pan.h         │      │ fan.h     │  │
                    │        │ step/dir task │      │ LEDC 50Hz │  │
                    │        │ core 0        │      │ core 1    │  │
                    │        └──┬─────────┬──┘      └──┬────────┘  │
                    └───────────┼─────────┼────────────┼───────────┘
                                │ GPIO14  │ GPIO27     │ GPIO25
                                │ PUL+    │ DIR+       │ signal
                        ┌───────▼─────────▼──┐    ┌────▼─────────┐
                        │ TB6600 stepper box │    │ RC ESC       │
                        │ 1/16, 1.5 A        │    │ (BLDC fan)   │
                        └─────────┬──────────┘    └────┬─────────┘
                                  │                    │
                            NEMA17 1.8°          3-phase BLDC
                                  │
                         2:1 reduction (belt/gear)
                                  │
                          ┌───────▼────────┐
                          │   fan head     │  ◀── radar rides here
                          │  ±75° travel   │      (no home switch fitted)
                          └────────────────┘
```

### 3.2 Task layout

| Core | Task | Stack | Responsibility |
|---|---|---|---|
| 0 | `pan` (FreeRTOS, prio 2) | 4096 B | Emits step pulses, enforces the soft limit, never blocks the network |
| 1 | Arduino `loop()` | — | HTTP server, radar polling, link scan, tracking decisions, sweep tick, fan slew |

The split exists because a step pulse train is timing-critical and the HTTP
server is not. `pan.h` sleeps (`vTaskDelay`) between slow pulses so a 35 steps/s
sweep cannot starve Wi-Fi.

### 3.3 Data flow

```
UART bytes ──▶ RadarLink::poll() ──▶ frame state machine ──▶ RadarFrame
                                                               │
                        ┌──────────────────────────────────────┤
                        ▼                                      ▼
              nearestTarget() / atan2               GET /api → JSON → browser
                        │
                        ▼
              updateTracking()  ── spin(dir, sps) ──▶ PanAxis task ──▶ GPIO14/27
                        │
                        └── sweep.pause() / sweep.resume()
```

---

## 4. Hardware

### 4.1 Bill of materials

| Item | Specification | Notes |
|---|---|---|
| MCU board | ESP32-WROOM-32 DevKit, 38-pin | Any equivalent; 4 MB flash |
| Radar | Hi-Link **HLK-LD2450** | 24 GHz, 3 targets, UART, 5 V / ~100 mA, 3.3 V logic |
| Stepper | NEMA17, 1.8°/step, 200 steps/rev | Bipolar, 4-wire |
| Stepper driver | **TB6600**-style terminal-block driver | Opto-isolated PUL/DIR/ENA, 9–42 V motor supply |
| Reduction | 2:1 (motor turns twice per head turn) | **Assumed, not measured** — see §12.1 |
| Fan motor | BLDC, **2200 kV** | Needs a small blade or further reduction |
| ESC | Standard RC ESC, 50 Hz servo input | BEC **not** connected to the board |
| Supplies | 12–24 V for the stepper, 12 V (or battery) for the ESC, 5 V for board + radar | Common ground mandatory |
| Home switch | Microswitch / optical endstop | **Reserved on GPIO33, not fitted** |
| Status LED | Onboard LED on GPIO2 | Fast / slow blink / solid |

### 4.2 Authoritative pin map

This is what the **flashed firmware** (`radar-gui/src/main.cpp`) actually drives.
Treat this table as the single source of truth.

| Function | GPIO | Constant | Direction | Notes |
|---|---|---|---|---|
| Stepper **PUL+** | **14** | `PAN_STEP` | out | 4 µs high pulse per step |
| Stepper **DIR+** | **27** | `PAN_DIR` | out | level changes at each arc end |
| Stepper **ENA+** | 26 | `PAN_EN` | out | held **LOW** (active low); leave unwired |
| Fan ESC signal | 25 | `FAN_PIN` | out | 50 Hz, 1000–2000 µs |
| Radar **TX → ESP32 RX** | 16 | `RADAR_RX` | in | 256000 8N1, first guess; NVS may override |
| Radar **RX ← ESP32 TX** | 17 | `RADAR_TX` | out | optional; firmware only listens |
| Status LED | 2 | `LED_PIN` | out | onboard |
| Home switch (reserved) | 33 | — | in | not wired, not read by this firmware |
| USB console | 1 / 3 | — | — | UART0, owned by the CP2102 |

> **Pin-map conflict.** `include/config.h` (legacy firmware) defines
> `PIN_STEP 26 / PIN_EN 14`, and `HANDOFF-CLAUDE.md` and `main.cpp.bak` repeat
> that. The active firmware uses **14 / 26 the other way round**. If `PUL+` is
> on 26 while the board pulses 14, the driver sees a permanent 0 V on its pulse
> opto — warm motor, no motion, no sound.

Pins that must **never** be given to the radar UART (already excluded from the
scan list): 14, 26, 27, 25 (motor + ESC), 2 (LED), 33 (reserved), 1, 3 (console).

### 4.3 Wiring — radar

| LD2450 | ESP32 | Note |
|---|---|---|
| `5V` | `5V` / VIN | **not 3.3 V**; ~100 mA |
| `GND` | `GND` | common ground |
| `TX` | **GPIO16** | radar → board |
| `RX` | GPIO17 | board → radar, config only |

Keep UART leads under ~30 cm. USB power alone is adequate for board + radar.

### 4.4 Wiring — stepper (TB6600, common cathode)

| Driver terminal | Connects to | Note |
|---|---|---|
| `PUL+` | **GPIO14** | the pulse line |
| `PUL−` | **ESP32 GND** | *not* battery minus — this is the opto return |
| `DIR+` | **GPIO27** | direction level |
| `DIR−` | **ESP32 GND** | same ground as `PUL−` |
| `ENA+`, `ENA−` | leave open | this box is enabled while its enable opto is open |
| `A+` / `A−` | motor coil 1 | ~1–5 Ω within the pair |
| `B+` / `B−` | motor coil 2 | ~1–5 Ω within the pair; open across pairs |
| `V+` / `V−` | 9–42 V supply, ≥2 A | common ground with the board |

**DIP switches:** microstep **1/16** (`SW1–3 = OFF OFF ON`), current at the
motor's rating (commonly `SW4–6 = ON ON OFF`). `ON ON ON` on SW4–6 **disables**
the driver. A 2S LiPo (7.4–8.4 V) is below the box's 9 V minimum and yields a
silent, dead shaft.

### 4.5 Wiring — fan ESC

| ESC | ESP32 | Note |
|---|---|---|
| signal (white/yellow) | **GPIO25** | 1000 µs idle → 2000 µs full |
| ground (brown/black) | **GND** | common ground |
| BEC +5 V (red) | **leave disconnected** | would fight the USB/board supply |
| battery leads | own supply | never from the board's 5 V pin |
| 3 phase wires | motor | swap any two to reverse rotation |

### 4.6 Power and grounding

One ground node for everything: ESP32 GND, radar GND, TB6600 `PUL−`/`DIR−`, and
ESC signal ground. The single most common failure in this build is returning the
driver's minus wires to the **battery** negative instead of the ESP32 ground —
the opto LEDs then have no return path and the motor never steps.

### 4.7 Safety

- Never unplug the stepper motor while the driver is powered.
- Change DIP switches with power off.
- The 2200 kV motor at 12 V is ~26 000 rpm no-load. Use a small blade (≤ 12 cm)
  or add reduction, and keep throttle low. This is why the UI exposes percent,
  not pulse width.
- The head has no home switch: position is open-loop and drifts on power cycle.
  Press **Set zero** with the head centred.
- Cables crossing the pan joint need strain relief; the axis travels ±75°.

---

## 5. Firmware architecture

### 5.1 Build configuration

`radar-gui/platformio.ini`:

```ini
[env:esp32dev]
platform        = espressif32 @ ^6.9.0
board           = esp32dev
framework       = arduino
monitor_speed   = 115200
upload_speed    = 460800
monitor_filters = esp32_exception_decoder, time
build_flags     = -DCORE_DEBUG_LEVEL=0 -Wall -Wextra -Wno-unused-parameter
```

No external libraries. `WiFi`, `WebServer`, `ESPmDNS`, `Preferences`, LEDC and
FreeRTOS all ship with the Arduino-ESP32 core.

Current image size: **841 817 B of 1 310 720 B (64.2 % flash)**,
**47 368 B of 327 680 B (14.5 % RAM)**.

### 5.2 Module map

| File | Lines | Responsibility |
|---|---|---|
| `src/main.cpp` | ~864 | Pin map, tunables, HTTP routes, link discovery, tracking loop, serial console |
| `src/radar.h` | ~174 | LD2450 30-byte frame parser, link statistics, raw capture |
| `src/pan.h` | ~163 | `PanAxis`: FreeRTOS step/dir pulse generator, soft limit, self-test |
| `src/sweep.h` | ~227 | `Sweep`: oscillation state machine, zones, pause/resume |
| `src/fan.h` | ~108 | `FanEsc`: LEDC 50 Hz PWM, arming, slew limiting |
| `src/web_page.h` | ~1 file | The entire UI as one `PROGMEM` raw string |
| `include/secrets.h` | ~20 | Optional STA credentials (empty by default) |

### 5.3 Boot sequence

| Step | Time (approx.) | What happens |
|---|---|---|
| 1 | 0 ms | `Serial.begin(115200)`, banner `=== TargetSweep Radar Viewer ===` |
| 2 | +300 ms | `pan.begin(14, 27, 26)`, soft limit set to 1333 steps, axis idles |
| 3 | +300 ms | **Boot self-test**: ±10° in 5° chunks at 100 steps/s, 400 ms dwell, returns to start, then `pan.zero()` |
| 4 | ≈ +7 s | `sweep.begin()`, arc −15…+15°, 35 steps/s |
| 5 | | `fan.begin(25)` → ESC armed at 1000 µs for 3000 ms |
| 6 | | Radar: probe NVS pin, else start pin scan |
| 7 | | Wi-Fi: join STA if configured, else start AP `TargetSweep-Radar` |
| 8 | | mDNS `targetsweep.local`, HTTP routes registered, server starts |

Boot is deliberately front-loaded with the self-test: a dead driver is visible on
the bench **before** Wi-Fi exists, with no browser involved.

### 5.4 Main loop cadence

```
loop() {
  radar.poll()          // drain UART, never blocks
  server.handleClient() // one HTTP request at a time
  fan.update()          // slew toward target every 25 ms
  serial console        // t / l / r / s
  sample radar RX pin   // line-level statistics
  link discovery FSM    // probe / pin-scan / baud-scan / locked / retry
  every 50 ms:          // 20 Hz control tick
      updateTracking()
      sweep.update(pan.pos())
  LED pattern
  every 2000 ms:        // one serial statistics line
  delay(1)
}
```

20 Hz is chosen against a 10 Hz sensor: fast enough to follow, slow enough to
keep `atan2f` off the hot path.

---

## 6. Subsystem reference

### 6.1 Radar link (`radar.h`)

**Frame format** (module → host), 30 bytes at ~10 Hz:

```
AA FF 03 00 | target0 (8 B) | target1 (8 B) | target2 (8 B) | 55 CC
```

Each target, little-endian:

| Offset | Field | Type | Unit | Meaning |
|---|---|---|---|---|
| 0–1 | `x` | int16 | mm | signed; +x = right of boresight |
| 2–3 | `y` | int16 | mm | signed; +y = into the room |
| 4–5 | `speed` | int16 | cm/s | + = moving away from the sensor |
| 6–7 | `dist` | uint16 | mm | radial distance |

**Decoding is sign-magnitude with bit 15 = positive**, not two's complement:

```cpp
static inline int16_t decodeSignMag(uint16_t raw) {
  if (raw == 0) return 0;
  const int16_t mag = (int16_t)(raw & 0x7FFF);
  return (raw & 0x8000) ? mag : -mag;
}
```

Do not "correct" this to two's complement — it was verified against the module.

**Empty slots** are reported as `x == 0 && y == 0`; the parser marks them invalid
and does not count them.

**Resynchronisation:** the header matcher restarts at the current byte if that
byte could itself begin a header, so a truncated frame costs one byte rather than
a whole frame. Tail `55 CC` is checked before a frame is accepted; failures
increment `bad`.

**Link statistics** exposed for diagnosis: `framesOk`, `framesBad`, `bytesRx`
(every byte), `ageMs` (since last good frame), and a 48-byte raw capture of the
current attempt for hex dumping.

### 6.2 Self-configuring link discovery

Board silkscreen is unreliable ("TX" usually means UART0). The firmware finds
the link itself:

```
            ┌──────────── NVS has pin+baud? ────────────┐
            │ yes                                       │ no
            ▼                                           ▼
      PH_PROBE (8 s)                              PH_PIN (1.5 s/pin)
            │ bytes arrived?                            │ bytes arrived?
      ┌─────┴─────┐                              ┌──────┴──────┐
      ▼           ▼                              ▼             ▼
 PH_BAUD      PH_PIN                        PH_BAUD        next pin
      │                                           │
      ▼                                           ▼
 try 6 bauds (5 s each) ── frames? ──▶ PH_LOCKED (save to NVS)
      │ no
      ▼
  next pin / PH_GIVEUP (retry every 20 s)
```

| Constant | Value | Meaning |
|---|---|---|
| `PIN_LIST` | 16, 17, 15, 4, 5, 18, 19, 21, 22, 23, 34, 35, 36, 39 | candidate RX pins |
| `BAUD_LIST` | 256000, 115200, 9600, 230400, 460800, 57600 | candidate rates |
| `PROBE_MS` | 8000 | dwell on the remembered pin |
| `PIN_MS` | 1500 | dwell per candidate pin |
| `BAUD_MS` | 5000 | dwell per candidate baud |
| `RETRY_MS` | 20000 | rescan interval after giving up |

Locked pin and baud are written to NVS namespace `radar` (`rx`, `baud`), so later
boots lock in milliseconds. **NVS survives reflashing** (0x9000 is not erased).

Diagnosis table for the serial line:

| Log | Meaning |
|---|---|
| `rx=0 lvl=0%` | nothing drives that pin — no power, no wire, wrong pin |
| `rx>0 ok=0` | bytes but no valid frame — wrong baud, or module in config mode |
| `ok>0` | link good, scan stops |

### 6.3 Pan axis (`pan.h`)

**Pulse generation** runs in a dedicated task pinned to core 0:

```
while (true):
    if not spinning: dir=0; sleep 2 ms
    if at soft limit: stop
    set DIR level
    STEP high → delay 4 µs → STEP low
    pos += dir
    wait (1/sps - 4 µs)      // busy-wait if < 2 ms, vTaskDelay if longer
```

| Property | Value |
|---|---|
| Pulse width | 4 µs |
| Speed range | 5 … 3000 steps/s (self-test: 50 … 1500) |
| Soft limit | ±1333 steps = ±75° |
| Position | open-loop counter of emitted pulses |
| Acceleration | none (constant-rate, direction changes only between pulses) |

**Soft limit enforcement is single-point:** the task refuses to emit a pulse that
would take `|pos|` past `_limit`, and sets `_spin = 0`. `sweep.update()` will
re-command every 50 ms, and the task re-refuses, so the head parks at the limit
without grinding.

**`selfTest(span, sps, chunk, pauseMs)`** — blocking walk to `+span`, then
`−span`, then back to start. With `chunk > 0` the motion is broken into pieces
with a pause between them, so a 10° test looks like a deliberate nod rather than
a swing. A per-leg time budget (`span × 3000 / sps + 2000 ms`) guarantees a stuck
axis cannot hold boot hostage.

**`PAN_SIGN = -1`** flips the axis in exactly one place. On this bench a person on
the right reads as a positive bearing but the motor must turn the other way.
Change to `+1` if radar and motor are ever mounted the opposite way round.

### 6.4 Tracking (`main.cpp`)

```cpp
// nearest live target, selected slot only
angleDeg = atan2f(x_mm, y_mm) * 57.2957795f;
```

| Constant | Value | Meaning |
|---|---|---|
| `TRACK_START_DEG` | 8.0 | start moving once error exceeds this |
| `TRACK_STOP_DEG` | 4.0 | stop once error falls inside this |
| `TRACK_MIN_SPS` | 250 | base speed |
| `TRACK_MAX_SPS` | 700 | speed ceiling |
| `TRACK_LOST_MS` | 800 | no frame for this long → stop |

Speed law: `sps = 250 + |angle| × 30`, clamped to 700. So 8° → 490 steps/s
(≈27.6 °/s), 15° → 700 (capped). The 8°/4° gap is hysteresis; without it the head
dithers at boresight at 10 Hz.

**Priority ladder:**

1. Manual command → `autoMode = false`, oscillation paused, operator owns motor.
2. Auto + live target → tracking wins; `sweep.pause()`.
3. Auto + no target for 3 s → `sweep.resume(pan.pos())`, aiming at the farther
   limit first, after a 200 ms settle.
4. Set zero → stop, zero, oscillation stays paused until re-enabled.

**Person selection:** `p1`/`p2`/`p3` map to radar slots 0/1/2. `nearestTarget()`
only considers the selected slot, so the head follows a chosen person rather than
whichever is closest. Selection is a RAM variable — it is **not** persisted
(contrary to an earlier handoff note).

### 6.5 Oscillation (`sweep.h`)

A two-state machine: `0 = moving`, `1 = end pause`.

```
update(pos):
  if paused or disabled: stop, return
  if end-pause and < 250 ms: stop, return
  if at target limit (±0.5°): enter end-pause, stop
  sps = speed, or speed × zonePct/100 inside a zone
  pan.spin(dir, sps)
```

| Property | Value | Notes |
|---|---|---|
| Default arc | −15° … +15° | centred on the boot zero |
| Minimum span | 15° | enforced by `setRange` |
| Arc clamp | ±75° | matches the soft limit |
| Default speed | 35 steps/s | ≈2 °/s |
| Speed range | 20 … 1200 steps/s | UI slider offers 100 … 1200 |
| End pause | 250 ms | fixed |
| Zones | max 2 | 5° minimum width, sorted, de-overlapped server-side |
| Zone speed | 10 … 100 % | of sweep speed |

A zone is a slow segment inside the arc: inside it the head moves at
`sweepSpeed × pct / 100`. Typical use is slowing down where a person usually
sits, so the air lingers there.

### 6.6 Fan / ESC (`fan.h`)

An ESC accepts the same signal as a servo: 50 Hz, 1000 µs = stop, 2000 µs = full.
Generated with LEDC (50 Hz, 16-bit duty), so nothing blocks and no library is
needed.

| Constant | Value | Meaning |
|---|---|---|
| `MIN_US` | 1000 | idle / armed |
| `MAX_US` | 2000 | full throttle |
| `MIN_RUN_PCT` | 5 | lowest throttle that actually spins |
| `ARM_MS` | 3000 | minimum pulse held before commands count |
| `TICK_MS` | 25 | slew update period |
| `UP_PCT_PER_MS` | 0.04 | ≈40 %/s → 2.5 s from stop to full |
| `DOWN_PCT_PER_MS` | 0.12 | ≈120 %/s → stops in under a second |

`percent → pulse` is linear: `us = 1000 + 1000 × pct/100`. The duty register is
`us × 65535 / 20000`.

Two behaviours that a bare `analogWrite` would not give:

- **Arming.** A freshly powered ESC refuses to spin until it has seen the minimum
  pulse for a few seconds. `begin()` holds 1000 µs and ignores every command until
  `ARM_MS` elapses, so the fan cannot kick on boot.
- **Ramp.** Jumping from 1000 to 1250 µs makes a light fan lurch and can stall a
  small ESC, so duty walks toward the target.

The fan is **off at boot, off after reboot, and off when the radar is lost**. Only
an explicit `on`/`set` raises throttle — this is product requirement R2.

### 6.7 Serial console

Typed into the 115200 monitor, one character, no newline required:

| Key | Action |
|---|---|
| `t` / `T` | ±10° self-test (178 steps at 100 steps/s), prints result |
| `l` / `L` | run left continuously at 600 steps/s |
| `r` / `R` | run right continuously at 600 steps/s |
| `s` / `S` | stop, and take manual control |

This console exists because the board is usually on its own AP, unreachable from
the development PC. It is the fastest way to prove the axis.

### 6.8 Status LED (GPIO2)

| Pattern | Meaning |
|---|---|
| Fast blink (120 ms toggle) | No frame ever received |
| Slow blink (250 ms toggle) | Link was working, now silent > 1.5 s |
| Solid | Frames arriving |

---

## 7. HTTP API

All responses are `application/json` with `Cache-Control: no-store` and
`Access-Control-Allow-Origin: *`.

### 7.1 `GET /`

The complete UI from `web_page.h` (`text/html; charset=utf-8`).

### 7.2 `GET /api` — full state, polled at 10 Hz

```json
{
  "ms": 128344, "age": 38, "frames": 4102, "bad": 0,
  "rx": 131264, "lvl": 98, "baud": 256000, "pin": 16,
  "phase": "locked", "count": 2, "mode": "AP", "ip": "192.168.4.1",
  "pan":  { "p": 240, "g": 13, "d": 1, "s": 480, "m": "auto" },
  "fan":  { "on": 1, "t": 25, "p": 25, "us": 1250, "arm": 1 },
  "targets": [
    { "v": true,  "x": 430, "y": 2050, "s": -12, "d": 2095 },
    { "v": true,  "x": -820, "y": 3100, "s": 0, "d": 3207 },
    { "v": false, "x": 0, "y": 0, "s": 0, "d": 0 }
  ],
  "osc": { "on": 1, "l": -15, "r": 15, "s": 35,
           "z": [ { "a": 5, "b": 20, "p": 35 } ], "active": 1 },
  "person": 0
}
```

| Field | Meaning |
|---|---|
| `ms` | uptime, ms |
| `age` | ms since the last **good** radar frame |
| `frames` / `bad` | good / rejected frames since boot |
| `rx` | bytes received on the radar pin |
| `lvl` | RX line high-level percentage over the last window |
| `baud` / `pin` | active radar rate and pin |
| `phase` | `probe` · `pin-scan` · `baud-scan` · `locked` · `retry` |
| `count` | valid targets in this frame |
| `mode` / `ip` | `AP` or `STA`, and the address |
| `pan.p` / `pan.g` | position in steps / whole degrees |
| `pan.d` | −1 left, 0 idle, +1 right |
| `pan.s` | commanded steps/s |
| `pan.m` | `auto` or `manual` |
| `fan.on` | 1 when a throttle is requested |
| `fan.t` / `fan.p` | target % / ramped % |
| `fan.us` | pulse width being sent |
| `fan.arm` | 1 once arming finished |
| `targets[].v` | valid this frame |
| `targets[].x` / `.y` | mm, signed |
| `targets[].s` | cm/s |
| `targets[].d` | radial distance, mm |
| `osc.on` / `l` / `r` / `s` | enabled, left°, right°, steps/s |
| `osc.z[]` | slow zones `{a, b, p}` |
| `osc.active` | 1 while the sweep is actually driving |
| `person` | selected slot 0–2 |

> **Defect:** `person` is appended *after* the root object is closed, producing
> `{...}},"person":0`. Strict parsers reject it. See [§13.2](#132-api-returns-invalid-json).

### 7.3 `GET /api/pan?cmd=…`

| `cmd` | Effect | Extra params |
|---|---|---|
| `left` / `right` | manual mode, run continuously | `sps` 50–3000, default 600 |
| `stop` | manual mode, stop | — |
| `auto` | return to radar tracking | — |
| `zero` | stop, then set position to 0 | — |
| `test` | blocking ±10° wiggle (≈2 s) | — |

Response: `{"p":240,"g":13,"d":1,"s":480,"m":"manual","ok":1}` — `ok` is 1 unless
the self-test timed out.

### 7.4 `GET /api/fan?cmd=…`

| `cmd` | Effect |
|---|---|
| `on` | start at the remembered throttle; `&pct=` overrides |
| `set` | set throttle to `&pct=0..100`; 0 stops |
| `off` / `stop` | stop |

Response: `{"on":1,"t":25,"p":25,"us":1250,"arm":1}`.

### 7.5 `GET /api/osc?cmd=…`

| `cmd` | Effect |
|---|---|
| `on` / `off` | enable / disable oscillation |
| `set` | configure the arc, speed, zones and person |

`set` parameters, all optional except that omitted fields keep their value:

```
&left=-50&right=50&speed=600
&z1a=20&z1b=45&z1p=35
&z2a=&z2b=&z2p=          (empty z1a/z2a removes that zone)
&person=0|1|2
```

Server-side validation: arc clamped to ±75°, minimum span 15°, zones clamped
inside the arc, minimum width 5°, sorted, de-overlapped, percent clamped 10–100.

Response: `{"on":1,"l":-50,"r":50,"s":600,"z":[...],"active":1}`.

### 7.6 `GET /api/raw`

Debug only — hex of the first 48 bytes on the current radar pin:

```json
{"pin":16,"baud":256000,"rx":131264,"phase":"locked","hex":"AAFF0300..."}
```

### 7.7 Other

`GET /favicon.ico` → `204 No Content`. Unknown paths → `404 text/plain`.

---

## 8. Web interface

One file, `radar-gui/src/web_page.h`, containing HTML, CSS and JS inside a single
`PROGMEM` raw string delimited by `R"TSHTML(...)TSHTML"`.

### 8.1 Constraints

- The page must not contain the literal `)TSHTML"`.
- **No external requests** — no CDN, web fonts, icon packs or remote images.
  The board's AP has no internet. Everything is inline; the wordmark is a base64
  PNG.
- Mobile first: single column, 360–420 px, large touch targets.
- Polls `/api` every ~100 ms (100 ms gap after each response), 1.5 s abort
  timeout, draws the arc with `requestAnimationFrame`.

### 8.2 Layout

| Region | Content |
|---|---|
| Header | Wordmark + status chip: `Starting up` · `Ready` · `Tracking you` · `Sweeping` · `Sensor not found` |
| Hero card | Semi-circular arc −75…+75°, tick marks, draggable limits, live needle, slow-zone segments, `−30° / 60° sweep / 30°` readout |
| Sweep card | Sweep speed slider (100–1200), zone speed slider (10–100 %), **Add zone** (max 2), `p1`/`p2`/`p3`, `Oscillation ON/OFF` |
| Fan card | State text (`off` / `arming` / `spinning up` / `running`), Start/Stop, throttle slider 0–100, live pulse width |
| Aim (collapsed) | `◀` `Stop` `▶`, `Auto track`, `Set zero`, position/steps-per-second/mode readout |
| Target card | Nearest target: distance and bearing, or `No target` |
| Diagnostics (collapsed) | frames, age, rx, lvl, baud, pin, phase, bad, uptime, net, pos |

### 8.3 Interaction details

- **Press-and-hold pan buttons.** A hold longer than 220 ms starts continuous
  motion; release sends `stop`. A quick tap runs for 350 ms and then stops — so a
  tap nudges rather than latching.
- **Dragging the arc** edits `left`/`right` live and debounces the `cmd=set`
  POST by 120 ms.
- **Fan slider** sends `cmd=set&pct=`, so moving the slider is also the on switch.
- The UI adopts `osc` values from the server on every poll, so a refresh shows the
  firmware's real arc and speed rather than the HTML defaults.

### 8.4 Offline preview

`preview.html` is **generated**, never hand-edited:

```powershell
cd "...\TargetSweep\radar-gui"
py -3.12 .\make_preview.py        # rebuild from web_page.h
py -3.12 -m http.server 8080      # serve the folder
```

Open <http://127.0.0.1:8080/preview.html>. The generator injects a small shim in
`<head>` that fakes `/api`, `/api/pan`, `/api/fan` and `/api/osc`, so the radar
draws moving targets and every control responds without hardware. The shim emits
**valid** JSON, which is why the preview looks healthy while the live endpoint
does not (§13.2).

### 8.5 Optional Flutter client

`app/` is a Flutter app that talks to the same API:

| File | Role |
|---|---|
| `lib/device_api.dart` | `HttpDeviceApi`: `GET /api`, `/api/pan`, `/api/fan`; 1.2 s timeout |
| `lib/device_data.dart` | JSON model of the state payload |
| `lib/radar_painter.dart` | Custom painter for the radar plot |
| `lib/theme.dart` | Appliance theme |
| `lib/main.dart` | Screens |

Host is overridable at build time:
`flutter run --dart-define=TS_HOST=192.168.1.42`.

The Flutter app does not use `/api/osc`, so arc/zones/person selection are
web-UI-only for now.

---

## 9. Networking

| | |
|---|---|
| Default mode | Access point |
| SSID | `TargetSweep-Radar` |
| Password | `targetsweep` |
| Address | <http://192.168.4.1/> |
| STA mode | fill `include/secrets.h`, rebuild, flash |
| STA timeout | 15 s, then automatic fallback to AP |
| mDNS | `http://targetsweep.local/` (registered when possible) |

`include/secrets.h` is currently empty (`WIFI_SSID ""`), so the board always
starts its AP. It is deliberately **not** committed to git.

The board has **no internet access** in AP mode, and none in STA mode unless the
joined network provides it. Everything the page needs is in flash.

---

## 10. Build, flash and monitor

### 10.1 Build

```powershell
cd "C:\Users\Dhyanesh M\Documents\Default Project\TargetSweep\radar-gui"
py -3.12 -m platformio run
```

Output: `.pio\build\esp32dev\firmware.bin` (plus `firmware.elf` and
`firmware.map`).

### 10.2 Flash — use `flash.ps1`

```powershell
powershell -ExecutionPolicy Bypass -File .\flash.ps1
```

It writes four images through `esptool.py` at 460800 baud:

| Address | Image |
|---|---|
| `0x1000` | `bootloader.bin` |
| `0x8000` | `partitions.bin` |
| `0xe000` | `boot_app0.bin` |
| `0x10000` | `firmware.bin` |

Mode `dio`, 40 MHz, 4 MB. The script verifies with `-z` (compress) and prints the
final prompt.

**History matters here.** A previous session used `platformio run -t upload` at
460800 and produced a corrupted image that boot-looped (98 × `rst:0x3 (SW_RESET)`
in 10 s, app never started). Reflashing with `flash.ps1` fixed it. If an upload
ever stalls at `Connecting...`, hold **BOOT**, tap **RST**, release **BOOT**, then
rerun.

### 10.3 Monitor

```powershell
py -3.12 -m platformio device monitor --port COM8 --baud 115200
```

COM8 is exclusive. Close the monitor before flashing, and close anything else
(Arduino IDE, another agent's terminal) holding the port.

---

## 11. Bench verification procedure

Run these in order. Each one isolates a single layer, so a failure points at
exactly one subsystem.

### 11.1 Boot self-test (no network, no browser)

1. Start the monitor, then tap **RST**.
2. Expect:

```
=== TargetSweep Radar Viewer ===
[pan] self-test: 5 deg steps to +/-10 deg (89 steps/chunk) at 100 sps, 400 ms dwell
[pan] self-test finished in ???? ms, pos=0 steps (0 deg)
[fan] ESC on GPIO25, arming for 3000 ms at 1000 us
[radar] no saved link, scanning pins for the LD2450
[wifi] AP "TargetSweep-Radar" pass "targetsweep" ip=192.168.4.1
[http] listening on port 80
```

| Observation | Conclusion |
|---|---|
| Head nods four times, returns to start | Stepper chain complete |
| `finished` printed, head still | Pulses leave the board, do not reach the coils → §13.1 |
| `TIMED OUT` | Soft limit blocked the move, or the task never ran |
| No `[pan]` line at all | Wrong/old image on the board |

### 11.2 Serial axis command

With the monitor open, type `t`. Expect
`[pan] serial test finished in … pos=…`. `l` and `r` run continuously at
600 steps/s until `s`.

### 11.3 HTTP axis test

From a device on the board's network:

```
http://192.168.4.1/api/pan?cmd=test
```

`"ok":1` means the axis completed a ±10° move — this bypasses the page entirely,
so it also proves whether the UI is lying to you.

### 11.4 Soft-limit test

Send `r` repeatedly (or hold ▶). Expect the count to stop at `-1333` (or `+1333`
for `l`, because `PAN_SIGN = -1`) and the task to refuse further pulses instead of
grinding. Then send the opposite direction and expect the full 2666-step traverse.

### 11.5 Radar link test

Watch the `[scan]` lines:

| Log | Meaning |
|---|---|
| `GPIO16: nothing (lvl=0%)` | no signal at all — power, ground or wire |
| `GPIO16 <- 40 bytes (lvl=100%)` then `LOCKED` | link found |
| `256000 baud -> 0 bytes` | traffic on the wrong pin, or noise |

`lvl=0%` is decisive: it is not a baud mismatch, the wire is dead.

### 11.6 Fan test

1. Wait for `arm=1` (3 s after boot).
2. `http://192.168.4.1/api/fan?cmd=on&pct=10`
3. Expect `us` to walk from 1000 toward 1100 and the ESC to beep/arm.
4. `cmd=off` returns to 1000 µs.

---

## 12. Calibration

### 12.1 Steps per degree (gearbox ratio)

`STEPS_PER_DEG = 200 × 16 × 2 / 360 = 17.78`, which assumes a **2:1 reduction**.
This is the single largest unverified constant in the project.

Procedure:

1. Mark the head and the housing.
2. Command a known move (e.g. `cmd=left` for a timed run, or note the step count).
3. Measure the actual head rotation with a protractor.
4. `measured_steps_per_deg = steps_moved / degrees_rotated`.
5. Replace the `2.0f` in `STEPS_PER_DEG` with the real ratio:
   `ratio = measured × 360 / (200 × 16)`.

If the ratio is wrong, the degree readout, the ±75° soft limit and every arc value
are wrong together — they all derive from this one number.

### 12.2 Zero

No home switch is fitted. With the head physically centred, press **Set zero**
(`/api/pan?cmd=zero`). Position is open-loop from that point and resets to 0 at
every boot after the self-test.

### 12.3 Direction

If the head turns away from the person, flip `PAN_SIGN` from `-1` to `+1`. It is
applied to tracking *and* manual commands, so the ◀ ▶ buttons follow.

### 12.4 Radar bearing offset

If a person standing dead centre reads a non-zero bearing, the radar is not
parallel to the airflow. Mechanically align it first; there is currently no
software offset constant in the active firmware.

### 12.5 Sweep arc

Set the arc a few degrees inside the mechanical travel, then confirm the head
reverses before the end stop. The firmware's ±75° limit is a fallback, not a
substitute for a correct mechanical range.

---

## 13. Known defects and open faults

### 13.1 Stepper will not turn

**Symptom:** driver enabled (motor warm, holding torque), firmware emits correct
pulses both directions and stops at both soft limits, head does not move.

**Ranked causes:**

| # | Cause | Check |
|---|---|---|
| 1 | **`PUL+` wired to GPIO26 instead of GPIO14** | Earlier documentation in this repo said 26. The flashed firmware drives 14; 26 is `ENA`, held LOW. A pulse opto tied to a permanently low pin gives exactly this symptom. |
| 2 | `PUL−` / `DIR−` returned to battery minus | Continuity from `PUL−` to **ESP32 GND** must beep |
| 3 | Motor coils split across windings | `A+`↔`A−` ≈ 1–5 Ω, `B+`↔`B−` ≈ 1–5 Ω, `A+`↔`B+` open |
| 4 | Motor supply absent or too low | 9–42 V at `V+`/`V−`; a 2S LiPo is below the minimum |
| 5 | Microstep DIPs at full step | 1/16 = `OFF OFF ON`; at full step a 5° move becomes a 160° lurch |
| 6 | Current DIPs too low | motor hums but cannot start |
| 7 | Start torque insufficient | 600 steps/s may exceed what the gearbox can start; a 100 steps/s crawl is the next test |

**Discriminating test:** listen while it runs.

- **Hum / buzz / tick** → pulses reach the coils; fault is coil pairing, current or
  load.
- **Total silence** → pulses do not reach the driver; fault is the signal wire or
  the return ground.

### 13.2 `/api` returns invalid JSON

`handleApi()` closes the root object and then appends the person field:

```cpp
// main.cpp, ~line 383
if (n < (int)sizeof(buf) - 2) {
  buf[n++] = '}';          // root object closed here
  buf[n] = '\0';
}
...
// ~line 391
n += snprintf(buf + n, sizeof(buf) - n, ",\"person\":%d", (unsigned)personSel);
```

Result: `{"ms":…,"osc":{…}},"person":0` — trailing content after the root object.
`JSON.parse` and Dart's `jsonDecode` both throw.

**Consequence:** the page's `ingest()` never runs, so the header sticks at
`Starting up`, Diagnostics stay zero, and the arc needle never moves. Buttons
still work because they call `/api/pan` and `/api/fan` directly — which is why the
UI can look "dead" while the motor still responds.

**Fix:** append `person` *before* the closing brace, or move the closing brace to
the end:

```cpp
n += snprintf(buf + n, sizeof(buf) - n, ",\"person\":%d", (unsigned)personSel);
if (n < (int)sizeof(buf) - 2) { buf[n++] = '}'; buf[n] = '\0'; }
```

This is not yet applied to the firmware.

### 13.3 Radar not detected

Current serial output shows the pin scan finding nothing:

```
[scan] GPIO16: nothing (lvl=0%)
```

`lvl=0%` means the line is not being driven at all. Causes: no 5 V at the module,
no common ground, `TX` not connected, or `TX` on a GPIO outside `PIN_LIST`
(14, 25, 26, 27, 2, 33, 1, 3 are excluded by design). The firmware will lock and
save to NVS by itself within ~20 s of seeing data — no reflash needed.

### 13.4 Person selection is not persisted

`personSel` is a plain static. An earlier handoff claims it is stored in NVS; the
code does not do that. It resets to 0 on every boot.

### 13.5 Slow-speed timing quantisation

Below ~500 steps/s the pulse task sleeps with `vTaskDelay(pdMS_TO_TICKS(rest/1000))`.
Whole-millisecond truncation makes the actual rate slightly fast: 400 steps/s
requested → ≈499 actual; 100 → ≈111; 35 → ≈36. Negligible for sweeps, but it
means the reported `sps` is a request, not a measurement.

### 13.6 ESC ceiling not capped for the 2200 kV motor

`MAX_US` is 2000 µs, i.e. 100 % throttle. Product requirement R3 says the motor
must only ever run slowly. A cap (e.g. `MAX_US = 1400`) or a UI-level limit is
still outstanding.

### 13.7 Serial link is electrically noisy

The CP210x intermittently drops framing and delivers thousands of spurious bytes
during motor operation, flooding the console with `[pan] serial run` lines. Root
cause is motor noise on the USB ground, not firmware. Mitigations: keep motor
leads away from the USB cable, add a common-mode choke, power the board from a
separate 5 V supply while testing, and add a printable-character filter plus rate
limit to the console parser.

---

## 14. Project status

### 14.1 Complete

- Radar frame parser, sign-magnitude decode, resynchronisation, statistics.
- Self-configuring pin + baud discovery with NVS lock.
- Web UI served from flash: arc, radar, sweep, fan, target, diagnostics.
- Pan axis: manual ◀ ▶, Stop, Auto, Set zero, ±75° soft limit, degree readout.
- Boot self-test and on-demand `/api/pan?cmd=test`.
- Serial test console (`t`, `l`, `r`, `s`).
- Tracking with hysteresis, speed law and target selection p1/p2/p3.
- Oscillation state machine with arc limits, slow zones, pause/resume priority.
- ESC arming, slew limiting, percent→pulse mapping.
- Working flash path (`flash.ps1`) and offline preview tooling.
- Version control, `.gitignore`, published to GitHub.

### 14.2 Verified on hardware

- Step pulse generation in both directions, full 2666-step traverse, soft limits
  honoured (serial evidence).
- Board boots and runs the current image without reset loops.
- Web UI renders with zero console errors (offline preview, same bytes as
  firmware).

### 14.3 Not verified

- Physical rotation of the stepper (blocked, §13.1).
- Radar reception on the current wiring (blocked, §13.3).
- ESC driving a motor.
- Gearbox ratio.
- Live `/api` JSON parsing in a browser (§13.2).

---

## 15. Roadmap

| Priority | Item |
|---|---|
| P0 | Fix the `/api` JSON defect (§13.2) |
| P0 | Resolve the stepper fault; confirm `PUL+` is on GPIO14 (§13.1) |
| P0 | Restore the radar link; confirm 5 V, GND and TX pin (§13.3) |
| P1 | Measure and set the true gearbox ratio (§12.1) |
| P1 | Cap ESC maximum for the 2200 kV motor (§13.6) |
| P1 | Persist person selection and sweep settings in NVS |
| P2 | Add the home switch on GPIO33 and real absolute positioning |
| P2 | Optional closed-loop feedback (AS5600 or quadrature encoder) |
| P2 | Add acceleration ramping to the pan axis for quieter motion |
| P3 | Presets, schedules, night mode |
| P3 | Bring the Flutter app to feature parity (arc, zones, person) |
| P3 | Enclosure and product finish: white body, orange accents, printed wordmark |

---

## 16. Repository inventory

| Path | Status | Purpose |
|---|---|---|
| `radar-gui/` | **ACTIVE** | The firmware that is flashed and documented above |
| `radar-gui/src/main.cpp` | active | pin map, routes, tracking, console |
| `radar-gui/src/{radar,pan,sweep,fan}.h` | active | subsystems |
| `radar-gui/src/web_page.h` | active | the UI |
| `radar-gui/flash.ps1` | active | esptool flash for this board |
| `radar-gui/make_preview.py` | active | regenerates `preview.html` |
| `radar-gui/preview.html` | generated, gitignored | offline mock |
| `radar-gui/src/main.cpp.bak` | stale | older copy, **uses PUL+ 26** |
| `include/`, `src/` | legacy | older monolithic firmware: esp_timer ISR, homing switch, serial CLI (`pattern`, `sweep`, `cal`, `target`…) |
| `platformio.ini` (root) | legacy | builds the legacy firmware |
| `README.md` (root) | legacy | documents the legacy architecture — **not** the active one |
| `docs/WIRING.md`, `docs/CALIBRATION.md` | legacy | describe homing and the serial CLI |
| `HANDOFF-CLAUDE.md` | mixed | accurate API/design notes, but states `PAN_STEP 26` and "no mDNS" — both stale |
| `stepper-test/` | bench | stepper-only firmware with its own AP `TargetSweep-Step` |
| `esphome/` | abandoned | ESPHome experiment |
| `app/` | optional | Flutter client for the same API |
| `tools/simulate_radar.py` | bench | fake LD2450 stream over USB-TTL |
| `pintest/` (in `radar-gui/`) | bench | all-pin 50 % duty square-wave test |

> **Warning:** the root `README.md` describes a different control architecture
> (10 kHz `esp_timer` ISR, `sqrt(2·a·d)` trapezoidal profiles, mandatory homing,
> serial command set). None of that is in `radar-gui/`. Use this document for the
> active firmware.

---

## 17. Glossary

| Term | Meaning |
|---|---|
| **Bearing** | angle of a target from boresight, `atan2(x, y)` |
| **Boresight** | the head's forward axis; where the fan blows |
| **Common cathode** | TB6600 wiring where `PUL−`/`DIR−` return to controller ground |
| **Deadband / hysteresis** | the 8°/4° gap that stops the head dithering |
| **ESC** | electronic speed controller; here a 50 Hz servo-signal BLDC driver |
| **LEDC** | ESP32 peripheral used to generate the 50 Hz ESC pulse train |
| **NVS** | ESP32 non-volatile storage; survives reflashing |
| **Open-loop** | position counted from emitted pulses, with no encoder feedback |
| **Sign-magnitude** | number encoding where one bit is the sign and the rest the magnitude |
| **Slow zone** | an angular segment where the sweep runs at a reduced percentage |
| **Soft limit** | a firmware travel limit that protects the mechanical end stops |
| **sps** | steps per second |

---

## Appendix A — derived constants

| Quantity | Formula | Value |
|---|---|---|
| Steps per motor revolution | 200 × 16 | 3200 |
| Steps per head revolution | 3200 × 2 | 6400 |
| Steps per degree | 6400 / 360 | **17.777…** (used as 17.78) |
| Soft limit, steps | 75 × 17.777… | **1333** (74.98°) |
| Full traverse | 2 × 1333 | **2666 steps** (149.96°) |
| Self-test span | 10 × 17.777… + 0.5 | **178 steps** |
| Self-test chunk | 5 × 17.777… + 0.5 | **89 steps** |
| Sweep 35 sps in °/s | 35 / 17.777… | ≈1.97 °/s |
| 15° sweep leg at 35 sps | 267 steps / 35 | ≈7.6 s |
| Tracking at 8° error | 250 + 8×30 | 490 steps/s ≈27.6 °/s |
| Tracking at 15° error | 250 + 15×30 = 700 | capped at 700 |
| Pulse period at 600 sps | 1e6 / 600 | 1667 µs (4 µs high) |
| Fan 25 % | 1000 + 1000×0.25 | 1250 µs |
| Fan 5 % | 1000 + 1000×0.05 | 1050 µs |
| LEDC duty at 1500 µs | 1500 × 65535 / 20000 | 4915 |

---

## Appendix B — serial log reference

### Boot

```
=== TargetSweep Radar Viewer ===
[pan] self-test: 5 deg steps to +/-10 deg (89 steps/chunk) at 100 sps, 400 ms dwell
[pan] self-test finished in 6??? ms, pos=0 steps (0 deg)
[fan] ESC on GPIO25, arming for 3000 ms at 1000 us
[radar] probing remembered GPIO16 @ 256000 baud      (or: no saved link, scanning pins)
[wifi] AP "TargetSweep-Radar" pass "targetsweep" ip=192.168.4.1
[wifi] mDNS: http://targetsweep.local/
[http] listening on port 80
```

### Periodic statistics (every 2 s)

```
[radar] ok=1823 bad=0 rx=131264 lvl=98% pin=16 baud=256000 locked age=38ms targets=1
  T1(430,2050)  fan=0%/1000us  pan=240st/13deg 480sps dir=1
```

| Field | Meaning |
|---|---|
| `ok` / `bad` | good / rejected frames |
| `rx` / `lvl` | bytes received / RX line high % |
| `pin` / `baud` | active radar link |
| `phase` | `probe`, `pin-scan`, `baud-scan`, `locked`, `retry` |
| `age` | ms since the last good frame |
| `targets` / `T1(x,y)` | valid target count and coordinates in mm |
| `fan` | ramped percent / pulse width |
| `pan` | steps / degrees / commanded sps / direction |

### Scan events

```
[scan] listening on GPIO16 @ 256000 baud
[scan] GPIO16 <- 40 bytes (lvl=100%)
[scan] raw 40B: AA FF 03 00 ...
[scan] GPIO16 has traffic, trying 256000 baud
[scan] 256000 baud -> 1200 bytes, lvl=100%, hex: ...
[scan] no frames on GPIO15 at any rate, skipping
[scan] no traffic on any pin - check the module's 5 V supply and that its TX wire is on a GPIO
[radar] LOCKED on GPIO16 at 256000 baud
[radar] pin + baud saved to NVS
```

### Fault signatures

| Log | Meaning |
|---|---|
| `rst:0x3 (SW_RESET)` repeated, no banner | corrupted image — reflash with `flash.ps1` |
| `[pan] self-test TIMED OUT` | axis blocked by soft limit or task never ran |
| `rx=0 lvl=0%` on every pin | radar has no power / no ground / no TX wire |
| `rx>0 ok=0` sustained | wrong baud, or module in configuration mode |
| `fan=… arm=0` after 3 s | ESC signal not on GPIO25, or ESC unpowered |
