// Drives MapView (src/helpers/ui/companion-new) the way the firmware does, for the web preview of the map maker.
// The same code is compiled to WebAssembly (mapview_wasm.cpp) and natively (native.cpp), so that check.sh can compare
// their frames byte for byte. The screensavers are run exactly as tools/ui-preview/preview.cpp runs them, which
// check.sh compares too.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The free camera of renderMap() needs MapView's drawing steps, which are private. Nothing else is changed: the
// firmware headers are used as they are
#define private public
#include "MapView.h"
#undef private

namespace webpreview {

// A made-up node, placed at (where we are + lat, lon) - ref
struct SampleNode {
  char name[28];
  float lat, lon;
  int age;          // seconds since it was heard
  bool relay_fav;   // a favorite (and a repeater)
};

class Harness {
public:
  enum Mode { NONE, SAVER, PAGE };
  enum { MAX_SAMPLES = 32 };
  static const uint32_t STEP_MS = 50;   // the firmware draws a frame every 50 ms

  // ---- what to show: set these, then start a saver or the page
  const uint8_t* map = NULL;   // 4-byte aligned
  uint32_t map_size = 0;
  bool have_pos = false;       // else: the middle of the map's first area
  float lat = 39.9365f, lon = -75.158f;
  bool miles = true, h12 = false;
  uint32_t epoch = 1797863820;   // Mon 21 Dec 2026 14:37:00, taken as local time
  char date[16] = "Mon 21 Dec";
  bool packets = true;           // one every 4 seconds
  SampleNode nodes[MAX_SAMPLES];
  int num_nodes = 0;
  float ref_lat = 39.9365f, ref_lon = -75.158f;

  MapView* view = NULL;
  Mode mode = NONE;
  int saver = 0;
  bool tool = false;
  uint32_t start = 1000;
  int frame = 0, frames = 0;   // frames: of the whole run, the last quarter with a message waiting (as preview.cpp)
  int page = 1, num_pages = 3;
  bool unread = false;

  Harness() { defaultNodes(); }
  ~Harness() { delete view; }

  // The nodes of tools/ui-preview/preview.cpp, made-up ones around Philadelphia
  void defaultNodes() {
    static const SampleNode N[] = {
      {"PHL City Hall Rptr", 39.9526f, -75.1635f, 40, true},
      {"Fishtown \xF0\x9F\x97\xBC", 39.973f, -75.130f, 130, false},
      {"West Philly", 39.957f, -75.225f, 300, false},
      {"Point Breeze", 39.931f, -75.183f, 75, false},
      {"Manayunk Tower", 40.027f, -75.226f, 900, false},
      {"Northeast", 40.045f, -75.055f, 1500, true},
      {"Germantown", 40.036f, -75.175f, 420, false},
      {"Camden Waterfront Repeater", 39.938f, -75.108f, 200000, true},
      {"Cherry Hill", 39.93f, -75.02f, 9000, false},
      {"Media", 39.917f, -75.39f, 3000, false},
    };
    num_nodes = sizeof(N) / sizeof(N[0]);
    memcpy(nodes, N, sizeof(N));
    ref_lat = 39.9365f;
    ref_lon = -75.158f;
  }

  bool openMap(const uint8_t* data, uint32_t size) {
    MapPack p;
    delete view;   // what's shown starts over, with the new map
    view = NULL;
    mode = NONE;
    if (!data || !p.open(data, size)) { map = NULL; map_size = 0; return false; }
    map = data;
    map_size = size;
    return true;
  }
  float defaultLat() const { MapPack p; return map && p.open(map, map_size) ? p.area(0)->lat : 39.9365f; }
  float defaultLon() const { MapPack p; return map && p.open(map, map_size) ? p.area(0)->lon : -75.158f; }

  uint32_t now() const { return start + frame * STEP_MS; }

  // ---- as preview.cpp

  void addNodes(MapView& m, uint32_t t) {
    m.clearNodes();
    for (int i = 0; i < num_nodes; i++) {
      const SampleNode& p = nodes[i];
      uint8_t key[4] = {(uint8_t)(i + 1), 1, 2, 3};   // key[0] is what packet paths name
      m.addNode(key, p.name, lat + p.lat - ref_lat, lon + p.lon - ref_lon, t - p.age, true, p.relay_fav);
    }
  }
  static void samplePacket(MapView& m, int k, uint32_t ms) {
    static const uint8_t PATHS[][5] = {{3, 5, 7, 2, 1}, {2, 4, 1, 0, 0}, {77, 78, 79, 0, 0}, {6, 2, 0, 0, 0}};
    static const int HOPS[] = {3, 2, 3, 1};
    static const uint8_t SOURCE[4] = {5, 1, 2, 3};
    const int q = k % 4;
    m.onPacket(q == 2 ? "Channel message" : "Advert", q == 1 ? SOURCE : NULL, PATHS[q], HOPS[q], 1, ms, -97, 6.5f);
  }
  void setUp(MapView& m) {
    if (!have_pos) { lat = defaultLat(); lon = defaultLon(); }
    if (map) m.openMap(map, map_size);
    m.setMiles(miles);
    m.setRadio(22, 910.525f, 62.5f, 7);
    m.setPosition(true, lat, lon, 0);
    addNodes(m, epoch);
  }
  void clockAt(uint32_t ms, char* clock, size_t size) const {   // as ui2::clockText()
    const uint32_t t = epoch + ms / 1000;
    const int hour = (t / 3600) % 24, minute = (t / 60) % 60;
    if (!h12) snprintf(clock, size, "%02d:%02d", hour, minute);
    else snprintf(clock, size, "%d:%02d%s", hour % 12 ? hour % 12 : 12, minute, hour < 12 ? "am" : "pm");
  }

  void fresh() {
    delete view;
    view = new MapView();   // large: not on the stack
    frame = 0;
  }

  // A screensaver (MapView::Saver), as the idle screen runs it. 'tool': Live opened as a tool after 10 quiet
  // minutes, which replays the last half hour. 'total': frames of the run (for the message envelope), 0 = no messages
  void startSaver(int s, bool as_tool, int total) {
    fresh();
    mode = SAVER;
    saver = s;
    tool = as_tool;
    frames = total;
    MapView& m = *view;
    setUp(m);
    m.setSaver(s);
    m.setLiveTool(as_tool);
    start = 1000;
    if (as_tool) {
      for (int k = 0; k < 6; k++) samplePacket(m, k, 1000 + k * 60000);
      start = 1000 + 10 * 60000;
    }
    m.liveReset(start);
  }

  // The map page, with the nodes if there are any, until a key is pressed
  void startPage() {
    fresh();
    mode = PAGE;
    start = 1000;
    setUp(*view);
  }
  void key(int k) {   // MapView::Key: NEXT, PREV, ENTER
    if (mode == PAGE) view->onKey((MapView::Key)k, now());
  }

  // One step of 50 ms. Returns the canvas of the frame
  const MapCanvas& step() {
    MapView& m = *view;
    const uint32_t ms = now();
    char clock[12];
    clockAt(ms, clock, sizeof(clock));
    if (mode == SAVER) {
      if (!tool && packets && frame > 0 && frame % (4000 / STEP_MS) == 0) samplePacket(m, frame / (4000 / STEP_MS), ms);
      const bool msg = frames > 0 ? frame > frames * 3 / 4 : unread;
      m.renderIdle(ms, epoch + ms / 1000, clock, date, msg);   // SAVER_STATUS is drawn by Ui2.h on the device, not here
    } else if (mode == PAGE) {
      if (packets && frame > 0 && frame % (4000 / STEP_MS) == 0) samplePacket(m, frame / (4000 / STEP_MS), ms);
      m.setPosition(true, lat, lon, ms);   // as UITask::updateMap()
      m.renderPage(ms, epoch + ms / 1000, page, num_pages, false);
    }
    frame++;
    return m.cv;
  }

  // The map alone, as the firmware draws it under everything else: 'mpp' metres per pixel, centred on lat, lon.
  // 'panel': as on the map page, the text panel at the left and the map centred in the rest. 'names': the names and
  // symbols that fit, as the device places them (it only shows them zoomed in, below 130 m per pixel)
  const MapCanvas& renderMap(float at_lat, float at_lon, float mpp, bool panel, bool names, uint32_t ms) {
    if (!view || mode != NONE) { fresh(); mode = NONE; if (map) view->openMap(map, map_size); }
    MapView& m = *view;
    m.setMiles(miles);
    m.cam = { at_lat, at_lon, logf(mpp) };
    m.cam_ready = false;
    const int mid = (MapView::PANEL + MapCanvas::W) / 2 + 1;
    m.setProjection(panel ? mid : 64);
    m.cv.clear();
    m.drawBase(ms);
    if (names) {
      m.labels_cx = -1;   // places them anew
      m.placeLabels({ (int16_t)(panel ? MapView::PANEL + 5 : 1), 1, 126, 62 }, panel ? 4 : MapView::MAX_LABELS, NULL, 0);
      m.drawLabels(100000);
    } else {
      m.num_labels = 0;
    }
    m.drawScale();
    if (panel) {
      m.cv.rect(0, 0, MapView::PANEL, MapCanvas::H, MapCanvas::CLEAR);
      for (int y = 0; y < MapCanvas::H; y++) {
        for (int x = MapView::PANEL; x < MapView::PANEL + 8; x++) {
          if (!MapCanvas::dither(x, y, (x - MapView::PANEL + 1) / 9.0f)) m.cv.pixel(x, y, MapCanvas::CLEAR);
        }
      }
    }
    return m.cv;
  }
};

}  // namespace webpreview
