#pragma once

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "MapPack.h"

/*
  Finds a way on foot along the roads and trails of the map. These are drawn on a grid and then searched from the
  destination, so that it doesn't matter how the lines of the map are connected. Leaving the roads is possible, but
  counts as three times the distance, and water can only be crossed on a road.
  The memory for the grid is only needed during the search.
*/
class MapRoute {
public:
  static const int MAX_POINTS = 96;
  float lat[MAX_POINTS], lon[MAX_POINTS];   // from the start to the destination
  int len = 0;
  float cell = 0;                           // size of a square of the grid in metres, so about how exact this is
  int dropped = 0;                          // when a queue was too small

  // Where to go from somewhere near the route
  struct Guide {
    int leg;            // the next point is leg + 1
    float lat, lon;     // the closest point on the route
    float off, left;    // metres to there, and from there to the destination
    float ahead;        // direction in radians, clockwise from north
    int turn;           // the next one: -1 = left, 1 = right, 0 = none for a while
    float turn_in;      // metres
  };

  // Returns false if there's no useful one. 'len' is 0 then
  bool find(const MapPack& pack, float lat0, float lon0, float lat1, float lon1) {
    len = 0;
    dropped = 0;
    m_lon = M_DEG * fmaxf(0.05f, cosf(lat0 * 0.01745329f));
    const float dx = wrapLon(lon1 - lon0) * m_lon, dy = (lat1 - lat0) * M_DEG;
    const float span = fmaxf(fabsf(dx), fabsf(dy));
    mid_lat = (lat0 + lat1) / 2;
    mid_lon = lon0 + wrapLon(lon1 - lon0) / 2;
    static const uint8_t sizes[] = { 160, 112, 80 };   // smaller ones if there isn't enough memory
    for (auto s : sizes) {
      size = s;
      cell = fmaxf(8, span / (size * 0.62f));
      if (cell > 110) return false;   // too far
      // enough for the maps that this was tried with. Too small ones only make the way a bit longer
      const uint16_t sizes_at_160[QUEUES] = { 256, 288, 1664, 2432 };
      uint32_t total = 0;
      for (int q = 0; q < QUEUES; q++) {
        first[q] = total;
        total += capacity[q] = sizes_at_160[q] * size / 160;
      }
      void* spare = malloc(RESERVE);
      grid = spare ? (uint8_t*)malloc(size * size / 2 + total * sizeof(uint32_t)) : NULL;
      free(spare);
      if (!grid) continue;
      memset(grid, 0, size * size / 2);
      queue = (uint32_t*)(grid + size * size / 2);
      bool ok = drawMap(pack, lat0, lon0, lat1, lon1);
      if (ok) {
        const float half = size / 2;
        ok = search((int)(half - dx / 2 / cell), (int)(half + dy / 2 / cell), (int)(half + dx / 2 / cell), (int)(half - dy / 2 / cell));
      }
      free(grid);
      grid = NULL;
      if (!ok) { len = 0; return false; }
      lat[0] = lat0; lon[0] = lon0;
      lat[len - 1] = lat1; lon[len - 1] = lon1;
      return true;
    }
    return false;
  }

  Guide guide(float here_lat, float here_lon) const {
    Guide g = { 0, here_lat, here_lon, 1e9f, 0, 0, 0, 0 };
    for (int i = 0; i + 1 < len; i++) {
      float ax, ay, bx, by;
      metres(here_lat, here_lon, i, ax, ay);
      metres(here_lat, here_lon, i + 1, bx, by);
      const float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
      const float u = l2 > 0 ? fmaxf(0, fminf(1, -(ax * dx + ay * dy) / l2)) : 0;
      const float d = hypotf(ax + dx * u, ay + dy * u);
      if (d < g.off - 0.5f) {
        g.off = d;
        g.leg = i;
        g.lat = here_lat + (ay + dy * u) / M_DEG;
        g.lon = wrapLon(here_lon + (ax + dx * u) / m_lon);
      }
    }
    if (len < 2) return g;
    const float LOOK = fmaxf(35, cell * 2);
    float x, y, x1, y1;
    along(g, 1e9f, x, y, &g.left);
    along(g, LOOK, x, y);
    g.ahead = atan2f(x, y);   // from where we are, so this also leads back to the route
    // the direction further on, compared to the direction at first
    float first = 0;
    for (float s = 0; s < g.left - LOOK / 2 && s < 3000; s += LOOK / 2) {
      along(g, s, x, y);
      along(g, s + LOOK, x1, y1);
      const float a = atan2f(x1 - x, y1 - y);
      if (s == 0) { first = a; continue; }
      const float d = remainderf(a - first, 6.28319f);
      if (fabsf(d) > 0.8f) {
        g.turn = d < 0 ? -1 : 1;
        g.turn_in = s + LOOK / 2;
        break;
      }
      first += d * 0.3f;   // follows bends
    }
    return g;
  }

private:
  static constexpr float M_DEG = 111320.0f;
  enum { OPEN, PATH, WATER, CAME_FROM, GOAL = CAME_FROM + 8, FLIP = 8 };   // of a square, 4 bits. FLIP is only used for drawing
  static const int QUEUES = 4;   // one for each cost, so they are always sorted
  static const uint32_t RESERVE = 8192;   // bytes that others can still get meanwhile

  uint8_t* grid = NULL;
  uint32_t* queue = NULL;
  int size = 0;
  uint16_t first[QUEUES], capacity[QUEUES];
  float mid_lat = 0, mid_lon = 0, m_lon = 1;

  static float wrapLon(float d) { return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }
  uint8_t get(int i) const { return grid[i >> 1] >> ((i & 1) * 4) & 15; }
  void set(int i, uint8_t v) { grid[i >> 1] = (grid[i >> 1] & (0xF0 >> ((i & 1) * 4))) | (v << ((i & 1) * 4)); }
  bool inside(int x, int y) const { return (unsigned)x < (unsigned)size && (unsigned)y < (unsigned)size; }

  void metres(float here_lat, float here_lon, int i, float& x, float& y) const {   // of a point of the route, from here
    x = wrapLon(lon[i] - here_lon) * m_lon;
    y = (lat[i] - here_lat) * M_DEG;
  }
  // The position after some more metres on the route, relative to where g is for. 'total': how far that was
  void along(const Guide& g, float s, float& x, float& y, float* total = NULL) const {
    const float here_lat = g.lat, here_lon = g.lon;
    x = y = 0;
    float sum = 0;
    for (int i = g.leg + 1; i < len; i++) {
      float bx, by;
      metres(here_lat, here_lon, i, bx, by);
      const float d = hypotf(bx - x, by - y);
      if (sum + d >= s && d > 0) {
        const float u = (s - sum) / d;
        x += (bx - x) * u;
        y += (by - y) * u;
        sum = s;
        break;
      }
      x = bx; y = by;
      sum += d;
    }
    if (total) *total = sum;
  }

  void drawLine(float x0, float y0, float x1, float y1, uint8_t v) {
    const int n = (int)ceilf(fmaxf(fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)), 1));
    const float dx = (x1 - x0) / n, dy = (y1 - y0) / n;
    for (int i = 0; i <= n; i++) {
      const int x = (int)floorf(x0 + dx * i), y = (int)floorf(y0 + dy * i);
      if (inside(x, y)) set(y * size + x, v);
    }
  }
  bool drawMap(const MapPack& pack, float lat0, float lon0, float lat1, float lon1) {
    for (int i = 0; i < pack.numAreas(); i++) {
      auto a = pack.area(i);
      // the layer that has both ends
      const float o0 = fmaxf(fabsf(lat0 - a->lat) / a->step_lat, fabsf(wrapLon(lon0 - a->lon)) / a->step_lon);
      const float o1 = fmaxf(fabsf(lat1 - a->lat) / a->step_lat, fabsf(wrapLon(lon1 - a->lon)) / a->step_lon);
      const float off = fmaxf(o0, o1);
      const int layer = off < pack.halfClose() ? MapPack::CLOSE : off < a->half_fine ? MapPack::FINE : -1;
      if (layer < 0) continue;

      const float half = size / 2, ox = half + wrapLon(a->lon - mid_lon) * m_lon / cell, oy = half - (a->lat - mid_lat) * M_DEG / cell;
      const float sx = a->step_lon * m_lon / cell, sy = a->step_lat * M_DEG / cell;
      for (int kind = MapPack::WATER; kind <= MapPack::TRAIL; kind++) {
        auto f = pack.features(a);
        for (uint32_t n = 0; n < a->num_features; n++, f++) {
          if (f->kind != kind || f->layer != layer) continue;
          if (ox + f->x1 * sx < 0 || ox + f->x0 * sx > size || oy - f->y0 * sy < 0 || oy - f->y1 * sy > size) continue;
          // bridges of motorways can be used too, but not as if they were for walking
          const uint8_t v = kind == MapPack::WATER ? WATER : kind == MapPack::MOTORWAY ? OPEN : PATH;
          int x, y, top = size, bottom = 0;
          for (int pass = 0; pass < (kind == MapPack::WATER ? 2 : 1); pass++) {
            const bool fill = kind == MapPack::WATER && pass == 0;
            MapPack::Reader r(pack, f);
            while (r.nextPart(x, y)) {
              float x0 = ox + x * sx, y0 = oy - y * sy;
              while (r.nextPoint(x, y)) {
                const float x1 = ox + x * sx, y1 = oy - y * sy;
                if (fill) flipRight(x0, y0, x1, y1, top, bottom); else drawLine(x0, y0, x1, y1, v);
                x0 = x1; y0 = y1;
              }
            }
            if (!fill) continue;
            for (int j = top; j < bottom; j++) {
              bool in = false;
              for (int k = j * size; k < (j + 1) * size; k++) {
                const uint8_t c = get(k);
                in ^= (c & FLIP) != 0;
                if (in) set(k, WATER); else if (c & FLIP) set(k, c & ~FLIP);
              }
            }
          }
        }
      }
      return true;
    }
    return false;
  }
  void flipRight(float x0, float y0, float x1, float y1, int& top, int& bottom) {   // from this edge on, for each row
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    if (y1 < 0 || y0 >= size || y0 == y1) return;
    const int from = y0 <= 0 ? 0 : (int)ceilf(y0), to = y1 > size ? size : (int)ceilf(y1);
    const float step = (x1 - x0) / (y1 - y0);
    for (int y = from; y < to; y++) {
      const float x = x0 + (y - y0) * step;
      const int i = x <= 0 ? 0 : (int)ceilf(x);
      if (i < size) set(y * size + i, get(y * size + i) ^ FLIP);
    }
    if (from < top) top = from;
    if (to > bottom) bottom = to;
  }

  // Dijkstra's algorithm. Steps on a path cost 5, or 7 if diagonal, else three times as much
  bool search(int x0, int y0, int x1, int y1) {
    static const int8_t DX[8] = { 1, 0, -1, 0, 1, -1, -1, 1 }, DY[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };   // k ^ 2 is the opposite
    static const uint8_t COST[QUEUES] = { 5, 7, 15, 21 };
    const uint32_t MASK = 0x3FFF;   // an entry: 14 bits of cost, 3 bits of direction, 15 bits for the square
    uint16_t head[QUEUES] = { 0 }, used[QUEUES] = { 0 };
    for (int j = -2; j <= 2; j++) {   // both ends may be a bit off the shore
      for (int i = -2; i <= 2; i++) {
        if (inside(x0 + i, y0 + j) && get((y0 + j) * size + x0 + i) == WATER) set((y0 + j) * size + x0 + i, OPEN);
        if (inside(x1 + i, y1 + j) && get((y1 + j) * size + x1 + i) == WATER) set((y1 + j) * size + x1 + i, OPEN);
      }
    }
    if (!inside(x0, y0) || !inside(x1, y1)) return false;
    const int start = y0 * size + x0;
    int at = y1 * size + x1;
    if (at == start) return false;
    uint32_t cost = 0;
    set(at, GOAL);
    while (at != start) {
      const int x = at % size, y = at / size;
      for (int k = 0; k < 8; k++) {
        const int nx = x + DX[k], ny = y + DY[k];
        if (!inside(nx, ny)) continue;
        const uint8_t v = get(ny * size + nx);
        if (v >= WATER) continue;
        if (k >= 4 && get(y * size + nx) == WATER && get(ny * size + x) == WATER) continue;   // not through a shore
        const int q = (v == PATH ? 0 : 2) + (k >= 4);
        if (used[q] == capacity[q]) { dropped++; continue; }
        queue[first[q] + (head[q] + used[q]++) % capacity[q]] = ((cost + COST[q]) & MASK) << 18 | (uint32_t)(k ^ 2) << 15 | (ny * size + nx);
      }
      uint32_t e = 0;
      do {   // the cheapest one that hasn't been reached yet
        int best = -1;
        uint32_t least = MASK + 1;
        for (int q = 0; q < QUEUES; q++) {
          if (used[q] == 0) continue;
          const uint32_t c = ((queue[first[q] + head[q]] >> 18) - cost) & MASK;
          if (c < least) { least = c; best = q; }
        }
        if (best < 0) return false;
        e = queue[first[best] + head[best]];
        head[best] = (head[best] + 1) % capacity[best];
        used[best]--;
        cost += least;
        at = e & 0x7FFF;
      } while (get(at) >= CAME_FROM);
      set(at, CAME_FROM + (e >> 15 & 7));
    }

    uint32_t steps = 0;   // what it would cost on paths only
    for (int i = start; get(i) != GOAL; ) {
      const int k = get(i) - CAME_FROM;
      steps += k >= 4 ? 7 : 5;
      i += DY[k] * size + DX[k];
    }
    if (cost > steps * 2.0f) return false;   // mostly not on the roads that we know, so it's as good as a guess

    // keep only the points that are needed
    for (float tolerance = 1.1f; ; tolerance *= 1.6f) {
      len = 0;
      addPoint(x0, y0);
      int ax = x0, ay = y0, px = x0, py = y0, i = start;
      float ref = 0, low = -9, high = 9;   // directions that pass close to all points since the last one
      bool open = true, fits = true;
      while (get(i) != GOAL && fits) {
        const int k = get(i) - CAME_FROM;
        i += DY[k] * size + DX[k];
        const int x = i % size, y = i / size;
        for (int again = 0; again < 2; again++) {
          const float d = hypotf(x - ax, y - ay), a = atan2f(y - ay, x - ax);
          if (d <= tolerance) break;
          const float w = asinf(tolerance / d);
          if (open) { ref = a; low = -w; high = w; open = false; break; }
          const float r = remainderf(a - ref, 6.28319f);
          if (r >= low && r <= high) { low = fmaxf(low, r - w); high = fminf(high, r + w); break; }
          fits = addPoint(px, py);
          ax = px; ay = py;
          open = true;
        }
        px = x; py = y;
      }
      if (fits && addPoint(px, py)) return true;
    }
  }
  bool addPoint(int x, int y) {
    if (len == MAX_POINTS) return false;
    lat[len] = mid_lat + (size / 2 - y - 0.5f) * cell / M_DEG;
    lon[len] = wrapLon(mid_lon + (x + 0.5f - size / 2) * cell / m_lon);
    len++;
    return true;
  }
};
