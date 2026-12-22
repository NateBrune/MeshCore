#pragma once

#include <Arduino.h>
#include <Wire.h>

// Double and triple tap input from a LIS3DH accelerometer (e.g. RAK1904).
// The chip only knows single and double taps, so it reports single taps and they are counted here.
// Polled, as on WisBlock the interrupt pin depends on the slot used.
class LIS3DHTap {
  static const uint8_t ADDRESS = 0x18;
  static const int POLL_MILLIS = 20;
  static const int GAP_MILLIS = 500;   // longest time between two taps
  bool _ready = false, _was_tapped = false;
  bool _reported = false;   // ignore further taps until a pause
  uint8_t _taps = 0;
  bool _triple = false;
  int _result = 0;
  unsigned long _next_poll = 0, _last_tap = 0;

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
        && writeReg(0x38, 0x15)      // CLICK_CFG: single tap on any axis
        && writeReg(0x3A, 40)        // CLICK_THS: 640 mg, not latched, so a tap is reported for TIME_LATENCY
        && writeReg(0x3B, 10)        // TIME_LIMIT: longest tap
        && writeReg(0x3C, 40)        // TIME_LATENCY: ignore ringing after a tap
        && writeReg(0x20, 0x7F);     // CTRL_REG1: 400 Hz, low power, all axes
  }

public:
  // Returns 2 for a double tap, 3 for a triple tap, else 0.
  // With 'triple', a double tap is only reported once it's clear that no third tap follows.
  // The accelerometer is powered down when not enabled.
  int check(bool enabled, bool triple = false) {
    _triple = triple;
    if (!enabled) {
      if (_ready) writeReg(0x20, 0x00);
      _ready = false;
      _taps = _result = 0;
      return 0;
    }
    if (_result == 0) update();
    int result = _result;
    _result = 0;
    return result;
  }

  // A tap is only visible for 100 ms, so call this in between when something takes long, e.g. drawing.
  // What it finds is returned by the next check()
  void poll() {
    if (_ready && _result == 0) update();
  }

  // After the first tap, until it's clear how many there are (at most about a second).
  // Slow work should wait, to not miss the next one
  bool isCounting() const { return _ready && _taps > 0 && !_reported; }
  int tapsSoFar() const { return isCounting() ? _taps : 0; }   // to show them as they come

  // In thousandths of g, for whoever wants to know how the device moves. Returns false if there's no answer
  bool readAcceleration(int& x, int& y, int& z) {
    if (!_ready) return false;
    Wire.beginTransmission(ADDRESS);
    Wire.write(0xA8);   // OUT_X_L, then the next ones
    if (Wire.endTransmission() != 0 || Wire.requestFrom(ADDRESS, (uint8_t)6) != 6) return false;
    int v[3];
    for (int i = 0; i < 3; i++) {
      Wire.read();      // low power mode only has 8 bits
      v[i] = (int8_t)Wire.read() * 16;
    }
    x = v[0]; y = v[1]; z = v[2];
    return true;
  }

private:
  void update() {
    if ((long)(millis() - _next_poll) < 0) return;

    if (!_ready) {   // not found yet, or its power rail was switched off
      _ready = configure();
      _next_poll = millis() + (_ready ? POLL_MILLIS : 5000);
      _was_tapped = _reported = false;
      _taps = 0;
      return;
    }
    _next_poll = millis() + POLL_MILLIS;
    int src = readReg(0x39);   // CLICK_SRC
    _ready = src >= 0;
    bool tapped = _ready && (src & 0x50) == 0x50;
    bool is_new = tapped && !_was_tapped;
    _was_tapped = tapped;

    if (is_new) {
      _last_tap = millis();
      if (_reported || ++_taps < (_triple ? 3 : 2)) return;
      _reported = true;
      _result = _taps;
      return;
    }
    if (millis() - _last_tap > GAP_MILLIS) {   // sequence is over
      if (!_reported && _taps == 2) _result = 2;
      _reported = false;
      _taps = 0;
    }
  }
};
