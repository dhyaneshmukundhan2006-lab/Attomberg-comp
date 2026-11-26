#pragma once
// -----------------------------------------------------------------------------
// Console - line-oriented serial command interface (115200 baud).
// -----------------------------------------------------------------------------

#include <Arduino.h>
#include "target_sweep.h"

class Console {
 public:
  explicit Console(TargetSweep& app, Stream& io = Serial);

  void begin();
  void poll();

 private:
  void handle(char* line);
  void printHelp(Print& out) const;

  TargetSweep& _app;
  Stream&      _io;
  char         _line[128];
  size_t       _len = 0;
  bool         _stream = false;
  uint32_t     _lastStream = 0;
};
