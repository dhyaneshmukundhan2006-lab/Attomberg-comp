#pragma once
// -----------------------------------------------------------------------------
// FanEsc - BLDC fan speed control through a standard RC ESC (50 Hz servo PWM).
//
// Safety behaviour:
//   * the ESC is held at "throttle low" for ESC_ARM_MS after boot;
//   * requests are ignored (but remembered) until the arm window has elapsed;
//   * throttle changes are slew limited in both directions.
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include "config.h"

class FanEsc {
 public:
  void begin(uint8_t pin);
  void update();
  void setPercent(float pct);
  void stop() { setPercent(0.0f); }

  bool  armed() const { return _armed; }
  float requestedPercent() const { return _requested; }
  float appliedPercent() const { return _applied; }
  uint16_t pulseUs() const { return _pulseUs; }

 private:
  void writePulse(uint16_t us);

  uint8_t  _pin = PIN_ESC;
  uint8_t  _ch  = 0;          // LEDC channel (Arduino-ESP32 2.x only)

  bool     _armed = false;
  uint32_t _bootMs = 0;
  uint32_t _lastMs = 0;

  float    _requested = 0.0f;   // percent, 0..100
  float    _applied   = 0.0f;
  uint16_t _pulseUs   = ESC_OFF_US;
};
