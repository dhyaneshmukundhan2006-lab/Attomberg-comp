#include "pan_axis.h"
#include <math.h>
#include <driver/gpio.h>

namespace {

inline bool readHomeRaw() {
#if HOME_ACTIVE_LOW
  return digitalRead(PIN_HOME) == LOW;
#else
  return digitalRead(PIN_HOME) == HIGH;
#endif
}

inline int32_t iabs32(int32_t v) { return v < 0 ? -v : v; }

}  // namespace

void PanAxis::begin() {
  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_HOME, INPUT_PULLUP);
  gpio_set_level((gpio_num_t)PIN_STEP, 0);
  gpio_set_level((gpio_num_t)PIN_DIR, 0);
  gpio_set_level((gpio_num_t)PIN_EN, 0);   // active low: driver enabled (holding torque)

  _dirLevel = false;

  esp_timer_create_args_t args = {};
  args.callback        = &PanAxis::timerThunk;
  args.arg             = this;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name            = "pan_step";
  esp_timer_create(&args, &_timer);
  esp_timer_start_periodic(_timer, 1000000ULL / PAN_TICK_HZ);

  setSpeedLimit(_speedDps);
  setAccel(_accDps2);
}

void PanAxis::timerThunk(void* arg) {
  static_cast<PanAxis*>(arg)->tick();
}

// ---------------------------------------------------------------------------
// Pulse generator. Runs every 1/PAN_TICK_HZ seconds from the esp_timer task.
// ---------------------------------------------------------------------------
void PanAxis::tick() {
  // Previous pulse has been high for one full tick; always end it first so the
  // driver sees a clean rising edge even at maximum step rate.
  if (_stepHigh) {
    gpio_set_level((gpio_num_t)PIN_STEP, 0);
    _stepHigh = false;
  }

  if (!_motionEnabled) {
    _vel = 0.0f;
    _acc = 0.0f;
    return;
  }

  const float dt = 1.0f / (float)PAN_TICK_HZ;
  float vdes;

  if (_jogMode) {
    vdes = _jogV;
  } else {
    const int32_t err = _target - _pos;
    // One step of deadband avoids asymptotic creeping at the end of a move
    // (1 step is < 0.1 deg with default mechanics).
    if (err >= -1 && err <= 1) {
      _vel = 0.0f;
      _acc = 0.0f;
      return;
    }
    const float d = fabsf((float)err);
    float vlim = sqrtf(2.0f * _accel * d);   // decelerate to arrive on target
    if (vlim > _vLimit) vlim = _vLimit;
    vdes = (err > 0) ? vlim : -vlim;
  }

  // Acceleration-limited approach to the desired velocity.
  const float dv = _accel * dt;
  if (vdes > _vel + dv)      _vel += dv;
  else if (vdes < _vel - dv) _vel -= dv;
  else                       _vel = vdes;

  if (fabsf(_vel) < 1.0f) {
    _acc = 0.0f;
    return;
  }

  _acc += fabsf(_vel) * dt;
  if (_acc < 1.0f) return;
  _acc -= 1.0f;

  const int8_t dir = (_vel > 0.0f) ? 1 : -1;

  if (_limitsActive) {
    const int32_t next = _pos + dir;
    if (next < _minSteps || next > _maxSteps) {
      _vel = 0.0f;
      _acc = 0.0f;
      _target = _pos;
      return;
    }
  }

  emitStep(dir);
}

void PanAxis::emitStep(int8_t dir) {
  bool level = (dir > 0);
  if (_invert) level = !level;

  if (level != _dirLevel) {
    gpio_set_level((gpio_num_t)PIN_DIR, level);
    _dirLevel = level;
    delayMicroseconds(3);   // DIR setup time before the rising edge
  }

  gpio_set_level((gpio_num_t)PIN_STEP, 1);
  _pos += dir;
  _stepHigh = true;
}

// ---------------------------------------------------------------------------
// Application-side state machine (homing, debounce).
// ---------------------------------------------------------------------------
void PanAxis::update() {
  const uint32_t now = millis();

  const bool raw = readHomeRaw();
  if (raw != _swRaw) {
    _swRaw = raw;
    _swChangeMs = now;
  }
  if ((now - _swChangeMs) >= HOME_DEBOUNCE_MS) {
    _swStable = raw;
  }

  switch (_state) {
    case HomeState::NotHomed:
    case HomeState::Homed:
    case HomeState::Failed:
      break;

    case HomeState::Seeking: {
      if (_swStable) {
        stopJog();
        _released = false;
        _state = HomeState::Backoff;
        _stateMs = now;
      } else if ((now - _stateMs) > HOME_TIMEOUT_MS) {
        failHome("seek timeout");
      } else if (iabs32(_pos - _posAtHomeStart) >
                 (int32_t)(HOME_MAX_TRAVEL_DEG * _stepsPerDeg)) {
        failHome("travel limit (switch open?)");
      } else {
        setJog(HOME_SEEK_DIR * HOME_SEEK_DPS);
      }
      break;
    }

    case HomeState::Backoff: {
      if (!_released) {
        setJog(-HOME_SEEK_DIR * HOME_SEEK_DPS);
        if (!_swStable) {
          _released = true;
          _releasePos = _pos;
          _backoffSteps = (int32_t)lroundf(HOME_BACKOFF_DEG * _stepsPerDeg);
        }
      } else {
        setJog(-HOME_SEEK_DIR * HOME_SLOW_DPS);
        if (iabs32(_pos - _releasePos) >= _backoffSteps) {
          stopJog();
          _state = HomeState::Reapproach;
          _stateMs = now;
        }
      }
      if ((now - _stateMs) > HOME_TIMEOUT_MS) failHome("backoff timeout");
      break;
    }

    case HomeState::Reapproach: {
      if (_swStable) {
        stopJog();
        _jogMode = false;
        _jogV = 0.0f;
        _vel = 0.0f;
        _acc = 0.0f;
        _pos = 0;            // this is the reference point
        _target = 0;
        _limitsActive = true;
        applyLimits();
        _state = HomeState::Homed;
        Serial.printf("[pan] homed at %.1f deg (%d steps/deg)\n",
                      PAN_HOME_REF_DEG, (int)lroundf(_stepsPerDeg));
      } else if ((now - _stateMs) > HOME_TIMEOUT_MS) {
        failHome("reapproach timeout");
      } else {
        setJog(HOME_SEEK_DIR * HOME_SLOW_DPS);
      }
      break;
    }
  }
}

bool PanAxis::home() {
  switch (_state) {
    case HomeState::Seeking:
    case HomeState::Backoff:
    case HomeState::Reapproach:
      return false;   // already homing
    default:
      break;
  }

  _state          = HomeState::Seeking;
  _stateMs        = millis();
  _posAtHomeStart = _pos;
  _jogMode        = true;
  _jogV           = 0.0f;
  _vel            = 0.0f;
  _acc            = 0.0f;
  _target         = _pos;
  _limitsActive   = false;
  _motionEnabled  = true;
  _released       = false;
  return true;
}

void PanAxis::failHome(const char* why) {
  stopJog();
  _jogMode       = false;
  _vel           = 0.0f;
  _acc           = 0.0f;
  _target        = _pos;
  _motionEnabled = false;
  _limitsActive  = false;
  _state         = HomeState::Failed;
  Serial.printf("[pan] homing failed: %s\n", why);
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------
void PanAxis::moveToAngle(float deg) {
  if (_state != HomeState::Homed) return;

  if (deg < _minDeg) deg = _minDeg;
  if (deg > _maxDeg) deg = _maxDeg;

  int32_t s = (int32_t)lroundf((deg - PAN_HOME_REF_DEG) * _stepsPerDeg);
  if (s < _minSteps) s = _minSteps;
  if (s > _maxSteps) s = _maxSteps;

  _target = s;
}

void PanAxis::hold() {
  _target = _pos;
  _jogMode = false;
  _jogV = 0.0f;
}

void PanAxis::jog(float dps) {
  if (!_motionEnabled) return;
  setJog(dps);
}

void PanAxis::abort() {
  _jogV = 0.0f;
  _jogMode = false;
  _vel = 0.0f;
  _acc = 0.0f;
  _target = _pos;
}

void PanAxis::setJog(float dps) {
  _jogMode = true;
  _jogV = dps * _stepsPerDeg;
  if (_jogV > _vLimit) _jogV = _vLimit;
  if (_jogV < -_vLimit) _jogV = -_vLimit;
}

void PanAxis::stopJog() {
  _jogV = 0.0f;
}

void PanAxis::setSpeedLimit(float dps) {
  _speedDps = constrain(dps, 0.5f, PAN_MAX_DPS);
  float steps = _speedDps * _stepsPerDeg;
  if (steps > PAN_MAX_STEP_HZ) steps = PAN_MAX_STEP_HZ;
  _vLimit = steps;
}

void PanAxis::setAccel(float dps2) {
  _accDps2 = constrain(dps2, 5.0f, PAN_MAX_ACC_DPS2);
  _accel = _accDps2 * _stepsPerDeg;
}

void PanAxis::setStepsPerDeg(float spd) {
  _stepsPerDeg = constrain(spd, 0.5f, 200.0f);
  setSpeedLimit(_speedDps);
  setAccel(_accDps2);
  applyLimits();
}

void PanAxis::setLimits(float minDeg, float maxDeg) {
  _minDeg = minDeg;
  _maxDeg = maxDeg;
  applyLimits();
}

void PanAxis::setInvert(bool invert) {
  _invert = invert;
}

void PanAxis::applyLimits() {
  if (_minDeg < PAN_HOME_REF_DEG) _minDeg = PAN_HOME_REF_DEG;
  if (_minDeg > 170.0f) _minDeg = 170.0f;
  if (_maxDeg < _minDeg + 2.0f) _maxDeg = _minDeg + 2.0f;
  if (_maxDeg > 175.0f) _maxDeg = 175.0f;

  int32_t lo = (int32_t)lroundf((_minDeg - PAN_HOME_REF_DEG) * _stepsPerDeg);
  int32_t hi = (int32_t)lroundf((_maxDeg - PAN_HOME_REF_DEG) * _stepsPerDeg);
  if (lo < 0) lo = 0;
  if (hi <= lo) hi = lo + 1;

  _minSteps = lo;
  _maxSteps = hi;

  if (_target < _minSteps) _target = _minSteps;
  if (_target > _maxSteps) _target = _maxSteps;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------
float PanAxis::angleDeg() const {
  return PAN_HOME_REF_DEG + (float)_pos / _stepsPerDeg;
}

float PanAxis::targetAngleDeg() const {
  return PAN_HOME_REF_DEG + (float)_target / _stepsPerDeg;
}

bool PanAxis::atTarget(float tolDeg) const {
  const int32_t tol = (int32_t)lroundf(tolDeg * _stepsPerDeg) + 1;
  return iabs32(_target - _pos) <= tol && fabsf(_vel) < 40.0f;
}

bool PanAxis::moving() const {
  return iabs32(_target - _pos) > 1 || fabsf(_vel) > 5.0f;
}

const char* PanAxis::homeStateName() const {
  switch (_state) {
    case HomeState::NotHomed:   return "not-homed";
    case HomeState::Seeking:    return "seeking";
    case HomeState::Backoff:    return "backoff";
    case HomeState::Reapproach: return "reapproach";
    case HomeState::Homed:      return "homed";
    case HomeState::Failed:     return "failed";
  }
  return "?";
}
