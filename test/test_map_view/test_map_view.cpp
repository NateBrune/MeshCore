#include <gtest/gtest.h>

#include <vector>

#define MAPCANVAS_CLIP_CHECK 1   // text that runs off the screen fails the tests
#define MAP_OVERLAY 1   // tested here, though only the 2.0 build has it
#define MAPVIEW_CHECK_TRAIL 1   // the radar trail and rings are also drawn the slow way, to compare
#include "../../src/helpers/ui/companion-new/MapView.h"

static uint32_t crc32(const uint8_t* p, size_t len) {
  uint32_t c = 0xFFFFFFFF;
  while (len--) {
    c ^= *p++;
    for (int i = 0; i < 8; i++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320 : 0);
  }
  return ~c;
}

// A map with a square lake of 800 x 800 m at 40 N, 75 W
struct TestMap {
  alignas(4) uint8_t data[256];
  uint32_t size;

  TestMap() {
    memset(data, 0, sizeof(data));
    MapPack::Area a = { 40, -75, 8 / 111320.0f, 8 / 85275.0f, 4000, 16000, 80, 1, "Lake" };
    MapPack::Feature f = { MapPack::WATER, MapPack::FINE, 1, 96, -50, -50, 50, 50 };
    const int16_t start[3] = { -50, -50, 4 };
    const int8_t steps[8] = { 100, 0, 0, 100, -100, 0, 0, -100 };
    memcpy(data + 32, &a, sizeof(a));
    memcpy(data + 80, &f, sizeof(f));
    memcpy(data + 96, start, 6);
    memcpy(data + 102, steps, 8);
    size = 110;
    finish();
  }
  void finish() {
    const uint16_t info[2] = { 1, 1 };
    memcpy(data, "MCM1", 4);
    memcpy(data + 4, &size, 4);
    memcpy(data + 12, info, 4);
    uint32_t crc = crc32(data + 12, size - 12);
    memcpy(data + 8, &crc, 4);
  }
};

static void add(MapView& m, uint8_t k0, uint8_t k1, const char* name, float lat, float lon, bool relay = true) {
  const uint8_t key[4] = { k0, k1, 0, 0 };
  m.addNode(key, name, lat, lon, 1000, relay);
}

static int count(const MapCanvas& c) {
  int n = 0;
  for (int y = 0; y < MapCanvas::H; y++) {
    for (int x = 0; x < MapCanvas::W; x++) n += c.get(x, y);
  }
  return n;
}

TEST(MapPack, RejectsMissingAndDamagedMaps) {
  MapPack pack;
  alignas(4) uint8_t erased[64];
  memset(erased, 0xFF, sizeof(erased));
  EXPECT_FALSE(pack.open(erased, sizeof(erased)));

  TestMap map;
  ASSERT_TRUE(pack.open(map.data, sizeof(map.data)));
  EXPECT_STREQ("Lake", pack.area(0)->name);
  EXPECT_FALSE(pack.open(map.data, map.size - 1));
  for (uint32_t i = 0; i < map.size; i++) {
    map.data[i] ^= 0x10;
    EXPECT_FALSE(pack.open(map.data, sizeof(map.data))) << "byte " << i;
    map.data[i] ^= 0x10;
  }
}

TEST(MapPack, ReaderStopsAtTheEndOfTheFile) {
  TestMap map;
  const uint16_t parts = 500, points = 60000;
  memcpy(map.data + 82, &parts, 2);
  memcpy(map.data + 100, &points, 2);
  map.finish();
  MapPack pack;
  ASSERT_TRUE(pack.open(map.data, sizeof(map.data)));
  MapPack::Reader r(pack, pack.features(pack.area(0)));
  int x, y, n = 0;
  while (r.nextPart(x, y)) {
    while (r.nextPoint(x, y)) n++;
  }
  EXPECT_EQ(4, n);
}

TEST(MapView, ShowsMapOnlyWhereThereIsOne) {
  TestMap map;
  MapView with, without;
  ASSERT_TRUE(with.openMap(map.data, sizeof(map.data)));
  for (auto m : { &with, &without }) {
    m->setPosition(true, 40, -75, 0);
    add(*m, 1, 0, "A", 40.001f, -75.001f);
    ASSERT_TRUE(m->onKey(MapView::ENTER, 0));
    if (m->isAtMe()) m->onKey(MapView::NEXT, 0);   // that's only there with a map
    ASSERT_STREQ("A", m->selected()->name);
    m->renderPage(1000, 1000, 1, 5);
  }
  EXPECT_NE(0, memcmp(with.canvas().rows, without.canvas().rows, sizeof(with.canvas().rows)));

  // far from the map, both show the compass
  for (auto m : { &with, &without }) {
    m->setPosition(true, 50, 10, 0);
    m->clearNodes();
    add(*m, 1, 0, "A", 50.001f, 10.001f);
    m->renderPage(5000, 1000, 1, 5);
  }
  EXPECT_EQ(0, memcmp(with.canvas().rows, without.canvas().rows, sizeof(with.canvas().rows)));
}

TEST(MapView, SortsByDistanceAndKeepsTheClosest) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < MapView::MAX_NODES + 40; i++) add(m, i, 1, "n", 41 - i * 0.005f, -75);
  const int max_nodes = MapView::MAX_NODES;
  ASSERT_EQ(max_nodes, m.numNodes());
  for (int i = 1; i < m.numNodes(); i++) EXPECT_LE(m.node(i - 1).dist, m.node(i).dist);
  EXPECT_NEAR(0.325f * 111320, m.node(0).dist, 50);
  EXPECT_NEAR(0, m.node(0).dir, 0.001);   // north
}

TEST(MapView, HandlesTheDateLine) {
  MapView m;
  m.setPosition(true, 0, 179.99f, 0);
  add(m, 1, 0, "A", 0, -179.99f);
  EXPECT_NEAR(0.02f * 111320, m.node(0).dist, 20);
  EXPECT_NEAR(1.5708f, m.node(0).dir, 0.001);   // east
}

TEST(MapView, CleansNames) {
  char s[8];
  MapView::cleanName(s, sizeof(s), " \xF0\x9F\x97\xBC  My  node 123");
  EXPECT_STREQ("My node", s);
  MapView m;
  add(m, 0xAB, 0xCD, "\xF0\x9F\x97\xBC", 1, 1);
  EXPECT_STREQ("ABCD", m.node(0).name);
}

TEST(MapView, HeadingNeedsMovement) {
  MapView m;
  float a;
  m.setPosition(true, 40, -75, 0);
  EXPECT_FALSE(m.getHeading(0, a));
  m.setPosition(true, 40.0001f, -75, 1000);   // 11 m, could be noise
  EXPECT_FALSE(m.getHeading(1000, a));
  m.setPosition(true, 40, -74.999f, 2000);    // 85 m
  ASSERT_TRUE(m.getHeading(2000, a));
  EXPECT_NEAR(1.5708f, a, 0.001);
  EXPECT_FALSE(m.getHeading(70000, a));       // too long ago
}

// Feeds steps and measurements like the real ones. GPS is off by up to 0.25 m/s in each direction
struct Walk {
  uint32_t t = 1000;
  bool accel = true;
  template <typename T> void go(T& m, float speed, float degrees, int seconds, bool shaking) {
    for (int s = 0; s < seconds; s++) {
      for (int i = 0; i < 12; i++, t += 83) {
        const float step = shaking ? 200 * sinf(t * 0.0126f) : 0, noise = rand() % 33 - 16;
        if (accel) m.onAccel(300, 200 + noise, 930 + step, t);
      }
      const float a = degrees / 57.2958f;
      const float n = speed * cosf(a) + (rand() % 501 - 250) / 1000.0f, e = speed * sinf(a) + (rand() % 501 - 250) / 1000.0f;
      t += 4;
      m.onMotion(hypotf(n, e), atan2f(e, n) + (e < 0 ? 6.28319f : 0), t);
    }
  }
};
static float degreesOff(float radians, float degrees) { return fabsf(remainderf(radians * 57.2958f - degrees, 360)); }

TEST(MapView, HeadingFollowsWalking) {
  float a;
  srand(3);
  for (bool accel : { true, false }) {
    float worst = 0;
    for (int i = 0; i < 200; i++) {
      MapView m;
      Walk w;
      w.accel = accel;
      const float d = rand() % 360;
      w.go(m, 0, 0, 20, false);
      ASSERT_FALSE(m.getHeading(w.t, a));        // noise isn't a heading
      w.go(m, 1.35f, d, 4, true);
      ASSERT_TRUE(m.getHeading(w.t, a));
      worst = fmaxf(worst, degreesOff(a, d));
      w.go(m, 1.35f, d + 90, 4, true);           // around a corner
      worst = fmaxf(worst, degreesOff(a = (m.getHeading(w.t, a), a), d + 90));
      w.go(m, 1.35f, d + 270, 5, true);          // and back
      worst = fmaxf(worst, degreesOff(a = (m.getHeading(w.t, a), a), d + 270));
      EXPECT_TRUE(m.isHeadingSure());
      w.go(m, 0, 0, 2, false);
      m.getHeading(w.t, a);
      const float before = a;
      w.go(m, 0, 0, 40, false);                  // stays while we stand
      ASSERT_TRUE(m.getHeading(w.t, a));
      EXPECT_EQ(before, a);
      EXPECT_TRUE(m.isHeadingSure());
      w.go(m, 0, 0, 30, false);
      EXPECT_FALSE(m.getHeading(w.t, a));
    }
    EXPECT_LT(worst, 25) << accel;
  }
}

TEST(MapView, CompassMarksStraightAhead) {
  static MapView m;
  Walk w;
  m.setPosition(true, 40, -75, w.t);
  add(m, 1, 0, "a long name of a node", 40.02f, -75, false);
  m.renderPage(w.t, 1000, 1, 5, true);
  m.onKey(MapView::ENTER, w.t);
  auto marked = [&]() {   // now and half a second later
    int n = 0;
    for (int t : { 0, 500 }) {
      m.renderPage(w.t + t, 1000, 1, 5, true);
      n += m.canvas().get(98, 12) && m.canvas().get(100, 12) && m.canvas().get(102, 12) && m.canvas().get(100, 14);
    }
    return n;
  };
  EXPECT_EQ(0, marked());
  w.go(m, 1.35f, 90, 10, true);
  EXPECT_EQ(2, marked());
  w.go(m, 0, 0, 10, true);
  EXPECT_EQ(1, marked());    // blinks
}

TEST(MapView, HeadingIsUnsureAfterTurningOnTheSpot) {
  static MapView m;
  float a;
  Walk w;
  add(m, 1, 0, "buddy", 40.02f, -75, false);
  w.go(m, 1.35f, 90, 10, true);
  EXPECT_TRUE(m.isHeadingSure());
  w.go(m, 0, 0, 10, true);
  EXPECT_TRUE(m.getHeading(w.t, a));
  EXPECT_FALSE(m.isHeadingSure());
  w.go(m, 1.35f, 180, 4, true);
  EXPECT_TRUE(m.isHeadingSure());
  // riding is smooth
  w.go(m, 15, 270, 6, false);
  ASSERT_TRUE(m.getHeading(w.t, a));
  EXPECT_LT(degreesOff(a, 270), 5);
  // positions only count if there's nothing better
  m.setPosition(true, 40, -75, w.t);
  m.setPosition(true, 40.001f, -75, w.t);
  m.getHeading(w.t, a);
  EXPECT_LT(degreesOff(a, 270), 5);
  m.setPosition(true, 40.002f, -75, w.t + 6000);
  m.getHeading(w.t + 6000, a);
  EXPECT_LT(degreesOff(a, 0), 1);
}

TEST(MapView, BrowsesNodesAndSurvivesRemovedOnes) {
  MapView m;
  EXPECT_FALSE(m.onKey(MapView::NEXT, 0));    // changes the page
  EXPECT_TRUE(m.onKey(MapView::ENTER, 0));    // nothing to show
  EXPECT_FALSE(m.isBrowsing());

  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "near", 40.01f, -75);
  add(m, 2, 0, "far", 40.1f, -75);
  EXPECT_TRUE(m.onKey(MapView::ENTER, 0));
  EXPECT_STREQ("near", m.selected()->name);
  EXPECT_TRUE(m.onKey(MapView::PREV, 0));
  EXPECT_STREQ("far", m.selected()->name);
  m.clearNodes();
  m.renderPage(1000, 1000, 1, 5);
  EXPECT_FALSE(m.isBrowsing());
  EXPECT_FALSE(m.onKey(MapView::NEXT, 0));
}

TEST(MapView, ResolvesRepeatersFromOurEnd) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  add(m, 9, 0, "origin", 40.2f, -75, false);
  add(m, 7, 1, "relay", 40.1f, -75);
  add(m, 7, 2, "same hash, elsewhere", 39.8f, -75);
  add(m, 7, 3, "same hash, no relay", 40.01f, -75, false);
  const uint8_t source[4] = { 9, 0, 0, 0 }, path[1] = { 7 };
  m.onPacket("Advert", source, path, 1, 1, 0);
  EXPECT_EQ(3, m.lastWayLength());

  // unknown repeaters are left out, and then there's no route
  const uint8_t other[1] = { 8 };
  m.onPacket("Data", NULL, other, 1, 1, 0);
  EXPECT_EQ(1, m.lastWayLength());   // only us
}

TEST(MapView, OverviewShowsPacketsHopping) {
  MapView quiet, m;
  for (auto v : { &quiet, &m }) {
    v->setPosition(true, 40, -75, 0);
    add(*v, 7, 1, "relay", 40.05f, -75.05f);
    add(*v, 9, 0, "origin", 39.95f, -75.1f);
  }
  auto differs = [&](uint32_t t, int x0, int x1) {   // from the same page without packets
    quiet.renderPage(t, 1000, 1, 5);
    m.renderPage(t, 1000, 1, 5);
    for (int y = 0; y < MapCanvas::H; y++) {
      for (int x = x0; x < x1; x++) {
        if (quiet.canvas().get(x, y) != m.canvas().get(x, y)) return true;
      }
    }
    return false;
  };
  EXPECT_FALSE(differs(1000, 0, 128));

  const uint8_t source[4] = { 9, 0, 0, 0 }, path[3] = { 7, 7, 7 }, unknown[3] = { 1, 2, 3 };
  m.onPacket("Advert", source, path, 1, 1, 2000);
  for (uint32_t t = 2000; t < 3300; t += 50) {
    EXPECT_TRUE(differs(t, 0, 58)) << t;     // chain
    EXPECT_TRUE(differs(t, 66, 128)) << t;   // map or radar
  }
  EXPECT_TRUE(differs(6000, 66, 128));   // its path stays
  EXPECT_FALSE(differs(12000, 0, 58));

  // without known positions, it still hops along the chain until it reaches us
  m = quiet;
  m.onPacket("Data", NULL, unknown, 3, 1, 13000);
  for (uint32_t t = 13050; t < 14650; t += 50) {
    EXPECT_TRUE(differs(t, 0, 58)) << t;
    EXPECT_FALSE(differs(t, 66, 128)) << t;
  }
  EXPECT_TRUE(differs(14900, 66, 128));
  EXPECT_FALSE(differs(24000, 0, 128));
}

// Version 2, with symbols and a close layer. The lake is in all layers
struct NamedMap {
  alignas(4) uint8_t data[512];
  uint32_t size;

  NamedMap() {
    memset(data, 0, sizeof(data));
    const int16_t c = 4000;
    MapPack::Area a = { 40, -75, 8 / 111320.0f, 8 / 85275.0f, c, 16000, 80, 6, "Lake" };
    MapPack::Feature f[6] = {
      { MapPack::TOWER, 0, 0, 200, 30, 30, 30, 30 }, { MapPack::PLACE, 0, 0, 210, -10, -20, -10, -20 },
      { MapPack::TRAIL_NAME, 0, 0, 9999, 20, 20, 20, 20 },   // damaged
      { MapPack::WATER, MapPack::FINE, 1, 220, -50, -50, 50, 50 }, { MapPack::WATER, MapPack::COARSE, 1, 220, -50, -50, 50, 50 },
      { MapPack::TRAIL, MapPack::CLOSE, 1, 220, -50, -50, 50, 50 },
    };
    const int16_t start[3] = { -50, -50, 4 };
    const int8_t steps[8] = { 100, 0, 0, 100, -100, 0, 0, -100 };
    memcpy(data + 32, &a, sizeof(a));
    memcpy(data + 80, f, sizeof(f));
    strcpy((char*)data + 200, "Old Tower");
    strcpy((char*)data + 210, "Village");
    memcpy(data + 220, start, 6);
    memcpy(data + 226, steps, 8);
    size = 234;
    const uint16_t info[3] = { 2, 1, 1000 };
    memcpy(data, "MCM1", 4);
    memcpy(data + 4, &size, 4);
    memcpy(data + 12, info, 6);
    uint32_t crc = crc32(data + 12, size - 12);
    memcpy(data + 8, &crc, 4);
  }
};

TEST(MapPack, ReadsSymbols) {
  NamedMap map;
  MapPack pack;
  ASSERT_TRUE(pack.open(map.data, sizeof(map.data)));
  EXPECT_EQ(1000, pack.halfClose());
  auto f = pack.features(pack.area(0));
  EXPECT_STREQ("Old Tower", pack.name(f));
  EXPECT_STREQ("Village", pack.name(f + 1));
  EXPECT_STREQ("", pack.name(f + 2));

  TestMap old;   // version 1
  ASSERT_TRUE(pack.open(old.data, sizeof(old.data)));
  EXPECT_EQ(0, pack.halfClose());
}

TEST(MapView, HasFourZoomLevels) {
  NamedMap map;
  MapView m;
  ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "near", 40.02f, -75);
  add(m, 2, 0, "far", 40.1f, -75);
  uint32_t t = 1000;
  auto settle = [&] { for (int i = 0; i < 60; i++) m.renderPage(t += 50, 1000, 1, 5); };

  settle();
  EXPECT_FALSE(m.isBrowsing());
  EXPECT_EQ(0, m.numLabels());   // names only when zoomed in

  auto press = [&](MapView::Key k) { EXPECT_TRUE(m.onKey(k, t)); settle(); };
  // around us
  for (int level = 1; level <= 3; level++) {
    press(MapView::ENTER);
    EXPECT_TRUE(m.isAtMe());
    EXPECT_EQ(level, m.zoomLevel());
  }
  EXPECT_TRUE(m.isClose());
  EXPECT_EQ(2, m.numLabels());
  press(MapView::ENTER);
  EXPECT_FALSE(m.isBrowsing());
  EXPECT_EQ(0, m.numLabels());

  // the same for a node, then from us to it, again and again
  press(MapView::ENTER);
  press(MapView::NEXT);
  for (int i = 0; i < 3; i++) {
    for (int level = 1; level <= 4; level++) {
      ASSERT_TRUE(m.selected());
      EXPECT_STREQ("near", m.selected()->name);
      EXPECT_EQ(level, m.zoomLevel());
      press(MapView::ENTER);
    }
    EXPECT_FALSE(m.isBrowsing());
    press(MapView::ENTER);
  }

  // other nodes at the same level
  press(MapView::ENTER);
  press(MapView::ENTER);
  press(MapView::NEXT);
  ASSERT_TRUE(m.selected());
  EXPECT_STREQ("far", m.selected()->name);
  EXPECT_TRUE(m.isClose());
  press(MapView::NEXT);
  EXPECT_TRUE(m.isAtMe());
  EXPECT_TRUE(m.isClose());
  press(MapView::PREV);
  press(MapView::ENTER);
  EXPECT_EQ(4, m.zoomLevel());
  EXPECT_TRUE(m.canvas().get(94, 36) && !m.canvas().get(94, 34) && m.canvas().get(94, 33));   // we're in the middle, with a ring
  press(MapView::NEXT);
  EXPECT_TRUE(m.isAtMe());
  press(MapView::PREV);
  EXPECT_EQ(4, m.zoomLevel());
  press(MapView::ENTER);
  EXPECT_FALSE(m.isBrowsing());

  // the way to this one fills the overview already, so there's nothing in between
  press(MapView::ENTER);
  ASSERT_TRUE(m.selected());
  EXPECT_STREQ("far", m.selected()->name);
  EXPECT_EQ(2, m.zoomLevel());
  press(MapView::ENTER);
  EXPECT_EQ(3, m.zoomLevel());
  press(MapView::ENTER);
  EXPECT_EQ(4, m.zoomLevel());
  press(MapView::ENTER);
  EXPECT_FALSE(m.isBrowsing());

  // sleeping or the idle show don't change anything, at any level
  for (int i = 0; i < 5; i++) {
    settle();
    const int level = m.zoomLevel();
    for (bool idle : { false, true }) {
      if (level == 0) EXPECT_STREQ("far", m.pickedNode()->name); else EXPECT_STREQ("far", m.selected()->name);
      if (idle) {
        for (int k = 0; k < 400; k++) m.renderIdle(t += 50, 1000, "12:34", "Mon", false);
        m.leaveIdle();
      } else {
        t += 600000;
      }
      m.renderPage(t += 50, 1000, 1, 5);
      EXPECT_EQ(level, m.zoomLevel());
      const float x = m.cameraScale();
      settle();
      EXPECT_EQ(x, m.cameraScale());   // right away, without flying there
    }
    press(MapView::ENTER);
  }
  while (m.isBrowsing()) press(MapView::ENTER);

  // coming back from another page starts with us
  EXPECT_FALSE(m.onKey(MapView::NEXT, t));
  settle();
  press(MapView::ENTER);
  EXPECT_TRUE(m.isAtMe());
  while (m.isBrowsing()) press(MapView::ENTER);

  // without a map there, a node has no close-up, only the one of us
  add(m, 3, 0, "elsewhere", 50, 10);
  press(MapView::ENTER);
  press(MapView::PREV);
  EXPECT_STREQ("elsewhere", m.selected()->name);
  press(MapView::ENTER);
  EXPECT_EQ(4, m.zoomLevel());
  press(MapView::ENTER);
  EXPECT_FALSE(m.isBrowsing());

  // losing the position leaves the view of where we are
  press(MapView::ENTER);
  press(MapView::NEXT);
  EXPECT_TRUE(m.isAtMe());
  m.setPosition(false, 0, 0, t);
  settle();
  EXPECT_FALSE(m.isBrowsing());
}

TEST(MapView, EstimatesReach) {
  static MapView m;
  EXPECT_EQ(0, m.clearRange());
  m.setRadio(22, 910.525f, 62.5f, 7);
  const float likely = m.likelyRange(), clear = m.clearRange();
  EXPECT_GT(likely, 1500); EXPECT_LT(likely, 6000);
  EXPECT_GT(clear, 8000);  EXPECT_LT(clear, 25000);

  m.setRadio(10, 910.525f, 62.5f, 7);   // less power
  EXPECT_LT(m.likelyRange(), likely * 0.6f);
  EXPECT_LT(m.clearRange(), clear * 0.6f);
  m.setRadio(22, 910.525f, 250, 7);     // wider
  EXPECT_LT(m.likelyRange(), likely);
  m.setRadio(22, 910.525f, 62.5f, 10);  // slower
  EXPECT_GT(m.likelyRange(), likely);
  for (int p = -9; p <= 30; p++) for (int sf = 5; sf <= 12; sf++) for (float f : { 150.0f, 433.0f, 868.0f, 2500.0f }) {
    m.setRadio(p, f, 7.8f, sf);
    ASSERT_TRUE(std::isfinite(m.likelyRange()) && m.likelyRange() > 0 && m.likelyRange() <= m.clearRange());
  }
  m.setRadio(22, 0, 0, 0);
  EXPECT_EQ(0, m.clearRange());

  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "a", 40.01f, -75);
  add(m, 2, 0, "b", 40.09f, -75);
  add(m, 3, 0, "c", 41, -75);
  m.setRadio(22, 910.525f, 62.5f, 7);
  EXPECT_EQ(1, m.countReach(true));
  EXPECT_EQ(2, m.countReach(false));
}

// Nodes around us, all received with the given signal compared to what's usual for their distance
static void hear(MapView& m, int count, float better, int packets = 1) {
  m.setRadio(22, 910.525f, 62.5f, 7);
  m.setPosition(true, 40, -75, 0);
  m.clearNodes();
  for (int i = 0; i < count; i++) add(m, i + 1, 0, "n", 40 + 0.01f * (i + 1), -75);
  for (int i = 0; i < count * packets; i++) {
    const uint8_t path[2] = { 99, (uint8_t)(i % count + 1) };   // the second repeater is the one we hear
    const float km = 1.113f * (i % count + 1);
    m.onPacket("Data", NULL, path, 2, 1, i, 22 + 3 - (122.6f + 38.35f * log10f(km)) + better, 12);
  }
}

TEST(MapView, LearnsReachFromNodesItHears) {
  static MapView usual, better, worse, few, m;
  hear(usual, 8, 0);
  EXPECT_EQ(8, usual.numHeard());
  EXPECT_NEAR(3500, usual.likelyRange(), 500);   // like the model
  hear(better, 8, 10, 3);
  EXPECT_EQ(8, better.numHeard());
  EXPECT_GT(better.likelyRange(), usual.likelyRange() * 1.4f);
  hear(worse, 8, -10);
  EXPECT_LT(worse.likelyRange(), usual.likelyRange() * 0.7f);
  hear(few, 1, 10);   // counts less
  EXPECT_GT(few.likelyRange(), usual.likelyRange());
  EXPECT_LT(few.likelyRange(), better.likelyRange());

  // ambiguous, too good to be true, or received from someone else: nothing to learn
  m.setRadio(22, 910.525f, 62.5f, 7);
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "a", 40.05f, -75);
  add(m, 1, 1, "same hash", 40.06f, -75);
  add(m, 2, 0, "b", 40.3f, -75);
  add(m, 3, 0, "chat", 40.02f, -75, false);
  const uint8_t p1[1] = { 1 }, p2[1] = { 2 }, p3[1] = { 3 }, chat[4] = { 3, 0, 0, 0 };
  m.onPacket("Data", NULL, p1, 1, 1, 1, -90, 10);
  m.onPacket("Data", NULL, p2, 1, 1, 1, -30, 10);
  m.onPacket("Data", NULL, p3, 1, 1, 1, -90, 10);
  m.onPacket("Data", NULL, NULL, 0, 1, 1, -90, 10);
  m.onPacket("Advert", chat, p2, 1, 1, 1);
  EXPECT_EQ(0, m.numHeard());
  m.onPacket("Advert", chat, NULL, 0, 1, 1, -90, 10);
  EXPECT_EQ(1, m.numHeard());

  // a far one with a good signal is in reach, but not with little power
  EXPECT_LT(m.clearRange(), 30000);
  m.onPacket("Data", NULL, p2, 1, 1, 1, -100, 8);
  EXPECT_NEAR(33400, m.clearRange(), 200);
  const int before = m.countReach(true);
  m.setRadio(-9, 910.525f, 62.5f, 7);
  EXPECT_LT(m.clearRange(), 30000);
  EXPECT_LT(m.countReach(true), before);

  // more nodes than it remembers
  static MapView many;
  hear(many, 60, 0, 4);
  EXPECT_EQ(24, many.numHeard());
  EXPECT_TRUE(std::isfinite(many.likelyRange()) && many.likelyRange() > 0);
}

TEST(MapView, TellsOurSignalAtNodes) {
  static MapView m;
  bool known = true;
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "a", 40.02f, -75);
  add(m, 2, 0, "b", 40.04f, -75);
  add(m, 3, 0, "next door", 40.0001f, -75);
  add(m, 4, 0, "twin", 40.05f, -75);
  add(m, 4, 1, "twin", 40.06f, -75);
  auto node = [&](uint8_t k) { const uint8_t key[4] = { k, 0, 0, 0 }; return m.findNode(key); };
  EXPECT_EQ(0, m.signalAt(*node(1), known));   // no radio settings yet
  m.setRadio(22, 910.525f, 62.5f, 7);

  // from the distance
  const float a = m.signalAt(*node(1), known), b = m.signalAt(*node(2), known);
  EXPECT_FALSE(known);
  EXPECT_NEAR(22 + 3 - (122.6f + 38.35f * log10f(2.226f)), a, 1);
  EXPECT_NEAR(38.35f * log10f(2), a - b, 0.5f);
  const float near = m.signalAt(*node(3), known);
  EXPECT_LT(near, 0);
  EXPECT_GT(near, -50);

  // as strong as what we get from it, but with our power
  const uint8_t p1[1] = { 1 }, p3[1] = { 3 }, p4[1] = { 4 };
  m.onPacket("Data", NULL, p1, 1, 1, 1, -100, 10);
  EXPECT_NEAR(-100.4f, m.signalAt(*node(1), known), 0.2f);
  EXPECT_TRUE(known);
  m.setRadio(12, 910.525f, 62.5f, 7);
  EXPECT_NEAR(-110.4f, m.signalAt(*node(1), known), 0.2f);
  m.setRadio(22, 910.525f, 62.5f, 7);
  m.signalAt(*node(2), known);
  EXPECT_FALSE(known);

  // it told us, that's better than what we receive
  m.onHeardUs(p1, 1, -4, 2);
  EXPECT_NEAR(-124, m.signalAt(*node(1), known), 0.2f);
  EXPECT_TRUE(known);
  m.onPacket("Data", NULL, p1, 1, 1, 3, -90, 10);
  EXPECT_NEAR(-124, m.signalAt(*node(1), known), 0.2f);
  EXPECT_EQ(1, m.signalBars(-124));
  EXPECT_EQ(0, m.signalBars(-132));
  EXPECT_EQ(4, m.signalBars(-100));

  // next door: known, but nothing to learn from for others
  const float likely = m.likelyRange();
  m.onPacket("Data", NULL, p3, 1, 1, 4, -50, 12);
  EXPECT_NEAR(-50.3f, m.signalAt(*node(3), known), 0.2f);
  EXPECT_TRUE(known);
  EXPECT_EQ(likely, m.likelyRange());

  // could be either
  const int heard = m.numHeard();
  m.onHeardUs(p4, 1, 5, 5);
  EXPECT_EQ(heard, m.numHeard());

  // after moving away it's a guess again, and weaker
  m.setPosition(true, 39.95f, -75, 10);
  m.clearNodes();
  add(m, 1, 0, "a", 40.02f, -75);
  EXPECT_LT(m.signalAt(*node(1), known), -130);
  EXPECT_FALSE(known);
}

TEST(MapView, PacketsCanHideATrace) {
  static MapView m, other;
  const uint8_t one[1] = { 1 }, snrs[1] = { 30 };
  for (MapView* v : { &m, &other }) {
    v->setPosition(true, 40, -75, 0);
    add(*v, 1, 0, "a", 40.02f, -75);
  }
  auto same = [&](uint32_t t, bool radar) {
    m.renderPage(t, 1000, 1, 5, radar); other.renderPage(t, 1000, 1, 5, radar);
    for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) if (m.canvas().get(x, y) != other.canvas().get(x, y)) return false;
    return true;
  };
  for (bool radar : { false, true }) {
    const uint32_t t = radar ? 100000 : 1000;
    for (int i = 0; i < 100; i++) same(t + i * 50, radar);
    EXPECT_TRUE(same(t + 5000, radar));
    m.onTraceSent(one, 1, 1, 3000, t + 5000);
    m.onTraceAnswer(one, 1, 1, snrs, -100, 5, t + 6000);
    EXPECT_FALSE(same(t + 9000, radar));     // on the map and the radar
    EXPECT_TRUE(m.isTraceShown());
    m.hideTrace(true);
    EXPECT_FALSE(m.isTraceShown());
    for (int i = 0; i < 100; i++) same(t + 9000 + i * 50, radar);
    EXPECT_TRUE(same(t + 14000, radar));
    m.hideTrace(false);
    EXPECT_FALSE(same(t + 15000, radar));
    EXPECT_TRUE(m.onKey(MapView::NEXT, t + 15000));
    EXPECT_EQ(MapView::NO_TRACE, m.traceState());
  }
}

TEST(MapView, TraceStaysUntilDismissed) {
  static MapView m;
  uint32_t t = 1000;
  auto run = [&](uint32_t time) { for (uint32_t end = t + time; t < end; t += 50) m.renderPage(t, 1000, 1, 5); };
  auto tap = [&](MapView::Key k) { return m.onKey(k, t); };
  m.setRadio(22, 910.525f, 62.5f, 7);
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "a", 40.02f, -75);
  add(m, 2, 0, "b", 40.05f, -75.02f);
  const uint8_t one[1] = { 1 }, more[3] = { 1, 2, 9 }, snrs[3] = { 30, (uint8_t)-20, 8 };
  run(2000);
  tap(MapView::ENTER);
  const int level = m.zoomLevel();

  // answered
  m.onTraceSent(one, 1, 1, 3000, t);
  run(1000);
  EXPECT_EQ(MapView::WAITING, m.traceState());
  m.onTraceAnswer(one, 1, 1, snrs, -100, 5, t);
  run(100000);
  EXPECT_EQ(MapView::ANSWERED, m.traceState());
  for (int i = 0; i < 100; i++) m.renderIdle(t += 50, 1000, "12:34", "Mon", false);
  m.leaveIdle();
  t += 3600000;   // asleep
  run(100);
  EXPECT_EQ(MapView::ANSWERED, m.traceState());
  EXPECT_TRUE(tap(MapView::NEXT));   // only closes it
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());
  EXPECT_EQ(level, m.zoomLevel());
  const uint8_t key[4] = { 1, 0, 0, 0 };
  bool known;
  EXPECT_NEAR(-120 + 7.5f, m.signalAt(*m.findNode(key), known), 0.3f);
  EXPECT_TRUE(known);

  // no answer: goes away by itself, but a late answer still shows
  m.onTraceSent(more, 1, 3, 3000, t);
  m.addTraceName(key, "not this");
  run(3200);
  EXPECT_EQ(MapView::FAILED, m.traceState());
  run(3500);
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());
  m.onTraceAnswer(more, 1, 3, snrs, -100, 5, t);
  EXPECT_EQ(MapView::ANSWERED, m.traceState());
  run(10000);
  EXPECT_TRUE(tap(MapView::ENTER));
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());
  EXPECT_EQ(level, m.zoomLevel());

  // dismissed before the answer
  m.onTraceSent(one, 1, 1, 3000, t);
  run(500);
  EXPECT_TRUE(tap(MapView::ENTER));
  m.onTraceAnswer(one, 1, 1, snrs, -100, 5, t);
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());

  // seen much later
  m.onTraceSent(one, 1, 1, 3000, t);
  t += 600000;
  run(50);
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());

  // long ones, unknown repeaters, all hash sizes, without a position
  static uint8_t path[64 * 8], many[64];
  for (int i = 0; i < 64 * 8; i++) path[i] = i % 5;
  for (bool pos : { true, false }) {
    m.setPosition(pos, 40, -75, t);
    for (int size = 1; size <= 8; size *= 2) {
      m.onTraceSent(path, size, 64, 1000, t);
      run(500);
      m.onTraceAnswer(path, size, 64, many, -100, 5, t);
      run(60000);
      EXPECT_EQ(MapView::ANSWERED, m.traceState());
      m.onTraceSent(path, size, 7, 1000, t);
      run(4000);
      EXPECT_EQ(MapView::FAILED, m.traceState());
    }
  }
}

// Roads around 40 N, 75 W: one 1600 m to the east, and from its end one 800 m to the north. A river from west to east at
// 400 m, which the second road crosses. In steps of 8 m
struct RoadMap {
  alignas(4) uint8_t data[512];
  RoadMap(bool bridge = true) {
    memset(data, 0, sizeof(data));
    const uint16_t info[3] = { 2, 1, 1500 };
    memcpy(data + 12, info, 6);
    MapPack::Area a = { 40, -75, 8 / 111320.0f, 8 / 85275.0f, 4000, 16000, 80, 2, "Roads" };
    MapPack::Feature water = { MapPack::WATER, MapPack::CLOSE, 1, 112, -400, 50, 400, 55 };
    MapPack::Feature road = { MapPack::ROAD, MapPack::CLOSE, 1, 160, 0, 0, 200, 100 };
    memcpy(data + 32, &a, 48);
    memcpy(data + 80, &water, 16);
    memcpy(data + 96, &road, 16);
    const int16_t w[3] = { -400, 50, 18 };
    memcpy(data + 112, w, 6);
    int8_t* d = (int8_t*)data + 118;
    for (int i = 0; i < 8; i++) { *d++ = 100; *d++ = 0; }
    *d++ = 0; *d++ = 5;
    for (int i = 0; i < 8; i++) { *d++ = -100; *d++ = 0; }
    *d++ = 0; *d++ = -5;
    ((MapPack::Feature*)(data + 96))->data = 156;
    const int16_t r[3] = { 0, 0, (int16_t)(bridge ? 3 : 2) };
    memcpy(data + 156, r, 6);
    const int8_t s[6] = { 100, 0, 100, 0, 0, 100 };
    memcpy(data + 162, s, 6);
    const uint32_t size = 168;
    memcpy(data, "MCM1", 4);
    memcpy(data + 4, &size, 4);
    const uint32_t crc = crc32(data + 12, size - 12);
    memcpy(data + 8, &crc, 4);
  }
};
static const float STEP_LAT = 8 / 111320.0f, STEP_LON = 8 / 85275.0f;

TEST(MapRoute, FollowsRoadsAndBridges) {
  static RoadMap map, no_bridge(false);
  MapPack pack, pack2;
  ASSERT_TRUE(pack.open(map.data, sizeof(map.data)));
  ASSERT_TRUE(pack2.open(no_bridge.data, sizeof(no_bridge.data)));
  static MapRoute r;
  const float lat = 40 + 100 * STEP_LAT, lon = -75 + 200 * STEP_LON;
  ASSERT_TRUE(r.find(pack, 40, -75, lat, lon));
  EXPECT_LE(r.len, 6);
  MapRoute::Guide g = r.guide(40, -75);
  EXPECT_NEAR(2400, g.left, 60);
  EXPECT_NEAR(1.5708f, g.ahead, 0.15f);   // to the east
  EXPECT_EQ(-1, g.turn);
  EXPECT_NEAR(1600, g.turn_in, 60);
  g = r.guide(40.0002f, -75 + 100 * STEP_LON);   // half of the first road, a bit beside it
  EXPECT_NEAR(1600, g.left, 60);
  EXPECT_NEAR(800, g.turn_in, 60);
  EXPECT_NEAR(22, g.off, 12);
  g = r.guide(40 + 60 * STEP_LAT, lon);
  EXPECT_NEAR(0, g.ahead, 0.15f);
  EXPECT_EQ(0, g.turn);
  g = r.guide(lat, lon);
  EXPECT_NEAR(0, g.left, 15);

  EXPECT_FALSE(r.find(pack2, 40, -75, lat, lon));   // the river is wider than the map that's searched
  EXPECT_EQ(0, r.len);
  EXPECT_FALSE(r.find(pack, 40 - 300 * STEP_LAT, -75, 40 - 300 * STEP_LAT, lon));   // no roads there
  EXPECT_FALSE(r.find(pack, 40, -75, 41, -75));     // too far
  EXPECT_FALSE(r.find(pack, 50, 8, 50.01f, 8));     // elsewhere
  EXPECT_FALSE(r.find(pack, 40, -75, 40, -75));
}

TEST(MapRoute, SurvivesAnyMap) {
  static RoadMap map;
  static MapRoute r;
  srand(5);
  for (int i = 0; i < 300; i++) {
    static RoadMap broken;
    broken = map;
    for (int k = 0; k < 6; k++) broken.data[80 + rand() % 90] = rand();
    const uint32_t crc = crc32(broken.data + 12, 168 - 12);
    memcpy(broken.data + 8, &crc, 4);
    MapPack pack;
    if (!pack.open(broken.data, sizeof(broken.data))) continue;
    if (r.find(pack, 40, -75, 40 + (rand() % 200 - 100) * STEP_LAT, -75 + (rand() % 400 - 200) * STEP_LON)) {
      EXPECT_GE(r.len, 2);
      EXPECT_TRUE(std::isfinite(r.guide(40, -75).left));
    }
  }
}

TEST(MapView, ShowsTheWayToANode) {
  static RoadMap map;
  static MapView m;
  ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
  uint32_t t = 1000;
  auto run = [&](uint32_t time) { for (uint32_t end = t + time; t < end; t += 50) m.renderPage(t, 1000, 1, 5); };
  const float lat = 40 + 100 * STEP_LAT, lon = -75 + 200 * STEP_LON;
  auto nodes = [&]() { m.clearNodes(); add(m, 1, 0, "buddy", lat, lon, false); };
  m.setPosition(true, 40, -75, t);
  nodes();
  run(1000);
  m.onKey(MapView::ENTER, t);
  run(500);
  m.onKey(MapView::NEXT, t);
  EXPECT_EQ(0, m.getRoute().len);
  run(2000);
  ASSERT_STREQ("buddy", m.selected()->name);
  EXPECT_GT(m.getRoute().len, 1);
  // walk there
  for (int i = 0; i <= 300; i += 5) {
    m.setPosition(true, 40 + (i > 200 ? i - 200 : 0) * STEP_LAT, -75 + (i > 200 ? 200 : i) * STEP_LON, t);
    nodes();
    run(1000);
    EXPECT_GT(m.getRoute().len + (i > 290), 1);
  }
  // it's not where the map is anymore
  m.setPosition(true, 10, 10, t);
  nodes();
  run(20000);
  EXPECT_EQ(0, m.getRoute().len);
}

TEST(MapView, RadarPage) {
  static RoadMap map;
  static MapView m;
  EXPECT_FALSE(m.hasMapHere());
  ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
  EXPECT_TRUE(m.hasMapHere());   // we don't know where we are
  uint32_t t = 1000;
  auto run = [&](uint32_t time) { for (uint32_t end = t + time; t < end; t += 50) m.renderPage(t, 1000, 1, 5, true); };
  run(1000);
  EXPECT_TRUE(m.onKey(MapView::ENTER, t));   // nothing to aim at without a position
  EXPECT_FALSE(m.isBrowsing());
  m.setPosition(true, 50, 8, t);
  EXPECT_FALSE(m.hasMapHere());
  m.setPosition(true, 40, -75, t);
  EXPECT_TRUE(m.hasMapHere());
  add(m, 1, 0, "repeater", 40.001f, -75);
  add(m, 2, 0, "buddy", 40.01f, -75, false);
  const uint8_t key[4] = { 3, 0, 0, 0 };
  m.addNode(key, "favorite", 40.02f, -75, 1000, true, true);
  // favorites, others, repeaters
  m.onKey(MapView::ENTER, t);
  run(1000);
  for (const char* name : { "favorite", "buddy", "repeater", "favorite" }) {
    ASSERT_TRUE(m.selected());
    EXPECT_STREQ(name, m.selected()->name);
    EXPECT_TRUE(m.onKey(MapView::NEXT, t));
    run(12500);
  }
  m.onKey(MapView::PREV, t);
  EXPECT_STREQ("favorite", m.selected()->name);
  EXPECT_TRUE(m.onKey(MapView::ENTER, t));   // two levels
  EXPECT_FALSE(m.isBrowsing());
  run(500);
  EXPECT_FALSE(m.onKey(MapView::NEXT, t));   // changes the page
}

TEST(MapView, PathsOfPacketsStay) {
  static MapView with, without;
  static RoadMap map;
  for (MapView* m : { &with, &without }) {
    ASSERT_TRUE(m->openMap(map.data, sizeof(map.data)));
    m->setPosition(true, 40, -75, 0);
    add(*m, 1, 0, "a", 40.05f, -75);
    add(*m, 2, 0, "b", 40.05f, -75.08f);
  }
  const uint8_t path[2] = { 2, 1 };
  with.onPacket("Data", NULL, path, 2, 1, 5000);
  auto diff = [&](uint32_t t) {
    with.renderPage(t - 50, 1000, 1, 5); without.renderPage(t - 50, 1000, 1, 5);
    with.renderPage(t, 1000, 1, 5); without.renderPage(t, 1000, 1, 5);
    int n = 0;
    for (int y = 0; y < 64; y++) for (int x = 60; x < 128; x++) n += with.canvas().get(x, y) && !without.canvas().get(x, y);
    return n;
  };
  diff(3000);   // the view moves at first
  diff(4900);
  const int fresh = diff(9000), later = diff(16000), old = diff(100000);
  EXPECT_GT(fresh, later);
  EXPECT_GT(later, old);
  EXPECT_GT(old, 3);
  EXPECT_EQ(0, diff(900000));
}

TEST(MapView, RadarShowsPacketsLive) {
  static MapView with, without;
  for (MapView* m : { &with, &without }) {
    m->setPosition(true, 40, -75, 0);
    add(*m, 1, 0, "a", 40.05f, -75);
    add(*m, 2, 0, "b", 40.05f, -75.08f);
  }
  auto diff = [&](uint32_t t) {   // on the radar, right of the text
    with.renderPage(t, 1000, 1, 5, true); without.renderPage(t, 1000, 1, 5, true);
    int n = 0;
    for (int y = 0; y < 64; y++) for (int x = 66; x < 128; x++) n += with.canvas().get(x, y) != without.canvas().get(x, y);
    return n;
  };
  for (uint32_t t = 1000; t < 5000; t += 50) EXPECT_EQ(0, diff(t));
  const uint8_t path[2] = { 2, 1 };
  with.onPacket("Data", NULL, path, 2, 1, 5000);
  for (uint32_t t = 5050; t < 9000; t += 50) EXPECT_GT(diff(t), 3) << t;   // hops, then its path stays
  EXPECT_GT(diff(60000), 3);
}

TEST(MapView, HighlightsAndKeepsFavorites) {
  static MapView plain, star;
  for (MapView* m : { &plain, &star }) {
    m->setPosition(true, 40, -75, 0);
    const uint8_t key[4] = { 1, 0, 0, 0 };
    m->addNode(key, "friend", 40.05f, -75, 1000, false, m == &star);
    for (int i = 0; i < 40; i++) m->renderPage(1000 + i * 50, 1000, 1, 5);
  }
  EXPECT_NE(0, memcmp(plain.canvas().rows, star.canvas().rows, sizeof(plain.canvas().rows)));

  static MapView m;   // the favorite is the farthest, and comes first, in the middle or last
  for (int at : { 0, 60, 199 }) {
    m.setPosition(true, 40, -75, 0);
    m.clearNodes();
    for (int i = 0; i < 200; i++) {
      const uint8_t key[4] = { (uint8_t)i, 7, 0, 0 };
      m.addNode(key, i == at ? "friend" : "other", i == at ? 45 : 40.01f + (i * 37 % 200) * 0.001f, -75, 1000, false, i == at);
    }
    ASSERT_TRUE(m.onKey(MapView::ENTER, 0));
    ASSERT_TRUE(m.onKey(MapView::PREV, 0));   // from the closest to the farthest
    EXPECT_STREQ("friend", m.selected()->name);
    ASSERT_TRUE(m.onKey(MapView::PREV, 0));   // the others are the closest ones
    EXPECT_LT(m.selected()->lat, 40.11f);
    m.leave();
  }

  m.clearNodes();   // nothing but favorites
  for (int i = 0; i < 200; i++) {
    const uint8_t key[4] = { (uint8_t)i, 7, 0, 0 };
    m.addNode(key, "f", 41 - i * 0.001f, -75, 1000, false, true);
  }
  ASSERT_TRUE(m.onKey(MapView::ENTER, 0));
  EXPECT_NEAR(40.801f, m.selected()->lat, 0.0005f);
}

TEST(MapView, RendersAnythingWithoutFailing) {
  NamedMap map;
  for (int variant = 0; variant < 8; variant++) {
    MapView m;
    if (variant & 1) m.openMap(map.data, sizeof(map.data));
    if (variant & 2) m.setPosition(true, 40, -75, 0);
    if (variant & 4) {
      for (int i = 0; i < 60; i++) add(m, i, 0, "A node with quite a long name", 40 + i % 7 * 0.01f, -75 + i % 11 * 0.02f);
    }
    int lit = 0;
    for (uint32_t t = 0; t < 200000; t += 170) {
      const uint8_t path[64] = { (uint8_t)(t % 60), 3, 7, 200 };
      if (t % 1700 == 0) m.onPacket("Channel message", t % 3400 ? path : NULL, path, t / 1700 % 64, 1, t);
      m.renderIdle(t, 1000 + t / 1000, t % 2 ? "" : "12:34", "Mon 21 Dec", t > 100000);
      lit += count(m.canvas()) > 0;
    }
    EXPECT_GT(lit, 1000);
    m.leaveIdle();
    for (uint32_t t = 200000; t < 300000; t += 90) {
      if (t % 2700 == 0) m.onKey(t % 5400 ? MapView::ENTER : MapView::NEXT, t);
      m.renderPage(t, 1200, 1, 9);
    }
    EXPECT_GT(count(m.canvas()), 0);
  }
}
TEST(MapView, BreadcrumbsMarksAndSpot) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  EXPECT_EQ(m.crumbCount(), 1);
  m.setPosition(true, 40.00005f, -75, 1000);   // ~6 m: GPS wander, not a crumb
  EXPECT_EQ(m.crumbCount(), 1);
  for (int i = 1; i <= 200; i++) m.setPosition(true, 40 + i * 0.0003f, -75, 1000 + i * 15000);   // ~33 m apart
  EXPECT_EQ(m.crumbCount(), MapView::CRUMBS);   // the oldest go
  m.setPosition(false, 0, 0, 9999999);   // lost the fix: nothing added
  EXPECT_EQ(m.crumbCount(), MapView::CRUMBS);
  m.setPosition(true, 40 + 200 * 0.0003f, -75, 9999999);
  add(m, 1, 0, "A", 40.06f, -75.01f);
  m.renderPage(10000000, 1000, 1, 5);
  MapCanvas plain = m.canvas();
  for (int i = 0; i < 100; i++) m.addMark(40 + i * 0.0006f, -75, i % 3 != 0, i - 50.0f);
  EXPECT_EQ(m.markCount(), MapView::MARKS);
  m.setSpot(true, 40.03f, -75);
  m.addMark(40.06f, -75, true, 1e9f);   // out of range SNRs are kept to the ends
  m.addMark(40.06f, -75, false, -1e9f);
  m.renderPage(10000100, 1000, 1, 5);
  EXPECT_NE(0, memcmp(plain.rows, m.canvas().rows, sizeof(plain.rows)));
  m.setSpot(true, -40, 100);   // far off the screen: no harm
  m.addMark(-40, 100, true, 0);
  for (int z = 0; z < 4; z++) { m.onKey(MapView::ENTER, 10000200 + z); m.renderPage(10000300 + z * 100, 1000, 1, 5); }
}

TEST(MapView, ScreensaversStayWithTheirScene) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
  for (int sv = 0; sv <= MapView::SAVER_COUNT; sv++) {   // one past the end: the show
    m.setSaver((uint8_t)sv);
    EXPECT_EQ(m.getSaver(), sv < MapView::SAVER_COUNT ? sv : MapView::SAVER_SHOW);
    uint32_t ms = 1000 + sv * 1000000;
    MapCanvas first;
    for (int f = 0; f < 200; f++) {   // a minute, with packets
      ms += 300;
      if (f % 20 == 5) { const uint8_t path[3] = { 1, 2, 3 }; m.onPacket("Advert", NULL, path, 3, 1, ms, -90, 5); }
      m.renderIdle(ms, 1000 + ms / 1000, "12:00", "Mon 1 Jan", f > 100);
      if (f == 0) first = m.canvas();
    }
    m.nextInTour(ms);
    m.renderIdle(ms + 10, 1000, "", "", false);
    m.leaveIdle();
  }
  // the radar on its own doesn't fade out and in: the frame a minute on still has its circle
  m.setSaver(MapView::SAVER_RADAR);
  m.renderIdle(5000000, 1000, "", "", false);
  m.renderIdle(5060000, 1000, "", "", false);
  int lit = 0;
  for (int y = 0; y < MapCanvas::H; y++) for (int x = 0; x < MapCanvas::W; x++) lit += m.canvas().get(x, y);
  EXPECT_GT(lit, 100);
  m.leaveIdle();
}

// Live: as a screensaver it waits for a packet, shows it twice and is quiet again. As a tool it replays
TEST(MapView, LiveShowsEachPacketTwiceThenWaits) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
  const uint8_t path[3] = { 1, 2, 3 };
  m.onPacket("Old", NULL, path, 3, 1, 500, -90, 5);
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  m.liveReset(1000);
  EXPECT_FALSE(m.livePending());   // what came before isn't news
  uint32_t ms = 1000;
  for (int f = 0; f < 20; f++) m.renderIdle(ms += 100, 1000, "12:00", "Mon 1 Jan", false);
  EXPECT_GE(m.liveQuietFor(ms), 2000u);
  m.onPacket("Advert", NULL, path, 3, 1, ms, -90, 5);
  EXPECT_TRUE(m.livePending());
  m.renderIdle(ms += 50, 1000, "12:00", "Mon 1 Jan", false);
  EXPECT_FALSE(m.livePending());
  EXPECT_EQ(m.liveQuietFor(ms), 0u);   // showing it
  uint32_t shown = 0;
  while (m.liveQuietFor(ms) == 0 && shown < 60000) { m.renderIdle(ms += 100, 1000, "12:00", "Mon 1 Jan", false); shown += 100; }
  EXPECT_GT(shown, 4000u);    // twice, with time to see it
  EXPECT_LT(shown, 20000u);   // and then it's done
  // as a tool, quiet: the last half hour again, and it says so
  m.setLiveTool(true);
  m.renderIdle(ms += 100, 1000, "12:00", "Mon 1 Jan", false);
  EXPECT_EQ(m.liveQuietFor(ms), 0u);
  int lit = 0;
  for (int x = 0; x < 30; x++) for (int y = 0; y < 9; y++) lit += m.canvas().get(x, y);
  EXPECT_GT(lit, 20);   // "Replay"
  m.setLiveTool(false);
  m.leaveIdle();
}

// The radar with the details stops its beam on each node long enough to read about it
TEST(MapView, RadarBeamStopsOnEachNode) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  static const char* const names[] = { "Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot" };
  for (int i = 0; i < 6; i++) add(m, i + 1, 100, names[i], 40 + 0.02f * cosf(i), -75 + 0.02f * sinf(i));
  m.setSaver(MapView::SAVER_RADAR);
  uint32_t ms = 1000;
  m.renderIdle(ms, 1000, "", "", false);
  std::vector<uint32_t> changes;
  uint8_t last[1024], now[1024];
  m.canvas().copyTo(last);
  int same_right = 0;
  for (int f = 0; f < 600; f++) {   // a minute
    m.renderIdle(ms += 100, 1000, "", "", false);
    m.canvas().copyTo(now);
    bool differ = false;   // the details, on the right
    for (int y = 0; y < 8 && !differ; y++) for (int x = 70 / 8; x < 16; x++) differ |= now[y * 16 + x] != last[y * 16 + x];
    if (differ && f > 20) changes.push_back(ms); else same_right++;   // after it faded in
    memcpy(last, now, sizeof(now));
  }
  for (size_t i = 1; i < changes.size(); i++) EXPECT_GE(changes[i] - changes[i - 1], 3000u) << "a name went by too soon";
  EXPECT_GE(changes.size(), 3u);
  m.leaveIdle();
}

// The radar turns with the heading. The beam stays on the node it stopped on while it turns, and then goes on to
// the next one round: not back to the same one, and none is left out
TEST(MapView, RadarBeamStaysOnItsNodeWhileTurning) {
  for (int turn : { -1, 1 }) {
    static MapView m;
    m = MapView();
    float lat = 40, lon = -75, course = 0;
    uint32_t ms = 1000;
    m.setPosition(true, lat, lon, ms);
    static const char* const names[] = { "Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot" };
    for (int i = 0; i < 6; i++) add(m, i + 1, 100, names[i], 40 + 0.4f * cosf(i), -75 + 0.5f * sinf(i));   // 40 km away
    m.setSaver(MapView::SAVER_RADAR);
    std::vector<uint8_t> held;   // the nodes it stopped on, in turn
    uint8_t was = 0;
    float worst = 0;   // how far the beam was from the node it stood on, in pixels
    for (int f = 0; f < 1800; f++) {   // three minutes, walking round in small circles
      ms += 100;
      if (f % 10 == 0) {   // 30 m a second, turning 25 degrees each time
        course += turn * 25 * 0.0174533f;
        lat += 30 * cosf(course) / 111320;
        lon += 30 * sinf(course) / 85300;
        m.setPosition(true, lat, lon, ms);
      }
      m.renderIdle(ms, 1000, "", "", false);
      const MapView::Node* n = m.beamHeld(ms);
      const uint8_t key = n ? n->key[0] : 0;
      if (key && key != was) held.push_back(key);
      was = key;
      if (!n || f < 20) continue;
      // the beam goes from the middle (32, 32) through the node: the pixels on the way there are lit
      float x, y;
      m.screenOf(n->lat, n->lon, x, y);
      const float len = hypotf(x - 32, y - 32);
      for (float t = 8; t < len - 5; t += 1) {   // from outside our own mark
        const int px = (int)lroundf(32 + (x - 32) * t / len), py = (int)lroundf(32 + (y - 32) * t / len);
        bool near = false;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) near |= m.canvas().get(px + dx, py + dy);
        if (!near) worst = fmaxf(worst, t);
      }
    }
    EXPECT_EQ(0, worst) << "the beam isn't on its node, turning " << turn;
    ASSERT_GE(held.size(), 12u) << turn;
    for (size_t i = 1; i < held.size(); i++) EXPECT_NE(held[i], held[i - 1]) << "stopped on the same node again, turning " << turn;
    for (size_t i = 6; i < held.size(); i++) EXPECT_EQ(held[i], held[i - 6]) << "left out a node, turning " << turn;
    m.leaveIdle();
  }
}

// Radar names: the lit row's long name slides by while the beam stands on it, at about 20 pixels a second with a
// pause at each end, and only in its row. Short names don't stop the beam
TEST(MapView, RadarNamesSlideByWhenLit) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "Camden Waterfront Repeater", 40.01f, -75);   // the closest: row 1
  add(m, 2, 0, "Bo", 40, -74.98f);
  add(m, 3, 0, "Cy", 39.97f, -75);
  m.setSaver(MapView::SAVER_NAMES);
  uint32_t ms = 1000;
  int lit_frames = 0, longest = 0, run = 0, moves = 0, held_short = 0, outside = 0;
  int at_start = 0, at_end = 0;   // frames that show the start or the end of the name
  uint8_t last[64 * 12];
  bool have_last = false;
  for (int f = 0; f < 1200; f++) {   // two minutes
    m.renderIdle(ms += 50, 1000, "", "", false);
    const MapView::Node* h = m.beamHeld(ms);
    if (h && h->key[0] != 1) held_short++;
    const bool lit = m.canvas().get(66, 3);   // row 1 is lit: white from x = 65, y = 1 to 12
    for (int x = 72; x < 128 && lit; x++) outside += !m.canvas().get(x, 13) || !m.canvas().get(x, 0) ? 0 : 1;
    if (!lit) { run = 0; have_last = false; continue; }
    lit_frames++;
    longest = std::max(longest, ++run);
    uint8_t now[64 * 12];
    for (int y = 1; y < 13; y++) for (int x = 72; x < 128; x++) now[(y - 1) * 64 + x - 64] = m.canvas().get(x, y);
    if (have_last && memcmp(now, last, sizeof(now)) != 0) moves++;
    memcpy(last, now, sizeof(now));
    have_last = true;
    // "C" at the start is dark at its left; when the end shows, the start has gone
    at_start += !m.canvas().get(73, 7);
    at_end += m.canvas().get(73, 7) && m.canvas().get(74, 7) && m.canvas().get(73, 5) && m.canvas().get(74, 5);
  }
  EXPECT_EQ(0, held_short) << "stopped on a short name";
  EXPECT_EQ(0, outside) << "drew outside the lit row";
  EXPECT_GE(longest * 50, 5000) << "lit long enough to read";   // 2 x 1 s of pauses and about 80 pixels to go
  EXPECT_GE(moves, 50) << "the name didn't slide";
  EXPECT_LE(moves, lit_frames * 2 / 3) << "no pauses";
  EXPECT_GT(at_start, 0);
  m.leaveIdle();
}

// Live: a packet heard directly from a node close by is a short trip from it to us, zoomed in so that it's more than a
// dot, on the radar and on a map. One without its sender's position still shows
TEST(MapView, LiveShowsOneHopTrips) {
  TestMap map;
  for (int with_map = 0; with_map < 2; with_map++) {
    for (int hops = 0; hops < 2; hops++) {
      static MapView m;
      m = MapView();
      if (with_map) ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
      m.setPosition(true, 40, -75, 0);
      const uint8_t next[4] = { 1, 0, 0, 0 };
      m.addNode(next, "Next door", 40.0012f, -74.9985f, 1000, true);   // 190 m
      add(m, 2, 0, "Hilltop", 40.05f, -75.03f);
      add(m, 3, 0, "Far", 40.4f, -75.5f);
      m.setSaver(with_map ? MapView::SAVER_LIVE : MapView::SAVER_LIVE_RADAR);
      uint32_t ms = 1000;
      m.liveReset(ms);
      m.renderIdle(ms += 50, 1000, "", "", false);
      if (hops) m.onPacket("Channel message", NULL, next, 1, 1, ms, -80, 8);   // passed on by next door
      else m.onPacket("Advert", next, NULL, 0, 1, ms, -80, 8);                  // from next door itself
      float shortest = 999;
      int shown = 0;
      for (int f = 0; f < 44; f++) {   // it plays for 4.5 s
        m.renderIdle(ms += 100, 1000, "", "", false);
        const MapView::Route* r = m.liveShowing();
        if (!r) continue;
        shown++;
        EXPECT_EQ(2, r->len);
        if (f < 24) continue;   // the camera flies there
        float x0, y0, x1, y1;
        m.screenOf(40.0012f, -74.9985f, x0, y0);
        m.screenOf(40, -75, x1, y1);
        EXPECT_TRUE(x0 >= 0 && x0 < 128 && y0 >= 0 && y0 < 52) << x0 << " " << y0;
        shortest = fminf(shortest, hypotf(x1 - x0, y1 - y0));
      }
      EXPECT_GT(shown, 40) << with_map << hops;
      EXPECT_GE(shortest, 15) << "from next door to us, in pixels: map " << with_map << ", hops " << hops;
      m.leaveIdle();
    }
  }
  // no position for the sender: only our end of it, but it's shown
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  m.liveReset(1000);
  const uint8_t stranger[4] = { 9, 9, 9, 9 };
  m.onPacket("Advert", stranger, NULL, 0, 1, 1050, -80, 8);
  m.renderIdle(1100, 1000, "", "", false);
  EXPECT_TRUE(m.liveShowing() != NULL);
  m.leaveIdle();
}

// Live on a busy mesh: a packet every 2 s for 5 minutes, which is faster than they play. It keeps up with the newest
// ones and drops old ones: none is shown more than a minute after it came, and it doesn't fall further behind
TEST(MapView, LiveKeepsUpWithABusyMesh) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 10; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.007f * (i % 3));
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  uint32_t ms = 1000;
  m.liveReset(ms);
  uint32_t worst = 0, worst_late = 0, last_start = 0;
  int trips = 0, dark = 0;
  for (int f = 0; f < 6000; f++) {   // 5 minutes
    ms += 50;
    if (f % 40 == 0) {   // up to 10 hops
      uint8_t path[10];
      const int hops = 1 + (f / 40) % 10;
      for (int h = 0; h < hops; h++) path[h] = (uint8_t)(1 + (h * 3 + f / 40) % 10);
      m.onPacket("Busy", NULL, path, hops, 1, ms, -90, 5);
    }
    m.renderIdle(ms, 1000, "", "", false);
    const MapView::Route* r = m.liveShowing();
    if (!r) { if (f > 40) dark++; continue; }
    const uint32_t lag = ms - r->start;
    worst = std::max(worst, lag);
    if (f >= 4800) worst_late = std::max(worst_late, lag);   // the last minute
    if (r->start != last_start) { trips++; last_start = r->start; }
  }
  EXPECT_LE(worst, 60000u) << "shown more than a minute late";
  EXPECT_LE(worst_late, 30000u) << "fell behind";
  EXPECT_GE(trips, 40) << "packets shown";
  EXPECT_LT(dark, 100) << "frames without a packet while they wait";
  m.leaveIdle();
}

// The clocks, with 24 and 12 hours: all of it shows, and nothing runs off the screen
TEST(MapView, ClocksWithTwelveHours) {
  MapView m;
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
  const char* const clocks[] = { "14:37", "2:37pm", "12:59am", "00:00", "11:11am" };
  for (const char* clk : clocks) {
    m.setSaver(MapView::SAVER_CLOCK);
    for (int f = 0; f < 30; f++) m.renderIdle(1000 + f * 100, 1000, clk, "Wed 31 Dec", f > 15);
    int lit = 0;   // the minutes: the right part of the clock isn't empty
    for (int x = 100; x < 128; x++) for (int y = 10; y < 27; y++) lit += m.canvas().get(x, y);
    EXPECT_GT(lit, 20) << clk;
    m.leaveIdle();
  }
  char hh[4], mm[4], ap[4];
  MapView::splitClock("2:37pm", hh, mm, ap);
  EXPECT_STREQ(hh, "2"); EXPECT_STREQ(mm, "37"); EXPECT_STREQ(ap, "pm");
  MapView::splitClock("14:05", hh, mm, ap);
  EXPECT_STREQ(hh, "14"); EXPECT_STREQ(mm, "05"); EXPECT_STREQ(ap, "");
}

// Every text drawn while the tests ran stays on the screen, unless clipped on purpose
static int clipped = 0;
static void onClip(const char* s, int x, int y) {
  if (clipped++ < 20) fprintf(stderr, "off the screen: \"%s\" at x=%d y=%d\n", s, x, y);
}

// ---------------------------------------------------------------- hardening
// Edge cases: nothing known, too much, odd names, time that wraps or jumps, and random packets. Each test
// also checks that it drew no text off the screen itself, so a failure points at the test that caused it

struct Rng {   // the same numbers on every machine
  uint32_t s;
  explicit Rng(uint32_t seed) : s(seed ? seed : 1) {}
  uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
  int below(int n) { return (int)(next() % (uint32_t)n); }
  float range(float a, float b) { return a + (b - a) * (next() % 100000) / 100000.0f; }
};

static int lit(const MapCanvas& c) {
  int n = 0;
  for (int y = 0; y < MapCanvas::H; y++) for (int x = 0; x < MapCanvas::W; x++) n += c.get(x, y);
  return n;
}

// A minute of the idle screen, with a packet now and then. Returns how many frames had anything on them
static int idleMinute(MapView& m, uint32_t& ms, uint32_t now, const char* clock, const char* date, int step = 50,
                      int frames = 1200) {
  int shown = 0;
  for (int f = 0; f < frames; f++) {
    ms += step;
    if (f % 60 == 7) {
      const uint8_t path[4] = { 1, 2, 3, (uint8_t)f };
      const uint8_t src[4] = { 9, 0, 0, 0 };
      m.onPacket("Advert", f % 120 == 7 ? src : NULL, path, f % 5, 1, ms, f % 2 ? -95.0f : 0, 4);
    }
    m.renderIdle(ms, now, clock, date, f > frames / 2);
    shown += lit(m.canvas()) > 0;
  }
  return shown;
}

// The map page and the radar page, with keys pressed now and then
static void browse(MapView& m, uint32_t& ms, uint32_t now, int seconds) {
  for (int radar = 0; radar < 2; radar++) {
    m.leaveIdle();
    for (int f = 0; f < seconds * 20; f++) {
      ms += 50;
      if (f % 25 == 3) m.onKey(f % 75 == 3 ? MapView::ENTER : f % 75 == 28 ? MapView::NEXT : MapView::PREV, ms);
      m.renderPage(ms, now, 1, 5, radar);
    }
  }
}

TEST(Hardening, EverySaverWithoutPositionClockOrMap) {
  const int clips = clipped;
  for (int with_nodes = 0; with_nodes < 2; with_nodes++) {
    for (int s = 0; s < MapView::SAVER_COUNT; s++) {
      for (int tool = 0; tool < 2; tool++) {
        static MapView m;
        m = MapView();
        if (with_nodes) for (int i = 0; i < 6; i++) add(m, i + 1, 0, "Node", 40 + i * 0.01f, -75 - i * 0.01f, i % 2);
        m.setSaver((uint8_t)s);
        m.setLiveTool(tool);
        uint32_t ms = 1000;
        m.liveReset(ms);
        const int shown = idleMinute(m, ms, 0, "", "");
        m.nextInTour(ms);
        m.renderIdle(ms += 50, 0, "", "", false);
        // the live screensaver may stay dark until there's something to show; all others draw something
        if (s != MapView::SAVER_LIVE && s != MapView::SAVER_LIVE_RADAR) EXPECT_GT(shown, 600) << "saver " << s;
        m.leaveIdle();
        EXPECT_FALSE(m.hasMapHere());
      }
    }
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Places the nodes for one of the cases below. Returns how many were offered
static int placeNodes(MapView& m, int kind, Rng& r) {
  m.clearNodes();
  int n = 0;
  auto put = [&](float lat, float lon, bool fav = false) {
    const uint8_t key[4] = { (uint8_t)(n * 7), (uint8_t)(n * 13 + 1), (uint8_t)n, (uint8_t)(n >> 8) };
    char name[16];
    snprintf(name, sizeof(name), "N%d", n);
    m.addNode(key, name, lat, lon, 1700000000u - n * 600, n % 3 != 0, fav);
    n++;
  };
  switch (kind) {
    case 0: break;                                                                  // none
    case 1: for (int i = 0; i < MapView::MAX_NODES + 60; i++) put(40 + r.range(-0.3f, 0.3f), -75 + r.range(-0.4f, 0.4f)); break;
    case 2: for (int i = 0; i < MapView::MAX_NODES + 4; i++) put(40.02f, -75.01f); break;   // all on one spot
    case 3: for (int i = 0; i < MapView::MAX_NODES; i++) put(40, -75); break;               // where we are
    case 4:                                                                         // the other side of the world
      put(-40, 105); put(90, 0); put(-90, 0); put(0, 180); put(0, -180); put(40, 105); put(-40, -75); put(89.99f, 179.99f);
      put(40.001f, -75); put(49, -75);   // and one 1000 km north
      break;
    case 5: for (int i = 0; i < MapView::MAX_NODES + 30; i++) put(40 + r.range(-2, 2), -75 + r.range(-2, 2), true); break;   // all favourites
    case 6: for (int i = 0; i < MapView::MAX_NODES + 30; i++) put(r.range(-90, 90), r.range(-180, 180), i % 2); break;    // anywhere
  }
  return n;
}

static const uint8_t ALL_SAVERS[] = { MapView::SAVER_RADAR, MapView::SAVER_NAMES, MapView::SAVER_CLOCK, MapView::SAVER_LIVE_RADAR,
                                      MapView::SAVER_SHOW, MapView::SAVER_TOUR, MapView::SAVER_LIVE, MapView::SAVER_STATUS };

// One case of placeNodes(), with and without our position: every screensaver for a while, then both pages
static void nodesOnEveryView(int kind) {
  for (int pos = 0; pos < 2; pos++) {
    static MapView m;
    m = MapView();
    Rng r(kind * 10 + pos + 1);
    if (pos) m.setPosition(true, 40, -75, 0);
    m.setRadio(22, 910.525f, 62.5f, 7);
    const int offered = placeNodes(m, kind, r);
    EXPECT_LE(m.numNodes(), +MapView::MAX_NODES);
    EXPECT_EQ(m.numNodes(), offered < +MapView::MAX_NODES ? offered : +MapView::MAX_NODES) << kind;
    for (int i = 1; i < m.numNodes(); i++) EXPECT_LE(m.node(i - 1).dist, m.node(i).dist) << kind;
    for (int i = 0; i < m.numNodes(); i++) EXPECT_TRUE(std::isfinite(m.node(i).dist) && std::isfinite(m.node(i).dir)) << kind;
    uint32_t ms = 1000;
    for (uint8_t s : ALL_SAVERS) {
      m.setSaver(s);
      m.liveReset(ms);
      idleMinute(m, ms, 1700000000u, "12:34", "Mon 21 Dec", 100, 600);
      m.leaveIdle();
    }
    browse(m, ms, 1700000000u, 8);
    EXPECT_TRUE(std::isfinite(m.likelyRange()) && std::isfinite(m.clearRange()));
  }
}

TEST(Hardening, NoneManyAndPiledUpNodesOnEveryView) {
  const int clips = clipped;
  for (int kind : { 0, 1, 2, 3, 5 }) nodesOnEveryView(kind);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// The radar with the details: with nodes all in one spot, or right where we are, the beam still goes round
TEST(Hardening, RadarBeamWithNodesInOneSpot) {
  const int clips = clipped;
  for (int kind : { 2, 3 }) {
    static MapView m;
    m = MapView();
    Rng r(kind);
    m.setPosition(true, 40, -75, 0);
    placeNodes(m, kind, r);
    m.setSaver(MapView::SAVER_RADAR);
    uint32_t ms = 1000;
    uint8_t first[1024], now[1024];
    m.renderIdle(ms, 1700000000u, "", "", false);
    m.canvas().copyTo(first);
    int changed = 0;
    for (int f = 0; f < 1200; f++) {   // two minutes
      m.renderIdle(ms += 100, 1700000000u, "", "", false);
      m.canvas().copyTo(now);
      changed += memcmp(first, now, sizeof(now)) != 0;
      memcpy(first, now, sizeof(now));
    }
    EXPECT_GT(changed, 100) << "the beam stood still, case " << kind;
    m.leaveIdle();
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

static const char* const ODD_NAMES[] = {
  "",
  " ",
  "     ",
  "A name that is exactly twenty-seven",            // 35
  "WWWWWWWWWWWWWWWWWWWWWWWWWWW",                    // 27 wide letters
  "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
  " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~",
  "%s%s%n%d%x",
  "\xC3\xA9t\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x93\xA1 caf\xC3\xA9",   // UTF-8
  "\x80\x81\xFE\xFF\xC0\xC1",                                      // not even UTF-8
  "\t\n\r\x01\x1F\x7F",                                            // control characters
  "a\x7F" "b c\x1B[31m",
  "  leading and trailing  ",
  "MMMMMMMMMMMMMMMMMMMMMMMMMM@",
  "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@",
};
static const int NUM_ODD = sizeof(ODD_NAMES) / sizeof(ODD_NAMES[0]);

// The name of the chosen node at the top of the page slides through with ticker(), clipped at x = 0 on purpose. The
// clip check can't tell that from a mistake when the clip is the left edge of the screen, so that one is let through
static void onClipButTicker(const char* s, int x, int y) {
  if (y == 9 && x <= 0 && MapCanvas::textWidth(font_bold, s) > MapCanvas::W) return;
  onClip(s, x, y);
}

TEST(Hardening, OddNamesAreCleanedAndFitEverywhere) {
  MapCanvas::clipHook() = &onClipButTicker;
  const int clips = clipped;
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < NUM_ODD; i++) {
    const uint8_t key[4] = { (uint8_t)(0xA0 + i), (uint8_t)i, 1, 2 };
    m.addNode(key, ODD_NAMES[i], 40 + 0.004f * (i + 1) * cosf(i), -75 + 0.005f * (i + 1) * sinf(i), 1700000000u, i % 2, i % 4 == 0);
  }
  ASSERT_EQ(NUM_ODD, m.numNodes());
  for (int i = 0; i < m.numNodes(); i++) {
    const char* s = m.node(i).name;
    const size_t len = strlen(s);
    EXPECT_GT(len, 0u) << i;
    EXPECT_LT(len, sizeof(m.node(i).name));
    EXPECT_NE(' ', s[0]) << s;
    EXPECT_NE(' ', s[len - 1]) << s;
    for (size_t k = 0; k < len; k++) {
      EXPECT_TRUE(s[k] >= 32 && s[k] <= 126) << "byte " << (int)(uint8_t)s[k] << " in a name";
      if (k) EXPECT_FALSE(s[k] == ' ' && s[k - 1] == ' ') << s;
    }
  }
  // packet labels are names too
  uint32_t ms = 1000;
  for (int i = 0; i < NUM_ODD; i++) {
    const uint8_t path[2] = { (uint8_t)(0xA0 + (i + 1) % NUM_ODD), (uint8_t)(0xA0 + i) };
    m.onPacket(ODD_NAMES[i], NULL, path, 2, 1, ms += 3000, -90, 3);
    m.renderPage(ms + 100, 1700000000u, 0, 1);
  }
  for (int s = 0; s < MapView::SAVER_COUNT; s++) {
    m.setSaver((uint8_t)s);
    m.liveReset(ms);
    idleMinute(m, ms, 1700000000u, "23:59", "Wed 31 Dec", 100, 600);
    m.nextInTour(ms);
    m.leaveIdle();
  }
  // every node close up, on the map page and on the radar page
  for (int radar = 0; radar < 2; radar++) {
    m.leaveIdle();
    m.onKey(MapView::NEXT, ms);   // from another page
    m.renderPage(ms += 50, 1700000000u, 1, 5, radar);
    m.onKey(MapView::ENTER, ms);
    for (int i = 0; i < NUM_ODD + 2; i++) {
      for (int f = 0; f < 80; f++) m.renderPage(ms += 50, 1700000000u, 1, 5, radar);   // names slide by
      m.onKey(MapView::NEXT, ms);
    }
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
  MapCanvas::clipHook() = &onClip;
}

TEST(Hardening, CleanNameKeepsToItsBuffer) {
  char big[64];
  for (size_t size = 1; size <= 8; size++) {
    for (int i = 0; i < NUM_ODD; i++) {
      memset(big, 'Z', sizeof(big));
      MapView::cleanName(big, size, ODD_NAMES[i]);
      EXPECT_LT(strlen(big), size);
      for (size_t k = size; k < sizeof(big); k++) ASSERT_EQ('Z', big[k]) << "wrote past " << size << " bytes";
    }
  }
}

// From half a minute before the 49-day wrap of millis() to half a minute after it
TEST(Hardening, MillisWrapOnEveryScreen) {
  const int clips = clipped;
  for (int s = 0; s < MapView::SAVER_COUNT; s++) {
    static MapView m;
    m = MapView();
    m.setPosition(true, 40, -75, 0xFFFF0000u);
    for (int i = 0; i < 6; i++) add(m, i + 1, 0, "Node", 40 + 0.01f * (i + 1), -75 + 0.01f * i);
    m.setSaver((uint8_t)s);
    uint32_t ms = 0xFFFFFFFFu - 30000;
    m.liveReset(ms);
    const int shown = idleMinute(m, ms, 1700000000u, "12:00", "Mon 1 Jan");
    if (s != MapView::SAVER_LIVE && s != MapView::SAVER_LIVE_RADAR) EXPECT_GT(shown, 600) << "saver " << s;
    m.leaveIdle();
    ms = 0xFFFFFFFFu - 10000;
    browse(m, ms, 1700000000u, 10);
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Live across the wrap: a packet just before it is news, shown twice and then done; one just after it too
TEST(Hardening, LiveAcrossTheMillisWrap) {
  for (uint32_t packet_at : { 0xFFFFFF00u, 0xFFFFFFFFu, 0x00000010u }) {
    static MapView m;
    m = MapView();
    m.setPosition(true, 40, -75, 0);
    for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
    m.setSaver(MapView::SAVER_LIVE_RADAR);
    uint32_t ms = 0xFFFFFFFFu - 6000;
    m.liveReset(ms);
    EXPECT_FALSE(m.livePending());
    while ((int32_t)(packet_at - ms) > 0) m.renderIdle(ms += 50, 1000, "12:00", "Mon 1 Jan", false);
    EXPECT_GE(m.liveQuietFor(ms), 5000u);
    EXPECT_LT(m.liveQuietFor(ms), 60000u) << "quiet for days after the wrap";
    const uint8_t path[3] = { 1, 2, 3 };
    m.onPacket("Advert", NULL, path, 3, 1, ms, -90, 5);
    EXPECT_TRUE(m.livePending()) << packet_at;
    m.renderIdle(ms += 50, 1000, "12:00", "Mon 1 Jan", false);
    EXPECT_FALSE(m.livePending());
    uint32_t shown = 0;
    while (m.liveQuietFor(ms) == 0 && shown < 60000) { m.renderIdle(ms += 100, 1000, "12:00", "Mon 1 Jan", false); shown += 100; }
    EXPECT_GT(shown, 4000u) << packet_at;
    EXPECT_LT(shown, 20000u) << packet_at;
    EXPECT_LT(m.liveQuietFor(ms), 1000u);
    m.leaveIdle();
  }
}

// A trace that's started just before the wrap fails after its timeout, not at once and not never
TEST(Hardening, TraceTimeoutAcrossTheMillisWrap) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "a", 40.02f, -75);
  const uint8_t one[1] = { 1 };
  const uint32_t t0 = 0xFFFFFC00u;
  m.onTraceSent(one, 1, 1, 3000, t0);
  m.renderPage(t0 + 1000, 1000, 1, 5);
  EXPECT_EQ(MapView::WAITING, m.traceState());
  m.renderPage(t0 + 3500, 1000, 1, 5);   // past the wrap
  EXPECT_EQ(MapView::FAILED, m.traceState());
  m.renderPage(t0 + 3500 + 3300, 1000, 1, 5);
  EXPECT_EQ(MapView::NO_TRACE, m.traceState());
}

// The clock of the device may go back (set from the app) or jump ahead by a year (GPS after a long time off)
TEST(Hardening, RtcJumpsWhileShowing) {
  const int clips = clipped;
  static const uint32_t nows[] = { 1700000000u, 1700003600u, 1600000000u, 0, 1, 1700000000u + 366u * 86400u, 0xFFFFFFFFu, 1700000000u };
  for (int s = 0; s < MapView::SAVER_COUNT; s++) {
    static MapView m;
    m = MapView();
    m.setPosition(true, 40, -75, 0);
    for (int i = 0; i < 6; i++) {
      const uint8_t key[4] = { (uint8_t)(i + 1), 0, 0, 0 };
      m.addNode(key, "Node", 40 + 0.01f * (i + 1), -75 + 0.01f * i, i == 0 ? 0 : i == 1 ? 0xFFFFFFFFu : 1700000000u - i * 1000, true);
    }
    m.setSaver((uint8_t)s);
    uint32_t ms = 1000;
    for (uint32_t now : nows) idleMinute(m, ms, now, "09:41", "Tue 2 Jan", 100, 150);
    m.leaveIdle();
    for (uint32_t now : nows) browse(m, ms, now, 1);
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Random paths: hash sizes 0 to 5, up to 70 hops, keys that share their first bytes, with and without our position
TEST(Hardening, FuzzPackets) {
  const int clips = clipped;
  static uint8_t path[70 * 5 + 8];
  for (int round = 0; round < 6; round++) {
    static MapView m;
    m = MapView();
    Rng r(1234 + round);
    const bool pos = round % 2 == 0;
    if (pos) m.setPosition(true, 40, -75, 0);
    m.setRadio(22, 910.525f, 62.5f, 7);
    for (int i = 0; i < (round < 4 ? 60 : MapView::MAX_NODES + 10); i++) {   // few distinct first bytes: hashes collide
      const uint8_t key[4] = { (uint8_t)r.below(round < 2 ? 4 : 16), (uint8_t)r.below(3), (uint8_t)r.below(2), (uint8_t)r.next() };
      m.addNode(key, "relay", round == 5 ? r.range(-90, 90) : 40 + r.range(-0.2f, 0.2f), round == 5 ? r.range(-180, 180) : -75 + r.range(-0.2f, 0.2f),
                1700000000u, r.below(4) != 0, r.below(10) == 0);
    }
    uint32_t ms = round == 3 ? 0xFFFFFFFFu - 100000 : 1000;
    for (int i = 0; i < 4000; i++) {
      const int hops = r.below(71), hash = r.below(6);
      for (size_t k = 0; k < sizeof(path); k++) path[k] = (uint8_t)(r.below(3) ? r.below(16) : r.next());
      uint8_t src[4] = { (uint8_t)r.below(16), (uint8_t)r.below(3), (uint8_t)r.below(2), (uint8_t)r.next() };
      const float rssi = r.below(3) ? -r.range(40, 140) : 0, snr = r.range(-25, 15);
      ms += r.below(800);
      m.onPacket(r.below(5) ? "Channel message" : "", r.below(2) ? src : NULL, path, hops, hash, ms, rssi, snr);
      ASSERT_LE(m.lastWayLength(), +MapView::MAX_ROUTE);
      ASSERT_GE(m.lastWayLength(), 0);
      if (!pos) ASSERT_LE(m.lastWayLength(), +MapView::MAX_ROUTE);
      if (r.below(4) == 0) m.onHeardUs(path, hash, r.range(-20, 15), ms);
      if (i % 7 == 0) m.renderPage(ms, 1700000000u, 1, 5, i % 14 == 0);
      if (i % 11 == 0) {
        m.setSaver((uint8_t)r.below(MapView::SAVER_COUNT));
        m.renderIdle(ms, 1700000000u, "12:00", "Mon 1 Jan", false);
        m.leaveIdle();
      }
      if (i % 500 == 0) {
        m.onTraceSent(path, hash, hops, 2000, ms);
        if (hops) m.onTraceAnswer(path, hash, hops, path, -100, 3, ms + 500);
      }
    }
    EXPECT_GT(m.packetCount(), 0u);
    EXPECT_TRUE(std::isfinite(m.likelyRange()) && std::isfinite(m.clearRange()));
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// ---- found by the tests above. See test/HARDENING_FINDINGS.md

// Live starts after a long time without packets: the old ones aren't news, also when they're more than 24.8 days
// old, where a signed difference of times wraps
TEST(Hardening, LiveResetAfter25DaysIgnoresOldPackets) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
  const uint8_t path[3] = { 1, 2, 3 };
  m.onPacket("Old", NULL, path, 3, 1, 1000, -90, 5);
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  for (uint32_t later : { 3600000u, 20u * 86400000u, 25u * 86400000u, 40u * 86400000u }) {
    m.liveReset(1000 + later);
    EXPECT_FALSE(m.livePending()) << later / 86400000.0 << " days later";
  }
}

// Nodes on the other side of the world (a contact whose last position is from a trip, or a node far away
// heard through the mesh): the radar's details and the show's "farthest node" can't fit five digits of km
TEST(Hardening, FarNodesFitOnEveryView) {
  const int clips = clipped;
  for (int kind : { 4, 6 }) nodesOnEveryView(kind);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// A flat map at the middle latitude is fine nearby but makes the far side of the world up to 10 % farther than it
// can be (half the earth's circumference is 20015 km)
TEST(Hardening, DistancesStayBelowHalfTheEarth) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  add(m, 1, 0, "antipode", -40, 105);
  add(m, 2, 0, "pole", -90, 0);
  add(m, 3, 0, "date line", 0, 180);
  for (int i = 0; i < m.numNodes(); i++) EXPECT_LE(m.node(i).dist, 20040000.0f) << m.node(i).name;
}

// Far away on the sphere, and across the date line both ways: the short way round, in the right direction
TEST(Hardening, DistancesAndDirectionsFarAway) {
  struct Case { float lat0, lon0, lat1, lon1, km, deg; } cases[] = {
    { 40, -75, -40, 105, 20015, -1 },            // the antipode: any direction
    { 0, 0, 0, 90, 10019, 90 },                  // a quarter of the equator, east
    { 0, 179.5f, 0, -179.5f, 111.3f, 90 },       // across the date line, east
    { 0, -179.5f, 0, 179.5f, 111.3f, 270 },      // and west
    { 51.5f, -0.13f, 40.71f, -74.0f, 5570, 288 },   // London to New York: north of west at the start
    { 89, 0, 89, 180, 222.6f, 0 },               // over the pole
    { 40, -75, 40.3f, -75, 33.4f, 0 },           // nearby, flat
  };
  for (auto& c : cases) {
    static MapView m;
    m = MapView();
    m.setPosition(true, c.lat0, c.lon0, 0);
    add(m, 1, 0, "n", c.lat1, c.lon1);
    EXPECT_NEAR(c.km, m.node(0).dist / 1000, c.km * 0.005f + 0.5f) << c.lat1 << " " << c.lon1;
    if (c.deg >= 0) EXPECT_LT(degreesOff(m.node(0).dir, c.deg), 1.5f) << c.lat1 << " " << c.lon1;
  }
}

// The show: the farthest node's scene is up when the contacts change and none with a position are left
TEST(Hardening, ShowSurvivesNodesGoingAwayDuringTheFarthestNode) {
  static MapView m;
  m = MapView();
  m.setPosition(true, 40, -75, 0);
  m.setSaver(MapView::SAVER_SHOW);
  uint32_t ms = 1000;
  for (int f = 0; f < 4000; f++) {   // over three minutes: every scene comes up
    m.clearNodes();
    if (f % 2 == 0) for (int i = 0; i < 5; i++) add(m, i + 1, 0, "N", 40.01f + i * 0.01f, -75);   // gone every other frame
    m.renderIdle(ms += 50, 1700000000u, "12:00", "Mon 1 Jan", false);
  }
  m.leaveIdle();
}

// ---------------------------------------------------------------- Live filter, signal bars, speed

static const uint8_t PATH3[3] = { 1, 2, 3 };

static void liveNodes(MapView& m) {
  m.setPosition(true, 40, -75, 0);
  for (int i = 0; i < 5; i++) add(m, i + 1, 100, "N", 40.01f + i * 0.01f, -75.0f + i * 0.01f);
}

// Live shows only messages or only adverts if asked to. The others don't light up a dark Live, aren't replayed,
// and don't cross the map while it listens
TEST(LiveFilter, OnlyItsKindLightsUpAndPlays) {
  static MapView m;
  m = MapView();
  liveNodes(m);
  EXPECT_EQ(0, m.liveFilter());
  m.setLiveFilter(9);   // not one: all
  EXPECT_EQ(0, m.liveFilter());
  m.setLiveFilter(MapView::PKT_MESSAGE);
  EXPECT_EQ(MapView::PKT_MESSAGE, m.liveFilter());
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  uint32_t ms = 1000;
  m.liveReset(ms);
  for (int k = 0; k < 3; k++) {
    m.onPacket("Advert", NULL, PATH3, 3, 1, ms, -90, 5, MapView::PKT_ADVERT);
    m.onPacket("Receipt", NULL, PATH3, 3, 1, ms, -90, 5, MapView::PKT_OTHER);
    EXPECT_FALSE(m.livePending()) << "a filtered packet would wake the dark screensaver";
    for (int f = 0; f < 20; f++) {
      m.renderIdle(ms += 50, 1000, "", "", false);
      EXPECT_TRUE(m.liveShowing() == NULL);
    }
  }
  EXPECT_EQ(6u, m.packetCount());   // still counted
  m.onPacket("Channel message", NULL, PATH3, 3, 1, ms, -90, 5, MapView::PKT_MESSAGE);
  EXPECT_TRUE(m.livePending());
  m.renderIdle(ms += 50, 1000, "", "", false);
  ASSERT_TRUE(m.liveShowing() != NULL);
  EXPECT_EQ(MapView::PKT_MESSAGE, m.liveShowing()->kind);
  m.leaveIdle();

  // adverts only: the same the other way round
  m.setLiveFilter(MapView::PKT_ADVERT);
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  m.liveReset(ms);
  m.onPacket("Private message", NULL, PATH3, 3, 1, ms, -90, 5, MapView::PKT_MESSAGE);
  EXPECT_FALSE(m.livePending());
  m.onPacket("Advert", NULL, PATH3, 3, 1, ms, -90, 5, MapView::PKT_ADVERT);
  EXPECT_TRUE(m.livePending());
  m.leaveIdle();
}

// Changing the filter lets go of what was kept for the replay of other kinds; the replay keeps to it
TEST(LiveFilter, ReplayKeepsToTheFilter) {
  static MapView m;
  m = MapView();
  liveNodes(m);
  for (int k = 0; k < 10; k++) {   // in the last half hour, all kinds
    const uint8_t kind = k % 3 == 0 ? MapView::PKT_MESSAGE : k % 3 == 1 ? MapView::PKT_ADVERT : MapView::PKT_OTHER;
    m.onPacket("P", NULL, PATH3, 3, 1, 1000 + k * 60000, -90, 5, kind);
  }
  m.setLiveFilter(MapView::PKT_MESSAGE);
  m.setSaver(MapView::SAVER_LIVE_RADAR);
  m.setLiveTool(true);
  uint32_t ms = 1000 + 15 * 60000;
  m.liveReset(ms);
  int replays = 0;
  uint32_t last = 0;
  for (int f = 0; f < 1200; f++) {
    m.renderIdle(ms += 50, 1000, "", "", false);
    const MapView::Route* r = m.liveShowing();
    if (!r) continue;
    EXPECT_EQ(MapView::PKT_MESSAGE, r->kind);
    if (r->start != last) { replays++; last = r->start; }
  }
  EXPECT_GE(replays, 3);   // all four messages come round, one after the other
  m.setLiveTool(false);
  m.leaveIdle();
}

static int litIn(const MapCanvas& c, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) n += c.get(x, y);
  return n;
}

// While it listens, the caption says which kind it waits for, and the number counts those
TEST(LiveFilter, CaptionTellsTheFilter) {
  const int clips = clipped;
  MapCanvas frames[3];
  for (int f = 0; f < 3; f++) {
    static MapView m;
    m = MapView();
    liveNodes(m);
    m.setLiveFilter((uint8_t)f);
    m.setSaver(MapView::SAVER_LIVE_RADAR);
    m.setLiveTool(true);   // lit, with nothing to replay
    uint32_t ms = 1000;
    m.liveReset(ms);
    for (int k = 0; k < 40; k++) m.renderIdle(ms += 50, 1000, "", "", true);
    frames[f] = m.canvas();
    EXPECT_GT(litIn(m.canvas(), 0, 53, 127, 63), 40) << f;
    if (f) EXPECT_GT(litIn(m.canvas(), 80, 53, 127, 63), 20) << "the filter at the right, " << f;
    m.setLiveTool(false);
    m.leaveIdle();
  }
  EXPECT_NE(0, memcmp(frames[0].rows, frames[1].rows, sizeof(frames[0].rows)));
  EXPECT_NE(0, memcmp(frames[1].rows, frames[2].rows, sizeof(frames[1].rows)));
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// How well we heard the last hop of the packet: 1 to 4 bars from its SNR, none if that isn't known
TEST(LiveSignal, BarsFromSnr) {
  static MapView m;
  m = MapView();
  liveNodes(m);
  const struct { float rssi, snr; int bars; } cases[] = {
    { -80, 9, 4 }, { -90, 5, 4 }, { -95, 4.9f, 3 }, { -100, 0, 3 }, { -105, -0.5f, 2 }, { -110, -7, 2 }, { -115, -7.5f, 1 },
    { -120, -18, 1 }, { 0, 6, 0 },
  };
  uint32_t ms = 1000;
  for (auto& c : cases) {
    m.setSaver(MapView::SAVER_LIVE_RADAR);
    m.liveReset(ms);
    m.onPacket("Advert", NULL, PATH3, 3, 1, ms, c.rssi, c.snr, MapView::PKT_ADVERT);
    m.renderIdle(ms += 50, 1000, "", "", false);
    ASSERT_TRUE(m.liveShowing() != NULL);
    EXPECT_EQ(c.bars, m.liveShowing()->bars) << c.snr;
    m.leaveIdle();
    ms += 60000;
  }
}

// The bars are drawn before the hops, also with a long name, the replay tag, on the map and on the radar
TEST(LiveSignal, BarsFitBesideTheHops) {
  const int clips = clipped;
  TestMap map;
  const char* const labels[] = { "Advert", "A very long name of a node that slides by in the caption" };
  for (int with_map = 0; with_map < 2; with_map++) {
    for (int tool = 0; tool < 2; tool++) {
      for (const char* label : labels) {
        for (float snr : { 8.0f, -12.0f }) {
          static MapView m;
          m = MapView();
          if (with_map) ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
          liveNodes(m);
          m.setSaver(with_map ? MapView::SAVER_LIVE : MapView::SAVER_LIVE_RADAR);
          m.setLiveTool(tool);
          uint32_t ms = 1000;
          if (tool) { m.onPacket(label, NULL, PATH3, 3, 1, ms, -90, snr); ms += 5 * 60000; }   // replayed
          m.liveReset(ms);
          if (!tool) m.onPacket(label, NULL, PATH3, 3, 1, ms, -90, snr);
          for (int f = 0; f < 30; f++) m.renderIdle(ms += 50, 1000, "", "", true);
          ASSERT_TRUE(m.liveShowing() != NULL);
          const int w = MapCanvas::textWidth(font_small, "3 hops") + 5, x = MapCanvas::W - w - 12;
          // the tallest bar is up when it's heard well, only its foot when not
          EXPECT_EQ(snr > 0, litIn(m.canvas(), x + 9, 54, x + 10, 57) > 0) << label << " " << snr;
          EXPECT_GT(litIn(m.canvas(), x + 9, 60, x + 10, 60), 0);
          EXPECT_EQ(0, litIn(m.canvas(), x - 1, 53, x - 1, 63)) << "the name runs into the bars";
          m.setLiveTool(false);
          m.leaveIdle();
        }
      }
    }
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// The radar trail skips most pixels without atan2f, and the rings are kept: drawn exactly as before. Every saver for
// a minute, and the radar page, compared frame by frame with the slow way (MAPVIEW_CHECK_TRAIL)
TEST(Speed, RadarTrailAndRingsAreExact) {
  for (int s = 0; s < MapView::SAVER_COUNT; s++) {
    for (int heading = 0; heading < 2; heading++) {
      static MapView m;
      m = MapView();
      liveNodes(m);
      m.setSaver((uint8_t)s);
      uint32_t ms = 1000;
      m.liveReset(ms);
      for (int f = 0; f < 1200; f++) {
        ms += 50;
        if (heading && f % 20 == 0) m.onMotion(1.4f, (float)((f / 20 * 37) % 360), ms);   // the radar turns
        if (f % 80 == 5) m.onPacket("Advert", NULL, PATH3, 3, 1, ms, -90, 5);
        m.renderIdle(ms, 1000, "12:00", "Mon 1 Jan", false);
      }
      m.leaveIdle();
      for (int f = 0; f < 200; f++) m.renderPage(ms += 50, 1000, 1, 3, true);
      if (s == MapView::SAVER_RADAR || s == MapView::SAVER_LIVE_RADAR) EXPECT_GT(m.trail_checks, 2000u) << s;
      EXPECT_EQ(0u, m.trail_mismatches) << "saver " << s << " heading " << heading;
    }
  }
}

// Idle frames that look like the one before come slower, up to 250 ms apart. A frame drawn after a wait looks like
// one drawn at every 50 ms would (compared with a copy that draws now), and none is late by more than that
TEST(Speed, StillIdleFramesComeSlower) {
  TestMap map;
  for (int with_map = 0; with_map < 2; with_map++) {
    for (int s = 0; s < MapView::SAVER_COUNT; s++) {
      if (s == MapView::SAVER_STATUS) continue;   // drawn by UITask
      static MapView m, now;
      m = MapView();
      if (with_map) ASSERT_TRUE(m.openMap(map.data, sizeof(map.data)));
      liveNodes(m);
      m.setSaver((uint8_t)s);
      uint32_t ms = 1000, next = 0;
      m.liveReset(ms);
      MapCanvas shown;
      int renders = 0, late = 0, worst = 0;
      for (int f = 0; f < 2400; f++) {   // two minutes
        ms += 50;
        if (f % 600 == 5) m.onPacket("Advert", NULL, PATH3, 3, 1, ms, -90, 5);
        if (f == 0 || (int32_t)(ms - next) >= 0) {
          const int wait = m.renderIdle(ms, 1000 + ms / 1000, "12:00", "Mon 1 Jan", false);
          EXPECT_GE(wait, 50);
          EXPECT_LE(wait, 250);
          next = ms + wait;
          shown = m.canvas();
          renders++;
        }
        now = m;
        now.renderIdle(ms, 1000 + ms / 1000, "12:00", "Mon 1 Jan", false);
        if (memcmp(now.canvas().rows, shown.rows, sizeof(shown.rows)) != 0) late += 50; else late = 0;
        worst = std::max(worst, late);
      }
      EXPECT_LE(worst, 200) << "saver " << s << " map " << with_map;
      if (s == MapView::SAVER_TOUR && !with_map) EXPECT_LT(renders, 1200) << "the compass hardly moves";
      m.leaveIdle();
    }
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  MapCanvas::clipHook() = &onClip;
  const int r = RUN_ALL_TESTS();
  if (clipped) fprintf(stderr, "%d texts ran off the screen\n", clipped);
  return r ? r : clipped ? 1 : 0;
}
