// WebAssembly entry points of the map renderer, used by mapview.js. See harness.h and README.md
#include "harness.h"

void* operator new(size_t n) { return malloc(n); }
void* operator new[](size_t n) { return malloc(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

#define EXPORT(name) extern "C" __attribute__((export_name(#name)))

static webpreview::Harness* h = NULL;
static uint8_t* map_buf = NULL;
static uint8_t frame[1024];
static char text[64];

static webpreview::Harness& harness() {
  if (!h) h = new webpreview::Harness();
  return *h;
}

// Room for a map pack of 'size' bytes, to be written by JavaScript before mv_open()
EXPORT(mv_buffer) uint8_t* mv_buffer(uint32_t size) {
  free(map_buf);
  map_buf = (uint8_t*)malloc(size + 4);
  return map_buf;
}
// Returns the number of areas, 0 if it isn't a valid map pack
EXPORT(mv_open) int mv_open(uint32_t size) {
  webpreview::Harness& x = harness();
  if (!x.openMap(map_buf, size)) return 0;
  MapPack p;
  p.open(map_buf, size);
  return p.numAreas();
}
EXPORT(mv_text) char* mv_text() { return text; }   // for strings from JavaScript, 63 bytes at most

// Where we are (have_pos 0: the middle of the first area), miles or km, 12 or 24 hours, a packet every 4 s or not,
// and the local time at the start, in seconds since 1970
EXPORT(mv_settings) void mv_settings(int have_pos, float lat, float lon, int miles, int h12, int packets, uint32_t epoch) {
  webpreview::Harness& x = harness();
  x.have_pos = have_pos;
  if (have_pos) { x.lat = lat; x.lon = lon; }
  x.miles = miles;
  x.h12 = h12;
  x.packets = packets;
  x.epoch = epoch;
}
EXPORT(mv_date) void mv_date() { strncpy(harness().date, text, sizeof(harness().date) - 1); }   // from mv_text()

// The made-up nodes: the default ones, or none and then one by one, with the name in mv_text()
EXPORT(mv_nodes_default) void mv_nodes_default() { harness().defaultNodes(); }
EXPORT(mv_nodes_clear) void mv_nodes_clear(float ref_lat, float ref_lon) {
  webpreview::Harness& x = harness();
  x.num_nodes = 0;
  x.ref_lat = ref_lat;
  x.ref_lon = ref_lon;
}
EXPORT(mv_node_add) int mv_node_add(float lat, float lon, int age, int fav) {
  webpreview::Harness& x = harness();
  if (x.num_nodes >= webpreview::Harness::MAX_SAMPLES) return 0;
  webpreview::SampleNode& n = x.nodes[x.num_nodes++];
  memset(n.name, 0, sizeof(n.name));
  strncpy(n.name, text, sizeof(n.name) - 1);
  n.lat = lat; n.lon = lon; n.age = age; n.relay_fav = fav;
  return 1;
}

EXPORT(mv_saver) void mv_saver(int saver, int tool, int total) { harness().startSaver(saver, tool, total); }
EXPORT(mv_page) void mv_page(int page, int num_pages) {
  webpreview::Harness& x = harness();
  x.page = page;
  x.num_pages = num_pages;
  x.startPage();
}
EXPORT(mv_key) void mv_key(int k) { harness().key(k); }
EXPORT(mv_unread) void mv_unread(int on) { harness().unread = on; }
// 50 ms on. Returns the frame: 1024 bytes, 16 to a row, the leftmost pixel in the top bit
EXPORT(mv_step) uint8_t* mv_step() {
  harness().step().copyTo(frame);
  return frame;
}
EXPORT(mv_map) uint8_t* mv_map(float lat, float lon, float mpp, int panel, int names, uint32_t ms) {
  harness().renderMap(lat, lon, mpp, panel, names, ms).copyTo(frame);
  return frame;
}
// Of the map page now: zoom level (0 = overview .. 4), metres per pixel, and the time in ms
EXPORT(mv_zoom) int mv_zoom() { webpreview::Harness& x = harness(); return x.view ? x.view->zoomLevel() : 0; }
EXPORT(mv_mpp) float mv_mpp() { webpreview::Harness& x = harness(); return x.view ? expf(x.view->cameraScale()) : 0; }
EXPORT(mv_ms) uint32_t mv_ms() { return harness().now(); }
