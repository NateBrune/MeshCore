#pragma once

#include <Arduino.h>
#include <Wire.h>

// Minimum jolt that counts as a tap, in steps of 16 mg (1-127). Lower is more sensitive.
#ifndef TAP_THRESHOLD
  #define TAP_THRESHOLD 40
#endif

/*
 * Double-tap input from a LIS3DH accelerometer (e.g. RAK1904).
 * The chip detects the taps itself and is polled over I2C, so it needs no interrupt pin
 * (on WisBlock, that pin depends on the slot used).
 */
class LIS3DHTap {
  TwoWire& _wire;
  uint8_t _addr = 0;   // 0 = not found, or not configured
  bool _was_tapped = false;
  unsigned long _last_poll = 0;

  bool writeReg(uint8_t reg, uint8_t value);
  bool readReg(uint8_t reg, uint8_t& value);
  bool configure(uint8_t addr);

public:
  LIS3DHTap(TwoWire& wire = Wire) : _wire(wire) { }

  // Call from loop(). Returns true once per double tap. The chip is powered down while not enabled.
  bool check(bool enabled);
};
