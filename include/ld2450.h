#pragma once
// -----------------------------------------------------------------------------
// HLK-LD2450 24 GHz mmWave radar - UART frame reader.
//
// Data frame (module -> host), 30 bytes, ~10 Hz:
//   AA FF 03 00 | target0 (8B) | target1 (8B) | target2 (8B) | 55 CC
//
// Each target:
//   int16 x_mm      signed, +x = right of boresight (see radarInvertX setting)
//   int16 y_mm      signed, +y = forward
//   int16 speed     cm/s, sign convention is module-firmware dependent
//   uint16 dist_mm  radial distance
//
// A slot with x == 0 && y == 0 means "no target in this slot".
// Little endian, two's complement.
// -----------------------------------------------------------------------------

#include <Arduino.h>

static constexpr uint8_t LD2450_MAX_TARGETS = 3;
static constexpr uint8_t LD2450_FRAME_LEN   = 30;

struct RadarTarget {
  bool     valid     = false;
  int16_t  x_mm      = 0;
  int16_t  y_mm      = 0;
  int16_t  speed_cms = 0;
  uint16_t dist_mm   = 0;
};

struct RadarFrame {
  uint32_t    stamp_ms = 0;
  uint8_t     count    = 0;
  RadarTarget targets[LD2450_MAX_TARGETS];

  float angleDeg(uint8_t i) const {
    if (i >= LD2450_MAX_TARGETS) return 0.0f;
    return atan2f((float)targets[i].x_mm, (float)targets[i].y_mm) * 57.2957795f;
  }

  float rangeMm(uint8_t i) const {
    if (i >= LD2450_MAX_TARGETS) return 0.0f;
    const float x = (float)targets[i].x_mm;
    const float y = (float)targets[i].y_mm;
    return sqrtf(x * x + y * y);
  }
};

class Ld2450 {
 public:
  void begin(HardwareSerial& port, int8_t rxPin, int8_t txPin, uint32_t baud);
  void poll();                       // call often; drains the UART
  bool takeFrame(RadarFrame& out);   // true exactly once per received frame
  bool hasNewFrame() const { return _newFrame; }

  uint32_t framesOk() const  { return _ok; }
  uint32_t framesBad() const { return _bad; }
  uint32_t lastFrameAgeMs() const;

  // Raw command frame (module configuration / experiments only):
  //   FD FC FB FA | len_lo len_hi | cmd_lo cmd_hi | data... | 04 03 02 01
  // The LD2450 needs 0x00FF (enable config) ... 0x00FE (end config) around
  // most commands; consult the module protocol manual for the exact words.
  void sendCommand(uint16_t cmd, const uint8_t* data = nullptr, uint16_t len = 0);

 private:
  HardwareSerial* _port = nullptr;
  uint8_t  _buf[LD2450_FRAME_LEN] = {0};
  uint8_t  _idx = 0;
  RadarFrame _latest;
  bool     _newFrame = false;
  uint32_t _ok  = 0;
  uint32_t _bad = 0;
  uint32_t _lastMs = 0;

  void feed(uint8_t b);
  void parsePayload(const uint8_t* p);
};
