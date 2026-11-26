#pragma once
// -----------------------------------------------------------------------------
// TargetSweep - application layer: mode selection, target selection, sweep
// sequencing, LED status and the query/telemetry surface used by the console.
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include "config.h"
#include "settings.h"
#include "ld2450.h"
#include "pan_axis.h"
#include "fan_esc.h"

struct TrackInfo {
  bool     valid       = false;
  uint8_t  count       = 0;      // targets in the last frame
  uint8_t  index       = 0;      // slot of the selected target
  int16_t  x_mm        = 0;
  int16_t  y_mm        = 0;
  float    angleDeg    = 0.0f;   // raw, includes radar mounting offset
  float    rangeMm     = 0.0f;
  float    filteredDeg = 0.0f;
  uint32_t ageMs       = 0;
};

class TargetSweep {
 public:
  void begin();
  void update();
  void pollRadar() { _radar.poll(); }

  // ---- commands ----
  void setMode(Mode m);
  void setFan(uint8_t pct);
  void setPattern(Pattern p);
  void setSweep(float minDeg, float maxDeg, float dps, uint16_t dwellMs);
  void setStepDeg(float deg);
  void setAim(float deg);
  void setLimits(float minDeg, float maxDeg);
  void setTargetPolicy(TargetPolicy p);
  void setDeadband(float deg);
  void setAutoSpeed(float dps);
  void setRadarOffset(float deg);
  void setStepsPerDeg(float spd);
  void setPanInvert(bool invert);
  void setRadarInvertX(bool invert);
  bool home();
  void estop();
  void resume();

  void saveSettings();
  void factoryDefaults();

  // ---- state ----
  const Settings& cfg() const { return _cfg; }
  const TrackInfo& track() const { return _track; }
  const PanAxis& pan() const { return _pan; }
  const FanEsc& fan() const { return _fan; }
  const Ld2450& radar() const { return _radar; }

  Mode mode() const { return (Mode)_cfg.mode; }
  bool paused() const { return _paused; }
  bool homed() const { return _pan.homed(); }
  float angleDeg() const { return _pan.angleDeg(); }

  void printStatus(Print& out) const;
  void printTelemetry(Print& out) const;

 private:
  enum class SweepPhase : uint8_t { Travelling, Dwelling };

  void updateAuto(uint32_t now);
  void updateManual(uint32_t now);
  void updateLed(uint32_t now);

  int  selectTarget(const RadarFrame& f);
  void startSweep();
  void advanceSweep();
  void applyConfig();
  void restartMode();

  Ld2450       _radar;
  PanAxis      _pan;
  FanEsc       _fan;
  SettingsStore _store;
  Settings     _cfg;

  TrackInfo _track;
  uint32_t  _lastTick = 0;

  bool      _paused = false;

  // automatic tracking
  bool      _filterInit  = false;
  float     _filtDeg     = 0.0f;
  float     _cmdDeg      = 0.0f;
  uint32_t  _lastTargetMs = 0;
  uint32_t  _lastCmdMs    = 0;
  bool      _haveLock     = false;
  float     _lockX        = 0.0f;
  float     _lockY        = 0.0f;

  // manual sweep
  bool       _manualInit = false;
  SweepPhase _phase = SweepPhase::Travelling;
  uint32_t   _phaseUntil = 0;
  float      _sweepTarget = 0.0f;
  int8_t     _sweepDir = 1;
};
