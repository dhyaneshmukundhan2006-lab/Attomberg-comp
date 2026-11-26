# TargetSweep

**A radar-assisted multidirectional pedestal fan with automatic human tracking and manual programmable sweep.**

TargetSweep keeps a normal pedestal fan's air-moving assembly and adds a second axis of intelligence: the head is panned by a stepper motor, a 24 GHz mmWave radar finds people in the room, and an ESP32 decides where the air should go.

Two selectable modes:

| Mode | Behaviour |
| --- | --- |
| **Auto** | The HLK-LD2450 reports the x/y position of up to three people. The ESP32 picks a target, converts its bearing into a head angle, and slews the stepper so the airflow follows the person. |
| **Manual** | The user programs a sweep window, speed, dwell time and movement pattern; the same controller and actuator execute it. |

---

## 1. System architecture

```
                        ┌──────────────────────────────┐
   HLK-LD2450           │            ESP32             │
   24 GHz radar         │                              │
  ┌───────────┐  UART2  │  Ld2450 parser (30 B @ 10 Hz)│
  │ 3 targets │────────▶│            │                 │
  │ x, y, v   │ 256000  │            ▼                 │
  └───────────┘         │  TargetSweep (mode logic)    │
                        │   ├─ select target           │
                        │   ├─ bearing -> angle        │
                        │   ├─ filter / deadband       │
                        │   └─ sweep sequencer         │
                        │            │                 │
                        │            ▼                 │
                        │  PanAxis (step/dir + homing) │
                        │            │                 │
                        │  FanEsc (50 Hz servo PWM)    │
                        └──────┬─────────────┬─────────┘
                               │             │
                     ┌─────────▼──┐      ┌───▼─────────┐
                     │ STEP/DIR   │      │ RC ESC      │
                     │ driver     │      │ (BLDC fan)  │
                     │ + NEMA17   │      └─────────────┘
                     └─────┬──────┘
                           │ belt / gear
                     ┌─────▼──────┐
                     │ fan head   │  ◀── home switch at low limit
                     └────────────┘
```

Key design points:

* **No encoder is required.** Homing against a single switch at the low end of travel, followed by microstep counting, gives repeatable absolute positioning for a pan axis. Slip is not expected under normal fan loads; a re-home is one command away.
* **One timer ISR owns the step pulses.** A 10 kHz `esp_timer` callback runs a velocity controller with a `sqrt(2·a·d)` deceleration law, so every move is trapezoidal and a moving target is followed smoothly without a separate motion-profile library.
* **Soft limits are enforced twice** — when a move is commanded and again before every pulse — so a bad radar frame or setting can never drive the head into a mechanical stop.
* **The application loop is single threaded** at 200 Hz. Only step pulse generation and the LD2450 byte parser are interrupt/timer driven, which keeps the logic simple and deterministic.

---

## 2. Hardware

| Item | Notes |
| --- | --- |
| ESP32 DevKit (WROOM-32) | Any 38-pin board works; pin map is in `include/config.h`. |
| HLK-LD2450 | 24 GHz, 3-target tracking, UART at 256000 baud, 5 V / ~100 mA, 3.3 V logic. |
| Stepper + driver | NEMA17 (1.8°) with A4988 / DRV8825 / TMC2209 in step/dir mode. 16 microsteps assumed. |
| Belt or gear reduction | Default config assumes **2:1** (motor turns twice per head turn) → 17.78 microsteps/degree. |
| Home switch | Microswitch or optical endstop at the low-angle end, wired to GND (internal pull-up). |
| BLDC fan + RC ESC | The stock fan and its ESC. The ESP32 only sends a 1000–2000 µs servo signal. |
| 24 V (stepper) + 12 V (ESC) + 5 V buck (ESP32, radar) | Common ground is mandatory. |

Full wiring, power budget and mounting notes: **[docs/WIRING.md](docs/WIRING.md)**.

---

## 3. Build and flash

Requires [PlatformIO](https://platformio.org/).

```bash
cd TargetSweep
pio run                 # build
pio run -t upload       # flash
pio device monitor      # serial console, 115200
```

No external libraries: everything (Preferences, esp_timer, LEDC) ships with the Arduino-ESP32 core.

Expected boot output:

```
=== TargetSweep 1.0.0 ===
ESP32 + HLK-LD2450 + stepper pan + BLDC/ESC fan

[app] TargetSweep 1.0.0, mode=auto, 17.78 steps/deg
[app] homing pan axis...
[pan] homed at -80.0 deg (18 steps/deg)
TargetSweep serial console. Type 'help' for commands.
>
```

The motor driver is enabled at boot, so the head holds position even while the fan is off. If the head is already sitting on the home switch, the homing cycle backs off ~4°, then re-approaches slowly and calls that point −80°.

---

## 4. Serial console

One line per command, `\n` terminated, at 115200 baud.

| Command | Meaning |
| --- | --- |
| `status` | Full snapshot: mode, position, limits, fan, radar health, selected target, sweep settings. |
| `mode [auto\|manual]` | Switch operating mode. |
| `fan <0..100>` | BLDC throttle in percent (0 = stopped, slew-limited). |
| **Manual sweep** | |
| `pattern <linear\|stepped\|fixed>` | Continuous triangle sweep, discrete angular steps, or park at one angle. |
| `sweep <min> <max> [dps] [dwell_ms]` | Sweep window (degrees), head speed (°/s), pause at each end. |
| `step <deg>` | Increment used by `stepped`. |
| `aim <deg>` | Target angle used by `fixed`. |
| `limits <min> <max>` | Hard soft-limits, e.g. `limits -70 70`. |
| **Auto tracking** | |
| `target <nearest\|centered\|locked>` | Which person to follow. `locked` sticks to the same person while they stay within 900 mm of their last position. |
| `deadband <deg>` | Angle error that must accumulate before the head moves (kills micro-jitter). |
| `trackspeed <dps>` | Maximum head speed while tracking. |
| `offset <deg>` | Radar mounting correction, added to the measured bearing. |
| **Calibration** | |
| `cal steps <steps_per_deg>` | Measured microsteps per head degree. |
| `invert pan <0\|1>` | Flip motor direction. |
| `invert radar <0\|1>` | Flip the radar X axis (mounted backwards). |
| **Safety / persistence** | |
| `home` | Re-run the homing cycle. |
| `stop` | Emergency stop: pan held, fan off, mode output paused. |
| `resume` | Clear the stop and continue. |
| `save` / `defaults` | Persist settings to NVS / restore defaults. |
| `stream [on\|off]` | JSON telemetry at 5 Hz. |

Example session:

```
> mode manual
[mode] manual
> sweep -50 50 30 600
[sweep] -50.0..50.0 deg, 30.0 dps, dwell 600 ms
> pattern stepped
[sweep] pattern=stepped
> step 10
ok: step=10.0 deg
> fan 55
ok: fan=55%
> save
[cfg] save ok
```

Telemetry line:

```json
{"ms":182340,"mode":"auto","paused":false,"homed":true,"pattern":"linear",
 "angle":12.35,"target":12.90,"fan":60,"applied":60,"armed":true,
 "radarAge":84,"targets":2,"tgt":{"ok":true,"slot":0,"x":430,"y":2050,"a":11.9,"r":2095},
 "limits":[-80.0,80.0]}
```

---

## 5. How automatic tracking works

1. **Parse.** 30-byte frames (`AA FF 03 00 | 3×8 B | 55 CC`) arrive at ~10 Hz. A resynchronising state machine tolerates dropped bytes and counts bad frames.
2. **Screen.** Targets behind the fan (`y < 400 mm`) or beyond 6 m are discarded.
3. **Select.** `nearest`, `centered` (most directly in front) or `locked` (association gate around the last position, so the fan does not flip between two people).
4. **Convert.** `bearing = atan2(x, y) + mounting offset`.
5. **Filter.** First-order low-pass (α = 0.35 per frame) plus a deadband and a 120 ms minimum command interval. This is the difference between a fan that tracks and a fan that twitches.
6. **Move.** The target angle is clamped to the soft limits and handed to the pan axis, which applies its own acceleration and speed limits.
7. **Lose.** If no valid target is seen for 1.5 s, the head holds its last angle — the air keeps blowing where the person was — instead of swinging away.

### Manual sweep patterns

* `linear` — triangle wave between min and max, dwelling at each end.
* `stepped` — move by `step` degrees, dwell, repeat; bounces at the window edges.
* `fixed` — park at `aim`.

All three run through the same motion controller, so speed and acceleration limits always apply.

---

## 6. Safety

* Homing is mandatory before any commanded move; commands are ignored until `homed`.
* Soft limits protect the mechanism even if a setting is wrong.
* The BLDC ESC is held at throttle-low for 3 s at boot and throttle changes are slew limited.
* `stop` cuts the fan and freezes the pan immediately.
* The status LED pattern: fast blink = not homed / fault, slow 1 Hz blink = auto tracking, solid = manual or paused.

Before running the fan at full speed, read the **mechanical safety** section of [docs/WIRING.md](docs/WIRING.md) — cable strain relief, head balance and a fuse on the motor supply matter more than any firmware feature.

---

## 7. Calibration

`cal steps`, `offset`, `invert` and the limits are covered step by step in **[docs/CALIBRATION.md](docs/CALIBRATION.md)**. The 30-second version:

1. `cal steps 17.78` is only a starting guess; measure a 90° move with a protractor and adjust.
2. Put a person on the fan's centre line, read `status`, and set `offset` so the reported angle is 0.
3. Set `limits` a few degrees inside the mechanical range, then `save`.

---

## 8. Repository layout

```
TargetSweep/
├─ platformio.ini
├─ include/
│  ├─ config.h        pins, mechanics, tunables, defaults
│  ├─ ld2450.h        radar frame types + parser
│  ├─ pan_axis.h      stepper axis, homing, limits
│  ├─ fan_esc.h       BLDC ESC throttle
│  ├─ settings.h      persisted settings + enums
│  ├─ target_sweep.h  application layer
│  └─ console.h       serial CLI
├─ src/               matching implementations + main.cpp
├─ docs/
│  ├─ WIRING.md       pin map, power, grounding, mounting
│  └─ CALIBRATION.md  measurement procedures
└─ tools/
   └─ simulate_radar.py   fake LD2450 stream for bench testing
```

---

## 9. Testing without a radar

`tools/simulate_radar.py` generates valid LD2450 frames for a walking target. Connect a USB-TTL adapter's TX to the ESP32's radar RX pin (GPIO16), GND to GND, and run:

```bash
python tools/simulate_radar.py --port COM7 --scenario walk
```

Scenarios: `walk` (one person crossing), `two` (two people, tests `locked`), `lost` (target disappears periodically). The ESP32 cannot tell the difference from a real module, which makes it possible to tune target selection, deadband and sweep behaviour on the desk.

---

## 10. Known limitations and next steps

* **No absolute encoder.** If the head is forced while energised, position is lost; run `home`. Adding an AS5600 (I²C) or a quadrature encoder would make the axis self-correcting. The `PanAxis` interface is where that would slot in.
* **Single home switch** means the home angle is also the low soft limit; `PAN_HOME_REF_DEG` documents that contract.
* **No Wi-Fi UI yet.** The JSON telemetry stream is deliberately shaped for a future web dashboard.
* **Radar mounting matters.** The LD2450's field of view is wide but it does not see through the fan's own motor housing; mount it at the top of the head, boresight parallel to the airflow.
* **Person re-identification** is position-based, not identity-based. Two people crossing paths can swap the lock; increase `LOCK_GATE_MM` in `config.h` for a stickier behaviour.
