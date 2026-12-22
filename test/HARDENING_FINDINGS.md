# Hardening findings: Companion 2.0 UI

These bugs were found by the hardening tests in `test/test_map_view/test_map_view.cpp` (suite `Hardening`) and
`test/test_ui2/test_ui2.cpp` (suites `Ui2Hardening` and `Ui2Time`). Each one has a test that is turned off with the
`DISABLED_` prefix, so the suite stays green. To see them fail, run the test binary with
`--gtest_also_run_disabled_tests`. Line numbers refer to commit e935ea97.

The 12-hour clock on SAVER_CLOCK ("2:05pm" drawn as "2:" and "5p", MapView.h:1675) was already known and is left out.

| # | Test | Where | Severity |
|---|------|-------|----------|
| 1 | `Hardening.DISABLED_ShowSurvivesNodesGoingAwayDuringTheFarthestNode` | MapView.h:1703 | Medium: out-of-bounds read |
| 2 | `Hardening.DISABLED_FarNodesFitOnEveryView` | MapView.h:1497-1499, 1485-1486 | Low: text off the screen |
| 3 | `Hardening.DISABLED_LiveResetAfter25DaysIgnoresOldPackets` | MapView.h:2502-2513, 2460 | Low |
| 4 | `Hardening.DISABLED_DistancesStayBelowHalfTheEarth` | MapView.h:191-195 | Low |
| 5 | `Ui2Hardening.DISABLED_VectorToAcrossTheDateLine` | Ui2.h:632-637 | Low (wrong distance and direction) |
| 6 | `Ui2Hardening.DISABLED_ChargeLengthAfterTheRtcIsSet` | RfTools.h:463, 472 | Low |
| 7 | `Ui2Hardening.DISABLED_BatteryGraphLabelsFit` | RfTools.h:580-581 | Low: text off the screen in normal use |
| 8 | `Ui2Hardening.DISABLED_NamesAtTheLeftEdgeStayWhole` | MapCanvas.h:147-150, Ui2.h:581, Ui2.h:680 | Cosmetic |
| 9 | `Ui2Time.DISABLED_ZoneOfMoscowAndMinsk` | Ui2.h:523-528 | Low (clock an hour off in winter) |

---

## 1. The "farthest node" scene reads `nodes[-1]` when the nodes go away

**Test:** `Hardening.DISABLED_ShowSurvivesNodesGoingAwayDuringTheFarthestNode` (test_map_view.cpp:1567)

**What happens:** UBSan stops the test:
```
MapView.h:1703:44: runtime error: index -1 out of bounds for type 'Node [96]'
```

**Cause:** `canShow(S_FAR)` only checks `num_nodes > 0` when the scene **starts**. `drawScene()` then reads
`nodes[num_nodes - 1]` on every frame (MapView.h:1703). If the contacts change while the scene is up and no node with
a position is left (`clearNodes()` with nothing added after it), `num_nodes` is 0 and the scene reads `nodes[-1]`. That
is the bytes in front of the array, inside the object, so ASan doesn't see it, but the name it prints comes from
other data. The test empties the nodes on every other frame of the show (SAVER_SHOW, with a position and a clock).

**Suggested fix:** Copy the node when the scene starts, the way `S_NODE` uses `tour_node`. Or end the scene when
there are no nodes: `if (num_nodes == 0) { scene_ms = 0; break; }` at the top of `case S_FAR`.

## 2. Distances of 1000 km and more run off the screen (radar details and the farthest-node fact)

**Test:** `Hardening.DISABLED_FarNodesFitOnEveryView` (test_map_view.cpp:1548). Node cases 4 and 6 of `placeNodes()`:
the far side of the world, the poles, the date line, one node 1000 km north, and nodes anywhere on earth.

**What happens:** 4300 texts are drawn off the screen, for example:
```
off the screen: "km" at x=124 y=37        (from 1000 km)
off the screen: "10000" at x=70 y=37      (from 10000 km: the number itself)
off the screen: "km" at x=137 y=37
off the screen: "21927" at x=45 y=30      (the show's farthest node)
off the screen: "km" at x=138 y=30
```

**Cause:**
- `drawDetails()` (MapView.h:1497-1499) puts the distance at x=70 in `font_num`, with the unit after it. That leaves
  room for only three digits and "km". This affects SAVER_RADAR, the radar scene of the show, and SAVER_TOUR.
- `drawFact()` for `S_FAR` (MapView.h:1485-1486) puts the number at x=45 in `font_big`, with the unit after it in
  `font_title`.

A contact whose last position is from a trip, or a node heard from far away through the mesh, triggers this.

**Suggested fix:** Use `shortDistance()` (for example "1.2k" or "12k") in these two places, or check the width and
fall back to the short form, or drop the unit when the number is wider than the space.

## 3. Live: after about 25 days without packets, old packets come back as news

**Test:** `Hardening.DISABLED_LiveResetAfter25DaysIgnoresOldPackets` (test_map_view.cpp:1532)

**What happens:** A packet arrives at ms=1000, and `liveReset(1000 + 25 days)` runs when the idle screen starts.
`livePending()` then returns `true` ("25 days later", and again "40 days later"). The Live screensaver would play that
old packet as if it had just arrived.

**Cause:** `liveReset()` only sets `live_last = ms` (MapView.h:2502-2506). `livePending()` (MapView.h:2511) and
`pickTrip()` (MapView.h:2460) test `(int32_t)(trip.start - live_last) > 0`. Once the gap is more than 2^31 ms
(24.86 days), the signed difference wraps and the old trip looks newer than the reset. This happens with any
millis() value; it doesn't need the 49-day wrap.

**Suggested fix:** On `liveReset()`, mark the trips that are already stored as seen. For example, keep a count of
trips (or `packets`) at the time of the reset and only treat trips added after it as pending. Another option is to
skip trips whose `ms - start` is greater than a few minutes.

## 4. Distances to far nodes are up to 10% longer than half the earth

**Test:** `Hardening.DISABLED_DistancesStayBelowHalfTheEarth` (test_map_view.cpp:1556)

**What happens:** From 40 N, 75 W, the antipode (40 S, 105 E) comes out at `dist = 21927498` m. No distance on earth can
be more than about 20015 km.

**Cause:** `vectorTo()` (MapView.h:191-195) uses a flat (equirectangular) projection at the middle latitude. That is
accurate nearby but wrong across continents. The radar and the details show this distance, and node sorting uses it.

**Suggested fix:** Use the haversine formula when the two points are more than about 50 km apart, and keep the flat
form for short distances, where speed matters. At the least, clamp the result to 20015 km.

## 5. ui2::vectorTo() goes the long way round across the date line

**Test:** `Ui2Hardening.DISABLED_VectorToAcrossTheDateLine` (test_ui2.cpp:1549)

**What happens:** From (0, 179.99) to (0, -179.99) the result is `km = 40073` and `deg = -90` (west). The right answer
is about 2.2 km to the east. The same happens in the other direction.

**Cause:** `dx = (lon - h.lon) * ...` (Ui2.h:634) doesn't wrap the longitude difference. `MapView::vectorTo()` does wrap
it with `wrapLon()`. `ui2::vectorTo()` is used for positions in messages (`whereLine`), the marked spot
(UITask.cpp:1407, RfTools.h:1082), and the closest favourite (UITask.cpp:1551, 2223).

**Suggested fix:** `float dl = lon - h.lon; if (dl > 180) dl -= 360; else if (dl < -180) dl += 360;` and then use `dl`.

## 6. The length of a charge jumps by years when the RTC gets set

**Test:** `Ui2Hardening.DISABLED_ChargeLengthAfterTheRtcIsSet` (test_ui2.cpp:1564)

**What happens:** The device charges on USB for an hour. It starts with no time (secs counting from 0), and halfway
through the RTC is set to 1700000000. Afterwards `charges[0].minutes` is 21810, when it should be about 60. The Charges
page then shows a rate of about "+0%/h" and an age in the tens of thousands of days.

**Cause:** A charge's start and length are counted in RTC seconds: `c->start = now_secs` (RfTools.h:463) and
`c->minutes = (uint16_t)((now_secs - c->start) / 60)` (RfTools.h:472). UITask passes `rtc_clock.getCurrentTime()`
(UITask.cpp:1560), which jumps when the app or GPS sets the time. The `uint16_t` cast then truncates the difference.

**Suggested fix:** Measure a charge's length in millis (add `uint32_t start_ms`) and keep `start` in RTC seconds only
to show when it happened. Or detect a jump (the RTC moving more than a minute differently from millis between two
ticks) and shift `start` by the same amount.

## 7. The mV change beside the half-hour battery graph runs off the screen

**Test:** `Ui2Hardening.DISABLED_BatteryGraphLabelsFit` (test_ui2.cpp:1580)

**What happens:** After an hour of ordinary drain (36 mV), page 1 ("Last 30 min") draws:
```
off the screen: "-19mV" at x=99 y=35
off the screen: "+189mV" at x=99 y=35     (while charging)
```

**Cause:** RfTools.h:580-581 draws `"%+dmV"` at x=99 in `font_small`. Only about 28 pixels are left, which isn't enough
for a sign, two or three digits and "mV". This happens in normal use, not only at the edges.

**Suggested fix:** Draw it with `textRight(font_small, 127, ...)`, drop the "mV" unit (the volts above and below
already give the scale), or start the graph's labels further left when they need the room.

## 8. Names at the left edge lose their first column

**Test:** `Ui2Hardening.DISABLED_NamesAtTheLeftEdgeStayWhole` (test_ui2.cpp:1596)

**What happens:**
```
off the screen: "🌲tom" at x=0 y=8       (conversation header, contact named with an emoji first)
off the screen: "yellow-1" at x=0 y=8    (home screen, node name)
```

**Cause:**
- `MapCanvas::leftPad()` (MapCanvas.h:147-150) only checks the first byte. When that byte has no glyph (UTF-8 such as
  an emoji, which is common in MeshCore names), it returns 0. The first glyph that is actually drawn ('t' in
  `font_bold`, x offset -1) then reaches past x=0. `header()` (Ui2.h:581) depends on `leftPad()`. MapView cleans its
  names to ASCII, so this affects the Ui2 screens, which draw contact names as they are.
- `drawHome()` draws the node name at x=0 without any `leftPad()` (Ui2.h:680). Names that start with 'j' or 'y'
  (x offset -1 in `font_small`) lose a column.

**Suggested fix:** In `leftPad()`, skip bytes that have no glyph and use the first glyph that does. In `drawHome()`,
draw at `MapCanvas::leftPad(font_small, name)`.

## 9. Moscow and Minsk get UTC+2 in winter

**Test:** `Ui2Time.DISABLED_ZoneOfMoscowAndMinsk` (test_ui2.cpp:1611)

**What happens:** `autoZone(55.75, 37.62, winter) = 2` for Moscow, and the same for Minsk. Both are UTC+3 all year,
without summer time. In summer the result happens to be right (3).

**Cause:** The box for Europe (Ui2.h:523-528) runs to 40 E and has an exception only for Turkey. Western Russia and
Belarus fall into the "z = 2 with EU summer time" case. Unlike the longitude rule outside the box, this box is meant to
list Europe's exceptions, so these are missing entries rather than the "close enough" approximation.

**Suggested fix:** Add rough boxes for western Russia and Belarus before the `z = 2` case. Both are UTC+3 without
summer time:
```cpp
const bool russia = lon > 28.2f && lat > 52.4f && !(lat > 60.4f && lon < 31.6f);   // not eastern Finland
const bool belarus = lat > 51.3f && lat < 56.2f && lon > 23.2f && lon < 32.8f && (lat < 53.9f || lon > 26.8f)
                     && !(lat > 55.7f && lon < 28.2f);                                // not Lithuania, Latvia
if (russia || belarus) { z = 3; eu = false; }
```
These boxes were checked against Moscow, St Petersburg, Smolensk, Minsk, Brest, Grodno, Vitebsk and Gomel (+3), and
against Helsinki, Joensuu, Tallinn, Narva, Riga, Daugavpils, Vilnius, Kyiv, Lviv and Kharkiv (+2, so these must stay
out). Kaliningrad (+2, no summer time) and the border strips stay approximate.

---

## Notes (not bugs in the firmware)

- **The clip check can't tell `ticker()` from a mistake.** `MapView::ticker()` (MapView.h:1279-1287) scrolls a long
  node name and clips it on purpose by passing `x0`/`x1` to `MapCanvas::text()`. When `x0` is 0 and `x1` is 128, those
  are the same as the defaults, so `MAPCANVAS_CLIP_CHECK` reports "off the screen". Any node name wider than the
  screen in bold (about 22 or more characters, such as "WWWWWWWWWWWWWWWWWWWWWWWWWWW") triggers it on the map page.
  `Hardening.OddNamesAreCleanedAndFitEverywhere` lets this one case through with its own clip hook. A cleaner fix
  is an explicit "clipped on purpose" argument to `MapCanvas::text()`.
- The existing `MemFile::read()` helper in test_ui2.cpp called `memcpy(p, NULL, 0)` on an empty file, which UBSan
  reports. It now copies only when there is something to copy.
- These inputs drew off the screen but aren't realistic, so they were left out of the tests: long `Ring` items, which
  are always our own short words, and a long `HomeInfo::date`, which UITask always builds as "Wed 31 Dec".
