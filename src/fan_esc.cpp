#include "fan_esc.h"
#include <math.h>

// Arduino-ESP32 3.x replaced ledcSetup()/ledcAttachPin() with ledcAttach().
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
#define TS_LEDC_V3 1
#else
#define TS_LEDC_V3 0
#endif

void FanEsc::begin(uint8_t pin) {
  _pin = pin;
  _bootMs = millis();
  _lastMs = _bootMs;

#if TS_LEDC_V3
  ledcAttach(_pin, ESC_PWM_HZ, ESC_PWM_BITS);
#else
  _ch = 0;
  ledcSetup(_ch, ESC_PWM_HZ, ESC_PWM_BITS);
  ledcAttachPin(_pin, _ch);
#endif

  writePulse(ESC_OFF_US);
}

void FanEsc::update() {
  const uint32_t now = millis();
  float dt = (now - _lastMs) / 1000.0f;
  if (dt < 0.0f) dt = 0.0f;
  if (dt > 0.5f) dt = 0.5f;
  _lastMs = now;

  if (!_armed) {
    // Hold throttle low for the whole arm window. Anything the application
    // asked for meanwhile is kept in _requested and applied afterwards.
    writePulse(ESC_OFF_US);
    if (now - _bootMs >= ESC_ARM_MS) _armed = true;
    return;
  }

  float target = _requested;
  if (target < 0.0f) target = 0.0f;
  if (target > 100.0f) target = 100.0f;

  const float rate = (target > _applied) ? ESC_SLEW_UP_PCT_S : ESC_SLEW_DOWN_PCT_S;
  const float maxDelta = rate * dt;
  if (target > _applied + maxDelta)      _applied += maxDelta;
  else if (target < _applied - maxDelta) _applied -= maxDelta;
  else                                   _applied = target;

  uint16_t us = ESC_OFF_US;
  if (_applied > 0.5f) {
    us = (uint16_t)lroundf(ESC_MIN_US +
                           (_applied / 100.0f) * (float)(ESC_MAX_US - ESC_MIN_US));
  }
  writePulse(us);
}

void FanEsc::setPercent(float pct) {
  if (pct < 0.0f) pct = 0.0f;
  if (pct > 100.0f) pct = 100.0f;
  _requested = pct;
}

void FanEsc::writePulse(uint16_t us) {
  if (us < ESC_OFF_US) us = ESC_OFF_US;
  if (us > 2500) us = 2500;
  _pulseUs = us;

  const uint32_t maxDuty = (1UL << ESC_PWM_BITS) - 1UL;   // 65535 at 16 bits
  const uint32_t duty = (uint32_t)(((uint64_t)us * maxDuty) / 20000ULL);

#if TS_LEDC_V3
  ledcWrite(_pin, duty);
#else
  ledcWrite(_ch, duty);
#endif
}
