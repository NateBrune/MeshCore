#pragma once

#include <Arduino.h>
#include <Wire.h>

// Double tap input from a LIS3DH accelerometer (e.g. RAK1904).
// Polled, as on WisBlock the interrupt pin depends on the slot used.
class LIS3DHTap {
  static const uint8_t ADDRESS = 0x18;
  bool _ready = false, _was_tapped = false;
  unsigned long _next_poll = 0;

  bool writeReg(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(ADDRESS);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
  }

  int readReg(uint8_t reg) {   // -1 if there's no reply
    Wire.beginTransmission(ADDRESS);
    Wire.write(reg);
    if (Wire.endTransmission() != 0 || Wire.requestFrom(ADDRESS, (uint8_t)1) != 1) return -1;
    return Wire.read();
  }

  bool configure() {   // times are in steps of 2.5 ms
    return readReg(0x0F) == 0x33     // WHO_AM_I
        && writeReg(0x21, 0x04)      // CTRL_REG2: high-pass filter for taps, removes gravity
        && writeReg(0x22, 0x00)      // CTRL_REG3: INT1 pin not used
        && writeReg(0x23, 0x00)      // CTRL_REG4: +/- 2 g
        && writeReg(0x38, 0x2A)      // CLICK_CFG: double tap on any axis
        && writeReg(0x3A, 40)        // CLICK_THS: 640 mg, not latched as reads would then reset the detector
        && writeReg(0x3B, 10)        // TIME_LIMIT: longest tap
        && writeReg(0x3C, 40)        // TIME_LATENCY: ignore ringing after the first tap
        && writeReg(0x3D, 160)       // TIME_WINDOW: then wait for the second
        && writeReg(0x20, 0x7F);     // CTRL_REG1: 400 Hz, low power, all axes
  }

public:
  // Returns true once per double tap. The accelerometer is powered down when not enabled.
  bool check(bool enabled) {
    if (!enabled) {
      if (_ready) writeReg(0x20, 0x00);
      _ready = false;
      return false;
    }
    if ((long)(millis() - _next_poll) < 0) return false;

    if (!_ready) {   // not found yet, or its power rail was switched off
      _ready = configure();
      _next_poll = millis() + (_ready ? 40 : 5000);
      return false;
    }
    _next_poll = millis() + 40;   // a double tap is reported for TIME_LATENCY (100 ms)
    int src = readReg(0x39);   // CLICK_SRC
    _ready = src >= 0;
    bool tapped = _ready && (src & 0x60) == 0x60;
    bool is_new = tapped && !_was_tapped;
    _was_tapped = tapped;
    return is_new;
  }
};
