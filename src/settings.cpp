#include "settings.h"
#include <math.h>
#include <strings.h>

static inline void orderFloats(float& a, float& b) {
  if (a > b) {
    float t = a;
    a = b;
    b = t;
  }
}

void settingsSanitize(Settings& s) {
  s.version = TS_CFG_VERSION;

  if (s.mode > (uint8_t)Mode::Manual) s.mode = (uint8_t)Mode::Auto;
  if (s.pattern > (uint8_t)Pattern::Fixed) s.pattern = (uint8_t)Pattern::Linear;
  if (s.policy > (uint8_t)TargetPolicy::Locked) s.policy = (uint8_t)TargetPolicy::Nearest;
  if (s.fanPercent > 100) s.fanPercent = 100;

  // Pan limits: never below the home reference, never absurdly wide.
  orderFloats(s.limitMinDeg, s.limitMaxDeg);
  s.limitMinDeg = constrain(s.limitMinDeg, PAN_HOME_REF_DEG, 170.0f);
  s.limitMaxDeg = constrain(s.limitMaxDeg, PAN_HOME_REF_DEG + 5.0f, 175.0f);
  if (s.limitMaxDeg < s.limitMinDeg + 5.0f) {
    s.limitMaxDeg = s.limitMinDeg + 5.0f;
    if (s.limitMaxDeg > 175.0f) {
      s.limitMaxDeg = 175.0f;
      s.limitMinDeg = 170.0f;
    }
  }

  // Sweep window must sit inside the hard limits.
  orderFloats(s.sweepMinDeg, s.sweepMaxDeg);
  s.sweepMinDeg = constrain(s.sweepMinDeg, s.limitMinDeg, s.limitMaxDeg);
  s.sweepMaxDeg = constrain(s.sweepMaxDeg, s.limitMinDeg, s.limitMaxDeg);
  if (s.sweepMaxDeg - s.sweepMinDeg < 2.0f) {
    const float mid = 0.5f * (s.limitMinDeg + s.limitMaxDeg);
    s.sweepMinDeg = constrain(mid - 1.0f, s.limitMinDeg, s.limitMaxDeg);
    s.sweepMaxDeg = constrain(mid + 1.0f, s.limitMinDeg, s.limitMaxDeg);
  }

  s.sweepSpeedDps = constrain(s.sweepSpeedDps, 2.0f, PAN_MAX_DPS);
  s.dwellMs       = (uint16_t)constrain((uint32_t)s.dwellMs, 0u, 60000u);
  s.stepDeg       = constrain(s.stepDeg, 1.0f, 180.0f);
  s.aimDeg        = constrain(s.aimDeg, s.limitMinDeg, s.limitMaxDeg);

  s.autoMaxDps      = constrain(s.autoMaxDps, 5.0f, PAN_MAX_DPS);
  s.autoDeadbandDeg = constrain(s.autoDeadbandDeg, 0.2f, 30.0f);
  s.radarOffsetDeg  = constrain(s.radarOffsetDeg, -180.0f, 180.0f);

  s.stepsPerDeg = constrain(s.stepsPerDeg, 0.5f, 200.0f);
  s.panInvert   = s.panInvert ? 1 : 0;
  s.radarInvertX = s.radarInvertX ? 1 : 0;
}

const char* modeName(Mode m) {
  switch (m) {
    case Mode::Auto:   return "auto";
    case Mode::Manual: return "manual";
  }
  return "?";
}

const char* patternName(Pattern p) {
  switch (p) {
    case Pattern::Linear:  return "linear";
    case Pattern::Stepped: return "stepped";
    case Pattern::Fixed:   return "fixed";
  }
  return "?";
}

const char* policyName(TargetPolicy p) {
  switch (p) {
    case TargetPolicy::Nearest:  return "nearest";
    case TargetPolicy::Centered: return "centered";
    case TargetPolicy::Locked:   return "locked";
  }
  return "?";
}

static bool ieq(const char* a, const char* b) {
  return strcasecmp(a, b) == 0;
}

bool parseMode(const char* text, Mode& out) {
  if (ieq(text, "auto") || ieq(text, "a")) { out = Mode::Auto; return true; }
  if (ieq(text, "manual") || ieq(text, "man") || ieq(text, "m")) {
    out = Mode::Manual;
    return true;
  }
  return false;
}

bool parsePattern(const char* text, Pattern& out) {
  if (ieq(text, "linear") || ieq(text, "sweep")) { out = Pattern::Linear; return true; }
  if (ieq(text, "stepped") || ieq(text, "step"))  { out = Pattern::Stepped; return true; }
  if (ieq(text, "fixed") || ieq(text, "point"))   { out = Pattern::Fixed; return true; }
  return false;
}

bool parsePolicy(const char* text, TargetPolicy& out) {
  if (ieq(text, "nearest"))  { out = TargetPolicy::Nearest; return true; }
  if (ieq(text, "centered")) { out = TargetPolicy::Centered; return true; }
  if (ieq(text, "locked") || ieq(text, "lock")) { out = TargetPolicy::Locked; return true; }
  return false;
}

bool SettingsStore::begin(Settings& s) {
  _open = _prefs.begin(TS_NVS_NAMESPACE, false);
  if (!_open) {
    reset(s);
    return false;
  }
  if (!load(s)) {
    reset(s);
    save(s);
    return false;
  }
  return true;
}

bool SettingsStore::save(const Settings& s) {
  if (!_open) return false;
  return _prefs.putBytes(TS_CFG_KEY, &s, sizeof(Settings)) == sizeof(Settings);
}

bool SettingsStore::load(Settings& s) {
  if (!_open) return false;
  Settings tmp;
  const size_t n = _prefs.getBytes(TS_CFG_KEY, &tmp, sizeof(Settings));
  if (n != sizeof(Settings) || tmp.version != TS_CFG_VERSION) return false;
  settingsSanitize(tmp);
  s = tmp;
  return true;
}

void SettingsStore::reset(Settings& s) {
  s = Settings();
  settingsSanitize(s);
}
