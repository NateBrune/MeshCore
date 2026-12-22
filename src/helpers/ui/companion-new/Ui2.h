#pragma once

// MeshCore 2.0 style screens for monochrome displays of 128 x 64 pixels: home glance, action ring,
// inbox, conversation with reply chips, quick replies and SOS. Everything here is drawn on a MapCanvas
// and has no hardware or mesh dependencies, so it can be tested on a PC. UITask feeds it and sends.
//
// Input grammar, the same on every screen:
//   NEXT  = button press, or double tap on the case
//   ACT   = long press, or triple tap
//   BACK  = double press, or wait: every screen here goes back by itself after a while

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <ctype.h>
#include "MapCanvas.h"
#include "Motion.h"

namespace ui2 {

#ifndef UI2_INBOX_SIZE
  #define UI2_INBOX_SIZE 40
#endif
#define UI2_TEXT_LEN 150   // channel messages are "name: text"
#define UI2_MAX_CHANS 12
#define UI2_MAX_FAVS 12   // favourite contacts, marked in the app: they can be written to first

// ---------------------------------------------------------------- inbox

enum MsgStatus : uint8_t { RECEIVED, SENDING, DELIVERED, NO_ACK, SENT };
enum MsgFlags : uint8_t { MSG_POSITION = 1, MSG_SOS = 2, MSG_HASHED = 4 };

// Finds a position written as "39.95210,-75.16420" (or with a space after the comma) in a text
inline bool findPosition(const char* text, float& lat, float& lon, const char** from = NULL, const char** to = NULL) {
  for (const char* p = text; *p; p++) {
    if (!((*p >= '0' && *p <= '9') || *p == '-')) continue;
    if (p > text && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.' || p[-1] == '-')) continue;   // inside a number
    char* e;
    double a = strtod(p, &e);
    const char* dot = strchr(p, '.');
    if (e == p || !dot || dot > e || e - dot < 4 || *e != ',') continue;   // at least 3 decimals
    const char* q = e + 1;
    while (*q == ' ') q++;
    char* f;
    double b = strtod(q, &f);
    dot = strchr(q, '.');
    if (f == q || !dot || dot > f || f - dot < 4) continue;
    if (a < -90 || a > 90 || b < -180 || b > 180 || (a == 0 && b == 0)) continue;
    lat = (float)a; lon = (float)b;
    if (from) *from = p;
    if (to) *to = f;
    return true;
  }
  return false;
}

struct Msg {
  uint32_t time;       // RTC seconds
  uint32_t ack;        // expected ACK of a direct message from here
  uint32_t ack_until;  // millis, when to give up waiting for it
  uint8_t key[6];      // contact: public key prefix. Channel: key[0] is its index
  uint8_t channel;     // 1 = channel message
  uint8_t hops;        // 0xFF = direct
  uint8_t unread;
  uint8_t status;      // MsgStatus
  uint8_t flags;       // MSG_*
  float lat, lon;      // if MSG_POSITION: a position written in the text
  uint8_t hash[4];     // if MSG_HASHED: of the packet it went out in, the same in its repeats
  uint8_t repeats;     // how often it was heard passed on
  char name[24];
  char text[UI2_TEXT_LEN];

  bool mine() const { return status != RECEIVED; }
  bool sameChat(const Msg& m) const {
    return channel == m.channel && (channel ? key[0] == m.key[0] : memcmp(key, m.key, 6) == 0);
  }
};

class Inbox {
  Msg _m[UI2_INBOX_SIZE];
  int _n = 0, _head = -1;   // _head: newest

public:
  uint16_t changes = 0;     // counts on with every change, so it's known when to keep it
  void clear() { _n = 0; _head = -1; changes++; }
  void push(const Msg& m) {   // as it is, the newest
    _head = (_head + 1) % UI2_INBOX_SIZE;
    if (_n < UI2_INBOX_SIZE) _n++;
    _m[_head] = m;
    changes++;
  }
  int count() const { return _n; }
  Msg& at(int i) { return _m[(_head - i + UI2_INBOX_SIZE) % UI2_INBOX_SIZE]; }   // 0 = newest
  const Msg& at(int i) const { return _m[(_head - i + UI2_INBOX_SIZE) % UI2_INBOX_SIZE]; }

  Msg& add(bool channel, const uint8_t* key, const char* name, const char* text, uint32_t time, uint8_t hops,
           uint8_t status) {
    _head = (_head + 1) % UI2_INBOX_SIZE;
    if (_n < UI2_INBOX_SIZE) _n++;
    Msg& m = _m[_head];
    memset(&m, 0, sizeof(m));
    m.time = time;
    m.channel = channel;
    memcpy(m.key, key, channel ? 1 : 6);
    m.hops = hops;
    m.status = status;
    m.unread = status == RECEIVED;
    strncpy(m.name, name, sizeof(m.name) - 1);
    strncpy(m.text, text, sizeof(m.text) - 1);
    if (findPosition(m.text, m.lat, m.lon)) m.flags |= MSG_POSITION;
    if (status == RECEIVED && strstr(m.text, "SOS!")) m.flags |= MSG_SOS;
    changes++;
    return m;
  }

  int unread() const {
    int k = 0;
    for (int i = 0; i < _n; i++) k += at(i).unread;
    return k;
  }
  void readAll() {
    for (int i = 0; i < _n; i++) if (at(i).unread) { at(i).unread = 0; changes++; }
  }
  void readChat(const Msg& m) {
    for (int i = 0; i < _n; i++) if (at(i).sameChat(m) && at(i).unread) { at(i).unread = 0; changes++; }
  }
  int chatUnread(const Msg& m) const {
    int k = 0;
    for (int i = 0; i < _n; i++) if (at(i).sameChat(m)) k += at(i).unread;
    return k;
  }

  // Conversations, newest first: the index (for at()) of the newest message of each. Returns how many
  int chats(int* idx, int max) const {
    int k = 0;
    for (int i = 0; i < _n && k < max; i++) {
      bool seen = false;
      for (int j = 0; j < k && !seen; j++) seen = at(idx[j]).sameChat(at(i));
      if (!seen) idx[k++] = i;
    }
    return k;
  }
  // The 'n'-th newest message of the conversation of 'm', or -1
  int inChat(const Msg& m, int n) const {
    for (int i = 0; i < _n; i++) {
      if (at(i).sameChat(m) && n-- == 0) return i;
    }
    return -1;
  }
  // The channels that are set up, so they can be opened before anything was said in them
  struct Chan { uint8_t idx; char name[24]; };
  Chan chans[UI2_MAX_CHANS];
  int num_chans = 0;
  void clearChannels() { num_chans = 0; }
  void addChannel(uint8_t idx, const char* name) {
    if (num_chans == UI2_MAX_CHANS) return;
    chans[num_chans].idx = idx;
    strncpy(chans[num_chans].name, name, sizeof(chans[0].name) - 1);
    chans[num_chans].name[sizeof(chans[0].name) - 1] = 0;
    num_chans++;
  }

  // Favourite contacts, so a conversation with them can start here
  struct Fav { uint8_t key[6]; char name[24]; };
  Fav favs[UI2_MAX_FAVS];
  int num_favs = 0;
  void clearFavs() { num_favs = 0; }
  void addFav(const uint8_t* key, const char* name) {
    if (num_favs == UI2_MAX_FAVS) return;
    memcpy(favs[num_favs].key, key, 6);
    strncpy(favs[num_favs].name, name, sizeof(favs[0].name) - 1);
    favs[num_favs].name[sizeof(favs[0].name) - 1] = 0;
    num_favs++;
  }

  // The rows of the inbox: conversations, newest first, then favourites and then channels nothing was said with yet
  struct Row { int16_t at; int16_t chan; int16_t fav; };   // 'at' >= 0: the newest message of a conversation. Else 'fav' or 'chan'
  int rows(Row* out, int max) const {
    int idx[UI2_INBOX_SIZE];
    int n = chats(idx, max < UI2_INBOX_SIZE ? max : UI2_INBOX_SIZE);
    for (int i = 0; i < n; i++) { out[i].at = idx[i]; out[i].chan = out[i].fav = -1; }
    for (int f = 0; f < num_favs && n < max; f++) {
      bool seen = false;
      for (int i = 0; i < _n && !seen; i++) seen = !at(i).channel && memcmp(at(i).key, favs[f].key, 6) == 0;
      if (!seen) { out[n].at = out[n].chan = -1; out[n].fav = f; n++; }
    }
    for (int c = 0; c < num_chans && n < max; c++) {
      bool seen = false;
      for (int i = 0; i < _n && !seen; i++) seen = at(i).channel && at(i).key[0] == chans[c].idx;
      if (!seen) { out[n].at = out[n].fav = -1; out[n].chan = c; n++; }
    }
    return n;
  }
  // A message that stands for the conversation of a row
  Msg chatOf(const Row& r) const {
    if (r.at >= 0) return at(r.at);
    Msg m;
    memset(&m, 0, sizeof(m));
    m.hops = 0xFF;
    if (r.fav >= 0) {
      memcpy(m.key, favs[r.fav].key, 6);
      strncpy(m.name, favs[r.fav].name, sizeof(m.name) - 1);
      return m;
    }
    m.channel = 1;
    m.key[0] = chans[r.chan].idx;
    strncpy(m.name, chans[r.chan].name, sizeof(m.name) - 1);
    return m;
  }
  int chatSize(const Msg& m) const {
    int k = 0;
    for (int i = 0; i < _n; i++) k += at(i).sameChat(m);
    return k;
  }

  // Ours, heard again from a repeater: true if it was one of ours
  bool heardRepeat(const uint8_t* hash) {
    for (int i = 0; i < _n; i++) {
      Msg& m = at(i);
      if ((m.flags & MSG_HASHED) && memcmp(m.hash, hash, 4) == 0) {
        if (m.repeats < 255) m.repeats++;
        changes++;
        return true;
      }
    }
    return false;
  }
  Msg* findAck(uint32_t ack) {
    if (ack == 0) return NULL;
    for (int i = 0; i < _n; i++) if (at(i).status == SENDING && at(i).ack == ack) return &at(i);
    return NULL;
  }
  // Gives up on ACKs that didn't come. Returns true if anything changed
  bool expire(uint32_t now_millis) {
    bool changed = false;
    for (int i = 0; i < _n; i++) {
      Msg& m = at(i);
      if (m.status == SENDING && (int32_t)(now_millis - m.ack_until) >= 0) { m.status = NO_ACK; changed = true; }
    }
    return changed;
  }
};

// ---------------------------------------------------------------- quick replies

static const char* const FIXED_REPLIES[] = {
  "OK", "Test", "Thanks!", "Sorry!", "On my way", "Where are you?", "Wait 5 min", "Yes", "No", "Call me", "At camp",
  "Running late", "All good"
};
static const int NUM_FIXED_REPLIES = sizeof(FIXED_REPLIES) / sizeof(FIXED_REPLIES[0]);

inline bool sameText(const char* a, const char* b) {   // case aside
  for (; *a && *b; a++, b++) if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
  return *a == *b;
}

// The quick replies: Type..., then what was sent lately (from here or the app), then the usual ones, then Back
class Replies {
public:
  enum { LEARNED = 5, LEN = 32 };
  char learned[LEARNED][LEN];
  int n = 0;

  Replies() { memset(learned, 0, sizeof(learned)); }
  void learn(const char* t) {
    while (*t == ' ') t++;
    int len = (int)strlen(t);
    while (len > 0 && t[len - 1] == ' ') len--;
    if (len == 0 || len >= LEN) return;   // long ones aren't quick
    char s[LEN];
    memcpy(s, t, len);
    s[len] = 0;
    float lat, lon;
    if (strchr(s, '\n') || strstr(s, "SOS") || findPosition(s, lat, lon)) return;   // made for the moment
    for (int i = 0; i < NUM_FIXED_REPLIES; i++) if (sameText(s, FIXED_REPLIES[i])) return;
    int at = 0;
    while (at < n && !sameText(learned[at], s)) at++;
    if (at == n) {
      if (n < LEARNED) n++;
      at = n - 1;
    }
    for (int i = at; i > 0; i--) memcpy(learned[i], learned[i - 1], LEN);
    memcpy(learned[0], s, LEN);
  }
  int count() const { return 1 + n + NUM_FIXED_REPLIES + 1; }
  const char* at(int i) const {
    if (i <= 0) return "Type...";
    if (i <= n) return learned[i - 1];
    i -= 1 + n;
    return i < NUM_FIXED_REPLIES ? FIXED_REPLIES[i] : "Back";
  }
  bool isType(int i) const { return i == 0; }
  bool isBack(int i) const { return i == count() - 1; }
};

// The inbox and the learned replies, as kept in flash, so they last past a restart.
// W and R have write(const void*, size_t) and read(void*, size_t), returning how much went
namespace store {
  static const uint32_t MAGIC = 0x31324955;   // "UI21"
  template <class W> bool save(W& w, const Inbox& in, const Replies& r) {
    const uint32_t magic = MAGIC;
    const uint16_t size = sizeof(Msg), n = (uint16_t)in.count();
    bool ok = w.write(&magic, 4) == 4 && w.write(&size, 2) == 2 && w.write(&n, 2) == 2;
    for (int i = n - 1; ok && i >= 0; i--) ok = w.write(&in.at(i), sizeof(Msg)) == sizeof(Msg);   // the oldest first
    const uint8_t rn = (uint8_t)r.n;
    ok = ok && w.write(&rn, 1) == 1;
    for (int i = 0; ok && i < rn; i++) ok = w.write(r.learned[i], Replies::LEN) == Replies::LEN;
    return ok;
  }
  template <class R> bool load(R& rd, Inbox& in, Replies& r) {
    uint32_t magic = 0;
    uint16_t size = 0, n = 0;
    if (rd.read(&magic, 4) != 4 || magic != MAGIC || rd.read(&size, 2) != 2 || size != sizeof(Msg)
        || rd.read(&n, 2) != 2 || n > UI2_INBOX_SIZE) return false;   // another version: starts empty
    in.clear();
    for (int i = 0; i < n; i++) {
      Msg m;
      if (rd.read(&m, sizeof(Msg)) != sizeof(Msg)) return false;
      m.name[sizeof(m.name) - 1] = 0;
      m.text[sizeof(m.text) - 1] = 0;
      if (m.status == SENDING) m.status = NO_ACK;   // the wait for it ended with the restart
      m.ack_until = 0;
      in.push(m);
    }
    uint8_t rn = 0;
    if (rd.read(&rn, 1) != 1) return true;
    r.n = 0;
    for (int i = 0; i < rn && i < Replies::LEARNED; i++) {
      char t[Replies::LEN];
      if (rd.read(t, Replies::LEN) != Replies::LEN) break;
      t[Replies::LEN - 1] = 0;
      memcpy(r.learned[r.n++], t, Replies::LEN);
    }
    return true;
  }
}

// "My position 39.95210,-75.16420"
inline void positionText(char* s, size_t size, const char* prefix, double lat, double lon) {
  snprintf(s, size, "%s %.5f,%.5f", prefix, lat, lon);
}

// ---------------------------------------------------------------- SOS

// The text of a message as shown: without a position in it, which gets its own line
inline void shownText(const Msg& m, char* out, size_t size) {
  float lat, lon;
  const char *a, *b;
  if ((m.flags & MSG_POSITION) && findPosition(m.text, lat, lon, &a, &b)) {
    while (a > m.text && (a[-1] == ' ' || a[-1] == ':')) a--;
    while (*b == ' ' || *b == '.') b++;
    size_t n = a - m.text;
    if (n >= size) n = size - 1;
    memcpy(out, m.text, n);
    out[n] = 0;
    size_t k = n;
    if (*b && k && k + 1 < size) out[k++] = ' ';
    size_t rest = strlen(b);
    if (rest > size - 1 - k) rest = size - 1 - k;
    memcpy(out + k, b, rest);
    out[k + rest] = 0;
    if (!out[0]) snprintf(out, size, "Shared a spot");
  } else {
    snprintf(out, size, "%s", m.text);
  }
}

// Channel messages are "Name: text". Returns the length of the name, 0 if there is none
inline int senderLength(const char* text) {
  if (!text[0]) return 0;
  for (int i = 1; i < 24 && text[i]; i++) {
    if (text[i] == ':' && text[i + 1] == ' ') return i;
  }
  return 0;
}

struct Sos {
  enum State : uint8_t { OFF, COUNTDOWN, ON };
  static const uint32_t COUNTDOWN_MILLIS = 5000, REPEAT_MILLIS = 120000;
  State state = OFF;
  uint32_t t0 = 0, next = 0;
  int sent = 0;

  void start(uint32_t now) { state = COUNTDOWN; t0 = now; sent = 0; }
  void stop() { state = OFF; }
  uint32_t millisLeft(uint32_t now) const {   // of the countdown
    const uint32_t t = now - t0;
    return state == COUNTDOWN && t < COUNTDOWN_MILLIS ? COUNTDOWN_MILLIS - t : 0;
  }
  int secondsLeft(uint32_t now) const {   // of the countdown
    int s = (int)((COUNTDOWN_MILLIS - (now - t0) + 999) / 1000);
    return s < 0 ? 0 : s;
  }
  int secondsToNext(uint32_t now) const { return (int32_t)(next - now) > 0 ? (next - now + 999) / 1000 : 0; }
  // True when it's time to send it (again)
  bool due(uint32_t now) {
    if (state == COUNTDOWN && now - t0 >= COUNTDOWN_MILLIS) { state = ON; next = now; }
    if (state == ON && (int32_t)(now - next) >= 0) {
      next = now + REPEAT_MILLIS;
      sent++;
      return true;
    }
    return false;
  }
};

// ---------------------------------------------------------------- action ring

struct Ring {
  enum { MAX = 4 };
  const char* title = "";
  const char* items[MAX];
  uint8_t ids[MAX];   // what each item does, for the caller
  uint8_t n = 0, sel = 0;

  void clear(const char* t) { title = t; n = 0; sel = 0; }
  void add(const char* item, uint8_t id) {
    if (n < MAX) { items[n] = item; ids[n++] = id; }
  }
  void next() { if (n) sel = (sel + 1) % n; }
  uint8_t chosen() const { return ids[sel]; }
};

// A conversation's name as shown: a channel with a # in front, if its name hasn't one already ("#test")
inline void chatTitle(char* b, size_t size, bool channel, const char* name) {
  snprintf(b, size, "%s%s", channel && name[0] != '#' ? "#" : "", name);
}

// ---------------------------------------------------------------- drawing helpers

inline void textClear(MapCanvas& c, const MapFont& f, int x, int y, const char* s) { c.text(f, x, y, s, MapCanvas::CLEAR); }

// Text that fits in 'w' pixels, with ".." if cut
inline void fitText(const MapFont& f, char* s, int w) {
  int n = strlen(s);
  if (MapCanvas::textWidth(f, s) <= w) return;
  while (n > 0) {
    s[--n] = 0;
    if (n >= 2) { s[n - 1] = '.'; s[n - 2] = '.'; }
    if (MapCanvas::textWidth(f, s) <= w) return;
    if (n >= 2) { s[n - 1] = 0; s[n - 2] = 0; n -= 2; }
  }
}

// Splits 'text' into lines of at most 'w' pixels, at spaces where it can. Returns how many (at most 'max')
// 'indent' makes the first line shorter, for something in front of it
inline int wrap(const MapFont& f, const char* text, int w, char lines[][40], int max, int indent = 0) {
  int k = 0;
  const char* p = text;
  while (*p && k < max) {
    while (*p == ' ') p++;
    int len = 0, cut = 0;
    char tmp[40];
    const int lw = k == 0 ? w - indent : w;
    while (p[len] && len < 39) {
      tmp[len] = p[len];
      tmp[len + 1] = 0;
      if (MapCanvas::textWidth(f, tmp) > lw) break;
      len++;
      if (p[len] == ' ' || p[len] == 0) cut = len;
    }
    if (len == 0) break;
    if (cut == 0 || p[len] == 0) cut = len;
    memcpy(lines[k], p, cut);
    lines[k][cut] = 0;
    p += cut;
    k++;
  }
  if (*p && k == max && k > 0) {   // more to come: end with ".."
    char* last = lines[k - 1];
    int n = strlen(last);
    while (n > 0 && MapCanvas::textWidth(f, last) + MapCanvas::textWidth(f, "..") > (k == 1 ? w - indent : w)) last[--n] = 0;
    strcat(last, "..");
  }
  return k;
}

inline void age(char* s, size_t size, uint32_t secs) {
  if (secs < 60) snprintf(s, size, "now");
  else if (secs < 3600) snprintf(s, size, "%dm", (int)(secs / 60));
  else if (secs < 86400) snprintf(s, size, "%dh", (int)(secs / 3600));
  else snprintf(s, size, "%dd", (int)(secs / 86400));
}

inline void distance(char* s, size_t size, float km, bool miles) {
  float v = miles ? km / 1.609344f : km;
  const char* u = miles ? "mi" : "km";
  if (v < 0.1f) {
    if (miles) snprintf(s, size, "%dft", (int)(km * 3280.84f + 0.5f));
    else snprintf(s, size, "%dm", (int)(km * 1000 + 0.5f));
  } else if (v < 10) {
    snprintf(s, size, "%.1f%s", v, u);
  } else {
    snprintf(s, size, "%d%s", (int)(v + 0.5f), u);
  }
}

// ---- the time here

inline int32_t daysFromCivil(int y, int m, int d) {   // days since 1970-01-01
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
inline int32_t nthSunday(int y, int m, int n) {   // the day of it; n = 0: the last one of the month
  if (n == 0) {
    const int32_t last = (m == 12 ? daysFromCivil(y + 1, 1, 1) : daysFromCivil(y, m + 1, 1)) - 1;
    return last - (last + 4) % 7;
  }
  const int32_t first = daysFromCivil(y, m, 1);
  return first + (7 - (first + 4) % 7) % 7 + 7 * (n - 1);
}
// Hours ahead of UTC, from where we are: the zone of the longitude, with the usual exceptions in Europe, and
// summer time as in North America and Europe. Close enough for most places, not for all
inline float autoZone(float lat, float lon, uint32_t utc) {
  int z = (int)lroundf(lon / 15);
  bool us = false, eu = false;
  if (lat > 24 && lon < -52 && lon > -170) {
    us = true;
  } else if (lat > 35 && lat < 72 && lon > -11 && lon < 40) {   // Europe keeps zones of its own
    eu = true;
    if (lon < -6.2f || (lat > 49.9f && lon < 1.8f)) z = 0;   // Portugal, Ireland and Britain
    else if (lon < 22.5f) z = 1;
    else {
      const int a = (int)(lat * 10), o = (int)(lon * 10);   // tenths of a degree, smaller than float compares
      if ((a < 420 && o > 260)                                                  // Turkey
          || (o > 282 && a > 524 && !(a > 604 && o < 316))                    // Russia, not eastern Finland
          || (a > 513 && a < 562 && o > 232 && o < 328 && (a < 539 || o > 268)
              && !(a > 557 && o < 282))) {                                      // Belarus, not Lithuania, Latvia
        z = 3; eu = false;   // all year, without summer time
      } else z = 2;
    }
  }
  if (z < -12) z = -12;
  if (z > 14) z = 14;
  const int32_t days = (int32_t)(utc / 86400);
  int y = 1970 + (int)(days / 365.2425f);
  if (daysFromCivil(y, 1, 1) > days) y--;
  if (daysFromCivil(y + 1, 1, 1) <= days) y++;
  int64_t start = 0, end = 0;
  if (us) {   // 2:00 local, from the second Sunday of March to the first of November
    start = (int64_t)nthSunday(y, 3, 2) * 86400 + 2 * 3600 - z * 3600;
    end = (int64_t)nthSunday(y, 11, 1) * 86400 + 1 * 3600 - z * 3600;
  } else if (eu) {   // 1:00 UTC, from the last Sunday of March to the last of October
    start = (int64_t)nthSunday(y, 3, 0) * 86400 + 3600;
    end = (int64_t)nthSunday(y, 10, 0) * 86400 + 3600;
  }
  return z + ((int64_t)utc >= start && (int64_t)utc < end ? 1 : 0);
}
// 14:05, or 2:05pm
inline void clockText(char* s, size_t size, int hour, int minute, bool h12) {
  if (!h12) { snprintf(s, size, "%02d:%02d", hour, minute); return; }
  snprintf(s, size, "%d:%02d%s", hour % 12 ? hour % 12 : 12, minute, hour < 12 ? "am" : "pm");
}

inline const char* compassPoint(float deg) {
  static const char* const p[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
  int i = (int)floorf((deg + 22.5f) / 45.0f);
  return p[((i % 8) + 8) % 8];
}

// Arrow head pointing to 'deg' (0 = up), with a notch at the back
inline void arrow(MapCanvas& c, float x, float y, float r, float deg, int mode = MapCanvas::SET) {
  float a = deg * 0.0174533f, dx = sinf(a), dy = -cosf(a);   // forward
  float tip[2] = { x + dx * r, y + dy * r }, notch[2] = { x - dx * r * 0.3f, y - dy * r * 0.3f };
  float l[2] = { x - dx * r * 0.8f - dy * r * 0.7f, y - dy * r * 0.8f + dx * r * 0.7f };
  float rt[2] = { x - dx * r * 0.8f + dy * r * 0.7f, y - dy * r * 0.8f - dx * r * 0.7f };
  const float t1[3][2] = { { tip[0], tip[1] }, { l[0], l[1] }, { notch[0], notch[1] } };
  const float t2[3][2] = { { tip[0], tip[1] }, { notch[0], notch[1] }, { rt[0], rt[1] } };
  c.triangle(t1, mode);
  c.triangle(t2, mode);
}

inline void battery(MapCanvas& c, int x, int y, int pct) {   // 12 x 7, right edge at x
  c.rect(x - 12, y, 11, 1); c.rect(x - 12, y + 6, 11, 1);
  c.rect(x - 12, y, 1, 7); c.rect(x - 2, y, 1, 7);
  c.rect(x - 1, y + 2, 1, 3);
  int w = pct < 0 ? 0 : (pct * 7 + 50) / 100;
  if (w > 7) w = 7;
  c.rect(x - 10, y + 2, w, 3);
}

// Header: title left, optional text right, a dotted line under it
inline void header(MapCanvas& c, const char* title, const char* right = NULL) {
  c.text(font_bold, MapCanvas::leftPad(font_bold, title), 8, title);
  if (right) c.textRight(font_small, 127, 8, right);
  for (int x = 0; x < 128; x += 2) c.pixel(x, 10);
}

// Blank above and below the content between the header and the footer, for things that scroll under them
inline void clipContent(MapCanvas& c, int top = 12, int bottom = 52) {
  c.rect(0, 0, MapCanvas::W, top, MapCanvas::CLEAR);
  c.rect(0, bottom + 1, MapCanvas::W, MapCanvas::H - bottom - 1, MapCanvas::CLEAR);
}

// Softens the edges of scrolling content: the rows next to them keep fewer and fewer of their pixels
inline void fadeEdge(MapCanvas& c, int y, int rows, int dir) {   // dir +1: fades out towards y, going up
  for (int i = 0; i < rows; i++) {
    const float keep = (i + 1) / (float)(rows + 1);
    const int yy = y + dir * i;
    for (int x = 0; x < MapCanvas::W; x++) {
      if (!dither(x, yy, keep)) c.pixel(x, yy, MapCanvas::CLEAR);
    }
  }
}

// Dots standing for taps on the case: 2 = double tap, 3 = triple tap. Returns the x after them
inline int tapDots(MapCanvas& c, int x, int y, int taps, int mode = MapCanvas::SET) {
  for (int i = 0; i < taps; i++) { c.rect(x, y, 2, 2, mode); x += 4; }
  return x + 1;
}

// The footer: what taps do here, under a dotted line like the header's. 'two', 'three' or 'middle' may be NULL
inline void hintBar(MapCanvas& c, const char* two, const char* three, const char* middle = NULL) {
  for (int x = 0; x < 128; x += 2) c.pixel(x, 53);
  if (two) {
    int x = tapDots(c, 0, 58, 2);
    c.text(font_small, x, 62, two);
  }
  if (middle) c.textCentered(font_small, 64, 62, middle);
  if (three) {
    int w = MapCanvas::textWidth(font_small, three);
    c.text(font_small, 128 - w, 62, three);
    tapDots(c, 128 - w - 13, 58, 3);
  }
}

// Where something is from here: pin, distance and an arrow. 'heading' < 0: north is up
struct Here {
  bool valid = false;
  float lat = 0, lon = 0;
  float heading = -1;   // degrees
  bool miles = false;
};

// Along the great circle, the short way round (across the date line too): haversine, and the bearing at the start
// in a form that stays accurate over a few metres
inline void vectorTo(const Here& h, float lat, float lon, float& km, float& deg) {
  const float R = 0.0174533f, p1 = h.lat * R, p2 = lat * R;
  float dl = lon - h.lon;
  if (dl > 180) dl -= 360;
  else if (dl < -180) dl += 360;
  dl *= R;
  const float sp = sinf((p2 - p1) / 2), sl = sinf(dl / 2), c1 = cosf(p1), c2 = cosf(p2);
  const float a = sp * sp + c1 * c2 * sl * sl;
  km = 12742 * atan2f(sqrtf(a), sqrtf(a < 1 ? 1 - a : 0));   // atan2f, not asinf: that's already in the firmware
  deg = atan2f(sinf(dl) * c2, sinf(p2 - p1) + 2 * sinf(p1) * c2 * sl * sl) / R;
}

inline int whereLine(MapCanvas& c, int x, int y, const Here& h, float lat, float lon, int mode = MapCanvas::SET) {
  // pin
  c.rect(x + 1, y - 7, 3, 1, mode); c.rect(x, y - 6, 5, 2, mode); c.rect(x + 1, y - 4, 3, 1, mode); c.rect(x + 2, y - 3, 1, 3, mode);
  x += 7;
  if (!h.valid) return c.text(font_small, x, y, "shared a spot", mode);
  float km, deg;
  vectorTo(h, lat, lon, km, deg);
  char b[24];
  distance(b, sizeof(b), km, h.miles);
  x = c.text(font_bold, x, y, b, mode) + 3;
  if (h.heading >= 0) {
    arrow(c, x + 4, y - 4, 4.5f, deg - h.heading, mode);
    return x + 10;
  }
  return c.text(font_small, x, y, compassPoint(deg), mode);
}

// ---------------------------------------------------------------- home glance

struct HomeInfo {
  const char* name = "";
  int hour = -1, minute = 0;    // hour -1: the time isn't known
  bool h12 = false;             // 2:05pm, not 14:05
  const char* date = "";
  int batt = -1;                // percent
  bool gps = false, ble = false, quiet = false;
  int nodes = 0;                // heard in the last day
  int unread = 0;
  const char* fav = NULL;       // closest favorite with a position
  float fav_km = 0, fav_deg = 0;
  bool fav_heading = false;     // fav_deg is relative to where we walk
  bool miles = false;
  int sos = 0;                  // 1 counting down, 2 on
};

inline void drawHome(MapCanvas& c, const HomeInfo& h) {
  c.clear();
  // status line
  char name[24];
  strncpy(name, h.name, sizeof(name) - 1); name[sizeof(name) - 1] = 0;
  fitText(font_small, name, 80);
  c.text(font_small, MapCanvas::leftPad(font_small, name), 8, name);
  battery(c, 127, 1, h.batt);
  int x = 111;
  if (h.gps) { c.rect(x - 4, 1, 4, 4); c.rect(x - 3, 5, 2, 3); x -= 7; }
  if (h.ble) {   // the Bluetooth rune
    const float p[6][2] = { { 0, 3 }, { 4, 6 }, { 2, 8 }, { 2, 0 }, { 4, 2 }, { 0, 5 } };
    for (int i = 0; i < 5; i++) c.line(x - 5 + p[i][0], p[i][1], x - 5 + p[i + 1][0], p[i + 1][1]);
    x -= 8;
  }
  if (h.quiet) { c.rect(x - 5, 4, 5, 1); x -= 7; }

  // clock
  if (h.hour >= 0) {
    char hh[12], mm[12];
    snprintf(hh, sizeof(hh), "%d", h.h12 ? (h.hour % 12 ? h.hour % 12 : 12) : h.hour);
    snprintf(mm, sizeof(mm), "%02d", h.minute);
    int cx = c.text(font_num, 0, 30, hh);
    c.rect(cx + 1, 17, 3, 3); c.rect(cx + 1, 25, 3, 3);
    cx = c.text(font_num, cx + 6, 30, mm);
    if (h.h12) c.text(font_small, cx + 2, 30, h.hour < 12 ? "am" : "pm");
  } else {
    c.text(font_title, 0, 26, "--:--");
  }
  c.textRight(font_small, 127, 20, h.date);
  char b[16];
  if (h.batt >= 0) { snprintf(b, sizeof(b), "%d%%", h.batt); c.textRight(font_small, 127, 30, b); }

  c.rect(0, 35, 128, 1);

  if (h.sos) {   // nothing else matters
    c.rect(0, 38, 128, 26);
    const char* s = h.sos == 1 ? "SOS SOON" : "SOS ON";
    c.text(font_title, 64 - MapCanvas::textWidth(font_title, s) / 2, 56, s, MapCanvas::CLEAR);
    return;
  }

  // tiles, with dotted lines between them
  for (int y = 39; y < 64; y += 2) { c.pixel(40, y); c.pixel(84, y); }
  c.text(font_small, 1, 47, "NODES");
  snprintf(b, sizeof(b), "%d", h.nodes);
  c.text(font_bold, 1, 60, b);

  if (h.unread > 0) {
    c.rect(42, 37, 41, 27);
    textClear(c, font_small, 45, 47, "NEW");
    snprintf(b, sizeof(b), "%d", h.unread);
    textClear(c, font_title, 45, 61, b);
  } else {
    c.text(font_small, 45, 47, "INBOX");
    c.text(font_bold, 45, 60, "0");
  }

  if (h.fav) {
    char fav[16];
    strncpy(fav, h.fav, sizeof(fav) - 1); fav[sizeof(fav) - 1] = 0;
    fitText(font_small, fav, 30);
    c.text(font_small, 87, 47, fav);
    arrow(c, 122, 42, 6, h.fav_deg);
    distance(b, sizeof(b), h.fav_km, h.miles);
    fitText(font_bold, b, 128 - 87);
    c.text(font_bold, 87, 60, b);
  } else {
    c.text(font_small, 87, 47, "FAVS");
    c.text(font_small, 87, 60, "none");
  }
}

// ---------------------------------------------------------------- action ring

// 'turn' is where the pointer is on its way, in quarter turns from the top (it may count past 4).
// 'pop' 0..1 grows the highlight of the choice into place
inline void drawRing(MapCanvas& c, const Ring& r, float turn = -1, float pop = 1) {
  c.clear();
  const int cx = 64, cy = 28, cr = 12;
  c.circle(cx, cy, cr, MapCanvas::SET, 2);
  // in the middle: the first letter of what it's about, like a monogram
  char t[2] = { '?', 0 };
  for (const char* p = r.title; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')) {
      t[0] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
      break;
    }
  }
  c.textCentered(font_title, cx + 1, cy + 6, t);
  // top, right, bottom, left
  for (int i = 0; i < r.n; i++) {
    const char* s = r.items[i];
    int w = MapCanvas::textWidth(font_bold, s), x, y;
    switch (i) {
      case 0: x = cx - w / 2; y = 10; break;
      case 1: x = cx + cr + 7; y = cy + 4; break;
      case 2: x = cx - w / 2; y = 52; break;
      default: x = cx - cr - 7 - w; y = cy + 4; break;
    }
    if (x < 2) x = 2;
    if (x + w > 126) x = 126 - w;
    c.text(font_bold, x, y, s);
    if (i == r.sel) {   // the highlight grows out of its middle
      const float g = 0.55f + 0.45f * (pop < 0 ? 0 : pop > 1 ? 1 : pop);
      const int hw = (int)lroundf((w + 4) * g), hh = (int)lroundf(11 * g);
      c.rect(x + w / 2 - hw / 2, y - 4 - hh / 2, hw, hh, MapCanvas::FLIP);
    }
  }
  // the pointer: a dot on the ring that swings towards the choice
  if (turn < 0) turn = r.sel;
  const float a = turn * 1.5708f;
  const int px = (int)lroundf(cx + cr * sinf(a)), py = (int)lroundf(cy - cr * cosf(a));
  c.disc(px, py, 2.2f);
  // what the taps do, in the corners
  int x = tapDots(c, 0, 58, 2);
  c.text(font_small, x, 62, "move");
  int w = MapCanvas::textWidth(font_small, "pick");
  c.text(font_small, 128 - w, 62, "pick");
  tapDots(c, 128 - w - 13, 58, 3);
}

// ---------------------------------------------------------------- inbox list

#define UI2_MAX_ROWS (UI2_INBOX_SIZE + UI2_MAX_FAVS + UI2_MAX_CHANS)

// 'sel' is the row: 0..rows-1, then "Back"
// 'pos' is where the highlight is on its way to 'sel' (in rows), < 0 if it's there
inline void drawInbox(MapCanvas& c, const Inbox& in, int sel, uint32_t now, float pos = -1) {
  c.clear();
  char b[48];
  Inbox::Row rw[UI2_MAX_ROWS];
  const int n = in.rows(rw, UI2_MAX_ROWS);
  if (pos < 0) pos = sel;
  const int rows = 3, top = 12, rh = 13;
  // the list scrolls just enough to show the highlight, by the pixel
  float first = pos - rows + 1;
  if (first > n + 1 - rows) first = n + 1 - rows;
  if (first < 0) first = 0;
  const bool bar = n + 1 > rows;   // a scrollbar, with "Back" as the last row
  const int rw_w = bar ? 124 : 128;
  for (int row = (int)first; row <= n && row < first + rows + 1; row++) {
    const int y = top + (int)lroundf((row - first) * rh);
    if (row == n) {
      c.text(font_bold, 5, y + 10, "< Back");
      continue;
    }
    const Msg m = in.chatOf(rw[row]);
    if (rw[row].at >= 0 && in.chatUnread(m)) c.rect(1, y + 5, 2, 2);
    chatTitle(b, sizeof(b), m.channel, m.name);
    fitText(font_bold, b, 44);
    int x = c.text(font_bold, 5, y + 10, b) + 4;
    char a[8] = "";
    const bool sos = rw[row].at >= 0 && (m.flags & MSG_SOS);
    if (sos) strcpy(a, "SOS");
    else if (rw[row].at >= 0) age(a, sizeof(a), now > m.time ? now - m.time : 0);
    int aw = MapCanvas::textWidth(sos ? font_bold : font_small, a) + (sos ? 3 : 0);
    if (rw[row].at >= 0) {
      char t[48];
      shownText(m, t, sizeof(t));
      snprintf(b, sizeof(b), "%s%.40s", m.mine() ? "> " : "", t);
    } else {
      snprintf(b, sizeof(b), rw[row].fav >= 0 ? "favourite" : "quiet so far");
    }
    fitText(font_small, b, rw_w - 6 - aw - x);
    c.text(font_small, x, y + 10, b);
    if (sos) {   // a tag that can't be missed
      c.rect(rw_w - 2 - aw, y + 2, aw, 10);
      c.text(font_bold, rw_w - aw, y + 10, a, MapCanvas::CLEAR);
    } else {
      c.text(font_small, rw_w - 2 - aw, y + 10, a);
    }
  }
  // the highlight glides; what's under it turns dark
  c.rect(0, top + (int)lroundf((pos - first) * rh), rw_w, rh, MapCanvas::FLIP);
  clipContent(c, top, top + rows * rh - 1);
  if (n == 0) c.textCentered(font_small, 64, 34, "No messages yet");
  if (bar) {
    for (int y = top; y < top + rows * rh; y += 2) c.pixel(127, y);
    const int h = rows * rh * rows / (n + 1) < 4 ? 4 : rows * rh * rows / (n + 1);
    const int y = top + (int)lroundf((rows * rh - h) * first / (n + 1 - rows));
    c.rect(126, y, 2, h);
  }
  const int unread = in.unread();
  if (unread) snprintf(b, sizeof(b), "%d new", unread); else b[0] = 0;
  header(c, "Inbox", b);
  hintBar(c, "next", sel >= n ? "back" : "open");
}

// ---------------------------------------------------------------- conversation

// What the action ring of a conversation offers
enum ChatAction : uint8_t { CHAT_REPLY, CHAT_OK, CHAT_DONE, CHAT_POS, CHAT_FIND };

// 'find': they can be shown on the map or radar, which then replaces OK (it's the first quick reply too)
inline void chatRing(Ring& r, const char* title, bool find = false) {
  r.clear(title);
  r.add("Reply", CHAT_REPLY);
  if (find) r.add("Find", CHAT_FIND); else r.add("OK", CHAT_OK);
  r.add("Done", CHAT_DONE);
  r.add("+Pos", CHAT_POS);
}

// As the apps say it: sent (nothing heard of it since), repeated (a repeater passed it on: more is
// better), delivered (they acknowledged it)
inline const char* statusText(const Msg& m, char* b, int size) {
  b[0] = 0;
  switch (m.status) {
    case SENDING: case SENT:
      if (m.repeats == 0) snprintf(b, size, "sent");
      else if (m.repeats == 1) snprintf(b, size, "repeated");
      else snprintf(b, size, "repeated %dx", m.repeats);
      break;
    case DELIVERED: snprintf(b, size, "delivered"); break;
    case NO_ACK: snprintf(b, size, m.repeats ? "repeated, no ack" : "not delivered"); break;
    default: break;
  }
  return b;
}

// How a message is laid out in a conversation
struct Bubble {
  char text[UI2_TEXT_LEN];
  char lines[4][40];
  char who[24];      // the sender in a channel, shown in bold in front
  int n, indent, h;  // lines, room for 'who', height without the gap under it
  bool mine, status, where;
};

inline void layout(const Msg& m, const Msg& chat, Bubble& b) {
  b.mine = m.mine();
  char st[24];
  b.status = b.mine && statusText(m, st, sizeof(st))[0];
  b.where = !b.mine && (m.flags & MSG_POSITION);
  shownText(m, b.text, sizeof(b.text));
  b.who[0] = 0;
  const char* body = b.text;
  if (chat.channel && !b.mine) {
    const int l = senderLength(b.text);
    if (l > 0) {
      const int k = l < 23 ? l : 23;
      memcpy(b.who, b.text, k);
      b.who[k] = 0;
      fitText(font_bold, b.who, 60);
      body = b.text + l + 2;
    }
  }
  b.indent = b.who[0] ? MapCanvas::textWidth(font_bold, b.who) + 4 : 0;
  b.n = wrap(font_small, body, b.mine ? 100 : 122, b.lines, 4, b.indent);
  if (b.n == 0) { b.lines[0][0] = 0; b.n = 1; }
  b.h = b.n * 9 + (b.status ? 9 : b.where ? 10 : 0);
}

static const int CHAT_GAP = 4;

// How far the feed moves for message k of the conversation: its height and the gap above it
inline int chatStep(const Inbox& in, const Msg& chat, int k) {
  const int i = in.inChat(chat, k);
  if (i < 0) return 0;
  Bubble b;
  layout(in.at(i), chat, b);
  return b.h + CHAT_GAP;
}

// The conversation of 'chat' as a feed. 'scroll' 0 shows the newest message at the bottom, 1 the one
// before... 'shift' moves it all down by so many pixels, for scrolling and for messages coming in.
// 'focus' is the message the header and footer are about, if not the one at 'scroll'
inline void drawChat(MapCanvas& c, const Inbox& in, const Msg& chat, int scroll, uint32_t now,
                     const Here& here = Here(), int shift = 0, int focus = -1, bool popped = false) {
  c.clear();
  const int total = in.chatSize(chat);
  if (scroll >= total) scroll = total > 0 ? total - 1 : 0;
  if (focus < 0 || focus >= total) focus = scroll;
  if (total == 0) {
    c.textCentered(font_small, 64, 30, chat.channel ? "Nothing said here yet" : "No messages yet");
    const int w = 13 + MapCanvas::textWidth(font_small, "to say something");
    tapDots(c, 64 - w / 2, 38, 3);
    c.text(font_small, 64 - w / 2 + 13, 42, "to say something");
  }
  // messages from the bottom up; they scroll under the header and the footer
  int bottom = 51 + shift;
  Bubble bb;
  for (int k = scroll; bottom > 12; k++) {
    const int i = in.inChat(chat, k);
    if (i < 0) break;
    const Msg& m = in.at(i);
    layout(m, chat, bb);
    const int y = bottom - bb.h;
    if (bb.mine) {
      int w = 0;
      for (int j = 0; j < bb.n; j++) { int lw = MapCanvas::textWidth(font_small, bb.lines[j]); if (lw > w) w = lw; }
      c.rect(124 - w, y, w + 4, bb.n * 9 + 1);
      for (int j = 0; j < bb.n; j++) c.text(font_small, 126 - MapCanvas::textWidth(font_small, bb.lines[j]), y + 8 + j * 9, bb.lines[j], MapCanvas::CLEAR);
      if (bb.status) {
        char stb[24];
        const char* st = statusText(m, stb, sizeof(stb));
        const int sx = 127 - MapCanvas::textWidth(font_small, st), sy = y + bb.n * 9;
        c.text(font_small, sx, sy + 9, st);
        if (m.status == DELIVERED) {   // a tick
          c.line(sx - 8, sy + 5, sx - 6, sy + 7);
          c.line(sx - 6, sy + 7, sx - 2, sy + 3);
        }
      }
    } else {
      c.rect(0, y + 1, (m.flags & MSG_SOS) ? 2 : 1, bb.n * 9 - 1);
      if (bb.who[0]) c.text(font_bold, 4, y + 8, bb.who);
      for (int j = 0; j < bb.n; j++) c.text(font_small, 4 + (j == 0 ? bb.indent : 0), y + 8 + j * 9, bb.lines[j]);
      if (bb.where) whereLine(c, 4, y + bb.n * 9 + 9, here, m.lat, m.lon);
    }
    bottom = y - CHAT_GAP;
  }
  clipContent(c, 12, 52);
  fadeEdge(c, 12, 4, 1);

  // the header: who, and about the message at the bottom: how old, and how far it came
  char b[48];
  chatTitle(b, sizeof(b), chat.channel, chat.name);
  char r[24] = "";
  const int fi = in.inChat(chat, focus);
  if (fi >= 0) {
    const Msg& f = in.at(fi);
    age(r, sizeof(r), now > f.time ? now - f.time : 0);
    size_t l = strlen(r);
    if (!f.mine()) {
      if (f.hops == 0xFF || f.hops == 0) snprintf(r + l, sizeof(r) - l, "  direct");
      else snprintf(r + l, sizeof(r) - l, "  %d hop%s", f.hops, f.hops == 1 ? "" : "s");
    }
  }
  fitText(font_bold, b, 124 - MapCanvas::textWidth(font_small, r));
  header(c, b, r);
  if (fi >= 0 && (in.at(fi).flags & MSG_SOS)) c.rect(0, 0, 128, 10, MapCanvas::FLIP);   // can't be missed

  // where in the feed, and what to do
  if (popped) {   // it came in by itself: two taps put it away
    hintBar(c, "close", "reply");
  } else if (total > 1) {
    snprintf(b, sizeof(b), "%d/%d", focus + 1, total);
    hintBar(c, focus + 1 == total ? "newest" : "older", "reply", b);
  } else {
    hintBar(c, NULL, "reply");
  }
}

// After choosing what to send: a moment to take it back
inline void drawSending(MapCanvas& c, const char* to, const char* text, uint32_t left_ms, uint32_t total_ms) {
  c.clear();
  char b[40];
  snprintf(b, sizeof(b), "To %s", to);
  fitText(font_bold, b, 124);
  header(c, b);
  // the message as it will look
  char lines[3][40];
  int n = wrap(font_small, text, 100, lines, 3);
  int w = 0;
  for (int j = 0; j < n; j++) { int lw = MapCanvas::textWidth(font_small, lines[j]); if (lw > w) w = lw; }
  const int y = 37 - n * 9;
  c.rect(124 - w, y, w + 4, n * 9 + 1);
  for (int j = 0; j < n; j++) c.text(font_small, 126 - MapCanvas::textWidth(font_small, lines[j]), y + 8 + j * 9, lines[j], MapCanvas::CLEAR);
  // what's left of the moment
  if (left_ms > total_ms) left_ms = total_ms;
  snprintf(b, sizeof(b), "Sending in %d", (int)((left_ms + 999) / 1000));
  c.text(font_small, 0, 49, b);
  const int bx = MapCanvas::textWidth(font_small, b) + 6, bw = 128 - bx;
  const int fill = total_ms ? (int)((uint64_t)bw * left_ms / total_ms) : 0;
  for (int x = bx; x < 128; x += 2) c.pixel(x, 46);
  c.rect(bx, 45, fill, 3);
  hintBar(c, "undo", "send");
}

// ---------------------------------------------------------------- quick reply picker

// A wheel of quick replies. 'pos' is where the wheel is on its way to 'sel' (it may count past the end, it wraps)
inline void drawPicker(MapCanvas& c, const char* to, const Replies& replies, int sel, float pos = -1) {
  const int NUM_REPLIES = replies.count();
  c.clear();
  if (pos < 0) pos = sel;
  const int cy = 31, step = 14;
  const int base = (int)floorf(pos + 0.5f);
  for (int d = -3; d <= 3; d++) {
    const int k = base + d;
    const float off = (k - pos) * step;
    const int idx = ((k % NUM_REPLIES) + NUM_REPLIES) % NUM_REPLIES;
    char t[Replies::LEN + 4];
    snprintf(t, sizeof(t), "%s", replies.at(idx));
    if (!(fabsf(k - pos) < 0.5f && MapCanvas::textWidth(font_title, t) <= 114)) fitText(font_small, t, 116);   // all of it is sent
    if (fabsf(k - pos) < 0.5f && MapCanvas::textWidth(font_title, t) <= 114) {
      c.textCentered(font_title, 62, cy + 5 + (int)lroundf(off), t);
    } else {
      c.textCentered(font_small, 62, cy + 4 + (int)lroundf(off), t);
    }
  }
  // the window in the middle, and what's under it turns dark
  clipContent(c, 12, 51);
  fadeEdge(c, 12, 5, 1);
  fadeEdge(c, 51, 5, -1);
  c.rect(3, cy - 8, 118, 17, MapCanvas::FLIP);
  // where in the list
  for (int y = 13; y < 51; y += 2) c.pixel(126, y);
  float at = fmodf(pos, (float)NUM_REPLIES);
  if (at < 0) at += NUM_REPLIES;
  c.rect(125, 13 + (int)lroundf(at * 32 / (NUM_REPLIES - 1 > 0 ? NUM_REPLIES - 1 : 1)), 3, 6);
  char b[40];
  snprintf(b, sizeof(b), "To %s", to);
  fitText(font_bold, b, 124);
  header(c, b);
  hintBar(c, "next", replies.isBack(sel) ? "back" : replies.isType(sel) ? "type" : "send");
}

// ---------------------------------------------------------------- typing with taps

// Words to finish what's being typed, the most used first
static const char* const WORDS[] = {
  "the", "you", "and", "are", "what", "where", "when", "here", "there", "that", "this", "with", "have",
  "just", "good", "going", "back", "home", "now", "later", "soon", "see", "thanks", "okay", "yes", "yeah",
  "sure", "coming", "leaving", "heading", "arrived", "camp", "car", "trail", "meet", "lunch", "dinner",
  "water", "food", "help", "need", "safe", "stuck", "lost", "found", "signal", "mesh", "node", "repeater",
  "test", "testing", "copy", "hello", "hey", "how", "doing", "great", "nice", "cool", "love", "call",
  "tomorrow", "tonight", "today", "morning", "minutes", "hour", "about", "after", "before", "still",
  "almost", "ready", "done", "wait", "waiting", "weather", "rain", "cold", "battery", "charging", "power",
  "antenna", "range", "heard", "hear", "loud", "clear", "radio", "channel", "everyone", "anyone", "please",
  "sorry", "awesome", "right", "left", "summit", "parking", "gate", "road", "bridge", "river", "lake",
  "tent", "fire", "north", "south", "east", "west", "minute", "people", "where's", "i'm", "don't", "can't",
};
static const int NUM_WORDS = sizeof(WORDS) / sizeof(WORDS[0]);

// The letters, the most used first; a space starts the first row
static const char* const KEY_ROWS[] = { " etaoin", "shrdlu", "cmwfgy", "pbvkjx", "qz.,?!'" };
static const int NUM_KEY_ROWS = sizeof(KEY_ROWS) / sizeof(KEY_ROWS[0]);
static const char* const KEY_ACTIONS[] = { "del", "send", "quit" };

// Switch scanning: the highlight moves on by itself, over the rows and then the keys of the row
// picked. Picking ("pick") is the one thing to do; "step" moves on sooner
class Keyboard {
public:
  enum { MAX = 120, MAX_WORDS = 3, LEARNED = 16, ROW_MS = 1000, KEY_MS = 850, FIRST_MS = 450 };
  enum Result { NONE, TYPED, SEND, QUIT };
  enum Kind { WORDS_ROW, LETTERS_ROW, ACTIONS_ROW };

  char text[MAX + 1];
  int len = 0;
  bool in_row = false, paused = false;
  int row = 0, key = 0;
  uint32_t next_at = 0;
  char words[MAX_WORDS][16];
  int num_words = 0;

  Keyboard() { text[0] = 0; num_learned = 0; }

  void begin(uint32_t now) {
    len = 0; text[0] = 0;
    in_row = paused = false;
    row = key = 0; passes = 0;
    suggest();
    next_at = now + ROW_MS + FIRST_MS;
  }
  // Words of others to offer too: names, places. The newest first
  void learn(const char* s) {
    char w[16];
    while (*s) {
      while (*s && !isWordChar(*s)) s++;
      int n = 0;
      while (isWordChar(*s)) { if (n < 15) w[n++] = (char)tolower((unsigned char)*s); s++; }
      w[n] = 0;
      if (n < 3 || n >= 15 || known(w)) continue;
      int at = 0;
      while (at < num_learned && strcmp(learned[at], w) != 0) at++;
      if (at == num_learned && num_learned < LEARNED) num_learned++;
      if (at >= num_learned) at = num_learned - 1;
      for (int i = at; i > 0; i--) strcpy(learned[i], learned[i - 1]);
      strcpy(learned[0], w);
    }
  }

  int rows() const { return (num_words ? 1 : 0) + NUM_KEY_ROWS + 1; }
  Kind kind(int r) const {
    if (num_words && r == 0) return WORDS_ROW;
    return r == rows() - 1 ? ACTIONS_ROW : LETTERS_ROW;
  }
  int letterRow(int r) const { return r - (num_words ? 1 : 0); }
  int keysIn(int r) const {
    switch (kind(r)) {
      case WORDS_ROW: return num_words;
      case ACTIONS_ROW: return 3;
      default: return (int)strlen(KEY_ROWS[letterRow(r)]);
    }
  }
  // What key 'k' of row 'r' shows
  const char* label(int r, int k, char* b) const {
    switch (kind(r)) {
      case WORDS_ROW: return words[k];
      case ACTIONS_ROW: return KEY_ACTIONS[k];
      default: b[0] = KEY_ROWS[letterRow(r)][k]; b[1] = 0; return b;
    }
  }
  bool capital() const {   // the start of the message, or of a sentence
    int i = len;
    while (i > 0 && text[i - 1] == ' ') i--;
    return i == 0 || text[i - 1] == '.' || text[i - 1] == '?' || text[i - 1] == '!';
  }

  // From the loop: true if the highlight moved. 'hold' while taps are being counted, so the pick
  // is what was there when they started
  bool tick(uint32_t now, bool hold) {
    if (hold) { next_at = now + (in_row ? KEY_MS : ROW_MS); return false; }
    if (paused || (int32_t)(now - next_at) < 0) return false;
    advance(now);
    return true;
  }
  void step(uint32_t now) { paused = false; passes = 0; advance(now); }
  // Again from the top, with what was typed
  void resume(uint32_t now) {
    in_row = paused = false;
    row = key = 0; passes = 0;
    suggest();
    next_at = now + ROW_MS + FIRST_MS;
  }
  void clear() { len = 0; text[0] = 0; }

  Result pick(uint32_t now) {
    paused = false; passes = 0;
    if (!in_row) {
      in_row = true; key = 0;
      next_at = now + KEY_MS + FIRST_MS;
      return NONE;
    }
    Result res = TYPED;
    switch (kind(row)) {
      case WORDS_ROW: {
        int start = len;   // over the part already typed
        while (start > 0 && text[start - 1] != ' ') start--;
        const bool cap = start < len && isupper((unsigned char)text[start]);
        len = start;
        for (const char* w = words[key]; *w && len < MAX - 1; w++) {
          const char ch = (cap && len == start) ? (char)toupper((unsigned char)*w) : *w;
          text[len++] = ch;
        }
        text[len++] = ' ';
        text[len] = 0;
        break;
      }
      case ACTIONS_ROW:
        if (key == 0) {   // delete, and stay here for more
          if (len > 0) text[--len] = 0;
          suggest();
          row = rows() - 1;
          next_at = now + KEY_MS + FIRST_MS;
          return TYPED;
        }
        if (key == 1) { if (len == 0) return NONE; learn(text); return SEND; }
        return QUIT;
      default: {
        char ch = KEY_ROWS[letterRow(row)][key];
        if (ch == ' ' && (len == 0 || text[len - 1] == ' ')) { res = NONE; break; }
        if (len < MAX) {
          if (capital() && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
          if ((ch == '.' || ch == ',' || ch == '?' || ch == '!') && len > 0 && text[len - 1] == ' ') len--;   // "ok ." is "ok."
          text[len++] = ch;
          if ((ch == '.' || ch == ',' || ch == '?' || ch == '!') && len < MAX) text[len++] = ' ';   // the next word
          text[len] = 0;
        }
      }
    }
    suggest();
    in_row = false; row = 0; key = 0;
    next_at = now + ROW_MS + FIRST_MS;
    return res;
  }

private:
  char learned[LEARNED][16];
  int num_learned;
  int passes = 0;

  static bool isWordChar(char c) { return isalpha((unsigned char)c) || c == '\''; }
  static bool known(const char* w) {
    for (int i = 0; i < NUM_WORDS; i++) if (strcmp(WORDS[i], w) == 0) return true;
    return false;
  }
  void advance(uint32_t now) {
    if (in_row) {
      if (++key >= keysIn(row)) { in_row = false; key = 0; }   // none of these: back to the rows
      next_at = now + KEY_MS;
    } else {
      if (++row >= rows()) { row = 0; if (++passes >= 2) paused = true; }   // twice round: wait
      next_at = now + (row == 0 ? ROW_MS + FIRST_MS : ROW_MS);
    }
  }
  void offer(const char* w, const char* part, int n) {
    if (num_words >= MAX_WORDS || (int)strlen(w) <= n || strncmp(w, part, n) != 0) return;
    for (int i = 0; i < num_words; i++) if (strcmp(words[i], w) == 0) return;
    int width = 0;   // what fits across the screen
    for (int i = 0; i < num_words; i++) width += (int)strlen(words[i]) + 2;
    if (width + (int)strlen(w) > 22) return;
    StrHelperCopy(words[num_words++], w);
  }
  static void StrHelperCopy(char* d, const char* s) { strncpy(d, s, 15); d[15] = 0; }
  void suggest() {
    num_words = 0;
    int start = len;
    while (start > 0 && text[start - 1] != ' ') start--;
    const int n = len - start;
    if (n == 0) return;
    char part[16];
    if (n >= (int)sizeof(part)) return;
    for (int i = 0; i < n; i++) part[i] = (char)tolower((unsigned char)text[start + i]);
    part[n] = 0;
    for (int i = 0; i < num_learned; i++) offer(learned[i], part, n);
    for (int i = 0; i < NUM_WORDS; i++) offer(WORDS[i], part, n);
  }
};

enum { KB_LINES = 12 };

// Where key 'k' is in a row of the keyboard, across the screen
inline void keyBox(const Keyboard& kb, int r, int k, int& x, int& w) {
  char b[2];
  if (kb.kind(r) == Keyboard::LETTERS_ROW) {
    const int n = kb.keysIn(r), gap = n > 6 ? 17 : 19;
    x = 4 + k * gap; w = gap - 2;
    return;
  }
  x = 2;
  for (int i = 0; i < k; i++) x += MapCanvas::textWidth(font_bold, kb.label(r, i, b)) + 10;
  w = MapCanvas::textWidth(font_bold, kb.label(r, k, b)) + 6;
}

// The text above, the keys below. 'row_pos' and 'key_pos' are where the highlights are on their way
inline void drawKeyboard(MapCanvas& c, const Keyboard& kb, const char* to, uint32_t now_ms, float row_pos = -1, float key_pos = -1) {
  c.clear();
  if (row_pos < 0) row_pos = kb.row;
  if (key_pos < 0) key_pos = kb.key;
  // the keys: three rows seen at a time
  const int top = 21, rh = 10, shown = 3, rows = kb.rows();
  float first = row_pos - 1;
  if (first > rows - shown) first = rows - shown;
  if (first < 0) first = 0;
  char b[2];
  for (int r = (int)first; r < rows && r < first + shown + 1; r++) {
    const int y = top + (int)lroundf((r - first) * rh);
    for (int k = 0; k < kb.keysIn(r); k++) {
      int x, w;
      keyBox(kb, r, k, x, w);
      const char* l = kb.label(r, k, b);
      if (kb.kind(r) == Keyboard::LETTERS_ROW && l[0] == ' ') {   // the space bar
        c.rect(x + 3, y + 7, w - 6, 1); c.rect(x + 3, y + 5, 1, 2); c.rect(x + w - 4, y + 5, 1, 2);
      } else if (kb.kind(r) == Keyboard::LETTERS_ROW) {
        c.textCentered(font_bold, x + w / 2, y + 8, l);
      } else {
        c.text(font_bold, x + 3, y + 8, l);
      }
    }
  }
  const int hy = top + (int)lroundf((row_pos - first) * rh);
  if (kb.in_row) {   // the row has a frame, the key is lit
    c.rect(0, hy - 1, 128, 1); c.rect(0, hy + rh - 1, 128, 1);
    int x0, w0, x1, w1;
    const int k0 = (int)floorf(key_pos), k1 = k0 + 1 < kb.keysIn(kb.row) ? k0 + 1 : k0;
    keyBox(kb, kb.row, k0 < 0 ? 0 : k0, x0, w0);
    keyBox(kb, kb.row, k1, x1, w1);
    const float f = key_pos - floorf(key_pos);
    c.rect((int)lroundf(x0 + (x1 - x0) * f), hy, (int)lroundf(w0 + (w1 - w0) * f), rh - 1, MapCanvas::FLIP);
  } else {
    c.rect(0, hy, 128, rh - 1, MapCanvas::FLIP);
  }
  clipContent(c, top - 1, top + shown * rh - 1);
  // the text: its last two lines, with a cursor
  const char* lines[2] = { "", "" };
  int lens[2] = { 0, 0 };
  {
    const char* p = kb.text;
    const char* starts[KB_LINES];
    int ls[KB_LINES], n = 0;
    while (*p && n < KB_LINES) {   // greedy, by width
      int k = 0, fit = 0;
      char t[Keyboard::MAX + 1];
      while (p[k]) {
        t[k] = p[k]; t[k + 1] = 0;
        if (MapCanvas::textWidth(font_small, t) > 122) break;
        k++;
        if (p[k - 1] == ' ' || !p[k]) fit = k;
      }
      if (fit == 0) fit = k ? k : 1;
      starts[n] = p; ls[n] = fit; n++;
      p += fit;
    }
    for (int i = 0; i < 2 && i < n; i++) { lines[1 - i] = starts[n - 1 - i]; lens[1 - i] = ls[n - 1 - i]; }
  }
  char t[Keyboard::MAX + 1];
  int cx = 0, cy = 16;
  for (int i = 0; i < 2; i++) {
    memcpy(t, lines[i], lens[i]); t[lens[i]] = 0;
    c.text(font_small, 0, 7 + i * 9, t);
    if (i == 1 || lens[1] == 0) { cx = MapCanvas::textWidth(font_small, t); cy = 7 + i * 9; }
  }
  if (kb.len == 0) {
    char h[40];
    snprintf(h, sizeof(h), "To %s", to);
    fitText(font_small, h, 120);
    c.text(font_small, 4, 7, h);
    cx = 0; cy = 7;
  }
  if ((now_ms / 500) % 2 == 0) c.rect(cx + 1, cy - 6, 1, 7);
  for (int x = 0; x < 128; x += 2) c.pixel(x, 19);
  hintBar(c, "skip", "pick", kb.paused ? "paused" : NULL);
}

// ---------------------------------------------------------------- hello: learning the taps

// Big dots for taps, that breathe. 'lit' of them are filled
inline void bigDots(MapCanvas& c, int cx, int cy, int n, uint32_t ms, int lit = 0) {
  const int gap = 14, x0 = cx - (n - 1) * gap / 2;
  for (int i = 0; i < n; i++) {
    const float phase = ((ms + i * 120) % 1400) / 1400.0f;   // one after the other, like taps
    const float r = 3.2f + 1.3f * sinf(phase * 6.2832f);
    if (i < lit) c.disc(x0 + i * gap, cy, 4.5f);
    else { c.circle(x0 + i * gap, cy, r); c.disc(x0 + i * gap, cy, r - 2.2f); }
  }
}

// Step 0: two taps (or a press), 1: three taps (or holding it), 2: done. 'ms' moves the dots.
// 'taps': the case can be tapped; else there's only the button
inline void drawHello(MapCanvas& c, int step, uint32_t ms, bool taps = true) {
  c.clear();
  switch (step) {
    case 0:
      c.textCentered(font_title, 64, 16, "Hello");
      c.textCentered(font_small, 64, 28, taps ? "This node works with taps" : "Works with one button");
      bigDots(c, 64, 42, 2, ms);
      c.textCentered(font_bold, 64, 62, taps ? "Tap the case twice" : "Press the button");
      break;
    case 1:
      c.textCentered(font_bold, 64, 10, taps ? "Nice. That's two taps" : "Nice. That's a press");
      bigDots(c, 30, 24, 2, ms, 2);
      c.text(font_bold, 50, 28, "next");
      bigDots(c, 37, 40, 3, ms);
      c.text(font_bold, 64, 44, "choose");
      c.textCentered(font_bold, 64, 62, taps ? "Now tap three times" : "Now hold it down");
      break;
    default:
      c.textCentered(font_title, 64, 16, "You're set");
      if (taps) {
        c.textCentered(font_small, 64, 28, "Button: press = two taps");
        c.textCentered(font_small, 64, 38, "hold = three. Wait = back");
      } else {
        c.textCentered(font_small, 64, 28, "Press: next. Hold: choose");
        c.textCentered(font_small, 64, 38, "Two presses or wait: back");
      }
      c.textCentered(font_small, 64, 49, taps ? "the bottom line shows taps" : "the bottom line has hints");
      hintBar(c, NULL, "let's go");
      break;
  }
}

// Moves everything sideways by 'dx', for a "no" shake
inline void shiftX(MapCanvas& c, int dx) {
  if (dx == 0) return;
  MapCanvas o = c;
  c.clear();
  for (int y = 0; y < MapCanvas::H; y++) for (int x = 0; x < MapCanvas::W; x++) if (o.get(x - dx, y)) c.pixel(x, y);
}

// The shake: quick, then settling, over 'ms' of 360
inline int shake(uint32_t ms) {
  if (ms >= 360) return 0;
  const float t = ms / 360.0f;
  return (int)lroundf(6 * (1 - t) * sinf(t * 6.2832f * 3));
}

// ---------------------------------------------------------------- SOS

inline void drawSos(MapCanvas& c, const Sos& s, uint32_t now, int recipients, bool has_position) {
  c.clear();
  c.rect(0, 0, 128, 64);
  c.text(font_title, 3, 17, "SOS", MapCanvas::CLEAR);
  char b[40];
  if (s.state == Sos::COUNTDOWN) {
    // a ring that empties as the time runs out
    const float left = s.millisLeft(now) / (float)Sos::COUNTDOWN_MILLIS;
    c.circle(106, 20, 15, MapCanvas::CLEAR, 3);
    for (int i = 0; i < 200; i++) {
      const float f = i / 200.0f;
      if (f > left) break;
      const float an = f * 6.2832f;
      for (float rr = 14; rr <= 16; rr += 1) c.pixel((int)lroundf(106 + rr * sinf(an)), (int)lroundf(20 - rr * cosf(an)), MapCanvas::CLEAR);
    }
    snprintf(b, sizeof(b), "%d", s.secondsLeft(now));
    c.text(font_num, 106 - MapCanvas::textWidth(font_num, b) / 2, 29, b, MapCanvas::CLEAR);
    snprintf(b, sizeof(b), "%s to %d", has_position ? "Position" : "Alert", recipients);
    c.text(font_small, 3, 30, b, MapCanvas::CLEAR);
    c.text(font_small, 3, 40, recipients == 1 ? "contact or channel" : "favorites", MapCanvas::CLEAR);
    c.rect(3, 45, 122, 1, MapCanvas::CLEAR);
    c.text(font_bold, 3, 58, "Any tap cancels", MapCanvas::CLEAR);
  } else {
    c.text(font_bold, 44, 16, "is on", MapCanvas::CLEAR);
    snprintf(b, sizeof(b), "Sent %dx to %d", s.sent, recipients);
    c.text(font_small, 3, 30, b, MapCanvas::CLEAR);
    int t = s.secondsToNext(now);
    snprintf(b, sizeof(b), "Again in %d:%02d", t / 60, t % 60);
    c.text(font_small, 3, 40, b, MapCanvas::CLEAR);
    c.rect(3, 45, 122, 1, MapCanvas::CLEAR);
    int x = c.text(font_bold, 3, 58, "Stop:", MapCanvas::CLEAR) + 4;
    tapDots(c, x, 54, 3, MapCanvas::CLEAR);
    c.text(font_small, x + 14, 58, "or hold", MapCanvas::CLEAR);
  }
}

}  // namespace ui2
