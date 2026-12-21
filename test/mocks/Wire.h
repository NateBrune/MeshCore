#pragma once

#include <cstdint>
#include <functional>

// I2C bus with a single device, that only has registers of one byte
class MockWire {
  int _count = 0;
  uint8_t _reg = 0;
public:
  std::function<int(uint8_t reg)> on_read;    // returns -1 for no reply
  std::function<void(uint8_t reg, uint8_t value)> on_write;

  void beginTransmission(uint8_t) { _count = 0; }
  void write(uint8_t v) {
    if (_count++ == 0) _reg = v;
    else if (on_write) on_write(_reg, v);
  }
  uint8_t endTransmission() { return on_read && on_read(0x0F) >= 0 ? 0 : 2; }
  uint8_t requestFrom(uint8_t, uint8_t n) { return n; }
  int read() { return on_read(_reg & 0x80 ? _reg++ & 0x7F : _reg); }   // the highest bit is for reading several
};

inline MockWire Wire;
