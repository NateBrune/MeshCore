#pragma once

// Motion for the 2.0 screens: transitions between whole frames, and eased values for things that
// glide within a screen. Everything is 1-bit, so a fade is an ordered dither from one frame to the other.

#include <math.h>
#include <stdint.h>
#include "MapCanvas.h"

namespace ui2 {

// Settles like a spring that doesn't overshoot: quick at first, then gently. 0..1 -> 0..1
inline float settle(float t) {
  if (t <= 0) return 0;
  if (t >= 1) return 1;
  const float k = 7.0f;
  const float end = 1 - (1 + k) * expf(-k);
  return (1 - (1 + k * t) * expf(-k * t)) / end;
}

// A pixel of an even spread: true for about 'level' (0..1) of all pixels
inline bool dither(int x, int y, float level) {
  static const uint8_t BAYER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
  return BAYER[y & 3][x & 3] < level * 16;
}

// A value that glides to where it is set
struct Glide {
  float from = 0, to = 0;
  uint32_t start = 0;
  uint16_t millis = 220;

  void jump(float v) { from = to = v; }
  void run(float a, float b, uint32_t now, uint16_t ms) {
    from = a;
    to = b;
    start = now;
    millis = ms;
  }
  void set(float v, uint32_t now) {
    from = value(now);
    to = v;
    start = now;
  }
  float value(uint32_t now) const {
    const uint32_t t = now - start;
    if (t >= millis) return to;
    return from + (to - from) * settle(t / (float)millis);
  }
  bool moving(uint32_t now) const { return from != to && now - start < millis; }
};

enum MotionKind : uint8_t {
  M_NONE,
  M_PUSH,       // deeper: the new screen comes in from the right, the old one drifts left and dims
  M_POP,        // back: the other way
  M_PRESENT,    // a ring or sheet: grows into place as it fades in
  M_DISMISS,    // and goes away again
  M_PAGE_NEXT,  // pages side by side, both move
  M_PAGE_PREV,
  M_SHEET_UP,   // comes up from the bottom, over what was there
  M_FADE,
};

inline uint16_t motionMillis(uint8_t kind) {
  switch (kind) {
    case M_PUSH: case M_POP: return 300;
    case M_PRESENT: return 280;
    case M_DISMISS: return 220;
    case M_PAGE_NEXT: case M_PAGE_PREV: return 280;
    case M_SHEET_UP: return 320;
    case M_FADE: return 200;
    default: return 0;
  }
}

class Motion {
public:
  MapCanvas shown;   // what is on the screen
  MapCanvas from;    // what was, when the motion began
  bool shown_valid = false;   // false when something else drew the screen since
  uint8_t kind = M_NONE;
  uint32_t start = 0;

  // From what is on the screen now. Also from the middle of another motion
  void begin(uint8_t k, uint32_t now) {
    if (shown_valid) from = shown;
    else from.clear();
    kind = k;
    start = now;
  }
  bool active(uint32_t now) const { return kind != M_NONE && now - start < motionMillis(kind); }
  void cancel() { kind = M_NONE; }

  // What to show for the frame 'to' at the time 'now'
  const MapCanvas& frame(const MapCanvas& to, uint32_t now) {
    shown_valid = true;
    if (!active(now)) {
      kind = M_NONE;
      shown = to;
      return shown;
    }
    const float p = settle((now - start) / (float)motionMillis(kind));
    compose(to, p);
    return shown;
  }

private:
  static bool scaled(const MapCanvas& c, int x, int y, float s) {   // c, s times its size around the middle
    const float fx = 64 + (x - 63.5f) / s, fy = 32 + (y - 31.5f) / s;
    return c.get((int)floorf(fx), (int)floorf(fy));
  }

  void compose(const MapCanvas& to, float p) {
    MapCanvas& o = shown;
    const int W = MapCanvas::W, H = MapCanvas::H;
    switch (kind) {
      case M_PUSH: case M_POP: {
        // 'top' slides over 'under', which moves a third as far and dims
        const bool push = kind == M_PUSH;
        const MapCanvas& top = push ? to : from;
        const MapCanvas& under = push ? from : to;
        const float q = push ? p : 1 - p;   // how far 'top' is in
        const int edge = (int)lroundf(W * (1 - q));
        const int shift = (int)lroundf(W / 3.0f * q);
        const float dim = 1 - 0.6f * q;
        for (int y = 0; y < H; y++) {
          for (int x = 0; x < W; x++) {
            bool on = x >= edge ? top.get(x - edge, y) : under.get(x + shift, y) && dither(x, y, dim);
            o.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
          }
        }
        if (edge > 0 && edge < W) o.rect(edge - 1, 0, 1, H, MapCanvas::CLEAR), o.rect(edge, 0, 1, H);
        break;
      }
      case M_PRESENT: case M_DISMISS: {
        // a circle opens from the middle and shows the sheet, which grows into place; the rest dims
        const bool in = kind == M_PRESENT;
        const MapCanvas& sheet = in ? to : from;
        const MapCanvas& back = in ? from : to;
        const float q = in ? p : 1 - p;   // how much of the sheet shows
        const float s = 0.88f + 0.12f * q;
        const float r = 73 * q, r2 = r * r, edge2 = (r + 1) * (r + 1);
        for (int y = 0; y < H; y++) {
          for (int x = 0; x < W; x++) {
            const float dx = x - 63.5f, dy = (y - 31.5f) * 1.6f, d2 = dx * dx + dy * dy;   // a bit wide, like the screen
            bool on;
            if (d2 <= r2) on = scaled(sheet, x, y, s);
            else if (d2 <= edge2) on = true;   // its rim
            else on = back.get(x, y) && dither(x, y, 1 - 0.7f * q);
            o.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
          }
        }
        break;
      }
      case M_PAGE_NEXT: case M_PAGE_PREV: {
        const int d = (int)lroundf(W * p);
        for (int y = 0; y < H; y++) {
          for (int x = 0; x < W; x++) {
            bool on;
            if (kind == M_PAGE_NEXT) on = x + d < W ? from.get(x + d, y) : to.get(x + d - W, y);
            else on = x - d >= 0 ? from.get(x - d, y) : to.get(x - d + W, y);
            o.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
          }
        }
        break;
      }
      case M_SHEET_UP: {
        const int edge = (int)lroundf(H * (1 - p));
        for (int y = 0; y < H; y++) {
          for (int x = 0; x < W; x++) {
            bool on = y >= edge ? to.get(x, y - edge) : from.get(x, y) && dither(x, y, 1 - 0.6f * p);
            o.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
          }
        }
        if (edge > 0 && edge < H) o.rect(0, edge - 1, W, 1, MapCanvas::CLEAR), o.rect(0, edge, W, 1);
        break;
      }
      default: {   // M_FADE
        for (int y = 0; y < H; y++) {
          for (int x = 0; x < W; x++) {
            bool on = dither(x, y, p) ? to.get(x, y) : from.get(x, y);
            o.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
          }
        }
        break;
      }
    }
  }
};

}  // namespace ui2
