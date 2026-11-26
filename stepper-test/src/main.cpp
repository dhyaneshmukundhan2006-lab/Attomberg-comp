// -----------------------------------------------------------------------------
// TargetSweep - stepper bench test
//
// The smallest firmware that can prove the pan axis works: one step/dir driver,
// one motor, a web page. No radar, no homing switch, no NVS.
//
//   PUL+  -> GPIO26      PUL-  -> ESP32 GND
//   DIR+  -> GPIO27      DIR-  -> ESP32 GND
//   ENA+  -> (not used)  ENA-  -> (not used)
//
// ENA is deliberately left unwired: a TB6600 is enabled by default, and the
// enable terminal was what broke direction on this bench (a stray bridge held
// DIR at one level). Release-of-holding-torque can come back once the wiring is
// trusted.
//
// On boot it waits 2 s, then runs a demo: 3200 steps one way, pause, 3200 back.
// That is four motor turns at 1/16 microstepping - visible even through a
// gearbox. Then join AP "TargetSweep-Step" / "stepper" and open
// http://192.168.4.1/ for hold-to-run, nudge, speed and step control.
//
// Safety: the driver must have its own 12-24 V supply, its current DIP switches
// set to the motor's rating, and a common ground with the ESP32. Never unplug
// the motor while the driver is powered.
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>

#include "web_page.h"

static constexpr int8_t PIN_STEP = 26;
static constexpr int8_t PIN_DIR  = 27;
static constexpr int8_t PIN_EN   = 14;   // kept for later; ENA is unwired today
static constexpr int8_t PIN_LED  = 2;

static constexpr uint32_t STEP_PULSE_US = 4;      // > 2.5 us for most drivers
static constexpr uint32_t DEFAULT_SPS    = 800;    // steps per second
static constexpr int32_t  DEFAULT_JOG    = 400;    // steps per nudge
static constexpr int32_t  DEMO_STEPS     = 3200;   // one motor turn at 1/16
static constexpr uint32_t DEMO_PAUSE_MS  = 700;
static constexpr int32_t  TRAVEL_LIMIT   = 1000000;  // keep int32 arithmetic sane

// Shared between the HTTP task (core 1) and the step task (core 0). Every
// multi-field read/write happens inside the critical section so a jog can never
// be applied half-way.
static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

static volatile int32_t  gPos     = 0;              // steps actually emitted
static volatile int32_t  gTarget  = 0;              // steps we want to be at
static volatile uint32_t gSps     = DEFAULT_SPS;    // pulse rate
static volatile int32_t  gJog     = DEFAULT_JOG;    // steps per nudge
static volatile bool     gEnabled = true;
static volatile bool     gDemo    = false;
static volatile int8_t   gDemoDir = 1;
static volatile int8_t   gSpin    = 0;              // +1 / -1 = run until stopped
static volatile bool     gMoving  = false;

static WebServer server(80);

// ---------------------------------------------------------------------------
// Motion
// ---------------------------------------------------------------------------
// One pulse at a time, no acceleration: at the rates used here a NEMA17 starts
// and stops without losing steps, and a trapezoid would only add tuning bugs to
// a first bring-up. Acceleration belongs in PanAxis, not in this test.
static void stepTask(void*) {
  for (;;) {
    int32_t  target, pos;
    uint32_t sps;
    bool     en, demo;
    int8_t   spin;

    portENTER_CRITICAL(&gMux);
    target = gTarget;
    pos    = gPos;
    sps    = gSps;
    en     = gEnabled;
    demo   = gDemo;
    spin   = gSpin;
    portEXIT_CRITICAL(&gMux);

    digitalWrite(PIN_EN, en ? LOW : HIGH);

    bool dir  = false;
    bool step = false;

    if (spin != 0) {                 // hold-to-run: ignore the target entirely
      dir  = (spin > 0);
      step = true;
    } else if (target != pos) {
      dir  = (target > pos);
      step = true;
    }

    if (!step) {
      gMoving = false;
      if (demo && spin == 0) {
        // Leg finished: reverse and queue the next one.
        int8_t d = (int8_t)-gDemoDir;
        portENTER_CRITICAL(&gMux);
        gDemoDir = d;
        gTarget  = pos + d * DEMO_STEPS;
        portEXIT_CRITICAL(&gMux);
        vTaskDelay(pdMS_TO_TICKS(DEMO_PAUSE_MS));
      } else {
        vTaskDelay(pdMS_TO_TICKS(1));
      }
      continue;
    }

    gMoving = true;

    digitalWrite(PIN_DIR, dir ? HIGH : LOW);

    digitalWrite(PIN_STEP, HIGH);
    delayMicroseconds(STEP_PULSE_US);
    digitalWrite(PIN_STEP, LOW);

    portENTER_CRITICAL(&gMux);
    gPos = pos + (dir ? 1 : -1);
    portEXIT_CRITICAL(&gMux);

    // Pace the next pulse. 1e6/sps is the period; the pulse itself already
    // consumed STEP_PULSE_US of it.
    const uint32_t period = 1000000UL / (sps ? sps : 1);
    const uint32_t rest   = (period > STEP_PULSE_US) ? period - STEP_PULSE_US : 1;

    // Busy-wait, not vTaskDelay: a 1 ms tick would round this to milliseconds
    // and make the motor scream at a few steps per second.
    const uint32_t start = micros();
    while (micros() - start < rest) { }
  }
}

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------
static void sendJson(const char* body) {
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "application/json", body);
}

static int32_t clampTarget(int32_t pos, int32_t want) {
  int64_t d = (int64_t)want - (int64_t)pos;
  if (d >  TRAVEL_LIMIT) d =  TRAVEL_LIMIT;
  if (d < -TRAVEL_LIMIT) d = -TRAVEL_LIMIT;
  return (int32_t)((int64_t)pos + d);
}

static void handleApi() {
  const String cmd = server.hasArg("cmd") ? server.arg("cmd") : "";

  int32_t pos, target, jog;
  uint32_t sps;
  bool en, demo;
  int8_t spin;

  portENTER_CRITICAL(&gMux);
  pos    = gPos;
  target = gTarget;
  sps    = gSps;
  en     = gEnabled;
  demo   = gDemo;
  jog    = gJog;
  spin   = gSpin;
  portEXIT_CRITICAL(&gMux);

  if (cmd == "left" || cmd == "right") {
    const int32_t n = server.hasArg("steps") ? server.arg("steps").toInt() : jog;
    if (n < 1 || n > TRAVEL_LIMIT) {
      // ignore a nonsense request rather than spin forever
    } else {
      portENTER_CRITICAL(&gMux);
      gDemo   = false;
      gSpin   = 0;
      gJog    = n;
      // Accumulate: repeated taps must walk further, not restart the move.
      gTarget = clampTarget(pos, target + (cmd == "right" ? n : -n));
      portEXIT_CRITICAL(&gMux);
    }
  } else if (cmd == "spin") {
    const bool right = server.hasArg("dir") ? server.arg("dir") == "right" : true;
    portENTER_CRITICAL(&gMux);
    gDemo   = false;
    gSpin   = right ? 1 : -1;
    gTarget = pos;
    portEXIT_CRITICAL(&gMux);
  } else if (cmd == "stop") {
    portENTER_CRITICAL(&gMux);
    gDemo   = false;
    gSpin   = 0;
    gTarget = gPos;
    portEXIT_CRITICAL(&gMux);
  } else if (cmd == "zero") {
    if (!gMoving && gSpin == 0) {
      portENTER_CRITICAL(&gMux);
      gDemo   = false;
      gPos    = 0;
      gTarget = 0;
      portEXIT_CRITICAL(&gMux);
    }
  } else if (cmd == "demo") {
    portENTER_CRITICAL(&gMux);
    gSpin    = 0;
    gDemo    = true;
    gDemoDir = 1;
    gTarget  = clampTarget(pos, pos + DEMO_STEPS);
    portEXIT_CRITICAL(&gMux);
  } else if (cmd == "enable" || cmd == "disable") {
    portENTER_CRITICAL(&gMux);
    gEnabled = (cmd == "enable");
    portEXIT_CRITICAL(&gMux);
  } else if (cmd == "speed") {
    uint32_t v = server.hasArg("sps") ? (uint32_t)server.arg("sps").toInt() : sps;
    if (v < 50)   v = 50;
    if (v > 4000) v = 4000;
    portENTER_CRITICAL(&gMux);
    gSps = v;
    portEXIT_CRITICAL(&gMux);
  } else if (cmd == "steps") {
    int32_t v = server.hasArg("steps") ? server.arg("steps").toInt() : jog;
    if (v < 10)     v = 10;
    if (v > 100000) v = 100000;
    portENTER_CRITICAL(&gMux);
    gJog = v;
    portEXIT_CRITICAL(&gMux);
  }

  // Re-read after the command so the response already reflects it.
  portENTER_CRITICAL(&gMux);
  pos    = gPos;
  target = gTarget;
  sps    = gSps;
  en     = gEnabled;
  demo   = gDemo;
  jog    = gJog;
  spin   = gSpin;
  portEXIT_CRITICAL(&gMux);

  char buf[256];
  snprintf(buf, sizeof(buf),
           "{\"pos\":%ld,\"target\":%ld,\"moving\":%s,\"sps\":%lu,"
           "\"en\":%s,\"demo\":%s,\"spin\":%d,\"jog\":%ld,\"ip\":\"%s\"}",
           (long)pos, (long)target, gMoving ? "true" : "false",
           (unsigned long)sps, en ? "true" : "false", demo ? "true" : "false",
           (int)spin, (long)jog,
           (WiFi.getMode() == WIFI_AP ? WiFi.softAPIP().toString()
                                      : WiFi.localIP().toString()).c_str());
  sendJson(buf);
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== TargetSweep stepper test ===");
  Serial.printf("STEP=%d DIR=%d EN=%d (ENA left unwired)\n", PIN_STEP, PIN_DIR, PIN_EN);

  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_STEP, LOW);
  digitalWrite(PIN_DIR, LOW);
  digitalWrite(PIN_EN, LOW);       // no-op until ENA is wired, harmless
  digitalWrite(PIN_LED, LOW);

  xTaskCreatePinnedToCore(stepTask, "step", 4096, nullptr, 2, nullptr, 0);

  WiFi.mode(WIFI_AP);
  WiFi.softAP("TargetSweep-Step", "stepper");
  Serial.printf("[wifi] AP \"TargetSweep-Step\" pass \"stepper\" ip=%s\n",
                WiFi.softAPIP().toString().c_str());
  if (MDNS.begin("stepper")) {
    MDNS.addService("http", "tcp", 80);
    Serial.println("[wifi] mDNS: http://stepper.local/");
  }

  server.on("/", []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html; charset=utf-8", PAGE_HTML);
  });
  server.on("/api", handleApi);
  server.on("/favicon.ico", []() { server.send(204); });
  server.onNotFound([]() { server.send(404, "text/plain", "not found"); });
  server.begin();
  Serial.println("[http] port 80 - demo starts in 2 s");

  delay(2000);
  portENTER_CRITICAL(&gMux);
  gDemo   = true;
  gTarget = DEMO_STEPS;
  portEXIT_CRITICAL(&gMux);
}

void loop() {
  server.handleClient();

  static uint32_t last = 0;
  if (millis() - last >= 1000) {
    last = millis();
    portENTER_CRITICAL(&gMux);
    Serial.printf("[step] pos=%ld target=%ld sps=%lu en=%d demo=%d spin=%d moving=%d\n",
                  (long)gPos, (long)gTarget, (unsigned long)gSps,
                  (int)gEnabled, (int)gDemo, (int)gSpin, (int)gMoving);
    portEXIT_CRITICAL(&gMux);
  }

  // Fast blink while moving, slow blink at rest: visible without a serial cable.
  const bool moving = gMoving;
  digitalWrite(PIN_LED, (millis() / (moving ? 80 : 500)) & 1u ? HIGH : LOW);

  delay(1);
}
