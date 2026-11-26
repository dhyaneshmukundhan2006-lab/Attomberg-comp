# TargetSweep Radar Viewer

A **sensor-only** build: ESP32 + HLK-LD2450, with a self-contained radar GUI
served by the ESP32 itself. No Home Assistant, no MQTT, no cloud account, no
phone app — just a browser.

```
targetsweep-radar  ── Wi-Fi AP or your LAN ──  browser
        │
        └─ UART 256000 ── HLK-LD2450 (3 targets, x/y/speed)
```

One firmware runs all three: the radar link and GUI, the stepper pan axis and
the ESC fan output.

---

## 1. Wire it

| LD2450 | ESP32 | Note |
| --- | --- | --- |
| `5V` | `5V` (USB/VIN) | ~100 mA. **Not** 3.3 V |
| `GND` | `GND` | common ground is mandatory |
| `TX` | `GPIO16` | radar → ESP32 (UART2 RX) |
| `RX` | `GPIO17` | ESP32 → radar (config commands only) |

The LD2450 is 3.3 V logic; its 5 V pin is only the supply. Keep the UART wires
short (< 30 cm). USB power is enough for the board and the radar on the bench.

| BLDC fan / ESC | ESP32 | Note |
| --- | --- | --- |
| signal (white/yellow) | `GPIO25` | 50 Hz servo pulse, 1000 µs idle → 2000 µs full |
| `GND` | `GND` | common ground is mandatory here too |
| ESC power leads | own battery / PSU | **never** from the ESP32's 5 V pin |

USB power alone is enough for the board and the radar but **not** for a fan
motor: the ESC takes its current straight from its own supply. Sharing the
ground is what makes the pulse readable.

| Stepper box (TB6600-style) | ESP32 / supply | Note |
| --- | --- | --- |
| `PUL+` | `GPIO14` | 4 µs pulse, 600 steps/s while sweeping |
| `PUL−` | `GND` | **ESP32 ground**, not the battery minus — the opto returns here |
| `DIR+` | `GPIO27` | level changes each time the sweep turns round |
| `DIR−` | `GND` | same ground as `PUL−` |
| `ENA+`, `ENA−` | *leave open* (`GPIO26` if used) | the box is enabled with its enable opto open; a driven ENA can disable it |

`GPIO34`–`GPIO39` are input-only on the ESP32 and cannot drive the box, so
step/dir/enable stay in the output range (0–33).
| `A+ A− B+ B−` | motor coils | one winding per pair; 1–5 Ω within a pair, open across pairs |
| `V+ V−` | battery / PSU | **9–42 V**, at least ~2 A, common ground with the board |

On the box's DIP switches set the current to the motor's rating and the
microstep to **16** — the firmware assumes 16 microsteps and a 2:1 reduction
(17.78 steps per head degree). A 2S LiPo (7.4–8.4 V) is below the box's 9 V
minimum and gives a silent, dead shaft.

Every boot the pan head is homed in **5° steps** out to **+10°**, back through
home to **−10°**, then home again — about 10 s at 100 steps/s with a 400 ms pause
between steps, before Wi-Fi starts, so a driver that is not delivering current is
obvious straight away. The log shows `[pan] self-test: 5 deg steps to +/-10 deg`
then `[pan] self-test finished ... pos=0 steps`. `finished` means the step pulses ran;
the shaft is the real proof. Pulses in the log with a shaft that never moves
means the fault is on the driver side: no battery on `V+`/`V−`, `PUL−`/`DIR−`
returned to battery minus instead of the ESP32's ground, a loose coil pair, or
an `ENA` wire. Wiring is in the table above and in `src/main.cpp`.

---

## 2. Flash it

PlatformIO is installed for Python 3.12 on this PC. From this folder:

```powershell
cd "C:\Users\Dhyanesh M\Documents\Default Project\TargetSweep\radar-gui"
py -3.12 -m platformio run          # build only
```

The CP2102's DTR/RTS lines do drive EN and GPIO0 on this board, so flashing is
one command — no BOOT button, no jumper:

```powershell
py -3.12 -m platformio run -t upload --upload-port COM8
```

`flash.ps1` is the same flash through esptool directly, if you want to see the
four images and their addresses:

```powershell
powershell -ExecutionPolicy Bypass -File .\flash.ps1
```

Both enter download mode by themselves (`--before default_reset`) and restart
the app when done (`--after hard_reset`). If an upload ever stalls at
"Connecting...", hold **BOOT**, tap **RST**, then rerun the same command.

The first build downloads the ESP32 platform and toolchain (a few hundred MB,
once).

Watch the boot log:

```powershell
py -3.12 -m platformio device monitor --port COM8 --baud 115200
```

```
=== TargetSweep Radar Viewer ===
[pan] self-test: wiggle +/-10 deg (178 steps) at 400 sps
[pan] self-test finished in 1899 ms, pos=0 steps (0 deg)
[fan] ESC on GPIO25, arming for 3000 ms at 1000 us
[radar] no saved link, scanning pins for the LD2450
[wifi] AP "TargetSweep-Radar" pass "targetsweep" ip=192.168.4.1
[http] listening on port 80
[radar] ok=10 bad=0 age=37ms targets=1  T1(420,2050)
```

Flashing replaces whatever sketch is on the board.

---

## 3. Open the GUI

### Default: the board is its own access point

1. On your phone or laptop, join Wi-Fi **`TargetSweep-Radar`**, password
   **`targetsweep`**.
2. Open **<http://192.168.4.1/>**.

The PC will lose internet while it is on this network. That is normal and
harmless for bench testing.

### Optional: join your home Wi-Fi

Edit `include/secrets.h`:

```c
#define WIFI_SSID     "MyNetwork"
#define WIFI_PASSWORD "MyPassword"
```

Rebuild and flash. The serial log prints the assigned IP; the page is also at
**<http://targetsweep.local/>** (mDNS). If the join fails within 15 seconds the
board falls back to its own AP, so you cannot lock yourself out.

---

## 4. What you are looking at

* **Radar at the bottom centre** `(0, 0)`. `+x` is to the right, `+y` is into
  the room — the same convention as the HLK app.
* **Rings** are 1 m apart, up to 6 m; the shaded wedge is the ±60° field of view.
* **Dots** are people. `T1`/`T2`/`T3` are the module's three tracker slots, each
  with a fading trail of where it has been.
* **Right panel**: x/y in mm, bearing, radial speed and distance per slot.
* **Fan card**: **Start/Stop** and a speed slider. See below.
* **Header**: live/stale/offline link state, radar frame rate, total frames,
  uptime.
* **Overlay** appears if no frame has ever arrived, or the UART has been silent
  for more than 2 s.

The page polls `/api` at 10 Hz and draws at the display refresh rate. It is
served from flash — no internet required.

### JSON API

`GET /api` returns the latest frame; useful for scripts, OBS overlays or a
future dashboard:

```json
{"ms":182340,"age":84,"frames":1823,"bad":0,"count":2,
 "mode":"AP","ip":"192.168.4.1",
 "pan":{"p":-1200,"g":-67,"d":-1,"s":420,"m":"auto"},
 "fan":{"on":1,"t":25,"p":25,"us":1250,"arm":1},
 "targets":[
   {"v":true,"x":430,"y":2050,"s":-12,"d":2095},
   {"v":true,"x":-820,"y":3100,"s":0,"d":3207},
   {"v":false,"x":0,"y":0,"s":0,"d":0}
 ]}
```

`x`/`y`/`d` are mm, `s` is cm/s (positive = moving away).

---

## 5. The fan (BLDC on an ESC)

The slider is throttle in percent, not RPM: **0** sends the idle pulse (the fan
stops), **10–30 %** is a gentle indoor-fan pace, **100 %** is the ESC's own
maximum. The board prints the live pulse width next to it (`1250 µs` at 25 %).

Two behaviours worth knowing:

* **Arming.** On power-up the ESC must see the minimum pulse for a few seconds
  before it accepts throttle, so the card shows `arming` for 3 s and ignores
  commands meanwhile. A quiet ESC normally beeps once when it is armed.
* **Soft start.** The duty walks up instead of jumping (about 2.5 s from stop to
  full, faster back down), which is what stops a small fan from lurching or a
  cheap ESC from stalling when you pick a slow speed.

Below 5 % the firmware lifts the request to 5 %: most ESCs only stutter down
there instead of spinning. If your motor will not turn at 5 %, raise the floor
(`MIN_RUN_PCT` in `src/fan.h`). If it turns too fast at 5 %, your ESC has a wide
deadband — use a smaller prop/fan or an ESC with a lower minimum.

Commands: `GET /api/fan?cmd=on|off|set&pct=0..100` returns
`{"on":1,"t":25,"p":18,"us":1180,"arm":1}` — `t` is the requested throttle,
`p` the ramped one actually being sent.

---

## 6. Troubleshooting

| Symptom | Check |
| --- | --- |
| Page loads but overlay says "Waiting for the radar" | TX/RX not crossed: LD2450 TX must go to GPIO16. 5 V present? Common ground? |
| Serial log shows `ok=0 bad=…` climbing | Baud mismatch (must be 256000) or the module is still booting (~1 s). |
| No `TargetSweep-Radar` network | Board is booting or the AP failed; check the serial log. USB power only? |
| `targetsweep.local` does not resolve | Use the IP from the serial log; Windows mDNS can be flaky. |
| Dots jump between slots | That is the module's tracker when two people cross, not the page. |
| Dots lag ~1 s | Radar frame rate is ~10 Hz; the page polls at 10 Hz. It is real time, not a recording. |
| Flash fails at "Connecting" | Hold **BOOT**, tap **RST**, release **BOOT**, rerun. Otherwise close whatever holds COM8. |
| COM8 is busy | Close the Arduino IDE / any serial monitor holding the port. |
| Fan card shows `arming` forever | Firmware older than the fan build, or the ESC signal wire is not on GPIO25. |
| Fan does not spin but the card says `running` | Slider below 5 %, ESC not armed (no beep), or the ESC's own battery is not connected. |
| Fan spins at one fixed slow speed regardless of slider | Waste of a slider — check the signal wire is on GPIO25 and the log's `fan=..%/..us` changes with the slider. |
| Fan runs backwards | Swap any two of the three motor phase wires on the ESC. |

### LED

| Pattern | Meaning |
| --- | --- |
| Solid | Frames arriving |
| Slow blink (2 Hz) | Radar link lost after working |
| Fast blink (4 Hz) | No frame ever received |

---

## 6. Files

```
radar-gui/
├─ platformio.ini      ESP32 / Arduino, no external libraries
├─ flash.ps1           esptool flash for this board's broken auto-reset
├─ include/secrets.h   optional Wi-Fi credentials
└─ src/
   ├─ main.cpp         Wi-Fi + HTTP + serial log
   ├─ radar.h          LD2450 30-byte frame parser
   ├─ fan.h            BLDC/ESC driver: arming, ramp, percent -> pulse width
   ├─ pan.h            stepper pan axis
   └─ web_page.h       the whole GUI (HTML/CSS/JS, served from flash)
```

When the radar plot behaves, move on to the parent `README.md` for the pan axis
and the fan.
