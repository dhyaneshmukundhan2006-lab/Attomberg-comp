# Radar-only ESPHome node

`targetsweep-radar.yaml` turns the ESP32 + HLK-LD2450 into a network radar node
— no stepper, no ESC, no fan code. Use it to prove the sensor and get a live
GUI before wiring any motors.

```
TargetSweep/
└─ esphome/
   ├─ targetsweep-radar.yaml    the device config
   ├─ secrets.yaml.example      copy to secrets.yaml, fill in
   └─ README.md                 this file
```

## 1. Wire the radar

| LD2450 | ESP32 | Note |
| --- | --- | --- |
| `5V` | `5V` | ~100 mA; do not use 3.3 V |
| `GND` | `GND` | common ground |
| `TX` | `GPIO16` | radar → ESP32 |
| `RX` | `GPIO17` | ESP32 → radar (config commands only) |

The LD2450 is 3.3 V logic. Don't connect it to 5 V UART levels.

> If your board is already flashed with something else (yours currently runs an
> LED blink sketch), that's fine — ESPHome will replace it.

## 2. Fill in secrets

```bash
cd esphome
copy secrets.yaml.example secrets.yaml     # Windows
```

Edit `secrets.yaml`: Wi-Fi name, password, and a 32-byte base64 `api_key`.
If you don't have a key yet, generate one:

```bash
python -c "import base64,os;print(base64.b64encode(os.urandom(32)).decode())"
```

Alternatively, if you build this from the ESPHome dashboard in Home Assistant,
create a new device there and paste the YAML — the dashboard fills in secrets
and the API key automatically.

## 3a. Flash from Home Assistant (easiest if you run HA)

1. Install the **ESPHome** add-on (Settings → Add-ons → Add-on Store → ESPHome).
2. Open it → **+ New Device** → give it a name → **ESP32** → skip the Wi-Fi
   step (it is in the YAML) → copy the generated `api_key` into `secrets.yaml`.
3. Paste `targetsweep-radar.yaml` into a new file in the ESPHome dashboard.
4. Plug the ESP32 into the machine running HA (or use the USB/IP or a laptop
   with ESPHome CLI) and press **Install → Plug into this computer**.

## 3b. Flash from this Windows PC

```powershell
winget install Python.Python.3.12
# open a new terminal so PATH updates
pip install esphome
cd "C:\Users\Dhyanesh M\Documents\Default Project\TargetSweep\esphome"
copy secrets.yaml.example secrets.yaml    # then edit it
esphome run targetsweep-radar.yaml
```

ESPHome asks which serial port to use — pick **COM8** (your CP210x). The first
build downloads the ESP32 toolchain (~400 MB) and takes a few minutes.

## 4. Open the GUI

* **Browser, no HA:** `http://targetsweep-radar.local/` (or the IP printed in
  the log). The built-in web server lists presence, target count and each
  target's X / Y / angle / distance / speed, updating at 4 Hz.
* **Home Assistant:** the device appears automatically under
  *Settings → Devices & Services → ESPHome*. Add it with the `api_key`.

Fallback hotspot: if Wi-Fi fails, the ESP32 starts an AP called
**TargetSweep Fallback** (password `targetsweep`). Connect to it and open
`http://192.168.4.1/`.

## 5. Top-down radar plot in Home Assistant

The blog uses the **Plotly Graph Card** (HACS → search "Plotly Graph Card").
After installing it, add a manual card with this YAML.

Entity IDs assume the device friendly name *TargetSweep Radar*; check yours in
Developer Tools → States (`sensor.targetsweep_radar_t1_x`, …).

```yaml
type: custom:plotly-graph
title: TargetSweep radar
refresh_interval: 1
layout:
  height: 520
  margin: {t: 50, r: 20, b: 50, l: 50}
  xaxis:
    title: x (mm)
    range: [-3000, 3000]
    zeroline: true
    zerolinecolor: "#888"
  yaxis:
    title: y (mm)
    range: [6000, 0]          # reversed: radar at the bottom, room in front
    scaleanchor: x            # keep the aspect ratio square
    scaleratio: 1
entities:
  - entity: ""
    mode: markers
    name: People
    marker:
      size: 16
      color: "#00a3ff"
    texttemplate: "%{text}"
    hovertemplate: "%{text}<br>%{x} mm, %{y} mm<extra></extra>"
    filters:
      - fn: |-
          ({ hass }) => {
            const num = (id) => parseFloat(hass.states[id]?.state);
            const xs = [], ys = [], text = [];
            for (const n of [1, 2, 3]) {
              const x = num(`sensor.targetsweep_radar_t${n}_x`);
              const y = num(`sensor.targetsweep_radar_t${n}_y`);
              // LD2450 reports an empty slot as exactly (0, 0)
              if (!isFinite(x) || !isFinite(y) || (x === 0 && y === 0)) continue;
              xs.push(x);
              ys.push(y);
              text.push(`T${n}`);
            }
            return { xs, ys, text };
          }
```

What you should see: a square plot with the radar at the bottom centre
`(0, 0)`, `+x` to the right, and one marker per detected person. Walk around
and the markers follow you.

Notes:

* `y` is depth in front of the radar, so the Y axis is **reversed** (`6000 → 0`)
  to put the radar at the bottom, like the HLKRadarTool app.
* The LD2450 measures up to ±3000 mm sideways and 6000 mm forward. Widen the
  ranges if you have a larger room.
* A target that leaves can leave a marker at its last position for up to ~1 s
  (that is the ESPHome sensor `timeout` filter). Raise the filter timeouts in
  the YAML if you want dots to disappear sooner.
* If two people cross, target numbers can swap. That's the radar's tracker,
  not the plot.

### Alternative turnkey card

If you would rather not hand-roll the Plotly config, `gorick1/HA-mmWave-Dashboard`
is a HACS card written specifically for the ESPHome LD2450 entities (it also
lets you draw zones). The Plotly approach above has no extra dependency beyond
HACS, which is why it is the default here.

## 6. Troubleshooting

| Symptom | Check |
| --- | --- |
| `ld2450` never reports, `Target count` stays unknown | TX/RX swapped (LD2450 TX → GPIO16), 5 V supply, common ground |
| Garbage in the log / bad frames | Baud must be `256000`; don't power from 3.3 V |
| Device not on Wi-Fi | Connect to **TargetSweep Fallback**, open `192.168.4.1`, fix `secrets.yaml`, re-flash |
| `esphome run` can't open COM8 | Close the Arduino IDE / any serial monitor that still holds the port |
| Flash fails at "Connecting..." | Hold the BOOT button on the ESP32 while it says `Connecting`, release after it starts |
| `version: 3` is rejected | Your ESPHome is older; delete that line (web server v2 still works) |
| Values only update every second | That's the ESPHome `throttle: 250ms` + `timeout` filters; edit them in the YAML |

## 7. When the radar works

Once the markers move correctly, the next step is the full TargetSweep firmware
in the parent folder (`README.md`), which adds the stepper pan axis, the ESC fan
and both operating modes. The radar parsing there is the same 30-byte frame
format this ESPHome component uses.
