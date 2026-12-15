#include "LIS3DHTap.h"
#include <MeshCore.h>

#define TAP_POLL_MILLIS     10   // the chip may only report a tap for about 15 ms
#define TAP_RETRY_MILLIS  5000   // between searches for the chip

#define REG_WHO_AM_I      0x0F
#define REG_CTRL1         0x20
#define REG_CTRL2         0x21
#define REG_CTRL3         0x22
#define REG_CTRL4         0x23
#define REG_CTRL5         0x24
#define REG_CLICK_CFG     0x38
#define REG_CLICK_SRC     0x39
#define REG_CLICK_THS     0x3A
#define REG_TIME_LIMIT    0x3B
#define REG_TIME_LATENCY  0x3C
#define REG_TIME_WINDOW   0x3D

#define LIS3DH_ID           0x33
#define CLICK_SRC_DOUBLE    0x60   // interrupt active + double click

bool LIS3DHTap::writeReg(uint8_t reg, uint8_t value) {
  _wire.beginTransmission(_addr);
  _wire.write(reg);
  _wire.write(value);
  return _wire.endTransmission() == 0;
}

bool LIS3DHTap::readReg(uint8_t reg, uint8_t& value) {
  _wire.beginTransmission(_addr);
  _wire.write(reg);
  if (_wire.endTransmission() != 0) return false;
  if (_wire.requestFrom(_addr, (uint8_t)1) != 1) return false;
  value = _wire.read();
  return true;
}

bool LIS3DHTap::configure(uint8_t addr) {
  _addr = addr;
  uint8_t value;
  // Times below are in samples of 2.5 ms (400 Hz)
  if (readReg(REG_WHO_AM_I, value) && value == LIS3DH_ID
      && writeReg(REG_CTRL2, 0x04)          // high-pass filter for taps, removes gravity
      && writeReg(REG_CTRL3, 0x00)          // nothing on the INT pins
      && writeReg(REG_CTRL4, 0x00)          // +/- 2 g
      && writeReg(REG_CTRL5, 0x00)
      && writeReg(REG_CLICK_CFG, 0x2A)      // double tap on X, Y or Z
      && writeReg(REG_CLICK_THS, TAP_THRESHOLD)   // not latched (0x80): reads would then reset the detector
      && writeReg(REG_TIME_LIMIT, 10)       // a tap lasts up to 25 ms
      && writeReg(REG_TIME_LATENCY, 40)     // ignore ringing for 100 ms after the first tap
      && writeReg(REG_TIME_WINDOW, 160)     // then wait up to 400 ms for the second
      && writeReg(REG_CTRL1, 0x7F)          // 400 Hz, low power, all axes
      && readReg(REG_CLICK_SRC, value)) {   // drop any earlier tap
    _was_tapped = false;
    MESH_DEBUG_PRINTLN("LIS3DHTap: found at address %02X", addr);
    return true;
  }
  _addr = 0;
  return false;
}

bool LIS3DHTap::check(bool enabled) {
  if (!enabled) {
    if (_addr != 0) {
      writeReg(REG_CTRL1, 0x00);   // power down
      _addr = 0;
    }
    _last_poll = 0;   // search immediately when enabled again
    return false;
  }

  unsigned long interval = _addr != 0 ? TAP_POLL_MILLIS : TAP_RETRY_MILLIS;
  if (_last_poll != 0 && millis() - _last_poll < interval) return false;
  _last_poll = millis();

  if (_addr == 0) {
    if (!configure(0x18)) configure(0x19);   // address depends on the SA0 pin
    return false;
  }

  uint8_t src;
  if (!readReg(REG_CLICK_SRC, src)) {
    _addr = 0;   // lost, e.g. its power rail was switched off: set it up again when it's back
    return false;
  }
  // a tap shows up in several polls: only report it on the first
  bool tapped = (src & CLICK_SRC_DOUBLE) == CLICK_SRC_DOUBLE;
  bool is_new = tapped && !_was_tapped;
  _was_tapped = tapped;
  return is_new;
}
