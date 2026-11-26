#pragma once
// -----------------------------------------------------------------------------
// Sweep - oscillation state machine for the pan axis.
//
// Owns the "sweep back and forth through an arc" behaviour. It does NOT own
// the pulse loop: it only decides a direction and a steps/s and hands them to
// PanAxis via spin()/stop(). The 20 Hz control tick in main.cpp calls update().
//
// Zones are slow segments inside the sweep range. Speed inside a zone is
// sweepSpeed * zonePct / 100; outside it is sweepSpeed.
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include "pan.h"

struct SweepZone {
  float a;      // left edge, degrees
  float b;      // right edge, degrees
  uint8_t pct;  // speed multiplier, 10..100
};

class Sweep {
 public:
  static constexpr uint8_t MAX_ZONES = 2;

  void begin(PanAxis* pan, int32_t limitSteps, float stepsPerDeg) {
    _pan = pan;
    _limitSteps = limitSteps;
    _spd = (stepsPerDeg > 0.0f) ? stepsPerDeg : 17.78f;
    _enabled = true;
    _paused = false;
    _active = false;
    // Home is 0 deg, so the boot arc is centred on it: the head rocks +/-15 deg
    // around home instead of running away to one side first.
    _leftDeg = -15.0f;
    _rightDeg = 15.0f;
    _speed = 35;         // slow bench sweep: 35 steps/s ~ 2 deg/s
    _zoneCount = 0;
    _dir = 1;
    _state = 0;          // 0 = moving, 1 = end pause
    _pauseStart = 0;
    _lastPosSteps = 0;
  }

  // ---- configuration -------------------------------------------------------
  void setRange(float l, float r) {
    if (l < -75.0f) l = -75.0f;
    if (l > 75.0f)  l = 75.0f;
    if (r < -75.0f) r = -75.0f;
    if (r > 75.0f)  r = 75.0f;
    if (r < l) { float t = l; l = r; r = t; }
    if (r - l < 15.0f) {
      r = l + 15.0f;
      if (r > 75.0f) { r = 75.0f; l = r - 15.0f; }
    }
    _leftDeg = l;
    _rightDeg = r;
    // drop zones that no longer fit
    uint8_t n = 0;
    SweepZone tmp[MAX_ZONES];
    for (uint8_t i = 0; i < _zoneCount; i++) {
      float a = _zones[i].a, b = _zones[i].b;
      if (a < _leftDeg) a = _leftDeg;
      if (b > _rightDeg) b = _rightDeg;
      if (b - a < 5.0f) continue;
      tmp[n].a = a; tmp[n].b = b; tmp[n].pct = _zones[i].pct; n++;
    }
    _zoneCount = n;
    for (uint8_t i = 0; i < n; i++) _zones[i] = tmp[i];
  }

  void setZones(const SweepZone* z, uint8_t count) {
    if (count > MAX_ZONES) count = MAX_ZONES;
    // collect
    SweepZone tmp[MAX_ZONES];
    uint8_t n = 0;
    for (uint8_t i = 0; i < count; i++) {
      float a = z[i].a, b = z[i].b;
      uint8_t p = z[i].pct;
      if (p < 10) p = 10;
      if (p > 100) p = 100;
      if (a > b) { float t = a; a = b; b = t; }
      if (a < _leftDeg) a = _leftDeg;
      if (b > _rightDeg) b = _rightDeg;
      if (b - a < 5.0f) continue;
      tmp[n].a = a; tmp[n].b = b; tmp[n].pct = p; n++;
    }
    // sort by a
    for (uint8_t i = 1; i < n; i++) {
      SweepZone key = tmp[i];
      int8_t j = (int8_t)i - 1;
      while (j >= 0 && tmp[j].a > key.a) { tmp[j + 1] = tmp[j]; j--; }
      tmp[j + 1] = key;
    }
    // de-overlap
    uint8_t m = 0;
    for (uint8_t i = 0; i < n; i++) {
      if (m > 0 && tmp[i].a < tmp[m - 1].b) {
        tmp[i].a = tmp[m - 1].b;
        if (tmp[i].b - tmp[i].a < 5.0f) continue;
      }
      tmp[m++] = tmp[i];
    }
    _zoneCount = m;
    for (uint8_t i = 0; i < m; i++) _zones[i] = tmp[i];
  }

  void setSpeed(uint32_t sps) {
    if (sps < 20)   sps = 20;
    if (sps > 1200) sps = 1200;
    _speed = sps;
  }

  void setEnabled(bool on) {
    _enabled = on;
    if (!on) {
      _paused = true;
      if (_active && _pan) { _pan->stop(); _active = false; }
    } else {
      _paused = false;
      _state = 0;
      // re-arm direction toward the farther limit using last known position
      float posDeg = (float)_lastPosSteps / _spd;
      float dL = posDeg - _leftDeg;
      float dR = _rightDeg - posDeg;
      _dir = (dR >= dL) ? 1 : -1;
    }
  }

  void pause() {
    _paused = true;
    if (_active && _pan) { _pan->stop(); _active = false; }
  }

  void resume(int32_t posSteps) {
    if (!_enabled) return;
    if (!_paused) return;   // already running: do not re-arm mid-sweep
    _paused = false;
    _state = 0;
    _active = false;
    float posDeg = (float)posSteps / _spd;
    float dL = posDeg - _leftDeg;
    float dR = _rightDeg - posDeg;
    _dir = (dR >= dL) ? 1 : -1;
  }

  // Called from the 20 Hz control tick.
  void update(int32_t posSteps) {
    _lastPosSteps = posSteps;
    if (!_enabled || _paused) {
      if (_active && _pan) { _pan->stop(); _active = false; }
      return;
    }
    const uint32_t now = millis();
    float posDeg = (float)posSteps / _spd;

    if (_state == 1) {  // end pause
      if (now - _pauseStart < 250) {
        if (_active && _pan) { _pan->stop(); _active = false; }
        return;
      }
      _dir = -_dir;
      _state = 0;
    }

    // reached a limit?
    bool reached = false;
    if (_dir > 0 && posDeg >= _rightDeg - 0.5f) reached = true;
    if (_dir < 0 && posDeg <= _leftDeg + 0.5f) reached = true;

    if (reached) {
      _state = 1;
      _pauseStart = now;
      if (_active && _pan) { _pan->stop(); _active = false; }
      return;
    }

    // speed selection
    uint32_t sps = _speed;
    for (uint8_t i = 0; i < _zoneCount; i++) {
      if (posDeg >= _zones[i].a && posDeg <= _zones[i].b) {
        uint32_t z = (uint32_t)((float)_speed * (float)_zones[i].pct / 100.0f);
        if (z < 5) z = 5;
        sps = z;
        break;
      }
    }
    if (sps < 5) sps = 5;
    if (sps > 3000) sps = 3000;

    if (_pan) {
      _pan->spin((int8_t)_dir, sps);
      _active = true;
    }
  }

  // ---- getters ------------------------------------------------------------
  bool enabled() const { return _enabled; }
  bool paused() const { return _paused; }
  bool active() const { return _active; }
  float left() const { return _leftDeg; }
  float right() const { return _rightDeg; }
  uint32_t speed() const { return _speed; }
  uint8_t zoneCount() const { return _zoneCount; }
  const SweepZone* zones() const { return _zones; }

 private:
  PanAxis* _pan = nullptr;
  int32_t _limitSteps = 0;
  float _spd = 17.78f;

  bool _enabled = true;
  bool _paused = false;
  bool _active = false;

  float _leftDeg = -15.0f;
  float _rightDeg = 15.0f;
  uint32_t _speed = 35;

  SweepZone _zones[MAX_ZONES];
  uint8_t _zoneCount = 0;

  int8_t _dir = 1;
  uint8_t _state = 0;     // 0 moving, 1 end-pause
  uint32_t _pauseStart = 0;
  int32_t _lastPosSteps = 0;
};
