#include "target_sweep.h"
#include <math.h>

// ===========================================================================
// Lifecycle
// ===========================================================================
void TargetSweep::begin() {
  _store.begin(_cfg);

  _radar.begin(Serial2, PIN_RADAR_RX, PIN_RADAR_TX, RADAR_BAUD);
  _fan.begin(PIN_ESC);
  _pan.begin();

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);

  applyConfig();
  _fan.setPercent((float)_cfg.fanPercent);

  _lastTick = millis();

  Serial.printf("[app] TargetSweep %s, mode=%s, %.2f steps/deg\n",
                TS_FW_VERSION, modeName(mode()), (double)_cfg.stepsPerDeg);
  Serial.println("[app] homing pan axis...");
  _pan.home();
}

void TargetSweep::update() {
  const uint32_t now = millis();
  if (now - _lastTick < APP_TICK_MS) return;
  _lastTick = now;

  _radar.poll();
  _pan.update();
  _fan.update();

  if (mode() == Mode::Auto) updateAuto(now);
  else                      updateManual(now);

  updateLed(now);
}

void TargetSweep::applyConfig() {
  settingsSanitize(_cfg);

  _pan.setStepsPerDeg(_cfg.stepsPerDeg);
  _pan.setInvert(_cfg.panInvert != 0);
  _pan.setAccel(PAN_ACC_DPS2);
  _pan.setLimits(_cfg.limitMinDeg, _cfg.limitMaxDeg);
  _pan.setSpeedLimit(mode() == Mode::Auto ? _cfg.autoMaxDps : _cfg.sweepSpeedDps);

  _fan.setPercent((float)_cfg.fanPercent);
}

void TargetSweep::restartMode() {
  _manualInit = false;
  _filterInit = false;
  _haveLock   = false;
  _phase      = SweepPhase::Travelling;
  _phaseUntil = 0;
  _cmdDeg     = _pan.angleDeg();
  _track      = TrackInfo();

  _pan.setSpeedLimit(mode() == Mode::Auto ? _cfg.autoMaxDps : _cfg.sweepSpeedDps);
}

// ===========================================================================
// Automatic tracking
// ===========================================================================
void TargetSweep::updateAuto(uint32_t now) {
  RadarFrame f;
  if (_radar.takeFrame(f)) {
    _track.count = f.count;

    const int idx = selectTarget(f);
    if (idx >= 0) {
      const RadarTarget& t = f.targets[idx];

      float x = (float)t.x_mm;
      if (_cfg.radarInvertX) x = -x;
      float raw = atan2f(x, (float)t.y_mm) * 57.2957795f;
      raw += _cfg.radarOffsetDeg;

      // A long gap means the old filtered value belongs to somebody else.
      if (!_filterInit || (now - _lastTargetMs) > 600) {
        _filtDeg = raw;
        _filterInit = true;
      } else {
        _filtDeg += AUTO_FILTER_ALPHA * (raw - _filtDeg);
      }

      _track.valid       = true;
      _track.index       = (uint8_t)idx;
      _track.x_mm        = t.x_mm;
      _track.y_mm        = t.y_mm;
      _track.angleDeg    = raw;
      _track.rangeMm     = f.rangeMm((uint8_t)idx);
      _track.filteredDeg = _filtDeg;
      _lastTargetMs      = now;
    }
  }

  if (_filterInit) {
    _track.ageMs = now - _lastTargetMs;
    _track.valid = _track.ageMs <= AUTO_LOST_MS;
  } else {
    _track.valid = false;
  }

  if (_paused || !_pan.homed()) return;
  if (!_track.valid) {
    // Target lost: hold the last commanded angle (airflow stays where the
    // person was) instead of swinging away.
    return;
  }

  if (fabsf(_filtDeg - _cmdDeg) >= _cfg.autoDeadbandDeg &&
      (now - _lastCmdMs) >= AUTO_MIN_CMD_MS) {
    _pan.moveToAngle(_filtDeg);
    _cmdDeg     = _pan.targetAngleDeg();
    _lastCmdMs  = now;
  }
}

int TargetSweep::selectTarget(const RadarFrame& f) {
  int   nearest     = -1;
  float nearestR    = 1e9f;
  int   centered    = -1;
  float centeredAx  = 1e9f;
  int   locked      = -1;
  float lockedDist  = (float)LOCK_GATE_MM;

  for (uint8_t i = 0; i < LD2450_MAX_TARGETS; i++) {
    const RadarTarget& t = f.targets[i];
    if (!t.valid) continue;

    // People behind the fan or right on top of it are not useful targets.
    if (t.y_mm < (int16_t)RADAR_MIN_FORWARD_MM) continue;

    const float r = f.rangeMm(i);
    if (r > (float)RADAR_MAX_RANGE_MM) continue;

    if (r < nearestR) {
      nearestR = r;
      nearest  = (int)i;
    }

    const float ax = fabsf((float)t.x_mm);
    if (ax < centeredAx) {
      centeredAx = ax;
      centered   = (int)i;
    }

    if (_haveLock) {
      const float dx = (float)t.x_mm - _lockX;
      const float dy = (float)t.y_mm - _lockY;
      const float d  = sqrtf(dx * dx + dy * dy);
      if (d < lockedDist) {
        lockedDist = d;
        locked     = (int)i;
      }
    }
  }

  switch ((TargetPolicy)_cfg.policy) {
    case TargetPolicy::Centered:
      return centered;

    case TargetPolicy::Locked:
      if (locked >= 0) {
        _lockX = (float)f.targets[locked].x_mm;
        _lockY = (float)f.targets[locked].y_mm;
        return locked;
      }
      if (nearest >= 0) {
        _haveLock = true;
        _lockX = (float)f.targets[nearest].x_mm;
        _lockY = (float)f.targets[nearest].y_mm;
      }
      return nearest;

    case TargetPolicy::Nearest:
    default:
      return nearest;
  }
}

// ===========================================================================
// Manual programmable sweep
// ===========================================================================
void TargetSweep::updateManual(uint32_t now) {
  if (_paused || !_pan.homed()) return;

  const Pattern p = (Pattern)_cfg.pattern;

  if (p == Pattern::Fixed) {
    _pan.moveToAngle(_cfg.aimDeg);   // idempotent
    _manualInit = true;
    return;
  }

  if (!_manualInit) {
    startSweep();
    return;
  }

  if (_phase == SweepPhase::Travelling) {
    if (_pan.atTarget(1.5f)) {
      _phase      = SweepPhase::Dwelling;
      _phaseUntil = now + _cfg.dwellMs;
    }
  } else if ((int32_t)(now - _phaseUntil) >= 0) {
    advanceSweep();
    _phase = SweepPhase::Travelling;
  }
}

void TargetSweep::startSweep() {
  _pan.setSpeedLimit(_cfg.sweepSpeedDps);

  if ((Pattern)_cfg.pattern == Pattern::Stepped) {
    _sweepTarget = _cfg.sweepMinDeg;
    _sweepDir    = 1;
  } else {
    _sweepTarget = _cfg.sweepMaxDeg;
    _sweepDir    = -1;
  }

  _pan.moveToAngle(_sweepTarget);
  _phase      = SweepPhase::Travelling;
  _phaseUntil = 0;
  _manualInit = true;
}

void TargetSweep::advanceSweep() {
  const Pattern p = (Pattern)_cfg.pattern;

  if (p == Pattern::Linear) {
    const float mid = 0.5f * (_cfg.sweepMinDeg + _cfg.sweepMaxDeg);
    _sweepTarget = (_sweepTarget >= mid) ? _cfg.sweepMinDeg : _cfg.sweepMaxDeg;
  } else {
    float next = _sweepTarget + (float)_sweepDir * _cfg.stepDeg;
    if (next >= _cfg.sweepMaxDeg) {
      _sweepDir = -1;
      next      = _cfg.sweepMaxDeg;
    } else if (next <= _cfg.sweepMinDeg) {
      _sweepDir = 1;
      next      = _cfg.sweepMinDeg;
    }
    _sweepTarget = constrain(next, _cfg.sweepMinDeg, _cfg.sweepMaxDeg);
  }

  _pan.moveToAngle(_sweepTarget);
}

// ===========================================================================
// Commands
// ===========================================================================
void TargetSweep::setMode(Mode m) {
  if (mode() == m) return;
  _cfg.mode = (uint8_t)m;
  restartMode();
  Serial.printf("[mode] %s\n", modeName(m));
}

void TargetSweep::setFan(uint8_t pct) {
  if (pct > 100) pct = 100;
  _cfg.fanPercent = pct;
  _fan.setPercent((float)pct);
}

void TargetSweep::setPattern(Pattern p) {
  _cfg.pattern = (uint8_t)p;
  _manualInit  = false;
  _phase       = SweepPhase::Travelling;
  Serial.printf("[sweep] pattern=%s\n", patternName(p));
}

void TargetSweep::setSweep(float minDeg, float maxDeg, float dps, uint16_t dwellMs) {
  _cfg.sweepMinDeg   = minDeg;
  _cfg.sweepMaxDeg   = maxDeg;
  _cfg.sweepSpeedDps = dps;
  _cfg.dwellMs       = dwellMs;
  settingsSanitize(_cfg);
  applyConfig();
  _manualInit = false;
  Serial.printf("[sweep] %.1f..%.1f deg, %.1f dps, dwell %u ms\n",
                (double)_cfg.sweepMinDeg, (double)_cfg.sweepMaxDeg,
                (double)_cfg.sweepSpeedDps, (unsigned)_cfg.dwellMs);
}

void TargetSweep::setStepDeg(float deg) {
  _cfg.stepDeg = deg;
  settingsSanitize(_cfg);
  _manualInit = false;
}

void TargetSweep::setAim(float deg) {
  _cfg.aimDeg = deg;
  settingsSanitize(_cfg);
  _paused = false;
  if (homed()) _pan.moveToAngle(_cfg.aimDeg);
}

void TargetSweep::setLimits(float minDeg, float maxDeg) {
  _cfg.limitMinDeg = minDeg;
  _cfg.limitMaxDeg = maxDeg;
  settingsSanitize(_cfg);
  applyConfig();
  _manualInit = false;
  Serial.printf("[pan] limits %.1f..%.1f deg (home reference %.1f)\n",
                (double)_pan.limitMinDeg(), (double)_pan.limitMaxDeg(),
                (double)PAN_HOME_REF_DEG);
}

void TargetSweep::setTargetPolicy(TargetPolicy p) {
  _cfg.policy = (uint8_t)p;
  _haveLock   = false;
  Serial.printf("[auto] target policy=%s\n", policyName(p));
}

void TargetSweep::setDeadband(float deg) {
  _cfg.autoDeadbandDeg = deg;
  settingsSanitize(_cfg);
}

void TargetSweep::setAutoSpeed(float dps) {
  _cfg.autoMaxDps = dps;
  settingsSanitize(_cfg);
  if (mode() == Mode::Auto) _pan.setSpeedLimit(_cfg.autoMaxDps);
}

void TargetSweep::setRadarOffset(float deg) {
  _cfg.radarOffsetDeg = deg;
  settingsSanitize(_cfg);
  _filterInit = false;
}

void TargetSweep::setStepsPerDeg(float spd) {
  _cfg.stepsPerDeg = spd;
  settingsSanitize(_cfg);
  _pan.setStepsPerDeg(_cfg.stepsPerDeg);
  Serial.printf("[pan] steps/deg=%.3f\n", (double)_cfg.stepsPerDeg);
}

void TargetSweep::setPanInvert(bool invert) {
  _cfg.panInvert = invert ? 1 : 0;
  _pan.setInvert(invert);
}

void TargetSweep::setRadarInvertX(bool invert) {
  _cfg.radarInvertX = invert ? 1 : 0;
  _filterInit = false;
}

bool TargetSweep::home() {
  _paused = false;
  return _pan.home();
}

void TargetSweep::estop() {
  _paused = true;
  _pan.abort();
  _fan.stop();
  _track.valid = false;
  Serial.println("[safety] stopped: pan held, fan off (send 'resume' to continue)");
}

void TargetSweep::resume() {
  _paused     = false;
  _manualInit = false;
  _filterInit = false;
  _pan.setSpeedLimit(mode() == Mode::Auto ? _cfg.autoMaxDps : _cfg.sweepSpeedDps);
  Serial.println("[app] resumed");
}

void TargetSweep::saveSettings() {
  settingsSanitize(_cfg);
  const bool ok = _store.save(_cfg);
  Serial.printf("[cfg] save %s\n", ok ? "ok" : "FAILED");
}

void TargetSweep::factoryDefaults() {
  _store.reset(_cfg);
  applyConfig();
  restartMode();
  Serial.println("[cfg] defaults restored (not saved yet)");
}

// ===========================================================================
// Status / telemetry
// ===========================================================================
void TargetSweep::updateLed(uint32_t now) {
  bool on;

  if (!_pan.homed()) {
    const bool homing = _pan.homeState() == HomeState::Seeking ||
                        _pan.homeState() == HomeState::Backoff ||
                        _pan.homeState() == HomeState::Reapproach;
    const uint32_t half = homing ? 100 : 50;   // 5 Hz while homing, faster on fault
    on = ((now / half) & 1u) == 0;
  } else if (_paused) {
    on = true;
  } else if (mode() == Mode::Auto) {
    on = (now % 1000) < 100;                   // 1 Hz heartbeat
  } else {
    on = true;
  }

  digitalWrite(PIN_LED, on ? HIGH : LOW);
}

void TargetSweep::printStatus(Print& out) const {
  out.printf("TargetSweep %s\n", TS_FW_VERSION);
  out.printf("  mode    : %s%s\n", modeName(mode()), _paused ? " (PAUSED)" : "");
  out.printf("  pan     : %s, %.1f deg -> %.1f deg, limits %.1f..%.1f\n",
             _pan.homeStateName(), (double)_pan.angleDeg(),
             (double)_pan.targetAngleDeg(),
             (double)_pan.limitMinDeg(), (double)_pan.limitMaxDeg());
  out.printf("  fan     : %u%% request, %.0f%% applied, %s\n",
             (unsigned)_cfg.fanPercent, (double)_fan.appliedPercent(),
             _fan.armed() ? "armed" : "arming");
  out.printf("  radar   : %u target(s) in frame, %lu ms old, ok=%lu bad=%lu\n",
             (unsigned)_track.count, (unsigned long)_radar.lastFrameAgeMs(),
             (unsigned long)_radar.framesOk(), (unsigned long)_radar.framesBad());

  if (_track.valid) {
    out.printf("  target  : slot %u  x=%d mm  y=%d mm  r=%.0f mm  a=%.1f deg (filtered %.1f)\n",
               (unsigned)_track.index, (int)_track.x_mm, (int)_track.y_mm,
               (double)_track.rangeMm, (double)_track.angleDeg,
               (double)_track.filteredDeg);
  } else {
    out.printf("  target  : none\n");
  }

  out.printf("  auto    : policy=%s, deadband=%.1f deg, max=%.1f dps, radar offset=%.1f deg\n",
             policyName((TargetPolicy)_cfg.policy), (double)_cfg.autoDeadbandDeg,
             (double)_cfg.autoMaxDps, (double)_cfg.radarOffsetDeg);
  out.printf("  sweep   : pattern=%s, %.1f..%.1f deg, %.1f dps, dwell %u ms, step %.1f deg, aim %.1f deg\n",
             patternName((Pattern)_cfg.pattern),
             (double)_cfg.sweepMinDeg, (double)_cfg.sweepMaxDeg,
             (double)_cfg.sweepSpeedDps, (unsigned)_cfg.dwellMs,
             (double)_cfg.stepDeg, (double)_cfg.aimDeg);
  out.printf("  cal     : %.3f steps/deg, pan invert=%u, radar invertX=%u\n",
             (double)_cfg.stepsPerDeg, (unsigned)_cfg.panInvert,
             (unsigned)_cfg.radarInvertX);
}

void TargetSweep::printTelemetry(Print& out) const {
  char tgt[96];
  if (_track.valid) {
    snprintf(tgt, sizeof(tgt),
             "{\"ok\":true,\"slot\":%u,\"x\":%d,\"y\":%d,\"a\":%.1f,\"r\":%.0f}",
             (unsigned)_track.index, (int)_track.x_mm, (int)_track.y_mm,
             (double)_track.angleDeg, (double)_track.rangeMm);
  } else {
    snprintf(tgt, sizeof(tgt), "{\"ok\":false}");
  }

  out.printf(
      "{\"ms\":%lu,\"mode\":\"%s\",\"paused\":%s,\"homed\":%s,\"pattern\":\"%s\","
      "\"angle\":%.2f,\"target\":%.2f,\"fan\":%u,\"applied\":%.0f,\"armed\":%s,"
      "\"radarAge\":%lu,\"targets\":%u,\"tgt\":%s,\"limits\":[%.1f,%.1f]}\n",
      (unsigned long)millis(), modeName(mode()),
      _paused ? "true" : "false", _pan.homed() ? "true" : "false",
      patternName((Pattern)_cfg.pattern),
      (double)_pan.angleDeg(), (double)_pan.targetAngleDeg(),
      (unsigned)_cfg.fanPercent, (double)_fan.appliedPercent(),
      _fan.armed() ? "true" : "false",
      (unsigned long)_radar.lastFrameAgeMs(), (unsigned)_track.count, tgt,
      (double)_pan.limitMinDeg(), (double)_pan.limitMaxDeg());
}
