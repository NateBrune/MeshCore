#pragma once

// Decisions of the 2.0 UI (UITask.cpp) kept apart from the Arduino code, so the native tests can
// check them (test/test_uitask_logic). No Arduino headers here.

#include <stddef.h>
#include <stdint.h>

namespace ui2 {

// The unread LED: a short flash every few seconds while there are unread messages and the screen is
// off. tick() says what to do with the LED; it only asks for a change at the edges of a flash
struct UnreadBlink {
  enum { ON_MS = 40, EVERY_MS = 4000, FIRST_MS = 1000 };
  enum { NOTHING = -1, OFF = 0, ON = 1 };
  bool lit = false;
  bool armed = false;      // counting towards the next flash
  uint32_t next_at = 0;    // when the LED changes next

  int tick(uint32_t ms, bool want) {
    if (!want) {
      armed = false;
      if (lit) { lit = false; return OFF; }
      return NOTHING;
    }
    if (!armed) { armed = true; lit = false; next_at = ms + FIRST_MS; }   // soon after the screen went dark
    if ((int32_t)(ms - next_at) < 0) return NOTHING;
    if (lit) { lit = false; next_at = ms + EVERY_MS - ON_MS; return OFF; }
    lit = true;
    next_at = ms + ON_MS;
    return ON;
  }
};

// The low battery warning: once at 15 % and once at 5 %, on battery. Not again until the battery was
// seen above the level again (by REARM), on battery: the charger makes it read higher than it is.
// It only trusts two averaged samples in a row (ui2::Battery: the first sample is a single reading
// at boot), and the higher of the two, so a dip as the radio sends doesn't count
struct LowBattery {
  enum { WARN = 15, CRITICAL = 5, REARM = 5, MIN_SAMPLES = 3 };
  bool warned = false, warned_critical = false;

  // samples: how many the battery model has; newest, before: the percent of the last two.
  // Returns the level to warn about (WARN or CRITICAL), or 0
  int update(int samples, float newest, float before, bool external) {
    if (samples < MIN_SAMPLES || newest < 0 || before < 0) return 0;
    const float pct = newest > before ? newest : before;
    if (external) return 0;
    if (pct > WARN + REARM) warned = false;
    if (pct > CRITICAL + REARM) warned_critical = false;
    if (pct <= CRITICAL && !warned_critical) { warned_critical = warned = true; return CRITICAL; }
    if (pct <= WARN && !warned) { warned = true; return WARN; }
    return 0;
  }
};

// A menu made of groups (Tools, Settings): the top lists the groups, each group its entries; the last
// row of every list is "Back". Back from a group goes up to the top, on the row of that group
struct GroupNav {
  int group = -1;   // -1: the top
  int sel = 0;

  void reset() { group = -1; sel = 0; }
  void next(int n) { sel = (sel + 1) % (n + 1); }   // n: entries in the list, without Back
  bool onBack(int n) const { return sel >= n; }
  void enter(int g) { group = g; sel = 0; }
  // top: the entries of the top, id: the entry of the group we are in
  void up(const uint8_t* top, int top_n, uint8_t id) {
    for (int i = 0; i < top_n; i++) if (top[i] == id) sel = i;
    group = -1;
  }
};

// For static_assert: every entry of a menu list is below 'limit' (the size of the array it indexes)
template <size_t N>
constexpr bool entriesBelow(const uint8_t (&list)[N], int limit, size_t i = 0) {
  return i >= N || (list[i] < limit && entriesBelow(list, limit, i + 1));
}

}
