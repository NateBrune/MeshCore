#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

// The UI prefs only exist in builds with a display, and the 2.0 defaults with UI_V2
#define DISPLAY_CLASS 1
#define UI_V2 1
#include "../../src/helpers/CompanionNodePrefs.h"
#include "../../src/helpers/ui/companion-new/MapView.h"

// The prefs header doesn't include MapView.h, so it keeps its own count of screensavers
static_assert(UI_SAVER_COUNT == MapView::SAVER_COUNT, "UI_SAVER_COUNT must match MapView::SAVER_COUNT");
static_assert(MapView::PKT_KINDS == 3, "ui_live is clamped to 0..2: all, and the kinds of MapView::PacketKind after PKT_OTHER");

// NodePrefs needs these, but CommonRadioPrefs.cpp wants a board (target.h): the native env doesn't
// build it, and the radio's key/value access is not what these tests are about
bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }

class ReplayStream : public Stream {
  std::string _text;
  size_t _pos = 0;

public:
  explicit ReplayStream(const std::string& text) : _text(text) { }

  int available() override { return (int)(_text.size() - _pos); }
  int read() override { return _pos < _text.size() ? _text[_pos++] : -1; }
  int peek() override { return _pos < _text.size() ? _text[_pos] : -1; }
};

class CaptureStream : public Stream {
  std::string _text;

  size_t emit(const char* text) { return write(reinterpret_cast<const uint8_t*>(text), strlen(text)); }
  size_t emit(long long value) {
    char text[24];
    snprintf(text, sizeof(text), "%lld", value);
    return emit(text);
  }

public:
  size_t write(uint8_t value) override {
    _text.push_back(static_cast<char>(value));
    return 1;
  }
  size_t write(const uint8_t* buffer, size_t size) override {
    _text.append(reinterpret_cast<const char*>(buffer), size);
    return size;
  }

  size_t print(unsigned char value, int = DEC) override { return emit((long long)value); }
  size_t print(int value, int = DEC) override { return emit((long long)value); }
  size_t print(unsigned int value, int = DEC) override { return emit((long long)value); }
  size_t print(long value, int = DEC) override { return emit((long long)value); }
  size_t print(unsigned long value, int = DEC) override { return emit((long long)value); }
  size_t print(long long value, int = DEC) override { return emit(value); }
  size_t print(unsigned long long value, int = DEC) override { return emit((long long)value); }
  size_t print(double value, int digits = 2) override {
    char text[48];
    snprintf(text, sizeof(text), "%.*f", digits, value);
    return emit(text);
  }

  const std::string& text() const { return _text; }
};

static std::string save(NodePrefs& prefs) {
  CaptureStream out;
  EXPECT_TRUE(prefs.saveSerial(out));
  return out.text();
}

static bool load(NodePrefs& prefs, const std::string& text) {
  ReplayStream in(text);
  return prefs.loadSerial(in);
}

TEST(PrefsV2, DefaultsAreInRange) {
  NodePrefs p;
  EXPECT_EQ(0, p.ui_idle);   // UI_V2 default
  EXPECT_EQ(0, p.ui_saver);
  EXPECT_EQ(0, p.ui_miles);
  EXPECT_EQ(0, p.ui_hello);
  EXPECT_EQ(0, p.ui_clock12);
  EXPECT_EQ(0, p.ui_tz_auto);
  EXPECT_EQ(0.0f, p.tz_offset);
}

TEST(PrefsV2, EveryUiPrefRoundTrips) {
  NodePrefs saved;
  saved.ui_idle = 2;
  saved.ui_saver = MapView::SAVER_LIVE_RADAR;   // the last one
  saved.ui_miles = 1;
  saved.ui_hello = 1;
  saved.ui_clock12 = 1;
  saved.ui_tz_auto = 1;
  saved.tz_offset = 5.75f;   // Nepal: a quarter hour must survive
  saved.ui_double_tap = 0;
  saved.ui_triple_tap = 0;

  std::string text = save(saved);
  for (const char* key : { "idle:2", "saver:7", "miles:1", "hello:1", "clock12:1", "tz_auto:1", "tz_offset:5.75",
                           "dbl_tap:0", "tpl_tap:0" }) {
    EXPECT_NE(std::string::npos, text.find(key)) << key << " not in " << text;
  }

  NodePrefs loaded;
  ASSERT_TRUE(load(loaded, text));
  EXPECT_EQ(2, loaded.ui_idle);
  EXPECT_EQ(MapView::SAVER_LIVE_RADAR, loaded.ui_saver);
  EXPECT_EQ(1, loaded.ui_miles);
  EXPECT_EQ(1, loaded.ui_hello);
  EXPECT_EQ(1, loaded.ui_clock12);
  EXPECT_EQ(1, loaded.ui_tz_auto);
  EXPECT_FLOAT_EQ(5.75f, loaded.tz_offset);
  EXPECT_EQ(0, loaded.ui_double_tap);
  EXPECT_EQ(0, loaded.ui_triple_tap);

  // and saving again gives the same file
  EXPECT_EQ(text, save(loaded));
}

TEST(PrefsV2, EverySaverRoundTrips) {
  for (uint8_t s = 0; s < MapView::SAVER_COUNT; s++) {
    NodePrefs saved;
    saved.ui_saver = s;
    NodePrefs loaded;
    ASSERT_TRUE(load(loaded, save(saved)));
    EXPECT_EQ(s, loaded.ui_saver);
  }
}

TEST(PrefsV2, NegativeAndEdgeTimeZonesRoundTrip) {
  for (float tz : { -12.0f, -9.5f, -3.5f, 0.0f, 1.0f, 12.75f, 14.0f }) {
    NodePrefs saved;
    saved.tz_offset = tz;
    NodePrefs loaded;
    loaded.tz_offset = 3;   // so a 0 can't pass by luck
    ASSERT_TRUE(load(loaded, save(saved)));
    EXPECT_FLOAT_EQ(tz, loaded.tz_offset);
  }
}

// A file as the firmware before 2.0 wrote it: a ui section without the new keys
TEST(PrefsV2, OldFileWithoutNewKeysGetsDefaults) {
  const char* old_file =
      "{name:\"Old node\",lat:40.5,lon:-75.25,"
      "radio:{freq:869.525,bw:250,sf:11,cr:5,tx:22},"
      "comp:{auto_max:0,pin:123456,buzz_q:1,tz_offset:-5},"
      "custom:{},"
      "ui:{show_clock:1,auto_off:30,bl_dly:5,bl_keys:1,bl_msgs:0,max_partial:0,off_blank:0,off_keep_msgs:1,nd_name:1,gps_act:0}}";
  NodePrefs p;
  ASSERT_TRUE(load(p, old_file));
  EXPECT_STREQ("Old node", p.node_name);
  EXPECT_EQ(123456u, p.ble_pin);
  EXPECT_EQ(1, p.ui_show_clock);
  EXPECT_EQ(30u, p.ui_auto_off_delay);
  EXPECT_FLOAT_EQ(-5.0f, p.tz_offset);
  // the keys it didn't have keep their defaults
  EXPECT_EQ(0, p.ui_idle);
  EXPECT_EQ(0, p.ui_saver);
  EXPECT_EQ(0, p.ui_miles);
  EXPECT_EQ(0, p.ui_hello);
  EXPECT_EQ(0, p.ui_clock12);
  EXPECT_EQ(0, p.ui_tz_auto);
  EXPECT_EQ(1, p.ui_double_tap);
  EXPECT_EQ(1, p.ui_triple_tap);
}

// A file with no ui section at all (a build without a display wrote it)
TEST(PrefsV2, FileWithoutUiSectionGetsDefaults) {
  NodePrefs p;
  ASSERT_TRUE(load(p, "{name:\"Headless\",comp:{pin:0}}"));
  EXPECT_EQ(0, p.ui_idle);
  EXPECT_EQ(0, p.ui_saver);
  EXPECT_EQ(0, p.ui_clock12);
  EXPECT_EQ(0, p.ui_tz_auto);
  EXPECT_EQ(0.0f, p.tz_offset);
}

// Saver 3 was "live packets" and is "live map" now: an old 3 keeps meaning live activity
TEST(PrefsV2, OldLiveSaverKeepsItsMeaning) {
  NodePrefs p;
  ASSERT_TRUE(load(p, "{ui:{idle:2,saver:3}}"));
  EXPECT_EQ(2, p.ui_idle);
  EXPECT_EQ(MapView::SAVER_LIVE, p.ui_saver);
}

TEST(PrefsV2, BadUiValuesAreReset) {
  NodePrefs p;
  p.ui_miles = 1;   // a good value next to the bad ones stays
  ASSERT_TRUE(load(p, "{ui:{idle:3,saver:8,clock12:2,tz_auto:7}}"));
  EXPECT_EQ(UI_IDLE_DEFAULT, p.ui_idle);
  EXPECT_EQ(0, p.ui_saver);
  EXPECT_EQ(0, p.ui_clock12);
  EXPECT_EQ(0, p.ui_tz_auto);
  EXPECT_EQ(1, p.ui_miles);
}

TEST(PrefsV2, BadUiValuesAreResetWhateverTheOrder) {
  // the values come before the keys that are checked later in structure(), and the wrapping of
  // atoi into a byte (-1 = 255, 264 = 8) is caught too
  NodePrefs p;
  ASSERT_TRUE(load(p, "{ui:{tz_auto:255,clock12:-1,saver:264,idle:200,miles:1}}"));
  EXPECT_EQ(UI_IDLE_DEFAULT, p.ui_idle);
  EXPECT_EQ(0, p.ui_saver);
  EXPECT_EQ(0, p.ui_clock12);
  EXPECT_EQ(0, p.ui_tz_auto);
  EXPECT_EQ(1, p.ui_miles);
}

TEST(PrefsV2, LastGoodValuesLoad) {
  NodePrefs p;
  ASSERT_TRUE(load(p, "{ui:{idle:2,saver:7,clock12:1,tz_auto:1},comp:{tz_offset:14}}"));
  EXPECT_EQ(2, p.ui_idle);
  EXPECT_EQ(7, p.ui_saver);
  EXPECT_EQ(1, p.ui_clock12);
  EXPECT_EQ(1, p.ui_tz_auto);
  EXPECT_FLOAT_EQ(14.0f, p.tz_offset);
}

TEST(PrefsV2, BadTimeZonesAreReset) {
  for (const char* bad : { "14.25", "-12.5", "100", "-1000", "nan", "-nan", "inf", "-inf" }) {
    NodePrefs p;
    std::string file = std::string("{comp:{tz_offset:") + bad + "}}";
    ASSERT_TRUE(load(p, file)) << file;
    EXPECT_EQ(0.0f, p.tz_offset) << bad;
    EXPECT_FALSE(std::isnan(p.tz_offset)) << bad;
  }
}

// The unread LED: on unless turned off, kept, and an odd value from another firmware is "on"
TEST(PrefsV2, UnreadLedDefaultsOnAndRoundTrips) {
  NodePrefs p;
  EXPECT_EQ(1, p.ui_unread_led);

  NodePrefs saved;
  saved.ui_unread_led = 0;
  std::string text = save(saved);
  EXPECT_NE(std::string::npos, text.find("unread_led:0")) << text;
  NodePrefs loaded;
  ASSERT_TRUE(load(loaded, text));
  EXPECT_EQ(0, loaded.ui_unread_led);
  EXPECT_EQ(text, save(loaded));

  saved.ui_unread_led = 1;
  NodePrefs again;
  again.ui_unread_led = 0;
  ASSERT_TRUE(load(again, save(saved)));
  EXPECT_EQ(1, again.ui_unread_led);
}

TEST(PrefsV2, UnreadLedBadValuesAreOn) {
  for (const char* bad : { "2", "255", "-1", "257" }) {
    NodePrefs p;
    p.ui_unread_led = 0;
    std::string file = std::string("{ui:{unread_led:") + bad + ",miles:1}}";
    ASSERT_TRUE(load(p, file)) << file;
    EXPECT_EQ(1, p.ui_unread_led) << bad;
    EXPECT_EQ(1, p.ui_miles) << bad;
  }
}

// A file from before the unread LED (or from the stock UI, which doesn't save it): the default
TEST(PrefsV2, UnreadLedMissingKeepsDefault) {
  NodePrefs p;
  ASSERT_TRUE(load(p, "{ui:{idle:2,saver:1,miles:1}}"));
  EXPECT_EQ(1, p.ui_unread_led);
  EXPECT_EQ(2, p.ui_idle);
}

// What Live shows: all packets unless chosen, kept, and a value this firmware doesn't know is "all"
TEST(PrefsV2, LiveFilterDefaultsToAllAndRoundTrips) {
  NodePrefs p;
  EXPECT_EQ(0, p.ui_live);
  for (uint8_t f : { (uint8_t)MapView::PKT_MESSAGE, (uint8_t)MapView::PKT_ADVERT, (uint8_t)0 }) {
    NodePrefs saved;
    saved.ui_live = f;
    std::string text = save(saved);
    EXPECT_NE(std::string::npos, text.find("live:" + std::to_string(f))) << text;
    NodePrefs loaded;
    loaded.ui_live = 1;
    ASSERT_TRUE(load(loaded, text));
    EXPECT_EQ(f, loaded.ui_live);
    EXPECT_EQ(text, save(loaded));
  }
}

TEST(PrefsV2, LiveFilterBadValuesAreAll) {
  for (const char* bad : { "3", "255", "-1", "259" }) {
    NodePrefs p;
    p.ui_live = 1;
    std::string file = std::string("{ui:{live:") + bad + ",miles:1}}";
    ASSERT_TRUE(load(p, file)) << file;
    EXPECT_EQ(0, p.ui_live) << bad;
    EXPECT_EQ(1, p.ui_miles) << bad;
  }
  NodePrefs old;   // a file from before it
  ASSERT_TRUE(load(old, "{ui:{idle:2,saver:3}}"));
  EXPECT_EQ(0, old.ui_live);
  EXPECT_EQ(3, old.ui_saver);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
