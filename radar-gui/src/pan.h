#pragma once
// -----------------------------------------------------------------------------
// Pan axis - step/dir driver, one pulse at a time, no acceleration.
//
// The radar is mounted on the head, so bearing error *is* the feedback: turn
// until the target sits near boresight and the error goes away. That only works
// because the sensor pans with the motor - with a fixed sensor this loop would
// just run away.
//
// No homing yet, so there is no absolute zero: _pos counts from boot and a soft
// limit stops either end from walking into the mechanical stop. Once the home
// switch is wired, this is where the real position control goes.
// -----------------------------------------------------------------------------

class PanAxis {
 public:
  void begin(int8_t stepPin, int8_t dirPin, int8_t enPin) {
    _step = stepPin;
    _dir  = dirPin;
    _en   = enPin;

    pinMode(_step, OUTPUT);
    pinMode(_dir, OUTPUT);
    pinMode(_en, OUTPUT);
    digitalWrite(_step, LOW);
    digitalWrite(_dir, LOW);
    digitalWrite(_en, LOW);       // active low; no-op while ENA is unwired

    xTaskCreatePinnedToCore(taskThunk, "pan", 4096, this, 2, nullptr, 0);
  }

  // Continuous run. Called every few tens of ms by the tracker, so the speed
  // follows the error without ever changing direction mid-pulse.
  void spin(int8_t dir, uint32_t sps) {
    if (sps < 5)    sps = 5;      // slow bench speeds are allowed
    if (sps > 3000) sps = 3000;
    _sps  = sps;
    _spin = dir < 0 ? -1 : (dir > 0 ? 1 : 0);
  }

  void stop() { _spin = 0; }

  void setLimit(int32_t steps) { if (steps > 100) _limit = steps; }

  void zero() { if (_spin == 0) _pos = 0; }

  // Boot-time self-test: crawl out to +span, then -span, then back to where it
  // started. With chunk > 0 the move happens in pieces of chunk steps with a
  // pause between them, so the head walks 5 deg at a time instead of swinging.
  // Blocks the caller while it runs; setup() reports the result afterwards.
  //
  // A head that never moves here means the pulses are not reaching the coils: no
  // battery on V+/V-, PUL-/DIR- returned to battery minus instead of ESP32 GND,
  // a loose coil pair, or an ENA wire disabling a box that is enabled with its
  // enable opto open. A head that buzzes without turning is usually the current
  // DIPs set too low, or the coil pairs wired across the two windings.
  bool selfTest(int32_t span, uint32_t sps, int32_t chunk = 0,
                uint16_t pauseMs = 0) {
    if (span < 1) return false;
    if (sps < 50)   sps = 50;
    if (sps > 1500) sps = 1500;
    if (chunk < 0)  chunk = 0;
    _sps = sps;

    const int32_t start   = _pos;
    const int32_t targets[3] = { start + span, start - span, start };
    const uint8_t  chunks = (chunk > 0) ? (uint8_t)((2 * span + chunk - 1) / chunk) : 0;
    bool ok = true;

    for (uint8_t leg = 0; leg < 3 && ok; leg++) {
      const int32_t target = targets[leg];

      // Hard ceiling: a stuck axis must never hold boot hostage. Pauses between
      // chunks are allowed for on top of the travel time.
      uint32_t budget = (uint32_t)((uint64_t)span * 3000ULL / sps) + 2000;
      if (chunks) budget += (uint32_t)chunks * (pauseMs + 100UL);
      const uint32_t t0 = millis();

      while (ok && _pos != target) {
        const int8_t  s    = (target > _pos) ? 1 : -1;
        const int32_t next = _pos + s * chunk;
        const int32_t stop = (chunk > 0 && ((s > 0 && next < target) ||
                                            (s < 0 && next > target)))
                                 ? next : target;
        _spin = s;

        for (;;) {
          const int8_t cur = _spin;
          if (cur == 0) { ok = false; break; }               // soft limit stopped it
          if ((s > 0 && _pos >= stop) || (s < 0 && _pos <= stop)) break;
          if (millis() - t0 > budget) { _spin = 0; ok = false; break; }
          vTaskDelay(pdMS_TO_TICKS(1));
        }
        _spin = 0;
        if (ok && pauseMs && _pos != target) vTaskDelay(pdMS_TO_TICKS(pauseMs));
      }

      _spin = 0;
      if (ok) vTaskDelay(pdMS_TO_TICKS(40));   // settle before reversing
    }

    _spin = 0;
    return ok;
  }

  int32_t  pos() const { return _pos; }
  int8_t   dir() const { return _dirOut; }
  uint32_t sps() const { return _sps; }
  bool     moving() const { return _spin != 0; }

 private:
  static void taskThunk(void* self) { static_cast<PanAxis*>(self)->task(); }

  void task() {
    for (;;) {
      const int8_t s = _spin;

      if (s == 0) {
        _dirOut = 0;
        vTaskDelay(pdMS_TO_TICKS(2));
        continue;
      }

      // Soft limit: without a home switch the only thing keeping the head out
      // of the end stop is this counter.
      if ((s > 0 && _pos >= _limit) || (s < 0 && _pos <= -_limit)) {
        _spin = 0;
        continue;
      }

      _dirOut = s;
      digitalWrite(_dir, s > 0 ? HIGH : LOW);

      digitalWrite(_step, HIGH);
      delayMicroseconds(PULSE_US);
      digitalWrite(_step, LOW);
      _pos += s;

      const uint32_t period = 1000000UL / (_sps ? _sps : 1);
      const uint32_t rest   = (period > PULSE_US) ? period - PULSE_US : 1;

      // Below ~500 steps/s the gap between pulses is milliseconds long, so sleep
      // instead of spinning: a busy-wait that long starves the other core-0
      // tasks (Wi-Fi included).
      if (rest > 2000) {
        vTaskDelay(pdMS_TO_TICKS(rest / 1000));
      } else {
        const uint32_t t0 = micros();
        while (micros() - t0 < rest) { }
      }
    }
  }

  static constexpr uint32_t PULSE_US = 4;

  int8_t _step = -1, _dir = -1, _en = -1;

  volatile int32_t  _pos    = 0;
  volatile int8_t   _spin   = 0;
  volatile int8_t   _dirOut = 0;
  volatile uint32_t _sps    = 600;
  volatile int32_t  _limit  = 20000;   // steps from boot, both directions
};
