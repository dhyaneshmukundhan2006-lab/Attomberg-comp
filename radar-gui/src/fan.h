#pragma once
// -----------------------------------------------------------------------------
// Fan - BLDC motor through an ESC (electronic speed controller)
//
// An ESC takes the same signal as a servo: a 50 Hz pulse train where 1000 us
// means "stop" and 2000 us means "full throttle". It is generated with the
// ESP32's LEDC peripheral, so nothing blocks and no library is needed.
//
// Two things here that a bare analogWrite() does not do:
//
//   * ARM. A freshly powered ESC refuses to spin until it has seen the minimum
//     pulse for a few seconds. begin() holds 1000 us for ARM_MS and every
//     throttle command is ignored until then, so the fan cannot kick on boot.
//
//   * RAMP. Jumping straight from 1000 to 1250 us makes a light fan lurch and
//     can stall a small ESC, so the duty walks toward the target instead:
//     slowly up, a bit faster down. That is also what makes "slow" usable.
//
// Slow running is the whole point of the percent scale: 10-30 % is a gentle
// indoor-fan speed, 100 % is the motor's maximum. Percent is not RPM - no
// tachometer is read - but it is repeatable between boots.
// -----------------------------------------------------------------------------

#include <Arduino.h>

class FanEsc {
 public:
  static constexpr uint32_t ARM_MS = 3000;   // min pulse held before commands count

  void begin(int8_t pin, uint8_t channel = 0) {
    _pin = pin;
    _ch  = channel;

    ledcSetup(_ch, 50, 16);            // 50 Hz, 16-bit duty
    ledcAttachPin(_pin, _ch);
    writeUs(MIN_US);                   // arm from the very first millisecond

    _start     = millis();
    _lastSlew  = _start;
    _pct       = 0.0f;
    _target    = 0.0f;
    _us        = MIN_US;
  }

  bool armed() const { return (millis() - _start) >= ARM_MS; }

  // Ask for a new speed. 0 stops; 1-100 is throttle. Values between 1 and
  // MIN_RUN_PCT are lifted to MIN_RUN_PCT: below that most ESCs only stutter.
  void setPercent(uint8_t pct) {
    if (pct > 100) pct = 100;
    if (pct > 0 && pct < MIN_RUN_PCT) pct = MIN_RUN_PCT;
    _target = (float)pct;
    if (!armed()) return;              // still arming: hold the pulse at idle
  }

  void off() { _target = 0.0f; }

  // Call often (every loop). Does nothing until TICK_MS has passed.
  void update() {
    const uint32_t now = millis();
    const uint32_t dt  = now - _lastSlew;
    if (dt < TICK_MS) return;
    _lastSlew = now;

    const float step = (float)dt * ((_target > _pct) ? UP_PCT_PER_MS : DOWN_PCT_PER_MS);
    if (_pct < _target)      _pct = fminf(_target, _pct + step);
    else if (_pct > _target) _pct = fmaxf(_target, _pct - step);

    writeUs(usForPercent(_pct));
  }

  bool    on() const      { return _target > 0.0f; }
  uint8_t target() const  { return (uint8_t)(_target + 0.5f); }
  uint8_t percent() const { return (uint8_t)(_pct + 0.5f); }
  uint16_t us() const     { return _us; }

  // Percent -> pulse width. Linear over the ESC's 1000..2000 us band.
  static uint16_t usForPercent(float pct) {
    if (pct < 0.0f)   pct = 0.0f;
    if (pct > 100.0f) pct = 100.0f;
    return (uint16_t)(MIN_US + (MAX_US - MIN_US) * (pct / 100.0f));
  }

 private:
  void writeUs(uint16_t us) {
    // 50 Hz = 20 ms period, 16-bit duty counter.
    const uint32_t duty = ((uint32_t)us * 65535UL) / 20000UL;
    ledcWrite(_ch, duty);
    _us = us;
  }

  static constexpr uint16_t MIN_US = 1000;   // ESC idle / armed
  static constexpr uint16_t MAX_US = 2000;   // ESC full throttle
  static constexpr uint8_t  MIN_RUN_PCT = 5; // lowest throttle that actually spins
  static constexpr uint32_t TICK_MS = 25;
  // 40 %/s up is a gentle start (~2.5 s from stop to full), 120 %/s down so
  // "stop" lands quickly without slamming the motor.
  static constexpr float UP_PCT_PER_MS   = 0.04f;
  static constexpr float DOWN_PCT_PER_MS = 0.12f;

  int8_t   _pin = -1;
  uint8_t  _ch  = 0;
  uint32_t _start = 0;
  uint32_t _lastSlew = 0;
  float    _pct = 0.0f;
  float    _target = 0.0f;
  uint16_t _us = MIN_US;
};
