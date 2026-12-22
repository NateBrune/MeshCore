#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>
#include "map_fonts.h"

// 1-bit drawing surface of 128 x 64 pixels
class MapCanvas {
public:
  static const int W = 128, H = 64;
  enum Mode { CLEAR, SET, FLIP };

  uint32_t rows[H][4];   // leftmost pixel is the highest bit

  void clear() { memset(rows, 0, sizeof(rows)); }

  bool get(int x, int y) const {
    return (unsigned)x < W && (unsigned)y < H && (rows[y][x >> 5] >> (31 - (x & 31)) & 1);
  }
  void pixel(int x, int y, int mode = SET) {
    if ((unsigned)x >= W || (unsigned)y >= H) return;
    uint32_t bit = 0x80000000UL >> (x & 31);
    uint32_t& w = rows[y][x >> 5];
    if (mode == SET) w |= bit; else if (mode == CLEAR) w &= ~bit; else w ^= bit;
  }
  void rect(int x, int y, int w, int h, int mode = SET) {
    for (int j = y; j < y + h; j++) {
      for (int i = x; i < x + w; i++) pixel(i, j, mode);
    }
  }
  void disc(int x, int y, float r, int mode = SET) {
    int n = (int)r + 1;
    for (int j = -n; j <= n; j++) {
      for (int i = -n; i <= n; i++) {
        if (i * i + j * j <= r * r) pixel(x + i, y + j, mode);
      }
    }
  }
  // 'dots': only every n-th pixel
  void circle(int x, int y, float r, int mode = SET, int dots = 1) {
    int n = (int)(r * 6.2832f * 1.5f) + 8, lx = 9999, ly = 9999, k = 0;
    for (int i = 0; i < n; i++) {
      float a = i * 6.2832f / n;
      int px = (int)lroundf(x + r * cosf(a)), py = (int)lroundf(y + r * sinf(a));
      if (px == lx && py == ly) continue;
      if (i > 0 && i > n - 3 && px == (int)lroundf(x + r) && py == y) break;   // back at the start
      if (k++ % dots == 0) pixel(px, py, mode);
      lx = px; ly = py;
    }
  }

  // Shortens a line to the part that's on screen, false if there's none
  static bool clip(float& x0, float& y0, float& x1, float& y1) {
    float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
    const float p[4] = { -dx, dx, -dy, dy };
    const float q[4] = { x0 + 1, W - x0, y0 + 1, H - y0 };
    for (int i = 0; i < 4; i++) {
      if (p[i] == 0) {
        if (q[i] < 0) return false;
      } else {
        float t = q[i] / p[i];
        if (p[i] < 0) { if (t > t0) t0 = t; } else { if (t < t1) t1 = t; }
      }
    }
    if (t0 > t1) return false;
    float ox = x0, oy = y0;
    x0 = ox + t0 * dx; y0 = oy + t0 * dy;
    x1 = ox + t1 * dx; y1 = oy + t1 * dy;
    return true;
  }

  // f(x, y, i) for each pixel of a line, without the last one
  template <class F> static void walk(float x0, float y0, float x1, float y1, F f) {
    if (!clip(x0, y0, x1, y1)) return;
    float dx = x1 - x0, dy = y1 - y0;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));
    if (n < 1) n = 1;
    dx /= n; dy /= n;
    x0 += 0.5f; y0 += 0.5f;
    for (int i = 0; i < n; i++) f((int)floorf(x0 + dx * i), (int)floorf(y0 + dy * i), i);
  }
  void line(float x0, float y0, float x1, float y1, int mode = SET) {
    walk(x0, y0, x1, y1, [&](int x, int y, int) { pixel(x, y, mode); });
    pixel((int)floorf(x1 + 0.5f), (int)floorf(y1 + 0.5f), mode == FLIP ? CLEAR : mode);
  }
  void triangle(const float (*p)[2], int mode = SET) {
    float x0 = fminf(p[0][0], fminf(p[1][0], p[2][0])), x1 = fmaxf(p[0][0], fmaxf(p[1][0], p[2][0]));
    float y0 = fminf(p[0][1], fminf(p[1][1], p[2][1])), y1 = fmaxf(p[0][1], fmaxf(p[1][1], p[2][1]));
    for (int y = (int)floorf(y0); y <= y1; y++) {
      for (int x = (int)floorf(x0); x <= x1; x++) {
        int side = 0;
        for (int i = 0; i < 3; i++) {
          const float *a = p[i], *b = p[(i + 1) % 3];
          float c = (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
          side += c > 0 ? 1 : c < 0 ? -1 : 0;
        }
        if (side == 3 || side == -3) pixel(x, y, mode);
      }
    }
  }

  static const MapGlyph* glyph(const MapFont& f, char c) {
    uint8_t u = (uint8_t)c;
    if (u < f.first || u > f.last) return NULL;
    return &f.glyphs[u - f.first];
  }
  static int textWidth(const MapFont& f, const char* s) {
    int w = 0;
    for (; *s; s++) {
      auto g = glyph(f, *s);
      if (g) w += g->advance;
    }
    return w;
  }
  // 'y' is the baseline. Pixels left of 'x0' or from 'x1' on aren't drawn. Returns the x position after the text
#ifdef MAPCANVAS_CLIP_CHECK
  // Tests: called for text that runs off the left or right edge, unless it was clipped on purpose
  static void (*&clipHook())(const char* s, int x, int y) { static void (*h)(const char*, int, int) = 0; return h; }
#endif
  int text(const MapFont& f, int x, int y, const char* s, int mode = SET, int x0 = 0, int x1 = W) {
#ifdef MAPCANVAS_CLIP_CHECK
    const char* s0 = s;
    const int xs = x;
    bool off = false;
#endif
    for (; *s; s++) {
      auto g = glyph(f, *s);
      if (!g) continue;
      const uint8_t* bits = f.bits + g->offset;
      for (int i = 0, n = g->w * g->h; i < n; i++) {
        if (!(bits[i >> 3] & (0x80 >> (i & 7)))) continue;
        int px = x + g->x + i % g->w;
        if (px >= x0 && px < x1) pixel(px, y - g->y - g->h + i / g->w, mode);
#ifdef MAPCANVAS_CLIP_CHECK
        else if (x0 == 0 && x1 == W) off = true;
#endif
      }
      x += g->advance;
    }
#ifdef MAPCANVAS_CLIP_CHECK
    if (off && clipHook()) clipHook()(s0, xs, y);
#endif
    return x;
  }
  // How far right to start text at the left edge, so a first glyph that reaches left of its spot ("#", "y") stays whole.
  // Bytes without a glyph (UTF-8, such as an emoji) aren't drawn, so the first one that is counts
  static int leftPad(const MapFont& f, const char* s) {
    const MapGlyph* g = NULL;
    while (*s && !(g = glyph(f, *s))) s++;
    return g && g->x < 0 ? -g->x : 0;
  }
  int textRight(const MapFont& f, int x, int y, const char* s, int mode = SET) { return text(f, x - textWidth(f, s), y, s, mode); }
  int textCentered(const MapFont& f, int x, int y, const char* s) { return text(f, x - textWidth(f, s) / 2, y, s); }

  // Ordered dithering: true for a share of 'level' (0..1) of all pixels
  static bool dither(int x, int y, float level) {
    static const uint8_t m[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    return level * 16 > m[y & 3][x & 3] + 0.5f;
  }
  void fade(float level) {   // keep only a share of all pixels
    if (level >= 1) return;
    for (int y = 0; y < H; y++) {
      for (int x = 0; x < W; x++) {
        if (!dither(x, y, level)) pixel(x, y, CLEAR);
      }
    }
  }

  // To the byte order of DisplayDriver::drawXbm(), 1024 bytes
  void copyTo(uint8_t* dest) const {
    for (int y = 0; y < H; y++) {
      for (int i = 0; i < 4; i++) {
        uint32_t v = rows[y][i];
        *dest++ = v >> 24; *dest++ = v >> 16; *dest++ = v >> 8; *dest++ = v;
      }
    }
  }
};
