// -----------------------------------------------------------------------------
// TargetSweep - radar + pan axis
//
// ESP32 + HLK-LD2450 on a stepper-driven head, self-contained: the board serves
// its own web GUI, so no Home Assistant, MQTT or cloud account is needed.
//
//   LD2450 5V  -> 5V          LD2450 TX -> GPIO16  (or whatever the scan finds)
//   LD2450 GND -> GND         LD2450 RX -> GPIO17  (not needed: we only listen)
//
//   Stepper box   PUL+ -> GPIO14    DIR+ -> GPIO27
//                 PUL- -> ESP32 GND  DIR- -> ESP32 GND
//                 ENA+/ENA-         -> leave open (see PAN_EN below)
//                 A+/A- B+/B-       -> one motor winding each
//                 V+/V-             -> battery, 9-42 V, common GND with the board
//   DIP switches: current to the motor's rating, microstep 16 (the 17.78
//                 steps/deg constant below assumes 16).
//
//   BLDC fan ESC signal -> GPIO25, ESC GND -> ESP32 GND. The ESC's own battery
//   feeds the motor; only the signal wire and ground come from the board.
//
// The radar is mounted on the head, so "which way is the target" and "which way
// should the motor turn" are the same question: the tracker runs the axis until
// the nearest target sits near boresight.
//
// Network: if WIFI_SSID is empty (default) the board starts an access point
// called "TargetSweep-Radar", password "targetsweep". Join it and open
// http://192.168.4.1/ . Fill include/secrets.h to join your home network
// instead (falls back to the AP if the join fails).
//
// -----------------------------------------------------------------------------
// SELF-CONFIGURING LINK
//
// Board silkscreen is unreliable: "TX/RX" usually means UART0 (GPIO1/3, the USB
// console), while "TX2/RX2" means GPIO17/16. Rather than trust the labels the
// firmware finds the link itself:
//
//   1. If a pin/baud pair was stored in NVS, probe it first (8 s).
//   2. Otherwise listen on every usable GPIO for 1.5 s and keep the one where
//      bytes actually arrive.
//   3. Cycle the usual baud rates on that pin until frames decode.
//   4. Remember pin + baud in NVS, so following boots lock on immediately.
//
// Reading the serial log:
//   rx=0 lvl=0%          -> nothing drives that pin (power / wire / wrong pin)
//   rx>0, ok=0           -> bytes but no valid frame (wrong baud, or the module
//                           is sitting in configuration mode)
//   ok>0                 -> link good, scan stops
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>

#include "radar.h"
#include "pan.h"
#include "fan.h"
#include "sweep.h"
#include "web_page.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD ""
#endif

// UART2's default pins on the ESP32: RX 16, TX 17. GPIO1/GPIO3 are UART0 (the
// USB console) and must stay free - the CP2102 drives them.
static constexpr int8_t   RADAR_RX   = 16;      // ESP32 RX <- LD2450 TX
static constexpr int8_t   RADAR_TX   = 17;      // ESP32 TX -> LD2450 RX (config only)
static constexpr uint32_t RADAR_BAUD = 256000;
static constexpr uint8_t  LED_PIN    = 2;

// Pan axis: PUL 14, DIR 27, ENA 26.
// GPIO34-39 are INPUT ONLY on the ESP32 and can never drive the box, so the
// step/dir/enable pins must stay in the output-capable range (0-33).
// ENA is active low: GPIO26 is held low for the whole run. On a terminal-block
// (TB6600-style) box leave ENA+/ENA- unwired anyway - that box is enabled while
// its enable opto is open, and driving it can switch it off.
static constexpr int8_t  PAN_STEP = 14;
static constexpr int8_t  PAN_DIR  = 27;
static constexpr int8_t  PAN_EN   = 26;

// BLDC fan on an ESC: 50 Hz servo pulse, 1000 us idle .. 2000 us full.
static constexpr int8_t  FAN_PIN  = 25;
static constexpr uint8_t FAN_DEFAULT_PCT = 25;   // what "Start" resumes to

// Mechanics, from config.h: 200 steps/rev, 16 microsteps, 2:1 pan reduction.
// 6400 steps per head revolution = 17.78 steps per degree.
// If there is a planetary box in front of that, change PAN_GEAR here and the
// limit/degree readout follow automatically.
static constexpr float STEPS_PER_DEG = 200.0f * 16.0f * 2.0f / 360.0f;

// Mechanical travel is +/-75 deg, so the soft limit is 150 deg total. Without a
// home switch this is the only thing that keeps the head out of the end stops.
static constexpr float   PAN_LIMIT_DEG   = 75.0f;
static constexpr int32_t PAN_TRAVEL_LIMIT = (int32_t)(PAN_LIMIT_DEG * STEPS_PER_DEG);

// Tracking: start moving past START_DEG, stop inside STOP_DEG. The gap is
// hysteresis, otherwise the head dithers around boresight at 10 Hz.
static constexpr float    TRACK_START_DEG = 8.0f;
static constexpr float    TRACK_STOP_DEG  = 4.0f;
static constexpr uint32_t TRACK_MIN_SPS   = 250;
static constexpr uint32_t TRACK_MAX_SPS   = 700;
static constexpr uint32_t TRACK_LOST_MS   = 800;    // no frame for this long = stop

// Which way is "positive"? On this bench a target on the right reads as a
// positive bearing but the motor has to turn the other way, so the sign is
// flipped in one place instead of at every call site. Change to +1 if the
// motor and the radar ever end up mounted the other way round.
static constexpr int8_t PAN_SIGN = -1;

// Boot self-test: home the head by walking it out and back in 5 deg steps, slowly
// enough to watch. A dead driver, a missing supply or a loose coil shows up on
// the bench before the web UI is even reachable.
static constexpr float    PAN_SELFTEST_DEG      = 10.0f;  // out and back from home
static constexpr float    PAN_SELFTEST_CHUNK_DEG = 5.0f;  // one step at a time
static constexpr uint32_t PAN_SELFTEST_SPS      = 100;
static constexpr uint16_t PAN_SELFTEST_PAUSE_MS = 400;    // dwell between steps


// GPIOs the radar's TX may be wired to. The motor pins are excluded here
// (PUL 14, DIR 27, ENA 26, ESC 25): a rescan must never hand one of them to the
// UART behind the stepper's or the ESC's back.
static const int8_t PIN_LIST[] = {16, 17, 15, 4, 5, 18, 19, 21,
                                  22, 23, 34, 35, 36, 39};
static constexpr uint8_t  PIN_COUNT = sizeof(PIN_LIST) / sizeof(PIN_LIST[0]);

static const uint32_t BAUD_LIST[] = {256000, 115200, 9600, 230400, 460800, 57600};
static constexpr uint8_t  BAUD_COUNT = sizeof(BAUD_LIST) / sizeof(BAUD_LIST[0]);

static constexpr uint32_t PROBE_MS   = 8000;   // try the remembered pin this long
static constexpr uint32_t PIN_MS     = 1500;   // per candidate pin
static constexpr uint32_t BAUD_MS    = 5000;   // per baud rate
static constexpr uint32_t RETRY_MS   = 20000;  // rescan interval when nothing works

static const char* AP_SSID = "TargetSweep-Radar";
static const char* AP_PASS = "targetsweep";

enum ScanPhase : uint8_t { PH_PROBE, PH_PIN, PH_BAUD, PH_LOCKED, PH_GIVEUP };
static const char* phaseName(ScanPhase p) {
  switch (p) {
    case PH_PROBE:  return "probe";
    case PH_PIN:    return "pin-scan";
    case PH_BAUD:   return "baud-scan";
    case PH_LOCKED: return "locked";
    default:        return "retry";
  }
}

static RadarLink radar;
static WebServer server(80);
static Preferences prefs;
static uint32_t  lastStats = 0;

static PanAxis pan;
static FanEsc  fan;
static Sweep   sweep;
static uint8_t fanLastPct = FAN_DEFAULT_PCT;   // remembered throttle for "on"
static bool    autoMode = true;    // false once the user takes manual control
static bool    tracking = false;   // hysteresis latch
static uint32_t lastTrack = 0;
static uint32_t lastTargetSeen = 0;
static bool     inTracking = false;
static uint32_t trackingEndedAt = 0;
static uint8_t  personSel = 0;     // 0=p1, 1=p2, 2=p3, human-readable p1/p2/p3

static ScanPhase phase      = PH_PROBE;
static uint8_t   pinIdx     = 0;
static uint8_t   baudIdx    = 0;
static uint32_t  stepStart  = 0;
static uint32_t  stepBytes  = 0;
static int8_t    scanPin    = RADAR_RX;
static bool      haveStored = false;

static uint32_t lvlHigh = 0;   // samples of the scanned pin seen high
static uint32_t lvlN    = 0;   // total samples this window

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
// Percent of samples in which the RX pin sat high. An idle UART line is high,
// so ~100% means something is driving the pin; ~0% means it is unpowered,
// floating or held low.
static uint8_t rxLevelPct() {
  if (lvlN == 0) return 0;
  return (uint8_t)((lvlHigh * 100u) / lvlN);
}

static void beginStep(uint32_t now) {
  stepStart = now;
  stepBytes = radar.bytesRx();
  radar.resetCapture();
  lvlHigh = 0;
  lvlN = 1;   // avoid a divide by zero before the first sample lands
}

static void printCapture(const char* tag) {
  const uint8_t* c = radar.capture();
  const uint8_t  n = radar.captureLen();
  const uint8_t  m = n < 16 ? n : 16;
  Serial.printf("%s %uB:", tag, (unsigned)n);
  for (uint8_t i = 0; i < m; i++) Serial.printf(" %02X", c[i]);
  if (n > m) Serial.print(" ...");
  Serial.println();
}

static void lockLink() {
  phase = PH_LOCKED;
  Serial.printf("[radar] LOCKED on GPIO%d at %lu baud\n",
                (int)scanPin, (unsigned long)radar.baud());
  if (!haveStored || prefs.getChar("rx", 0) != scanPin ||
      prefs.getULong("baud", 0) != radar.baud()) {
    prefs.putChar("rx", scanPin);
    prefs.putULong("baud", radar.baud());
    haveStored = true;
    Serial.println("[radar] pin + baud saved to NVS");
  }
}

static void listenOn(int8_t pin, uint32_t now) {
  scanPin = pin;
  radar.setRxPin(pin);
  radar.setBaud(radar.baud());   // re-attach with the same rate, pins updated
  beginStep(now);
  Serial.printf("[scan] listening on GPIO%d @ %lu baud\n",
                (int)pin, (unsigned long)radar.baud());
}

static void startPinScan(uint32_t now) {
  phase  = PH_PIN;
  pinIdx = 0;
  listenOn(PIN_LIST[0], now);
}

static void startBaudScan(uint32_t now) {
  phase   = PH_BAUD;
  baudIdx = 0;
  radar.setBaud(BAUD_LIST[0]);
  beginStep(now);
  Serial.printf("[scan] GPIO%d has traffic, trying %lu baud\n",
                (int)scanPin, (unsigned long)BAUD_LIST[0]);
}

// ---------------------------------------------------------------------------
// Tracking
// ---------------------------------------------------------------------------
// Nearest live target -> bearing -> run the pan axis toward boresight. This is
// deliberately direction-only: no absolute angle, so no homing required yet.
static const RadarTarget* nearestTarget(float& angleDeg, uint8_t selIdx) {
  const RadarFrame& f = radar.frame();
  const RadarTarget* best = nullptr;
  int32_t bestD2 = INT32_MAX;

  for (uint8_t i = 0; i < LD_MAX_TARGETS; i++) {
    if (i != selIdx) continue;  // only consider the selected person
    const RadarTarget& t = f.targets[i];
    if (!t.valid) continue;
    const int32_t d2 = (int32_t)t.x_mm * t.x_mm + (int32_t)t.y_mm * t.y_mm;
    if (d2 < bestD2) { bestD2 = d2; best = &t; }
  }
  if (!best) return nullptr;

  angleDeg = atan2f((float)best->x_mm, (float)best->y_mm) * 57.2957795f;
  return best;
}

static void updateTracking() {
  if (!autoMode) {
    sweep.pause();
    return;                // manual commands own the motor
  }

  const uint32_t now = millis();

  if (radar.ageMs() > TRACK_LOST_MS) {
    pan.stop();
    tracking = false;
    if (inTracking) { inTracking = false; trackingEndedAt = now; }
    // resume oscillation only after 3 s without a target + 200 ms settle
    if (now - lastTargetSeen >= 3000 &&
        (trackingEndedAt == 0 || now - trackingEndedAt >= 200)) {
      sweep.resume(pan.pos());
    }
    return;
  }

  float ang = 0.0f;
  if (!nearestTarget(ang, personSel)) {
    pan.stop();
    tracking = false;
    if (inTracking) { inTracking = false; trackingEndedAt = now; }
    if (now - lastTargetSeen >= 3000 &&
        (trackingEndedAt == 0 || now - trackingEndedAt >= 200)) {
      sweep.resume(pan.pos());
    }
    return;
  }

  // a live target is present: tracking wins over oscillation
  lastTargetSeen = now;
  inTracking = true;
  trackingEndedAt = 0;
  sweep.pause();

  const float a = fabsf(ang);
  if (a > TRACK_START_DEG) tracking = true;
  if (a < TRACK_STOP_DEG)  tracking = false;

  if (!tracking) {
    pan.stop();
    return;
  }

  uint32_t sps = (uint32_t)(TRACK_MIN_SPS + a * 30.0f);
  if (sps > TRACK_MAX_SPS) sps = TRACK_MAX_SPS;
  pan.spin((int8_t)(ang > 0 ? PAN_SIGN : -PAN_SIGN), sps);
}

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------
static void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE_HTML);
}

static void handleApi() {
  const RadarFrame& f = radar.frame();
  const bool ap = (WiFi.getMode() == WIFI_AP);
  const String ip = ap ? WiFi.softAPIP().toString() : WiFi.localIP().toString();

  char buf[1400];
  int n = snprintf(buf, sizeof(buf),
                   "{\"ms\":%lu,\"age\":%lu,\"frames\":%lu,\"bad\":%lu,"
                   "\"rx\":%lu,\"lvl\":%u,\"baud\":%lu,\"pin\":%d,\"phase\":\"%s\","
                   "\"count\":%u,\"mode\":\"%s\",\"ip\":\"%s\","
                   "\"pan\":{\"p\":%ld,\"g\":%d,\"d\":%d,\"s\":%lu,\"m\":\"%s\"},"
                   "\"fan\":{\"on\":%d,\"t\":%u,\"p\":%u,\"us\":%u,\"arm\":%d},\"targets\":[",
                   (unsigned long)millis(), (unsigned long)radar.ageMs(),
                   (unsigned long)radar.framesOk(), (unsigned long)radar.framesBad(),
                   (unsigned long)radar.bytesRx(), (unsigned)rxLevelPct(),
                   (unsigned long)radar.baud(), (int)scanPin,
                   phaseName(phase), (unsigned)f.count,
                   ap ? "AP" : "STA", ip.c_str(),
                   (long)pan.pos(), (int)(pan.pos() / STEPS_PER_DEG),
                   (int)pan.dir(),
                   (unsigned long)pan.sps(), autoMode ? "auto" : "manual",
                   fan.on() ? 1 : 0, (unsigned)fan.target(), (unsigned)fan.percent(),
                   (unsigned)fan.us(), fan.armed() ? 1 : 0);
  if (n < 0) n = 0;
  if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;

  for (uint8_t i = 0; i < LD_MAX_TARGETS && n < (int)sizeof(buf) - 80; i++) {
    const RadarTarget& t = f.targets[i];
    n += snprintf(buf + n, sizeof(buf) - n,
                  "%s{\"v\":%s,\"x\":%d,\"y\":%d,\"s\":%d,\"d\":%u}",
                  i ? "," : "", t.valid ? "true" : "false",
                  (int)t.x_mm, (int)t.y_mm, (int)t.speed_cms, (unsigned)t.dist_mm);
  }
  if (n < (int)sizeof(buf) - 3) {
    buf[n++] = ']';
    // osc block
    n += snprintf(buf + n, sizeof(buf) - n,
                  ",\"osc\":{\"on\":%d,\"l\":%d,\"r\":%d,\"s\":%lu,\"z\":[",
                  sweep.enabled() ? 1 : 0, (int)sweep.left(), (int)sweep.right(),
                  (unsigned long)sweep.speed());
    for (uint8_t i = 0; i < sweep.zoneCount() && n < (int)sizeof(buf) - 40; i++) {
      const SweepZone* z = sweep.zones();
      n += snprintf(buf + n, sizeof(buf) - n,
                    "%s{\"a\":%d,\"b\":%d,\"p\":%u}",
                    i ? "," : "", (int)z[i].a, (int)z[i].b, (unsigned)z[i].pct);
    }
    if (n < (int)sizeof(buf) - 20) {
      n += snprintf(buf + n, sizeof(buf) - n, "],\"active\":%d}",
                    sweep.active() ? 1 : 0);
    }
    if (n < (int)sizeof(buf) - 2) {
      buf[n++] = '}';
      buf[n] = '\0';
    }
  }

  server.sendHeader("Cache-Control", "no-store");
  // person selection
  n += snprintf(buf + n, sizeof(buf) - n, ",\"person\":%d", (unsigned)personSel);
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

// Manual pan control + auto/manual switch. Small and separate from /api so the
// page can command the motor without re-reading the whole radar frame.
// BLDC fan. Percent is throttle, not RPM: 0 stops, 10-30 is a slow indoor-fan
// pace, 100 is the ESC's maximum. Kept apart from /api/pan so the slider can
// stream updates while the radar plot keeps polling.
static void handleFan() {
  const String cmd = server.hasArg("cmd") ? server.arg("cmd") : "";
  const bool hasPct = server.hasArg("pct");
  int pct = hasPct ? server.arg("pct").toInt() : -1;
  if (pct < 0)   pct = 0;
  if (pct > 100) pct = 100;

  if (cmd == "set") {
    fan.setPercent((uint8_t)pct);
    if (pct > 0) fanLastPct = (uint8_t)pct;
  } else if (cmd == "on") {
    fan.setPercent((uint8_t)(hasPct && pct > 0 ? pct : fanLastPct));
  } else if (cmd == "off" || cmd == "stop") {
    fan.off();
  }

  char buf[128];
  snprintf(buf, sizeof(buf),
           "{\"on\":%d,\"t\":%u,\"p\":%u,\"us\":%u,\"arm\":%d}",
           fan.on() ? 1 : 0, (unsigned)fan.target(), (unsigned)fan.percent(),
           (unsigned)fan.us(), fan.armed() ? 1 : 0);

  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

static void handlePan() {
  const String cmd = server.hasArg("cmd") ? server.arg("cmd") : "";
  bool testOk = true;

  if (cmd == "auto") {
    autoMode = true;
    tracking = false;           // let the next frame decide
    inTracking = false;
    trackingEndedAt = millis();
  } else if (cmd == "left" || cmd == "right") {
    autoMode = false;
    sweep.pause();
    uint32_t sps = server.hasArg("sps") ? (uint32_t)server.arg("sps").toInt() : 600;
    if (sps < 50)   sps = 50;
    if (sps > 3000) sps = 3000;
    pan.spin((int8_t)(cmd == "right" ? PAN_SIGN : -PAN_SIGN), sps);
  } else if (cmd == "stop") {
    autoMode = false;
    sweep.pause();
    pan.stop();
  } else if (cmd == "zero") {
    autoMode = false;
    sweep.pause();
    pan.stop();
    pan.zero();
  } else if (cmd == "test") {
    // On-demand wiggle: the same routine the boot self-test runs, so the motor
    // can be proven from a browser without touching the driver wiring. Blocks
    // this request for about a second, which is fine for a one-shot test.
    autoMode = false;
    sweep.pause();
    pan.stop();
    const int32_t span = (int32_t)(PAN_SELFTEST_DEG * STEPS_PER_DEG + 0.5f);
    const uint32_t t0 = millis();
    testOk = pan.selfTest(span, PAN_SELFTEST_SPS);
    Serial.printf("[pan] test %s in %lu ms, pos=%ld steps\n",
                  testOk ? "finished" : "TIMED OUT",
                  (unsigned long)(millis() - t0), (long)pan.pos());
  }

  char buf[160];
  snprintf(buf, sizeof(buf),
           "{\"p\":%ld,\"g\":%d,\"d\":%d,\"s\":%lu,\"m\":\"%s\",\"ok\":%d}",
           (long)pan.pos(), (int)(pan.pos() / STEPS_PER_DEG),
           (int)pan.dir(), (unsigned long)pan.sps(),
           autoMode ? "auto" : "manual", testOk ? 1 : 0);

  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

// Oscillation control: on/off + range/zones/speed.
static void handleOsc() {
  const String cmd = server.hasArg("cmd") ? server.arg("cmd") : "";

  if (cmd == "on") {
    sweep.setEnabled(true);
  } else if (cmd == "off") {
    sweep.setEnabled(false);
  } else if (cmd == "set") {
    float left = sweep.left();
    float right = sweep.right();
    if (server.hasArg("left") && server.arg("left").length() > 0)
      left = server.arg("left").toFloat();
    if (server.hasArg("right") && server.arg("right").length() > 0)
      right = server.arg("right").toFloat();
    sweep.setRange(left, right);
    if (server.hasArg("speed") && server.arg("speed").length() > 0)
      sweep.setSpeed((uint32_t)server.arg("speed").toInt());

    // person selection (p1=p0, p2=p1, p3=p2)
    if (server.hasArg("person") && server.arg("person").length() > 0) {
      personSel = constrain(server.arg("person").toInt(), 0, 2);
    }

    SweepZone zs[2];
    uint8_t zc = 0;
    if (server.hasArg("z1a") && server.arg("z1a").length() > 0 &&
        server.hasArg("z1b") && server.arg("z1b").length() > 0) {
      zs[zc].a = server.arg("z1a").toFloat();
      zs[zc].b = server.arg("z1b").toFloat();
      zs[zc].pct = server.hasArg("z1p") && server.arg("z1p").length() > 0
                     ? (uint8_t)server.arg("z1p").toInt() : 35;
      zc++;
    }
    if (server.hasArg("z2a") && server.arg("z2a").length() > 0 &&
        server.hasArg("z2b") && server.arg("z2b").length() > 0) {
      zs[zc].a = server.arg("z2a").toFloat();
      zs[zc].b = server.arg("z2b").toFloat();
      zs[zc].pct = server.hasArg("z2p") && server.arg("z2p").length() > 0
                     ? (uint8_t)server.arg("z2p").toInt() : 35;
      zc++;
    }
    sweep.setZones(zs, zc);
  }

  char buf[256];
  int n = snprintf(buf, sizeof(buf),
                   "{\"on\":%d,\"l\":%d,\"r\":%d,\"s\":%lu,\"z\":[",
                   sweep.enabled() ? 1 : 0, (int)sweep.left(), (int)sweep.right(),
                   (unsigned long)sweep.speed());
  for (uint8_t i = 0; i < sweep.zoneCount() && n < (int)sizeof(buf) - 40; i++) {
    const SweepZone* z = sweep.zones();
    n += snprintf(buf + n, sizeof(buf) - n,
                  "%s{\"a\":%d,\"b\":%d,\"p\":%u}",
                  i ? "," : "", (int)z[i].a, (int)z[i].b, (unsigned)z[i].pct);
  }
  if (n < (int)sizeof(buf) - 20) {
    n += snprintf(buf + n, sizeof(buf) - n, "],\"active\":%d}",
                  sweep.active() ? 1 : 0);
  }

  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

// Raw hex of the first bytes seen on the current pin, for eyeballing on a phone
// when the serial port is not available.
static void handleRaw() {
  const uint8_t* c = radar.capture();
  const uint8_t  n = radar.captureLen();
  const uint8_t  m = n < 48 ? n : 48;

  char buf[200];
  int p = snprintf(buf, sizeof(buf),
                   "{\"pin\":%d,\"baud\":%lu,\"rx\":%lu,\"phase\":\"%s\",\"hex\":\"",
                   (int)scanPin, (unsigned long)radar.baud(),
                   (unsigned long)radar.bytesRx(), phaseName(phase));
  for (uint8_t i = 0; i < m && p < (int)sizeof(buf) - 4; i++) {
    p += snprintf(buf + p, sizeof(buf) - p, "%02X", c[i]);
  }
  if (p < (int)sizeof(buf) - 2) {
    buf[p++] = '"';
    buf[p++] = '}';
    buf[p] = '\0';
  }

  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", buf);
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------
static bool joinSta() {
  if (strlen(WIFI_SSID) == 0) return false;

  WiFi.mode(WIFI_STA);
  WiFi.setHostname("targetsweep");
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  const uint32_t start = millis();
  while (millis() - start < 15000) {
    if (WiFi.status() == WL_CONNECTED) return true;
    delay(250);
  }

  Serial.printf("[wifi] could not join \"%s\" (status %d), using fallback AP\n",
                WIFI_SSID, (int)WiFi.status());
  WiFi.disconnect(true);
  delay(100);
  return false;
}

static void startNetwork() {
  if (joinSta()) {
    Serial.printf("[wifi] STA \"%s\" ip=%s rssi=%d\n", WIFI_SSID,
                  WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    Serial.printf("[wifi] AP \"%s\" pass \"%s\" ip=%s\n", AP_SSID, AP_PASS,
                  WiFi.softAPIP().toString().c_str());
  }

  if (MDNS.begin("targetsweep")) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("[wifi] mDNS: http://targetsweep.local/");
  }
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== TargetSweep Radar Viewer ===");

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // Start the pan task before Wi-Fi: it must be idle but ready when the first
  // radar frame arrives.
  pan.begin(PAN_STEP, PAN_DIR, PAN_EN);
  pan.setLimit(PAN_TRAVEL_LIMIT);
  pan.spin(0, 0);   // idle until a target shows up

  // Walk the head +/-PAN_SELFTEST_DEG now, while nothing else is driving it.
  // If the shaft stays still the fault is on the driver side, not in the GUI.
  const int32_t selftestSteps = (int32_t)(PAN_SELFTEST_DEG * STEPS_PER_DEG + 0.5f);
  const int32_t chunkSteps    = (int32_t)(PAN_SELFTEST_CHUNK_DEG * STEPS_PER_DEG + 0.5f);
  Serial.printf("[pan] self-test: %.0f deg steps to +/-%.0f deg (%ld steps/chunk) at %lu sps, %u ms dwell\n",
                (double)PAN_SELFTEST_CHUNK_DEG, (double)PAN_SELFTEST_DEG,
                (long)chunkSteps, (unsigned long)PAN_SELFTEST_SPS,
                (unsigned)PAN_SELFTEST_PAUSE_MS);
  const uint32_t selftestT0 = millis();
  const bool selftestOk =
      pan.selfTest(selftestSteps, PAN_SELFTEST_SPS, chunkSteps, PAN_SELFTEST_PAUSE_MS);
  Serial.printf("[pan] self-test %s in %lu ms, pos=%ld steps (%d deg)\n",
                selftestOk ? "finished" : "TIMED OUT",
                (unsigned long)(millis() - selftestT0),
                (long)pan.pos(), (int)(pan.pos() / STEPS_PER_DEG));
  pan.zero();

  sweep.begin(&pan, PAN_TRAVEL_LIMIT, STEPS_PER_DEG);

  // The ESC needs its minimum pulse while it boots, so start it before Wi-Fi
  // and before anything else can ask for throttle.
  fan.begin(FAN_PIN);
  Serial.printf("[fan] ESC on GPIO%d, arming for %lu ms at 1000 us\n",
                (int)FAN_PIN, (unsigned long)FanEsc::ARM_MS);

  // TX goes to UART2's default pin 17 so the module's RX has a defined level;
  // the firmware still only ever listens.
  prefs.begin("radar", false);
  const int8_t   storedRx   = prefs.getChar("rx", 0);
  const uint32_t storedBaud = prefs.getULong("baud", RADAR_BAUD);
  haveStored = (storedRx > 0);

  if (haveStored) {
    scanPin = storedRx;
    radar.begin(Serial2, scanPin, RADAR_TX, storedBaud);
    phase = PH_PROBE;
    Serial.printf("[radar] probing remembered GPIO%d @ %lu baud\n",
                  (int)scanPin, (unsigned long)storedBaud);
  } else {
    scanPin = RADAR_RX;
    radar.begin(Serial2, scanPin, RADAR_TX, RADAR_BAUD);
    phase = PH_PIN;
    Serial.printf("[radar] no saved link, scanning pins for the LD2450\n");
  }

  startNetwork();

  server.on("/", handleRoot);
  server.on("/api", handleApi);
  server.on("/api/pan", handlePan);
  server.on("/api/fan", handleFan);
  server.on("/api/osc", handleOsc);
  server.on("/api/raw", handleRaw);
  server.on("/favicon.ico", []() { server.send(204); });
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
  server.begin();
  Serial.println("[http] listening on port 80");

  lastTargetSeen = millis();
  beginStep(millis());
  if (phase == PH_PIN) listenOn(PIN_LIST[0], millis());
}

void loop() {
  radar.poll();
  server.handleClient();
  fan.update();      // slews toward the requested throttle, non-blocking

  const uint32_t now = millis();

  // Serial test console. Typing a character in the monitor is the quickest way
  // to prove the axis when the web UI is not open:
  //   t = wiggle +/-PAN_SELFTEST_DEG   l / r = run left / right   s = stop
  while (Serial.available()) {
    const int c = Serial.read();
    if (c == 't' || c == 'T') {
      autoMode = false;
      sweep.pause();
      pan.stop();
      const int32_t span = (int32_t)(PAN_SELFTEST_DEG * STEPS_PER_DEG + 0.5f);
      const uint32_t t0 = millis();
      const bool ok = pan.selfTest(span, PAN_SELFTEST_SPS);
      Serial.printf("[pan] serial test %s in %lu ms, pos=%ld steps\n",
                    ok ? "finished" : "TIMED OUT",
                    (unsigned long)(millis() - t0), (long)pan.pos());
    } else if (c == 'l' || c == 'L' || c == 'r' || c == 'R') {
      autoMode = false;
      sweep.pause();
      pan.spin((int8_t)((c == 'r' || c == 'R') ? PAN_SIGN : -PAN_SIGN), 600);
      Serial.println("[pan] serial run, 's' to stop");
    } else if (c == 's' || c == 'S') {
      autoMode = false;
      sweep.pause();
      pan.stop();
      Serial.println("[pan] stopped");
    }
  }

  // Sample the scanned pin directly. digitalRead() reads the pad input register,
  // so it still reports the line level while the pin is muxed to the UART.
  lvlN++;
  if (digitalRead(scanPin)) lvlHigh++;

  // ---- link discovery -----------------------------------------------------
  if (phase != PH_LOCKED) {
    if (radar.framesOk() > 0) {
      lockLink();
    } else {
      switch (phase) {
        case PH_PROBE:
          if (now - stepStart >= PROBE_MS) {
            if (radar.bytesRx() != stepBytes) {
              startBaudScan(now);
            } else {
              Serial.printf("[scan] remembered GPIO%d is silent, rescanning\n",
                            (int)scanPin);
              startPinScan(now);
            }
          }
          break;

        case PH_PIN:
          if (now - stepStart >= PIN_MS) {
            const uint32_t got = radar.bytesRx() - stepBytes;
            const uint8_t  lvl = rxLevelPct();
            if (got > 0) {
              Serial.printf("[scan] GPIO%d <- %lu bytes (lvl=%u%%)\n",
                            (int)scanPin, (unsigned long)got, (unsigned)lvl);
              printCapture("[scan] raw");
              startBaudScan(now);
            } else {
              Serial.printf("[scan] GPIO%d: nothing (lvl=%u%%)\n",
                            (int)scanPin, (unsigned)lvl);
              pinIdx = (uint8_t)(pinIdx + 1);
              if (pinIdx >= PIN_COUNT) {
                phase = PH_GIVEUP;
                beginStep(now);
                Serial.println("[scan] no traffic on any pin - check the module's "
                               "5 V supply and that its TX wire is on a GPIO");
              } else {
                listenOn(PIN_LIST[pinIdx], now);
              }
            }
          }
          break;

        case PH_BAUD:
          if (now - stepStart >= BAUD_MS) {
            const uint32_t got = radar.bytesRx() - stepBytes;
            Serial.printf("[scan] %lu baud -> %lu bytes, lvl=%u%%, hex:",
                          (unsigned long)radar.baud(), (unsigned long)got,
                          (unsigned)rxLevelPct());
            const uint8_t* c = radar.capture();
            const uint8_t  n = radar.captureLen();
            const uint8_t  m = n < 12 ? n : 12;
            for (uint8_t i = 0; i < m; i++) Serial.printf(" %02X", c[i]);
            Serial.println();

            baudIdx = (uint8_t)((baudIdx + 1) % BAUD_COUNT);
            if (baudIdx == 0) {
              // Full sweep of rates on this pin and still no frame: it was noise,
              // not the radar. Move on to the next candidate pin.
              Serial.printf("[scan] no frames on GPIO%d at any rate, skipping\n",
                            (int)scanPin);
              radar.setBaud(RADAR_BAUD);
              pinIdx = (uint8_t)(pinIdx + 1);
              if (pinIdx >= PIN_COUNT) {
                phase = PH_GIVEUP;
                beginStep(now);
                Serial.println("[scan] radar not found - check the module's 5 V "
                               "supply and that its TX wire reaches a GPIO");
              } else {
                listenOn(PIN_LIST[pinIdx], now);
              }
            } else {
              radar.setBaud(BAUD_LIST[baudIdx]);
              beginStep(now);
            }
          }
          break;

        case PH_GIVEUP:
          if (now - stepStart >= RETRY_MS) startPinScan(now);
          break;

        default:
          break;
      }
    }
  }

  // ---- pan tracking -------------------------------------------------------
  // 20 Hz is plenty against a 10 Hz sensor and keeps atan2f off the hot path.
  if (now - lastTrack >= 50) {
    lastTrack = now;
    updateTracking();
    sweep.update(pan.pos());
  }

  // Solid = frames flowing, slow blink = link lost, fast blink = never seen.
  if (radar.framesOk() == 0) {
    digitalWrite(LED_PIN, ((now / 120) & 1u) ? HIGH : LOW);
  } else if (radar.ageMs() > 1500) {
    digitalWrite(LED_PIN, ((now / 250) & 1u) ? HIGH : LOW);
  } else {
    digitalWrite(LED_PIN, HIGH);
  }

  if (now - lastStats >= 2000) {
    lastStats = now;
    const RadarFrame& f = radar.frame();
    Serial.printf("[radar] ok=%lu bad=%lu rx=%lu lvl=%u%% pin=%d baud=%lu %s age=%lums targets=%u",
                  (unsigned long)radar.framesOk(), (unsigned long)radar.framesBad(),
                  (unsigned long)radar.bytesRx(), (unsigned)rxLevelPct(),
                  (int)scanPin, (unsigned long)radar.baud(), phaseName(phase),
                  (unsigned long)radar.ageMs(), (unsigned)f.count);
    for (uint8_t i = 0; i < LD_MAX_TARGETS; i++) {
      if (f.targets[i].valid) {
        Serial.printf("  T%u(%d,%d)", (unsigned)(i + 1),
                      (int)f.targets[i].x_mm, (int)f.targets[i].y_mm);
      }
    }
    Serial.printf("  fan=%u%%/%uus  pan=%ldst/%ddeg %lusps dir=%d",
                  (unsigned)fan.percent(), (unsigned)fan.us(),
                  (long)pan.pos(), (int)(pan.pos() / STEPS_PER_DEG),
                  (unsigned long)pan.sps(), (int)pan.dir());
    Serial.println();

    lvlHigh = 0;
    lvlN = 0;
  }

  delay(1);
}
