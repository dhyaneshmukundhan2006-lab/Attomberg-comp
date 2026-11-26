#include "console.h"
#include <math.h>
#include <stdlib.h>
#include <strings.h>

namespace {

bool ieq(const char* a, const char* b) { return strcasecmp(a, b) == 0; }

bool toFloat(const char* s, float& out) {
  char* end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || *end != '\0') return false;
  out = v;
  return true;
}

bool toLong(const char* s, long& out) {
  char* end = nullptr;
  const long v = strtol(s, &end, 10);
  if (end == s || *end != '\0') return false;
  out = v;
  return true;
}

void usageBad(Print& out, const char* what) {
  out.printf("err: bad arguments, try 'help' (%s)\n", what);
}

}  // namespace

Console::Console(TargetSweep& app, Stream& io) : _app(app), _io(io) {}

void Console::begin() {
  _io.println();
  _io.println("TargetSweep serial console. Type 'help' for commands.");
  _io.print("> ");
}

void Console::poll() {
  while (_io.available() > 0) {
    const char c = (char)_io.read();
    if (c == '\r') continue;

    if (c == '\n') {
      _line[_len] = '\0';
      if (_len > 0) {
        handle(_line);
        _len = 0;
        _io.print("> ");
      }
    } else if (_len < sizeof(_line) - 1) {
      _line[_len++] = c;
    }
  }

  if (_stream && (millis() - _lastStream) >= TELEMETRY_MS) {
    _lastStream = millis();
    _app.printTelemetry(_io);
  }
}

void Console::handle(char* line) {
  char* argv[8];
  int argc = 0;
  for (char* t = strtok(line, " \t"); t != nullptr && argc < 8;
       t = strtok(nullptr, " \t")) {
    argv[argc++] = t;
  }
  if (argc == 0) return;

  const char* cmd = argv[0];
  const Settings& c = _app.cfg();

  // ---------------------------------------------------------------- help/status
  if (ieq(cmd, "help") || ieq(cmd, "?")) {
    printHelp(_io);
    return;
  }
  if (ieq(cmd, "status") || ieq(cmd, "st")) {
    _app.printStatus(_io);
    return;
  }

  // ------------------------------------------------------------------- modes
  if (ieq(cmd, "mode")) {
    if (argc < 2) {
      _io.printf("mode=%s\n", modeName(_app.mode()));
      return;
    }
    Mode m;
    if (!parseMode(argv[1], m)) { usageBad(_io, "mode <auto|manual>"); return; }
    _app.setMode(m);
    return;
  }

  if (ieq(cmd, "fan")) {
    long pct;
    if (argc < 2 || !toLong(argv[1], pct)) { usageBad(_io, "fan <0..100>"); return; }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    _app.setFan((uint8_t)pct);
    _io.printf("ok: fan=%ld%%\n", (long)pct);
    return;
  }

  if (ieq(cmd, "pattern")) {
    if (argc < 2) {
      _io.printf("pattern=%s\n", patternName((Pattern)c.pattern));
      return;
    }
    Pattern p;
    if (!parsePattern(argv[1], p)) {
      usageBad(_io, "pattern <linear|stepped|fixed>");
      return;
    }
    _app.setPattern(p);
    return;
  }

  if (ieq(cmd, "sweep")) {
    if (argc < 3) {
      usageBad(_io, "sweep <min_deg> <max_deg> [dps] [dwell_ms]");
      return;
    }
    float lo = c.sweepMinDeg, hi = c.sweepMaxDeg, dps = c.sweepSpeedDps;
    long dwell = (long)c.dwellMs;
    if (!toFloat(argv[1], lo) || !toFloat(argv[2], hi)) {
      usageBad(_io, "sweep <min_deg> <max_deg> [dps] [dwell_ms]");
      return;
    }
    if (argc >= 4 && !toFloat(argv[3], dps)) {
      usageBad(_io, "sweep: bad speed");
      return;
    }
    if (argc >= 5 && !toLong(argv[4], dwell)) {
      usageBad(_io, "sweep: bad dwell");
      return;
    }
    if (dwell < 0) dwell = 0;
    if (dwell > 60000) dwell = 60000;
    _app.setSweep(lo, hi, dps, (uint16_t)dwell);
    return;
  }

  if (ieq(cmd, "step")) {
    float d;
    if (argc < 2 || !toFloat(argv[1], d)) { usageBad(_io, "step <deg>"); return; }
    _app.setStepDeg(d);
    _io.printf("ok: step=%.1f deg\n", (double)_app.cfg().stepDeg);
    return;
  }

  if (ieq(cmd, "aim") || ieq(cmd, "angle")) {
    float a;
    if (argc < 2 || !toFloat(argv[1], a)) { usageBad(_io, "aim <deg>"); return; }
    _app.setAim(a);
    _io.printf("ok: aim=%.1f deg\n", (double)_app.cfg().aimDeg);
    return;
  }

  if (ieq(cmd, "limits")) {
    float lo, hi;
    if (argc < 3 || !toFloat(argv[1], lo) || !toFloat(argv[2], hi)) {
      usageBad(_io, "limits <min_deg> <max_deg>");
      return;
    }
    _app.setLimits(lo, hi);
    return;
  }

  // ------------------------------------------------------------------ tracking
  if (ieq(cmd, "target")) {
    if (argc < 2) {
      _io.printf("target=%s\n", policyName((TargetPolicy)c.policy));
      return;
    }
    TargetPolicy p;
    if (!parsePolicy(argv[1], p)) {
      usageBad(_io, "target <nearest|centered|locked>");
      return;
    }
    _app.setTargetPolicy(p);
    return;
  }

  if (ieq(cmd, "deadband")) {
    float d;
    if (argc < 2 || !toFloat(argv[1], d)) { usageBad(_io, "deadband <deg>"); return; }
    _app.setDeadband(d);
    _io.printf("ok: deadband=%.1f deg\n", (double)_app.cfg().autoDeadbandDeg);
    return;
  }

  if (ieq(cmd, "trackspeed")) {
    float v;
    if (argc < 2 || !toFloat(argv[1], v)) { usageBad(_io, "trackspeed <dps>"); return; }
    _app.setAutoSpeed(v);
    _io.printf("ok: trackspeed=%.1f dps\n", (double)_app.cfg().autoMaxDps);
    return;
  }

  if (ieq(cmd, "offset")) {
    float d;
    if (argc < 2 || !toFloat(argv[1], d)) { usageBad(_io, "offset <deg>"); return; }
    _app.setRadarOffset(d);
    _io.printf("ok: radar offset=%.1f deg\n", (double)_app.cfg().radarOffsetDeg);
    return;
  }

  // --------------------------------------------------------------- calibration
  if (ieq(cmd, "cal") && argc >= 2 && ieq(argv[1], "steps")) {
    float v;
    if (argc < 3 || !toFloat(argv[2], v)) {
      usageBad(_io, "cal steps <steps_per_deg>");
      return;
    }
    _app.setStepsPerDeg(v);
    return;
  }

  if (ieq(cmd, "invert")) {
    if (argc < 3) { usageBad(_io, "invert <pan|radar> <0|1>"); return; }
    if (!ieq(argv[2], "0") && !ieq(argv[2], "1")) {
      usageBad(_io, "invert <pan|radar> <0|1>");
      return;
    }
    const bool on = ieq(argv[2], "1");
    if (ieq(argv[1], "pan")) {
      _app.setPanInvert(on);
      _io.printf("ok: pan invert=%d\n", on ? 1 : 0);
    } else if (ieq(argv[1], "radar")) {
      _app.setRadarInvertX(on);
      _io.printf("ok: radar invertX=%d\n", on ? 1 : 0);
    } else {
      usageBad(_io, "invert <pan|radar> <0|1>");
    }
    return;
  }

  // -------------------------------------------------------------------- safety
  if (ieq(cmd, "home")) {
    if (_app.home()) _io.println("ok: homing started");
    else             _io.println("err: homing already in progress");
    return;
  }
  if (ieq(cmd, "stop")) {
    _app.estop();
    return;
  }
  if (ieq(cmd, "resume")) {
    _app.resume();
    return;
  }

  // ------------------------------------------------------------------ settings
  if (ieq(cmd, "save")) {
    _app.saveSettings();
    return;
  }
  if (ieq(cmd, "defaults")) {
    _app.factoryDefaults();
    return;
  }
  if (ieq(cmd, "stream")) {
    if (argc >= 2 && ieq(argv[1], "on")) {
      _stream = true;
      _lastStream = 0;
      _io.println("ok: telemetry stream on");
    } else if (argc >= 2 && ieq(argv[1], "off")) {
      _stream = false;
      _io.println("ok: telemetry stream off");
    } else {
      _io.printf("stream=%s\n", _stream ? "on" : "off");
    }
    return;
  }

  _io.printf("err: unknown command '%s' (try 'help')\n", cmd);
}

void Console::printHelp(Print& out) const {
  out.println(F(
      "\nTargetSweep commands\n"
      "  status                      show a full snapshot\n"
      "  mode [auto|manual]          select operating mode\n"
      "  fan [0..100]                BLDC fan throttle in percent\n"
      "\nManual sweep\n"
      "  pattern [linear|stepped|fixed]\n"
      "  sweep <min> <max> [dps] [dwell_ms]   set window, speed, dwell\n"
      "  step <deg>                  angular increment for 'stepped'\n"
      "  aim <deg>                   target angle for 'fixed'\n"
      "  limits <min> <max>          hard angular limits (soft stops)\n"
      "\nAutomatic tracking\n"
      "  target [nearest|centered|locked]     target selection policy\n"
      "  deadband <deg>              angle error needed to move again\n"
      "  trackspeed <dps>            maximum head speed while tracking\n"
      "  offset <deg>                radar mounting offset correction\n"
      "\nCalibration / wiring\n"
      "  cal steps <steps_per_deg>   measured microsteps per head degree\n"
      "  invert pan <0|1>            flip pan motor direction\n"
      "  invert radar <0|1>          flip radar X axis\n"
      "\nSafety / persistence\n"
      "  home | stop | resume        re-home, emergency stop, continue\n"
      "  save | defaults             write NVS, restore defaults\n"
      "  stream [on|off]             JSON telemetry at 5 Hz\n"));
}
