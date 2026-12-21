#pragma once

#include <stdint.h>
#include <string.h>

/*
  Background map, in its own area of the flash so that it can be replaced without touching the firmware.
  Files are made with docs/map_maker.html. All values are little endian:

    header     "MCM1", total size, CRC-32 of everything after it, version, number of areas,
               uint16 half the size of the close layer in steps, 14 bytes reserved
    areas      see Area
    features   see Feature
    data       each part of a feature: int16 x, int16 y, uint16 n, then n times int8 dx, int8 dy

  Coordinates are in steps from the centre of the area, x to the east and y to the north.
  Coarse features use steps that are 8 times larger. The close layer only covers the middle of an area.
  Symbols are features with a single position, at x0 and y0, and their data is a zero-terminated name. They come before
  all other features of an area, the most important ones first.
*/
class MapPack {
public:
  enum Kind { WATER, MOTORWAY, ROAD, STREET, TRAIL,
              PLACE = 16, SIGHT, TOWER, STADIUM, UNIVERSITY, PARK, BRIDGE, STATION, CASTLE, AIRPORT, PEAK, TRAIL_NAME };   // symbols
  enum Layer { FINE, COARSE, CLOSE };
  static const int COARSE_SCALE = 8;

  struct Area {
    float lat, lon;             // centre, in degrees
    float step_lat, step_lon;   // size of a step, in degrees
    uint16_t half_fine, half_coarse;   // half the size of the area, in steps
    uint32_t features, num_features;
    char name[20];
  };
  struct Feature {
    uint8_t kind, layer;
    uint16_t parts;
    uint32_t data;
    int16_t x0, y0, x1, y1;   // bounds
  };
  static_assert(sizeof(Area) == 48 && sizeof(Feature) == 16, "must match the file");

private:
  static const uint32_t HEADER_SIZE = 32;
  const uint8_t* _base = NULL;
  uint32_t _size = 0;
  int _num_areas = 0;
  uint16_t _half_close = 0;

  static uint32_t crc32(const uint8_t* p, uint32_t len) {
    uint32_t c = 0xFFFFFFFF;
    while (len--) {
      c ^= *p++;
      for (int i = 0; i < 8; i++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320UL : 0);
    }
    return ~c;
  }

public:
  // 'base' must be aligned to 4 bytes. Returns false if there's no valid map
  bool open(const uint8_t* base, uint32_t max_size) {
    _num_areas = 0;
    uint32_t head[3];
    uint16_t info[3];
    memcpy(head, base, 12);
    memcpy(info, base + 12, 6);
    if (memcmp(base, "MCM1", 4) != 0 || head[1] < HEADER_SIZE || head[1] > max_size || info[0] < 1 || info[0] > 2) return false;
    if (info[1] > (head[1] - HEADER_SIZE) / sizeof(Area) || crc32(base + 12, head[1] - 12) != head[2]) return false;

    _base = base;
    _size = head[1];
    for (int i = 0; i < info[1]; i++) {
      auto a = area(i);
      if ((a->features & 3) || a->features > _size || a->num_features > (_size - a->features) / sizeof(Feature)) return false;
    }
    _num_areas = info[1];
    _half_close = info[0] > 1 ? info[2] : 0;
    return true;
  }

  int numAreas() const { return _num_areas; }
  const Area* area(int i) const { return (const Area*)(_base + HEADER_SIZE) + i; }
  const Feature* features(const Area* a) const { return (const Feature*)(_base + a->features); }

  int halfClose() const { return _half_close; }
  const char* name(const Feature* symbol) const {
    const char* s = (const char*)_base + symbol->data;
    return symbol->data < _size && memchr(s, 0, _size - symbol->data) ? s : "";
  }

  // Walks the points of a feature
  class Reader {
    const uint8_t *p, *end;
    int x = 0, y = 0;
    uint16_t parts, left = 0;
  public:
    Reader(const MapPack& pack, const Feature* f)
      : p(pack._base + (f->data < pack._size ? f->data : pack._size)), end(pack._base + pack._size), parts(f->parts) { }

    bool nextPart(int& px, int& py) {
      if (parts == 0 || end - p < 6) return false;
      parts--;
      int16_t v[2];
      memcpy(v, p, 4);
      memcpy(&left, p + 4, 2);
      p += 6;
      px = x = v[0];
      py = y = v[1];
      return true;
    }
    bool nextPoint(int& px, int& py) {
      if (left == 0 || end - p < 2) return false;
      left--;
      px = x += (int8_t)*p++;
      py = y += (int8_t)*p++;
      return true;
    }
    bool atEnd() const { return left == 0; }   // of the part
  };
};
