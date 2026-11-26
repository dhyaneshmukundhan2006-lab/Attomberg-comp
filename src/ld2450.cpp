#include "ld2450.h"
#include "config.h"

namespace {
const uint8_t LD_HEAD[4] = {0xAA, 0xFF, 0x03, 0x00};
const uint8_t LD_TAIL[2] = {0x55, 0xCC};
const uint8_t LD_CMD_HEAD[4] = {0xFD, 0xFC, 0xFB, 0xFA};
const uint8_t LD_CMD_TAIL[4] = {0x04, 0x03, 0x02, 0x01};
static inline int16_t decodeSignMag(uint16_t raw) {
  if (raw == 0) return 0;
  const int16_t mag = (int16_t)(raw & 0x7FFF);
  return (raw & 0x8000) ? mag : -mag;
}
}  // namespace

void Ld2450::begin(HardwareSerial& port, int8_t rxPin, int8_t txPin, uint32_t baud) {
  _port = &port;
  _port->setRxBufferSize(512);   // a 30-byte frame every 100 ms, with headroom
  _port->begin(baud, SERIAL_8N1, rxPin, txPin);
  _idx = 0;
  _newFrame = false;
  _ok = _bad = 0;
  _lastMs = millis();
}

void Ld2450::poll() {
  if (!_port) return;
  while (_port->available() > 0) {
    feed((uint8_t)_port->read());
  }
}

bool Ld2450::takeFrame(RadarFrame& out) {
  if (!_newFrame) return false;
  out = _latest;
  _newFrame = false;
  return true;
}

uint32_t Ld2450::lastFrameAgeMs() const {
  return millis() - _lastMs;
}

void Ld2450::feed(uint8_t b) {
  // Header acquisition. A mismatch restarts at the current byte when that byte
  // could itself start a header, so a truncated frame costs at most one byte.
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
  if (_idx < LD2450_FRAME_LEN) return;

  _idx = 0;
  if (_buf[LD2450_FRAME_LEN - 2] != LD_TAIL[0] ||
      _buf[LD2450_FRAME_LEN - 1] != LD_TAIL[1]) {
    _bad++;
    return;   // next header will resynchronise
  }

  parsePayload(_buf + sizeof(LD_HEAD));
  _ok++;
  _lastMs = millis();
  _newFrame = true;
}

void Ld2450::parsePayload(const uint8_t* p) {
  _latest.stamp_ms = millis();
  _latest.count = 0;

  for (uint8_t i = 0; i < LD2450_MAX_TARGETS; i++) {
    const uint8_t* q = p + i * 8;
    RadarTarget& t = _latest.targets[i];

    const uint16_t rx = (uint16_t)q[0] | ((uint16_t)q[1] << 8);
    const uint16_t ry = (uint16_t)q[2] | ((uint16_t)q[3] << 8);
    const uint16_t rs = (uint16_t)q[4] | ((uint16_t)q[5] << 8);

    t.x_mm      = decodeSignMag(rx);
    t.y_mm      = decodeSignMag(ry);
    t.speed_cms = decodeSignMag(rs);
    t.dist_mm   = (uint16_t)((uint16_t)q[6] | ((uint16_t)q[7] << 8));

    // The module reports an empty slot as all zeroes. A real target exactly at
    // the origin would be touching the antenna, so this is safe.
    t.valid = !(t.x_mm == 0 && t.y_mm == 0);
    if (t.valid) _latest.count++;
  }
}

void Ld2450::sendCommand(uint16_t cmd, const uint8_t* data, uint16_t len) {
  if (!_port) return;

  uint8_t frame[4 + 2 + 2 + 32 + 4];
  if (len > 32) len = 32;

  size_t n = 0;
  for (size_t i = 0; i < sizeof(LD_CMD_HEAD); i++) frame[n++] = LD_CMD_HEAD[i];

  const uint16_t payloadLen = (uint16_t)(2 + len);   // command word + data
  frame[n++] = (uint8_t)(payloadLen & 0xFF);
  frame[n++] = (uint8_t)(payloadLen >> 8);
  frame[n++] = (uint8_t)(cmd & 0xFF);
  frame[n++] = (uint8_t)(cmd >> 8);

  for (uint16_t i = 0; i < len; i++) frame[n++] = data[i];
  for (size_t i = 0; i < sizeof(LD_CMD_TAIL); i++) frame[n++] = LD_CMD_TAIL[i];

  _port->write(frame, n);
  _port->flush();
}
