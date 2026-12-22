// Renders the Companion 2.0 screens for the fork's web site (web/): single screens and short animations, with
// made-up names and messages around a public place (central London by default), into .bin files of 1024-byte frames
// like preview.cpp. anim.py turns them into PNGs and animated PNGs. See README.md.
//
//   shots [options] OUTDIR
//     --map FILE       a map pack (docs/map_maker.html) of the place, for the map page and the map screensavers
//     --lat X --lon Y  where we are (default: the middle of the map's first area, or central London)
//     --h12            12 hour clock
//     --km             km instead of miles
//     --only A,B,...   only these shots
//
// Writes OUTDIR/<name>.bin for every shot and OUTDIR/shots.txt with a line "<name> <millis per frame> <frames>" each.
// The animations drive the screens the way UITask does: the same draw calls, glides and motions (Motion.h), with the
// tap dots in the top right corner while taps are being counted.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "MapView.h"
#include "RfTools.h"   // includes Ui2.h and Motion.h

namespace {

struct Options {
  std::string out, map;
  bool have_pos = false;
  float lat = 51.5072f, lon = -0.1276f;   // Trafalgar Square, give or take
  bool h12 = false, miles = true;
  std::vector<std::string> only;
} opt;

const uint32_t EPOCH = 1797863820;   // Mon 21 Dec 2026 14:37:00, taken as local time
const char* const DATE = "Mon 21 Dec";
FILE* manifest = nullptr;

bool wanted(const std::string& name) {
  if (opt.only.empty()) return true;
  for (auto& o : opt.only) if (o == name) return true;
  return false;
}

// The frames of one shot, a fixed time apart
struct Shot {
  std::string name;
  int every;
  FILE* f = nullptr;
  int n = 0;
  Shot(const std::string& nm, int ms) : name(nm), every(ms) {
    std::string p = opt.out + "/" + name + ".bin";
    f = fopen(p.c_str(), "wb");
    if (!f) { perror(p.c_str()); exit(1); }
  }
  void add(const MapCanvas& c, int times = 1) {
    uint8_t b[1024];
    c.copyTo(b);
    for (int i = 0; i < times; i++) { fwrite(b, 1, sizeof(b), f); n++; }
  }
  ~Shot() {
    fclose(f);
    fprintf(manifest, "%s %d %d\n", name.c_str(), every, n);
    fprintf(stderr, "%-16s %4d frames, %d ms each\n", name.c_str(), n, every);
  }
};

void still(const char* name, const std::function<void(MapCanvas&)>& draw) {
  if (!wanted(name)) return;
  MapCanvas c;
  draw(c);
  Shot s(name, 1000);
  s.add(c);
}

// ---- made-up nodes, as km east and north of where we are

struct SampleNode { const char* name; float east, north; int age; bool relay, fav; };
const SampleNode NODES[] = {
  {"Bridge Rptr", 0.7f, -0.5f, 40, true, false},
  {"Kit", 1.3f, 1.4f, 130, false, true},
  {"Hill Rptr", -2.6f, 3.1f, 300, true, false},
  {"Ana", -1.0f, -1.3f, 75, false, false},
  {"Tower Rptr", 3.9f, 0.6f, 900, true, false},
  {"Ben", -3.4f, -2.6f, 1500, false, true},
  {"Dock Rptr", 5.2f, -1.9f, 420, true, false},
  {"North Hill Repeater", 1.0f, 6.4f, 200000, true, false},
  {"Jo", 6.5f, -4.2f, 9000, false, false},
  {"Base Camp", -6.8f, 1.2f, 3000, false, false},
};
const int NUM_NODES = sizeof(NODES) / sizeof(NODES[0]);

float latOf(float north) { return opt.lat + north / 111.32f; }
float lonOf(float east) { return opt.lon + east / (111.32f * cosf(opt.lat * 0.0174533f)); }

void addNodes(MapView& m, uint32_t now) {
  m.clearNodes();
  for (int i = 0; i < NUM_NODES; i++) {
    const SampleNode& p = NODES[i];
    uint8_t key[4] = {(uint8_t)(i + 1), 1, 2, 3};   // key[0] is what packet paths name
    m.addNode(key, p.name, latOf(p.north), lonOf(p.east), now - p.age, p.relay, p.fav);
  }
}

// A packet as the mesh would pass it on: paths name the nodes above by the first byte of their key
void samplePacket(MapView& m, int k, uint32_t ms) {
  static const uint8_t PATHS[][5] = {{3, 5, 7, 1, 0}, {1, 4, 0, 0, 0}, {5, 1, 0, 0, 0}, {7, 5, 3, 0, 0}};
  static const int HOPS[] = {4, 2, 2, 3};
  static const uint8_t SOURCE[4] = {2, 1, 2, 3};   // Kit
  static const char* const LABELS[] = {"Advert", "Direct message", "Channel message", "Advert"};
  const int q = k % 4;
  m.onPacket(LABELS[q], q == 1 ? SOURCE : nullptr, PATHS[q], HOPS[q], 1, ms, -97, 6.5f);
}

std::vector<uint32_t> map_data;   // 4-byte aligned, as in flash

std::unique_ptr<MapView> newMap() {
  std::unique_ptr<MapView> mv(new MapView());   // large: not on the stack
  MapView& m = *mv;
  if (!map_data.empty()) m.openMap((const uint8_t*)map_data.data(), map_data.size() * 4);
  m.setMiles(opt.miles);
  m.setRadio(22, 869.618f, 62.5f, 8);
  m.setPosition(true, opt.lat, opt.lon, 0);
  addNodes(m, EPOCH);
  return mv;
}

void clockAt(uint32_t ms, char* clock, size_t size) {
  const uint32_t t = EPOCH + ms / 1000;
  ui2::clockText(clock, size, (t / 3600) % 24, (t / 60) % 60, opt.h12);
}

// ---- the inbox

const uint8_t KIT[6] = {2, 1, 2, 3, 4, 5}, ANA[6] = {4, 1, 2, 3, 4, 5}, BEN[6] = {6, 1, 2, 3, 4, 5};
const uint8_t PUBLIC[1] = {0}, HIKE[1] = {1};

void sampleInbox(ui2::Inbox& in, uint32_t now) {
  char spot[64];
  snprintf(spot, sizeof(spot), "Jo: at the top %.5f,%.5f", latOf(0.9f), lonOf(-1.1f));
  in.add(false, KIT, "Kit", "On my way, at the bridge in 10", now - 3600, 2, ui2::RECEIVED).unread = 0;
  ui2::Msg& mine = in.add(false, KIT, "Me", "Great, I'm by the gate", now - 3500, 0xFF, ui2::DELIVERED);
  mine.repeats = 2;
  in.add(true, PUBLIC, "Public", "Sam: anyone on tonight?", now - 1500, 2, ui2::RECEIVED);
  in.add(false, ANA, "Ana", "did you get the antenna up?", now - 900, 1, ui2::RECEIVED);
  in.add(true, HIKE, "#hike", spot, now - 240, 3, ui2::RECEIVED);
  in.add(false, KIT, "Kit", "Here now, where are you?", now - 120, 2, ui2::RECEIVED);
  in.addFav(KIT, "Kit"); in.addFav(BEN, "Ben");
  in.addChannel(0, "Public"); in.addChannel(1, "#hike"); in.addChannel(2, "#town");
}

ui2::Here here() {
  ui2::Here h;
  h.valid = true; h.lat = opt.lat; h.lon = opt.lon; h.miles = opt.miles;
  return h;
}

ui2::HomeInfo sampleHome(int unread) {
  ui2::HomeInfo h;
  h.name = "Pocket Node"; h.hour = 14; h.minute = 37; h.h12 = opt.h12; h.date = DATE;
  h.batt = 87; h.gps = true; h.ble = false; h.nodes = 14; h.unread = unread;
  h.fav = "Kit"; h.fav_km = 1.9f; h.fav_deg = 43; h.miles = opt.miles;
  return h;
}

ui2::Status sampleStatus(const char* clock) {
  ui2::Status s;
  s.clock = clock; s.date = DATE;
  s.batt = 87; s.batt_mv = 3982; s.charge = ui2::Battery::DRAINING; s.hours = 31;
  s.unread = 4; s.from = "Kit"; s.from_ago = 120;
  s.nodes = 14; s.hour = 3;
  s.near = "Kit"; s.near_km = 1.9f; s.near_deg = 43; s.miles = opt.miles;
  s.noise = -118; s.heard = true; s.snr = 6.5f;
  s.gps = 1; s.sats = 9; s.lat = opt.lat; s.lon = opt.lon;
  return s;
}

// ---- an animation: what UITask would put on the screen, frame by frame

struct Film {
  Shot shot;
  ui2::Motion motion;
  uint32_t ms = 100000;   // millis() as the screens see it
  int taps = 0;           // dots in the corner
  std::function<void(MapCanvas&, uint32_t)> scene;

  Film(const char* name, int every) : shot(name, every) {}

  void frame() {
    MapCanvas c;
    if (scene) scene(c, ms);
    MapCanvas o = motion.frame(c, ms);
    if (taps > 0) {   // as UITask draws them
      const int w = taps * 4 + 3;
      o.rect(128 - w, 0, w, 6);
      for (int i = 0; i < taps; i++) o.rect(128 - w + 2 + i * 4, 2, 2, 2, MapCanvas::CLEAR);
    }
    shot.add(o);
    ms += shot.every;
  }
  void run(int millis) { for (int t = 0; t < millis; t += shot.every) frame(); }
  // Taps being counted: a dot each, then what they do
  void tap(int n) {
    for (int i = 1; i <= n; i++) { taps = i; run(160); }
    run(200);
    taps = 0;
  }
  void go(uint8_t kind, std::function<void(MapCanvas&, uint32_t)> s) {
    motion.begin(kind, ms);
    scene = s;
  }
};

// Home, the ring, the inbox, a conversation, a quick reply and how it went
void filmTour() {
  if (!wanted("tour")) return;
  Film f("tour", 40);
  ui2::Inbox in;
  sampleInbox(in, EPOCH);
  ui2::Replies replies;
  replies.learn("Coming up now");
  const uint32_t now = EPOCH;

  ui2::HomeInfo home = sampleHome(in.unread());
  f.scene = [&](MapCanvas& c, uint32_t) { ui2::drawHome(c, home); };
  f.run(1600);

  // the ring
  ui2::Ring ring;
  ring.clear("Home");
  ring.add("Inbox", 0); ring.add("SOS", 1); ring.add("Tools", 2); ring.add("Settings", 3);
  ui2::Glide turn, pop;
  turn.jump(0); pop.jump(1);
  f.tap(3);
  f.go(ui2::M_PRESENT, [&](MapCanvas& c, uint32_t ms) { ui2::drawRing(c, ring, turn.value(ms), pop.value(ms)); });
  f.run(900);
  for (int k = 1; k <= 4; k++) {   // around it and back to the inbox, to show it turning
    f.tap(2);
    ring.next(); turn.set(k, f.ms); pop.run(0, 1, f.ms, 200);
    f.run(k < 4 ? 400 : 700);
  }

  // the inbox
  int row = 0;
  ui2::Glide hl;
  hl.jump(0);
  f.tap(3);
  f.go(ui2::M_PUSH, [&](MapCanvas& c, uint32_t ms) { ui2::drawInbox(c, in, row, now, hl.value(ms)); });
  f.run(1300);
  f.tap(2);
  row = 1; hl.run(hl.value(f.ms), 1, f.ms, 200);
  f.run(1100);

  // the channel with a position in it
  ui2::Inbox::Row rows[UI2_MAX_ROWS];
  in.rows(rows, UI2_MAX_ROWS);
  ui2::Msg chat = in.chatOf(rows[1]);
  in.readChat(chat);
  const ui2::Here h = here();
  f.tap(3);
  f.go(ui2::M_PUSH, [&](MapCanvas& c, uint32_t) { ui2::drawChat(c, in, chat, 0, now, h); });
  f.run(1800);

  // its ring, and Reply
  ui2::Ring cring;
  ui2::chatRing(cring, "#hike", true);
  turn.jump(0); pop.jump(1);
  f.tap(3);
  f.go(ui2::M_PRESENT, [&](MapCanvas& c, uint32_t ms) { ui2::drawRing(c, cring, turn.value(ms), pop.value(ms)); });
  f.run(1000);

  // the quick replies
  int pick = 0;
  ui2::Glide wheel;
  wheel.jump(0);
  f.tap(3);
  f.go(ui2::M_PUSH, [&](MapCanvas& c, uint32_t ms) { ui2::drawPicker(c, "#hike", replies, pick, wheel.value(ms)); });
  f.run(1000);
  f.tap(2);
  pick = 1; wheel.set(1, f.ms);
  f.run(1000);

  // a moment to take it back
  const char* text = replies.at(1);
  const uint32_t t0 = f.ms + 520;   // after the taps
  f.tap(3);
  f.go(ui2::M_PUSH, [&](MapCanvas& c, uint32_t ms) {
    const uint32_t gone = ms - t0;
    ui2::drawSending(c, "#hike", text, gone < 2500 ? 2500 - gone : 0, 2500);
  });
  f.run(2500);

  // sent, and how it went
  ui2::Msg& m = in.add(true, HIKE, "Me", text, now + 20, 0xFF, ui2::SENT);
  m.flags |= ui2::MSG_HASHED;
  ui2::Glide shift;
  shift.run(ui2::chatStep(in, chat, 0), 0, f.ms, 380);
  f.go(ui2::M_POP, [&](MapCanvas& c, uint32_t ms) {
    if (shift.moving(ms)) ui2::drawChat(c, in, chat, 0, now + 20, h, (int)lroundf(shift.value(ms)), 0);
    else ui2::drawChat(c, in, chat, 0, now + 20, h);
  });
  f.run(1500);
  in.at(0).repeats = 1;
  f.run(1200);
  in.at(0).repeats = 3;
  f.run(2400);
}

// Typing with taps: the highlight goes over the rows by itself; two taps move on sooner, three pick
void filmKeyboard() {
  if (!wanted("keyboard")) return;
  Film f("keyboard", 40);
  ui2::Keyboard kb;
  kb.learn("Kit: meet at the bridge?");
  kb.begin(f.ms);
  ui2::Glide rowg, keyg;
  rowg.jump(0); keyg.jump(0);
  int was_row = 0, was_key = 0;
  bool was_in = false;
  f.scene = [&](MapCanvas& c, uint32_t ms) {
    kb.tick(ms, f.taps > 0);
    if (kb.in_row != was_in) keyg.jump(kb.key);
    else if (kb.key != was_key) keyg.run(keyg.value(ms), kb.key, ms, kb.key == 0 ? 260 : 160);
    if (kb.row != was_row) rowg.run(rowg.value(ms), kb.row, ms, kb.row == 0 ? 300 : 180);
    was_row = kb.row; was_key = kb.key; was_in = kb.in_row;
    ui2::drawKeyboard(c, kb, "Kit", ms, rowg.value(ms), keyg.value(ms));
  };
  // the user: waits for the row (or moves on sooner), picks it, then the key
  auto letterRowOf = [&](char ch) {
    for (int r = 0; r < kb.rows(); r++)
      if (kb.kind(r) == ui2::Keyboard::LETTERS_ROW && strchr(ui2::KEY_ROWS[kb.letterRow(r)], ch)) return r;
    return -1;
  };
  auto reach = [&](int r, int k) {   // k < 0: just the row
    while (!kb.in_row && kb.row != r) { f.tap(2); kb.step(f.ms); f.run(240); }
    if (k < 0) return;
    f.tap(3); kb.pick(f.ms); f.run(300);
    while (kb.in_row && kb.key != k) { f.tap(2); kb.step(f.ms); f.run(200); }
  };
  f.run(1400);
  const int r = letterRowOf('h');
  reach(r, (int)(strchr(ui2::KEY_ROWS[kb.letterRow(r)], 'h') - ui2::KEY_ROWS[kb.letterRow(r)]));
  f.tap(3); kb.pick(f.ms); f.run(900);       // "H", and words to finish it
  reach(0, 0);
  f.tap(3); kb.pick(f.ms); f.run(800);       // "Here "
  f.run(2600);                               // it goes on by itself
  reach(kb.rows() - 1, 1);
  f.tap(3);
  kb.pick(f.ms);
  const uint32_t t0 = f.ms;
  f.go(ui2::M_PUSH, [&, t0](MapCanvas& c, uint32_t ms) {
    const uint32_t gone = ms - t0;
    ui2::drawSending(c, "Kit", kb.text, gone < 2500 ? 2500 - gone : 0, 2500);
  });
  f.run(1600);
}

// A screensaver or view of MapView, with a packet every few seconds
void filmSaver(const char* name, int saver, int seconds, int every_ms, bool tool = false, int packet_ms = 4000) {
  if (!wanted(name)) return;
  auto mv = newMap();
  MapView& m = *mv;
  m.setSaver(saver);
  m.setLiveTool(tool);
  Shot out(name, every_ms);
  uint32_t start = 1000;
  if (tool) {   // packets in the last half hour, then quiet: a replay
    for (int k = 0; k < 6; k++) samplePacket(m, k, 1000 + k * 60000);
    start = 1000 + 10 * 60000;
  }
  m.liveReset(start);
  char clock[12];
  int k = 0;
  uint32_t next_packet = start + (saver == MapView::SAVER_LIVE || saver == MapView::SAVER_LIVE_RADAR ? 600 : packet_ms);
  const uint32_t WARM_MS = 1500;   // the fade in, and the first packet on its way
  for (uint32_t t = 0; t < (uint32_t)seconds * 1000 + WARM_MS; t += 50) {
    const uint32_t ms = start + t;
    if (!tool && packet_ms > 0 && ms >= next_packet) { samplePacket(m, k++, ms); next_packet += packet_ms; }
    clockAt(ms, clock, sizeof(clock));
    if (saver == MapView::SAVER_STATUS) ui2::drawStatus(m.canvas(), sampleStatus(clock));
    else m.renderIdle(ms, EPOCH + ms / 1000, clock, DATE, false);
    if (t >= WARM_MS && t % every_ms == 0) out.add(m.canvas());   // from when there's something to see
  }
}

// The map page, at its zoom levels
void filmMapPage() {
  if (!wanted("map_page") || map_data.empty()) return;
  auto mv = newMap();
  MapView& m = *mv;
  Shot out("map_page", 50);
  uint32_t ms = 5000;
  auto run = [&](int millis, bool keep = true) {
    for (int t = 0; t < millis; t += 50, ms += 50) {
      m.renderPage(ms, EPOCH + ms / 1000, 1, 4);
      if (keep) out.add(m.canvas());
    }
  };
  run(1200, false);   // it comes in from above, counting the nodes
  run(1800);
  m.onKey(MapView::ENTER, ms); run(2400);   // to us, then closer
  m.onKey(MapView::ENTER, ms); run(2600);
  m.onKey(MapView::NEXT, ms); run(2600);    // the next node
}

// ---- the tools

void filmScope() {
  if (!wanted("scope")) return;
  ui2::Scope s;
  s.span = 1;   // 250 ms a column, 30 s across
  srand(7);
  int burst = 0, k = 0;
  auto sample = [&]() {
    int v = -119 + rand() % 4 - (rand() % 9 == 0 ? 2 : 0);
    if (burst == 0 && rand() % 40 == 0) burst = 3 + rand() % 6;
    if (burst > 0) { v = -84 - rand() % 18; if (--burst == 0) s.packet = true; }
    s.add(v);
    k++;
  };
  for (int i = 0; i < 100; i++) sample();
  Shot out("scope", 250);
  MapCanvas c;
  for (int i = 0; i < 48; i++) { sample(); ui2::drawScope(c, s, -118); out.add(c); }
}

void sampleSniffs(ui2::Sniffer& sn, uint32_t now_ms, int count, int seed) {
  srand(seed);
  static const uint8_t KINDS[] = {ui2::K_ADVERT, ui2::K_CHANNEL, ui2::K_DM, ui2::K_ACK, ui2::K_ADVERT, ui2::K_PATH,
                                  ui2::K_TRACE, ui2::K_CHANNEL, ui2::K_REQ, ui2::K_RESP};
  for (int i = count - 1; i >= 0; i--) {
    ui2::Sniffed p;
    p.ms = now_ms - i * 4100 - rand() % 900;
    p.kind = KINDS[rand() % 10];
    p.hops = rand() % 4;
    p.flood = p.kind == ui2::K_ADVERT || p.kind == ui2::K_CHANNEL;
    p.air = 300 + rand() % 500;
    p.len = 40 + rand() % 60;
    p.from = 0;
    p.rssi = -70 - rand() % 45;
    p.snr4 = (int8_t)((-12 + rand() % 22) * 4);
    sn.add(p);
  }
}

void filmSniffer() {
  if (!wanted("sniffer")) return;
  ui2::Sniffer sn;
  uint32_t ms = 200000;
  sampleSniffs(sn, ms, 14, 3);
  Shot out("sniffer", 50);
  MapCanvas c;
  ui2::Glide slide;
  slide.jump(0);
  srand(11);
  for (int t = 0; t < 9000; t += 50, ms += 50) {
    if (t % 2200 == 1000) {
      ui2::Sniffed p = sn.at(3);
      p.ms = ms; p.hops = rand() % 3; p.snr4 = (int8_t)((-8 + rand() % 18) * 4); p.kind = t < 3000 ? ui2::K_CHANNEL : t < 6000 ? ui2::K_ADVERT : ui2::K_ACK;
      sn.add(p);
      slide.run(1, 0, ms, 300);
    }
    ui2::drawSniffer(c, sn, ms, false, slide.value(ms));
    out.add(c);
  }
}

void filmTrace() {
  if (!wanted("trace")) return;
  ui2::Route r;
  const uint8_t path[5] = {1, 7, 5, 7, 1};   // Bridge Rptr, Dock Rptr, to Tower Rptr and back
  const char* const names[3] = {"Bridge", "Dock", "Tower"};
  uint32_t ms = 50000;
  Shot out("trace", 50);
  MapCanvas c;
  for (int round = 0; round < 2; round++) {
    r.sent(round + 1, path, 5, ms, 8000);
    for (int t = 0; t < (round ? 1900 : 2600); t += 50, ms += 50) { ui2::drawRoute(c, r, "Tower Rptr", names, ms); out.add(c); }
    const uint8_t snrs[5] = {(uint8_t)(int8_t)(round ? 30 : 34), (uint8_t)(int8_t)(round ? 8 : 11), (uint8_t)(int8_t)-26,
                             (uint8_t)(int8_t)(round ? 14 : 9), (uint8_t)(int8_t)22};
    r.answer(round + 1, snrs, 5, round ? 7.0f : 6.25f, ms);
    for (int t = 0; t < 3000; t += 50, ms += 50) { ui2::drawRoute(c, r, "Tower Rptr", names, ms); out.add(c); }
  }
}

void filmSos() {
  if (!wanted("sos")) return;
  ui2::Sos s;
  uint32_t ms = 10000;
  s.start(ms);
  Shot out("sos", 100);
  MapCanvas c;
  for (int t = 0; t < 8000; t += 100, ms += 100) {
    s.due(ms);
    ui2::drawSos(c, s, ms, 2, true);
    out.add(c);
  }
}

void filmHello() {
  if (!wanted("hello")) return;
  Shot out("hello", 80);
  MapCanvas c;
  for (int t = 0; t < 2800; t += 80) { ui2::drawHello(c, 0, t); out.add(c); }
  for (int t = 0; t < 2800; t += 80) { ui2::drawHello(c, 1, t); out.add(c); }
  ui2::drawHello(c, 2, 0);
  out.add(c, 30);
}

void sampleBattery(ui2::Battery& b, uint32_t& ms, uint32_t secs0) {
  // two hours on battery, slowly going down
  for (uint32_t t = 0; t <= 2 * 3600000u; t += 5000) {
    const float h = t / 3600000.0f;
    const int mv = (int)(4030 - 26 * h + ((t / 5000) % 3));
    b.tick(ms + t, secs0 + t / 1000, mv, false);
  }
  ms += 2 * 3600000u;
}

ui2::MenuItem item(const char* label, uint8_t icon, const char* detail = "") {
  ui2::MenuItem it;
  it.label = label; it.icon = icon;
  snprintf(it.detail, sizeof(it.detail), "%s", detail);
  return it;
}

void stills() {
  const uint32_t now = EPOCH;
  char clock[12];
  clockAt(0, clock, sizeof(clock));

  still("home", [&](MapCanvas& c) { ui2::drawHome(c, sampleHome(4)); });
  still("inbox", [&](MapCanvas& c) {
    ui2::Inbox in;
    sampleInbox(in, now);
    ui2::drawInbox(c, in, 0, now);
  });
  still("chat", [&](MapCanvas& c) {   // with Kit: ours delivered
    ui2::Inbox in;
    sampleInbox(in, now);
    ui2::Inbox::Row r[UI2_MAX_ROWS];
    in.rows(r, UI2_MAX_ROWS);
    ui2::drawChat(c, in, in.chatOf(r[0]), 0, now, here());
  });
  still("status", [&](MapCanvas& c) { ui2::drawStatus(c, sampleStatus(clock)); });

  // Tools and its groups, with what they know
  still("tools", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Radio", ui2::I_LINK, "4 near"), item("Find", ui2::I_FOX), item("Views", ui2::I_SHOW),
                          item("Battery", ui2::I_BATTERY, "31h 00m")};
    ui2::drawMenu(c, "Tools", it, 4, 0);
  });
  still("tools_radio", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Nearby", ui2::I_NEAR, "4"), item("Trace", ui2::I_TRACE, "412ms"), item("Scope", ui2::I_SCOPE, "-118"),
                          item("Sniffer", ui2::I_SNIFF, "14/min"), item("Link", ui2::I_LINK, "SF8")};
    ui2::drawMenu(c, "Radio", it, 5, 1);
  });
  still("tools_find", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Fox hunt", ui2::I_FOX), item("Range test", ui2::I_RANGE, "11/12"), item("Spot", ui2::I_SPOT, "0.3 mi"),
                          item("Compass", ui2::I_FOX)};
    ui2::drawMenu(c, "Find", it, 4, 0);
  });
  still("tools_views", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Status", ui2::I_BATTERY), item("Live map", ui2::I_TRACE), item("Live radar", ui2::I_TRACE),
                          item("Radar", ui2::I_SCOPE), item("Radar clock", ui2::I_SCOPE), item("Radar names", ui2::I_SCOPE),
                          item("Show", ui2::I_SHOW), item("Node tour", ui2::I_NEAR), item("Light", ui2::I_LIGHT)};
    ui2::drawMenu(c, "Views", it, 9, 1);
  });
  still("nearby", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Bridge Rptr", ui2::I_BARS4, "+9 40s"), item("Hill Rptr", ui2::I_BARS3, "+2 5m"),
                          item("Tower Rptr", ui2::I_BARS2, "-5 15m"), item("Dock Rptr", ui2::I_BARS1, "-11 7m")};
    ui2::drawMenu(c, "Nearby 4", it, 4, 0);
    c.rect(0, 54, 128, 10, MapCanvas::CLEAR);
    ui2::hintBar(c, "next", "trace");
  });
  still("sniffer_stats", [&](MapCanvas& c) {
    ui2::Sniffer sn;
    sampleSniffs(sn, 300000, 30, 5);
    for (int i = 0; i < 20; i++) {   // a busy minute
      ui2::Sniffed p = sn.at(i % 8);
      p.ms = 300000 - i * 2900 - (i * 37) % 700;
      sn.add(p);
    }
    ui2::drawSniffer(c, sn, 300000, true);
  });
  still("fox", [&](MapCanvas& c) {
    ui2::Fox fx;
    const float rs[] = {-104, -101, -102, -98, -97, -95, -96, -91, -89, -86};
    for (int i = 0; i < 10; i++) fx.add(rs[i], -6 + i * 1.1f, 1000 + i * 15000);
    fx.pings = 10; fx.answers = 9;
    ui2::Target t = {};
    snprintf(t.name, sizeof(t.name), "Tower Rptr");
    t.repeater = true;
    ui2::drawFox(c, fx, t, 1000 + 9 * 15000 + 4000, EPOCH, true);
  });
  still("range", [&](MapCanvas& c) {
    ui2::RangeTest rt;
    rt.start(0);
    const bool hits[] = {1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1};
    const float snrs[] = {9, 8.5f, 7, 6, 0, 4.25f, 3, 1.5f, -1, -3.5f, 0, -6.75f, -8};
    for (int i = 0; i < 13; i++) {
      rt.didSend(i + 1, i * 15000, 8000);
      if (hits[i]) rt.answer(i + 1, snrs[i], 0.2f * i);
      else { rt.waiting = false; rt.note(ui2::RangeTest::MISS); }
    }
    ui2::Target t = {};
    snprintf(t.name, sizeof(t.name), "Hill Rptr");
    ui2::drawRange(c, rt, t, 12 * 15000 + 6000, opt.miles);
  });
  still("spot", [&](MapCanvas& c) {
    ui2::Spot s;
    s.set = true; s.lat = latOf(-0.35f); s.lon = lonOf(-0.3f); s.when = EPOCH - 2700;
    ui2::Here h = here();
    h.heading = 20;
    ui2::drawSpot(c, s, h, EPOCH);
  });
  ui2::LinkInfo link = {869.618f, 62.5f, 8, 8, 22, -118, 206, 1180, 1543, 3, 0.004f, 0.021f};
  for (int p = 0; p < 3; p++) {
    char name[16];
    snprintf(name, sizeof(name), "link_%d", p + 1);
    still(name, [&](MapCanvas& c) { ui2::drawLink(c, link, p, opt.miles); });
  }
  for (int p = 0; p < 3; p++) {
    char name[16];
    snprintf(name, sizeof(name), "battery_%d", p + 1);
    still(name, [&](MapCanvas& c) {
      ui2::Battery b;
      uint32_t ms = 1000;
      sampleBattery(b, ms, EPOCH - 7200);
      ui2::drawBattery(c, b, p, ms, EPOCH);
    });
  }
  still("settings", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("Display", ui2::I_LIGHT), item("Time", ui2::I_SPOT), item("Idle", ui2::I_SHOW)};
    ui2::drawMenu(c, "Settings", it, 3, 2);
  });
  still("settings_idle", [&](MapCanvas& c) {
    ui2::MenuItem it[] = {item("When idle", ui2::I_LIGHT, "Saver"), item("Saver", ui2::I_SHOW, "Live map")};
    ui2::drawMenu(c, "Idle", it, 2, 1);
    c.rect(0, 54, 128, 10, MapCanvas::CLEAR);
    ui2::hintBar(c, "next", "change");
  });
  still("sos_on", [&](MapCanvas& c) {
    ui2::Sos s;
    s.start(0);
    s.due(5000);
    s.due(125000);
    ui2::drawSos(c, s, 125000 + 47000, 2, true);
  });
}

void usage() {
  fprintf(stderr, "usage: shots [--map FILE] [--lat X --lon Y] [--h12] [--km] [--only a,b] OUTDIR\n");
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
    fprintf(stderr, "no map: the map shots are skipped, the map scenes fall back to radar\n");
  }

  std::string mp = opt.out + "/shots.txt";
  manifest = fopen(mp.c_str(), "w");
  if (!manifest) { perror(mp.c_str()); return 1; }

  stills();
  filmTour();
  filmKeyboard();
  filmScope();
  filmSniffer();
  filmTrace();
  filmSos();
  filmHello();
  filmMapPage();
  const bool map = !map_data.empty();
  if (map) filmSaver("live_map", MapView::SAVER_LIVE, 24, 100);
  filmSaver("live_radar", MapView::SAVER_LIVE_RADAR, 20, 100);
  filmSaver("radar", MapView::SAVER_RADAR, 24, 100, false, 0);
  filmSaver("radar_clock", MapView::SAVER_CLOCK, 16, 100, false, 0);
  filmSaver("radar_names", MapView::SAVER_NAMES, 18, 100, false, 0);
  filmSaver("node_tour", MapView::SAVER_TOUR, 32, 100, false, 0);
  if (map) filmSaver("show", MapView::SAVER_SHOW, 40, 100);
  fclose(manifest);
  return 0;
}
