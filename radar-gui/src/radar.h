#pragma once
// -----------------------------------------------------------------------------
// HLK-LD2450 24 GHz mmWave radar - UART frame reader (header only).
//
// Frame (module -> host), 30 bytes, ~10 Hz:
//   AA FF 03 00 | target0 (8B) | target1 (8B) | target2 (8B) | 55 CC
//
// Each target (little endian, two's complement):
//   int16 x_mm      signed, +x = right of boresight
//   int16 y_mm      signed, +y = forward
//   int16 speed     cm/s (positive = moving away from the sensor)
//   uint16 dist_mm  radial distance
//
// The module reports an empty slot as x == 0 && y == 0 (distance 0).
//
// Besides parsed frames the link keeps raw link statistics (every byte that
// reached the RX pin, plus the first bytes of the current attempt) so the
// firmware can tell "nothing is wired / no power" apart from "wrong baud".
// -----------------------------------------------------------------------------

#include <Arduino.h>

static constexpr uint8_t LD_MAX_TARGETS = 3;
static constexpr uint8_t LD_FRAME_LEN   = 30;
static constexpr uint8_t LD_CAP_LEN     = 48;   // raw bytes kept for the hex dump

static const uint8_t LD_HEAD[4] = {0xAA, 0xFF, 0x03, 0x00};
static const uint8_t LD_TAIL[2] = {0x55, 0xCC};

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
  RadarTarget targets[LD_MAX_TARGETS];
};

class RadarLink {
 public:
  void begin(HardwareSerial& port, int8_t rxPin, int8_t txPin, uint32_t baud) {
    _port  = &port;
    _rxPin = rxPin;
    _txPin = txPin;
    _baud  = baud;
    _port->setRxBufferSize(512);   // one 30-byte frame every 100 ms, with headroom
    _port->begin(baud, SERIAL_8N1, rxPin, txPin);
    _idx     = 0;
    _lastMs  = millis();
  }

  // Re-open the UART at a different rate (used by the baud scan).
  void setBaud(uint32_t baud) {
    if (!_port) return;
    _baud = baud;
    _port->begin(baud, SERIAL_8N1, _rxPin, _txPin);
    _idx = 0;
    resetCapture();
  }

  // Move the RX pin (used by the pin scan). -1 = leave the TX pin detached,
  // which is what the scan wants: we only ever listen, never talk to the module.
  void setRxPin(int8_t rx) {
    if (!_port) return;
    _rxPin = rx;
    _port->begin(_baud, SERIAL_8N1, _rxPin, _txPin);
    _idx = 0;
    resetCapture();
  }

  uint32_t baud() const { return _baud; }

  // Drain the UART. Call as often as possible; never blocks.
  void poll() {
    if (!_port) return;
    while (_port->available() > 0) {
      const uint8_t b = (uint8_t)_port->read();
      _bytes++;
      _lastByteMs = millis();
      if (_capLen < LD_CAP_LEN) _cap[_capLen++] = b;
      feed(b);
    }
  }

  const RadarFrame& frame() const { return _latest; }
  uint32_t framesOk() const   { return _ok; }
  uint32_t framesBad() const  { return _bad; }
  uint32_t bytesRx() const    { return _bytes; }   // every byte, valid or not
  uint32_t ageMs() const      { return millis() - _lastMs; }

  const uint8_t* capture() const { return _cap; }
  uint8_t captureLen() const     { return _capLen; }
  void resetCapture()            { _capLen = 0; }

 private:
  void feed(uint8_t b) {
    // Header acquisition: a mismatch restarts at the current byte when that
    // byte could itself start a header, so a truncated frame costs one byte.
    if (_idx < sizeof(LD_HEAD)) {
      if (b == LD_HEAD[_idx]) {
        _buf[_idx++] = b;
      } else {
        _idx = (b == LD_HEAD[0]) ? 1 : 0;
        if (_idx == 1) _buf[0] = b;
      }
      return;
    }

    _buf[_idx++] = b;
    if (_idx < LD_FRAME_LEN) return;

    _idx = 0;
    if (_buf[LD_FRAME_LEN - 2] != LD_TAIL[0] || _buf[LD_FRAME_LEN - 1] != LD_TAIL[1]) {
      _bad++;
      return;   // next header resynchronises
    }

    parse(_buf + sizeof(LD_HEAD));
    _ok++;
    _lastMs = millis();
  }

  static inline int16_t decodeSignMag(uint16_t raw) {
    if (raw == 0) return 0;
    const int16_t mag = (int16_t)(raw & 0x7FFF);
    return (raw & 0x8000) ? mag : -mag;
  }

  void parse(const uint8_t* p) {
    _latest.stamp_ms = millis();
    _latest.count = 0;

    for (uint8_t i = 0; i < LD_MAX_TARGETS; i++) {
      const uint8_t* q = p + i * 8;
      RadarTarget& t = _latest.targets[i];

      const uint16_t rx = (uint16_t)q[0] | ((uint16_t)q[1] << 8);
      const uint16_t ry = (uint16_t)q[2] | ((uint16_t)q[3] << 8);
      const uint16_t rs = (uint16_t)q[4] | ((uint16_t)q[5] << 8);

      t.x_mm      = decodeSignMag(rx);
      t.y_mm      = decodeSignMag(ry);
      t.speed_cms = decodeSignMag(rs);
      t.dist_mm   = (uint16_t)((uint16_t)q[6] | ((uint16_t)q[7] << 8));

      // An empty slot is all zeroes; a real target at the antenna is impossible.
      t.valid = !(t.x_mm == 0 && t.y_mm == 0);
      if (t.valid) _latest.count++;
    }
  }

  HardwareSerial* _port = nullptr;
  int8_t   _rxPin = -1;
  int8_t   _txPin = -1;
  uint32_t _baud  = 0;

  uint8_t  _buf[LD_FRAME_LEN] = {0};
  uint8_t  _idx = 0;

  uint8_t  _cap[LD_CAP_LEN] = {0};
  uint8_t  _capLen = 0;

  RadarFrame _latest;
  uint32_t _ok = 0;
  uint32_t _bad = 0;
  uint32_t _bytes = 0;
  uint32_t _lastMs = 0;
  uint32_t _lastByteMs = 0;
};
