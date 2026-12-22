// Renders the Companion 2.0 screens (src/helpers/ui/companion-new) on a PC, with made-up data, into .bin files of
// 1024-byte frames (128 x 64, 1 bit per pixel, rows of 16 bytes, leftmost pixel in the top bit). sheet.py turns them
// into PNG contact sheets. A development aid: see README.md.
//
//   preview [options] OUTDIR
//     --map FILE       a map pack (.map, made with docs/map_maker.html). Without one the map scenes fall back to radar
//     --lat X --lon Y  where we are. Default: the middle of the map's first area, or Philadelphia without a map
//     --seconds S      how long each screensaver runs (default 40)
//     --every MS       a frame every MS milliseconds of that (default 1000)
//     --h12            12 hour clock (2:37pm)
//     --km             distances in km instead of miles
//     --only A,B,...   only these outputs (names below)
//
// Writes OUTDIR/<name>.bin for:
//   saver_0_show .. saver_7_live_radar   every screensaver, in the order of enum MapView::Saver
//   live_tool, live_tool_radar           Live opened as a tool after a quiet spell: it replays the last half hour
//   status, home, inbox, chat            the screens of Ui2.h / RfTools.h

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "MapView.h"
#include "RfTools.h"   // includes Ui2.h

namespace {

struct Options {
  std::string out, map;
  bool have_pos = false;
  float lat = 39.9365f, lon = -75.158f;
  int seconds = 40, every = 1000;
  bool h12 = false, miles = true;
  std::vector<std::string> only;
};
Options opt;

const uint32_t EPOCH = 1797863820;   // Mon 21 Dec 2026 14:37:00, taken as local time
const uint32_t STEP_MS = 50;         // renderIdle() asks for a frame every 50 ms

bool wanted(const std::string& name) {
  if (opt.only.empty()) return true;
  for (auto& o : opt.only) if (o == name) return true;
  return false;
}

struct Sheet {   // frames of one output
  FILE* f = nullptr;
  int n = 0;
  explicit Sheet(const std::string& name) {
    std::string p = opt.out + "/" + name + ".bin";
    f = fopen(p.c_str(), "wb");
    if (!f) { perror(p.c_str()); exit(1); }
  }
  void add(const MapCanvas& c) {
    uint8_t b[1024];
    c.copyTo(b);
    fwrite(b, 1, sizeof(b), f);
    n++;
  }
  ~Sheet() { fclose(f); }
};

// ---- made-up nodes around us, as offsets from Philadelphia City Hall's neighbourhood

struct SampleNode { const char* name; float lat, lon; int age; bool relay_fav; };
const SampleNode NODES[] = {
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
const int NUM_NODES = sizeof(NODES) / sizeof(NODES[0]);

void addNodes(MapView& m, uint32_t now) {
  m.clearNodes();
  for (int i = 0; i < NUM_NODES; i++) {
    const SampleNode& p = NODES[i];
    uint8_t key[4] = {(uint8_t)(i + 1), 1, 2, 3};   // key[0] is what packet paths name
    m.addNode(key, p.name, opt.lat + p.lat - 39.9365f, opt.lon + p.lon + 75.158f, now - p.age, true, p.relay_fav);
  }
}

// A packet as the mesh would pass it on: paths name the nodes above by the first byte of their key
void samplePacket(MapView& m, int k, uint32_t ms) {
  static const uint8_t PATHS[][5] = {{3, 5, 7, 2, 1}, {2, 4, 1, 0, 0}, {77, 78, 79, 0, 0}, {6, 2, 0, 0, 0}};
  static const int HOPS[] = {3, 2, 3, 1};
  static const uint8_t SOURCE[4] = {5, 1, 2, 3};
  const int q = k % 4;
  m.onPacket(q == 2 ? "Channel message" : "Advert", q == 1 ? SOURCE : nullptr, PATHS[q], HOPS[q], 1, ms, -97, 6.5f);
}

std::vector<uint32_t> map_data;   // 4-byte aligned, as in flash

void setUp(MapView& m) {
  if (!map_data.empty()) m.openMap((const uint8_t*)map_data.data(), map_data.size() * 4);
  m.setMiles(opt.miles);
  m.setRadio(22, 910.525f, 62.5f, 7);
  m.setPosition(true, opt.lat, opt.lon, 0);
  addNodes(m, EPOCH);
}

void clockAt(uint32_t ms, char* clock, size_t size) {
  const uint32_t t = EPOCH + ms / 1000;
  ui2::clockText(clock, size, (t / 3600) % 24, (t / 60) % 60, opt.h12);
}

ui2::Status sampleStatus(const char* clock, const char* date) {
  ui2::Status s;
  s.clock = clock; s.date = date;
  s.batt = 87; s.batt_mv = 3982; s.charge = ui2::Battery::DRAINING; s.hours = 31;
  s.unread = 2; s.from = "Maya"; s.from_ago = 180;
  s.nodes = 14; s.hour = 3;
  s.near = "Maya"; s.near_km = 1.24f; s.near_deg = 40; s.miles = opt.miles;
  s.noise = -118; s.heard = true; s.snr = 6.5f;
  s.gps = 1; s.sats = 7; s.lat = opt.lat; s.lon = opt.lon;
  static ui2::AirLog air;   // up 3 days, a quiet hour with a busy spell, an advert of ours every 20 minutes
  if (!air.started) {
    uint32_t ms = 0, rx = 0, tx = 0;
    air.tick(ms, rx, tx);
    for (int t = 1; t <= 3 * 86400 + 4 * 3600 + 42; t++) {
      const int m = (t / 60) % 60;
      if (t > 3 * 86400 && t % 7 == 0) rx += 180 + (m > 25 && m < 40 ? 90 * (t % 3) + 200 : 0) + (m * 37 % 11 == 0 ? 400 : 0);
      if (t % 1200 == 600) tx += 1600;
      if (t % 300 == 0) tx += 150;
      air.tick(ms += 1000, rx, tx);
    }
  }
  s.air = &air;
  return s;
}

// One screensaver, as the idle screen runs it, with a packet every 4 seconds
void renderSaver(int saver, const char* name, bool tool) {
  if (!wanted(name)) return;
  std::unique_ptr<MapView> mv(new MapView());   // large: not on the stack
  MapView& m = *mv;
  setUp(m);
  m.setSaver(saver);
  m.setLiveTool(tool);
  Sheet out(name);
  uint32_t start = 1000;
  if (tool) {   // packets in the last half hour, then quiet when it's opened: a replay
    for (int k = 0; k < 6; k++) samplePacket(m, k, 1000 + k * 60000);
    start = 1000 + 10 * 60000;
  }
  m.liveReset(start);
  const int frames = opt.seconds * 1000 / STEP_MS, every = opt.every / STEP_MS > 0 ? opt.every / STEP_MS : 1;
  char clock[12];
  for (int f = 0; f < frames; f++) {
    const uint32_t ms = start + f * STEP_MS;
    if (!tool && f > 0 && f % (4000 / STEP_MS) == 0) samplePacket(m, f / (4000 / STEP_MS), ms);
    clockAt(ms, clock, sizeof(clock));
    if (saver == MapView::SAVER_STATUS) {   // as UITask::renderIdle() does: the status screen is drawn there
      ui2::drawStatus(m.canvas(), sampleStatus(clock, "Mon 21 Dec"));
    } else {
      m.renderIdle(ms, EPOCH + ms / 1000, clock, "Mon 21 Dec", f > frames * 3 / 4);
    }
    if (f % every == every - 1) out.add(m.canvas());
  }
  fprintf(stderr, "%-20s %3d frames\n", name, out.n);
}

void renderStatus() {
  if (!wanted("status")) return;
  Sheet out("status");
  MapCanvas c;
  char clock[12];
  clockAt(0, clock, sizeof(clock));
  ui2::Status s = sampleStatus(clock, "Mon 21 Dec");
  ui2::drawStatus(c, s); out.add(c);
  ui2::Status empty; empty.noise = -120;   // nothing known yet
  ui2::drawStatus(c, empty); out.add(c);
  s.charge = ui2::Battery::CHARGING; s.hours = 1.5f; s.unread = 0; s.gps = 0; s.sats = 3; s.snr = -12.25f;
  ui2::drawStatus(c, s); out.add(c);
  s.page = 1;   // the air: the sample hour, then nothing yet, then just booted
  ui2::drawStatus(c, s); out.add(c);
  empty.page = 1;
  ui2::drawStatus(c, empty); out.add(c);
  ui2::AirLog boot;
  boot.tick(4000, 0, 0); boot.tick(64000 + 4000 + 25000, 9000, 1200);
  empty.air = &boot;
  ui2::drawStatus(c, empty); out.add(c);
}

void renderHome() {
  if (!wanted("home")) return;
  Sheet out("home");
  MapCanvas c;
  ui2::HomeInfo h;
  h.name = "Trail Node"; h.hour = 14; h.minute = 37; h.h12 = opt.h12; h.date = "Mon 21 Dec";
  h.batt = 87; h.gps = true; h.ble = true; h.nodes = 14; h.unread = 2;
  h.fav = "Maya"; h.fav_km = 1.24f; h.fav_deg = 40; h.miles = opt.miles;
  ui2::drawHome(c, h); out.add(c);
  ui2::HomeInfo bare;   // first start: no time, no GPS, nobody heard
  bare.name = "MeshCore"; bare.batt = 12; bare.quiet = true;
  ui2::drawHome(c, bare); out.add(c);
  h.unread = 0; h.fav = nullptr; h.sos = 2;
  ui2::drawHome(c, h); out.add(c);
}

void sampleInbox(ui2::Inbox& in, uint32_t now) {
  const uint8_t pub[1] = {0}, hike[1] = {1};
  const uint8_t maya[6] = {1, 2, 3, 4, 5, 6}, dad[6] = {7, 7, 7, 7, 7, 7}, sam[6] = {9, 8, 7, 6, 5, 4};
  in.add(false, maya, "Maya", "On my way, at the trailhead in 10", now - 3600, 2, ui2::RECEIVED).unread = 0;
  in.add(false, maya, "Me", "Great, I'm by the car park", now - 3500, 0xFF, ui2::DELIVERED);
  in.add(true, hike, "#hike", "Jo: summit! 39.95210,-75.16420", now - 2400, 3, ui2::RECEIVED);
  in.add(false, sam, "Sam", "did you get the antenna working?", now - 900, 1, ui2::RECEIVED);
  in.add(true, pub, "Public", "Sam: anyone up?", now - 300, 2, ui2::RECEIVED);
  in.add(false, maya, "Maya", "Here now, where are you?", now - 120, 2, ui2::RECEIVED);
  in.addFav(maya, "Maya"); in.addFav(dad, "Dad");
  in.addChannel(0, "Public"); in.addChannel(1, "#hike"); in.addChannel(2, "#philly");
}

void renderInbox() {
  const uint32_t now = EPOCH;
  if (wanted("inbox")) {
    Sheet out("inbox");
    MapCanvas c;
    ui2::Inbox in;
    sampleInbox(in, now);
    for (int sel = 0; sel < 6; sel += 2) { ui2::drawInbox(c, in, sel, now); out.add(c); }
    ui2::Inbox empty;
    empty.addChannel(0, "Public");
    ui2::drawInbox(c, empty, 0, now); out.add(c);
  }
  if (wanted("chat")) {
    Sheet out("chat");
    MapCanvas c;
    ui2::Inbox in;
    sampleInbox(in, now);
    ui2::Inbox::Row r[UI2_MAX_ROWS];
    const int n = in.rows(r, UI2_MAX_ROWS);
    ui2::Here here; here.valid = true; here.lat = opt.lat; here.lon = opt.lon;
    for (int i = 0; i < n && i < 3; i++) {   // Maya, Public, Sam
      const ui2::Msg chat = in.chatOf(r[i]);
      ui2::drawChat(c, in, chat, 0, now, here); out.add(c);
      if (i == 0) { ui2::drawChat(c, in, chat, 1, now, here); out.add(c); }
    }
    for (int i = 0; i < n; i++) {   // the channel with a position in it
      const ui2::Msg chat = in.chatOf(r[i]);
      if (chat.channel && chat.key[0] == 1) { ui2::drawChat(c, in, chat, 0, now, here); out.add(c); }
    }
  }
}

void usage() {
  fprintf(stderr, "usage: preview [--map FILE] [--lat X --lon Y] [--seconds S] [--every MS] [--h12] [--km] "
                  "[--only a,b] OUTDIR\n");
  exit(2);
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> const char* { if (i + 1 >= argc) usage(); return argv[++i]; };
    if (a == "--map") opt.map = next();
    else if (a == "--lat") { opt.lat = atof(next()); opt.have_pos = true; }
    else if (a == "--lon") { opt.lon = atof(next()); opt.have_pos = true; }
    else if (a == "--seconds") opt.seconds = atoi(next());
    else if (a == "--every") opt.every = atoi(next());
    else if (a == "--h12") opt.h12 = true;
    else if (a == "--km") opt.miles = false;
    else if (a == "--only") {
      std::string s = next();
      for (size_t p = 0; p <= s.size();) {
        size_t q = s.find(',', p);
        if (q == std::string::npos) q = s.size();
        if (q > p) opt.only.push_back(s.substr(p, q - p));
        p = q + 1;
      }
    } else if (a[0] == '-' || !opt.out.empty()) usage();
    else opt.out = a;
  }
  if (opt.out.empty()) usage();

  if (!opt.map.empty()) {
    FILE* f = fopen(opt.map.c_str(), "rb");
    if (!f) { perror(opt.map.c_str()); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    map_data.assign((size + 3) / 4, 0);
    if (fread(map_data.data(), 1, size, f) != (size_t)size) { perror(opt.map.c_str()); return 1; }
    fclose(f);
    MapPack pack;
    if (!pack.open((const uint8_t*)map_data.data(), map_data.size() * 4)) {
      fprintf(stderr, "%s: not a map pack\n", opt.map.c_str());
      return 1;
    }
    if (!opt.have_pos) { opt.lat = pack.area(0)->lat; opt.lon = pack.area(0)->lon; }
    fprintf(stderr, "map: %d areas, '%s', at %.4f %.4f\n", pack.numAreas(), pack.area(0)->name, opt.lat, opt.lon);
  } else {
    fprintf(stderr, "no map: the map scenes fall back to radar\n");
  }

  static const char* const SAVERS[] = {"saver_0_show", "saver_1_radar", "saver_2_tour", "saver_3_live", "saver_4_names",
                                       "saver_5_clock", "saver_6_status", "saver_7_live_radar"};
  static_assert(sizeof(SAVERS) / sizeof(SAVERS[0]) == MapView::SAVER_COUNT, "a name for each MapView::Saver");
  for (int s = 0; s < MapView::SAVER_COUNT; s++) renderSaver(s, SAVERS[s], false);
  renderSaver(MapView::SAVER_LIVE, "live_tool", true);
  renderSaver(MapView::SAVER_LIVE_RADAR, "live_tool_radar", true);
  renderStatus();
  renderHome();
  renderInbox();
  return 0;
}
