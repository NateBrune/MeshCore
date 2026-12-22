#include <gtest/gtest.h>
#include <algorithm>
#include <vector>

#define MAPCANVAS_CLIP_CHECK 1   // text that runs off the screen fails the tests
#include "../../src/helpers/ui/companion-new/Ui2.h"
#include "../../src/helpers/ui/companion-new/RfTools.h"

using namespace ui2;

static const uint8_t MAYA[6] = { 1, 2, 3, 4, 5, 6 };
static const uint8_t SAM[6] = { 9, 9, 9, 9, 9, 9 };
static const uint8_t PUBLIC_CH[1] = { 0 };
static const uint8_t HIKE_CH[1] = { 3 };

static int pixels(const MapCanvas& c, int x0 = 0, int y0 = 0, int x1 = MapCanvas::W, int y1 = MapCanvas::H) {
  int n = 0;
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) n += c.get(x, y);
  return n;
}

TEST(Ui2Inbox, NewestFirstAndUnread) {
  Inbox in;
  in.add(false, SAM, "Sam", "OMW", 100, 0xFF, RECEIVED);
  in.add(false, MAYA, "Maya", "Where are you?", 200, 2, RECEIVED);
  EXPECT_EQ(in.count(), 2);
  EXPECT_STREQ(in.at(0).name, "Maya");
  EXPECT_STREQ(in.at(1).name, "Sam");
  EXPECT_EQ(in.unread(), 2);
  in.readChat(in.at(0));
  EXPECT_EQ(in.unread(), 1);
  in.readAll();
  EXPECT_EQ(in.unread(), 0);
}

TEST(Ui2Inbox, SentMessagesAreRead) {
  Inbox in;
  in.add(false, MAYA, "Maya", "OK", 200, 0xFF, SENDING);
  EXPECT_EQ(in.unread(), 0);
  EXPECT_TRUE(in.at(0).mine());
}

TEST(Ui2Inbox, KeepsTheNewestWhenFull) {
  Inbox in;
  char t[8];
  for (int i = 0; i < UI2_INBOX_SIZE + 5; i++) {
    snprintf(t, sizeof(t), "%d", i);
    in.add(false, MAYA, "Maya", t, i, 0, RECEIVED);
  }
  EXPECT_EQ(in.count(), UI2_INBOX_SIZE);
  EXPECT_EQ(atoi(in.at(0).text), UI2_INBOX_SIZE + 4);
  EXPECT_EQ(atoi(in.at(UI2_INBOX_SIZE - 1).text), 5);
}

TEST(Ui2Inbox, ConversationsByContactAndChannel) {
  Inbox in;
  in.add(false, SAM, "Sam", "a", 1, 0, RECEIVED);
  in.add(true, PUBLIC_CH, "Public", "b", 2, 0, RECEIVED);
  in.add(false, MAYA, "Maya", "c", 3, 0, RECEIVED);
  in.add(true, HIKE_CH, "hike", "d", 4, 0, RECEIVED);
  in.add(false, SAM, "Sam", "e", 5, 0, RECEIVED);
  in.add(true, PUBLIC_CH, "Public", "f", 6, 0, RECEIVED);
  int idx[UI2_INBOX_SIZE];
  int n = in.chats(idx, UI2_INBOX_SIZE);
  ASSERT_EQ(n, 4);
  EXPECT_STREQ(in.at(idx[0]).text, "f");
  EXPECT_STREQ(in.at(idx[1]).text, "e");
  EXPECT_STREQ(in.at(idx[2]).text, "d");
  EXPECT_STREQ(in.at(idx[3]).text, "c");
  // the messages of one conversation, newest first
  const Msg sam = in.at(idx[1]);
  EXPECT_STREQ(in.at(in.inChat(sam, 0)).text, "e");
  EXPECT_STREQ(in.at(in.inChat(sam, 1)).text, "a");
  EXPECT_EQ(in.inChat(sam, 2), -1);
  EXPECT_EQ(in.chatUnread(sam), 2);
}

TEST(Ui2Inbox, AckDeliversAndTimeoutGivesUp) {
  Inbox in;
  Msg& a = in.add(false, MAYA, "Maya", "one", 1, 0xFF, SENDING);
  a.ack = 0x1234; a.ack_until = 5000;
  Msg& b = in.add(false, MAYA, "Maya", "two", 2, 0xFF, SENDING);
  b.ack = 0x5678; b.ack_until = 9000;
  EXPECT_EQ(in.findAck(0), nullptr);
  EXPECT_EQ(in.findAck(0x9999), nullptr);
  Msg* m = in.findAck(0x5678);
  ASSERT_NE(m, nullptr);
  EXPECT_STREQ(m->text, "two");
  m->status = DELIVERED;
  EXPECT_EQ(in.findAck(0x5678), nullptr);   // only once
  EXPECT_FALSE(in.expire(4999));
  EXPECT_TRUE(in.expire(5000));
  EXPECT_EQ(in.at(1).status, NO_ACK);
  EXPECT_EQ(in.at(0).status, DELIVERED);
  EXPECT_FALSE(in.expire(100000));
}

TEST(Ui2Inbox, LongNamesAndTextsAreCut) {
  Inbox in;
  std::string name(60, 'n'), text(300, 't');
  in.add(false, MAYA, name.c_str(), text.c_str(), 1, 0, RECEIVED);
  EXPECT_EQ(strlen(in.at(0).name), sizeof(in.at(0).name) - 1);
  EXPECT_EQ(strlen(in.at(0).text), (size_t)UI2_TEXT_LEN - 1);
}

TEST(Ui2Sos, CountdownThenRepeats) {
  Sos s;
  EXPECT_FALSE(s.due(0));
  s.start(1000);
  EXPECT_EQ(s.state, Sos::COUNTDOWN);
  EXPECT_EQ(s.secondsLeft(1000), 5);
  EXPECT_EQ(s.secondsLeft(5500), 1);
  EXPECT_FALSE(s.due(5999));
  EXPECT_TRUE(s.due(6000));
  EXPECT_EQ(s.state, Sos::ON);
  EXPECT_EQ(s.sent, 1);
  EXPECT_FALSE(s.due(6001));
  EXPECT_EQ(s.secondsToNext(6000), 120);
  EXPECT_TRUE(s.due(6000 + Sos::REPEAT_MILLIS));
  EXPECT_EQ(s.sent, 2);
  s.stop();
  EXPECT_FALSE(s.due(1000000));
}

TEST(Ui2Sos, CancelledCountdownSendsNothing) {
  Sos s;
  s.start(0);
  s.stop();
  EXPECT_FALSE(s.due(10000));
  EXPECT_EQ(s.sent, 0);
}

TEST(Ui2Sos, MillisWrapAround) {
  Sos s;
  s.start(0xFFFFF000u);
  EXPECT_FALSE(s.due(0xFFFFFFFFu));
  EXPECT_TRUE(s.due(0x00000400u));   // 5 s later, past the wrap
  EXPECT_FALSE(s.due(0x00000500u));
}

TEST(Ui2Ring, CyclesThroughItems) {
  Ring r;
  r.clear("Home");
  r.add("Inbox", 10);
  r.add("SOS", 11);
  r.add("Advert", 12);
  EXPECT_EQ(r.chosen(), 10);
  r.next();
  EXPECT_EQ(r.chosen(), 11);
  r.next(); r.next();
  EXPECT_EQ(r.chosen(), 10);
  for (int i = 0; i < 10; i++) r.add("x", 1);
  EXPECT_EQ(r.n, Ring::MAX);
}

TEST(Ui2Text, WrapsAtSpacesAndMarksTheRest) {
  char lines[4][40];
  int n = wrap(font_small, "Are you at the trailhead yet? We are by the big map board", 100, lines, 4);
  EXPECT_GE(n, 3);
  for (int i = 0; i < n; i++) {
    EXPECT_LE(MapCanvas::textWidth(font_small, lines[i]), 100);
    EXPECT_NE(lines[i][0], ' ');
  }
  n = wrap(font_small, "Are you at the trailhead yet? We are by the big map board", 100, lines, 1);
  EXPECT_EQ(n, 1);
  EXPECT_NE(strstr(lines[0], ".."), nullptr);
  // one long word is broken
  n = wrap(font_small, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 60, lines, 4);
  EXPECT_GE(n, 2);
  EXPECT_EQ(wrap(font_small, "", 60, lines, 4), 0);
  EXPECT_EQ(wrap(font_small, "   ", 60, lines, 4), 0);
}

TEST(Ui2Text, FitAndFormat) {
  char s[40] = "A very long contact name indeed";
  fitText(font_bold, s, 40);
  EXPECT_LE(MapCanvas::textWidth(font_bold, s), 40);
  EXPECT_NE(strstr(s, ".."), nullptr);
  char d[16];
  distance(d, sizeof(d), 0.05f, false); EXPECT_STREQ(d, "50m");
  distance(d, sizeof(d), 1.25f, false); EXPECT_STREQ(d, "1.2km");
  distance(d, sizeof(d), 0.97f, true); EXPECT_STREQ(d, "0.6mi");
  distance(d, sizeof(d), 0.1f, true); EXPECT_STREQ(d, "328ft");
  distance(d, sizeof(d), 30, false); EXPECT_STREQ(d, "30km");
  age(d, sizeof(d), 30); EXPECT_STREQ(d, "now");
  age(d, sizeof(d), 600); EXPECT_STREQ(d, "10m");
  age(d, sizeof(d), 7200); EXPECT_STREQ(d, "2h");
  EXPECT_STREQ(compassPoint(0), "N");
  EXPECT_STREQ(compassPoint(44), "NE");
  EXPECT_STREQ(compassPoint(-90), "W");
  EXPECT_STREQ(compassPoint(359), "N");
  positionText(s, sizeof(s), "At", 39.9521, -75.1642);
  EXPECT_STREQ(s, "At 39.95210,-75.16420");
}

TEST(Ui2Draw, HomeShowsUnreadTileAndSos) {
  MapCanvas c;
  HomeInfo h;
  h.name = "TRAIL-01"; h.hour = 9; h.minute = 5; h.date = "Mon 21 Dec"; h.batt = 50;
  h.unread = 0;
  drawHome(c, h);
  int plain = pixels(c, 42, 37, 83, 64);
  h.unread = 3;
  drawHome(c, h);
  EXPECT_GT(pixels(c, 42, 37, 83, 64), plain + 400);   // the tile is lit up
  h.sos = 2;
  drawHome(c, h);
  EXPECT_GT(pixels(c, 0, 38, 128, 64), 2000);   // the whole bottom is the banner
}

TEST(Ui2Draw, AllScreensDrawWithoutOverflow) {
  MapCanvas c;
  HomeInfo h;
  std::string longname(60, 'W');
  h.name = longname.c_str(); h.fav = longname.c_str(); h.fav_km = 12345; h.batt = 150; h.gps = h.ble = h.quiet = true;
  h.nodes = 99999; h.unread = 999;
  drawHome(c, h);
  h.batt = -5; h.hour = -1;
  drawHome(c, h);

  Ring r;
  r.clear("A long title here");
  r.add("Inbox", 0); r.add("A long item name", 1); r.add("Advert", 2); r.add("Another long one", 3);
  for (int i = 0; i < 4; i++) { drawRing(c, r); r.next(); }

  Inbox in;
  drawInbox(c, in, 0, 100);
  EXPECT_GT(pixels(c), 0);
  std::string text(300, 'x');
  for (int i = 0; i < 30; i++) {
    in.add(i % 3 == 0, i % 2 ? MAYA : SAM, longname.c_str(), text.c_str(), i * 1000, i % 4 ? i : 0xFF,
           i % 5 == 0 ? SENDING : RECEIVED);
  }
  for (int i = 0; i < 20; i++) in.addChannel(i, longname.c_str());
  for (int row = 0; row <= UI2_MAX_ROWS + 1; row++) drawInbox(c, in, row, 5000000);
  for (int at = 0; at < in.count(); at++) for (int k = -1; k < 45; k++) drawChat(c, in, in.at(at), k < 0 ? 9999 : k, 100);
  Msg nobody;
  memset(&nobody, 0, sizeof(nobody));
  drawChat(c, in, nobody, 0, 0);
  Replies replies;
  replies.learn("A reply someone typed, long-ish");
  for (int i = 0; i < replies.count(); i++) drawPicker(c, longname.c_str(), replies, i);

  Sos s;
  s.start(0);
  for (uint32_t t = 0; t < 7000; t += 500) { s.due(t); drawSos(c, s, t, 4, t & 1); }
}

TEST(Ui2Draw, ChatShowsOursRightAndTheirsLeft) {
  MapCanvas c;
  Inbox in;
  in.add(false, MAYA, "Maya", "Hi", 1, 2, RECEIVED);
  in.add(false, MAYA, "Maya", "On my way", 2, 0xFF, DELIVERED);
  drawChat(c, in, in.at(0), 0, 10);
  // ours is a filled box at the right
  EXPECT_GT(pixels(c, 70, 12, 128, 50), 200);
  // theirs has the bar at the left edge
  EXPECT_GT(pixels(c, 0, 12, 2, 50), 4);
}

TEST(Ui2Inbox, ChannelsWithoutMessagesAreListedAfterConversations) {
  Inbox in;
  in.addChannel(0, "Public");
  in.addChannel(3, "hike");
  in.addChannel(5, "local");
  in.add(true, HIKE_CH, "hike", "Lot is full", 1, 2, RECEIVED);
  in.add(false, MAYA, "Maya", "Hi", 2, 0, RECEIVED);
  Inbox::Row rows[UI2_MAX_ROWS];
  int n = in.rows(rows, UI2_MAX_ROWS);
  ASSERT_EQ(n, 4);
  EXPECT_STREQ(in.chatOf(rows[0]).name, "Maya");
  EXPECT_STREQ(in.chatOf(rows[1]).name, "hike");
  Msg pub = in.chatOf(rows[2]);
  EXPECT_EQ(rows[2].at, -1);
  EXPECT_STREQ(pub.name, "Public");
  EXPECT_TRUE(pub.channel);
  EXPECT_EQ(pub.key[0], 0);
  EXPECT_EQ(in.chatSize(pub), 0);
  EXPECT_STREQ(in.chatOf(rows[3]).name, "local");
  // something said in Public: it's a conversation now, at the top
  in.add(true, PUBLIC_CH, "Public", "Net at 8", 3, 4, RECEIVED);
  EXPECT_TRUE(in.at(0).sameChat(pub));
  n = in.rows(rows, UI2_MAX_ROWS);
  ASSERT_EQ(n, 4);
  EXPECT_STREQ(in.chatOf(rows[0]).name, "Public");
  EXPECT_EQ(in.chatSize(pub), 1);
  in.clearChannels();
  EXPECT_EQ(in.rows(rows, UI2_MAX_ROWS), 3);
  for (int i = 0; i < 30; i++) in.addChannel(i, "x");
  EXPECT_EQ(in.num_chans, UI2_MAX_CHANS);
}

TEST(Ui2Draw, FeedScrollsToOlderMessages) {
  MapCanvas a, b;
  Inbox in;
  char t[16];
  for (int i = 0; i < 12; i++) {
    snprintf(t, sizeof(t), "message %d", i);
    in.add(true, PUBLIC_CH, "Public", t, i, 1, RECEIVED);
  }
  const Msg pub = in.at(0);
  EXPECT_EQ(in.chatSize(pub), 12);
  drawChat(a, in, pub, 0, 100);
  drawChat(b, in, pub, 5, 100);
  int diff = 0;
  for (int y = 12; y < 54; y++) for (int x = 0; x < 128; x++) diff += a.get(x, y) != b.get(x, y);
  EXPECT_GT(diff, 50);
  drawChat(b, in, pub, 11, 100);   // the oldest one
  drawChat(b, in, pub, 50, 100);   // past it: stays at the oldest
}

TEST(Ui2Ring, ConversationRing) {
  Ring r;
  chatRing(r, "#Public");
  ASSERT_EQ(r.n, 4);
  EXPECT_EQ(r.chosen(), CHAT_REPLY);
  r.next();
  EXPECT_EQ(r.chosen(), CHAT_OK);
}

TEST(Ui2Position, FoundInTexts) {
  float lat = 0, lon = 0;
  EXPECT_TRUE(findPosition("My position 39.95210,-75.16420", lat, lon));
  EXPECT_NEAR(lat, 39.9521, 1e-4);
  EXPECT_NEAR(lon, -75.1642, 1e-4);
  EXPECT_TRUE(findPosition("Sam: SOS! Need help at -33.86882, 151.20929 now", lat, lon));
  EXPECT_NEAR(lat, -33.86882, 1e-4);
  EXPECT_NEAR(lon, 151.20929, 1e-4);
  EXPECT_FALSE(findPosition("meet at 1.5,2.5", lat, lon));            // not a position, too few decimals
  EXPECT_FALSE(findPosition("91.00000,10.00000", lat, lon));          // off the earth
  EXPECT_FALSE(findPosition("10.00000,181.00000", lat, lon));
  EXPECT_FALSE(findPosition("0.000000,0.000000", lat, lon));          // no position
  EXPECT_FALSE(findPosition("12:30 at the lot", lat, lon));
  EXPECT_FALSE(findPosition("", lat, lon));
  EXPECT_FALSE(findPosition("-", lat, lon));
  EXPECT_FALSE(findPosition("1.", lat, lon));
  EXPECT_FALSE(findPosition("39.95210,", lat, lon));
  EXPECT_TRUE(findPosition("x39.95210,-75.16420y", lat, lon));
}

TEST(Ui2Inbox, FlagsPositionsAndSos) {
  Inbox in;
  in.add(false, SAM, "Sam", "SOS! Need help at 39.95712,-75.16012", 1, 0xFF, RECEIVED);
  EXPECT_TRUE(in.at(0).flags & MSG_SOS);
  EXPECT_TRUE(in.at(0).flags & MSG_POSITION);
  in.add(false, SAM, "Sam", "SOS! Need help at 39.95712,-75.16012", 2, 0xFF, SENDING);   // ours isn't an alarm
  EXPECT_FALSE(in.at(0).flags & MSG_SOS);
  in.add(false, SAM, "Sam", "hello", 3, 0xFF, RECEIVED);
  EXPECT_EQ(in.at(0).flags, 0);
}

TEST(Ui2Draw, PositionsShowDistanceWhenWeKnowWhereWeAre) {
  MapCanvas a, b;
  Inbox in;
  in.add(false, MAYA, "Maya", "My position 39.95810,-75.15990", 1, 2, RECEIVED);
  Here nowhere, here;
  here.valid = true; here.lat = 39.9521f; here.lon = -75.1642f;
  drawChat(a, in, in.at(0), 0, 10, nowhere);
  drawChat(b, in, in.at(0), 0, 10, here);
  EXPECT_NE(pixels(a, 0, 12, 128, 53), pixels(b, 0, 12, 128, 53));
  here.heading = 90;
  drawChat(b, in, in.at(0), 0, 10, here);
  float km, deg;
  vectorTo(here, 39.9581f, -75.1599f, km, deg);
  EXPECT_NEAR(km, 0.76f, 0.02f);
  EXPECT_NEAR(deg, 29, 3);
}

TEST(Ui2Draw, HintBarAndSendingScreen) {
  MapCanvas c;
  Inbox in;
  in.add(false, MAYA, "Maya", "Hi", 1, 2, RECEIVED);
  drawInbox(c, in, 0, 10);
  EXPECT_EQ(pixels(c, 0, 53, 128, 54), 64);   // the dotted line
  EXPECT_GT(pixels(c, 0, 54, 128, 64), 40);    // dots and words under it
  EXPECT_LT(pixels(c, 0, 54, 128, 64), 300);   // not a lit bar
  for (int left = 4000; left >= -500; left -= 250) drawSending(c, "#Public", "Where are you?", left < 0 ? 0 : left, 2500);
  drawSending(c, "#Public", "x", 100, 0);
  std::string text(400, 'w');
  drawSending(c, text.c_str(), text.c_str(), 1200, 2500);
  Ring r;
  chatRing(r, "Maya", true);
  r.next();
  EXPECT_EQ(r.chosen(), CHAT_FIND);
}

TEST(Ui2Text, PositionsAreTakenOutOfTheText) {
  Inbox in;
  char t[UI2_TEXT_LEN];
  in.add(false, MAYA, "Maya", "My position 39.95810,-75.15990", 1, 2, RECEIVED);
  shownText(in.at(0), t, sizeof(t));
  EXPECT_STREQ(t, "My position");
  in.add(false, MAYA, "Maya", "SOS! Need help at 39.95712, -75.16012. Hurry", 1, 2, RECEIVED);
  shownText(in.at(0), t, sizeof(t));
  EXPECT_STREQ(t, "SOS! Need help at Hurry");
  in.add(false, MAYA, "Maya", "39.95712,-75.16012", 1, 2, RECEIVED);
  shownText(in.at(0), t, sizeof(t));
  EXPECT_STREQ(t, "Shared a spot");
  in.add(false, MAYA, "Maya", "plain words", 1, 2, RECEIVED);
  shownText(in.at(0), t, sizeof(t));
  EXPECT_STREQ(t, "plain words");
  char small[6];
  in.add(false, MAYA, "Maya", "My position 39.95810,-75.15990", 1, 2, RECEIVED);
  shownText(in.at(0), small, sizeof(small));
  EXPECT_STREQ(small, "My po");
}

TEST(Ui2Text, ChannelSenders) {
  EXPECT_EQ(senderLength("Jo: Net at 8"), 2);
  EXPECT_EQ(senderLength("Net at 8"), 0);
  EXPECT_EQ(senderLength(": x"), 0);
  EXPECT_EQ(senderLength("a very long name that is not a name: x"), 0);
  EXPECT_EQ(senderLength(""), 0);
  EXPECT_EQ(senderLength("Jo:"), 0);
  char lines[3][40];
  int n = wrap(font_small, "one two three four five six seven", 60, lines, 3, 40);
  EXPECT_LE(MapCanvas::textWidth(font_small, lines[0]), 20);
  EXPECT_GT(n, 1);
  n = wrap(font_small, "one two three four five six seven eight nine ten eleven twelve", 60, lines, 1, 40);
  EXPECT_EQ(n, 1);
  EXPECT_LE(MapCanvas::textWidth(font_small, lines[0]), 20);
}

TEST(Ui2Motion, SettlesWithoutOvershoot) {
  float last = 0;
  for (int i = 0; i <= 100; i++) {
    const float v = settle(i / 100.0f);
    EXPECT_GE(v, last);
    EXPECT_LE(v, 1.0f);
    last = v;
  }
  EXPECT_EQ(settle(0), 0);
  EXPECT_EQ(settle(1), 1);
  EXPECT_EQ(settle(-1), 0);
  EXPECT_EQ(settle(2), 1);
  EXPECT_GT(settle(0.3f), 0.6f);   // most of the way early: it feels quick
}

TEST(Ui2Motion, GlideGetsThere) {
  Glide g;
  g.jump(2);
  EXPECT_FALSE(g.moving(0));
  g.set(3, 1000);
  EXPECT_TRUE(g.moving(1100));
  EXPECT_GT(g.value(1100), 2);
  EXPECT_LT(g.value(1100), 3);
  EXPECT_EQ(g.value(1000 + g.millis), 3);
  g.set(5, 1050);   // changed on the way: from where it is
  EXPECT_NEAR(g.value(1050), 2.0f + (3 - 2) * settle(50.0f / g.millis), 1e-4);
  g.run(40, 0, 0xFFFFFF00, 300);   // across the millis wrap
  EXPECT_TRUE(g.moving(0xFFFFFF00 + 100));
  EXPECT_EQ(g.value(0xFFFFFF00 + 400), 0);
}

static int differ(const MapCanvas& a, const MapCanvas& b) {
  int n = 0;
  for (int y = 0; y < 64; y++) for (int x = 0; x < 128; x++) n += a.get(x, y) != b.get(x, y);
  return n;
}

TEST(Ui2Motion, EveryKindGoesFromOneFrameToTheOther) {
  MapCanvas a, b;
  a.clear(); b.clear();
  a.rect(10, 10, 30, 20);
  b.text(font_title, 20, 40, "Hello");
  b.circle(90, 30, 20);
  for (int k = M_PUSH; k <= M_FADE; k++) {
    Motion m;
    m.frame(a, 0);
    m.begin(k, 100);
    EXPECT_TRUE(m.active(100));
    EXPECT_LE(differ(m.frame(b, 100), a), 600) << k;   // starts close to where it was
    for (uint32_t t = 100; t < 100 + motionMillis(k); t += 7) m.frame(b, t);
    EXPECT_EQ(differ(m.frame(b, 100 + motionMillis(k)), b), 0) << k;   // and ends where it goes
    EXPECT_FALSE(m.active(100 + motionMillis(k)));
  }
}

TEST(Ui2Motion, PagesSlideSideBySide) {
  MapCanvas a, b;
  a.clear(); b.clear();
  a.rect(0, 0, 128, 64);   // all on
  Motion m;
  m.frame(a, 0);
  m.begin(M_PAGE_NEXT, 0);
  const MapCanvas& f = m.frame(b, motionMillis(M_PAGE_NEXT) / 4);
  int lit_left = 0, lit_right = 0;
  for (int y = 0; y < 64; y++) { lit_left += f.get(2, y); lit_right += f.get(125, y); }
  EXPECT_EQ(lit_left, 64);   // the old page still on the left
  EXPECT_EQ(lit_right, 0);   // the new one coming in on the right
}

TEST(Ui2Motion, StartsFromBlackWhenTheScreenWasDrawnElsewhere) {
  MapCanvas a, b, black;
  a.clear(); b.clear(); black.clear();
  a.rect(0, 0, 128, 64);
  Motion m;
  m.frame(a, 0);
  m.shown_valid = false;
  m.begin(M_FADE, 10);
  EXPECT_EQ(differ(m.from, black), 0);
  m.frame(b, 15);
  m.begin(M_PUSH, 20);   // interrupted: from what shows now
  EXPECT_EQ(differ(m.from, m.shown), 0);
}

TEST(Ui2Draw, GlidingPositionsStayOnScreen) {
  MapCanvas c;
  Inbox in;
  for (int i = 0; i < 6; i++) in.addChannel(i, "chan");
  in.add(false, MAYA, "Maya", "Hi", 1, 2, RECEIVED);
  for (float p = 0; p <= 8; p += 0.13f) drawInbox(c, in, (int)p, 10, p);
  drawInbox(c, in, 0, 10, 99);
  Replies none;
  for (float p = -3; p <= 25; p += 0.21f) drawPicker(c, "#x", none, 0, p < 0 ? 0 : p);
  Ring r;
  chatRing(r, "Maya");
  for (float t = 0; t <= 9; t += 0.17f) drawRing(c, r, t, t - (int)t);
  drawRing(c, r, 0, -1);
  drawRing(c, r, 0, 5);
  for (int i = 0; i < 8; i++) in.add(false, MAYA, "Maya", "a longer message that takes a few lines here", i, 2, RECEIVED);
  int all = 0;
  for (int k = 0; k < in.chatSize(in.at(0)); k++) all += chatStep(in, in.at(0), k);
  EXPECT_GT(all, 100);
  for (int sh = 0; sh <= all + 10; sh += 3) drawChat(c, in, in.at(0), 0, 10, Here(), sh);
  EXPECT_EQ(chatStep(in, in.at(0), 999), 0);
  Sos s;
  s.start(0);
  for (uint32_t t = 0; t < 6000; t += 37) drawSos(c, s, t, 2, true);
  EXPECT_EQ(s.millisLeft(5000), 0u);
  EXPECT_EQ(s.millisLeft(1000), 4000u);
}

TEST(RfScope, KeepsTheNewestAndMarksPackets) {
  Scope s;
  for (int i = 0; i < Scope::N + 10; i++) {
    if (i == Scope::N + 5) s.packet = true;
    s.add(-120 + (i % 3));
  }
  EXPECT_EQ(s.n, Scope::N);
  EXPECT_EQ(s.at(0), -120 + ((Scope::N + 9) % 3));
  EXPECT_TRUE(s.packetAt(4));
  EXPECT_FALSE(s.packetAt(3));
  s.add(-200);   // out of range: kept at the ends
  EXPECT_EQ(s.at(0), -128);
  s.add(20);
  EXPECT_EQ(s.at(0), 0);
  EXPECT_EQ(s.peak(), 0);
  s.span = 0; EXPECT_EQ(s.every(), 50);
  s.span = 2; EXPECT_EQ(s.every(), 1000);
}

TEST(RfSniffer, CountsTheLastMinute) {
  Sniffer sn;
  for (int i = 0; i < 100; i++) {
    Sniffed p = {};
    p.ms = 1000000 + i * 1000;   // one a second
    p.air = 300;
    p.kind = i % 2 ? K_ADVERT : K_CHANNEL;
    sn.add(p);
  }
  EXPECT_EQ(sn.n, Sniffer::N);
  EXPECT_EQ(sn.total, 100u);
  EXPECT_EQ(sn.at(0).ms, 1000000u + 99 * 1000);
  EXPECT_EQ(sn.perMinute(1000000 + 99 * 1000), 60);
  EXPECT_NEAR(sn.busy(1000000 + 99 * 1000), 60 * 300 / 60000.0f, 1e-3);
  EXPECT_EQ(sn.perMinute(1000000 + 99 * 1000 + 30000), 30);   // half of them are older than a minute by then
  EXPECT_EQ(sn.perMinute(1000000 + 99 * 1000 + 70000), 0);
  EXPECT_EQ(sn.kinds[K_ADVERT], 50);
  Sniffed big = {};
  big.ms = 5000000; big.air = 60000;
  sn.add(big); sn.add(big);   // can't be more than all of the second
  EXPECT_LE(sn.busy(5000000), 1.0f);
}

TEST(RfFox, TrendAndPings) {
  Fox f;
  EXPECT_EQ(f.trend(), 0);
  f.add(-100, 0, 0); f.add(-100, 0, 1); f.add(-100, 0, 2);
  EXPECT_EQ(f.trend(), 0);
  f.add(-90, 0, 3);
  EXPECT_EQ(f.trend(), 1);
  f.add(-110, 0, 4);
  EXPECT_EQ(f.trend(), -1);
  EXPECT_EQ(f.peak, -90);
  f.sent(7, 1000, 3000);
  EXPECT_FALSE(f.answer(8, 1, -80, 2, 1500));   // someone else's
  EXPECT_FALSE(f.timedOut(5999));
  EXPECT_TRUE(f.answer(7, 1.5f, -80, 2, 1500));
  EXPECT_EQ(f.answers, 1);
  EXPECT_EQ(f.at(0), -80);
  EXPECT_FALSE(f.answer(7, 1.5f, -80, 2, 1600));   // only once
  f.sent(9, 0xFFFFF000, 1000);
  EXPECT_FALSE(f.timedOut(0xFFFFF000 + 2999));
  EXPECT_TRUE(f.timedOut(0xFFFFF000 + 3000));   // across the millis wrap
  EXPECT_FALSE(f.waiting);
}

TEST(RfRange, PingsAndLogs) {
  RangeTest r;
  r.start(1000);
  EXPECT_TRUE(r.due(1000));
  r.didSend(1, 1000, 2000);
  EXPECT_FALSE(r.due(1000 + 15000));   // still waiting
  EXPECT_TRUE(r.answer(1, -3.5f, 0.4f));
  EXPECT_TRUE(r.due(1000 + 15000));
  r.didSend(2, 16000, 2000);
  EXPECT_FALSE(r.tick(16000 + 4999));
  EXPECT_TRUE(r.tick(16000 + 5000));
  EXPECT_EQ(r.sent, 2);
  EXPECT_EQ(r.got, 1);
  EXPECT_EQ(r.log_n, 2);
  EXPECT_EQ(r.log[0], RangeTest::HIT);
  EXPECT_EQ(r.log[1], RangeTest::MISS);
  EXPECT_NEAR(r.far_km, 0.4f, 1e-6);
  for (int i = 0; i < 100; i++) r.note(RangeTest::HIT);
  EXPECT_EQ(r.log_n, RangeTest::LOG);
  r.pause();
  EXPECT_FALSE(r.due(999999));
  r.resume(5);
  EXPECT_TRUE(r.due(5));
}

TEST(RfLink, SensibleNumbers) {
  // SF7 at 125 kHz hears down to about -123 dBm, SF12 to about -136
  EXPECT_NEAR(sensitivity(125, 7), -123.5f, 1.5f);
  EXPECT_NEAR(sensitivity(125, 12), -136, 1.5f);
  EXPECT_LT(sensitivity(62.5f, 7), sensitivity(125, 7));
  const float b = 22 + 4 - sensitivity(62.5f, 7);
  EXPECT_GT(groundKm(b, 1.5f, 1.5f), 2);
  EXPECT_LT(groundKm(b, 1.5f, 1.5f), 15);
  EXPECT_GT(groundKm(b, 1.5f, 30), groundKm(b, 1.5f, 1.5f) * 3);
}

TEST(RfDraw, EveryToolAtItsEdges) {
  MapCanvas c;
  MenuItem it[3] = { { "Scope", I_SCOPE, "-112" }, { "A very long name of a tool", I_FOX, "123456789012345" }, { "x", I_SHOW, "" } };
  for (int i = 0; i <= 3; i++) drawMenu(c, "Tools", it, 3, i, i * 0.9f);
  drawMenu(c, "Tools", it, 0, 0);
  for (int k = I_SCOPE; k <= I_SHOW; k++) { c.clear(); toolIcon(c, 0, 0, k); toolIcon(c, 120, 56, k, MapCanvas::CLEAR); }
  Scope s;
  drawScope(c, s, 0);
  for (int i = 0; i < 300; i++) { s.packet = i % 5 == 0; s.add(i % 2 ? -128 : 0); }
  drawScope(c, s, -200);
  Sniffer sn;
  drawSniffer(c, sn, 0, false);
  drawSniffer(c, sn, 0, true);
  for (int i = 0; i < 50; i++) {
    Sniffed p = {};
    p.ms = i * 300; p.kind = (uint8_t)(i % 12); p.hops = (uint8_t)(i * 7); p.rssi = (int8_t)(-128 + i * 5); p.snr4 = (int8_t)(-128 + i * 6); p.flood = i & 1;
    sn.add(p);
  }
  for (float pos = 0; pos <= 1; pos += 0.25f) drawSniffer(c, sn, 15000, false, pos);
  drawSniffer(c, sn, 15000, true);
  drawSniffer(c, sn, 0, true);   // now before the packets
  Target t = {};
  snprintf(t.name, sizeof(t.name), "%s", "A repeater with a very long name");
  Fox f;
  drawFox(c, f, t, 0, 0, true);
  for (int i = 0; i < 40; i++) f.add(-140 + i * 5, -20 + i, i * 100);
  f.pings = 65000; f.answers = 64000;
  drawFox(c, f, t, 99999, 0, false);
  t.any = true;
  drawFox(c, f, t, 0, 0, false);
  RangeTest r;
  drawRange(c, r, t, 0, false);
  r.start(0);
  for (int i = 0; i < 40; i++) { r.didSend(i, i * 15000, 1000); if (i % 3) r.answer(i, -20.0f + i, i * 0.5f); else r.tick(i * 15000 + 5000); }
  r.didSend(99, 600000, 1000);
  drawRange(c, r, t, 600100, true);
  drawRange(c, r, t, 600350, false);
  LinkInfo l = { 2400.0f, 812.5f, 12, 8, -9, -130, 99999, 999999, 1, 2, 1.5f, 0 };
  for (int p = 0; p < 3; p++) drawLink(c, l, p, p & 1);
  Spot sp;
  Here h;
  drawSpot(c, sp, h, 0);
  h.valid = true; h.lat = 10; h.lon = 10;
  drawSpot(c, sp, h, 0);
  sp.set = true; sp.lat = 10; sp.lon = 10;
  drawSpot(c, sp, h, 100);   // standing on it
  sp.lat = -10; sp.lon = -170;
  h.heading = 359;
  drawSpot(c, sp, h, 0);
  Route ro;
  const char* nm[5] = { "a", "a very long name", "", "x", "y" };
  drawRoute(c, ro, "Nobody", nm, 0);
  for (int n = 1; n <= 9; n += 2) {
    uint8_t p[9] = {};
    int8_t sn[9] = { -128, 127, 0, 5, -5, 1, 2, 3, 4 };
    ro.sent(n, p, n, 0, 1000);
    drawRoute(c, ro, "Waiting with a long title", nm, 123456);
    ro.answer(n, (const uint8_t*)sn, n, -30, 99);
    drawRoute(c, ro, "Somewhere", nm, 0);
  }
  ro.sent(77, (const uint8_t*)"abc", 3, 0, 1);
  ro.timedOut(99999);
  drawRoute(c, ro, "Gone", nm, 0);
  for (int k = I_NEAR; k <= I_BARS4; k++) { c.clear(); toolIcon(c, 119, 55, k); }
  int bars[5] = { barsFor(9), barsFor(2), barsFor(-3), barsFor(-10), barsFor(-30) };
  for (int i = 0; i < 5; i++) EXPECT_EQ(bars[i], 4 - i);
}

TEST(Ui2Hello, StepsAndShake) {
  MapCanvas c;
  for (int taps = 0; taps < 2; taps++) for (int step = 0; step < 4; step++) for (uint32_t ms = 0; ms < 3000; ms += 77) drawHello(c, step, ms, taps);
  EXPECT_EQ(shake(0), 0);
  EXPECT_EQ(shake(360), 0);
  EXPECT_EQ(shake(5000), 0);
  int most = 0;
  for (uint32_t ms = 0; ms < 360; ms += 5) most = std::max(most, std::abs(shake(ms)));
  EXPECT_GE(most, 4);
  EXPECT_LE(most, 6);
  MapCanvas a;
  a.clear();
  a.pixel(10, 5);
  shiftX(a, 3);
  EXPECT_TRUE(a.get(13, 5));
  EXPECT_FALSE(a.get(10, 5));
  shiftX(a, -200);   // off the screen: nothing left
  for (int x = 0; x < 128; x++) EXPECT_FALSE(a.get(x, 5));
}

TEST(RfRoute, LinksBothWays) {
  Route r;
  const uint8_t path[5] = { 0xA, 0xB, 0xC, 0xB, 0xA };   // two hops to C and back
  r.sent(42, path, 5, 1000, 3000);
  EXPECT_EQ(r.hops(), 2);
  EXPECT_FALSE(r.answer(41, NULL, 0, 0, 1100));   // not ours
  const int8_t snrs[5] = { 40, 20, -8, -20, 12 };   // A, B, C, B, A heard it
  EXPECT_TRUE(r.answer(42, (const uint8_t*)snrs, 5, -6.5f, 1800));
  EXPECT_EQ(r.rtt_ms, 800u);
  EXPECT_EQ(r.up(0), 40);    // A heard us
  EXPECT_EQ(r.up(2), -8);    // C heard B
  EXPECT_EQ(r.down(2), -20); // B heard C
  EXPECT_EQ(r.down(1), 12);  // A heard B
  EXPECT_EQ(r.down(0), -26); // we heard A
  EXPECT_FALSE(r.answer(42, (const uint8_t*)snrs, 5, 0, 1900));   // only once
  const int8_t few[2] = { 1, 2 };   // fewer SNRs than hops: the rest unknown
  r.sent(43, path, 5, 0, 10);
  r.answer(43, (const uint8_t*)few, 2, 99, 1);
  EXPECT_EQ(r.up(2), -128);
  EXPECT_EQ(r.down(0), 127);
  uint8_t longer[20] = {};
  r.sent(44, longer, 20, 0, 10);   // kept to what fits
  EXPECT_EQ(r.n, Route::MAX);
  EXPECT_TRUE(r.timedOut(2010));
  EXPECT_FALSE(r.answered);
}

TEST(RfNeighbours, RanksAndReplacesTheOldest) {
  Neighbours nb;
  uint8_t h[3] = { 1, 0, 0 };
  for (int i = 0; i < Neighbours::N; i++) { h[0] = (uint8_t)i; nb.heard(h, 1, i - 8.0f, -90, 1000 + i); }
  EXPECT_EQ(nb.n, Neighbours::N);
  int order[Neighbours::N];
  nb.ranked(order);
  EXPECT_EQ(nb.nb[order[0]].hash[0], Neighbours::N - 1);
  EXPECT_EQ(nb.nb[order[Neighbours::N - 1]].hash[0], 0);
  h[0] = 200;
  nb.heard(h, 1, 0, -90, 5000);   // full: the oldest (0) goes
  EXPECT_EQ(nb.n, Neighbours::N);
  bool zero = false, two_hundred = false;
  for (int i = 0; i < nb.n; i++) { zero |= nb.nb[i].hash[0] == 0; two_hundred |= nb.nb[i].hash[0] == 200; }
  EXPECT_FALSE(zero);
  EXPECT_TRUE(two_hundred);
  h[0] = 3;
  nb.heard(h, 1, 20, -50, 6000);   // smoothed, not jumping
  for (int i = 0; i < nb.n; i++) if (nb.nb[i].hash[0] == 3) {
    EXPECT_GT(nb.snr(i), -5.0f);
    EXPECT_LT(nb.snr(i), 20.0f);
    EXPECT_EQ(nb.nb[i].count, 2);
  }
  uint8_t two[2] = { 3, 9 };
  nb.heard(two, 2, 0, -90, 7000);   // a longer hash is someone else
  EXPECT_EQ(nb.fresh(7000, 2), 2);
  nb.heard(two, 0, 0, 0, 0);   // nothing to go by: ignored
  EXPECT_EQ(nb.fresh(7000, 2), 2);
}

// Picks key 'k' of row 'r' the way taps would: wait or skip to the row, pick, then to the key, pick
static Keyboard::Result typeAt(Keyboard& kb, int r, int k, uint32_t& t) {
  while (kb.row != r) kb.step(t += 10);
  kb.pick(t += 10);
  while (kb.key != k) kb.step(t += 10);
  return kb.pick(t += 10);
}
static Keyboard::Result typeChar(Keyboard& kb, char ch, uint32_t& t) {
  for (int r = 0; r < kb.rows(); r++) {
    if (kb.kind(r) != Keyboard::LETTERS_ROW) continue;
    const char* p = strchr(KEY_ROWS[kb.letterRow(r)], ch);
    if (p) return typeAt(kb, r, (int)(p - KEY_ROWS[kb.letterRow(r)]), t);
  }
  return Keyboard::NONE;
}

TEST(Ui2Keyboard, TypesWithCapitalsAndPunctuation) {
  Keyboard kb;
  uint32_t t = 0;
  kb.begin(t);
  for (const char* p = "hi there. ok"; *p; p++) typeChar(kb, *p, t);
  EXPECT_STREQ(kb.text, "Hi there. Ok");
  typeChar(kb, ' ', t);
  typeChar(kb, ' ', t);   // no second space
  typeChar(kb, '?', t);   // in place of the space
  EXPECT_STREQ(kb.text, "Hi there. Ok? ");
  const int actions = kb.rows() - 1;
  EXPECT_EQ(typeAt(kb, actions, 0, t), Keyboard::TYPED);   // delete
  EXPECT_STREQ(kb.text, "Hi there. Ok?");
  EXPECT_TRUE(kb.in_row);   // still on delete, for another
  EXPECT_EQ(kb.row, kb.rows() - 1);
  EXPECT_EQ(kb.pick(t += 10), Keyboard::TYPED);
  EXPECT_STREQ(kb.text, "Hi there. Ok");
  EXPECT_EQ(typeAt(kb, kb.rows() - 1, 1, t), Keyboard::SEND);
  EXPECT_EQ(typeAt(kb, kb.rows() - 1, 2, t), Keyboard::QUIT);
  kb.begin(t);
  EXPECT_EQ(typeAt(kb, kb.rows() - 1, 1, t), Keyboard::NONE);   // nothing to send
}

TEST(Ui2Keyboard, SuggestsAndFinishesWords) {
  Keyboard kb;
  uint32_t t = 0;
  kb.learn("Meet at Ridley Creek, ok?");
  kb.begin(t);
  EXPECT_EQ(kb.num_words, 0);
  typeChar(kb, 'r', t);
  ASSERT_GT(kb.num_words, 0);
  EXPECT_STREQ(kb.words[0], "ridley");   // theirs first
  EXPECT_EQ(kb.kind(0), Keyboard::WORDS_ROW);
  typeAt(kb, 0, 0, t);
  EXPECT_STREQ(kb.text, "Ridley ");   // capital kept, and a space after
  typeChar(kb, 'c', t);
  bool creek = false;
  for (int i = 0; i < kb.num_words; i++) creek |= strcmp(kb.words[i], "creek") == 0;
  EXPECT_TRUE(creek);
  for (int i = 0; i < 200; i++) typeChar(kb, 'w', t);   // no room left: stops, no overflow
  EXPECT_LE(kb.len, Keyboard::MAX);
  EXPECT_EQ(kb.num_words, 0);   // a word too long for any
  Keyboard full;
  for (int i = 0; i < 40; i++) { char w[12]; snprintf(w, sizeof(w), "word%c%c", 'a' + i % 26, 'a' + i / 26); full.learn(w); }
  full.begin(0);   // keeps the newest ones only
}

TEST(Ui2Keyboard, ScansOnItsOwnAndWaitsForTaps) {
  Keyboard kb;
  kb.begin(0);
  EXPECT_FALSE(kb.tick(100, false));
  EXPECT_TRUE(kb.tick(Keyboard::ROW_MS + Keyboard::FIRST_MS, false));
  EXPECT_EQ(kb.row, 1);
  uint32_t t = 5000;
  for (int i = 0; i < 50; i++) kb.tick(t += 500, true);   // taps being counted: it holds
  EXPECT_EQ(kb.row, 1);
  for (int i = 0; i < 100; i++) kb.tick(t += 2000, false);   // twice round, then it waits
  EXPECT_TRUE(kb.paused);
  const int at = kb.row;
  kb.tick(t += 60000, false);
  EXPECT_EQ(kb.row, at);
  kb.step(t);
  EXPECT_FALSE(kb.paused);
  kb.pick(t);   // into a row: it goes through the keys, then back to the rows
  ASSERT_TRUE(kb.in_row);
  for (int i = 0; i < 20 && kb.in_row; i++) kb.tick(t += 2000, false);
  EXPECT_FALSE(kb.in_row);
}

TEST(RfBattery, DrainChargeAndForecast) {
  EXPECT_EQ(lipoPercent(3000), 0);
  EXPECT_EQ(lipoPercent(4300), 100);
  for (int mv = 3200; mv < 4250; mv += 7) EXPECT_LE(lipoPercent(mv), lipoPercent(mv + 7));
  Battery b;
  uint32_t ms = 1000, secs = 1700000000;
  b.tick(ms, secs, 0, false);   // no battery read: nothing
  EXPECT_EQ(b.n, 0);
  float v = 3950;
  for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v -= 0.05f; b.tick(ms, secs, (int)v, false); }   // an hour, 36 mV down
  EXPECT_EQ(b.state, Battery::DRAINING);
  EXPECT_LT(b.rate(), -1);
  EXPECT_GT(b.hoursLeft(), 1);
  EXPECT_EQ(b.num_charges, 0);
  EXPECT_LT(b.sinceBoot(ms), 0);
  for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v = fminf(v + 0.5f, 4195); b.tick(ms, secs, (int)v, true); }   // on USB
  EXPECT_EQ(b.num_charges, 1);
  EXPECT_TRUE(b.charges[0].usb);
  EXPECT_GT(b.charges[0].to, b.charges[0].from);
  EXPECT_EQ(b.state, Battery::FULL);
  EXPECT_FALSE(b.charges[0].open);
  for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v -= 0.3f; b.tick(ms, secs, (int)v, false); }   // unplugged, and a busy hour
  EXPECT_EQ(b.num_charges, 1);   // the tail of the charge isn't another
  EXPECT_EQ(b.state, Battery::DRAINING);
  for (int i = 0; i < 12 * 90; i++) { ms += 5000; secs += 5; v += 0.15f; b.tick(ms, secs, (int)v, false); }   // the sun
  EXPECT_EQ(b.state, Battery::CHARGING);
  EXPECT_FALSE(b.charges[0].usb);
  EXPECT_GT(b.hoursLeft(), 0);
  EXPECT_GT(b.long_n, 10);
  for (uint32_t w = 0; w < 4000000000u - ms && w < 200000000; w += 600000) b.tick(ms + w, secs + w / 1000, 3900, false);   // long, past the wrap
  EXPECT_LE(b.num_charges, Battery::CHARGES);
}

TEST(RfBattery, UnpluggedWhileChargingIsNotSolar) {
  Battery b;
  uint32_t ms = 1000, secs = 1700000000;
  float v = 3700;
  for (int i = 0; i < 12 * 40; i++) { ms += 5000; secs += 5; b.tick(ms, secs, (int)v, false); v -= 0.02f; }
  const int before = (int)b.percent();
  for (int i = 0; i < 12 * 25; i++) { ms += 5000; secs += 5; v += 0.6f; b.tick(ms, secs, (int)v + 60, true); }   // on USB, half way: still rising fast
  EXPECT_EQ(b.state, Battery::CHARGING);
  ASSERT_EQ(b.num_charges, 1);
  EXPECT_TRUE(b.charges[0].open);
  EXPECT_LE(b.charges[0].from, before + 3);   // where it was, not the higher reading with the charger in
  for (int i = 0; i < 12 * 30; i++) {   // unplugged: down by what the charger added, then slowly down
    ms += 5000; secs += 5; v -= 0.03f;
    b.tick(ms, secs, (int)v - (i < 24 ? i * 2 : 48), false);
    ASSERT_NE(b.state, Battery::CHARGING) << "solar " << i * 5 << " s after unplugging";
    const float h = b.hoursLeft();
    ASSERT_TRUE(h < 0 || h > 3) << h << " hours left, " << i * 5 << " s after unplugging";   // the drop when the charger goes isn't the drain
  }
  EXPECT_EQ(b.state, Battery::DRAINING);
  EXPECT_EQ(b.num_charges, 1);
  EXPECT_FALSE(b.charges[0].open);
  EXPECT_TRUE(b.charges[0].usb);
  EXPECT_GT(b.hoursLeft(), 0);   // a forecast from the readings since
  // plugged in again: charging at once, not after the readings catch up
  ms += 5000; secs += 5; b.tick(ms, secs, (int)v + 60, true);
  EXPECT_EQ(b.state, Battery::CHARGING);
}

TEST(RfBattery, OnUsbIsNeverOnBattery) {
  Battery b;   // turned on, on USB: the voltage sags for a while as the radio and the screen start
  uint32_t ms = 1000, secs = 1700000000;
  float v = 3800;
  for (int i = 0; i < 12 * 30; i++) {
    ms += 5000; secs += 5;
    v += i < 36 ? -1.0f : 0.15f;   // 3 min down by 36 mV, then charging
    b.tick(ms, secs, (int)v, true);
    ASSERT_NE(b.state, Battery::DRAINING) << i * 5 << " s after turning on";
  }
  EXPECT_EQ(b.state, Battery::CHARGING);
  for (int i = 0; i < 12 * 30; i++) {   // a port that can't keep up: down while plugged in
    ms += 5000; secs += 5; v -= 0.1f;
    b.tick(ms, secs, (int)v, true);
    ASSERT_NE(b.state, Battery::DRAINING);
  }
  EXPECT_EQ(b.state, Battery::NOT_CHARGING);
  EXPECT_GT(b.hoursLeft(), 0);   // how long it lasts like this
  MapCanvas c;
  drawBattery(c, b, 0, ms, secs);
}

TEST(Ui2Replies, LearnWhatWasSent) {
  Replies r;
  EXPECT_EQ(r.count(), 1 + NUM_FIXED_REPLIES + 1);
  EXPECT_STREQ(r.at(0), "Type...");
  EXPECT_TRUE(r.isBack(r.count() - 1));
  EXPECT_STREQ(r.at(1), "OK");
  EXPECT_STREQ(r.at(2), "Test");   // for trying the mesh
  EXPECT_STREQ(r.at(3), "Thanks!");
  EXPECT_STREQ(r.at(4), "Sorry!");
  r.learn("test");   // one of the usual ones already, as are these
  r.learn("  ok ");
  r.learn("see you there");
  r.learn("My position 39.95210,-75.16420");   // made for the moment
  r.learn("This one is far too long to be a quick reply at all");
  r.learn("");
  EXPECT_EQ(r.n, 1);
  EXPECT_STREQ(r.at(1), "see you there");   // right after Type...
  for (int i = 0; i < 8; i++) { char t[8]; snprintf(t, sizeof(t), "w%d", i); r.learn(t); }
  r.learn("SEE YOU THERE");   // again: to the front, once
  EXPECT_EQ(r.n, Replies::LEARNED);
  EXPECT_STREQ(r.at(1), "SEE YOU THERE");
  int seen = 0, tests = 0;
  for (int i = 0; i < r.count(); i++) { seen += sameText(r.at(i), "see you there"); tests += sameText(r.at(i), "test"); }
  EXPECT_EQ(seen, 1);
  EXPECT_EQ(tests, 1);
  EXPECT_STREQ(r.at(r.count() - 1), "Back");
}

struct MemFile {
  std::vector<uint8_t> b;
  size_t at = 0;
  size_t write(const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); return n; }
  int read(void* p, size_t n) { n = std::min(n, b.size() - at); if (n) memcpy(p, b.data() + at, n); at += n; return (int)n; }
};

TEST(Ui2Store, InboxAndRepliesLastARestart) {
  Inbox in;
  Replies r;
  for (int i = 0; i < UI2_INBOX_SIZE + 5; i++) {   // round the ring
    char t[32];
    snprintf(t, sizeof(t), "message %d", i);
    in.add(i % 3 == 0, i % 3 == 0 ? PUBLIC_CH : MAYA, i % 3 == 0 ? "Public" : "Maya", t, 1000 + i, 2, i % 4 == 0 ? SENDING : RECEIVED);
  }
  r.learn("see you there");
  MemFile f;
  ASSERT_TRUE(store::save(f, in, r));
  Inbox back;
  Replies rb;
  ASSERT_TRUE(store::load(f, back, rb));
  ASSERT_EQ(back.count(), in.count());
  for (int i = 0; i < in.count(); i++) {
    EXPECT_STREQ(back.at(i).text, in.at(i).text);
    EXPECT_EQ(back.at(i).unread, in.at(i).unread);
    EXPECT_NE(back.at(i).status, SENDING);   // nothing waits for an ACK after a restart
  }
  EXPECT_STREQ(rb.at(1), "see you there");
  MemFile junk;   // another version, or nothing: starts empty, no crash
  junk.b.assign(100, 0xAB);
  Inbox e;
  EXPECT_FALSE(store::load(junk, e, rb));
  MemFile cut;
  cut.b.assign(f.b.begin(), f.b.begin() + 300);
  EXPECT_FALSE(store::load(cut, e, rb));
}

TEST(Ui2Inbox, SentThenRepeatedThenDelivered) {
  Inbox in;
  char b[24];
  Msg& ch = in.add(true, PUBLIC_CH, "Public", "hello all", 1000, 0xFF, SENT);
  const uint8_t h1[8] = { 1, 2, 3, 4, 5 };
  memcpy(ch.hash, h1, 4);
  ch.flags |= MSG_HASHED;
  EXPECT_STREQ(statusText(in.at(0), b, sizeof(b)), "sent");
  EXPECT_TRUE(in.heardRepeat(h1));
  EXPECT_STREQ(statusText(in.at(0), b, sizeof(b)), "repeated");
  in.heardRepeat(h1);
  in.heardRepeat(h1);
  EXPECT_STREQ(statusText(in.at(0), b, sizeof(b)), "repeated 3x");   // more is better
  const uint8_t other[8] = { 9, 9, 9, 9 };
  EXPECT_FALSE(in.heardRepeat(other));
  Msg& dm = in.add(false, MAYA, "Maya", "on my way", 1001, 0xFF, SENDING);
  dm.ack = 77;
  const uint8_t h2[8] = { 7, 7, 7, 7 };
  memcpy(dm.hash, h2, 4);
  dm.flags |= MSG_HASHED;
  in.heardRepeat(h2);
  EXPECT_STREQ(statusText(in.at(0), b, sizeof(b)), "repeated");
  in.findAck(77)->status = DELIVERED;
  EXPECT_STREQ(statusText(in.at(0), b, sizeof(b)), "delivered");
  MapCanvas c;
  drawChat(c, in, in.at(0), 0, 1100);
  drawChat(c, in, in.at(1), 0, 1100);
}

TEST(Ui2Inbox, FavouritesCanBeWrittenToFirst) {
  Inbox in;
  in.addChannel(0, "Public");
  in.addFav(MAYA, "Maya");
  in.addFav(SAM, "Sam with a very long name indeed");
  in.add(false, SAM, "Sam", "hi", 1000, 1, RECEIVED);   // already a conversation: once, as that
  Inbox::Row rows[UI2_MAX_ROWS];
  const int n = in.rows(rows, UI2_MAX_ROWS);
  ASSERT_EQ(n, 3);   // Sam's conversation, Maya, then Public
  EXPECT_EQ(rows[0].at, 0);
  EXPECT_EQ(rows[1].fav, 0);
  EXPECT_EQ(rows[2].chan, 0);
  const Msg m = in.chatOf(rows[1]);
  EXPECT_EQ(m.channel, 0);
  EXPECT_EQ(memcmp(m.key, MAYA, 6), 0);
  EXPECT_STREQ(m.name, "Maya");
  EXPECT_EQ(in.chatSize(m), 0);
  MapCanvas c;
  for (int sel = 0; sel <= n; sel++) drawInbox(c, in, sel, 2000);
  drawChat(c, in, m, 0, 2000);   // nothing yet: how to start
  for (int i = 0; i < UI2_MAX_FAVS + 3; i++) in.addFav(MAYA, "again");   // no more than there's room for
  EXPECT_EQ(in.num_favs, UI2_MAX_FAVS);
}

// The time zone from where we are, with summer time
TEST(Ui2Time, ZoneFromWhereWeAre) {
  const uint32_t winter = 1766318400UL;   // 2025-12-21 12:00 UTC
  const uint32_t summer = 1752580800UL;   // 2025-07-15 12:00 UTC
  EXPECT_EQ(autoZone(39.95f, -75.16f, winter), -5);   // Philadelphia
  EXPECT_EQ(autoZone(39.95f, -75.16f, summer), -4);
  EXPECT_EQ(autoZone(34.05f, -118.24f, summer), -7);  // Los Angeles
  EXPECT_EQ(autoZone(51.5f, -0.12f, winter), 0);      // London
  EXPECT_EQ(autoZone(51.5f, -0.12f, summer), 1);
  EXPECT_EQ(autoZone(48.86f, 2.35f, winter), 1);      // Paris
  EXPECT_EQ(autoZone(40.42f, -3.70f, summer), 2);     // Madrid
  EXPECT_EQ(autoZone(60.17f, 24.94f, winter), 2);     // Helsinki
  EXPECT_EQ(autoZone(41.01f, 28.98f, summer), 3);     // Istanbul: no summer time
  EXPECT_EQ(autoZone(35.68f, 139.69f, summer), 9);    // Tokyo
  EXPECT_EQ(autoZone(-33.87f, 151.21f, winter), 10);  // Sydney: no rule here, its zone
  // the days it changes, 2026: 8 March and 1 November in the US, 29 March and 25 October in Europe
  EXPECT_EQ(nthSunday(2026, 3, 2), daysFromCivil(2026, 3, 8));
  EXPECT_EQ(nthSunday(2026, 11, 1), daysFromCivil(2026, 11, 1));
  EXPECT_EQ(nthSunday(2026, 3, 0), daysFromCivil(2026, 3, 29));
  EXPECT_EQ(nthSunday(2026, 10, 0), daysFromCivil(2026, 10, 25));
  EXPECT_EQ(daysFromCivil(1970, 1, 1), 0);
  const uint32_t us_start = (uint32_t)daysFromCivil(2026, 3, 8) * 86400 + 7 * 3600;   // 2:00 in New York
  EXPECT_EQ(autoZone(40.7f, -74.0f, us_start - 1), -5);
  EXPECT_EQ(autoZone(40.7f, -74.0f, us_start), -4);
}

TEST(Ui2Time, TwelveOrTwentyFourHours) {
  char b[12];
  clockText(b, sizeof(b), 14, 5, false); EXPECT_STREQ(b, "14:05");
  clockText(b, sizeof(b), 14, 5, true); EXPECT_STREQ(b, "2:05pm");
  clockText(b, sizeof(b), 0, 30, true); EXPECT_STREQ(b, "12:30am");
  clockText(b, sizeof(b), 12, 0, true); EXPECT_STREQ(b, "12:00pm");
  MapCanvas c;
  HomeInfo h;
  h.hour = 23; h.minute = 59; h.h12 = true; h.date = "Wed 31 Dec"; h.batt = 100;
  drawHome(c, h);
}

// The status screen, full and empty, stays on the screen
TEST(RfDraw, StatusScreen) {
  MapCanvas c;
  Status s;
  drawStatus(c, s);
  s.clock = "12:59pm"; s.date = "Wed 31 Dec"; s.batt = 100; s.batt_mv = 4200; s.charge = Battery::NOT_CHARGING;
  s.unread = 40; s.from = "Somebody with a very long name"; s.from_ago = 90000;
  s.nodes = 999; s.hour = 999; s.near = "Another very long name"; s.near_km = 1234; s.near_deg = 200;
  s.noise = -128; s.heard = true; s.snr = -20.25f; s.gps = 1; s.sats = 12; s.lat = -89.99999f; s.lon = -179.99999f;
  drawStatus(c, s);
  int lit = 0;   // every row has something
  for (int y = 12; y < 64; y++) for (int x = 0; x < 128; x++) lit += c.get(x, y);
  EXPECT_GT(lit, 600);
  s.charge = Battery::CHARGING; s.hours = 1.5f; s.gps = 0;
  drawStatus(c, s);
}

TEST(RfDraw, KeyboardAndBattery) {
  MapCanvas c;
  Keyboard kb;
  kb.begin(0);
  drawKeyboard(c, kb, "A very long name for someone or a channel", 0);
  for (int i = 0; i < Keyboard::MAX; i++) { kb.text[i] = i % 7 ? 'm' : 'w'; }   // no spaces to break at
  kb.text[Keyboard::MAX] = 0;
  kb.len = Keyboard::MAX;
  for (int r = 0; r < kb.rows(); r++) {
    kb.row = r; kb.in_row = false; drawKeyboard(c, kb, "x", 250, r - 0.5f);
    kb.in_row = true;
    for (int k = 0; k < kb.keysIn(r); k++) { kb.key = k; drawKeyboard(c, kb, "x", 750, r, k + 0.5f); }
  }
  Battery b;
  for (int p = 0; p < 5; p++) drawBattery(c, b, p, 0, 0);
  uint32_t ms = 0;
  for (int i = 0; i < 4000; i++) { ms += 5000; b.tick(ms, ms / 1000, 3300 + (i * 37) % 900, i % 3 == 0); }
  for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, ms / 1000);
  b.tick(ms + 99999999, 1, 4200, true);
  for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, 0);
  for (float h : { 0.01f, 0.5f, 3.3f, 47.9f, 300.0f }) { char t[16]; hoursText(t, sizeof(t), h); EXPECT_GT(strlen(t), 1u); }
}

TEST(Ui2Inbox, ChannelNamesGetOneHash) {
  char b[32];
  chatTitle(b, sizeof(b), true, "#test");
  EXPECT_STREQ(b, "#test");
  chatTitle(b, sizeof(b), true, "Public");
  EXPECT_STREQ(b, "#Public");
  chatTitle(b, sizeof(b), false, "Bob");
  EXPECT_STREQ(b, "Bob");
  chatTitle(b, sizeof(b), true, "");
  EXPECT_STREQ(b, "#");
}

// Every text drawn while the tests ran stays on the screen, unless clipped on purpose
static int clipped = 0;
static void onClip(const char* s, int x, int y) {
  if (clipped++ < 20) fprintf(stderr, "off the screen: \"%s\" at x=%d y=%d\n", s, x, y);
}

// ---------------------------------------------------------------- hardening
// Edge cases: full and overfull lists, damaged files, odd names, time that wraps or jumps. Each test also checks
// that it drew no text off the screen itself, so a failure points at the test that caused it

struct Rng {   // the same numbers on every machine
  uint32_t s;
  explicit Rng(uint32_t seed) : s(seed ? seed : 1) {}
  uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
  int below(int n) { return (int)(next() % (uint32_t)n); }
};

static void keyOf(int i, uint8_t* key) { for (int k = 0; k < 6; k++) key[k] = (uint8_t)(i * 31 + k * 7 + (i >> 3)); }

// Every row of the inbox and every conversation in it, at every scroll position
static void drawAll(MapCanvas& c, const Inbox& in, uint32_t now, const Here& here = Here()) {
  Inbox::Row rows[UI2_MAX_ROWS];
  const int n = in.rows(rows, UI2_MAX_ROWS);
  for (int sel = 0; sel <= n + 1; sel++) { drawInbox(c, in, sel, now); drawInbox(c, in, sel, now, sel - 0.5f); }
  for (int r = 0; r < n; r++) {
    const Msg m = in.chatOf(rows[r]);
    const int size = in.chatSize(m);
    for (int k = 0; k <= size; k++) drawChat(c, in, m, k, now, here, 0, -1, k == 0);
    char b[24];
    statusText(m, b, sizeof(b));
    Ring ring;
    chatRing(ring, m.name, true);
    drawRing(c, ring);
  }
}

TEST(Ui2Hardening, FullInboxWithEveryKindOfRow) {
  const int clips = clipped;
  Inbox in;
  MapCanvas c;
  char t[40];
  for (int i = 0; i < UI2_INBOX_SIZE * 3; i++) {   // all from someone else: as many conversations as there's room for
    uint8_t key[6];
    keyOf(i, key);
    snprintf(t, sizeof(t), "message %d", i);
    in.add(i % 7 == 0, key, i % 7 == 0 ? "chan" : "Someone", t, 1700000000u + i, (uint8_t)(i % 4 ? i : 0xFF), i % 5 == 0 ? SENDING : RECEIVED);
  }
  EXPECT_EQ(in.count(), UI2_INBOX_SIZE);
  for (int i = 0; i < UI2_MAX_CHANS + 10; i++) in.addChannel((uint8_t)(200 + i), "A channel with a very long name");
  for (int i = 0; i < UI2_MAX_FAVS + 10; i++) { uint8_t key[6]; keyOf(1000 + i, key); in.addFav(key, "A favourite with a long name"); }
  EXPECT_EQ(in.num_chans, UI2_MAX_CHANS);
  EXPECT_EQ(in.num_favs, UI2_MAX_FAVS);
  Inbox::Row rows[UI2_MAX_ROWS];
  const int n = in.rows(rows, UI2_MAX_ROWS);
  EXPECT_LE(n, UI2_MAX_ROWS);
  EXPECT_GE(n, UI2_MAX_FAVS + UI2_MAX_CHANS);
  for (int r = 0; r < n; r++) {
    const int kinds = (rows[r].at >= 0) + (rows[r].fav >= 0) + (rows[r].chan >= 0);
    EXPECT_EQ(kinds, 1) << "row " << r;
    if (rows[r].at >= 0) EXPECT_LT(rows[r].at, in.count());
    if (rows[r].fav >= 0) EXPECT_LT(rows[r].fav, in.num_favs);
    if (rows[r].chan >= 0) EXPECT_LT(rows[r].chan, in.num_chans);
  }
  int idx[UI2_INBOX_SIZE];
  EXPECT_LE(in.chats(idx, UI2_INBOX_SIZE), UI2_INBOX_SIZE);
  EXPECT_LE(in.unread(), in.count());
  drawAll(c, in, 1700100000u);
  in.readAll();
  EXPECT_EQ(in.unread(), 0);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// rows() and chats() never write more than they're given room for
TEST(Ui2Hardening, RowsKeepToTheirRoom) {
  Inbox in;
  for (int i = 0; i < UI2_INBOX_SIZE + 3; i++) { uint8_t key[6]; keyOf(i, key); in.add(false, key, "x", "y", i, 0, RECEIVED); }
  for (int i = 0; i < UI2_MAX_CHANS; i++) in.addChannel((uint8_t)i, "c");
  for (int i = 0; i < UI2_MAX_FAVS; i++) { uint8_t key[6]; keyOf(500 + i, key); in.addFav(key, "f"); }
  for (int max = 0; max <= UI2_MAX_ROWS; max++) {
    Inbox::Row rows[UI2_MAX_ROWS + 4];
    for (auto& r : rows) r.at = r.chan = r.fav = 0x5A5A;
    const int n = in.rows(rows, max);
    EXPECT_LE(n, max);
    EXPECT_GE(n, 0);
    for (int k = max; k < UI2_MAX_ROWS + 4; k++) ASSERT_EQ(rows[k].at, 0x5A5A) << "wrote row " << k << " with room for " << max;
    int idx[UI2_INBOX_SIZE + 4];
    for (auto& v : idx) v = -77;
    const int c = in.chats(idx, max < UI2_INBOX_SIZE ? max : UI2_INBOX_SIZE);
    EXPECT_LE(c, max);
    for (int k = c; k < UI2_INBOX_SIZE + 4; k++) ASSERT_EQ(idx[k], -77);
  }
  EXPECT_EQ(in.rows(nullptr, 0), 0);
  EXPECT_EQ(in.rows(nullptr, -5), 0);
}

static MemFile savedInbox(int messages, int learned) {
  Inbox in;
  Replies r;
  for (int i = 0; i < messages; i++) {
    uint8_t key[6];
    keyOf(i % 9, key);
    char t[48];
    snprintf(t, sizeof(t), "message %d at 39.95210,-75.16420", i);
    in.add(i % 4 == 0, key, i % 4 ? "Maya" : "Public", t, 1000 + i, 2, i % 3 == 0 ? SENDING : RECEIVED);
  }
  for (int i = 0; i < learned; i++) { char t[16]; snprintf(t, sizeof(t), "reply %d", i); r.learn(t); }
  MemFile f;
  EXPECT_TRUE(store::save(f, in, r));
  return f;
}

TEST(Ui2Hardening, StoreLoadRejectsWrongHeaders) {
  MemFile good = savedInbox(5, 2);
  auto load = [](MemFile f, Inbox& in, Replies& r) { f.at = 0; return store::load(f, in, r); };
  Inbox in;
  Replies r;
  ASSERT_TRUE(load(good, in, r));
  EXPECT_EQ(in.count(), 5);
  EXPECT_EQ(r.n, 2);
  MemFile bad = good;
  bad.b[0] ^= 1;   // magic
  EXPECT_FALSE(load(bad, in, r));
  bad = good;
  const uint16_t sizes[] = { 0, 1, (uint16_t)(sizeof(Msg) - 1), (uint16_t)(sizeof(Msg) + 1), 0xFFFF };
  for (uint16_t size : sizes) {
    memcpy(bad.b.data() + 4, &size, 2);
    EXPECT_FALSE(load(bad, in, r)) << size;
  }
  bad = good;
  const uint16_t counts[] = { UI2_INBOX_SIZE + 1, 0x7FFF, 0xFFFF };
  for (uint16_t n : counts) {
    memcpy(bad.b.data() + 6, &n, 2);
    EXPECT_FALSE(load(bad, in, r)) << n;
  }
  // more messages than were written: the end comes early
  bad = good;
  const uint16_t more = 6;
  memcpy(bad.b.data() + 6, &more, 2);
  EXPECT_FALSE(load(bad, in, r));
  MemFile empty;
  EXPECT_FALSE(load(empty, in, r));
  // more learned replies than there's room for: the rest is left out
  bad = good;
  bad.b[4 + 2 + 2 + 5 * sizeof(Msg)] = 200;
  for (int i = 0; i < 200 * Replies::LEN; i++) bad.b.push_back((uint8_t)('a' + i % 26));
  Replies many;
  EXPECT_TRUE(load(bad, in, many));
  EXPECT_LE(many.n, +Replies::LEARNED);
  for (int i = 0; i < many.count(); i++) EXPECT_LT(strlen(many.at(i)), (size_t)Replies::LEN);
}

// Cut off anywhere: no crash, and what it loaded is whole
TEST(Ui2Hardening, StoreLoadSurvivesBeingCutAnywhere) {
  const int clips = clipped;
  MemFile good = savedInbox(UI2_INBOX_SIZE, Replies::LEARNED);
  MapCanvas c;
  for (size_t len = 0; len <= good.b.size(); len++) {
    MemFile cut;
    cut.b.assign(good.b.begin(), good.b.begin() + len);
    Inbox in;
    Replies r;
    const bool ok = store::load(cut, in, r);
    if (!ok) in.clear();   // as UITask does
    EXPECT_LE(in.count(), UI2_INBOX_SIZE);
    EXPECT_LE(r.n, +Replies::LEARNED);
    if (len % 97 == 0) drawAll(c, in, 5000);
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// A file of any bytes, behind a header that looks right: whatever the fields say, it draws and nothing breaks
TEST(Ui2Hardening, StoreLoadSurvivesAnyBytes) {
  const int clips = clipped;
  MapCanvas c;
  Rng rng(42);
  Here here;
  here.valid = true; here.lat = 39.95f; here.lon = -75.16f;
  for (int round = 0; round < 300; round++) {
    MemFile f;
    const size_t len = rng.below(3) == 0 ? rng.below(64) : rng.below((int)(8 + 6 * sizeof(Msg) + 300));
    for (size_t i = 0; i < len; i++) f.b.push_back((uint8_t)rng.next());
    if (round % 2) {   // a header that's right
      const uint32_t magic = store::MAGIC;
      const uint16_t size = sizeof(Msg), n = (uint16_t)rng.below(7);
      if (f.b.size() < 8) f.b.resize(8);
      memcpy(f.b.data(), &magic, 4);
      memcpy(f.b.data() + 4, &size, 2);
      memcpy(f.b.data() + 6, &n, 2);
    }
    Inbox in;
    Replies r;
    if (!store::load(f, in, r)) { in.clear(); continue; }
    EXPECT_LE(in.count(), UI2_INBOX_SIZE);
    for (int i = 0; i < in.count(); i++) {
      EXPECT_LT(strlen(in.at(i).name), sizeof(in.at(i).name));
      EXPECT_LT(strlen(in.at(i).text), sizeof(in.at(i).text));
      EXPECT_NE(in.at(i).status, SENDING);
    }
    drawAll(c, in, rng.next(), round % 4 == 1 ? here : Here());
    in.expire(rng.next());
    for (int i = 0; i < r.count(); i++) drawPicker(c, "#test", r, i);
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Names and texts of any kind: too long, every letter there is, UTF-8, bytes that aren't text, nothing at all
TEST(Ui2Hardening, OddNamesAndTextsInTheInbox) {
  const int clips = clipped;
  static const char* const odd[] = {
    "", " ", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW",
    " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~",
    "%s%s%n%d", "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x93\xA1", "\x80\x81\xFE\xFF", "\t\n\r\x01\x7F",
    "Jo: ", ": : : :", "WWWWWWWWWWWWWWWWWWWWWW: hello", "SOS! 89.99999,-179.99999", "-90.00000,180.00000 x",
    "MMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMM",
  };
  const int num = sizeof(odd) / sizeof(odd[0]);
  Inbox in;
  MapCanvas c;
  for (int i = 0; i < num; i++) {
    for (int j = 0; j < num; j += 3) {
      uint8_t key[6];
      keyOf(i, key);
      in.add(i % 2, key, odd[i], odd[j], 1700000000u + i * 60 + j, (uint8_t)j, j % 4 == 0 ? DELIVERED : RECEIVED);
    }
    in.addChannel((uint8_t)(100 + i), odd[i]);
    uint8_t key[6];
    keyOf(300 + i, key);
    in.addFav(key, odd[i]);
  }
  Here here;
  here.valid = true; here.lat = 39.95f; here.lon = -75.16f; here.heading = 10;
  drawAll(c, in, 1700100000u);
  drawAll(c, in, 1700100000u, here);
  for (int i = 0; i < num; i++) {
    Replies r;
    r.learn(odd[i]);
    for (int k = 0; k < r.count(); k++) drawPicker(c, odd[i], r, k);
    drawSending(c, odd[i], odd[(i + 1) % num], 1000, 2500);
    Ring ring;   // the items are always words of ours, only the title is a name
    chatRing(ring, odd[i], i % 2);
    drawRing(c, ring);
    HomeInfo h;   // the date is always made by UITask, short
    h.name = odd[i]; h.fav = odd[(i + 2) % num]; h.date = "Wed 31 Dec"; h.hour = 12; h.batt = 50;
    drawHome(c, h);
    char b[UI2_TEXT_LEN];
    chatTitle(b, sizeof(b), true, odd[i]);
    EXPECT_LT(strlen(b), sizeof(b));
    float lat, lon;
    findPosition(odd[i], lat, lon);
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Waiting for an ACK while millis() wraps: it gives up after its time, not before and not 49 days later
TEST(Ui2Hardening, AckTimeoutAcrossTheMillisWrap) {
  for (uint32_t sent : { 0xFFFFFFFFu - 1000, 0xFFFFFFFFu, 0x7FFFFFFFu, 0u }) {
    Inbox in;
    Msg& m = in.add(false, MAYA, "Maya", "hi", 1, 0xFF, SENDING);
    m.ack = 5;
    m.ack_until = sent + 30000;
    EXPECT_FALSE(in.expire(sent)) << sent;
    EXPECT_FALSE(in.expire(sent + 29999)) << sent;
    EXPECT_TRUE(in.expire(sent + 30000)) << sent;
    EXPECT_EQ(in.at(0).status, NO_ACK);
  }
}

// The battery over the wrap of millis(): no gap, no jump, the same as anywhere else
TEST(Ui2Hardening, BatteryAcrossTheMillisWrap) {
  for (uint32_t start : { 1000u, 0xFFFFFFFFu - 1800000u }) {
    Battery b;
    uint32_t ms = start, secs = 1700000000u;
    float v = 3950;
    for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v -= 0.05f; b.tick(ms, secs, (int)v, false); }
    EXPECT_EQ(b.state, Battery::DRAINING) << start;
    EXPECT_GE(b.n, Battery::N - 1) << start;
    EXPECT_LT(b.rate(), -1) << start;
    EXPECT_GT(b.hoursLeft(), 1) << start;
    EXPECT_GE(b.long_n, 3) << start;
    MapCanvas c;
    for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, secs);
  }
}

// RTC jumps while charging and draining (set from the app or GPS): it goes on, and draws
TEST(Ui2Hardening, BatteryWithRtcJumps) {
  const int clips = clipped;
  static const uint32_t jumps[] = { 0, 1700000000u, 1000, 1700000000u + 366u * 86400u, 0xFFFFFFF0u, 5 };
  Battery b;
  uint32_t ms = 1000;
  float v = 3700;
  for (int j = 0; j < 6; j++) {
    uint32_t secs = jumps[j];
    for (int i = 0; i < 12 * 20; i++) {
      ms += 5000; secs += 5;
      v += j % 2 ? -0.1f : 0.4f;
      if (v > 4190) v = 4190;
      b.tick(ms, secs, (int)v, j % 2 == 0);
    }
    MapCanvas c;
    for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, secs);
  }
  EXPECT_LE(b.num_charges, +Battery::CHARGES);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// ---- the time

TEST(Ui2Time, AutoZoneAnywhere) {
  const uint32_t times[] = { 0, 1766318400u, 1752580800u, 0xFFFFFFFFu };
  for (uint32_t t : times) {
    for (float lat = -90; lat <= 90; lat += 7.5f) {
      for (float lon = -180; lon <= 180; lon += 2.5f) {
        const float z = autoZone(lat, lon, t);
        ASSERT_GE(z, -12) << lat << "," << lon;
        ASSERT_LE(z, 14) << lat << "," << lon;
        ASSERT_EQ(z, (int)z);
        // the zone of the longitude, give or take summer time and the zones of Europe
        ASSERT_LE(fabsf(z - lon / 15), 3.6f) << lat << "," << lon << " at " << t;
      }
    }
  }
  EXPECT_EQ(autoZone(0, 180, 1766318400u), 12);
  EXPECT_EQ(autoZone(0, -180, 1766318400u), -12);
  EXPECT_EQ(autoZone(90, 0, 1766318400u), 0);
  EXPECT_EQ(autoZone(-90, 0, 1752580800u), 0);
  EXPECT_EQ(autoZone(0, 179.9f, 1766318400u), 12);
  EXPECT_EQ(autoZone(0, -179.9f, 1766318400u), -12);
}

// Around new year, in places with summer time, it's always winter: 31 Dec 23:59:59 and 1 Jan 00:00 in UTC
// and in local time, for many years
TEST(Ui2Time, AutoZoneAtTheTurnOfTheYear) {
  struct Place { float lat, lon; int winter; } places[] = { { 39.95f, -75.16f, -5 }, { 34.05f, -118.24f, -8 }, { 51.5f, -0.12f, 0 },
                                                           { 48.86f, 2.35f, 1 }, { 60.17f, 24.94f, 2 }, { 41.88f, -87.63f, -6 } };
  for (int y = 1971; y <= 2105; y++) {
    const int64_t midnight = (int64_t)daysFromCivil(y, 1, 1) * 86400;
    for (const Place& p : places) {
      for (int64_t d : { -3600 * 14, -86400, -1, 0, 1, 3600 * 14, 86400 }) {
        const int64_t t = midnight + d;
        if (t < 0 || t > 0xFFFFFFFFLL) continue;
        ASSERT_EQ(autoZone(p.lat, p.lon, (uint32_t)t), p.winter) << y << " " << d << " at " << p.lat << "," << p.lon;
      }
    }
    // and in the middle of July, summer time
    const uint32_t july = (uint32_t)((int64_t)daysFromCivil(y, 7, 15) * 86400 + 43200);
    ASSERT_EQ(autoZone(39.95f, -75.16f, july), -4) << y;
    ASSERT_EQ(autoZone(48.86f, 2.35f, july), 2) << y;
  }
}

TEST(Ui2Time, ClockTextAtEveryMinute) {
  const int clips = clipped;
  MapCanvas c;
  Status st;
  for (int h12 = 0; h12 < 2; h12++) {
    for (int hour = 0; hour < 24; hour++) {
      for (int minute = 0; minute < 60; minute++) {
        char b[10];   // as big as UITask has it
        clockText(b, sizeof(b), hour, minute, h12);
        const size_t len = strlen(b);
        if (h12) {
          ASSERT_TRUE(len == 6 || len == 7) << b;
          const int shown = atoi(b);
          ASSERT_EQ(shown, hour % 12 ? hour % 12 : 12) << b;
          ASSERT_STREQ(b + len - 2, hour < 12 ? "am" : "pm") << b;
          ASSERT_EQ(atoi(strchr(b, ':') + 1), minute) << b;
        } else {
          ASSERT_EQ(len, 5u) << b;
          ASSERT_EQ(atoi(b), hour);
          ASSERT_EQ(atoi(b + 3), minute);
        }
        if (minute % 7 == 0 || minute == 59) {
          HomeInfo h;
          h.hour = hour; h.minute = minute; h.h12 = h12; h.date = "Wed 31 Dec"; h.batt = 100; h.name = "WWWWWWWWWWWWWWWWWWWW";
          h.gps = h.ble = h.quiet = true;
          drawHome(c, h);
          st.clock = b; st.date = "Wed 31 Dec";
          drawStatus(c, st);
        }
      }
    }
  }
  char small[4];
  clockText(small, sizeof(small), 12, 59, true);   // cut, not past the end
  EXPECT_EQ(strlen(small), 3u);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// ---- found by the tests above, fixed. See test/HARDENING_FINDINGS.md

// Distance and direction to a position across the date line: the short way round, not 40000 km the other way.
// And far away, along the great circle: never more than half the earth
TEST(Ui2Hardening, VectorToAcrossTheDateLine) {
  Here h;
  h.valid = true; h.lat = 0; h.lon = 179.99f;
  float km, deg;
  vectorTo(h, 0, -179.99f, km, deg);
  EXPECT_NEAR(km, 2.2f, 0.2f);
  EXPECT_NEAR(deg, 90, 5);
  h.lon = -179.99f;
  vectorTo(h, 0, 179.99f, km, deg);
  EXPECT_NEAR(km, 2.2f, 0.2f);
  EXPECT_NEAR(deg, -90, 5);
  h.lat = 39.95f; h.lon = -75.16f;   // Philadelphia
  vectorTo(h, 51.5f, -0.12f, km, deg);   // London: 5700 km, setting off to the north east
  EXPECT_NEAR(km, 5700, 60);
  EXPECT_NEAR(deg, 51, 3);
  vectorTo(h, -39.95f, 104.84f, km, deg);   // the far side of the earth
  EXPECT_NEAR(km, 20015, 30);
  for (float lat = -90; lat <= 90; lat += 15) {
    for (float lon = -180; lon <= 180; lon += 10) {
      vectorTo(h, lat, lon, km, deg);
      ASSERT_LE(km, 20016) << lat << "," << lon;
      ASSERT_LE(fabsf(deg), 180) << lat << "," << lon;
    }
  }
}

// The charge that was going on when the RTC got set (from the app or GPS, after starting with no time) goes on.
// Its length is counted in millis, so it doesn't jump by years with the RTC
TEST(Ui2Hardening, ChargeLengthAfterTheRtcIsSet) {
  Battery b;
  uint32_t ms = 1000, secs = 0;   // no time yet
  float v = 3700;
  for (int i = 0; i < 12 * 60; i++) {   // an hour on USB, the time set half way
    ms += 5000; secs += 5;
    if (i == 12 * 30) secs = 1700000000u;
    v += 0.3f;
    b.tick(ms, secs, (int)v, true);
  }
  ASSERT_GE(b.num_charges, 1);
  EXPECT_LE(b.charges[0].minutes, 65) << "an hour of charging";
  EXPECT_GE(b.charges[0].minutes, 55) << "an hour of charging";
  EXPECT_NEAR((double)b.charges[0].start, 1700000000.0 - 30 * 60, 120) << "started half an hour before the time was set";
}

// The graph of the last half hour has the change in mV beside it, right of the graph: it fits, with or without
// the unit. An hour of ordinary use (36 mV down), then fast charging
TEST(Ui2Hardening, BatteryGraphLabelsFit) {
  const int clips = clipped;
  Battery b;
  uint32_t ms = 1000, secs = 1700000000u;
  float v = 3950;
  for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v -= 0.05f; b.tick(ms, secs, (int)v, false); }
  MapCanvas c;
  for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, secs);
  for (int i = 0; i < 12 * 60; i++) { ms += 5000; secs += 5; v += 0.5f; b.tick(ms, secs, (int)v, true); }   // charging fast
  for (int p = 0; p < 4; p++) drawBattery(c, b, p, ms, secs);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// Text at the left edge is moved right by leftPad() when its first glyph reaches left of its spot ("t" in bold,
// "j" and "y" in the small font). That's the first glyph drawn, after bytes the fonts don't have (an emoji), and
// the name on the home screen gets it too
TEST(Ui2Hardening, NamesAtTheLeftEdgeStayWhole) {
  const int clips = clipped;
  MapCanvas c;
  Inbox in;
  in.add(false, MAYA, "\xF0\x9F\x8C\xB2tom", "hi", 1, 2, RECEIVED);   // a tree, then "tom"
  drawChat(c, in, in.at(0), 0, 10);
  EXPECT_EQ(clips, clipped) << "chat header";
  HomeInfo h;
  h.name = "yellow-1"; h.hour = 9; h.batt = 50;
  drawHome(c, h);
  EXPECT_EQ(clips, clipped) << "home screen";
}

// Moscow and Minsk are 3 hours ahead all year, without summer time, though they're in the box for Europe.
// Their neighbours to the west keep Eastern European time, with summer time
TEST(Ui2Time, ZoneOfMoscowAndMinsk) {
  const uint32_t winter = 1766318400UL, summer = 1752580800UL;
  EXPECT_EQ(autoZone(55.75f, 37.62f, winter), 3);   // Moscow
  EXPECT_EQ(autoZone(55.75f, 37.62f, summer), 3);
  EXPECT_EQ(autoZone(53.9f, 27.57f, winter), 3);    // Minsk
  EXPECT_EQ(autoZone(53.9f, 27.57f, summer), 3);
  const float east[][2] = { { 60.17f, 24.94f }, { 62.6f, 29.76f }, { 59.44f, 24.75f }, { 59.38f, 28.19f }, { 56.95f, 24.1f },
                            { 55.87f, 26.53f }, { 54.69f, 25.28f }, { 50.45f, 30.52f }, { 49.84f, 24.03f }, { 49.99f, 36.23f } };
  for (const auto& p : east) {   // Helsinki, Joensuu, Tallinn, Narva, Riga, Daugavpils, Vilnius, Kyiv, Lviv, Kharkiv
    EXPECT_EQ(autoZone(p[0], p[1], winter), 2) << p[0] << "," << p[1];
    EXPECT_EQ(autoZone(p[0], p[1], summer), 3) << p[0] << "," << p[1];
  }
}

// ---- the status screen's second page: uptime, how busy the channel is, our airtime

// At boot there's no history: nothing made up, and "-" until there are 10 s to go by
TEST(Ui2Air, AtBoot) {
  AirLog a;
  EXPECT_EQ(a.busy(), -1);
  EXPECT_EQ(a.txHour(), 0u);
  EXPECT_EQ(a.upSecs(), 0u);
  a.tick(3500, 0, 0);   // the first sample, 3.5 s after boot
  EXPECT_EQ(a.upSecs(), 3u);
  EXPECT_EQ(a.busy(), -1);
  a.tick(3900, 100, 0);   // under a second: not taken yet
  EXPECT_EQ(a.part_ms, 0u);
  a.tick(9000, 500, 0);
  EXPECT_EQ(a.busy(), -1);   // 5.5 s
  a.tick(13500, 1000, 0);
  EXPECT_EQ(a.busy(), 100);   // 1 s in 10 s: 10.0 %
  EXPECT_EQ(a.upSecs(), 13u);
  EXPECT_EQ(a.n, 0);
}

// Idle, busy and fuller than full; the hour of transmit time adds up and forgets what's older
TEST(Ui2Air, IdleBusyAndOurs) {
  AirLog idle;
  uint32_t ms = 0, rx = 0, tx = 0;
  idle.tick(ms, 0, 0);
  for (int t = 0; t < 900; t++) idle.tick(ms += 1000, 0, 0);
  EXPECT_EQ(idle.busy(), 0);
  EXPECT_EQ(idle.txHour(), 0u);
  EXPECT_EQ(idle.n, 15);

  AirLog busy;
  ms = 0;
  busy.tick(ms, rx, tx);
  for (int t = 0; t < 1200; t++) { rx += 500; busy.tick(ms += 1000, rx, tx); }   // half of every second
  EXPECT_EQ(busy.busy(), 500);
  for (int t = 0; t < 1200; t++) { rx += 900; tx += 400; busy.tick(ms += 1000, rx, tx); }   // more than the time there is
  EXPECT_EQ(busy.busy(), 1000);
  for (int i = 0; i < busy.n; i++) { EXPECT_LE(busy.rx[i], 60000); EXPECT_LE(busy.tx[i], 60000); }

  AirLog ours;   // 1 s each minute for an hour and a half: the last hour holds 60 of them, give or take the one going on
  ms = 0; tx = 0;
  ours.tick(ms, 0, tx);
  for (int t = 1; t <= 90 * 60; t++) { if (t % 60 == 30) tx += 1000; ours.tick(ms += 1000, 0, tx); }
  EXPECT_GE(ours.txHour(), 59000u);
  EXPECT_LE(ours.txHour(), 60000u);
  EXPECT_EQ(ours.n, AirLog::MINUTES);
}

// millis() and the mesh's running totals wrap: uptime goes on past 49 days, nothing jumps
TEST(Ui2Air, AcrossTheWrap) {
  AirLog a;
  uint32_t ms = 0xFFFFFFFFu - 300000, rx = 0xFFFFFFFFu - 20000, tx = 0xFFFFFFFFu - 500;
  a.tick(ms, rx, tx);
  for (int t = 0; t < 900; t++) { ms += 1000; rx += 100; tx += 10; a.tick(ms, rx, tx); }
  EXPECT_LT(ms, 1000000u);   // it did wrap
  EXPECT_EQ(a.busy(), 110);
  EXPECT_NEAR((double)a.txHour(), 9000, 10);
  EXPECT_EQ(a.upSecs(), (0xFFFFFFFFu - 300000) / 1000 + 900);
  AirLog up;   // a sample a minute for 60 days
  ms = 0;
  up.tick(0, 0, 0);
  for (int m = 0; m < 60 * 24 * 60; m++) up.tick(ms += 60000, 0, 0);
  EXPECT_EQ(up.upSecs(), 60u * 86400);
  char b[16];
  uptimeText(b, sizeof(b), up.upSecs());
  EXPECT_STREQ(b, "60d 0h");
  AirLog gap;   // the loop stalled for two hours: no hang, and the hour is all quiet
  gap.tick(0, 0, 0);
  gap.tick(1000, 50000, 0);
  gap.tick(1000 + 7200000, 50000, 0);
  EXPECT_EQ(gap.n, AirLog::MINUTES);
  EXPECT_LT(gap.busy(), 20);
}

TEST(Ui2Air, Texts) {
  char b[16];
  uptimeText(b, sizeof(b), 42); EXPECT_STREQ(b, "42s");
  uptimeText(b, sizeof(b), 59 * 60 + 59); EXPECT_STREQ(b, "59m");
  uptimeText(b, sizeof(b), 5 * 3600 + 12 * 60); EXPECT_STREQ(b, "5h 12m");
  uptimeText(b, sizeof(b), 3 * 86400 + 4 * 3600 + 59 * 60); EXPECT_STREQ(b, "3d 4h");
  uptimeText(b, sizeof(b), 0xFFFFFFFFu); EXPECT_STREQ(b, "49710d 6h");
}

// Both pages draw on the screen: no log, a new one, idle, very busy, and the most there can be
TEST(Ui2Air, PagesStayOnTheScreen) {
  const int clips = clipped;
  MapCanvas c;
  Status s;
  s.page = 1;
  drawStatus(c, s);   // no log at all
  AirLog a;
  s.air = &a;
  drawStatus(c, s);
  a.tick(2000, 0, 0);
  drawStatus(c, s);
  uint32_t ms = 2000, rx = 0, tx = 0;
  for (int t = 0; t < 3600; t++) { a.tick(ms += 1000, rx, tx); }
  drawStatus(c, s);
  int lit = 0;
  for (int x = 0; x < 128; x++) lit += c.get(x, 62);
  EXPECT_EQ(lit, 0) << "idle: no bars";
  for (int t = 0; t < 3700; t++) { rx += t % 3 ? 2000 : 0; tx += 99; a.tick(ms += 1000, rx, tx); }
  drawStatus(c, s);
  lit = 0;
  for (int x = 8; x < 128; x++) lit += c.get(x, 43);
  EXPECT_GT(lit, 100) << "full bars";
  a.up_ms = 0xFFFFFFFFFFull;
  drawStatus(c, s);
  s.page = 0;
  drawStatus(c, s);
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

// The trace tool's title, a long name, is cut to what's left of the round-trip time, and doesn't run under it
TEST(Ui2Hardening, RouteTitleLeavesTheTime) {
  const int clips = clipped;
  const char* nm[3] = { "North Hill Repeater", "x", "y" };
  const char* titles[] = { "North Hill Repeater", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "Bob", "" };
  for (const char* title : titles) {
    for (int state = 0; state < 3; state++) {
      Route ro;
      uint8_t p[2] = { 1, 2 };
      ro.sent(5, p, 2, 1000, 5000);
      if (state == 1) { int8_t sn[2] = { 20, -8 }; ro.answer(5, (const uint8_t*)sn, 2, 3, 99999); }
      if (state == 2) ro.timedOut(999999);
      MapCanvas c, r;
      r.clear();
      drawRoute(c, ro, title, nm, 1000 + 123456);
      char right[16];
      if (state == 0) snprintf(right, sizeof(right), "123s");
      else if (state == 1) snprintf(right, sizeof(right), "%lums", (unsigned long)ro.rtt_ms);
      else snprintf(right, sizeof(right), "no answer");
      r.textRight(font_small, 127, 8, right);
      int left = 128;
      for (int y = 0; y < 10; y++) for (int x = 0; x < 128; x++) if (r.get(x, y) && x < left) left = x;
      for (int y = 0; y < 10; y++)
        for (int x = left - 2; x < 128; x++) ASSERT_EQ(c.get(x, y), r.get(x, y)) << title << " " << state << " at " << x << "," << y;
    }
  }
  EXPECT_EQ(clips, clipped) << "text off the screen";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  MapCanvas::clipHook() = &onClip;
  const int r = RUN_ALL_TESTS();
  if (clipped) fprintf(stderr, "%d texts ran off the screen\n", clipped);
  return r ? r : clipped ? 1 : 0;
}
