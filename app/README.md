# TargetSweep — phone app

A Flutter controller for the radar pedestal fan. It is a **thin client**: the
ESP32 keeps doing all the work, the app only draws remote state and sends
commands. Nothing is computed on the phone that the board already knows.

Joins the board's own access point (`TargetSweep-Radar` / `targetsweep`) and
talks to `http://192.168.4.1/`.

## What it shows

- **Radar** — bottom-anchored half-disc, 4 m range, rings per metre, ±60°
  bearing scale, sweep, and one glowing marker + trail per target.
- **Link pill** — `CONNECTING` → `LIVE` / `PIN SCAN` / `BAUD SCAN` /
  `SIGNAL LOST` / `NO LINK`. The pill reflects the board's own `phase` field
  and the frame `age`, so it never claims a lock the radar does not have.
- **Stats** — live frame rate, frame count, frame age, uptime.
- **Pan** — hold ◀ / ▶ to run, STOP, AUTO TRACK, SET ZERO (with confirmation),
  position in steps, angle, current steps/s, and the auto/manual state.
- **Fan** — START/STOP, 0–100 % throttle slider, live pulse width, and a state
  that cannot lie: `ARMING ESC` until the ESC is armed, `SPINNING UP` while the
  ramp is below the requested throttle, `RUNNING` only once the fan is really
  turning, `OFF` otherwise.
- **Targets** — distance, bearing, radial speed, x/y offsets in mm.

## Data it does not fetch

`/api/raw`, the hex dump, and every JSON field the screen does not draw are
ignored by the parser (`lib/device_data.dart`). One `GET /api` every 200 ms,
never two in flight, no polling while the app is backgrounded, and pan/fan
responses are discarded because the next poll carries the authoritative state.

## Run

```bash
# on a phone plugged in over USB (USB debugging on)
flutter run

# point it at another address (station mode, or a fixed LAN IP)
flutter run --dart-define=TS_HOST=192.168.1.42
```

## Build an APK

```bash
flutter build apk --release
# → build/app/outputs/flutter-apk/app-release.apk
```

Install it with `adb install -r build/app/outputs/flutter-apk/app-release.apk`,
or copy it to the phone. Signed with the debug key, which is fine for a home
device; add your own keystore before publishing anywhere.

## Checks

```bash
flutter analyze
flutter test
```

The widget tests use a fake `DeviceApi`, so they run with no hardware and no
network.

## Notes

- The board serves plain HTTP, so `android:usesCleartextTraffic="true"` is set
  in `android/app/src/main/AndroidManifest.xml`. Do not remove it.
- The board's AP has no internet. Android will keep the mobile connection as
  the default route for the internet and still reach `192.168.4.1` on Wi-Fi.
  If the phone insists on mobile data, disable "auto-switch to mobile data" for
  this network.
- `LibDeviceApi` is deliberately not a plugin and has no dependencies beyond
  `package:http` — there is no push, no account, no cloud.
