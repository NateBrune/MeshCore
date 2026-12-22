#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "../../src/helpers/ui/companion-new/UITaskLogic.h"

// The stock UI's prefs (a display, no UI_V2): they must still load a file the 2.0 UI wrote
#define DISPLAY_CLASS 1
#include "../../src/helpers/CompanionNodePrefs.h"

bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }

using ui2::UnreadBlink;
using ui2::LowBattery;
using ui2::GroupNav;

// ---------------------------------------------------------------- the unread LED

// Runs the blink from 'from' to 'to' every 'step' ms, with 'want' all along. Returns the times it
// turned on and off
struct Edges { std::vector<uint32_t> on, off; };
static Edges run(UnreadBlink& b, uint32_t from, uint32_t to, uint32_t step, bool want = true) {
  Edges e;
  for (uint32_t ms = from; ms != to; ms += step) {
    const int r = b.tick(ms, want);
    if (r == UnreadBlink::ON) e.on.push_back(ms);
    if (r == UnreadBlink::OFF) e.off.push_back(ms);
  }
  return e;
}

TEST(UnreadBlink, DarkWhenNotWanted) {
  UnreadBlink b;
  Edges e = run(b, 0, 20000, 1, false);
  EXPECT_TRUE(e.on.empty());
  EXPECT_TRUE(e.off.empty());
  EXPECT_FALSE(b.lit);
}

TEST(UnreadBlink, ShortFlashEveryFewSeconds) {
  UnreadBlink b;
  Edges e = run(b, 100, 100 + 12500, 1);
  ASSERT_EQ(3u, e.on.size());
  ASSERT_EQ(3u, e.off.size());
  EXPECT_EQ(100u + UnreadBlink::FIRST_MS, e.on[0]);   // soon after the screen went dark
  for (size_t i = 0; i < e.on.size(); i++) {
    EXPECT_EQ((uint32_t)UnreadBlink::ON_MS, e.off[i] - e.on[i]);
    if (i) EXPECT_EQ((uint32_t)UnreadBlink::EVERY_MS, e.on[i] - e.on[i - 1]);
  }
}

TEST(UnreadBlink, LowDutyCycle) {
  UnreadBlink b;
  Edges e = run(b, 0, 600000, 5);   // ten minutes, a loop every 5 ms
  uint32_t lit = 0;
  for (size_t i = 0; i < e.off.size(); i++) lit += e.off[i] - e.on[i];
  EXPECT_GE(e.on.size(), 140u);
  EXPECT_LE(e.on.size(), 151u);
  EXPECT_LT(lit, 600000u / 50);   // under 2 % of the time
}

TEST(UnreadBlink, OffAtOnceWhenNoLongerWanted) {
  UnreadBlink b;
  run(b, 0, UnreadBlink::FIRST_MS + 10, 1);   // in the middle of the first flash
  ASSERT_TRUE(b.lit);
  EXPECT_EQ(UnreadBlink::OFF, b.tick(UnreadBlink::FIRST_MS + 11, false));
  EXPECT_FALSE(b.lit);
  EXPECT_EQ(UnreadBlink::NOTHING, b.tick(UnreadBlink::FIRST_MS + 12, false));   // only once
}

TEST(UnreadBlink, StartsOverWhenWantedAgain) {
  UnreadBlink b;
  run(b, 0, 3000, 1);
  run(b, 3000, 9000, 1, false);   // the screen was on for a while
  Edges e = run(b, 9000, 11000, 1);
  ASSERT_EQ(1u, e.on.size());
  EXPECT_EQ(9000u + UnreadBlink::FIRST_MS, e.on[0]);
}

TEST(UnreadBlink, SlowLoopStillTurnsOff) {
  UnreadBlink b;
  Edges e = run(b, 0, 30000, 700);   // the loop slept a lot
  ASSERT_FALSE(e.on.empty());
  ASSERT_GE(e.off.size(), e.on.size() - 1);
  for (size_t i = 0; i < e.off.size(); i++) {
    EXPECT_EQ(700u, e.off[i] - e.on[i]);   // at the next loop after ON_MS
    if (i + 1 < e.on.size()) EXPECT_GE(e.on[i + 1] - e.off[i], (uint32_t)(UnreadBlink::EVERY_MS - UnreadBlink::ON_MS));
  }
}

TEST(UnreadBlink, AcrossMillisWrap) {
  UnreadBlink b;
  const uint32_t start = 0xFFFFFFFFu - 6000;
  Edges e = run(b, start, start + 14000, 1);   // wraps
  ASSERT_EQ(4u, e.on.size());
  for (size_t i = 0; i < e.on.size(); i++) {
    EXPECT_EQ((uint32_t)UnreadBlink::ON_MS, e.off[i] - e.on[i]);
    if (i) EXPECT_EQ((uint32_t)UnreadBlink::EVERY_MS, e.on[i] - e.on[i - 1]);
  }
}

// ---------------------------------------------------------------- the low battery warning

TEST(LowBattery, NotFromTheFirstReadingsAtBoot) {
  LowBattery w;
  EXPECT_EQ(0, w.update(1, 2, -1, false));   // the single reading at boot
  EXPECT_EQ(0, w.update(2, 2, 2, false));    // and one average next to it
  EXPECT_EQ(0, w.update(0, -1, -1, false));  // nothing read
}

TEST(LowBattery, OnceAt15AndOnceAt5) {
  LowBattery w;
  EXPECT_EQ(0, w.update(10, 50, 51, false));
  EXPECT_EQ(0, w.update(10, 16, 17, false));
  EXPECT_EQ(LowBattery::WARN, w.update(10, 15, 15, false));
  for (float p = 15; p > 5.5f; p -= 0.5f) EXPECT_EQ(0, w.update(10, p, p + 0.5f, false)) << p;
  EXPECT_EQ(LowBattery::CRITICAL, w.update(10, 5, 5, false));
  for (float p = 5; p >= 0; p -= 0.5f) EXPECT_EQ(0, w.update(10, p, p, false)) << p;
}

TEST(LowBattery, BootingNearlyEmptyWarnsOnceCritical) {
  LowBattery w;
  EXPECT_EQ(LowBattery::CRITICAL, w.update(3, 3, 3.5f, false));
  EXPECT_EQ(0, w.update(4, 4, 3, false));
  EXPECT_EQ(0, w.update(5, 12, 4, false));   // a high reading isn't a charge: no 15 % after the 5 %
}

TEST(LowBattery, OneLowSampleIsNotEnough) {
  LowBattery w;
  EXPECT_EQ(0, w.update(10, 14, 16, false));   // the radio sent as it was read
  EXPECT_EQ(0, w.update(10, 16, 14, false));
  EXPECT_EQ(LowBattery::WARN, w.update(10, 14, 14.5f, false));
}

TEST(LowBattery, NotWhilePluggedIn) {
  LowBattery w;
  EXPECT_EQ(0, w.update(10, 3, 3, true));
  EXPECT_EQ(0, w.update(10, 14, 14, true));
  EXPECT_EQ(LowBattery::CRITICAL, w.update(10, 4, 4, false));   // unplugged
}

TEST(LowBattery, AgainOnlyAfterACharge) {
  LowBattery w;
  EXPECT_EQ(LowBattery::WARN, w.update(10, 15, 15, false));
  EXPECT_EQ(0, w.update(10, 25, 24, true));     // the charger makes it read higher: not a charge yet
  EXPECT_EQ(0, w.update(10, 14, 14, false));
  EXPECT_EQ(0, w.update(10, 19, 19, false));    // noise above 15: still not
  EXPECT_EQ(0, w.update(10, 15, 15, false));
  EXPECT_EQ(0, w.update(10, 40, 40, false));    // charged, and on battery
  EXPECT_EQ(LowBattery::WARN, w.update(10, 15, 15, false));
  EXPECT_EQ(LowBattery::CRITICAL, w.update(10, 5, 5, false));
  EXPECT_EQ(0, w.update(10, 9, 9, false));      // back up a little: 5 % stays done
  EXPECT_EQ(0, w.update(10, 5, 5, false));
  EXPECT_EQ(0, w.update(10, 11, 11, false));    // above 5 + 5: the 5 % again, not the 15 %
  EXPECT_EQ(LowBattery::CRITICAL, w.update(10, 5, 5, false));
}

// ---------------------------------------------------------------- menus of groups

TEST(GroupNav, NextGoesRoundWithBack) {
  GroupNav n;
  for (int i = 1; i <= 3; i++) { n.next(3); EXPECT_EQ(i, n.sel); }
  EXPECT_TRUE(n.onBack(3));
  n.next(3);
  EXPECT_EQ(0, n.sel);
  EXPECT_FALSE(n.onBack(3));
}

TEST(GroupNav, BackUpLandsOnTheGroup) {
  static const uint8_t top[] = { 7, 8, 9, 2 };   // the groups' entries, and one plain entry
  GroupNav n;
  n.next(4); n.next(4);
  n.enter(2);   // the third group
  EXPECT_EQ(2, n.group);
  EXPECT_EQ(0, n.sel);
  n.next(5);
  n.up(top, 4, 9);
  EXPECT_EQ(-1, n.group);
  EXPECT_EQ(2, n.sel);
  n.reset();
  EXPECT_EQ(-1, n.group);
  EXPECT_EQ(0, n.sel);
}

static constexpr uint8_t good[] = { 0, 3, 9 };
static constexpr uint8_t bad[] = { 0, 10, 3 };
static_assert(ui2::entriesBelow(good, 10), "all below 10");
static_assert(!ui2::entriesBelow(bad, 10), "10 is not below 10");
static_assert(ui2::entriesBelow(good, 10, 3), "past the end: nothing left to check");

TEST(EntriesBelow, AtRunTimeToo) {
  EXPECT_TRUE(ui2::entriesBelow(good, 10));
  EXPECT_FALSE(ui2::entriesBelow(bad, 10));
  EXPECT_FALSE(ui2::entriesBelow(good, 9));
}

// ---------------------------------------------------------------- the stock UI and the 2.0 file

class ReplayStream : public Stream {
  std::string _text;
  size_t _pos = 0;

public:
  explicit ReplayStream(const std::string& text) : _text(text) { }
  int available() override { return (int)(_text.size() - _pos); }
  int read() override { return _pos < _text.size() ? _text[_pos++] : -1; }
  int peek() override { return _pos < _text.size() ? _text[_pos] : -1; }
};

TEST(StockPrefs, LoadAFileWithTheUnreadLed) {
  NodePrefs p;
  ReplayStream in("{name:\"Two\",ui:{idle:2,unread_led:0,miles:1},comp:{tz_offset:2}}");
  ASSERT_TRUE(p.loadSerial(in));
  EXPECT_STREQ("Two", p.node_name);
  EXPECT_EQ(2, p.ui_idle);
  EXPECT_EQ(1, p.ui_miles);   // the key after it still loads
  EXPECT_FLOAT_EQ(2.0f, p.tz_offset);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
