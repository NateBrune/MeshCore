#pragma once

#include <math.h>
#include <stdint.h>

// Where we are heading without a magnetometer. GPS measures its own movement once a second, which is right within
// seconds of walking but random while standing. An accelerometer, if there is one, tells which of these it is.
// It can't feel turns on the spot, as gravity stays the same. So when someone fidgets without getting anywhere, the
// heading is kept, but isn't sure anymore.
class MapHeading {
  static constexpr uint32_t GPS_MS = 5000, ACCEL_MS = 1000, KEEP_MS = 60000;
  float vn = 0, ve = 0;        // smoothed velocity to the north and east, m/s
  float dir = 0, mean = 1000, shake = 0;
  uint32_t gps_at = 0, accel_at = 0, moved_at = 0;
  bool has_gps = false, has_accel = false, has_dir = false, is_sure = false, walking = false;
  uint8_t fidgets = 0;

public:
  // In thousandths of g. Call it at least 5 times a second
  void onAccel(float x, float y, float z, uint32_t ms) {
    const float g = sqrtf(x * x + y * y + z * z);   // however it's held
    const uint32_t dt = ms - accel_at;
    if (!has_accel || dt > ACCEL_MS) {
      mean = g;
      shake = 0;
      walking = false;
    } else {
      const float k = dt / 1000.0f;
      mean += (g - mean) * k;
      shake += (fabsf(g - mean) - shake) * k;
      walking = shake > (walking ? 30 : 50);
    }
    has_accel = true;
    accel_at = ms;
  }

  // For each measurement: metres per second, and radians clockwise from north
  void onGps(float speed, float course, uint32_t ms) {
    if (!has_gps || ms - gps_at > GPS_MS) vn = ve = 0;
    has_gps = true;
    gps_at = ms;
    vn += (speed * cosf(course) - vn) * 0.5f;   // directions of slow, noisy measurements count less, and cancel out
    ve += (speed * sinf(course) - ve) * 0.5f;

    const bool accel = has_accel && ms - accel_at < ACCEL_MS;
    const float v = sqrtf(vn * vn + ve * ve);
    if (v > (!accel ? 0.8f : walking ? 0.5f : 1.0f)) {   // also in a car, which doesn't shake like steps do
      dir = atan2f(ve, vn);
      has_dir = is_sure = true;
      moved_at = ms;
      fidgets = 0;
    } else if (accel && walking && v < 0.4f) {
      if (fidgets < 3) fidgets++;
      else is_sure = false;
    }
  }

  bool isActive(uint32_t ms) const { return has_gps && ms - gps_at < GPS_MS; }   // else there's only the position
  bool isKnown(uint32_t ms) const { return has_dir && ms - moved_at < KEEP_MS; }
  bool isSure() const { return is_sure; }
  float heading() const { return dir; }
  float speed() const { return sqrtf(vn * vn + ve * ve); }
  uint32_t movedAt() const { return moved_at; }
};
