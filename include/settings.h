#pragma once
// -----------------------------------------------------------------------------
// TargetSweep - persisted user settings (NVS via Preferences)
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include <Preferences.h>
#include "config.h"

enum class Mode : uint8_t { Auto = 0, Manual = 1 };
enum class Pattern : uint8_t { Linear = 0, Stepped = 1, Fixed = 2 };
enum class TargetPolicy : uint8_t { Nearest = 0, Centered = 1, Locked = 2 };

struct Settings {
  uint16_t version   = TS_CFG_VERSION;

  uint8_t  mode       = (uint8_t)Mode::Auto;
  uint8_t  pattern    = (uint8_t)Pattern::Linear;
  uint8_t  policy     = (uint8_t)TargetPolicy::Nearest;
  uint8_t  fanPercent = DEF_FAN_PERCENT;

  // Hard angular limits of the mechanism (soft limits enforced in firmware).
  float limitMinDeg = DEF_LIMIT_MIN_DEG;
  float limitMaxDeg = DEF_LIMIT_MAX_DEG;

  // Manual programmable sweep.
  float    sweepMinDeg   = DEF_SWEEP_MIN_DEG;
  float    sweepMaxDeg   = DEF_SWEEP_MAX_DEG;
  float    sweepSpeedDps = DEF_SWEEP_DPS;
  uint16_t dwellMs       = DEF_DWELL_MS;
  float    stepDeg       = DEF_STEP_DEG;   // used by Pattern::Stepped
  float    aimDeg        = 0.0f;           // used by Pattern::Fixed

  // Automatic tracking.
  float autoMaxDps      = DEF_AUTO_DPS;
  float autoDeadbandDeg = DEF_DEADBAND_DEG;
  float radarOffsetDeg  = 0.0f;   // mechanical mounting offset of the radar

  // Calibration / wiring.
  float   stepsPerDeg = STEPS_PER_DEG_DEFAULT;
  uint8_t panInvert   = 0;   // flip DIR level if the mechanism is mirrored
  uint8_t radarInvertX = 0;  // flip radar x axis if mounted backwards
};

// Force every field into a legal, self-consistent range.
void settingsSanitize(Settings& s);

const char* modeName(Mode m);
const char* patternName(Pattern p);
const char* policyName(TargetPolicy p);

// bool parse helpers for the serial console (return false on bad input).
bool parseMode(const char* text, Mode& out);
bool parsePattern(const char* text, Pattern& out);
bool parsePolicy(const char* text, TargetPolicy& out);

class SettingsStore {
 public:
  bool begin(Settings& s);          // opens NVS, loads or installs defaults
  bool save(const Settings& s);
  bool load(Settings& s);
  void reset(Settings& s);          // restore defaults (not persisted)

 private:
  Preferences _prefs;
  bool _open = false;
};
