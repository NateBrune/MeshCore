#pragma once

#include <stdio.h>
#include "MapCanvas.h"
#include "MapPack.h"
#include "MapRoute.h"
#include "MapHeading.h"
#include "map_symbols.h"

/*
  Map of the mesh, for screens of 128 x 64 pixels. Has three views:
    - map page: nodes and arriving packets, on top of a MapPack. A radar where there's no map
    - one node: how to get there, on the map or as a compass. And a closer look at where it is, or where we are,
      with streets, trails and names
    - idle show: full screen scenes for when nobody uses the device

  Doesn't depend on Arduino or the mesh, so that it can be tested on a computer. Times are in milliseconds,
  positions in degrees, the age of nodes in seconds.
*/
// Where you've walked, range test pings and the marked spot: only with the 2.0 tools, to keep the
// other builds as they were
#ifndef MAP_OVERLAY
  #if defined(UI_V2) && UI_V2
    #define MAP_OVERLAY 1
  #else
    #define MAP_OVERLAY 0
  #endif
#endif

class MapView {
public:
  enum { CRUMBS = 96, CRUMB_M = 20, MARKS = 48 };
  // What renderIdle() shows: the whole show, or one part of it for as long as it's up
  enum Saver : uint8_t { SAVER_SHOW, SAVER_RADAR, SAVER_TOUR, SAVER_LIVE, SAVER_NAMES, SAVER_CLOCK, SAVER_STATUS, SAVER_LIVE_RADAR,
                         SAVER_COUNT };   // SAVER_LIVE: on the map where there is one
  static const int MAX_NODES = 96;
  static const int NAMES_MAX = 5;   // names on the zoomed in radar
  static const int MAX_ROUTE = 12;
  // What a packet is, for what Live shows: all of them (0), or only one kind (setLiveFilter())
  enum PacketKind : uint8_t { PKT_OTHER, PKT_MESSAGE, PKT_ADVERT, PKT_KINDS };
#ifdef MAPVIEW_CHECK_TRAIL
  uint32_t trail_checks = 0, trail_mismatches = 0;   // radar trails and rings compared with how they were drawn, and those that differed
#endif

  struct Node {
    float lat, lon;
    float dist, dir;      // metres and radians (clockwise from north) from our own position
    uint32_t heard;       // seconds since the epoch
    uint8_t key[4];
    bool relay;           // can be part of a route
    bool fav;             // chosen in the app, shown as a star
    char name[28];
  };

  // A packet that was received, from its origin to us
  struct Route {
    float lat[MAX_ROUTE], lon[MAX_ROUTE];
    uint8_t len;          // 1 if only our own position is known
    uint8_t hops;         // including those that have no known position
    uint8_t kind;         // PacketKind, 2.0 only
    uint8_t bars;         // 1 to 4: how well we heard its last hop, 0 = not known. 2.0 only
    uint32_t start;
    char label[28];
  };

private:
  static constexpr float RAD = 0.01745329f;
  static constexpr float M_DEG = 111320.0f;   // metres per degree of latitude
  static const int PANEL = 58;                // width of the text on the map page
  static const uint32_t HOP_MS = 430, PULSE_MS = 650, TRAIL_MS = 1100;
  static const uint32_t STALE_SECS = 24 * 3600UL;

  struct Cam { float lat, lon, z; };          // z: natural logarithm of metres per pixel

  MapCanvas cv;
  MapPack pack;

  Node nodes[MAX_NODES];
  int num_nodes = 0;
  bool adding_far = false;

  bool have_me = false, have_heading = false;
  uint32_t anchor_at = 0;
  float speed = 0;            // metres per second, while there's a heading
  float me_lat = 0, me_lon = 0;
#if MAP_OVERLAY
  // where we've been: a point every CRUMB_M or so, the newest last
  float crumb_lat[CRUMBS], crumb_lon[CRUMBS];
  int crumb_head = 0, num_crumbs = 0;
  // range test results where they happened, and the marked spot
  struct Mark { float lat, lon; int8_t snr4; bool hit; };
  Mark marks[MARKS];
  int mark_head = 0, num_marks = 0;
  bool have_spot = false;
  float spot_lat = 0, spot_lon = 0;
#endif
  float anchor_lat = 0, anchor_lon = 0, heading = 0;
  uint32_t heading_at = 0;
  bool sure = true, gps_on = true;   // that we didn't turn around since then
  MapHeading motion;

  Cam cam = { 0, 0, 5 }, cam_from, cam_to = { 0, 0, 5 };
  uint32_t cam_start = 0, cam_time = 0;
  float cam_hop = 0;      // zooms out on the way to somewhere far
  bool cam_ready = false;

  uint32_t base[MapCanvas::H][4];   // rendered background and what it was rendered for
  uint32_t water[MapCanvas::H][4];  // the inner part of it, which is animated
  Cam base_cam = { 0, 0, 0 };
  int base_cx = -1;

  uint32_t sweep_ms = 4000;
  uint8_t saver = SAVER_SHOW;

  static const int MAX_ROUTES = 8;
  Route routes[MAX_ROUTES];
  int next_route = 0;
  uint32_t packets = 0;

  // A ping or trace that was started in the app. Stays until it's dismissed, or falls apart without an answer
  static const int MAX_TRACE = 20;
  static const uint32_t LEG_MS = 2200, FAIL_MS = 3200;
  struct TraceHop {
    uint8_t hash[4];
    uint8_t matches;      // contacts without a position that it could be
    bool known;           // where it is
    float lat, lon, snr;
    char name[24];
  };
  struct Trace {
    uint8_t state;
    uint8_t len, hops, hash_size;   // 'len' of all hops are stored
    uint32_t start, timeout, answered, took, failed;
    bool dismissed;       // else a late answer still shows
    float back;           // SNR of the answer
    TraceHop hop[MAX_TRACE];
  };
  Trace trace = {};

  // the way to the chosen node
  MapRoute route;
  MapRoute::Guide guide = {};
  uint8_t route_key[4];
  uint32_t route_at = 0;       // when it was last searched, 0 = never
  float route_lat = 0, route_lon = 0;     // where to
  float tried_lat = 0, tried_lon = 0;     // from where
  float guided_lat = 0, guided_lon = 0;

  // projection of the current frame
  bool radar = false;
  int cx = 64, cy = 32;
  float px_lon = 1, px_lat = 1;     // pixels per degree
  float radar_r = 31, radar_range = 1000, radar_rot = 0;
  bool radar_clip = false;   // leave out the nodes beyond the range
  bool radar_box = false;    // all of a rectangle, not a circle: far nodes go as far as its edges
  int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
  bool boxed() const { return MAP_OVERLAY && radar_box; }   // only the 2.0 screens have it
  // Pulls a point towards the middle until it's in the rectangle, 'margin' pixels from its edges
  void intoBox(float& x, float& y, int margin) const {
    const float dx = x - cx, dy = y - cy;
    float t = 1;
    if (dx > 0 && x > bx1 - margin) t = fminf(t, (bx1 - margin - cx) / dx);
    if (dx < 0 && x < bx0 + margin) t = fminf(t, (bx0 + margin - cx) / dx);
    if (dy > 0 && y > by1 - margin) t = fminf(t, (by1 - margin - cy) / dy);
    if (dy < 0 && y < by0 + margin) t = fminf(t, (by0 + margin - cy) / dy);
    x = cx + dx * t;
    y = cy + dy * t;
  }

  // names and symbols that fit on the current view
  struct Label { uint8_t kind; int16_t x, y, tx, ty; char text[18]; };
  static const int MAX_LABELS = 5;
  Label labels[MAX_LABELS];
  int num_labels = 0;
  Cam labels_cam = { 0, 0, -99 };
  int labels_cx = -1;
  uint32_t labels_at = 0;

  int zoom = 0;               // 0 = overview, 1 = in between, 2 = from us to the node, or our surroundings, 3 = close-up,
                              // 4 = close-up of us with the way to the node
  bool picked = false;        // something to zoom in on, also kept in the overview
  bool at_me = false;         // that's us, instead of a node
  bool trace_hidden = false;
  bool away = true;           // on another page, not just asleep
  bool radar_tab = false;     // the page without a map
  uint32_t entered_at = 0;
  float from_dist = 0;        // of the previous node, to count from
  uint8_t sel_key[4];
  uint32_t sel_at = 0;
  float likely_range = 0, clear_range = 0;   // how far our signal goes, in metres. 0 = not known
  bool miles = false;

  // ---- geometry

  static float wrapLon(float d) { return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }
  static float metresPerLon(float lat) { return M_DEG * fmaxf(0.05f, cosf(lat * RAD)); }

  // A flat map at the middle latitude nearby, the sphere when far (the flat map makes the far side of the
  // world up to 10 % farther than half the earth). The short way round, also across the date line
  static void vectorTo(float lat0, float lon0, float lat1, float lon1, float& dist, float& dir) {
    const float dl = wrapLon(lon1 - lon0);
    float dx = dl * metresPerLon((lat0 + lat1) / 2), dy = (lat1 - lat0) * M_DEG;
    dist = sqrtf(dx * dx + dy * dy);
    dir = atan2f(dx, dy);
#if MAP_OVERLAY
    if (dist < 50000) return;
    // haversine, and the direction to start in
    const float p0 = lat0 * RAD, p1 = lat1 * RAD, l = dl * RAD, c0 = cosf(p0), c1 = cosf(p1);
    const float sp = sinf((p1 - p0) / 2), sl = sinf(l / 2), h = sp * sp + c0 * c1 * sl * sl;
    dist = 2 * (M_DEG / RAD) * atan2f(sqrtf(h), sqrtf(fmaxf(1 - h, 0)));
    dir = atan2f(sinf(l) * c1, c0 * sinf(p1) - sinf(p0) * c1 * cosf(l));
#else
    dist = fminf(dist, 20015000);   // the other builds have no flash to spare: at most half the earth
#endif
  }

  void project(float lat, float lon, float& x, float& y) const {
    if (radar) {
      float d, a;
      vectorTo(me_lat, me_lon, lat, lon, d, a);
      d = (boxed() ? d / radar_range : fminf(d / radar_range, 1.0f)) * (radar_r - 3);
      x = cx + d * sinf(a - radar_rot);
      y = cy - d * cosf(a - radar_rot);
      if (boxed()) intoBox(x, y, 3);
    } else {
      x = cx + wrapLon(lon - cam.lon) * px_lon;
      y = cy - (lat - cam.lat) * px_lat;
    }
  }

  bool hasMap(float lat, float lon) const { return !radar_tab && covers(lat, lon); }
  bool covers(float lat, float lon) const {
    for (int i = 0; i < pack.numAreas(); i++) {
      auto a = pack.area(i);
      if (fabsf(lat - a->lat) < a->half_coarse * a->step_lat && fabsf(wrapLon(lon - a->lon)) < a->half_coarse * a->step_lon) return true;
    }
    return false;
  }

  // ---- camera

  struct Bounds {
    float a0 = 999, a1 = -999, b0 = 999, b1 = -999, ref = 0;
    bool any = false;
    void add(float lat, float lon) {
      if (!any) ref = lon;
      lon = ref + wrapLon(lon - ref);
      any = true;
      a0 = fminf(a0, lat); a1 = fmaxf(a1, lat);
      b0 = fminf(b0, lon); b1 = fmaxf(b1, lon);
    }
  };
  static Cam fit(const Bounds& b, int w, int h, float min_mpp) {
    float lat = (b.a0 + b.a1) / 2, lon = (b.b0 + b.b1) / 2;
    float m = fmaxf((b.a1 - b.a0) * M_DEG / h, (b.b1 - b.b0) * metresPerLon(lat) / w);
    return { lat, wrapLon(lon), logf(fmaxf(m, min_mpp)) };
  }
  Cam overview(int w, int h) const {   // us and the closest three quarters of all nodes
    Bounds b;
    if (have_me) b.add(me_lat, me_lon);
    int n = num_nodes < 4 ? num_nodes : (num_nodes * 3 + 3) / 4;
    for (int i = 0; i < n; i++) b.add(nodes[i].lat, nodes[i].lon);
    if (!b.any && pack.numAreas() > 0) return { pack.area(0)->lat, pack.area(0)->lon, logf(250) };
    return fit(b, w, h, 90);
  }
  Cam surroundingsOf(const Node* n) const {   // what's around us, or us and the node
    if (!n) return { me_lat + 4 * 45 / M_DEG, me_lon, logf(45) };
    Bounds box;
    if (have_me) box.add(me_lat, me_lon);
    box.add(n->lat, n->lon);
    if (hasRoute(n)) for (int i = 0; i < route.len; i++) box.add(route.lat[i], route.lon[i]);
    Cam c = fit(box, 46, 34, !have_me ? 40 : hasMap(n->lat, n->lon) ? 20 : 6);
    c.lat += 4 * expf(c.z) / M_DEG;   // the name is at the top
    return c;
  }
  // ---- the way to a node

  bool hasRoute(const Node* n) const {
    return n && have_me && route.len > 1 && memcmp(route_key, n->key, 4) == 0 && fabsf(route_lat - n->lat) + fabsf(wrapLon(route_lon - n->lon)) < 0.0005f;
  }
  static float between(float lat0, float lon0, float lat1, float lon1) {
    float dist, dir;
    vectorTo(lat0, lon0, lat1, lon1, dist, dir);
    return dist;
  }
  // Searches it when needed, and finds out where we are on it
  void updateRoute(const Node* n, uint32_t ms) {
    if (!n || !have_me || ms - sel_at < 900) return;   // not while the view still moves
    bool same = route_at != 0 && memcmp(route_key, n->key, 4) == 0 && fabsf(route_lat - n->lat) + fabsf(wrapLon(route_lon - n->lon)) < 0.0005f;
    if (same) {
      if (route.len > 1 && (guided_lat != me_lat || guided_lon != me_lon)) {
        guide = route.guide(me_lat, me_lon);
        guided_lat = me_lat; guided_lon = me_lon;
      }
      const bool lost = route.len > 1 ? guide.off > fmaxf(45, route.cell * 2) : between(tried_lat, tried_lon, me_lat, me_lon) > 100;
      // also when it can be more exact now
      const bool closer = route.len > 1 && route.cell > 12 && n->dist < 0.5f * between(tried_lat, tried_lon, n->lat, n->lon);
      if (!(lost || closer) || ms - route_at < 8000) return;
    }
    memcpy(route_key, n->key, 4);
    route_at = ms ? ms : 1;
    route_lat = n->lat; route_lon = n->lon;
    tried_lat = guided_lat = me_lat;
    tried_lon = guided_lon = me_lon;
    if (n->dist < 30 || !route.find(pack, me_lat, me_lon, n->lat, n->lon)) { route.len = 0; return; }
    guide = route.guide(me_lat, me_lon);
  }
  // From where we are. Gaps move along to show the direction
  void drawWay(uint32_t ms) {
    for (int pass = 0; pass < 2; pass++) {
      float x0, y0, x1, y1, done = 0;
      project(me_lat, me_lon, x0, y0);
      for (int i = guide.leg; i < route.len; i++) {
        if (i == guide.leg) project(guide.lat, guide.lon, x1, y1); else project(route.lat[i], route.lon[i], x1, y1);
        const int offset = 12000 - (int)(ms / 90 % 12) + (int)done;
        MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int k) {
          if (pass == 0) cv.rect(x - 1, y - 1, 4, 4, MapCanvas::CLEAR);
          else if ((offset + k) % 12 > 2) cv.rect(x, y, 2, 2);
        });
        done += fmaxf(fabsf(x1 - x0), fabsf(y1 - y0));
        x0 = x1; y0 = y1;
      }
    }
  }
  // Seconds until we're there
  float timeTo(const Node& n, uint32_t ms) const {
    const float way = hasRoute(&n) ? guide.left + guide.off : n.dist * 1.25f;
    return way / (headingKnown(ms) && speed > 0.7f ? speed : 1.35f);   // else as if walking
  }
  static void formatTime(char* s, size_t size, float secs) {
    const int m = (int)(secs / 60 + 0.5f);
    if (m < 1) snprintf(s, size, "1 min");
    else if (m < 100) snprintf(s, size, "%d min", m);
    else snprintf(s, size, "%d h", m / 60 > 999 ? 999 : (m + 30) / 60);
  }
  // What to do now, as we're moving
  const char* instruction(const Node& n) const {
    const float d = remainderf((hasRoute(&n) ? guide.ahead : n.dir) - heading, 6.28319f);
    return fabsf(d) < 0.45f ? "Straight" : fabsf(d) > 2.2f ? "Turn back" : d < 0 ? "Go left" : "Go right";
  }

  bool hasBetween(const Node* n) const {   // else it would look like the levels next to it
    const Cam c = surroundingsOf(n);
    return hasMap(c.lat, c.lon) && overview(50, 48).z - c.z > 0.7f;
  }
  void flyTo(const Cam& to, uint32_t ms, uint32_t time) {
    if (to.lat == cam_to.lat && to.lon == cam_to.lon && to.z == cam_to.z && cam_ready) return;
    cam_from = cam_ready ? cam : to;
    cam_to = to;
    cam_start = ms;
    cam_time = cam_ready ? time : 0;
    cam_ready = true;
    float dist, dir;
    vectorTo(cam_from.lat, cam_from.lon, to.lat, to.lon, dist, dir);
    float screens = dist / (expf(fmaxf(cam_from.z, to.z)) * 90);
    cam_hop = screens > 1 ? fminf(logf(screens) + 0.3f, 1.6f) : 0;
  }
  void moveCam(uint32_t ms) {
    float u = cam_time ? fminf((ms - cam_start) / (float)cam_time, 1.0f) : 1;
    if (u >= 1) { cam = cam_to; return; }
    float e = u < 0.5f ? 4 * u * u * u : 1 - powf(2 - 2 * u, 3) / 2;
    cam.lat = cam_from.lat + (cam_to.lat - cam_from.lat) * e;
    cam.lon = wrapLon(cam_from.lon + wrapLon(cam_to.lon - cam_from.lon) * e);
    cam.z = cam_from.z + (cam_to.z - cam_from.z) * e + cam_hop * sinf(e * 3.14159f);
  }
  void setProjection(int centre_x) {
    radar = false;
    cx = centre_x; cy = 32;
    float m = expf(cam.z);
    px_lat = M_DEG / m;
    px_lon = metresPerLon(cam.lat) / m;
  }

  // ---- background

  // Fills the area between lines: each line flips all pixels to the right of it
  static void fillEdge(uint32_t (*mask)[4], float x0, float y0, float x1, float y1, int& top, int& bottom) {
    if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    if (y1 < 0 || y0 >= MapCanvas::H || y0 == y1) return;
    int from = y0 <= 0 ? 0 : (int)ceilf(y0), to = y1 > MapCanvas::H ? MapCanvas::H : (int)ceilf(y1);
    float step = (x1 - x0) / (y1 - y0), x = x0 + (from - y0) * step;
    for (int y = from; y < to; y++, x += step) {
      int i = x <= 0 ? 0 : x >= MapCanvas::W ? MapCanvas::W : (int)ceilf(x);
      if (i < MapCanvas::W) mask[y][i >> 5] ^= 0x80000000UL >> (i & 31);
    }
    if (from < top) top = from;
    if (to > bottom) bottom = to;
  }

  static float ease(float u) { u = u < 0 ? 0 : u > 1 ? 1 : u; return 1 - (1 - u) * (1 - u) * (1 - u); }

  void drawBase(uint32_t ms) {
    if (base_cx != cx || base_cam.lat != cam.lat || base_cam.lon != cam.lon || base_cam.z != cam.z) renderBase();
    memcpy(cv.rows, base, sizeof(base));
    for (int y = 0; y < MapCanvas::H; y += 2) {   // waves
      int shift = (y / 2 * 5 + ((y & 2) ? ms / 260 : 800000 - ms / 340)) & 7;
      uint32_t w = 0xE0E0E0E0UL;
      if (shift) w = (w >> shift) | (w << (32 - shift));
      for (int i = 0; i < 4; i++) cv.rows[y][i] |= water[y][i] & w;
    }
  }

  void renderBase() {
    static uint32_t mask[MapCanvas::H][4];   // not on the stack, as that is small
    memset(mask, 0, sizeof(mask));
    cv.clear();

    const float mpp = expf(cam.z);
    int k = 0;   // counts pixels along lines, for dots
    for (int pass = MapPack::WATER; pass <= MapPack::TRAIL; pass++) {
      if ((pass >= MapPack::ROAD && mpp > 125) || (pass == MapPack::MOTORWAY && mpp > (num_nodes > 30 ? 180 : 900))) break;
      for (int i = 0; i < pack.numAreas(); i++) {
        auto a = pack.area(i);
        float off = fmaxf(fabsf(cam.lat - a->lat) / a->step_lat, fabsf(wrapLon(cam.lon - a->lon)) / a->step_lon);   // in steps
        int layer = mpp < 30 && off < pack.halfClose() - 100 ? MapPack::CLOSE : mpp < 150 && off < a->half_fine ? MapPack::FINE : MapPack::COARSE;
        float ax = cx + wrapLon(a->lon - cam.lon) * px_lon, ay = cy - (a->lat - cam.lat) * px_lat;
        float sx = a->step_lon * px_lon, sy = a->step_lat * px_lat;
        if (layer == MapPack::COARSE) { sx *= MapPack::COARSE_SCALE; sy *= MapPack::COARSE_SCALE; }

        auto f = pack.features(a);
        for (uint32_t n = 0; n < a->num_features; n++, f++) {
          if (f->kind != pass || f->layer != layer) continue;
          if (ax + f->x1 * sx < -1 || ax + f->x0 * sx > MapCanvas::W || ay - f->y0 * sy < -1 || ay - f->y1 * sy > MapCanvas::H) continue;

          int top = MapCanvas::H, bottom = 0, x, y;
          MapPack::Reader r(pack, f);
          while (r.nextPart(x, y)) {
            float x0 = ax + x * sx, y0 = ay - y * sy;
            while (r.nextPoint(x, y)) {
              float x1 = ax + x * sx, y1 = ay - y * sy;
              // most edges are tiny when zoomed out
              if (fabsf(x1 - x0) < 0.5f && fabsf(y1 - y0) < 0.5f && !r.atEnd()) continue;
              if (pass == MapPack::WATER) {
                fillEdge(mask, x0, y0, x1, y1, top, bottom);
                cv.line(x0, y0, x1, y1);   // so that narrow rivers don't vanish
              } else {
                drawRoad(pass, mpp, x0, y0, x1, y1, k);
              }
              x0 = x1; y0 = y1;
            }
          }
          for (int j = top; j < bottom; j++) {
            uint32_t carry = 0;
            for (int w = 0; w < 4; w++) {
              uint32_t v = mask[j][w];
              mask[j][w] = 0;
              v ^= v >> 1; v ^= v >> 2; v ^= v >> 4; v ^= v >> 8; v ^= v >> 16;
              v ^= carry;
              cv.rows[j][w] |= v;
              carry = (v & 1) ? 0xFFFFFFFF : 0;
            }
          }
        }
      }
      if (pass == MapPack::WATER) splitWater();
    }
    memcpy(base, cv.rows, sizeof(base));
    base_cam = cam;
    base_cx = cx;
    rings_r = -1;   // 'water' has the map's now
  }

  // The more important, the more solid
  void drawRoad(int kind, float mpp, float x0, float y0, float x1, float y1, int& k) {
    bool wide = kind == MapPack::MOTORWAY && mpp < 30;
    MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int) {
      k++;
      for (int j = -1; j <= 1; j++) {   // bridges stay visible
        for (int i = -1; i <= 1; i++) {
          if ((unsigned)(x + i) < MapCanvas::W && (unsigned)(y + j) < MapCanvas::H) water[y + j][(x + i) >> 5] &= ~(0x80000000UL >> ((x + i) & 31));
        }
      }
      bool on = kind == MapPack::MOTORWAY ? mpp < 110 || (k & 1) : kind == MapPack::ROAD ? mpp < 30 || (k & 1)
              : kind == MapPack::STREET ? (k & 1) : k % 5 < 2;
      if (on) cv.pixel(x, y);
      if (wide) { cv.pixel(x + 1, y); cv.pixel(x, y + 1); cv.pixel(x + 1, y + 1); }
    });
  }

  // Only the shore is drawn now, the inside is kept for drawBase()
  void splitWater() {
    const uint32_t ALL = 0xFFFFFFFF;
    for (int y = 0; y < MapCanvas::H; y++) {
      const uint32_t* row = cv.rows[y];
      for (int w = 0; w < 4; w++) {
        uint32_t left = (row[w] >> 1) | (w > 0 ? row[w - 1] << 31 : 0x80000000UL);
        uint32_t right = (row[w] << 1) | (w < 3 ? row[w + 1] >> 31 : 1);
        uint32_t above = y > 0 ? cv.rows[y - 1][w] : ALL, below = y + 1 < MapCanvas::H ? cv.rows[y + 1][w] : ALL;
        water[y][w] = row[w] & left & right & above & below;
      }
    }
    for (int y = 0; y < MapCanvas::H; y++) {
      for (int w = 0; w < 4; w++) cv.rows[y][w] &= ~water[y][w];
    }
  }

  // ---- names and symbols, only when zoomed in

  struct Box { int16_t x0, y0, x1, y1; };

  static int tinyWidth(const char* s) { return MapCanvas::textWidth(font_tiny, s) - 1; }

  // Capitals, without the less interesting words, at most 'width' pixels
  static void shorten(char* dest, size_t size, const char* src, int width) {
    if (strncmp(src, "University of ", 14) == 0) src += 14;
    if (strncmp(src, "The ", 4) == 0) src += 4;
    size_t n = 0;
    bool cut = false;
    for (; *src; src++) {
      if (n == size - 1) { cut = true; break; }
      char c = *src >= 'a' && *src <= 'z' ? *src - 32 : *src;
      dest[n++] = c;
      dest[n] = 0;
      if (tinyWidth(dest) > width) { dest[--n] = 0; cut = true; break; }
    }
    if (cut && *src != ' ') {   // not in the middle of a word, unless it's the first
      char* p = strrchr(dest, ' ');
      if (p) *p = 0;
    }
    static const char* const weak[] = { " OF", " OF THE", " THE", " AND", " AT", " &", " DE", " LA", " -" };
    for (auto w : weak) {
      size_t len = strlen(w);
      n = strlen(dest);
      if (cut && n > len && strcmp(dest + n - len, w) == 0) dest[n - len] = 0;
    }
    for (n = strlen(dest); n > 0 && (dest[n - 1] == ' ' || dest[n - 1] == '-'); ) dest[--n] = 0;
    static const char* const vague[] = { "NORTH", "SOUTH", "EAST", "WEST", "NORTHEAST", "NORTHWEST", "SOUTHEAST", "SOUTHWEST",
                                         "UPPER", "LOWER", "NEW", "OLD", "CENTER", "UNIVERSITY" };
    for (auto v : vague) {   // these alone don't say much
      if (cut && strcmp(dest, v) == 0) dest[0] = 0;
    }
  }

  // Chooses what fits between everything else
  void placeLabels(const Box& view, int max, const char* skip, uint32_t ms) {
    if (labels_cx == cx && labels_cam.lat == cam.lat && labels_cam.lon == cam.lon && labels_cam.z == cam.z) return;
    labels_cam = cam;
    labels_cx = cx;
    labels_at = ms;
    num_labels = 0;

    Box taken[24 + 2 * MAX_LABELS];
    int n = 0;
    auto block = [&](float lat, float lon, int r) {
      float x, y;
      project(lat, lon, x, y);
      if (n < 24 && x > -8 && x < MapCanvas::W + 8 && y > -8 && y < MapCanvas::H + 8) {
        taken[n++] = { (int16_t)(x - r), (int16_t)(y - r), (int16_t)(x + r), (int16_t)(y + r) };
      }
    };
    taken[n++] = { 98, 52, 128, 64 };   // scale
    if (have_me) block(me_lat, me_lon, 5);
    const Node* sel = selected();
    for (int i = 0; i < num_nodes; i++) block(nodes[i].lat, nodes[i].lon, &nodes[i] == sel ? 9 : nodes[i].fav ? 5 : 4);
    auto isFree = [&](const Box& b) {
      if (b.x0 < view.x0 || b.x1 > view.x1 || b.y0 < view.y0 || b.y1 > view.y1) return false;
      for (int i = 0; i < n; i++) {
        if (b.x0 <= taken[i].x1 && b.x1 >= taken[i].x0 && b.y0 <= taken[i].y1 && b.y1 >= taken[i].y0) return false;
      }
      return true;
    };

    for (int i = 0; i < pack.numAreas(); i++) {
      auto a = pack.area(i);
      auto f = pack.features(a);
      for (uint32_t k = 0; k < a->num_features && f->kind >= MapPack::PLACE && num_labels < max; k++, f++) {
        float px, py;
        project(a->lat + f->y0 * a->step_lat, a->lon + f->x0 * a->step_lon, px, py);
        if (px < view.x0 || px > view.x1 || py < view.y0 || py > view.y1 || f->kind > MapPack::TRAIL_NAME) continue;
        if (f->kind == MapPack::TRAIL_NAME && expf(cam.z) >= 30) continue;   // only together with the trails
        const char* name = pack.name(f);
        Label& l = labels[num_labels];
        l.kind = f->kind;
        l.x = (int)lroundf(px); l.y = (int)lroundf(py);
        shorten(l.text, sizeof(l.text), name, 58);
        if (skip && strcmp(name, skip) == 0) l.text[0] = 0;
        bool twice = false;
        for (int j = 0; j < num_labels; j++) twice |= l.text[0] && strcmp(labels[j].text, l.text) == 0;
        if (twice) continue;

        const int16_t w = l.text[0] ? tinyWidth(l.text) : 0, x = l.x, y = l.y;
        if (hasGlyph(l.kind)) {
          Box g = { (int16_t)(x - 4), (int16_t)(y - 4), (int16_t)(x + 4), (int16_t)(y + 4) };
          if (!isFree(g)) continue;
          const Box at[4] = { { (int16_t)(x + 6), (int16_t)(y - 2), 0, 0 }, { (int16_t)(x - 5 - w), (int16_t)(y - 2), 0, 0 },
                              { (int16_t)(x - w / 2), (int16_t)(y + 6), 0, 0 }, { (int16_t)(x - w / 2), (int16_t)(y - 10), 0, 0 } };
          bool fits = false;
          for (int j = 0; j < 4 && w > 0 && !fits; j++) {
            Box t = { (int16_t)(at[j].x0 - 1), (int16_t)(at[j].y0 - 1), (int16_t)(at[j].x0 + w), (int16_t)(at[j].y0 + 5) };
            if (!isFree(t)) continue;
            fits = true;
            l.tx = at[j].x0; l.ty = at[j].y0;
            taken[n++] = t;
          }
          if (!fits && w > 0) continue;   // symbols alone don't say much
          taken[n++] = g;
        } else {
          l.tx = x - w / 2; l.ty = y - 2;
          if (l.tx <= view.x0) l.tx = view.x0 + 1;   // names can move a bit
          if (l.tx + w > view.x1) l.tx = view.x1 - w;
          Box t = { (int16_t)(l.tx - 1), (int16_t)(l.ty - 1), (int16_t)(l.tx + w), (int16_t)(l.ty + 5) };
          if (w == 0 || !isFree(t)) continue;
          taken[n++] = t;
        }
        num_labels++;
      }
    }
  }
  static bool hasGlyph(int kind) { return kind > MapPack::PLACE && kind < MapPack::TRAIL_NAME; }

  void drawSymbol(int kind, int x, int y) {   // around the given centre
    const uint8_t* g = map_symbols[kind - MapPack::SIGHT];
    cv.disc(x, y, 5.1f, MapCanvas::CLEAR);
    for (int j = 0; j < 7; j++) {
      for (int i = 0; i < 7; i++) {
        if (g[j] & (0x40 >> i)) cv.pixel(x - 3 + i, y - 3 + j);
      }
    }
  }
  void drawLabels(uint32_t ms) {   // one after the other, letter by letter
    for (int i = 0; i < num_labels; i++) {
      const Label& l = labels[i];
      int age = (int)(ms - labels_at) - i * 140;
      if (age < 0) break;
      if (hasGlyph(l.kind)) drawSymbol(l.kind, l.x, l.y);
      if (!l.text[0]) continue;
      char s[sizeof(l.text)];
      strcpy(s, l.text);
      if (age / 30 < (int)strlen(s)) s[age / 30] = 0;
      if (!s[0]) continue;
      cv.rect(l.tx - 1, l.ty - 1, tinyWidth(s) + 2, 7, MapCanvas::CLEAR);
      cv.text(font_tiny, l.tx, l.ty + 5, s);
    }
  }
  bool arrived(uint32_t ms) const { return ms - cam_start >= cam_time; }

  // A bar with a round length, at the bottom right
  void drawScale() {
    static const uint16_t feet[] = { 200, 500, 1000, 2000 }, metres[] = { 50, 100, 200, 500 }, large[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500 };
    const float mpp = expf(cam.z), unit = miles ? 1609.34f : 1000;
    char s[12] = "";
    float len = 0;
    for (auto v : miles ? feet : metres) {
      float m = miles ? v * 0.3048f : v;
      if (m / mpp <= 27) { len = m; snprintf(s, sizeof(s), miles ? "%d FT" : "%d M", v); }
    }
    for (auto v : large) {
      if (v * unit / mpp <= 27) { len = v * unit; snprintf(s, sizeof(s), miles ? "%d MI" : "%d KM", v); }
    }
    if (len == 0) return;
    int w = (int)lroundf(len / mpp), t = tinyWidth(s), n = w + 1 > t ? w + 1 : t;
    cv.rect(125 - n, 53, n + 3, 11, MapCanvas::CLEAR);
    cv.text(font_tiny, 127 - t, 59, s);
    cv.rect(126 - w, 62, w + 1, 1);
    cv.pixel(126 - w, 61);
    cv.pixel(126, 61);
  }

  // Corners that snap onto something and then pulse
  void drawFrame(int x, int y, uint32_t age) {
    int r = 6 + (int)lroundf(16 * (1 - ease(age / 380.0f))) + (age > 700 && (age / 450) % 2);
    for (int sx = -1; sx <= 1; sx += 2) {
      for (int sy = -1; sy <= 1; sy += 2) {
        for (int i = 0; i < 3; i++) {
          cv.pixel(x + sx * (r - i), y + sy * r);
          cv.pixel(x + sx * r, y + sy * (r - i));
        }
      }
    }
  }

  // ---- things on the map

  // ---- how far our signal goes

  static constexpr float MY_HEIGHT = 2, THEIR_HEIGHT = 10, ANTENNAS = 3, MARGIN = 10;
  static constexpr float THEIR_POWER = 22;    // dBm, packets don't tell
  static const int MAX_HEARD = 24;

  // A node that's in direct contact with us. What gets lost on the way: of its signal, and of ours if it told us, else 0
  struct Heard {
    uint8_t key[4];
    float loss, our_loss, dist;
    uint32_t at;
    float best() const { return our_loss > 0 ? our_loss : loss; }   // it's about the same both ways
    bool sameplace(float d) const { return fabsf(d - dist) < fmaxf(0.2f * dist, 50); }
  };
  Heard heard[MAX_HEARD];
  int num_heard = 0;
  float radio_freq = 0, radio_power = 0, noise = 0, budget = 0, snr_limit = -7.5f;
  float surroundings = 0;                     // how much more gets lost here than in the model, in dB

  const Heard* findHeard(const uint8_t* key) const {
    for (int i = 0; i < num_heard; i++) {
      if (memcmp(heard[i].key, key, 4) == 0) return &heard[i];
    }
    return NULL;
  }
  const Node* findRelay(const uint8_t* hash, int hash_size) const {   // NULL if there are several
    const Node* found = NULL;
    for (int i = 0; i < num_nodes; i++) {
      if (!nodes[i].relay || memcmp(nodes[i].key, hash, hash_size < 4 ? hash_size : 4) != 0) continue;
      if (found) return NULL;
      found = &nodes[i];
    }
    return found;
  }
  const Node* closestRelay(const uint8_t* hash, int hash_size, bool known, float lat, float lon) const {   // to the given place
    const Node* best = NULL;
    float least = 200000;   // no hop is that long
    for (int i = 0; i < num_nodes; i++) {
      if (!nodes[i].relay || memcmp(nodes[i].key, hash, hash_size < 4 ? hash_size : 4) != 0) continue;
      float d = 0, a;
      if (known) vectorTo(lat, lon, nodes[i].lat, nodes[i].lon, d, a);
      if (d < least) { least = d; best = &nodes[i]; }
    }
    return best;
  }
  static float modelSlope() { return 44.9f - 6.55f * log10f(THEIR_HEIGHT); }   // dB for 10 times the distance
  float modelLoss(float metres) const {
    const float lf = log10f(radio_freq), sub = log10f(radio_freq / 28);
    return 69.55f + 26.16f * lf - 13.82f * log10f(THEIR_HEIGHT) - ((1.1f * lf - 0.7f) * MY_HEIGHT - (1.56f * lf - 0.8f))
           - 2 * sub * sub - 5.4f + modelSlope() * log10f(metres / 1000);
  }
  float freeSpaceLoss(float metres) const { return 32.45f + 20 * log10f(radio_freq) + 20 * log10f(fmaxf(metres, 10) / 1000); }
  float lossTo(const Heard& h, float dist) const {   // also after moving
    return h.best() + (h.sameplace(dist) ? 0 : modelSlope() * log10f(fmaxf(dist, 10) / fmaxf(h.dist, 10)));
  }
  bool hearsUs(const Heard& h, float dist) const { return budget - lossTo(h, dist) >= 3; }   // with 3 dB to spare
  void updateReach() {
    if (radio_freq == 0) return;
    const float loss = budget + ANTENNAS - MARGIN;
    likely_range = 1000 * powf(10, (loss - surroundings - modelLoss(1000)) / modelSlope());
    clear_range = powf(10, (loss + 20 * log10f(MY_HEIGHT * THEIR_HEIGHT)) / 40);
    clear_range = fminf(clear_range, 4120 * (sqrtf(MY_HEIGHT) + sqrtf(THEIR_HEIGHT)));
    for (int i = 0; i < num_heard; i++) {
      if (hearsUs(heard[i], heard[i].dist)) clear_range = fmaxf(clear_range, heard[i].dist);
    }
    likely_range = fminf(likely_range, clear_range);
  }
  // The entry for a node that this got lost on the way to or from, NULL if that can't be
  Heard* entryFor(const Node& n, float loss, uint32_t ms) {
    if (!have_me || radio_freq == 0) return NULL;
    if (!(loss > freeSpaceLoss(n.dist) - 10) || loss > 200) return NULL;   // it's another node or its position is wrong
    Heard* h = (Heard*)findHeard(n.key);
    if (!h || !h->sameplace(n.dist)) {
      if (!h && num_heard < MAX_HEARD) h = &heard[num_heard++];
      if (!h) {
        h = &heard[0];
        for (auto& o : heard) if ((int32_t)(o.at - h->at) < 0) h = &o;   // the oldest
      }
      memcpy(h->key, n.key, 4);
      h->loss = loss;
      h->our_loss = 0;
    }
    h->dist = n.dist;
    h->at = ms;
    return h;
  }
  void measure(const Node& n, float rssi, float snr, uint32_t ms) {   // we received it
    const float loss = THEIR_POWER - (rssi - 10 * log10f(1 + powf(10, -snr / 10)));   // RSSI includes the noise
    Heard* h = entryFor(n, loss, ms);
    if (!h) return;
    h->loss += 0.25f * (loss - h->loss);
    learn();
  }
  void learn() {
    // the median, so that a few odd ones don't matter. The fewer there are, the more the model counts
    float sorted[MAX_HEARD];
    int n = 0;
    for (int i = 0; i < num_heard; i++) {
      if (heard[i].dist < 200) continue;   // too close for the model
      const float v = heard[i].best() - (modelLoss(heard[i].dist) - ANTENNAS);
      int j = n++;
      for (; j > 0 && sorted[j - 1] > v; j--) sorted[j] = sorted[j - 1];
      sorted[j] = v;
    }
    const float median = n > 0 ? (sorted[(n - 1) / 2] + sorted[n / 2]) / 2 : 0;
    surroundings = fmaxf(-25, fminf(25, median * n / (n + 2)));
    updateReach();
  }

  void nameHop(TraceHop& h, const char* name) {   // or its hash
    h.name[0] = 0;
    if (name) cleanName(h.name, sizeof(h.name), name);
    if (h.name[0]) return;
    for (int i = 0; i < trace.hash_size; i++) snprintf(h.name + i * 2, 3, "%02X", (unsigned)h.hash[i]);
  }
  void drawBars(int x, int y, int bars, uint32_t age) {
    for (int i = 0; i < 4; i++) {
      const int h = i < bars && age > 150 + i * 90u ? 3 + i * 4 / 3 : 1;
      cv.rect(x + i * 3, y - h, 2, h);
    }
  }
  void drawSignal(const Node& n, uint32_t age) {   // of ours, there
    bool known;
    const float dbm = signalAt(n, known);
    if (dbm == 0) return;
    drawBars(0, 49, signalBars(dbm), age);
    char s[8];
    snprintf(s, sizeof(s), "%d", (int)lroundf(fmaxf(dbm, -199)));
    int x = cv.text(font_small, 14, 49, s);
    x = cv.text(font_tiny, x + 1, 49, "DBM");
    if (!known) cv.text(font_small, x + 1, 49, "?");
  }

  // A ping that goes as far as our signal, to scale. There are fewer dots where it needs a clear view, and a faint
  // ring stays where that starts
  void drawReach(int px, int py, uint32_t ms) {
    const uint32_t PING_MS = 1800;
    const uint32_t t = ms % 3600;
    if (clear_range == 0) {
      if (t < 900) cv.circle(px, py, 4 + ease(t / 900.0f) * 6, MapCanvas::SET, 2);
      return;
    }
    const float scale = radar ? (radar_r - 3) / radar_range : expf(-cam.z);   // pixels per metre
    const float dx = px > MapCanvas::W - px ? px : MapCanvas::W - px, dy = py > MapCanvas::H - py ? py : MapCanvas::H - py;
    const float limit = radar ? radar_r : hypotf(dx, dy);   // nothing to see beyond that
    const float likely = likely_range * scale;
    if (!radar && likely > 7 && likely < limit) cv.circle(px, py, likely, MapCanvas::SET, 3);
    if (t < PING_MS) {
      const float r = 4 + ease(t / (float)PING_MS) * fmaxf(clear_range * scale - 4, 3);
      if (r < limit) cv.circle(px, py, r, MapCanvas::SET, r <= likely ? 1 : 3);
    }
  }
  void drawMe(uint32_t ms, bool reach = true) {
    if (!have_me) return;
    float x, y;
    project(me_lat, me_lon, x, y);
    int px = (int)lroundf(x), py = (int)lroundf(y);
    if (reach) drawReach(px, py, ms);
    cv.disc(px, py, 4.5f, MapCanvas::CLEAR);
    if (headingKnown(ms) && sure) {   // points ahead
      const float a = heading - (radar ? radar_rot : 0), s = sinf(a), c = cosf(a);
      for (int pass = 0; pass < 2; pass++) {
        for (int j = -9; j <= 9; j++) {
          for (int i = -9; i <= 9; i++) {
            const float ahead = i * s - j * c, side = fabsf(i * c + j * s);
            if (pass == 0 ? ahead > 2 && ahead < 9.5f && side < (9.5f - ahead) * 0.6f + 1.2f
                          : ahead > 4.4f && ahead < 8.5f && side <= (8.5f - ahead) * 0.6f + 0.2f) {
              cv.pixel(px + i, py + j, pass ? MapCanvas::SET : MapCanvas::CLEAR);
            }
          }
        }
      }
    }
    cv.disc(px, py, 3.2f);
    cv.disc(px, py, 2.3f, MapCanvas::CLEAR);
    cv.disc(px, py, 1);
  }
  void drawStar(int x, int y, bool small, bool hollow) {   // around the given centre
    static const uint8_t large_star[7] = { 0x08, 0x08, 0x7F, 0x3E, 0x1C, 0x36, 0x22 }, small_star[5] = { 0x04, 0x04, 0x1F, 0x0E, 0x0A };
    const uint8_t* g = small ? small_star : large_star;
    const int n = small ? 5 : 7, r = n / 2;
    for (int pass = 0; pass < 2; pass++) {   // the outline first
      for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
          if (!(g[j] >> (n - 1 - i) & 1)) continue;
          if (pass == 0) cv.rect(x - r + i - 1, y - r + j - 1, 3, 3, MapCanvas::CLEAR);
          else cv.pixel(x - r + i, y - r + j);
        }
      }
    }
    if (hollow) cv.rect(x - (small ? 0 : 1), y, small ? 1 : 3, 1, MapCanvas::CLEAR);
  }
  void drawNode(const Node& n, uint32_t now, bool selected, bool small) {
    float x, y;
    project(n.lat, n.lon, x, y);
    if (x < -6 || x > MapCanvas::W + 6 || y < -6 || y > MapCanvas::H + 6) return;
    int px = (int)lroundf(x), py = (int)lroundf(y);
    bool stale = now > n.heard + STALE_SECS;
    if (n.fav) {
      if (selected) cv.disc(px, py, 5, MapCanvas::CLEAR);
      drawStar(px, py, small, stale);
    } else if (selected) {
      cv.disc(px, py, 5, MapCanvas::CLEAR);
      cv.disc(px, py, 3.2f);
      if (stale) cv.disc(px, py, 1.5f, MapCanvas::CLEAR);
    } else if (small) {
      cv.rect(px - 1, py - 1, 4, 4, MapCanvas::CLEAR);
      cv.rect(px, py, 2, 2);
      if (stale) cv.pixel(px + 1, py + 1, MapCanvas::CLEAR);
    } else {
      cv.disc(px, py, 2.3f, MapCanvas::CLEAR);
      cv.disc(px, py, 1.5f);
      if (stale) cv.pixel(px, py, MapCanvas::CLEAR);
    }
  }
#if MAP_OVERLAY
  // A line of dashes 'on' pixels long, 'off' apart; solid if 'off' is 0. Roads are dotted: this isn't
  void dashed(float x0, float y0, float x1, float y1, int on, int off, int& phase) {
    const float len = hypotf(x1 - x0, y1 - y0);
    if (len > 600) return;   // far off: not worth it
    const int n = (int)ceilf(len);
    for (int i = 0; i <= n; i++, phase++) {
      if (off && phase % (on + off) >= on) continue;
      const float f = n ? (float)i / n : 0;
      cv.pixel((int)lroundf(x0 + (x1 - x0) * f), (int)lroundf(y0 + (y1 - y0) * f));
    }
  }
  // Under the nodes: where we've walked, fainter the longer ago; range test pings; the spot
  void drawOverlay() {
    float x, y, px = 0, py = 0;
    int phase = 0;
    for (int i = 0; i < num_crumbs; i++) {
      const int k = (crumb_head - num_crumbs + i + CRUMBS) % CRUMBS;
      project(crumb_lat[k], crumb_lon[k], x, y);
      const int age = num_crumbs - 1 - i;   // 0: the newest: solid, then dashes further apart
      if (i > 0 && hypotf(x - px, y - py) < 60) dashed(px, py, x, y, age < 24 ? 1 : 3, age < 24 ? 0 : age < 60 ? 2 : 4, phase);
      px = x; py = y;
    }
    if (num_crumbs && have_me) {   // and on to where we are
      project(me_lat, me_lon, x, y);
      if (hypotf(x - px, y - py) < 60) dashed(px, py, x, y, 1, 0, phase);
    }
    for (int i = 0; i < num_marks; i++) {
      const Mark& m = marks[(mark_head - num_marks + i + MARKS) % MARKS];
      project(m.lat, m.lon, x, y);
      const int mx = (int)lroundf(x), my = (int)lroundf(y);
      if (mx < -4 || mx > 131 || my < -4 || my > 67) continue;
      if (m.hit) {   // bigger, the better it was heard
        const float snr = m.snr4 / 4.0f, r = snr > 5 ? 3 : snr > -5 ? 2.4f : 1.8f;
        cv.disc(mx, my, r + 0.7f, MapCanvas::CLEAR);   // a thin edge: the trail runs through them
        cv.disc(mx, my, r);
      } else {   // a miss: a small cross
        cv.rect(mx - 2, my - 2, 5, 5, MapCanvas::CLEAR);
        for (int d = -1; d <= 1; d++) { cv.pixel(mx + d, my + d); cv.pixel(mx + d, my - d); }
      }
    }
    if (have_spot) {   // a pin, its point on the spot
      project(spot_lat, spot_lon, x, y);
      const int sx = (int)lroundf(x), sy = (int)lroundf(y);
      cv.rect(sx - 4, sy - 10, 9, 9, MapCanvas::CLEAR);
      cv.rect(sx - 2, sy - 9, 5, 1); cv.rect(sx - 3, sy - 8, 7, 3); cv.rect(sx - 2, sy - 5, 5, 1);
      cv.rect(sx - 1, sy - 4, 3, 1); cv.rect(sx, sy - 3, 1, 3);
      cv.pixel(sx, sy - 7, MapCanvas::CLEAR);
    }
  }

#endif

  void drawNodes(uint32_t ms, uint32_t now, const Node* selected, bool reach = true) {
#if MAP_OVERLAY
    if (!idle_on) drawOverlay();   // the show keeps to the mesh
#endif
    bool small = num_nodes > 30;
    // on opening the page, they appear when a wave from us reaches them
    const uint32_t age = ms - entered_at;
    const bool opening = !idle_on && zoom == 0 && age < 1500;
    const float wave = age * 0.085f;
    float x0 = cx, y0 = cy, x, y;
    if (have_me) project(me_lat, me_lon, x0, y0);
    if (opening) cv.circle((int)lroundf(x0), (int)lroundf(y0), wave, MapCanvas::FLIP, 2);
    for (int k = 2 * num_nodes - 1; k >= 0; k--) {   // favorites after all others, to be on top
      const int i = k % num_nodes;
      if (&nodes[i] == selected || nodes[i].fav != (k < num_nodes)) continue;
      if (opening) {
        project(nodes[i].lat, nodes[i].lon, x, y);
        float past = wave - hypotf(x - x0, y - y0);
        if (past < 0) continue;
        if (past < 14) { cv.disc((int)lroundf(x), (int)lroundf(y), 3.2f - past * 0.1f); continue; }
      }
      drawNode(nodes[i], now, false, small);
    }
    drawMe(ms, reach);
    if (selected) drawNode(*selected, now, true, false);
  }

  void drawPulse(float lat, float lon, uint32_t age, float size) {
    if (age >= PULSE_MS) return;
    float x, y;
    project(lat, lon, x, y);
    cv.circle((int)lroundf(x), (int)lroundf(y), 3 + size * age / PULSE_MS, MapCanvas::FLIP);
  }

  // A bright head with a tail that jumps from node to node
  void drawRoute(const Route& r, uint32_t age) {
    for (int i = 0; i < r.len; i++) {
      if (age >= i * HOP_MS) drawPulse(r.lat[i], r.lon[i], age - i * HOP_MS, r.len == 1 ? 5 : 8);
    }
    if (r.len < 2) return;
    uint32_t hop = age / HOP_MS;
    if (hop >= (uint32_t)r.len - 1) return;
    float x0, y0, x1, y1;
    project(r.lat[hop], r.lon[hop], x0, y0);
    project(r.lat[hop + 1], r.lon[hop + 1], x1, y1);
    float len = hypotf(x1 - x0, y1 - y0);
    if (len < 1) return;
    float u = (age % HOP_MS) / (float)HOP_MS, dx = (x1 - x0) / len, dy = (y1 - y0) / len;
    float at = len * u * u * (3 - 2 * u);
    for (int d = 3; d <= 13; d += d < 7 ? 1 : 2) {
      if (at > d) cv.pixel((int)lroundf(x0 + dx * (at - d)), (int)lroundf(y0 + dy * (at - d)), MapCanvas::FLIP);
    }
    int x = (int)lroundf(x0 + dx * at), y = (int)lroundf(y0 + dy * at);
    cv.disc(x, y, 2.3f, MapCanvas::CLEAR);
    cv.disc(x, y, 1.5f);
  }
  // The path that a packet took, up to the given hop
  void drawTrail(const Route& r, uint32_t age) {
    for (int i = 0; i + 1 < r.len && age > i * HOP_MS; i++) {
      float x0, y0, x1, y1, u = fminf((age - i * HOP_MS) / (float)HOP_MS, 1);
      project(r.lat[i], r.lon[i], x0, y0);
      project(r.lat[i + 1], r.lon[i + 1], x1, y1);
      dashes(x0, y0, x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, 0);
    }
  }
  void dashes(float x0, float y0, float x1, float y1, int phase) {
    MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int i) {
      bool on = ((i - phase) & 3) < 2;
      cv.pixel(x, y, on ? MapCanvas::SET : MapCanvas::CLEAR);
    });
  }
  // The ways of the last packets. They get fainter with time, the last one stays. 'brief': not for long
  void drawTrails(uint32_t ms, bool brief = false) {
    for (int k = 0; k < MAX_ROUTES; k++) {   // the newest on top
      const Route& r = routes[(next_route + k) % MAX_ROUTES];
      if (r.len < 2 || liveHides(r)) continue;
      const uint32_t age = ms - r.start, run = (r.len - 1) * HOP_MS;
      if (age < run || brief) {
        if (age < run + HOP_MS + TRAIL_MS) drawTrail(r, age);
        continue;
      }
      const bool last = k == MAX_ROUTES - 1;
      const uint32_t t = age - run;
      if (t > (last ? 600000 : 25000)) continue;
      const int on = t < 6000 ? 6 : t < 14000 ? 3 : 1, phase = ms / 130 % 6;   // of 6 pixels, moving to us
      for (int i = 0; i + 1 < r.len; i++) {
        float x0, y0, x1, y1;
        project(r.lat[i], r.lon[i], x0, y0);
        project(r.lat[i + 1], r.lon[i + 1], x1, y1);
        if (on == 6) MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int) { cv.rect(x - 1, y - 1, 3, 3, MapCanvas::CLEAR); });
        MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int n) { cv.pixel(x, y, (n + 6 - phase) % 6 < on ? MapCanvas::SET : MapCanvas::CLEAR); });
      }
    }
  }
  void drawPackets(uint32_t ms) {
    for (auto& r : routes) {
      if (r.len > 0 && ms - r.start < r.len * HOP_MS + PULSE_MS && !liveHides(r)) drawRoute(r, ms - r.start);
    }
  }

  static uint32_t chainTime(int hops) { return (hops < 6 ? hops + 1 : 7) * HOP_MS + 900; }

  // The last packet, hopping along a chain of repeaters from its sender (left) to us (right).
  // Unlike the map, this doesn't need any positions
  void drawChain(int x, int y, int w, int hops, uint32_t age) {
    int links = hops < 6 ? hops + 1 : 7;   // more don't fit
    float step = (w - 7) / (float)links, u = fminf(age / (float)HOP_MS, links);
    int hop = (int)u;
    u -= hop;
    int at = x + 3 + (int)lroundf(step * (hop + u * u * (3 - 2 * u)));
    for (int i = x + 3; i < x + 3 + (int)(step * links); i++) {
      if (i < at || (i & 3) == 0) cv.pixel(i, y);   // solid where it has been
    }
    for (int i = 0; i <= links; i++) {
      int cx0 = x + 3 + (int)lroundf(step * i);
      cv.disc(cx0, y, 3, MapCanvas::CLEAR);
      if (i <= hop) cv.disc(cx0, y, i == hop && u < 0.4f ? 3.2f : 2.3f);
      else cv.circle(cx0, y, 2);
    }
    if (hop < links) {
      cv.disc(at, y, 2.3f, MapCanvas::CLEAR);
      cv.disc(at, y, 1.5f);
    }
  }

  // ---- radar and compass

  float niceRange(float metres) const {
    static const uint16_t steps[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000 };   // tenths
    float unit = miles ? 1609.34f : 1000;
    for (auto s : steps) {
      if (s * unit / 10 >= metres) return s * unit / 10;
    }
    return 1000 * unit;
  }
  float overviewRange() const {
    int n = num_nodes < 4 ? num_nodes : (num_nodes * 3 + 3) / 4;
    return niceRange(n > 0 ? fmaxf(nodes[n - 1].dist, 300) : 5000);
  }
  bool headingKnown(uint32_t ms) const { return have_heading && ms - heading_at < 60000; }

  // Where the beam points on the screen: once round in sweep_ms. When it stops on nodes it goes round the world
  // instead, so that it stays on its node while the radar turns with the heading
  float sweepAt(uint32_t ms) const {
    if (!beamStops()) return (ms % sweep_ms) / (float)sweep_ms * 6.28319f;
    const float a = (beam_t % sweep_ms) / (float)sweep_ms * 6.28319f - radar_rot;
    return a - 6.28319f * floorf(a / 6.28319f);
  }

  // The radar with the details stops its beam on each node for a while, to read about it, and the radar with the
  // names on each long name, for it to slide by. The beam has its own time then, that stands still on a node
  enum { BEAM_HOLD_MS = 3500 };
  uint32_t beam_t = 0, beam_last = 0, beam_hold = 0, beam_from = 0;
  uint8_t beam_key[4];
  bool beam_has = false;
  bool beamStops() const {
    return MAP_OVERLAY && idle_on && ((saver == SAVER_RADAR && scene == S_RADAR) || (saver == SAVER_NAMES && scene == S_NAMES));
  }
  // 'list': the nodes to stop on, all if NULL. 'holds': how long on each of them, 0 = not at all
  void advanceBeam(uint32_t ms, const int* list = NULL, const uint32_t* holds = NULL, int k = 0) {
    uint32_t dt = beam_last ? ms - beam_last : 0;
    beam_last = ms;
    if (dt > 1000) dt = 1000;   // after a pause: no jump
    if ((int32_t)(ms - beam_hold) < 0) return;   // still on a node
    const float s0 = sweepAt(ms), step = dt * 6.28319f / sweep_ms;
    float first = 99;
    int at = -1;
    if (!list) k = num_nodes;
    for (int j = 0; j < k; j++) {   // the first node the beam gets to in this step
      const int i = list ? list[j] : j;
      if (holds && !holds[j]) continue;
      float off = (nodes[i].dir - radar_rot) - s0;
      off -= 6.28319f * floorf(off / 6.28319f);
      if (off > 0 && off <= step && off < first) { first = off; at = j; }
    }
    if (at < 0) { beam_t += dt; return; }
    beam_t += (uint32_t)ceilf(first / 6.28319f * sweep_ms);   // on it, or just past, so it isn't found again
    beam_from = ms;
    beam_hold = ms + (holds ? holds[at] : BEAM_HOLD_MS);
    memcpy(beam_key, nodes[list ? list[at] : at].key, 4);
    beam_has = true;
  }
  const Node* beamNode() const {
    if (!beam_has) return NULL;
    for (int i = 0; i < num_nodes; i++) if (memcmp(nodes[i].key, beam_key, 4) == 0) return &nodes[i];
    return NULL;
  }
  // The radar on all of a rectangle. The range is at the edge of the circle that fits in it
  void setRadarBox(int x0, int y0, int x1, int y1, float range, uint32_t ms) {
    setRadar((x0 + x1 + 1) / 2, (y0 + y1 + 1) / 2, ((x1 - x0) < (y1 - y0) ? x1 - x0 : y1 - y0) / 2 + 1, range, ms);
    radar_box = true;
    bx0 = x0; by0 = y0; bx1 = x1; by1 = y1;
  }
  void setRadar(int x, int y, float r, float range, uint32_t ms) {
    radar = true;
    radar_box = false;
    cx = x; cy = y;
    radar_r = r;
    radar_range = range;
    // turn smoothly, the short way round
    float d = remainderf((headingKnown(ms) ? heading : 0) - radar_rot, 6.28319f);
    radar_rot += fabsf(d) < 0.02f ? d : d * 0.2f;
  }
  void drawNorth(float r) {
    int x = (int)lroundf(cx - r * sinf(radar_rot)), y = (int)lroundf(cy - r * cosf(radar_rot));
    cv.disc(x, y, 5.2f, MapCanvas::CLEAR);
    cv.text(font_bold, x - 3, y + 4, "N");
  }
  // The rings of the radar: the range and half of it. They stay the same while the radar does, so the 2.0 builds keep
  // them in 'water' (a radar has no map), and 'base' holds the picture meanwhile; both are made again for the next map
  float rings_r = -1;   // of the rings in 'water', -1: none there
  int rings_cx = 0, rings_cy = 0;
  bool rings_box = false;
  void ringCircles(MapCanvas& c, bool box) const {
    c.circle(cx, cy, box ? radar_r - 3 : radar_r, MapCanvas::SET, box ? 3 : 1);
    c.circle(cx, cy, (radar_r - 3) / 2, MapCanvas::SET, 3);
  }
  void drawRings(bool box) {
#if MAP_OVERLAY
  #ifdef MAPVIEW_CHECK_TRAIL
    MapCanvas ref = cv;   // tests: drawn as they were, to compare
    ringCircles(ref, box);
  #endif
    if (rings_r != radar_r || rings_cx != cx || rings_cy != cy || rings_box != box) {
      memcpy(base, cv.rows, sizeof(base));
      cv.clear();
      ringCircles(cv, box);
      memcpy(water, cv.rows, sizeof(water));
      memcpy(cv.rows, base, sizeof(base));
      base_cx = -1;   // the map is made again
      rings_r = radar_r; rings_cx = cx; rings_cy = cy; rings_box = box;
    }
    for (int y = 0; y < MapCanvas::H; y++) {
      for (int w = 0; w < 4; w++) cv.rows[y][w] |= water[y][w];
    }
  #ifdef MAPVIEW_CHECK_TRAIL
    trail_checks++;
    if (memcmp(ref.rows, cv.rows, sizeof(cv.rows)) != 0) trail_mismatches++;
  #endif
#else
    (void)box;
    cv.circle(cx, cy, radar_r);
    cv.circle(cx, cy, (radar_r - 3) / 2, MapCanvas::SET, 3);
#endif
  }
  void drawRadar(uint32_t ms, uint32_t now, bool trails = true) {
    const float sweep = sweepAt(ms);
    const int n = (int)radar_r;
    const bool box = boxed();
    const int j0 = box ? by0 - cy : -n, j1 = box ? by1 - cy : n;
    const int i0 = box ? bx0 - cx : -n, i1 = box ? bx1 - cx : n;
#ifdef MAPVIEW_CHECK_TRAIL
    MapCanvas ref = cv;   // tests: the trail as it was drawn before pixels were skipped, to compare
    for (int j = j0; j <= j1; j++) {
      for (int i = i0; i <= i1; i++) {
        if (!box && i * i + j * j > radar_r * radar_r) continue;
        float a = sweep - atan2f(i, -j);
        if (a < 0) a += 6.28319f;
        if (a >= 6.28319f) a -= 6.28319f;
        if (a < 1.1f && MapCanvas::dither(cx + i, cy + j, 0.42f * (1 - a / 1.1f))) ref.pixel(cx + i, cy + j);
      }
    }
#endif
    // The fading trail behind the beam. Its level is at most 0.42, so only the cells of the dither pattern
    // (MapCanvas::dither()) below 7 can be lit, and each only up to an angle behind the beam: cos² of that angle
    // plus 0.02 is in 'wedge'. The other pixels are skipped without atan2f; the exact test still decides on the rest.
    // Only in the 2.0 builds, which have the flash for it
#if MAP_OVERLAY
    static const uint8_t cell[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    static const float wedge[7] = { 0.257f, 0.410f, 0.573f, 0.728f, 0.859f, 0.951f, 0.995f };
#endif
    const float bs = sinf(sweep), bc = cosf(sweep);
    for (int j = j0; j <= j1; j++) {
      for (int i = i0; i <= i1; i++) {
#if MAP_OVERLAY
        const int r2 = i * i + j * j, m = cell[(cy + j) & 3][(cx + i) & 3];
        if ((!box && r2 > radar_r * radar_r) || m > 6) continue;
        const float behind = -j * bs - i * bc, along = i * bs - j * bc;   // r * sin and r * cos of the angle behind
        if (along < 0 || along * along < wedge[m] * r2 || (behind < 0 && behind * behind > 0.0004f * r2)) continue;
#else
        if (!box && i * i + j * j > radar_r * radar_r) continue;
#endif
        float a = sweep - atan2f(i, -j);
        if (a < 0) a += 6.28319f;
        if (a >= 6.28319f) a -= 6.28319f;
        if (a < 1.1f && MapCanvas::dither(cx + i, cy + j, 0.42f * (1 - a / 1.1f))) cv.pixel(cx + i, cy + j);
      }
    }
#ifdef MAPVIEW_CHECK_TRAIL
    trail_checks++;
    if (memcmp(ref.rows, cv.rows, sizeof(cv.rows)) != 0) trail_mismatches++;
#endif
    drawRings(box);
    if (box) {   // the edges of the screen are the rest of the range
      if (bx1 < MapCanvas::W - 1) for (int y = by0; y <= by1; y += 2) cv.pixel(bx1 + 1, y);   // beside a panel
      float ex = cx + 200 * bs, ey = cy - 200 * bc;
      intoBox(ex, ey, 0);
      cv.line(cx, cy, ex, ey);
    } else {
      cv.line(cx, cy, cx + radar_r * bs, cy - radar_r * bc);
    }
    drawNorth(radar_r - 5);
    if (!have_me) return;
    if (trails) drawTrails(ms);
    for (int k = 2 * num_nodes - 1; k >= 0; k--) {
      const int i = k % num_nodes;
      if (nodes[i].fav != (k < num_nodes)) continue;
      if (radar_clip && nodes[i].dist > radar_range) continue;   // zoomed in: not at the edge
      float x, y;
      project(nodes[i].lat, nodes[i].lon, x, y);
      float a = sweep - (nodes[i].dir - radar_rot);
      a -= 6.28319f * floorf(a / 6.28319f);   // how long ago the beam passed, in radians
      int px = (int)lroundf(x), py = (int)lroundf(y);
      if (nodes[i].fav) { drawStar(px, py, a >= 1.4f, false); continue; }
      float r = a < 0.5f ? 2.9f : a < 1.4f ? 2.3f : a < 3 ? 1.5f : 1;
      cv.disc(px, py, r + 1, MapCanvas::CLEAR);
      cv.disc(px, py, r);
    }
    drawMe(ms);
  }
public:
  // "14:05" or "2:05pm" into hours, minutes and am or pm (empty for 24 hours)
  static void splitClock(const char* clock, char* hh, char* mm, char* ap) {
    int i = 0, k = 0;
    while (clock[i] && clock[i] != ':' && k < 3) hh[k++] = clock[i++];
    hh[k] = 0;
    if (clock[i] == ':') i++;
    k = 0;
    while (clock[i] >= '0' && clock[i] <= '9' && k < 3) mm[k++] = clock[i++];
    mm[k] = 0;
    k = 0;
    while (clock[i] && k < 3) ap[k++] = clock[i++];
    ap[k] = 0;
  }
private:
  // A distance in few letters: 800m, 1.2k, 12k, 500ft, 1.2mi
  void shortDistance(char* s, size_t size, float m) const {
    if (miles) {
      if (m < 161) snprintf(s, size, "%dft", (int)(m * 0.328084f + 0.5f) * 10);
      else if (m < 16093) snprintf(s, size, "%.1fmi", m / 1609.34f);
      else snprintf(s, size, "%dmi", (int)(m / 1609.34f + 0.5f));
    } else {
      if (m < 995) snprintf(s, size, "%dm", (int)(m / 10 + 0.5f) * 10);
      else if (m < 9950) snprintf(s, size, "%.1fk", m / 1000);
      else snprintf(s, size, "%dk", (int)(m / 1000 + 0.5f));
    }
  }
#if MAP_OVERLAY
  // The list beside the radar with the names: row 'i' has the name from x = 72 to the returned x, then how far
  // ('d', in small capitals) up to 'right'
  int nameEnd(int i, const Node& nd, char* d, size_t size, int& right) const {
    right = i == 0 && unread ? 114 : 127;   // the envelope has the corner then
    shortDistance(d, size, nd.dist);
    for (char* q = d; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;   // the small capitals have no lower case
    return right - 1 - MapCanvas::textWidth(font_tiny, d) - 3;
  }
  // A long name slides by while the beam stays on it: a pause at each end, and NAME_STEP_MS for each pixel
  enum { NAME_PAUSE_MS = 1000, NAME_STEP_MS = 50 };
  uint32_t nameHold(int i, const Node& nd) const {
    char d[12];
    int right;
    const int over = MapCanvas::textWidth(font_small, nd.name) - (nameEnd(i, nd, d, sizeof(d), right) - 72);
    return over > 0 ? 2 * NAME_PAUSE_MS + over * NAME_STEP_MS : 0;
  }
  // The closest few nodes: numbered on the radar, and listed beside it with their names and how far.
  // The one the beam just passed stands out in the list
  void drawNames(uint32_t ms, const int* order, int k) {
    const float sweep = sweepAt(ms);
    for (int i = 0; i < k; i++) {
      const Node& nd = nodes[order[i]];
      float fx, fy;
      project(nd.lat, nd.lon, fx, fy);
      char t[28], d[12];
      snprintf(t, sizeof(t), "%d", i + 1);
      int x = (int)lroundf(fx) + 3, y = (int)lroundf(fy) + 3;
      if (x > 60) x -= 10;
      if (y < 6) y = 6;
      cv.rect(x - 1, y - 6, 5, 7, MapCanvas::CLEAR);
      cv.text(font_tiny, x, y, t);
      // the list
      float a = sweep - (nd.dir - radar_rot);
      a -= 6.28319f * floorf(a / 6.28319f);
      const bool passed = a < 0.8f;
      const int row = 10 + i * 12, mode = passed ? MapCanvas::CLEAR : MapCanvas::SET;
      int right;
      const int end = nameEnd(i, nd, d, sizeof(d), right);
      if (passed) cv.rect(65, row - 9, right - 65 + 1, 12);
      cv.text(font_tiny, 67, row - 1, t, mode);
      cv.textRight(font_tiny, right - 1, row - 1, d, mode);
      const uint32_t hold = passed && beam_has && memcmp(beam_key, nd.key, 4) == 0 ? nameHold(i, nd) : 0;
      if (hold) {   // the beam is on it, or was: all of the name, then the start again
        const uint32_t t0 = ms - beam_from, slide = hold - 2 * NAME_PAUSE_MS;
        const int at = t0 < NAME_PAUSE_MS || t0 >= hold ? 0 : t0 < NAME_PAUSE_MS + slide ? (t0 - NAME_PAUSE_MS) / NAME_STEP_MS : slide / NAME_STEP_MS;
        cv.text(font_small, 72 - at, row, nd.name, mode, at ? 73 : 71, end);   // apart from the number
        continue;
      }
      snprintf(t, sizeof(t), "%s", nd.name);
      fitText(font_small, t, end - 72);
      cv.text(font_small, 72, row, t, mode);
    }
  }
#endif
  const Node* lastSwept(uint32_t ms) const {   // the node that the beam passed most recently
    const float sweep = sweepAt(ms);
    const Node* best = NULL;
    float least = 9;
    for (int i = 0; i < num_nodes; i++) {
      float a = sweep - (nodes[i].dir - radar_rot);
      a -= 6.28319f * floorf(a / 6.28319f);
      if (a < least) { least = a; best = &nodes[i]; }
    }
    return best;
  }
  void drawNeedle(float dir, float r) {
    float s = sinf(dir), c = cosf(dir);
    const float tip[2] = { cx + r * s, cy - r * c }, tail[2] = { cx - r * 0.35f * s, cy + r * 0.35f * c };
    const float w = r * 0.42f, b = r * 0.72f;
    const float left[2] = { cx - b * s - w * c, cy + b * c - w * s }, right[2] = { cx - b * s + w * c, cy + b * c + w * s };
    const float p[2][3][2] = { { { tip[0], tip[1] }, { left[0], left[1] }, { tail[0], tail[1] } },
                               { { tip[0], tip[1] }, { tail[0], tail[1] }, { right[0], right[1] } } };
    cv.triangle(p[0]);
    cv.triangle(p[1]);
    cv.line(tip[0], tip[1], tail[0], tail[1]);
  }
  void drawCompass(const Node& n, uint32_t ms) {
    cv.circle(cx, cy, radar_r);
    for (int i = 0; i < 12; i++) {
      float a = i * 0.5236f - radar_rot, in = radar_r - (i % 3 ? 3 : 5);
      cv.line(cx + in * sinf(a), cy - in * cosf(a), cx + radar_r * sinf(a), cy - radar_r * cosf(a));
    }
    drawNorth(radar_r - 6);
    drawNeedle(n.dir - radar_rot, radar_r - 10);
    if (headingKnown(ms) && (sure || (ms / 500) % 2)) {   // that's straight ahead, if we didn't turn around
      for (int i = 0; i < 3; i++) cv.rect(cx - i, cy - (int)radar_r - 1 - i, 2 * i + 1, 1);
    }
    if (n.dist < 25) cv.circle(cx, cy, 3 + (ms / 60) % (int)(radar_r - 6), MapCanvas::FLIP);
  }

  // ---- text

  static void formatAge(char* s, size_t size, uint32_t now, uint32_t heard) {
    uint32_t t = now > heard ? now - heard : 0;
    if (heard == 0) snprintf(s, size, "-");
    else if (t < 5) snprintf(s, size, "now");
    else if (t < 60) snprintf(s, size, "%lus", (unsigned long)t);
    else if (t < 3600) snprintf(s, size, "%lum", (unsigned long)(t / 60));
    else if (t < 48 * 3600UL) snprintf(s, size, "%luh", (unsigned long)(t / 3600));
    else snprintf(s, size, "%lud", (unsigned long)(t / 86400) > 999 ? 999UL : (unsigned long)(t / 86400));
  }
  // returns the unit
  const char* formatDistance(char* s, size_t size, float m) const {
    float v = m / (miles ? 1609.34f : 1000);
    if (!miles && m < 995) { snprintf(s, size, "%d", (int)(m / 10 + 0.5f) * 10); return "m"; }
    if (miles && m < 300) { snprintf(s, size, "%d", (int)(m * 0.328084f + 0.5f) * 10); return "ft"; }
    if (v < 9.95f) snprintf(s, size, "%d.%d", (int)(v + 0.05f), (int)((v + 0.05f) * 10) % 10);
    else snprintf(s, size, "%d", (int)(v + 0.5f));
    return miles ? "mi" : "km";
  }
  static void formatDegrees(char* s, size_t size, float v, char plus, char minus) {
    long t = lroundf(fabsf(v) * 10000);
    snprintf(s, size, "%d.%04d %c", (int)(t / 10000) % 1000, (int)(t % 10000), v < 0 ? minus : plus);
  }
  static const char* direction(float a) {
    static const char* const names[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    return names[((int)lroundf(a / 0.785398f) + 8) & 7];
  }
  static void fitText(const MapFont& f, char* s, int width) {
    int n = strlen(s);
    while (n > 0 && MapCanvas::textWidth(f, s) > width) s[--n] = 0;
    while (n > 0 && s[n - 1] == ' ') s[--n] = 0;
  }
  // Slides through text that is too long
  void ticker(const MapFont& f, int x0, int x1, int y, const char* s, uint32_t age) {
    int over = MapCanvas::textWidth(f, s) - (x1 - x0), at = 0;
    if (over > 0) {
      const uint32_t pause = 1300, slide = over * 40;
      uint32_t t = age % (2 * pause + slide);
      at = t < pause ? 0 : t < pause + slide ? (int)((t - pause) / 40) : over;
    }
    if (at == 0) at = -MapCanvas::leftPad(f, s);   // whole at the start
    cv.text(f, x0 - at, y, s, MapCanvas::SET, x0, x1);
  }
  void drawArrow(int x, int y, float a) {   // 7 x 7 pixels, one of 8 directions
    static const uint8_t up[7] = { 0x08, 0x1C, 0x3E, 0x08, 0x08, 0x08, 0x08 }, diagonal[7] = { 0x1F, 0x0F, 0x1B, 0x33, 0x60, 0x60, 0x40 };
    int d = ((int)lroundf(a / 0.785398f) + 8) & 7;
    const uint8_t* g = d & 1 ? diagonal : up;
    for (int j = 0; j < 7; j++) {
      for (int i = 0; i < 7; i++) {
        if (!(g[j] & (0x40 >> i))) continue;
        int u = i, v = j;
        for (int k = 0; k < d / 2; k++) { int t = u; u = 6 - v; v = t; }
        cv.pixel(x + u, y + v);
      }
    }
  }

  // The last line for the chosen node: how to get there, one thing after the other
  void drawHint(const Node& n, const char* age, bool compass, uint32_t ms) {
    char s[12], line[24];
    const uint32_t turn = (ms - sel_at) / 3000;
    const bool moving = headingKnown(ms), way = hasRoute(&n);
    const int right = compass ? 68 : PANEL - 3;
    if (n.dist < 25) {
      if ((ms / 400) % 4) cv.text(font_bold, 0, 60, "Close by!");
      return;
    }
    if (moving && !sure && compass) {
      if (turn % 2) {
        cv.text(font_small, 0, 60, direction(n.dir));
        cv.textRight(font_small, right, 60, age);
      } else {
        cv.text(font_small, 0, 60, "Walk to aim");
      }
      return;
    }
    if (moving && sure) {
      const char* what = instruction(n);
      if (turn % 3 == 2) {   // how long
        formatTime(s, sizeof(s), timeTo(n, ms));
        cv.text(font_small, 0, 60, s);
        cv.textRight(font_small, right, 60, age);
      } else if (way && strcmp(what, "Straight") == 0) {   // the next corner, or the end
        drawArrow(0, 53, guide.turn * 1.5708f);
        const char* unit = formatDistance(s, sizeof(s), guide.turn ? guide.turn_in : guide.left);
        cv.text(font_small, cv.text(font_bold, 11, 60, s) + 2, 60, unit);
      } else {
        drawArrow(0, 53, (way ? guide.ahead : n.dir) - heading);
        cv.text(font_bold, 11, 60, compass ? what : what[0] == 'T' ? "Back" : what[0] == 'S' ? "Ahead" : strcmp(what, "Go left") == 0 ? "Left" : "Right");
      }
      return;
    }
    const int pages = way || compass ? compass ? 4 : 2 : 1;
    switch (turn % pages) {
      case 0:
        drawArrow(0, 53, n.dir);
        cv.text(font_bold, 11, 60, direction(n.dir));
        cv.textRight(font_small, right, 60, age);
        break;
      case 1:
        if (way) {   // it's longer than the straight line
          const char* unit = formatDistance(s, sizeof(s), guide.left + guide.off);
          snprintf(line, sizeof(line), "Walk %s %s", s, unit);
        } else {
          snprintf(line, sizeof(line), "%d deg", (int)lroundf(n.dir * 57.2958f + 360) % 360);
        }
        cv.text(font_small, 0, 60, line);
        break;
      case 2:
        formatTime(s, sizeof(s), timeTo(n, ms));
        snprintf(line, sizeof(line), "%s walk", s);
        cv.text(font_small, 0, 60, line);
        break;
      case 3:
        cv.text(font_small, 0, 60, gps_on ? "Walk to aim" : "GPS is off");   // there's no magnetometer
    }
  }

  // ---- scenes of the idle show

  enum Scene { S_MAP, S_NODE, S_RADAR, S_COUNT, S_FAR, S_PACKETS, S_CLOCK, S_ROUTE, S_SIGHT, S_LIVE, S_NAMES, S_RCLOCK };
  static const uint32_t FADE_MS = 350;
  bool idle_on = false;
  int scene_pos = -1, tour_pos = 0;
  Scene scene = S_MAP;
  uint32_t scene_at = 0, scene_ms = 0;
  uint32_t routed_at = 0;
  Route last_packet = {};   // also if its way isn't known
  bool unread = false;
  Route shown;
  Node tour_node;   // of S_NODE, or S_FAR: kept, as the nodes can change while it's up

  int sight_pos = -1;
  const MapPack::Area* sight_area = NULL;
  const char* sight_name = "";
  float sight_lat = 0, sight_lon = 0;

  // One of the best known places around here
  const MapPack::Feature* findSight(int pos) {
    if (pos >= 15) return NULL;
    for (int i = 0; i < pack.numAreas(); i++) {
      auto a = pack.area(i);
      if (have_me && (fabsf(me_lat - a->lat) > a->half_fine * a->step_lat || fabsf(wrapLon(me_lon - a->lon)) > a->half_fine * a->step_lon)) continue;
      sight_area = a;
      auto f = pack.features(a);
      for (uint32_t k = 0; k < a->num_features && f->kind >= MapPack::PLACE; k++, f++) {
        if (hasGlyph(f->kind) && pos-- == 0) return f;
      }
      return NULL;
    }
    return NULL;
  }

  bool canShow(Scene s, bool clock) {
    switch (s) {
      case S_MAP: { Cam c = overview(100, 44); return num_nodes > 0 && (!have_me || hasMap(c.lat, c.lon)); }
      case S_NODE: return num_nodes > 0;
      case S_RADAR: return have_me;
      case S_COUNT: return num_nodes > 2;
      case S_FAR: return have_me && num_nodes > 0;
      case S_PACKETS: return packets > 9;
      case S_CLOCK: return clock;
      case S_SIGHT: return findSight(0) != NULL;
      default: return false;
    }
  }
  void startScene(Scene s, uint32_t ms) {
    static const uint8_t secs[] = { 9, 9, 12, 6, 6, 6, 7, 9, 9, 9, 12, 12 };
    scene = s;
    scene_at = ms;
    scene_ms = secs[s] * 1000UL;
    if (saver == SAVER_TOUR) scene_ms = 15000;   // time to read it
    else if (saver != SAVER_SHOW) scene_ms = 0x7FFFFFFF;   // for as long as it's up: no fading in and out
    if (s == S_NODE) {
      tour_pos = (tour_pos + (num_nodes > 7 && saver == SAVER_SHOW ? 5 : 1)) % num_nodes;   // the show: not always the neighbour of the last one
      tour_node = nodes[tour_pos];
    }
    if (s == S_FAR) tour_node = nodes[num_nodes - 1];   // canShow(): there is one
    if (s == S_SIGHT) {
      auto f = findSight(++sight_pos);
      if (!f) f = findSight(sight_pos = 0);
      if (!f) { sight_name = ""; return; }
      sight_name = pack.name(f);
      sight_lat = sight_area->lat + f->y0 * sight_area->step_lat;
      sight_lon = sight_area->lon + f->x0 * sight_area->step_lon;
    }
  }
  void nextScene(uint32_t ms, bool clock) {
    switch (saver) {
      case SAVER_RADAR: startScene(S_RADAR, ms); return;
      case SAVER_LIVE: case SAVER_LIVE_RADAR: startScene(S_LIVE, ms); return;
      case SAVER_NAMES: startScene(S_NAMES, ms); return;
      case SAVER_CLOCK: case SAVER_STATUS: startScene(S_RCLOCK, ms); return;   // the status screen is drawn elsewhere
      case SAVER_TOUR: startScene(num_nodes ? S_NODE : S_RADAR, ms); return;
      default: break;
    }
    static const uint8_t order[] = { S_MAP, S_NODE, S_SIGHT, S_COUNT, S_RADAR, S_CLOCK, S_MAP, S_NODE, S_SIGHT, S_FAR, S_RADAR, S_NODE, S_PACKETS, S_CLOCK };
    for (unsigned i = 0; i < sizeof(order); i++) {
      scene_pos = (scene_pos + 1) % sizeof(order);
      if (canShow((Scene)order[scene_pos], clock)) { startScene((Scene)order[scene_pos], ms); return; }
    }
    startScene(S_RADAR, ms);   // there's nothing to show yet
  }

  // White on black at the bottom left, with more at the right. 'bars': signal bars (drawBars()) before that
  void caption(const char* left, const char* right, uint32_t age, int bars = 0) {
    int up = age < 300 ? (int)(12 * (1 - age / 300.0f)) : 0, w = right[0] ? MapCanvas::textWidth(font_small, right) + 5 : 0;
#if MAP_OVERLAY
    const int bw = bars ? 14 : 0;
#else
    const int bw = 0;
    (void)bars;
#endif
    cv.rect(0, 52 + up, MapCanvas::W, 12, MapCanvas::CLEAR);
    cv.rect(0, 51 + up, MapCanvas::W, 1, MapCanvas::CLEAR);
    ticker(font_bold, 1, MapCanvas::W - w - bw, 61 + up, left, age);
    if (bw) drawBars(MapCanvas::W - w - 12, 61 + up, bars, age);
    if (w) cv.textRight(font_small, MapCanvas::W - 1, 61 + up, right);
  }

  // An antenna sending waves, and a number that counts up
  void drawFact(uint32_t age, uint32_t value, const char* number, const char* unit, const char* line1, const char* line2) {
    const int ax = 17, ay = 20;
    cv.line(ax, ay + 3, ax - 7, 62);
    cv.line(ax, ay + 3, ax + 7, 62);
    cv.line(ax - 2, 33, ax + 4, 45);
    cv.line(ax + 2, 33, ax - 4, 45);
    cv.line(ax - 4, 46, ax + 6, 58);
    cv.line(ax + 4, 46, ax - 6, 58);
    cv.disc(ax, ay, 2.3f);
    for (int i = -50; i <= 50; i++) {   // both sides, fading out
      const float a = i * 0.016f, c = cosf(a), s = sinf(a);
      for (int k = 0; k < 3; k++) {
        const float r = fmodf(age / 60.0f + k * 9, 27) + 4;
        for (int side = -1; side <= 1; side += 2) {
          int x = (int)lroundf(ax + side * r * c), y = (int)lroundf(ay + r * s);
          if (x < 40 && MapCanvas::dither(x, y, 1.25f - r / 31)) cv.pixel(x, y);
        }
      }
    }
    char tmp[12];
    if (!number) {
      float u = fminf(age / 1100.0f, 1);
      u = 1 - (1 - u) * (1 - u) * (1 - u);
      snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)(value * u + 0.5f));
      number = tmp;
    }
    // thousands of km don't fit in the big digits
    const MapFont& f = 45 + MapCanvas::textWidth(font_big, number) + (unit ? 3 + MapCanvas::textWidth(font_title, unit) : 0) <= MapCanvas::W ? font_big : font_title;
    int x = cv.text(f, 45, 30, number);
    if (unit) cv.text(font_title, x + 3, 30, unit);
    if (age > 500) ticker(font_bold, 45, MapCanvas::W, 45, line1, age - 500);
    if (age > 1300) cv.text(font_small, 45, 58, line2);
  }

  // Right half of the screen
  void drawDetails(const Node& n, uint32_t now) {
    char tmp[28];
    strcpy(tmp, n.name);
    fitText(font_bold, tmp, unread ? 45 : 58);
    cv.text(font_bold, 70, 11, tmp);
    const char* unit = formatDistance(tmp, sizeof(tmp), n.dist);
    const int uw = 2 + MapCanvas::textWidth(font_small, unit);   // thousands of km: in smaller digits
    const MapFont& f = 70 + MapCanvas::textWidth(font_num, tmp) + uw <= MapCanvas::W ? font_num
                     : 70 + MapCanvas::textWidth(font_title, tmp) + uw <= MapCanvas::W ? font_title : font_bold;
    int x = cv.text(f, 70, 37, tmp);
    cv.text(font_small, x + 2, 37, unit);
    drawArrow(70, 46, n.dir - radar_rot);
    cv.text(font_bold, 81, 53, direction(n.dir));
    formatAge(tmp, sizeof(tmp), now, n.heard);
    cv.textRight(font_small, 127, 53, tmp);
  }

  void drawScene(uint32_t ms, uint32_t now, const char* clock, const char* date) {
    const uint32_t age = ms - scene_at;
    char a[12], b[24];
    switch (scene) {
      case S_MAP:
      case S_NODE:
      case S_SIGHT:
      case S_LIVE:
      case S_ROUTE: {
        const bool live = MAP_OVERLAY && scene == S_LIVE;
        if (live) liveStep(ms);
        const bool way = scene == S_ROUTE || (live && live_playing);   // one packet's way, zoomed in on it
        const uint32_t wage = live ? ms - live_at : age;
        Cam to;
        bool map;
        if (live && !way) {   // all of the mesh, still, for the packets to cross
          to = overview(100, 40);
          to.lat -= 4 * expf(to.z) / M_DEG;   // above the caption
          map = hasMap(to.lat, to.lon) || !have_me;
        } else if (scene == S_MAP) {
          to = overview(100, 44);
          map = hasMap(to.lat, to.lon) || !have_me;
          to.z -= 0.18f * age / scene_ms;   // slow zoom
        } else if (scene == S_NODE || scene == S_SIGHT) {
          Bounds box;
          if (scene == S_NODE) box.add(tour_node.lat, tour_node.lon); else box.add(sight_lat, sight_lon);
          const float mpp = scene == S_NODE ? 24 : 15;
          to = fit(box, 1, 1, mpp);
          to.lat -= 5 * mpp / M_DEG;        // the caption hides the bottom
          map = hasMap(to.lat, to.lon) || !have_me;
        } else {
          Bounds box;
          for (int i = 0; i < shown.len; i++) box.add(shown.lat[i], shown.lon[i]);
          to = fit(box, 92, 30, live && shown.len > 1 ? 8 : 30);   // Live: also a short hop from next door
          to.lat -= 6 * expf(to.z) / M_DEG;
          map = hasMap(to.lat, to.lon) || !have_me;
        }
        if (live && saver == SAVER_LIVE_RADAR && have_me) map = false;
        if (map) {
          if (scene == S_MAP && age > 2500) { cam = to; cam_to = to; cam_time = 0; }
          else flyTo(to, ms, 2200);
          if (scene != S_MAP || age <= 2500) moveCam(ms);
          setProjection(64);
          drawBase(ms);
          if ((scene == S_NODE || scene == S_SIGHT) && arrived(ms)) {
            placeLabels({ 1, unread ? (int16_t)11 : (int16_t)1, 126, 49 }, MAX_LABELS, scene == S_SIGHT ? sight_name : NULL, ms);
            drawLabels(ms);
          }
          if (way) drawTrail(shown, wage); else drawTrails(ms, scene != S_MAP && scene != S_LIVE);
          drawNodes(ms, now, scene == S_NODE ? findNode(tour_node.key) : NULL);
          if ((scene == S_NODE || scene == S_SIGHT) && arrived(ms)) {
            float x, y;
            project(scene == S_NODE ? tour_node.lat : sight_lat, scene == S_NODE ? tour_node.lon : sight_lon, x, y);
            drawFrame((int)lroundf(x), (int)lroundf(y), ms - cam_start - cam_time);
          }
        } else if (scene == S_NODE) {
          setRadar(32, 32, 31, 1000, ms);
          drawCompass(tour_node, ms);
          drawDetails(tour_node, now);
          break;
        } else {
          float range = overviewRange();
          if (way && (!MAP_OVERLAY || shown.len > 1)) {
            float far = MAP_OVERLAY ? 0 : 300, d, dir;
            for (int i = 0; i < shown.len; i++) {
              vectorTo(me_lat, me_lon, shown.lat[i], shown.lon[i], d, dir);
              far = fmaxf(far, d);
            }
            // 2.0: the rings have no numbers, so it just fits, also a hop from next door
            range = MAP_OVERLAY ? fmaxf(far * 1.15f, 40) : niceRange(far * 1.1f);
          }
#if MAP_OVERLAY
          setRadarBox(0, 0, 127, 51, range, ms);   // all of the screen above the caption
#else
          if (scene == S_LIVE) setRadar(64, 26, 25, overviewRange(), ms);
          else setRadar(64, 25, 25, range, ms);
#endif
          drawRadar(ms, now, !way);
          if (way) drawTrail(shown, wage);
        }
        if (way) {
          drawRoute(shown, wage % tripLoop(shown));
          if (shown.hops) snprintf(b, sizeof(b), shown.hops == 1 ? "%d hop" : "%d hops", shown.hops);
          else strcpy(b, "direct");
          caption(shown.label, b, wage, live ? shown.bars : 0);
          if (live && live_replay) {   // not now: when
            snprintf(a, sizeof(a), "%lum ago", (unsigned long)((ms - shown.start) / 60000));
            int x = cv.text(font_bold, 1, 8, "Replay");
            cv.rect(0, 0, x + 4 + MapCanvas::textWidth(font_small, a) + 2, 10, MapCanvas::CLEAR);
            x = cv.text(font_bold, 1, 8, "Replay");
            cv.text(font_small, x + 4, 8, a);
          }
        } else {
          drawPackets(ms);
          if (scene == S_NODE) {
            if (have_me) {
              const char* unit = formatDistance(a, sizeof(a), tour_node.dist);
              snprintf(b, sizeof(b), "%s %s %s", a, unit, direction(tour_node.dir));
            } else {
              formatAge(b, sizeof(b), now, tour_node.heard);
            }
            caption(tour_node.name, b, age);
          } else if (scene == S_LIVE) {   // the newest packet, and how many
            uint32_t count = packets;
#if MAP_OVERLAY
            if (live_filter) {   // only some: which, and how many of those
              caption("Listening", live_filter == PKT_MESSAGE ? "messages only" : "adverts only", age);
              count = heard_kind[live_filter];
            } else
#endif
            caption("Listening for packets", "", age);
            snprintf(a, sizeof(a), "%lu", (unsigned long)count);
            const int right = unread ? 113 : 127;   // the envelope has the corner then
            cv.rect(right - MapCanvas::textWidth(font_small, a) - 3, 0, MapCanvas::textWidth(font_small, a) + 3, 9, MapCanvas::CLEAR);
            cv.textRight(font_small, right, 7, a);
          } else if (scene == S_SIGHT) {
            b[0] = 0;
            if (have_me) {
              float d, dir;
              vectorTo(me_lat, me_lon, sight_lat, sight_lon, d, dir);
              const char* unit = formatDistance(a, sizeof(a), d);
              snprintf(b, sizeof(b), "%s %s %s", a, unit, direction(dir));
            }
            caption(sight_name, b, age);
          }
        }
        break;
      }
      case S_RADAR: {
#if MAP_OVERLAY
        setRadarBox(0, 0, 63, 63, overviewRange(), ms);
#else
        setRadar(32, 32, 31, overviewRange(), ms);
#endif
        if (beamStops()) advanceBeam(ms);
        drawRadar(ms, now);
        drawPackets(ms);
        const Node* n = beamStops() ? beamNode() : lastSwept(ms);
        if (beamStops() && !n) n = lastSwept(ms);
        if (n) {
          if (beamStops()) {   // which one it is
            float x, y;
            project(n->lat, n->lon, x, y);
            cv.circle((int)lroundf(x), (int)lroundf(y), 5);
          }
          drawDetails(*n, now);
        } else {
          cv.textCentered(font_bold, 97, 30, "Listening");   // the right half, by the radar
        }
        break;
      }
#if MAP_OVERLAY
      case S_NAMES: {   // zoomed in on the closest few, with their names and how far
        int order[NAMES_MAX], k = 0;
        for (int i = 0; i < num_nodes; i++) {   // the closest few, as of now
          int j = k < NAMES_MAX ? k++ : NAMES_MAX;
          if (j == NAMES_MAX && nodes[i].dist >= nodes[order[NAMES_MAX - 1]].dist) continue;
          if (j == NAMES_MAX) j--;
          for (; j > 0 && nodes[order[j - 1]].dist > nodes[i].dist; j--) order[j] = order[j - 1];
          order[j] = i;
        }
        const float range = niceRange(k ? fmaxf(nodes[order[k - 1]].dist * 1.1f, 100) : 1000);
        setRadarBox(0, 0, 63, 63, range, ms);
        uint32_t holds[NAMES_MAX];   // the beam stops on long names
        for (int i = 0; i < k; i++) holds[i] = have_me ? nameHold(i, nodes[order[i]]) : 0;
        if (beamStops()) advanceBeam(ms, order, holds, k);
        drawRadar(ms, now, false);
#if MAP_OVERLAY
        if (k == 0 || !have_me) cv.textCentered(font_bold, 97, 30, "Listening");
        else drawNames(ms, order, k);
#endif
        break;
      }
      case S_RCLOCK: {   // the time, and how many are around
        setRadarBox(0, 0, 63, 63, overviewRange(), ms);
        drawRadar(ms, now);
        drawPackets(ms);
        if (clock[0]) {   // the digits of the distances, a colon of two dots, and am or pm after them
          char hh[4], mm[4], ap[4];
          splitClock(clock, hh, mm, ap);
          const int w1 = MapCanvas::textWidth(font_num, hh), w2 = w1 + 5 + MapCanvas::textWidth(font_num, mm);
          const int wa = ap[0] ? 2 + MapCanvas::textWidth(font_small, ap) : 0;
          const bool beside = w2 + wa <= 62;   // else with the date
          const int x = 97 - (w2 + (beside ? wa : 0)) / 2;
          cv.text(font_num, x, 26, hh);
          cv.rect(x + w1 + 1, 15, 2, 2);
          cv.rect(x + w1 + 1, 22, 2, 2);
          cv.text(font_num, x + w1 + 5, 26, mm);
          if (beside && ap[0]) cv.text(font_small, x + w2 + 2, 26, ap);
          char d[24];
          snprintf(d, sizeof(d), beside || !ap[0] ? "%s" : "%s %s", beside || !ap[0] ? date : ap, date);
          fitText(font_small, d, 62);
          cv.textCentered(font_small, 97, 37, d);
        }
        int recent = 0;
        for (int i = 0; i < num_nodes; i++) recent += nodes[i].heard && now - nodes[i].heard < 3600;
        snprintf(b, sizeof(b), num_nodes == 1 ? "%d node" : "%d nodes", num_nodes);
        cv.textCentered(font_bold, 97, clock[0] ? 51 : 30, b);
        snprintf(b, sizeof(b), "%d heard in 1h", recent);
        fitText(font_small, b, 62);
        cv.textCentered(font_small, 97, clock[0] ? 61 : 40, b);
        break;
      }
#endif
      case S_COUNT:
      {
        int recent = 0;
        for (int i = 0; i < num_nodes; i++) recent += nodes[i].heard && now - nodes[i].heard < 3600;
        snprintf(b, sizeof(b), "%d heard in 1 h", recent);
        drawFact(age, num_nodes, NULL, NULL, "nodes on the map", b);
        break;
      }
      case S_FAR: {
        const Node& n = tour_node;
        const char* unit = formatDistance(a, sizeof(a), n.dist);
        char c2[24], ago[8];
        formatAge(ago, sizeof(ago), now, n.heard);
        snprintf(c2, sizeof(c2), "%s, heard %s", direction(n.dir), ago);
        snprintf(b, sizeof(b), "to %.20s", n.name);
        drawFact(age, 0, a, unit, b, c2);
        break;
      }
      case S_PACKETS:
      {
        snprintf(b, sizeof(b), "in %luh %02lum", (unsigned long)(ms / 3600000UL), (unsigned long)(ms / 60000UL % 60));
        drawFact(age, packets, NULL, NULL, "packets heard", b);
        break;
      }
      case S_CLOCK: {
        char hh[4], mm[4], ap[4], digits[8];
        splitClock(clock, hh, mm, ap);
        snprintf(digits, sizeof(digits), "%s:%s", hh, mm);
        const int wa = ap[0] ? 3 + MapCanvas::textWidth(font_bold, ap) : 0;
        int w = MapCanvas::textWidth(font_big, digits), x = 64 - (w + wa) / 2;
        for (const char* p = digits; *p; p++) {
          char s[2] = { *p, 0 };
          if (*p != ':' || (ms / 500) % 2 == 0) cv.text(font_big, x, 36, s);
          x += MapCanvas::textWidth(font_big, s);
        }
        if (ap[0]) cv.text(font_bold, x + 3, 36, ap);
        cv.textCentered(font_bold, 64, 52, date);
        int sec = now % 60;
        for (int i = 0; i < 60; i++) {   // a line of dots that fills up every minute
          if (i <= sec) cv.rect(4 + i * 2, 60, 1, i == sec ? 3 : 2);
          else if (i % 5 == 0) cv.pixel(4 + i * 2, 61);
        }
        break;
      }
    }
  }

  // ---- ping and trace

  void drawSNR(int y, int arrow, float snr, uint32_t age) {   // 'arrow': 1 = there, -1 = back
    int x = 0;
    if (arrow) { drawArrow(0, y - 7, arrow * 1.5708f); x = 10; }
    drawBars(x, y, barsFor(snr - snr_limit), age);
    char s[16];
    const int t = (int)lroundf(fabsf(snr) * 10) % 1000;
    snprintf(s, sizeof(s), "%s%d.%d", snr < 0 && t ? "-" : "", t / 10, t % 10);
    x = cv.text(font_small, x + 14, y, s);
    cv.text(font_tiny, x + 1, y, "DB");
  }
  // Where a leg ends, or the last known place before that. Leg 0 goes from us to the first hop, the last one back to us
  bool traceStop(int leg, float& lat, float& lon) const {
    bool known = have_me;
    lat = me_lat; lon = me_lon;
    if (leg >= trace.len) return known;
    for (int i = 0; i <= leg; i++) {
      if (trace.hop[i].known) { lat = trace.hop[i].lat; lon = trace.hop[i].lon; known = true; }
    }
    return known;
  }
  void crumble(float x0, float y0, float x1, float y1, uint32_t age) {   // flickers, then the pieces fall
    if (age < 500 && (age / 80) % 3 == 1) return;
    MapCanvas::walk(x0, y0, x1, y1, [&](int x, int y, int i) {
      const int piece = i / 3;
      const float t = (int)age - 500 - (int)((piece * 37u + 11) % 16) * 70;   // each one at its time
      const float fall = t > 0 ? t * t * 0.00006f : 0;
      if (i % 3 != 2 && fall < 64) cv.pixel(x + (t > 0 && piece % 2 ? (int)(t / 150) : 0), y + (int)fall);
    });
  }
  void drawCross(int x, int y, float size) {
    const int n = (int)lroundf(size);
    cv.disc(x, y, size + 2.5f, MapCanvas::CLEAR);
    for (int i = -n; i <= n; i++) {
      cv.rect(x + i, y + i, 2, 1);
      cv.rect(x + i, y - i, 2, 1);
    }
  }
  int renderTrace(uint32_t ms, uint32_t now) {
    const bool done = trace.state == ANSWERED;
    const int legs = trace.len + 1;
    // one after the other: slowly with what was measured, or fast while waiting
    const uint32_t leg_ms = done ? LEG_MS : 600, t = ms - (done ? trace.answered : trace.start);
    const int leg = (t / leg_ms) % legs;
    const uint32_t age = t % leg_ms;

    Bounds box;
    if (have_me) box.add(me_lat, me_lon);
    float far = 300;
    int places = 0;
    for (int i = 0; i < trace.len; i++) {
      const TraceHop& h = trace.hop[i];
      if (!h.known) continue;
      places++;
      box.add(h.lat, h.lon);
      float d, dir;
      vectorTo(me_lat, me_lon, h.lat, h.lon, d, dir);
      far = fmaxf(far, d);
    }
    Cam to = places == 0 ? overview(50, 48) : fit(box, 44, 32, 20);
    if (places > 0) to.lat += 4 * expf(to.z) / M_DEG;
    const bool map = hasMap(to.lat, to.lon) || (!have_me && !radar_tab);
    cv.clear();
    if (map) {
      flyTo(to, ms, 900);
      moveCam(ms);
      setProjection((PANEL + MapCanvas::W) / 2 + 1);
      drawBase(ms);
    } else {
      cam_ready = false;
      setRadar(96, 32, 31, places == 0 ? overviewRange() : niceRange(far), ms);
      drawRadar(ms, now, false);
    }
    float lat, lon, x0, y0, x1, y1;
    for (int i = 0; i < legs; i++) {
      if (!traceStop(i - 1, lat, lon)) continue;
      project(lat, lon, x0, y0);
      traceStop(i, lat, lon);
      project(lat, lon, x1, y1);
      if (done) cv.line(x0, y0, x1, y1);
      else if (trace.state == WAITING) dashes(x0, y0, x1, y1, ms / 90);
      else crumble(x0, y0, x1, y1, ms - trace.failed);
    }
    if (map) drawNodes(ms, now, NULL, false);
    if (traceStop(leg - 1, lat, lon) && trace.state != FAILED) {   // on its way
      project(lat, lon, x0, y0);
      traceStop(leg, lat, lon);
      project(lat, lon, x1, y1);
      const float u = ease(fminf(age / 600.0f, 1));
      const int x = (int)lroundf(x0 + (x1 - x0) * u), y = (int)lroundf(y0 + (y1 - y0) * u);
      if (age < 600) {
        cv.disc(x, y, 3.5f, MapCanvas::CLEAR);
        cv.disc(x, y, 2.3f);
      } else if (leg == trace.len || trace.hop[leg].known) {
        drawFrame(x, y, age - 600);
      }
    }
    if (trace.state == FAILED) {   // a cross lands on the last stop. For a trace that doesn't tell where it got lost
      const uint32_t f = ms - trace.failed;
      if (f > 350 && traceStop(trace.len - 1, lat, lon) && trace.hops == 1 && trace.hop[0].known) {
        project(lat, lon, x0, y0);
        drawCross((int)lroundf(x0), (int)lroundf(y0), 3 + 8 * (1 - ease(fminf((f - 350) / 250.0f, 1))));
      }
    }
    if (map) {
      drawScale();
      cv.rect(0, 0, PANEL, MapCanvas::H, MapCanvas::CLEAR);
      for (int y = 0; y < MapCanvas::H; y++) {
        for (int x = PANEL; x < PANEL + 8; x++) {
          if (!MapCanvas::dither(x, y, (x - PANEL + 1) / 9.0f)) cv.pixel(x, y, MapCanvas::CLEAR);
        }
      }
    }

    char line[24];
    const bool ping = trace.hops == 1;
    const char* title = ping ? trace.hop[0].name : !done ? "Trace" : leg == trace.len ? "Back to you" : trace.hop[leg].name;
    const int w = MapCanvas::textWidth(font_bold, title) + 4;
    cv.rect(0, 0, w < MapCanvas::W ? w : MapCanvas::W, 12, MapCanvas::CLEAR);
    ticker(font_bold, 0, MapCanvas::W, 9, title, ping ? ms - trace.start : age);
    if (done) {
      if (ping) {
        drawSNR(27, 1, trace.hop[0].snr, t);
        drawSNR(39, -1, trace.back, t);
      } else {
        const int number = leg == trace.len ? trace.hops + 1 : leg + 1;
        snprintf(line, sizeof(line), "Hop %d of %d", number, trace.hops + 1);
        cv.text(font_small, 0, 26, line);
        drawSNR(39, 0, leg == trace.len ? trace.back : trace.hop[leg].snr, age);
      }
      if (trace.took < 10000) snprintf(line, sizeof(line), "%d ms", (int)trace.took);
      else snprintf(line, sizeof(line), "%d s", (int)(trace.took / 1000));
      cv.text(font_small, 0, 51, line);
    } else if (trace.state == WAITING) {
      cv.text(font_small, 0, 27, ping ? "Ping" : "Waiting");
      for (int i = 0; i < 3; i++) {
        if ((ms / 300) % 4 > (uint32_t)i) cv.rect(1 + i * 5, 36, 2, 2);
      }
    } else {
      const uint32_t f = ms - trace.failed;
      const int shake = f < 600 ? (int)lroundf(3 * sinf(f / 30.0f) * (1 - f / 600.0f)) : 0;
      cv.text(font_bold, 3 + shake, 28, "No");
      cv.text(font_bold, 3 + shake, 40, "answer");
    }
    if (trace.state != FAILED) cv.text(font_tiny, 0, 62, "TAP TO CLOSE");
    return 50;
  }

  // Who to look for first: favorites, then others that aren't repeaters. The closest ones first
  int nextBuddy(int i, int step) const {   // -1 to start
    auto group = [&](int k) { return nodes[k].fav ? 0 : nodes[k].relay ? 2 : 1; };
    const int n = 3 * num_nodes;
    int k = i < 0 ? n - 1 : group(i) * num_nodes + i;
    do k = (k + step + n) % n; while (group(k % num_nodes) != k / num_nodes);
    return k % num_nodes;
  }
  int findIndex(const uint8_t* key) const {
    for (int i = 0; i < num_nodes; i++) {
      if (memcmp(nodes[i].key, key, 4) == 0) return i;
    }
    return -1;
  }
  void select(int i, uint32_t ms) {   // -1 for us
    const Node* n = selected();
    from_dist = n ? n->dist : 0;
    picked = true;
    at_me = i < 0;
    if (!at_me) memcpy(sel_key, nodes[i].key, 4);
    sel_at = ms;
  }

public:
  MapView() { memset(routes, 0, sizeof(routes)); }

  bool openMap(const uint8_t* data, uint32_t max_size) { return pack.open(data, max_size); }
  const MapPack& getMap() const { return pack; }
  // If the page with the map makes sense where we are
  bool hasMapHere() const { return pack.numAreas() > 0 && (!have_me || covers(me_lat, me_lon)); }
  const MapRoute& getRoute() const { return route; }
  const MapCanvas& canvas() const { return cv; }
  MapCanvas& canvas() { return cv; }
  void setMiles(bool on) { miles = on; }

  /*
    Estimates how far our signal goes. Power in dBm, frequency in MHz, bandwidth in kHz.
    Likely: the Hata model for suburbs, adjusted to the nodes that we hear directly. Clear: over flat ground without
    anything in between, up to the horizon, or up to the farthest node that should hear us according to its signal.
    Both models are for a node held by hand and another one that's 10 metres up.
  */
  void setRadio(float power, float freq, float bw, int sf) {
    radio_freq = freq > 0 && bw > 0 && sf >= 5 ? freq : 0;
    if (radio_freq == 0) { likely_range = clear_range = 0; return; }
    const float NOISE_FIGURE = 6;
    noise = -174 + 10 * log10f(bw * 1000) + NOISE_FIGURE;
    radio_power = power;
    snr_limit = -2.5f * (sf - 4);
    budget = power - (noise - 2.5f * (sf - 4));   // what may get lost on the way
    updateReach();
  }
  float likelyRange() const { return likely_range; }
  float clearRange() const { return clear_range; }
  // Nodes that should hear us: likely, or with some luck
  int countReach(bool likely) const {
    int n = 0;
    for (int i = 0; i < num_nodes; i++) {
      const Heard* h = findHeard(nodes[i].key);
      const bool good = h && hearsUs(*h, nodes[i].dist);
      n += good || (likely ? !h && nodes[i].dist <= likely_range : nodes[i].dist <= clear_range);
    }
    return n;
  }
  int numHeard() const { return num_heard; }
  const Node* findNode(const uint8_t* key) const {
    int i = findIndex(key);
    return i < 0 ? NULL : &nodes[i];
  }

  // How strong our signal arrives at a node, in dBm. 'known': from the signal between us, else it's from the distance.
  // Returns 0 if there's no telling
  float signalAt(const Node& n, bool& known) const {
    known = false;
    if (!have_me || radio_freq == 0) return 0;
    const Heard* h = findHeard(n.key);
    if (h) {
      known = h->sameplace(n.dist);
      return radio_power - lossTo(*h, n.dist);
    }
    return radio_power + ANTENNAS - fmaxf(modelLoss(fmaxf(n.dist, 10)) + surroundings, freeSpaceLoss(n.dist));
  }
  // 0 to 4, by what's left until it's too weak to be received
  int signalBars(float dbm) const {
    return barsFor(dbm - (radio_power - budget));
  }
  static int barsFor(float spare) {
    return spare >= 20 ? 4 : spare >= 12 ? 3 : spare >= 6 ? 2 : spare >= -3 ? 1 : 0;   // the limit isn't sharp
  }
  // A repeater told how well it received us, by its hash
  void onHeardUs(const uint8_t* hash, int hash_size, float snr, uint32_t ms) {
    const Node* n = findRelay(hash, hash_size);
    if (!n || radio_freq == 0) return;
    const float loss = radio_power - (noise + snr);
    Heard* h = entryFor(*n, loss, ms);
    if (!h) return;
    h->our_loss = snr > 8 ? fminf(loss, h->loss) : loss;   // SNR doesn't get much higher, however strong the signal is
    learn();
  }
  int numNodes() const { return num_nodes; }
  const Node& node(int i) const { return nodes[i]; }
  bool isBrowsing() const { return zoom > 0; }
  bool isClose() const { return zoom >= 3; }
  int zoomLevel() const { return zoom; }
  float cameraScale() const { return cam.z; }
  int numLabels() const { return num_labels; }
  bool isAtMe() const { return zoom > 0 && at_me; }
  const Node* selected() const { return zoom > 0 ? pickedNode() : NULL; }
  const Node* pickedNode() const { return picked && !at_me ? findNode(sel_key) : NULL; }
  bool getHeading(uint32_t ms, float& radians) const { radians = heading; return headingKnown(ms); }

  // There's no magnetometer, so the heading is where we are moving to: as measured by GPS, see MapHeading
  void setGpsOn(bool on) { gps_on = on; }
  void onAccel(float x, float y, float z, uint32_t ms) { motion.onAccel(x, y, z, ms); }
  void onMotion(float mps, float course, uint32_t ms) {
    motion.onGps(mps, course, ms);
    if (motion.isKnown(ms)) {
      heading = motion.heading();
      heading_at = motion.movedAt();
      have_heading = true;
      sure = motion.isSure();
      if (heading_at == ms) speed += (motion.speed() - speed) * 0.2f;
    }
  }
  bool isHeadingSure() const { return sure; }
  // Where a place was drawn in the last frame
  void screenOf(float lat, float lon, float& x, float& y) const { project(lat, lon, x, y); }
  // What Live shows now, if anything
  const Route* liveShowing() const { return live_playing ? &shown : NULL; }
  // The node that the beam of the radar stands still on now, if any
  const Node* beamHeld(uint32_t ms) const { return beamStops() && (int32_t)(ms - beam_hold) < 0 ? beamNode() : NULL; }
  // For other screens: is this node (public key prefix) here, and choose it as if picked on the map
  bool hasNode(const uint8_t* key) const { return findIndex(key) >= 0; }
  bool selectNode(const uint8_t* key, uint32_t ms) {
    int i = findIndex(key);
    if (i >= 0) select(i, ms);
    return i >= 0;
  }

  // or from the change of the position, without these measurements
  void setPosition(bool valid, float lat, float lon, uint32_t ms) {
    if (valid) {
      float d, a;
      vectorTo(anchor_lat, anchor_lon, lat, lon, d, a);
      if (!have_me || d > 2000) {   // first position, or not moved in a normal way
        anchor_lat = lat; anchor_lon = lon;
        have_heading = false;
        anchor_at = ms;
      } else if (d > 25) {          // more than what GPS jumps while standing still
        if (!motion.isActive(ms)) {
          speed = d / fmaxf((ms - anchor_at) / 1000.0f, 1);
          heading = a;
          heading_at = ms;
          have_heading = sure = true;
        }
        anchor_at = ms;
        anchor_lat = lat; anchor_lon = lon;
      }
    }
    have_me = valid;
    me_lat = lat; me_lon = lon;
#if MAP_OVERLAY
    if (valid) {   // a breadcrumb, if we've moved on
      const int last = (crumb_head - 1 + CRUMBS) % CRUMBS;
      if (num_crumbs == 0 || between(crumb_lat[last], crumb_lon[last], lat, lon) >= CRUMB_M) {
        crumb_lat[crumb_head] = lat; crumb_lon[crumb_head] = lon;
        crumb_head = (crumb_head + 1) % CRUMBS;
        if (num_crumbs < CRUMBS) num_crumbs++;
      }
    }
#endif
  }

#if MAP_OVERLAY
  // A range test ping: answered or not, here
  void addMark(float lat, float lon, bool hit, float snr) {
    Mark& m = marks[mark_head];
    m.lat = lat; m.lon = lon; m.hit = hit;
    m.snr4 = (int8_t)(snr < -32 ? -128 : snr > 31 ? 124 : snr * 4);
    mark_head = (mark_head + 1) % MARKS;
    if (num_marks < MARKS) num_marks++;
  }
  void setSpot(bool valid, float lat, float lon) { have_spot = valid; spot_lat = lat; spot_lon = lon; }
  int crumbCount() const { return num_crumbs; }
  int markCount() const { return num_marks; }
#else
  void addMark(float, float, bool, float) { }
  void setSpot(bool, float, float) { }
  int crumbCount() const { return 0; }
  int markCount() const { return 0; }
#endif

  // Replaces all nodes: call clearNodes(), then addNode() for each. Keeps favorites and the closest ones, sorted by distance
  void clearNodes() { num_nodes = 0; }
  void addNode(const uint8_t* key, const char* name, float lat, float lon, uint32_t heard, bool relay, bool fav = false) {
    float dist = 0, dir = 0;
    if (have_me) vectorTo(me_lat, me_lon, lat, lon, dist, dir);
    if (num_nodes == MAX_NODES) {   // instead of the farthest one that isn't a favorite
      int last = MAX_NODES - 1;
      while (last >= 0 && nodes[last].fav) last--;
      if (last < 0 && fav) last = MAX_NODES - 1;
      if (last < 0 || (dist >= nodes[last].dist && fav == nodes[last].fav)) return;
      for (num_nodes--; last < num_nodes; last++) nodes[last] = nodes[last + 1];
    }
    int i = num_nodes++;
    for (; i > 0 && nodes[i - 1].dist > dist; i--) nodes[i] = nodes[i - 1];
    Node& n = nodes[i];
    n.lat = lat; n.lon = lon;
    n.dist = dist; n.dir = dir;
    n.heard = heard;
    n.relay = relay;
    n.fav = fav;
    memcpy(n.key, key, 4);
    cleanName(n.name, sizeof(n.name), name);
    if (n.name[0] == 0) snprintf(n.name, sizeof(n.name), "%02X%02X", key[0], key[1]);
  }
  static void cleanName(char* dest, size_t size, const char* src) {   // the fonts only have ASCII
    size_t n = 0;
    for (; *src && n < size - 1; src++) {
      if (*src < 32 || *src > 126 || (*src == ' ' && (n == 0 || dest[n - 1] == ' '))) continue;
      dest[n++] = *src;
    }
    while (n > 0 && dest[n - 1] == ' ') n--;
    dest[n] = 0;
  }

  /*
    Call for each received packet.
    'source': the key of the sender if known, else NULL. 'path': the start of the keys of all repeaters on the way,
    'hash_size' bytes each. Hashes are short and can match more than one node, so the one closest to the next hop is used.
    'rssi' and 'snr' tell how well it was received, 0 if that's not known.
  */
  void onPacket(const char* label, const uint8_t* source, const uint8_t* path, int hops, int hash_size, uint32_t ms, float rssi = 0, float snr = 0,
                uint8_t kind = PKT_OTHER) {
    packets++;
    Route r;
    r.len = 0;
    r.hops = hops;
    r.start = ms;
#if MAP_OVERLAY
    r.kind = kind < PKT_KINDS ? kind : PKT_OTHER;
    heard_kind[r.kind]++;
    r.bars = !(rssi < 0) ? 0 : snr >= 5 ? 4 : snr >= 0 ? 3 : snr >= -7 ? 2 : 1;   // LoRa decodes down to about -20 dB
#else
    (void)kind;
#endif
    cleanName(r.label, sizeof(r.label), label);

    bool known = have_me;
    float lat = me_lat, lon = me_lon;
    if (known) { r.lat[0] = lat; r.lon[0] = lon; r.len = 1; }
    if (hash_size > 4) hash_size = 4;
    if (rssi < 0) {   // who did we hear?
      const Node* from = hops > 0 ? findRelay(path + (hops - 1) * hash_size, hash_size) : source ? findNode(source) : NULL;
      if (from) measure(*from, rssi, snr, ms);
    }
    for (int h = hops - 1; h >= -1 && r.len < MAX_ROUTE; h--) {   // from us back to the origin
      const Node* best = NULL;
      if (h < 0) {
        if (source) best = findNode(source);
      } else {
        best = closestRelay(path + h * hash_size, hash_size, known, lat, lon);
      }
      if (!best) continue;
      if (h < 0 && source) memcpy(r.label, best->name, sizeof(r.label));
      if (r.len > 0 && best->lat == lat && best->lon == lon) continue;
      r.lat[r.len] = lat = best->lat;
      r.lon[r.len] = lon = best->lon;
      r.len++;
      known = true;
    }
    // repeaters send copies shortly after each other, so let one finish
    if (packets == 1 || ms - last_packet.start >= chainTime(last_packet.hops) - 900) last_packet = r;
    if (r.len == 0) return;
    for (int i = 0, j = r.len - 1; i < j; i++, j--) {
      float t = r.lat[i]; r.lat[i] = r.lat[j]; r.lat[j] = t;
      t = r.lon[i]; r.lon[i] = r.lon[j]; r.lon[j] = t;
    }
#if MAP_OVERLAY
    if (liveShows(r)) {   // for Live. Others don't light it up, nor are they replayed
      trips[next_trip] = r;
      next_trip = (next_trip + 1) % MAX_TRIPS;
      if (num_trips < MAX_TRIPS) num_trips++;
      trips_in++;
    }
#endif
    if (r.len == 1 && have_me) r.start += (hops < 6 ? hops + 1 : 7) * HOP_MS;   // when drawChain() gets to us
    routes[next_route] = r;
    next_route = (next_route + 1) % MAX_ROUTES;

    // the idle show follows a packet now and then
    if (idle_on && saver == SAVER_SHOW && r.len > 1 && scene != S_ROUTE && (routed_at == 0 || ms - routed_at > 25000)) {
      shown = r;
      routed_at = ms;
      startScene(S_ROUTE, ms);
    }
  }

  // ---- ping and trace

  enum TraceState { NO_TRACE, WAITING, ANSWERED, FAILED };
  // The app started one along these repeaters. It shows on the map page until a key is pressed, or for a
  // moment if there's no answer
  void onTraceSent(const uint8_t* hashes, int hash_size, int hops, uint32_t timeout, uint32_t ms) {
    if (hops < 1) return;
    trace.state = WAITING;
    trace.dismissed = false;
    trace.hops = hops;
    trace.len = hops < MAX_TRACE ? hops : MAX_TRACE;
    trace.hash_size = hash_size < 4 ? hash_size : 4;
    trace.start = ms;
    trace.timeout = timeout;
    bool known = have_me;
    float lat = me_lat, lon = me_lon;
    for (int i = 0; i < trace.len; i++) {
      TraceHop& h = trace.hop[i];
      memset(&h, 0, sizeof(h));
      memcpy(h.hash, hashes + i * hash_size, trace.hash_size);
      const Node* n = closestRelay(h.hash, hash_size, known, lat, lon);
      nameHop(h, n ? n->name : NULL);
      if (!n) continue;
      h.known = known = true;
      h.lat = lat = n->lat;
      h.lon = lon = n->lon;
    }
  }
  // For repeaters that don't share their position. Call for all contacts that can be part of a route
  void addTraceName(const uint8_t* key, const char* name) {
    for (int i = 0; i < trace.len; i++) {
      TraceHop& h = trace.hop[i];
      if (!h.known && memcmp(h.hash, key, trace.hash_size) == 0) nameHop(h, h.matches++ == 0 ? name : NULL);   // not if there are several
    }
  }
  // 'snrs' in quarters of a dB, one for each hop. 'rssi' and 'snr' are of the answer
  void onTraceAnswer(const uint8_t* hashes, int hash_size, int hops, const uint8_t* snrs, float rssi, float snr, uint32_t ms) {
    if (hops < 1) return;
    const Node* last = findRelay(hashes + (hops - 1) * hash_size, hash_size);
    if (last && rssi < 0) measure(*last, rssi, snr, ms);
    onHeardUs(hashes, hash_size, (int8_t)snrs[0] / 4.0f, ms);
    if (trace.dismissed || trace.state == ANSWERED || hops != trace.hops) return;
    trace.state = ANSWERED;
    trace.answered = ms;
    trace.took = ms - trace.start;
    trace.back = snr;
    for (int i = 0; i < trace.len; i++) trace.hop[i].snr = (int8_t)snrs[i] / 4.0f;
  }
  // While it's hidden, the map shows packets, until it's shown again
  int lastWayLength() const { return routes[(next_route + MAX_ROUTES - 1) % MAX_ROUTES].len; }
  bool isTraceShown() const { return trace.state != NO_TRACE && !trace_hidden; }
  void hideTrace(bool hide) { trace_hidden = hide; }
  // How long the last packet takes to hop along its way to us
  uint32_t packetTime() const { return chainTime(last_packet.hops); }
  TraceState traceState() const { return (TraceState)trace.state; }

  // ---- map page

  enum Key { KEY_NONE, NEXT, PREV, ENTER };
  // Returns true if the key was used, else it should change the page
  bool onKey(Key k, uint32_t ms) {
    if (trace.state != NO_TRACE && !trace_hidden) {
      trace.state = NO_TRACE;
      trace.dismissed = true;
      sel_at = ms;
      return true;
    }
    const bool me_first = have_me && hasMap(me_lat, me_lon);   // there's nothing to see without a map
    if (zoom == 0) {
      if (k != ENTER) {   // to another page. Next time we start from the beginning
        leave();
        away = true;
        return false;
      }
      if ((num_nodes == 0 && !me_first) || (radar_tab && !have_me)) return true;
      if (pickedNode()) select(findIndex(sel_key), ms);
      else select(me_first ? -1 : radar_tab ? nextBuddy(-1, 1) : 0, ms);
      zoom = hasBetween(pickedNode()) ? 1 : 2;
      return true;
    }
    if (k == ENTER) {   // closer to the same one, then to where the way there starts, then back to the overview
      const Node* n = selected();
      const bool can_close = n ? hasMap(n->lat, n->lon) : me_first;
      if (zoom == 1 && hasBetween(n)) zoom = 2;
      else if (zoom < 3 && can_close) zoom = 3;
      else zoom = zoom < 4 && n && me_first && n->dist > 30 ? 4 : 0;
      from_dist = n ? n->dist : 0;
      sel_at = ms;
      return true;
    }
    const int first = me_first ? -1 : 0, count = num_nodes - first;
    int i = at_me ? -1 : findIndex(sel_key);
    if (radar_tab && num_nodes > 0) i = nextBuddy(i, k == NEXT ? 1 : -1);
    else if (count > 0) i = first + (i - first + (k == NEXT ? 1 : count - 1)) % count;
    select(i, ms);
    return true;
  }
  void leave() { zoom = 0; picked = false; }

  // Draws the map page, or the one with the radar. Returns the time until the next frame
  int renderPage(uint32_t ms, uint32_t now, int page, int num_pages, bool radar_page = false) {
    char a[12], b[12];
    idle_on = false;
    if (radar_tab != radar_page) {
      radar_tab = radar_page;
      if (!away) leave();   // the other page is gone, as there's no map here
      cam_ready = false;
    }
    if (radar_tab && !have_me) leave();
    if (trace.state == WAITING && ms - trace.start > trace.timeout) {   // when it's seen, unless that's much later
      trace.state = ms - trace.start > trace.timeout + 60000 ? NO_TRACE : FAILED;
      trace.failed = ms;
    }
    if (trace.state == FAILED && ms - trace.failed >= FAIL_MS) trace.state = NO_TRACE;
    if (trace.state != NO_TRACE && !trace_hidden) {
      if (away) entered_at = ms;
      away = false;
      return renderTrace(ms, now);
    }
    const Node* n = selected();
    if (zoom > 0 && !n && (!at_me || !have_me || !hasMap(me_lat, me_lon))) leave();   // the contact was removed
    const bool me = zoom > 0 && at_me;
    const int mid = (PANEL + MapCanvas::W) / 2 + 1;
    const bool entered = away;   // after sleep and the idle show it goes on where it was
    if (entered) entered_at = ms;
    away = false;

    Cam to;
    const bool from_me = me || (zoom == 4 && have_me && hasMap(me_lat, me_lon));
    if (zoom >= 3 && (from_me || hasMap(n->lat, n->lon))) {
      const float mpp = 13;
      to = { from_me ? me_lat : n->lat, from_me ? me_lon : n->lon, logf(mpp) };
      to.lat += 4 * mpp / M_DEG;
    } else if (zoom > 0) {
      to = surroundingsOf(n);
      if (zoom == 1 && hasBetween(n)) to.z = (to.z + overview(50, 48).z) / 2;
    } else {
      to = overview(50, 48);
    }
    bool map = hasMap(to.lat, to.lon) || (!have_me && !n && !radar_tab);
    updateRoute(n, ms);
    const bool way = hasRoute(n);
    cv.clear();
    if (map) {
      if (entered) {   // comes in from above
        cam = cam_to = to;
        cam.z += 1.1f;
        cam_to.z = -99;
        cam_ready = true;
      }
      flyTo(to, ms, entered ? 1100 : 800);
      moveCam(ms);
      setProjection(mid);
      drawBase(ms);
      float x0, y0, x1, y1;
      if (n && have_me) {
        project(me_lat, me_lon, x0, y0);
        project(n->lat, n->lon, x1, y1);
        if (way) drawWay(ms); else dashes(x0, y0, x1, y1, ms / 120);
      } else {
        drawTrails(ms);
      }
      if (zoom > 0 && !way && arrived(ms) && expf(cam.z) < 130) {   // names would hide the way
        placeLabels({ PANEL + 5, 13, 127, 63 }, 4, NULL, ms);
        drawLabels(ms);
      } else {
        labels_cx = -1;
        num_labels = 0;
      }
      drawNodes(ms, now, n);
      drawPackets(ms);
      if (n) {
        project(n->lat, n->lon, x1, y1);
        drawFrame((int)lroundf(x1), (int)lroundf(y1), ms - sel_at);
      } else if (zoom == 0 && pickedNode()) {   // where the next zoom goes
        project(pickedNode()->lat, pickedNode()->lon, x1, y1);
        drawFrame((int)lroundf(x1), (int)lroundf(y1), ms - sel_at);
      }
      drawScale();
      cv.rect(0, 0, PANEL, MapCanvas::H, MapCanvas::CLEAR);
      for (int y = 0; y < MapCanvas::H; y++) {
        for (int x = PANEL; x < PANEL + 8; x++) {
          if (!MapCanvas::dither(x, y, (x - PANEL + 1) / 9.0f)) cv.pixel(x, y, MapCanvas::CLEAR);
        }
      }
    } else if (n) {
      cam_ready = false;
      setRadar(100, 39, 24, 1000, ms);   // the triangle is between it and the name
      drawCompass(*n, ms);
    } else {
      cam_ready = false;
      setRadar(96, 32, 31, overviewRange(), ms);
      drawRadar(ms, now);
      if (have_me) drawPackets(ms);
      if (pickedNode()) {   // where the next zoom goes
        float x, y;
        project(pickedNode()->lat, pickedNode()->lon, x, y);
        drawFrame((int)lroundf(x), (int)lroundf(y), ms - sel_at);
      }
    }

    const int slide = (int)(14 * (1 - ease((ms - sel_at) / 260.0f)));   // new names come in from the right
    if (me) {
      cv.rect(0, 0, MapCanvas::textWidth(font_bold, "You are here") + 4, 12, MapCanvas::CLEAR);
      cv.text(font_bold, slide, 9, "You are here");
      formatDegrees(a, sizeof(a), me_lat, 'N', 'S');
      formatDegrees(b, sizeof(b), me_lon, 'E', 'W');
      cv.text(font_small, 0, 26, a);
      cv.text(font_small, 0, 38, b);
      if (headingKnown(ms)) {
        drawArrow(0, 53, heading);
        cv.text(font_bold, 11, 60, direction(heading));
      } else {
        char line[36];   // likely and possible
        const int near = countReach(true), far = countReach(false);
        if (clear_range == 0) snprintf(line, sizeof(line), num_nodes == 1 ? "%d node" : "%d nodes", num_nodes);
        else if (near == far) snprintf(line, sizeof(line), "%d in reach", far);
        else snprintf(line, sizeof(line), "%d-%d in reach", near, far);
        cv.text(font_small, 0, 60, line);
        if (clear_range > 0 && num_heard > 0) {   // what that's based on
          snprintf(line, sizeof(line), "%d HEARD DIRECT", num_heard);
          cv.text(font_tiny, 0, 48, line);
        }
      }
    } else if (n) {
      const int left = n->fav ? 10 : 0, w = left + MapCanvas::textWidth(font_bold, n->name) + 4;
      cv.rect(0, 0, w < MapCanvas::W ? w : MapCanvas::W, 12, MapCanvas::CLEAR);
      if (n->fav) drawStar(3, 5, false, false);
      ticker(font_bold, left + slide, MapCanvas::W, 9, n->name, ms - sel_at);
      formatAge(b, sizeof(b), now, n->heard);
      if (have_me) {
        const char* unit = formatDistance(a, sizeof(a), from_dist + (n->dist - from_dist) * ease((ms - sel_at) / 500.0f));
        int x = cv.text(font_num, 0, 38, a);
        cv.text(font_small, x + 2, 38, unit);
        drawSignal(*n, ms - sel_at);
        drawHint(*n, b, !map, ms);
      } else {
        cv.text(font_small, 0, 31, "Heard");
        cv.text(font_title, 0, 47, b);
      }
    } else {
      snprintf(a, sizeof(a), "%d", (int)(num_nodes * ease((ms - entered_at) / 900.0f) + 0.5f));
      cv.text(font_big, 0, 25, a);
      char line[28];
      bool packet = packets > 0 && ms - last_packet.start < chainTime(last_packet.hops) + 5000;
      if (packet) {
        strcpy(line, last_packet.label);
        fitText(font_small, line, PANEL - 2);
        char* space = strlen(line) < strlen(last_packet.label) ? strrchr(line, ' ') : NULL;
        if (space) *space = 0;   // cut at a word
        cv.text(font_small, 1, 39, line);
        drawChain(0, 48, PANEL - 5, last_packet.hops, ms - last_packet.start);
        line[0] = 0;
      } else if (!have_me) {
        strcpy(line, "No position");
      } else if (!map) {
        float r = radar_range / (miles ? 1609.34f : 1000);
        if (r < 1) snprintf(line, sizeof(line), "in 0.%d %s", (int)(r * 10 + 0.5f), miles ? "mi" : "km");
        else snprintf(line, sizeof(line), "in %d %s", (int)(r + 0.5f), miles ? "mi" : "km");
      } else {
        int today = 0;
        for (int i = 0; i < num_nodes; i++) today += now <= nodes[i].heard + STALE_SECS;
        snprintf(line, sizeof(line), "%d today", today);
      }
      if (!packet) {
        cv.text(font_bold, 1, 39, num_nodes == 1 ? "node" : "nodes");
        cv.text(font_small, 1, 51, line);
      }
      for (int i = 0; i < num_pages; i++) {
        if (i == page) cv.rect(1 + i * 5, 59, 3, 3); else cv.pixel(2 + i * 5, 60);
      }
    }
    return 50;
  }

  // ---- Live: each packet's way, zoomed in on it, twice. As a tool it replays the last half hour when it's quiet

#if MAP_OVERLAY
  static const int MAX_TRIPS = 20;
  Route trips[MAX_TRIPS];   // the last packets, when they came ('start')
  int num_trips = 0, next_trip = 0;
  // Counted, not by time: times more than 24.8 days apart can't be compared
  uint32_t trips_in = 0;      // how many ever came
  uint32_t live_seen = 0;     // trips_in after the newest one that was shown, or when Live started
  // When packets come faster than they play, the newest ones go first, and none is shown later than this
  static const uint32_t LIVE_LATE_MS = 45000;
  int liveWaiting() const { return trips_in - live_seen < (uint32_t)num_trips ? (int)(trips_in - live_seen) : num_trips; }
  uint8_t live_filter = 0;              // 0: all packets, else only this PacketKind
  uint32_t heard_kind[PKT_KINDS] = {};  // packets of each kind
  bool liveShows(const Route& r) const { return live_filter == 0 || r.kind == live_filter; }
#endif
  // Live with a filter: the packets of other kinds don't cross the map either
  bool liveHides(const Route& r) const {
#if MAP_OVERLAY
    return idle_on && scene == S_LIVE && !liveShows(r);
#else
    (void)r;
    return false;
#endif
  }
  uint32_t live_at = 0;       // when the one shown started
  uint32_t live_quiet = 0;    // since when nothing is shown
  uint32_t replay_from = 0;   // the last one replayed
  bool live_playing = false, live_replay = false, replaying = false, live_tool = false;
  static uint32_t tripLoop(const Route& r) { return r.len * HOP_MS + 1400; }
#if MAP_OVERLAY
  const Route& trip(int i) const { return trips[(next_trip - num_trips + i + MAX_TRIPS) % MAX_TRIPS]; }   // 0: the oldest
#endif
  bool pickTrip(uint32_t ms) {
#if MAP_OVERLAY
    // the next one that came. If many are waiting, only the newest three, and none that is too old
    for (int waiting = liveWaiting(), i = num_trips - (waiting > 3 ? 3 : waiting); i < num_trips; i++) {
      live_seen = trips_in - (num_trips - 1 - i);
      if (ms - trip(i).start > LIVE_LATE_MS) continue;
      shown = trip(i);
      live_replay = false;
      live_at = ms;
      return true;
    }
    if (!live_tool) return false;
    for (int pass = 0; pass < 2; pass++) {   // the next one of the last half hour, round and round
      for (int i = 0; i < num_trips; i++) {
        const Route& t = trip(i);
        if (ms - t.start > 1800000UL || t.len < 2) continue;
        if (replaying && (int32_t)(t.start - replay_from) <= 0) continue;
        shown = t;
        replay_from = t.start;
        replaying = live_replay = true;
        live_at = ms;
        return true;
      }
      replaying = false;
    }
#else
    (void)ms;
#endif
    return false;
  }
  void liveStep(uint32_t ms) {
    if (live_playing) {
      bool done = ms - live_at >= 2 * tripLoop(shown);
      if (livePending() && (live_replay || ms - live_at >= tripLoop(shown))) done = true;   // what's happening now goes first
      if (!done) return;
      live_playing = false;
      live_quiet = ms;
    }
    live_playing = pickTrip(ms);
  }

public:
  // Live starts now: what came before isn't news
  void liveReset(uint32_t ms) {
#if MAP_OVERLAY
    live_seen = trips_in;
#endif
    live_quiet = ms;
    live_playing = replaying = false;
  }
  void setLiveTool(bool tool) { live_tool = tool; }
  // What Live shows from now on: 0 = all packets, else only that PacketKind. Those of other kinds that were kept
  // for the replay are let go
  void setLiveFilter(uint8_t f) {
#if MAP_OVERLAY
    f = f < PKT_KINDS ? f : 0;
    if (f == live_filter) return;
    live_filter = f;
    const int first = (next_trip - num_trips + MAX_TRIPS) % MAX_TRIPS;
    int k = 0;
    for (int i = 0; i < num_trips; i++) {   // in order, the ones to keep closer together
      const Route& t = trips[(first + i) % MAX_TRIPS];
      if (liveShows(t)) trips[(first + k++) % MAX_TRIPS] = t;
    }
    num_trips = k;
    next_trip = (first + k) % MAX_TRIPS;
    live_seen = trips_in;   // nothing is news now
#else
    (void)f;
#endif
  }
  uint8_t liveFilter() const {
#if MAP_OVERLAY
    return live_filter;
#else
    return 0;
#endif
  }
  bool liveTool() const { return live_tool; }
  bool livePending() const {
#if MAP_OVERLAY
    return liveWaiting() > 0;
#else
    return false;
#endif
  }
  uint32_t liveQuietFor(uint32_t ms) const { return live_playing ? 0 : ms - live_quiet; }
  bool mapInstalled() const { return pack.numAreas() > 0; }

  // ---- idle show

#if MAP_OVERLAY
  // Frames that look like the one before come slower, up to IDLE_SLOW_MS apart: less to draw and to send to the
  // screen, while a radar beam stops, the trails have faded or nothing moves. Never later than the next thing that's
  // known to change: the fading out, the end of a stop of the beam, the next ping from us, the envelope blinking
  enum { IDLE_FAST_MS = 50, IDLE_SLOW_MS = 250 };
  uint32_t frame_sum = 0;
  uint16_t idle_wait = IDLE_FAST_MS;
  int idleWait(uint32_t ms, uint32_t left) {
    uint32_t sum = 2166136261UL;
    for (auto& row : cv.rows) for (uint32_t w : row) sum = (sum ^ w) * 16777619UL;
    idle_wait = sum != frame_sum ? IDLE_FAST_MS : idle_wait * 2 < IDLE_SLOW_MS ? idle_wait * 2 : IDLE_SLOW_MS;
    frame_sum = sum;
    uint32_t wait = idle_wait;
    if (left > FADE_MS && left - FADE_MS < wait) wait = left - FADE_MS;
    if (beamStops() && (int32_t)(beam_hold - ms) > 0 && beam_hold - ms < wait) wait = beam_hold - ms;
    if (beamStops() && ms - beam_from < NAME_PAUSE_MS && beam_from + NAME_PAUSE_MS - ms < wait) wait = beam_from + NAME_PAUSE_MS - ms;   // a name slides
    if (3600 - ms % 3600 < wait) wait = 3600 - ms % 3600;   // drawReach()
    if (unread && 700 - ms % 700 < wait) wait = 700 - ms % 700;
    return wait > IDLE_FAST_MS ? (int)wait : IDLE_FAST_MS;
  }
#endif

  // 'clock' is empty if the time isn't known. 'has_unread': messages are waiting
  int renderIdle(uint32_t ms, uint32_t now, const char* clock, const char* date, bool has_unread) {
    unread = has_unread;
    radar_tab = false;
    if (!idle_on) {
      idle_on = true;
      cam_ready = false;
      scene_at = ms - 1000000;
      scene_ms = 0;
      if (scene != S_ROUTE) scene = S_MAP;
    }
    if (ms - scene_at >= scene_ms) nextScene(ms, clock[0] != 0);
    cv.clear();
    drawScene(ms, now, clock, date);

    uint32_t age = ms - scene_at, left = scene_ms > age ? scene_ms - age : 0;
    float level = fminf(age, left) / (float)FADE_MS;
    cv.fade(level);
    if (unread) {   // envelope
      cv.rect(116, 0, 12, 10, MapCanvas::CLEAR);
      if ((ms / 700) % 4 != 0) {
        cv.rect(118, 1, 10, 7);
        cv.rect(119, 2, 8, 5, MapCanvas::CLEAR);
        cv.line(119, 2, 122, 5);
        cv.line(126, 2, 123, 5);
      }
    }
#if MAP_OVERLAY
    return idleWait(ms, left);
#else
    return 50;
#endif
  }
  void leaveIdle() { idle_on = false; cam_ready = false; }
  // Which part of the show, from now on. The radar on its own turns slower, to follow it
  void setSaver(uint8_t s) {
    saver = s < SAVER_COUNT ? s : SAVER_SHOW;
    sweep_ms = saver == SAVER_SHOW ? 4000 : saver == SAVER_RADAR ? 14000 : saver == SAVER_NAMES ? 12000 : 7000;   // time to read them
    beam_has = false;
    live_playing = false;
    scene_ms = 0;   // starts over at the next frame
    scene_at = 0;
  }
  uint8_t getSaver() const { return saver; }
  uint32_t packetCount() const { return packets; }
  // The tour: on to the next one now
  void nextInTour(uint32_t ms) { if (idle_on && saver == SAVER_TOUR) { scene_at = ms; scene_ms = 0; } }
};
