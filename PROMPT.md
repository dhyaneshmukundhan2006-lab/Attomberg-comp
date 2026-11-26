# TargetSweep — AI handoff prompt

> Paste everything below into a fresh AI session to continue this project with full context.

---

You are continuing work on **TargetSweep**, a personal hardware project on a Windows PC.

## 1. What the project is

A radar-assisted **multidirectional pedestal fan**. The fan keeps its air-moving
assembly and gains two things: a stepper-driven pan axis, and a 24 GHz mmWave radar
that finds people in the room. An ESP32 decides where the air goes.

Two modes:

* **Auto** — HLK-LD2450 reports up to 3 people (x/y in mm). The firmware selects a
  target, converts bearing to a head angle, and slews the stepper to follow.
* **Manual** — user programs a sweep window, speed, dwell and pattern
  (`linear` / `stepped` / `fixed`).

The user has **no Home Assistant** and does not want one. The board must serve its
own web UI. That decision is settled — do not propose ESPHome/MQTT/cloud again.

## 2. Where things stand (as of the handoff)

Phase 1 — **radar only, with a web GUI** — is almost done. The firmware builds,
flashes, boots, starts Wi-Fi and serves the page. The one open problem is the
radar UART link itself.

| Item | State |
|---|---|
| `TargetSweep/radar-gui/` | Built and flashed. Page serves, `/api` works. **This is the active target.** |
| Raw radar frames | **Never received.** `rx=0 lvl=0%` at every baud rate tried. |
| Cause | Unknown — the last measurement was taken with the sensor **physically unplugged**, so it is not yet evidence of a fault. |
| Board serial | Currently silent; after a `--before no_reset` flash the chip stays in the ROM loader until the user taps RST. |
| `TargetSweep/` (motors) | Full stepper + ESC firmware, documented, **never build-verified**. Not started. |

## 3. Hardware

| Part | Notes |
|---|---|
| ESP32 DevKit | ESP32-D0WD-V3, 4 MB flash, MAC `00:70:07:89:fb:ec`, on **COM8** |
| HLK-LD2450 | 24 GHz, 3 targets, UART **256000 8N1**, needs **5 V** (~100 mA), 3.3 V logic |
| Stepper + driver | NEMA17, A4988/DRV8825/TMC2209 in step/dir, 16 microsteps, 2:1 reduction |
| Home switch | Microswitch at the low-angle end, to GND with internal pull-up |
| BLDC fan + RC ESC | Stock fan; ESP32 only emits a 1000–2000 µs servo signal |

Radar wiring for the current firmware:

```
LD2450 5V  -> ESP32 5V     LD2450 TX -> GPIO16 (ESP32 RX)
LD2450 GND -> ESP32 GND    LD2450 RX -> GPIO17 (ESP32 TX)
```

Module silkscreen order is normally `5V / GND / TX / RX` from pin 1, but some
clones differ — always confirm against the physical module.

## 4. Repository layout

```
TargetSweep/
├─ README.md                  full product/firmware doc for the motor version
├─ esphome/                   alternative radar node (UNUSED — kept for reference only)
├─ docs/WIRING.md             pin map, power, grounding, mounting
├─ docs/CALIBRATION.md        measurement procedures
├─ tools/simulate_radar.py    fake LD2450 stream for bench testing
├─ radar-gui/                 ▶ ACTIVE: standalone radar viewer
│  ├─ platformio.ini
│  ├─ include/secrets.h       optional STA credentials (empty = AP mode)
│  └─ src/
│     ├─ main.cpp             Wi-Fi, HTTP, baud scan, serial heartbeat
│     ├─ radar.h              header-only LD2450 frame reader + link stats
│     └─ web_page.h           the whole UI, PROGMEM, no CDN/framework
└─ (src/, include/)           stepper + ESC firmware, unverified
```

Style: no external libraries beyond the Arduino-ESP32 core, header-only modules,
comments that explain *why*, table-driven config constants, `-Wall -Wextra` clean.

## 5. Environment (Windows, PowerShell)

Python 3.12 ships PlatformIO via pip — there is **no** `.platformio/penv`:

```powershell
py -3.12 -m platformio run            # build radar-gui (run inside that folder)
```

Build currently reports **RAM 14.4 %** and **flash 61.4 %** (805,165 B of 1,310,720).

### Flashing — read this before touching the port

The DevKit's auto-reset circuit is **defective**. `pio run -t upload` always fails
with `Download mode successfully detected, but getting no sync reply: The serial TX
path seems to be down`. Flashing therefore requires a manual dance plus a direct
esptool call:

1. User holds **BOOT**, taps **RST**, releases **BOOT** (this is the only way in).
2. Run:

```powershell
$et  = "$env:USERPROFILE\.platformio\packages\tool-esptoolpy\esptool.py"
$fw  = "$env:USERPROFILE\.platformio\packages\framework-arduinoespressif32"
$bld = "<repo>\TargetSweep\radar-gui\.pio\build\esp32dev"
py -3.12 $et --chip esp32 --port COM8 --baud 57600 --before no_reset --after hard_reset `
  write_flash -z --flash_mode dio --flash_freq 40m --flash_size 4MB `
  0x1000 "$bld\bootloader.bin" 0x8000 "$bld\partitions.bin" `
  0xe000 "$fw\tools\partitions\boot_app0.bin" 0x10000 "$bld\firmware.bin"
```

3. **`--after hard_reset` does nothing on this board.** The chip stays in the ROM
   loader, silent. The user must tap **RST** or replug USB before the sketch runs.
   If the serial port returns a flood of `0x0A` bytes at every baud rate, that is a
   floating TX line — the chip is not running; ask for a reset, don't debug firmware.

COM8 is exclusive: close any monitor before flashing or reading, and never hold the
port while the user is trying something.

## 6. Radar protocol (implemented in `radar.h`)

30-byte frame at ~10 Hz:

```
AA FF 03 00 | target0 (8B) | target1 (8B) | target2 (8B) | 55 CC
```

Per target, little-endian two's complement: `int16 x_mm`, `int16 y_mm`,
`int16 speed_cm_s`, `uint16 dist_mm`. An empty slot is all zeroes. `+x` is right of
boresight, `+y` is forward. Parser is a resynchronising byte state machine that
tolerates dropped bytes and counts bad tails.

## 7. Link diagnostics already in the firmware

`main.cpp` reports `ok / bad / rx / lvl / baud / age / targets` every 2 s and:

* counts **every raw byte** that reaches GPIO16 (`rx=`), valid or not;
* samples GPIO16's idle level (`lvl=` % of samples high). An idle UART line is high,
  so ≈100 % means something is driving the pin and ≈0 % means it is unpowered,
  disconnected or held low;
* while `ok == 0` it **auto-cycles baud** `256000 → 115200 → 9600 → 230400 → 460800
  → 57600`, 6 s each, printing a per-attempt summary and the first bytes in hex,
  then locks permanently on the first baud that yields a valid frame;
* `/api` carries `rx`, `lvl`, `baud`, `locked`; `/api/raw` returns the hex capture;
* the phone UI shows RX bytes, line level and active baud, and its overlay text
  distinguishes "no bytes at all" from "bytes but no frame".

Interpretation:

| Reading | Meaning | Next action |
|---|---|---|
| `rx=0 lvl=0%` | nothing drives GPIO16 | check 5 V, TX→GPIO16 crossing, pin order, jumpers |
| `rx>0, ok=0` | data present, never frames | wrong baud — let the scan run, or the module is in config mode |
| `ok>0` | link good | scan stops, dots appear on the page |

## 8. Web UI

Served from flash, no external assets. `http://192.168.4.1/` in AP mode
(SSID `TargetSweep-Radar`, password `targetsweep`), or `http://targetsweep.local/`
via mDNS. Polls `/api` at 10 Hz and draws a top-down canvas radar with 1–6 m rings,
a 120° field of view, fading trails and three target cards (x, y, angle, speed).

**Joining the AP from the PC kills the PC's internet and drops the assistant
connection** — the user tests from a phone. Fill `include/secrets.h` with
`WIFI_SSID`/`WIFI_PASSWORD` to use STA mode instead; it falls back to AP if the join
fails.

## 9. Immediate next steps

1. Get the board running again (user taps RST) and confirm the boot banner plus the
   baud scan cycling on COM8.
2. Plug the radar back in and read `rx`/`lvl`. If `rx=0 lvl=0%` with the module
   connected and powered, the fault is physical — have the user measure, at the
   *module end* of each wire: `5V→GND` ≈ 5 V, module `TX→GND` ≈ 3.3 V idle,
   `GPIO16→GND` the same. Divergence between the last two localises a broken wire.
3. If the module is powered but the line never idles high, consider that it may be
   sitting in configuration mode (it stops reporting until switched back with the
   0x00FF/0x0001 command pair) and add a "wake the module" routine.
4. Confirm live dots from a phone, then optionally move to STA mode for PC access.
5. Only then start the motor phase: build-verify `TargetSweep/` (never compiled),
   and port its CLI/telemetry concepts into the web UI rather than keeping both.

## 10. Constraints and gotchas

* The user's board cannot auto-reset — every flash costs a manual BOOT/RST dance,
  so batch several firmware changes into one flash rather than iterating one at a time.
* Keep the radar viewer working while adding motor code; it is the only verified
  path to the hardware.
* LD2450 must have **5 V**; at 3.3 V it does not run and its TX floats.
* A baud mismatch usually still delivers *bytes* — `rx=0` means no signal, not a
  wrong rate.
* Windows serial reads after the port has been closed for a while return a stale
  backlog — always `DiscardInBuffer()` and read a short window.
* Serial noise that decodes to `0x0A` at every baud rate is a floating line, i.e. a
  chip that is not running.
