#pragma once
// -----------------------------------------------------------------------------
// PanAxis - stepper-driven fan head, open loop with a single home switch.
//
// Step pulses are produced by a fixed-rate esp_timer callback (PAN_TICK_HZ).
// The callback runs a velocity controller that follows a step target using a
// sqrt deceleration law, so every move is trapezoidal without a separate
// acceleration planner. The application layer only says "go to this angle".
//
// Position is counted in microsteps relative to the home switch, which sits at
// PAN_HOME_REF_DEG. Soft limits are enforced both when commanding a move and
// again inside the pulse generator (belt and braces).
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include <esp_timer.h>
#include "config.h"

enum class HomeState : uint8_t {
  NotHomed,
  Seeking,
  Backoff,
  Reapproach,
  Homed,
  Failed
};

class PanAxis {
 public:
  void begin();
  void update();                 // call from the app loop (>= 50 Hz)
  bool home();                   // start a homing cycle, non-blocking
  void abort();                  // emergency stop: zero velocity, hold position

  void moveToAngle(float deg);   // ignored until homed; clamped to limits
  void hold();                   // stay where we are
  void jog(float dps);           // velocity mode, used by homing/calibration

  void setSpeedLimit(float dps);
  void setAccel(float dps2);
  void setStepsPerDeg(float spd);
  void setLimits(float minDeg, float maxDeg);
  void setInvert(bool invert);

  bool  homed() const { return _state == HomeState::Homed; }
  HomeState homeState() const { return _state; }
  const char* homeStateName() const;

  float   angleDeg() const;
  float   targetAngleDeg() const;
  int32_t posSteps() const { return _pos; }
  bool    atTarget(float tolDeg = 1.5f) const;
  bool    switchActive() const { return _swStable; }
  bool    moving() const;

  float limitMinDeg() const { return _minDeg; }
  float limitMaxDeg() const { return _maxDeg; }

 private:
  static void timerThunk(void* arg);
  void tick();
  void emitStep(int8_t logicalDir);
  void applyLimits();
  void setJog(float dps);
  void stopJog();
  void failHome(const char* why);

  // --- shared with the timer callback (aligned 32-bit accesses are atomic) ---
  volatile int32_t _target        = 0;
  volatile int32_t _pos           = 0;
  volatile float   _vel           = 0.0f;   // steps/s, signed
  volatile float   _acc           = 0.0f;   // fractional step accumulator
  volatile float   _vLimit        = 600.0f; // steps/s
  volatile float   _accel         = 12000.0f; // steps/s^2
  volatile float   _jogV          = 0.0f;
  volatile bool    _jogMode       = false;
  volatile bool    _motionEnabled = false;
  volatile bool    _limitsActive  = false;
  volatile int32_t _minSteps      = 0;
  volatile int32_t _maxSteps      = 0;
  volatile bool    _stepHigh      = false;
  volatile bool    _dirLevel      = false;
  volatile bool    _invert        = false;

  // --- application side ---
  float     _stepsPerDeg = STEPS_PER_DEG_DEFAULT;
  float     _speedDps    = DEF_AUTO_DPS;
  float     _accDps2     = 300.0f;
  float     _minDeg = DEF_LIMIT_MIN_DEG;
  float     _maxDeg = DEF_LIMIT_MAX_DEG;

  HomeState _state = HomeState::NotHomed;
  uint32_t  _stateMs = 0;
  int32_t   _posAtHomeStart = 0;
  bool      _swRaw = false;
  bool      _swStable = false;
  uint32_t  _swChangeMs = 0;
  bool      _released = false;
  int32_t   _releasePos = 0;
  int32_t   _backoffSteps = 0;

  esp_timer_handle_t _timer = nullptr;
};
