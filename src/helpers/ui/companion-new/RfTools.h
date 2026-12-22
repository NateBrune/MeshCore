#pragma once

// RF tools for the 2.0 companion: what the radio hears, drawn for a 128 x 64 screen and two kinds of tap.
// No hardware in here: the UI task feeds it samples, packets and ping answers.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "Ui2.h"
#include "map_symbols.h"   // font_tiny

namespace ui2 {

// ---------------------------------------------------------------- scope: the level on the channel

struct Scope {
  enum { N = 120 };            // one column each
  int8_t v[N];                 // dBm
  uint8_t pk[N];               // a packet arrived during that sample
  int head = 0, n = 0;
  bool packet = false;         // since the last sample
  uint8_t span = 1;            // index into SPANS
  uint16_t every() const { return span % 3 == 0 ? 50 : span % 3 == 1 ? 250 : 1000; }   // millis per column
  void clear() { head = n = 0; packet = false; }
  void add(int dbm) {
    if (dbm < -128) dbm = -128;
    if (dbm > 0) dbm = 0;
    v[head] = (int8_t)dbm;
    pk[head] = packet;
    packet = false;
    head = (head + 1) % N;
    if (n < N) n++;
  }
  int at(int i) const { return v[(head - 1 - i + 2 * N) % N]; }   // 0 is the newest
  bool packetAt(int i) const { return pk[(head - 1 - i + 2 * N) % N]; }
  int peak() const {
    int p = -128;
    for (int i = 0; i < n; i++) if (at(i) > p) p = at(i);
    return p;
  }
};

// ---------------------------------------------------------------- sniffer: every packet heard

enum SniffKind : uint8_t { K_ADVERT, K_DM, K_CHANNEL, K_ACK, K_TRACE, K_REQ, K_RESP, K_PATH, K_DATA, K_OTHER, K_COUNT };

inline const char* kindName(uint8_t k) {
  static const char* const N[K_COUNT] = { "ADV", "DM", "CH", "ACK", "TRC", "REQ", "RSP", "PTH", "DAT", "?" };
  return k < K_COUNT ? N[k] : "?";
}

struct Sniffed {
  uint32_t ms;
  uint16_t air;      // millis on the air
  uint8_t kind, hops, len, from;   // 'from': the hash of the repeater we heard it from, 0 if direct
  bool flood;
  int8_t rssi;       // dBm
  int8_t snr4;       // SNR in quarters of a dB
};

class Sniffer {
public:
  enum { N = 32, SECS = 60 };
  Sniffed p[N];
  int head = 0, n = 0;
  uint32_t total = 0;
  uint16_t kinds[K_COUNT] = {};
  uint16_t sec_air[SECS] = {};   // airtime per second, of the last minute
  uint16_t sec_num[SECS] = {};   // packets per second
  uint32_t sec_at[SECS] = {};    // which second each one is about

  void add(const Sniffed& s) {
    p[head] = s;
    head = (head + 1) % N;
    if (n < N) n++;
    total++;
    if (s.kind < K_COUNT) kinds[s.kind]++;
    const uint32_t sec = s.ms / 1000;
    const int b = sec % SECS;
    if (sec_at[b] != sec) { sec_at[b] = sec; sec_air[b] = 0; sec_num[b] = 0; }
    sec_air[b] = (uint16_t)(sec_air[b] + s.air > 60000 ? 60000 : sec_air[b] + s.air);
    sec_num[b]++;
  }
  const Sniffed& at(int i) const { return p[(head - 1 - i + 2 * N) % N]; }   // 0 is the newest
  // Of the last minute: how much the channel was busy (0..1), and how many packets
  float busy(uint32_t now_ms) const {
    uint32_t air = 0;
    for (int b = 0; b < SECS; b++) if (now_ms / 1000 - sec_at[b] < SECS && sec_at[b] <= now_ms / 1000) air += sec_air[b];
    return air / 60000.0f;
  }
  int perMinute(uint32_t now_ms) const {
    int k = 0;
    for (int b = 0; b < SECS; b++) if (now_ms / 1000 - sec_at[b] < SECS && sec_at[b] <= now_ms / 1000) k += sec_num[b];
    return k;
  }
  int inSecond(uint32_t sec) const {   // packets in that second, if still known
    const int b = sec % SECS;
    return sec_at[b] == sec ? sec_num[b] : 0;
  }
};

// ---------------------------------------------------------------- whom to measure

struct Target {
  uint8_t key[6];
  char name[24];
  bool any;          // every signal, no one in particular
  bool repeater;     // can be pinged
  uint32_t heard;    // seconds since the epoch
  float lat, lon;    // 0, 0 if unknown
};

// ---------------------------------------------------------------- fox hunt: hotter or colder

struct Fox {
  enum { N = 24 };
  float rssi[N], snr[N];
  int head = 0, n = 0;
  float peak = -200;
  uint32_t last_ms = 0;
  // pings
  bool waiting = false;
  uint32_t tag = 0, wait_until = 0;
  uint16_t pings = 0, answers = 0;
  float up_snr = -99;   // how they heard us, at the last answer

  void clear() { head = n = 0; peak = -200; waiting = false; pings = answers = 0; up_snr = -99; }
  void add(float r, float s, uint32_t ms) {
    rssi[head] = r; snr[head] = s;
    head = (head + 1) % N;
    if (n < N) n++;
    if (r > peak) peak = r;
    last_ms = ms;
  }
  float at(int i) const { return rssi[(head - 1 - i + 2 * N) % N]; }
  float snrAt(int i) const { return snr[(head - 1 - i + 2 * N) % N]; }
  // +1 getting closer, -1 farther, 0 can't tell: the newest against the ones before
  int trend() const {
    if (n < 3) return 0;
    float before = 0;
    const int k = n - 1 < 3 ? n - 1 : 3;
    for (int i = 1; i <= k; i++) before += at(i);
    before /= k;
    const float d = at(0) - before;
    return d > 2.5f ? 1 : d < -2.5f ? -1 : 0;
  }
  void sent(uint32_t t, uint32_t now, uint32_t timeout) { waiting = true; tag = t; wait_until = now + timeout + 2000; pings++; }
  bool answer(uint32_t t, float up, float r, float s, uint32_t now) {
    if (!waiting || t != tag) return false;
    waiting = false;
    answers++;
    up_snr = up;
    add(r, s, now);
    return true;
  }
  bool timedOut(uint32_t now) {
    if (waiting && (int32_t)(now - wait_until) >= 0) { waiting = false; return true; }
    return false;
  }
};

// ---------------------------------------------------------------- range test: a ping now and then

struct RangeTest {
  enum { LOG = 30 };
  enum Result : uint8_t { HIT, MISS };
  bool running = false, waiting = false;
  uint32_t every = 15000, next_at = 0, wait_until = 0, tag = 0;
  uint16_t sent = 0, got = 0;
  float best = -99, worst = 99, last = 0;   // SNR back at us
  float far_km = 0;                         // the farthest from the start that answered
  uint8_t log[LOG];
  int log_n = 0;

  void start(uint32_t now) {
    running = true; waiting = false;
    sent = got = 0; best = -99; worst = 99; far_km = 0; log_n = 0;
    next_at = now;
  }
  void pause() { running = false; waiting = false; }
  void resume(uint32_t now) { running = true; next_at = now; }
  bool due(uint32_t now) const { return running && !waiting && (int32_t)(now - next_at) >= 0; }
  void didSend(uint32_t t, uint32_t now, uint32_t timeout) {
    tag = t; waiting = true; sent++;
    wait_until = now + timeout + 3000;
    next_at = now + every;
  }
  void note(uint8_t r) {
    if (log_n == LOG) { memmove(log, log + 1, LOG - 1); log_n--; }
    log[log_n++] = r;
  }
  bool answer(uint32_t t, float snr, float km) {
    if (!waiting || t != tag) return false;
    waiting = false;
    got++;
    last = snr;
    if (snr > best) best = snr;
    if (snr < worst) worst = snr;
    if (km > far_km) far_km = km;
    note(HIT);
    return true;
  }
  bool tick(uint32_t now) {   // true if one was lost
    if (waiting && (int32_t)(now - wait_until) >= 0) { waiting = false; note(MISS); return true; }
    return false;
  }
};

// ---------------------------------------------------------------- spot: walk back to where you were

struct Spot {
  bool set = false;
  float lat = 0, lon = 0;
  uint32_t when = 0;   // seconds since the epoch
};

// ---------------------------------------------------------------- the link: what the settings mean

// ---------------------------------------------------------------- trace: every hop, both ways

struct Route {
  enum { MAX = 9 };              // the path there and back: 4 hops each way and the target
  uint8_t hash[MAX];
  int8_t snr4[MAX + 1];          // how each one heard it, and the last how we did
  uint8_t n = 0;                 // the length of the path; the target is in the middle
  bool waiting = false, answered = false;
  uint32_t tag = 0, sent_ms = 0, wait_until = 0, rtt_ms = 0;
  uint16_t tries = 0, answers = 0;

  int hops() const { return n / 2; }   // repeaters between us and the target
  void sent(uint32_t t, const uint8_t* path, int len, uint32_t now, uint32_t timeout) {
    tag = t; n = len > MAX ? MAX : len;
    memcpy(hash, path, n);
    waiting = true; answered = false;
    sent_ms = now; wait_until = now + timeout + 2000;
    tries++;
  }
  // 'snrs' as the trace brings them: a byte each, a quarter dB
  bool answer(uint32_t t, const uint8_t* snrs, int count, float last_snr, uint32_t now) {
    if (!waiting || t != tag) return false;
    waiting = false; answered = true;
    for (int i = 0; i < n; i++) snr4[i] = i < count ? (int8_t)snrs[i] : -128;
    const float l = last_snr * 4;
    snr4[n] = (int8_t)(l < -128 ? -128 : l > 127 ? 127 : l);
    rtt_ms = now - sent_ms;
    answers++;
    return true;
  }
  bool timedOut(uint32_t now) {
    if (waiting && (int32_t)(now - wait_until) >= 0) { waiting = false; answered = false; return true; }
    return false;
  }
  // The link between node 'd' and 'd + 1' on the way there (us = 0), going out and coming back
  int8_t up(int d) const { return snr4[d]; }
  int8_t down(int d) const { return d == 0 ? snr4[n] : snr4[n - d]; }
};

// ---------------------------------------------------------------- nearby: the repeaters we hear directly

struct Neighbours {
  enum { N = 16 };
  struct Nb {
    uint8_t hash[3], size;
    int16_t snr16;     // smoothed, a sixteenth of a dB
    int8_t rssi;
    uint16_t count;
    uint32_t ms;
  };
  Nb nb[N];
  int n = 0;

  void heard(const uint8_t* h, int size, float snr, float rssi, uint32_t ms) {
    if (size < 1) return;
    if (size > 3) size = 3;
    int at = -1, oldest = 0;
    for (int i = 0; i < n; i++) {
      if (nb[i].size == size && memcmp(nb[i].hash, h, size) == 0) { at = i; break; }
      if ((int32_t)(nb[i].ms - nb[oldest].ms) < 0) oldest = i;
    }
    const int s16 = (int)lroundf((snr < -32 ? -32 : snr > 32 ? 32 : snr) * 16);
    if (at < 0) {
      at = n < N ? n++ : oldest;
      memcpy(nb[at].hash, h, size);
      nb[at].size = (uint8_t)size;
      nb[at].snr16 = (int16_t)s16;
      nb[at].count = 0;
    } else {
      nb[at].snr16 = (int16_t)((nb[at].snr16 * 3 + s16) / 4);
    }
    nb[at].rssi = (int8_t)(rssi < -128 ? -128 : rssi > 0 ? 0 : rssi);
    if (nb[at].count < 65535) nb[at].count++;
    nb[at].ms = ms;
  }
  float snr(int i) const { return nb[i].snr16 / 16.0f; }
  // The best heard first; 'order' gets n entries
  void ranked(int* order) const {
    for (int i = 0; i < n; i++) order[i] = i;
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && nb[order[j]].snr16 > nb[order[j - 1]].snr16; j--) {
      const int x = order[j]; order[j] = order[j - 1]; order[j - 1] = x;
    }
  }
  // Heard in the last 'secs'
  int fresh(uint32_t now, uint32_t secs) const {
    int k = 0;
    for (int i = 0; i < n; i++) if (now - nb[i].ms < secs * 1000) k++;
    return k;
  }
};

// ---------------------------------------------------------------- battery: how fast it goes, and comes back

// A LiPo's charge from its voltage, roughly, at rest
inline float lipoPercent(int mv) {
  static const int16_t v[] = { 3270, 3610, 3690, 3710, 3730, 3750, 3770, 3790, 3800, 3820, 3840,
                               3850, 3870, 3910, 3950, 3980, 4020, 4080, 4110, 4150, 4200 };
  if (mv <= v[0]) return 0;
  if (mv >= v[20]) return 100;
  int i = 1;
  while (mv > v[i]) i++;
  return (i - 1) * 5 + 5.0f * (mv - v[i - 1]) / (v[i] - v[i - 1]);
}

class Battery {
public:
  enum { SAMPLE_MS = 30000, N = 64, LONG_MS = 15 * 60000, LONG_N = 96, CHARGES = 4, READ_MS = 5000, SETTLE_MS = 3 * 60000 };
  enum State { UNKNOWN, DRAINING, CHARGING, FULL, NOT_CHARGING };   // the last: plugged in, and still going down
  struct Charge {
    uint32_t start;        // seconds since the epoch, when the RTC is set
    uint16_t minutes;      // counted in millis: the RTC jumps when it gets set
    uint8_t from, to;      // percent
    bool usb, open;
  };
  uint16_t mv[N];          // every 30 s: the last half hour or so
  int n = 0, head = 0;
  uint16_t long_mv[LONG_N];   // every 15 min: a day
  uint8_t long_flags[LONG_N]; // 1: external power, 2: charging
  int long_n = 0, long_head = 0;
  Charge charges[CHARGES];
  int num_charges = 0;
  bool ext = false;
  State state = UNKNOWN;
  float boot_pct = -1;
  uint32_t boot_ms = 0;

  // From the loop, as often as it likes
  void tick(uint32_t now_ms, uint32_t now_secs, int read_mv, bool external) {
    if (read_mv < 2500 || read_mv > 4500) return;   // no battery, or not read
    if ((n || sum_n) && external != ext) powerChanged(now_ms, external);
    ext = external;
    if (n == 0 && sum_n == 0) {   // turned on: the voltage settles first, as the radio and the screen start
      boot_pct = lipoPercent(read_mv); boot_ms = now_ms; last_sample = now_ms; long_at = now_ms;
      settle_until = now_ms + SETTLE_MS;
      if (settle_until == 0) settle_until = 1;
      push(read_mv);
    }
    if (now_ms - last_read < READ_MS) return;
    last_read = now_ms;
    sum += read_mv; sum_n++;
    if (now_ms - last_sample >= SAMPLE_MS) {
      last_sample = now_ms;
      push((uint16_t)(sum / sum_n));
      sum = 0; sum_n = 0;
      update(now_ms, now_secs);
    }
    if (now_ms - long_at >= LONG_MS) {
      long_at = now_ms;
      long_mv[long_head] = at(0);
      long_flags[long_head] = (ext ? 1 : 0) | (state == CHARGING ? 2 : 0);
      long_head = (long_head + 1) % LONG_N;
      if (long_n < LONG_N) long_n++;
    }
  }
  uint16_t at(int i) const { return mv[(head - 1 - i + 2 * N) % N]; }          // 0: the newest
  uint16_t longAt(int i) const { return long_mv[(long_head - 1 - i + 2 * LONG_N) % LONG_N]; }
  uint8_t longFlags(int i) const { return long_flags[(long_head - 1 - i + 2 * LONG_N) % LONG_N]; }
  float percent() const { return n ? lipoPercent(at(0)) : -1; }
  bool settled() const { return fresh >= 6; }   // enough since the power changed for a rate

  // Percent an hour, over the last 'samples': a straight line through them. 0 if too few
  // Only since the cord went in or out, and the voltage settled: the jump isn't charging or draining
  float rate(int samples = N) const {
    const int k = samples < fresh ? samples : fresh;
    if (k < 6) return 0;
    float sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < k; i++) {
      const float x = -(float)i * SAMPLE_MS / 3600000.0f, y = lipoPercent(at(i));
      sx += x; sy += y; sxx += x * x; sxy += x * y;
    }
    const float d = k * sxx - sx * sx;
    return d > 0 ? (k * sxy - sx * sy) / d : 0;
  }
  // mV over the same, a line through them too
  float mvSlope(int samples = N) const {
    const int k = samples < fresh ? samples : fresh;
    if (k < 2) return 0;
    float sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < k; i++) {
      const float x = -(float)i, y = at(i);
      sx += x; sy += y; sxx += x * x; sxy += x * y;
    }
    const float d = k * sxx - sx * sx;
    return d > 0 ? (k * sxy - sx * sy) / d : 0;   // per sample
  }
  // Hours until empty (draining) or full (charging); < 0 if it can't be told
  float hoursLeft() const {
    const float r = rate(), p = percent();
    if ((state == DRAINING || state == NOT_CHARGING) && r < -0.2f) return p / -r;
    if (state == CHARGING && r > 0.5f) return (100 - p) / r;
    return -1;
  }
  // Since it was turned on, if it hasn't charged: percent an hour
  float sinceBoot(uint32_t now_ms) const {
    if (num_charges || boot_pct < 0 || now_ms - boot_ms < 20 * 60000UL) return 0;
    return (percent() - boot_pct) * 3600000.0f / (now_ms - boot_ms);
  }

private:
  uint32_t last_read = 0, last_sample = 0, long_at = 0, sum = 0;
  int sum_n = 0;
  uint32_t calm_since = 0;   // millis when it stopped looking like charging
  uint32_t open_ms = 0;      // millis when the open charge started
  int fresh = 0;             // samples since the power changed and the voltage settled
  uint32_t settle_until = 0;
  float plug_pct = -1;       // before the charger made it read higher

  void push(uint16_t v) {
    mv[head] = v;
    head = (head + 1) % N;
    if (n < N) n++;
    if (fresh < N && (settle_until == 0 || (int32_t)(last_sample - settle_until) >= 0)) fresh++;
  }
  // The cord went in or out: the voltage jumps, by what the charger adds. Start over from here
  void powerChanged(uint32_t now_ms, bool external) {
    sum = 0; sum_n = 0;
    last_sample = now_ms;
    fresh = 0;
    settle_until = now_ms + SETTLE_MS;
    if (settle_until == 0) settle_until = 1;
    calm_since = 0;
    if (external) {
      plug_pct = percent();
      state = CHARGING;
    } else {
      if (num_charges && charges[0].open) charges[0].open = false;   // the end of that one
      state = DRAINING;
    }
  }
  void update(uint32_t now_ms, uint32_t now_secs) {
    const float r = rate(20);   // the last ten minutes
    const float p = percent();
    State s;
    if (fresh == 0 && settle_until) s = ext ? (p >= 97 ? FULL : CHARGING) : DRAINING;   // settling: as the cord says
    else if (ext && p >= 97 && r < 3) s = FULL;
    else if (r > 1.0f || (ext && r > -0.5f)) s = CHARGING;
    else s = ext ? NOT_CHARGING : DRAINING;   // never "on battery" with the cord in
    Charge* c = num_charges ? &charges[0] : NULL;
    if (s == CHARGING) {
      calm_since = 0;
      if ((!c || !c->open) && (ext || rate(10) > 1.0f)) {   // still rising in the last 5 minutes   // a new one, the newest first
        if (num_charges < CHARGES) num_charges++;
        for (int i = num_charges - 1; i > 0; i--) charges[i] = charges[i - 1];
        c = &charges[0];
        open_ms = now_ms; c->minutes = 0; c->open = true;
        const int back = (fresh < 20 ? fresh : 20) - 1;
        c->from = (uint8_t)(ext && plug_pct >= 0 ? plug_pct : rate(20) > 0 && back > 0 ? lipoPercent(at(back)) : p);
        c->usb = ext;
      }
    }
    if (c && c->open) {
      c->to = (uint8_t)p;
      if (ext) c->usb = true;
      const uint32_t secs = (now_ms - open_ms) / 1000;
      c->start = now_secs - secs;   // follows the RTC when it gets set
      c->minutes = (uint16_t)(secs < 65535u * 60 ? secs / 60 : 65535);
      if (s != CHARGING) {
        if (!calm_since) calm_since = now_ms | 1;
        if (s == FULL || now_ms - calm_since > 300000UL) {
          c->open = false;
          if (c->to <= c->from && !c->usb) {   // not a charge after all: the tail of one, or noise
            for (int i = 0; i + 1 < num_charges; i++) charges[i] = charges[i + 1];
            num_charges--;
          }
        }
      }
    }
    state = s;
  }
};

// A battery, filled as far as it is
inline void batteryIcon(MapCanvas& c, int x, int y, int w, int h, float pct) {
  c.rect(x, y, w, 1); c.rect(x, y + h - 1, w, 1); c.rect(x, y, 1, h); c.rect(x + w - 1, y, 1, h);
  c.rect(x + w, y + h / 3, 2, h - 2 * (h / 3));
  const int f = (int)lroundf((w - 4) * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100);
  c.rect(x + 2, y + 2, f, h - 4);
}

// A lightning bolt (USB) or a sun (solar), at the top left corner
inline void powerIcon(MapCanvas& c, int x, int y, bool usb) {
  if (usb) {
    c.line(x + 4, y, x + 1, y + 4); c.line(x + 1, y + 4, x + 5, y + 4); c.line(x + 5, y + 4, x + 2, y + 8);
  } else {
    c.circle(x + 4, y + 4, 2);
    c.pixel(x + 4, y); c.pixel(x + 4, y + 8); c.pixel(x, y + 4); c.pixel(x + 8, y + 4);
  }
}

inline void hoursText(char* b, size_t size, float h) {
  if (h < 1) snprintf(b, size, "%dm", (int)lroundf(h * 60));
  else if (h < 48) snprintf(b, size, "%dh %02dm", (int)h, (int)lroundf((h - (int)h) * 60) % 60);
  else snprintf(b, size, "%dd %dh", (int)(h / 24), (int)h % 24);
}

// page 0: now; 1: the last half hour; 2: the day; 3: the charges
inline void drawBattery(MapCanvas& c, const Battery& b, int page, uint32_t now_ms, uint32_t now_secs) {
  c.clear();
  char t[32], r[24];
  const float p = b.percent(), rate = b.rate();
  if (b.n == 0) {
    header(c, "Battery");
    c.textCentered(font_bold, 64, 30, "No battery read");
    c.textCentered(font_small, 64, 42, "on USB without one?");
    hintBar(c, NULL, "back");
    return;
  }
  const bool solar = b.state == Battery::CHARGING && !b.ext;
  switch (page) {
    case 0: {
      snprintf(t, sizeof(t), "%d%%", (int)lroundf(p));
      c.text(font_title, 2, 30, t);
      batteryIcon(c, 2, 34, 40, 12, p);
      char volts[12];
      snprintf(volts, sizeof(volts), "%d.%02d V", b.at(0) / 1000, (b.at(0) % 1000) / 10);
      const char* what = b.state == Battery::FULL ? "Full" : b.state == Battery::CHARGING ? (solar ? "Solar" : "Charging") :
                         b.state == Battery::NOT_CHARGING ? "Draining" : b.state == Battery::DRAINING ? "On battery" : "Measuring";
      if (b.ext || solar) powerIcon(c, 60, 21, !solar);
      c.text(font_bold, b.ext || solar ? 72 : 60, 30, what);
      if (b.state == Battery::FULL) {
        c.textRight(font_small, 126, 40, b.ext ? "plugged in" : "");
      } else if (b.settled()) {
        if (fabsf(rate) < 0.1f) snprintf(t, sizeof(t), "steady");
        else snprintf(t, sizeof(t), "%+.1f%% an hour", rate);
        c.textRight(font_small, 126, 40, t);
      } else {
        c.textRight(font_small, 126, 40, "wait a few min");
      }
      const float h = b.hoursLeft();
      if (h >= 0) {
        hoursText(r, sizeof(r), h);
        snprintf(t, sizeof(t), b.state == Battery::CHARGING ? "full in %s" : "~%s left", r);
        c.textRight(font_bold, 126, 50, t);
      }
      header(c, "Battery", volts);
      break;
    }
    case 1: case 2: {
      // a graph: mV, scaled to what's there, at least 40 mV high
      const bool day = page == 2;
      const int k = day ? b.long_n : b.n;
      header(c, day ? "Battery, a day" : "Last 30 min");
      if (k < 2) {
        c.textCentered(font_small, 64, 34, day ? "every 15 min, a point" : "every 30 s, a point");
        break;
      }
      int lo = 5000, hi = 0;
      for (int i = 0; i < k; i++) { const int v = day ? b.longAt(i) : b.at(i); if (v < lo) lo = v; if (v > hi) hi = v; }
      if (hi - lo < 40) { const int m = (hi + lo) / 2; lo = m - 20; hi = m + 20; }
      const int gx = 0, gw = 96, gy = 14, gh = 36, cap = day ? Battery::LONG_N : Battery::N;
      for (int x = gx; x < gx + gw; x += 4) { c.pixel(x, gy); c.pixel(x, gy + gh); }
      int px = -1, py = 0;
      for (int i = k - 1; i >= 0; i--) {
        const int v = day ? b.longAt(i) : b.at(i);
        const int x = gx + gw - 1 - i * (gw - 1) / (cap - 1);
        const int y = gy + gh - (v - lo) * gh / (hi - lo);
        if (day && (b.longFlags(i) & 2)) for (int yy = y; yy < gy + gh; yy += 2) c.pixel(x, yy);   // charging: shaded
        if (px >= 0) c.line(px, py, x, y); else c.pixel(x, y);
        px = x; py = y;
      }
      snprintf(t, sizeof(t), "%d.%02d", hi / 1000, (hi % 1000) / 10); c.text(font_small, 99, gy + 6, t);
      snprintf(t, sizeof(t), "%d.%02d", lo / 1000, (lo % 1000) / 10); c.text(font_small, 99, gy + gh, t);
      if (!day) {
        snprintf(t, sizeof(t), "%+dmV", (int)lroundf(b.mvSlope() * (b.n - 1)));
        if (MapCanvas::textWidth(font_small, t) > 31) t[strlen(t) - 2] = 0;   // the unit, if it doesn't fit
        c.textRight(font_small, 127, gy + gh / 2 + 3, t);
      } else {
        c.text(font_small, 99, gy + gh / 2 + 3, "24h");
      }
      break;
    }
    default: {
      header(c, "Charges");
      if (b.num_charges == 0) {
        c.textCentered(font_small, 64, 28, "None since turned on");
        const float sb = b.sinceBoot(now_ms);
        if (sb < 0) {
          snprintf(t, sizeof(t), "since then %.1f%%/h", sb);
          c.textCentered(font_small, 64, 40, t);
        }
        break;
      }
      for (int i = 0; i < b.num_charges && i < 3; i++) {
        const Battery::Charge& ch = b.charges[i];
        const int y = 20 + i * 12;
        powerIcon(c, 0, y - 7, ch.usb);
        snprintf(t, sizeof(t), "%d>%d%%", ch.from, ch.to);
        c.text(font_bold, 11, y + 1, t);
        const float hours = ch.minutes / 60.0f;
        if (ch.minutes >= 5) snprintf(r, sizeof(r), "%+.0f%%/h", (ch.to - ch.from) / hours);
        else snprintf(r, sizeof(r), ch.open ? "now" : "-");
        c.text(font_small, 60, y + 1, r);
        if (ch.open) snprintf(r, sizeof(r), "now");
        else age(r, sizeof(r), now_secs > ch.start ? now_secs - ch.start : 0);
        c.textRight(font_small, 127, y + 1, r);
      }
      break;
    }
  }
  static const char* const pages[4] = { "1/4", "2/4", "3/4", "4/4" };
  hintBar(c, "next", "back", pages[page & 3]);
}

struct LinkInfo {
  float freq, bw;   // MHz, kHz
  uint8_t sf, cr;
  int8_t tx_dbm;
  int noise;        // dBm
  uint32_t air_short, air_long;   // millis on the air for a short and a long message
  uint32_t recv, errors;
  float tx_share, rx_share;       // of the time since start
};

// How weak a signal can be and still be heard: thermal noise in the bandwidth, a typical noise figure,
// and the SNR each spreading factor can go down to
inline float sensitivity(float bw_khz, int sf) {
  static const float LIMIT[13] = { 0, 0, 0, 0, 0, -5, -5, -7.5f, -10, -12.5f, -15, -17.5f, -20 };
  return -174 + 10 * log10f(bw_khz * 1000) + 6 + LIMIT[sf < 5 ? 5 : sf > 12 ? 12 : sf];
}

// How far a loss budget goes near the ground, in km: the loss over flat earth between antennas h1 and
// h2 metres up, after 10 dB kept for fading and the things in the way
inline float groundKm(float budget_db, float h1, float h2) {
  return powf(10, (budget_db - 10 + 20 * log10f(h1 * h2)) / 40) / 1000;
}

// Phone style bars for a signal, 0..4 of them lit, 'x' is the left of 13 pixels
inline void signalBars(MapCanvas& c, int x, int y, int lit) {   // 'y' is the bottom
  for (int i = 0; i < 4; i++) {
    const int h = 2 + i * 2;
    if (i < lit) c.rect(x + i * 3, y - h + 1, 2, h);
    else c.rect(x + i * 3, y, 2, 1);
  }
}
inline int barsFor(float snr) { return snr > 5 ? 4 : snr > 0 ? 3 : snr > -7 ? 2 : snr > -14 ? 1 : 0; }

// ---------------------------------------------------------------- drawing

// The small pictures of the tools, 9 x 9 at (x, y) top left
enum ToolIcon : uint8_t { I_SCOPE, I_SNIFF, I_FOX, I_RANGE, I_SPOT, I_LINK, I_LIGHT, I_ADVERT, I_SHOW, I_NEAR, I_TRACE,
                          I_BARS0, I_BARS1, I_BARS2, I_BARS3, I_BARS4, I_BATTERY };

inline void toolIcon(MapCanvas& c, int x, int y, uint8_t icon, int mode = MapCanvas::SET) {
  switch (icon) {
    case I_SCOPE:   // a trace with a spike
      c.line(x, y + 7, x + 3, y + 7, mode); c.line(x + 3, y + 7, x + 4, y + 1, mode);
      c.line(x + 4, y + 1, x + 5, y + 7, mode); c.line(x + 5, y + 7, x + 8, y + 7, mode);
      break;
    case I_SNIFF:   // lines of a list
      c.rect(x, y + 1, 2, 2, mode); c.rect(x + 3, y + 1, 6, 2, mode);
      c.rect(x, y + 5, 2, 2, mode); c.rect(x + 3, y + 5, 4, 2, mode);
      break;
    case I_FOX:     // a target
      c.circle(x + 4, y + 4, 4, mode); c.rect(x + 3, y + 3, 3, 3, mode);
      break;
    case I_RANGE:   // two ends and the way between
      c.rect(x, y + 3, 3, 3, mode); c.rect(x + 6, y + 3, 3, 3, mode);
      c.pixel(x + 4, y + 4, mode);
      break;
    case I_SPOT:    // a pin
      c.rect(x + 2, y, 5, 1, mode); c.rect(x + 1, y + 1, 7, 4, mode); c.rect(x + 2, y + 5, 5, 1, mode);
      c.rect(x + 3, y + 6, 3, 1, mode); c.rect(x + 4, y + 7, 1, 2, mode);
      c.pixel(x + 4, y + 3, mode == MapCanvas::SET ? MapCanvas::CLEAR : MapCanvas::SET);
      break;
    case I_LINK:    // an antenna
      c.line(x + 4, y, x + 4, y + 8, mode); c.line(x, y, x + 4, y + 4, mode); c.line(x + 8, y, x + 4, y + 4, mode);
      break;
    case I_LIGHT:   // a sun
      c.disc(x + 4, y + 4, 2.2f, mode);
      c.pixel(x + 4, y, mode); c.pixel(x + 4, y + 8, mode); c.pixel(x, y + 4, mode); c.pixel(x + 8, y + 4, mode);
      c.pixel(x + 1, y + 1, mode); c.pixel(x + 7, y + 1, mode); c.pixel(x + 1, y + 7, mode); c.pixel(x + 7, y + 7, mode);
      break;
    case I_ADVERT:  // waves going out
      c.rect(x, y + 3, 2, 3, mode);
      c.line(x + 3, y + 2, x + 4, y + 4, mode); c.line(x + 4, y + 4, x + 3, y + 6, mode);
      c.line(x + 6, y, x + 8, y + 4, mode); c.line(x + 8, y + 4, x + 6, y + 8, mode);
      break;
    case I_NEAR:    // us in the middle, others around
      c.disc(x + 4, y + 4, 1.5f, mode);
      c.pixel(x, y + 1, mode); c.pixel(x + 8, y, mode); c.pixel(x + 1, y + 8, mode); c.pixel(x + 8, y + 7, mode);
      break;
    case I_TRACE:   // dots joined, there and back
      c.rect(x, y + 3, 2, 3, mode); c.rect(x + 7, y + 3, 2, 3, mode); c.rect(x + 4, y + 1, 1, 7, mode);
      c.line(x + 2, y + 4, x + 6, y + 4, mode);
      break;
    case I_BATTERY:
      batteryIcon(c, x, y + 2, 8, 6, 60);
      break;
    case I_BARS0: case I_BARS1: case I_BARS2: case I_BARS3: case I_BARS4: {
      const int lit = icon - I_BARS0;
      for (int b = 0; b < 4; b++) {
        const int h = 2 + b * 2;
        if (b < lit) c.rect(x + b * 2 + (b ? b : 0), y + 8 - h, 2, h, mode);
        else c.pixel(x + b * 2 + (b ? b : 0), y + 7, mode);
      }
      break;
    }
    default:        // the show: a few stars
      c.pixel(x + 1, y + 1, mode); c.pixel(x + 7, y + 2, mode); c.pixel(x + 3, y + 6, mode);
      c.line(x + 6, y + 5, x + 6, y + 9 - 1, mode); c.line(x + 4, y + 7, x + 8, y + 7, mode);
      break;
  }
}

struct MenuItem {
  const char* label;
  uint8_t icon;
  char detail[16];   // a live value on the right, may be empty
};

// A list with pictures. 'pos' is where the highlight is on its way to 'sel', < 0 if it's there.
// Row 'n' is "Back"
inline void drawMenu(MapCanvas& c, const char* title, const MenuItem* items, int n, int sel, float pos = -1) {
  c.clear();
  if (pos < 0) pos = sel;
  const int rows = 3, top = 12, rh = 13;
  float first = pos - rows + 1;
  if (first > n + 1 - rows) first = n + 1 - rows;
  if (first < 0) first = 0;
  const bool bar = n + 1 > rows;
  const int w = bar ? 124 : 128;
  for (int row = (int)first; row <= n && row < first + rows + 1; row++) {
    const int y = top + (int)lroundf((row - first) * rh);
    if (row == n) {
      c.text(font_bold, 5, y + 10, "< Back");
      continue;
    }
    toolIcon(c, 3, y + 2, items[row].icon);
    char label[24];
    snprintf(label, sizeof(label), "%s", items[row].label);
    const int dw = items[row].detail[0] ? MapCanvas::textWidth(font_small, items[row].detail) + 4 : 0;
    fitText(font_bold, label, w - 3 - dw - 17);   // up to what's on the right
    c.text(font_bold, 17, y + 10, label);
    if (items[row].detail[0]) c.textRight(font_small, w - 3, y + 10, items[row].detail);
  }
  c.rect(0, top + (int)lroundf((pos - first) * rh), w, rh, MapCanvas::FLIP);
  clipContent(c, top, top + rows * rh - 1);
  if (bar) {
    for (int y = top; y < top + rows * rh; y += 2) c.pixel(127, y);
    const int h = rows * rh * rows / (n + 1) < 4 ? 4 : rows * rh * rows / (n + 1);
    c.rect(126, top + (int)lroundf((rows * rh - h) * first / (n + 1 - rows)), 2, h);
  }
  header(c, title);
  hintBar(c, "next", sel >= n ? "back" : "open");
}

// A scale of dBm across the screen, -130 at the left
inline int dbmX(float dbm, int x0, int w) {
  float f = (dbm + 130) / 90;
  if (f < 0) f = 0;
  if (f > 1) f = 1;
  return x0 + (int)lroundf(f * (w - 1));
}

inline void drawScope(MapCanvas& c, const Scope& s, int noise) {
  c.clear();
  const int top = 14, bottom = 51, right = 104;   // the graph: -130 .. -50 dBm; labels to the right
  auto Y = [&](int dbm) {
    int y = bottom - (dbm + 130) * (bottom - top) / 80;
    return y < top ? top : y > bottom ? bottom : y;
  };
  for (int d = -120; d <= -60; d += 30) {   // a faint grid, labelled
    for (int x = 0; x <= right; x += 4) c.pixel(x, Y(d));
    char l[8];
    snprintf(l, sizeof(l), "%d", d);
    c.textRight(font_small, 127, Y(d) + 4, l);
  }
  if (noise < 0) for (int x = 0; x <= right; x += 2) c.pixel(x, Y(noise));   // the noise floor
  // newest at the right: a light fill under a line
  int last_y = -1;
  for (int i = 0; i < s.n; i++) {
    const int x = right - i;
    if (x < 0) break;
    const int y = Y(s.at(i));
    for (int yy = y + 2; yy <= bottom; yy++) if (((x + 2 * yy) & 3) == 0) c.pixel(x, yy);
    if (last_y >= 0) c.line(x, y, x + 1, last_y); else c.pixel(x, y);
    last_y = y;
    if (s.packetAt(i)) {   // a packet: a mark above
      c.rect(x - 1, top - 3, 3, 1); c.pixel(x, top - 2);
    }
  }
  clipContent(c, 11, 52);
  char b[24];
  snprintf(b, sizeof(b), "%d dBm", s.n ? s.at(0) : -128);
  header(c, "Scope", b);
  snprintf(b, sizeof(b), "%.0fs", Scope::N * s.every() / 1000.0f);
  char m[24];
  snprintf(m, sizeof(m), "floor %d", noise);
  hintBar(c, b, "back", m);
}

inline void drawSniffer(MapCanvas& c, const Sniffer& sn, uint32_t now_ms, bool stats, float pos = 0) {
  c.clear();
  char b[32];
  if (!stats) {
    if (sn.n == 0) {
      c.textCentered(font_small, 64, 30, "Listening..");
      c.textCentered(font_small, 64, 41, "packets show up here");
    }
    // newest at the top; a new one slides in from above ('pos' 0..1 of a row still to go)
    const int rh = 10;
    const int off = (int)lroundf(pos * rh);
    for (int i = 0; i < sn.n && i < 5; i++) {
      const Sniffed& p = sn.at(i);
      const int y = 12 + i * rh - off;
      // the kind, as a tag
      const char* k = kindName(p.kind);
      const int kw = MapCanvas::textWidth(font_small, k);
      c.rect(0, y + 1, 23, 9);
      c.text(font_small, 12 - kw / 2, y + 9, k, MapCanvas::CLEAR);
      // how it came
      if (p.hops == 0 && !p.flood) snprintf(b, sizeof(b), "direct");
      else if (p.hops == 0) snprintf(b, sizeof(b), "0 hops");
      else snprintf(b, sizeof(b), "%d hop%s", p.hops, p.hops == 1 ? "" : "s");
      c.text(font_small, 27, y + 9, b);
      // when, and the signal: SNR and bars
      char a[8];
      age(a, sizeof(a), (now_ms - p.ms) / 1000);
      c.text(font_small, 66, y + 9, a);
      snprintf(b, sizeof(b), "%+.0f", p.snr4 / 4.0f);
      c.textRight(font_small, 111, y + 9, b);
      signalBars(c, 115, y + 8, barsFor(p.snr4 / 4.0f));
    }
    clipContent(c, 12, 51);
    fadeEdge(c, 51, 4, -1);
  } else {
    // a minute of packets as a bar per second, and what kinds
    const uint32_t sec = now_ms / 1000;
    int most = 1;
    for (int i = 0; i < 60; i++) if (sn.inSecond(sec - i) > most) most = sn.inSecond(sec - i);
    for (int i = 0; i < 60; i++) {
      const int k = sn.inSecond(sec - i);
      if (!k) continue;
      const int h = 1 + k * 15 / most;
      c.rect(126 - i * 2, 29 - h, 1, h);
    }
    for (int x = 6; x < 128; x += 2) c.pixel(x, 29);
    c.text(font_small, 0, 21, "1m");
    // kinds, the most common first
    int order[K_COUNT];
    for (int i = 0; i < K_COUNT; i++) order[i] = i;
    for (int i = 0; i < K_COUNT; i++) for (int j = i + 1; j < K_COUNT; j++) if (sn.kinds[order[j]] > sn.kinds[order[i]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int i = 0; i < 4; i++) {
      const int k = order[i];
      if (!sn.kinds[k]) break;
      const int x = (i % 2) * 64, y = 40 + (i / 2) * 10;
      snprintf(b, sizeof(b), "%s %u", kindName(k), sn.kinds[k]);
      c.text(font_small, x + 2, y, b);
    }
  }
  snprintf(b, sizeof(b), "%d/min  %.0f%% busy", sn.perMinute(now_ms), sn.busy(now_ms) * 100);
  header(c, "Sniffer", b);
  hintBar(c, stats ? "list" : "stats", "back");
}

// A meter of the signal: dBm, how it goes, and the best so far
inline void drawFox(MapCanvas& c, const Fox& f, const Target& t, uint32_t now_ms, uint32_t now_secs, bool can_ping) {
  c.clear();
  char b[32];
  if (f.n == 0) {
    c.textCentered(font_small, 64, 28, f.waiting ? "Pinging.." : "Waiting for a signal");
    c.textCentered(font_small, 64, 40, can_ping ? "double tap pings them" : "it shows when they talk");
  } else {
    const float r = f.at(0);
    snprintf(b, sizeof(b), "%d", (int)lroundf(r));
    int x = c.text(font_num, 0, 37, b);
    c.text(font_small, x + 2, 37, "dBm");
    snprintf(b, sizeof(b), "SNR %+.1f", f.snrAt(0));
    c.text(font_small, x + 2, 27, b);
    // hotter or colder
    const int tr = f.trend();
    const char* word = tr > 0 ? "warmer" : tr < 0 ? "colder" : "steady";
    if (tr != 0) arrow(c, 119, 21, 8, tr > 0 ? 0 : 180);
    else c.rect(112, 20, 14, 2);
    c.textRight(font_small, 127, 37, word);
    // the meter, with the best so far
    const int mx = 0, mw = 128, my = 42;
    for (int i = mx; i < mx + mw; i += 2) c.pixel(i, my + 3);
    c.rect(mx, my + 1, dbmX(r, mx, mw) - mx, 5);
    const int px = dbmX(f.peak, mx, mw);
    c.rect(px, my - 1, 1, 9);
    // the last ones, as dots along the bottom of the meter
    for (int i = 1; i < f.n && i < 12; i++) c.pixel(dbmX(f.at(i), mx, mw), my + 8 + (i & 1));
  }
  // header: who, and when heard
  snprintf(b, sizeof(b), "%s", t.any ? "Any signal" : t.name);
  char rt[24] = "";
  if (f.n) {
    const uint32_t a = (now_ms - f.last_ms) / 1000;
    age(rt, sizeof(rt), a);
  }
  if (f.pings) {
    size_t l = strlen(rt);
    snprintf(rt + l, sizeof(rt) - l, "%s%u/%u", l ? "  " : "", f.answers, f.pings);
  }
  fitText(font_bold, b, 124 - MapCanvas::textWidth(font_small, rt));
  header(c, b, rt);
  (void)now_secs;
  hintBar(c, can_ping ? (f.waiting ? "pinging" : "ping") : "reset", "back");
}

inline void drawRange(MapCanvas& c, const RangeTest& rt, const Target& t, uint32_t now_ms, bool miles) {
  c.clear();
  char b[32];
  // the hit rate, big
  if (rt.sent) {
    snprintf(b, sizeof(b), "%d", rt.got);
    int x = c.text(font_num, 0, 36, b);
    snprintf(b, sizeof(b), "/%d", rt.sent - (rt.waiting ? 1 : 0));
    c.text(font_title, x + 1, 36, b);
  } else {
    c.text(font_title, 0, 30, rt.running ? "Starting" : "Ready");
  }
  // numbers on the right
  if (rt.got) {
    snprintf(b, sizeof(b), "last %+.1f", rt.last);
    c.textRight(font_small, 127, 20, b);
    snprintf(b, sizeof(b), "%+.0f .. %+.0f", rt.worst, rt.best);
    c.textRight(font_small, 127, 29, b);
  }
  if (rt.far_km > 0) {
    char d[16];
    distance(d, sizeof(d), rt.far_km, miles);
    snprintf(b, sizeof(b), "far %s", d);
    c.textRight(font_small, 127, 38, b);
  }
  // a square for each ping: lit if it came back
  for (int i = 0; i < rt.log_n; i++) {
    const int x = i * 4 + 1, y = 44;
    if (rt.log[i] == RangeTest::HIT) c.rect(x, y, 3, 6);
    else { c.rect(x, y + 5, 3, 1); }
  }
  if (rt.waiting) {   // the one on its way blinks
    const int x = rt.log_n * 4 + 1;
    if ((now_ms / 250) & 1) c.rect(x, 44, 3, 6, MapCanvas::FLIP);
    else c.rect(x + 1, 47, 1, 1);
  } else if (rt.running) {   // when the next one goes
    const int32_t left = (int32_t)(rt.next_at - now_ms);
    const int w = left > 0 ? (int)(left * 20 / (int32_t)rt.every) : 0;
    c.rect(rt.log_n * 4 + 1, 49, w > 20 ? 20 : w, 1);
  }
  snprintf(b, sizeof(b), "%s", t.name);
  fitText(font_bold, b, 90);
  header(c, b, rt.running ? "every 15s" : "paused");
  hintBar(c, rt.running ? "pause" : (rt.sent ? "go on" : "start"), "stop");
}

// SNR as a short number: "+7", "-12", "?" when not known
inline void snrShort(char* b, size_t size, int8_t snr4) {
  if (snr4 == -128) { snprintf(b, size, "?"); return; }
  const int v = (int)lroundf(snr4 / 4.0f);
  snprintf(b, size, v > 0 ? "+%d" : "%d", v);
}

// A trace as a chain: us, the repeaters, the target. Above each link how it was heard going out,
// below coming back. 'names' has a short name for each node on the way out (hops + 1 of them)
inline void drawRoute(MapCanvas& c, const Route& r, const char* title, const char* const* names, uint32_t now_ms) {
  c.clear();
  const int nodes = r.hops() + 2;   // us, the hops, the target
  // which nodes get a place: all of them up to 5, else the ends and a gap
  int slot[5], k = 0;
  if (nodes <= 5) { for (int i = 0; i < nodes; i++) slot[k++] = i; }
  else { slot[0] = 0; slot[1] = 1; slot[2] = -1; slot[3] = nodes - 2; slot[4] = nodes - 1; k = 5; }
  const int y = 29, x0 = 8, gap = (128 - 2 * x0) / (k - 1);
  char b[8];
  for (int i = 0; i + 1 < k; i++) {
    const int xa = x0 + i * gap + 5, xb = x0 + (i + 1) * gap - 5;
    if (slot[i] < 0 || slot[i + 1] < 0) {   // the hidden middle
      for (int x = xa; x <= xb; x += 3) c.pixel(x, y);
      continue;
    }
    const int d = slot[i];
    if (r.answered) {
      c.line(xa, y - 2, xb, y - 2); c.line(xb - 2, y - 4, xb, y - 2);    // out
      c.line(xa, y + 2, xb, y + 2); c.line(xa + 2, y + 4, xa, y + 2);    // back
      snrShort(b, sizeof(b), r.up(d)); c.textCentered(font_small, (xa + xb) / 2, y - 6, b);
      snrShort(b, sizeof(b), r.down(d)); c.textCentered(font_small, (xa + xb) / 2, y + 13, b);
    } else {
      for (int x = xa; x <= xb; x += 2) c.pixel(x, y);
    }
  }
  if (r.waiting) {   // the packet on its way, out and back along the chain
    const float t = ((now_ms - r.sent_ms) % 1600) / 800.0f;
    const float f = t < 1 ? t : 2 - t;
    c.disc(x0 + f * (k - 1) * gap, y, 2);
  }
  for (int i = 0; i < k; i++) {
    const int x = x0 + i * gap;
    if (slot[i] < 0) continue;
    if (i == 0) c.disc(x, y, 4);
    else if (slot[i] == nodes - 1) { c.disc(x, y, 5); c.disc(x, y, 3, MapCanvas::CLEAR); c.disc(x, y, 1.5f); }
    else { c.disc(x, y, 4); c.disc(x, y, 2.5f, MapCanvas::CLEAR); }
    const char* nm = i == 0 ? "you" : names[slot[i] - 1];
    char sh[6];
    snprintf(sh, sizeof(sh), "%s", nm);
    if (i == 0) c.text(font_small, MapCanvas::leftPad(font_small, sh), 50, sh);
    else if (i == k - 1) c.textRight(font_small, 128, 50, sh);
    else c.textCentered(font_small, x, 50, sh);
  }
  char right[16] = "";
  if (r.waiting) snprintf(right, sizeof(right), "%lus", (unsigned long)((now_ms - r.sent_ms) / 1000));
  else if (r.answered) snprintf(right, sizeof(right), "%lums", (unsigned long)r.rtt_ms);
  else if (r.tries) snprintf(right, sizeof(right), "no answer");
  char t[32];   // the name, cut to what's left of the time
  snprintf(t, sizeof(t), "%s", title);
  fitText(font_bold, t, 127 - MapCanvas::leftPad(font_bold, t) - (right[0] ? MapCanvas::textWidth(font_small, right) + 4 : 0));
  header(c, t, right);
  char h[10];
  if (r.hops() == 0) snprintf(h, sizeof(h), "direct");
  else snprintf(h, sizeof(h), r.hops() == 1 ? "%d hop" : "%d hops", r.hops());
  hintBar(c, "again", "back", h);
}

inline void drawLink(MapCanvas& c, const LinkInfo& l, int page, bool miles) {
  c.clear();
  char b[40];
  if (page == 0) {
    snprintf(b, sizeof(b), "%.3f", l.freq);
    int x = c.text(font_title, 0, 26, b);
    c.text(font_small, x + 3, 26, "MHz");
    snprintf(b, sizeof(b), "SF%d  BW%g  CR4/%d", l.sf, l.bw, l.cr);
    c.text(font_small, 0, 37, b);
    snprintf(b, sizeof(b), "%+d dBm out   floor %d", l.tx_dbm, l.noise);
    c.text(font_small, 0, 47, b);
  } else if (page == 1) {
    const float sens = sensitivity(l.bw, l.sf);
    const float budget = l.tx_dbm + 2 * 2 - sens;   // 2 dBi at each end
    char d[16];
    snprintf(b, sizeof(b), "%.0f dB", budget);
    int x = c.text(font_title, 0, 26, b);
    snprintf(b, sizeof(b), "hears %.0f", sens);
    c.text(font_small, x + 4, 26, b);
    distance(d, sizeof(d), groundKm(budget, 1.5f, 1.5f), miles);
    snprintf(b, sizeof(b), "hand to hand  ~%s", d);
    c.text(font_small, 0, 37, b);
    distance(d, sizeof(d), groundKm(budget, 1.5f, 30), miles);
    snprintf(b, sizeof(b), "to a 30m mast  ~%s", d);
    c.text(font_small, 0, 47, b);
  } else {
    snprintf(b, sizeof(b), "%lu ms", (unsigned long)l.air_short);
    int x = c.text(font_title, 0, 26, b);
    c.text(font_small, x + 3, 26, "for \"OK\"");
    snprintf(b, sizeof(b), "%lu ms for a long one", (unsigned long)l.air_long);
    c.text(font_small, 0, 37, b);
    snprintf(b, sizeof(b), "on air: tx %.1f%%  rx %.1f%%", l.tx_share * 100, l.rx_share * 100);
    c.text(font_small, 0, 47, b);
  }
  static const char* const TITLES[3] = { "Radio", "Link budget", "Airtime" };
  snprintf(b, sizeof(b), "%d/3", page + 1);
  header(c, TITLES[page % 3], b);
  hintBar(c, "more", "back");
}

// Walking back to a spot: an arrow that turns with you, how far, and since when
inline void drawSpot(MapCanvas& c, const Spot& s, const Here& h, uint32_t now_secs) {
  c.clear();
  char b[32];
  if (!s.set) {
    toolIcon(c, 59, 16, I_SPOT);
    c.textCentered(font_small, 64, 37, h.valid ? "Mark this spot to find" : "Waiting for GPS");
    c.textCentered(font_small, 64, 47, h.valid ? "your way back to it" : "to mark this spot");
    header(c, "Spot");
    hintBar(c, "back", h.valid ? "mark" : "back");
    return;
  }
  if (!h.valid) {
    c.textCentered(font_small, 64, 34, "Waiting for GPS");
  } else {
    float km, deg;
    vectorTo(h, s.lat, s.lon, km, deg);
    const float turn = h.heading >= 0 ? deg - h.heading : deg;
    // a big arrow in a ring
    c.circle(26, 32, 18, MapCanvas::SET, 2);
    if (km < 0.015f) {
      c.disc(26, 32, 6);
    } else {
      arrow(c, 26, 32, 15, turn);
      if (h.heading < 0) c.textCentered(font_small, 26, 16, "N");
    }
    distance(b, sizeof(b), km, h.miles);
    c.text(font_title, 52, 30, km < 0.015f ? "Here" : b);
    if (km >= 0.015f) {
      snprintf(b, sizeof(b), "%s%s", h.heading >= 0 ? "" : "to the ", compassPoint(deg));
      c.text(font_small, 52, 41, h.heading >= 0 ? (fabsf(fmodf(turn + 540, 360) - 180) < 20 ? "straight on" : b) : b);
    }
  }
  char a[12];
  age(a, sizeof(a), now_secs > s.when ? now_secs - s.when : 0);
  snprintf(b, sizeof(b), "marked %s", a);
  header(c, "Spot", b);
  hintBar(c, "mark again", "back");
}


// ---- airtime: how busy the channel has been, and how much of that was us
// Fed once a second with the mesh's running totals of millis heard and sent; keeps a minute-by-minute hour of them.
struct AirLog {
  enum { MINUTES = 60 };
  uint16_t rx[MINUTES] = {}, tx[MINUTES] = {};   // millis heard / sent in each whole minute
  uint8_t head = 0, n = 0;                       // the next slot, and how many minutes are kept
  uint32_t part_ms = 0, part_rx = 0, part_tx = 0;   // the minute so far
  uint32_t last_ms = 0, last_rx = 0, last_tx = 0;
  uint64_t up_ms = 0;                            // since boot, past the wrap of millis()
  bool started = false;

  void tick(uint32_t ms, uint32_t rx_total, uint32_t tx_total) {
    if (!started) { started = true; up_ms = last_ms = ms; last_rx = rx_total; last_tx = tx_total; return; }
    const uint32_t dt = ms - last_ms;   // also across the wrap, as are the totals
    if (dt < 1000) return;
    last_ms = ms;
    up_ms += dt;
    part_rx += rx_total - last_rx; part_tx += tx_total - last_tx;
    last_rx = rx_total; last_tx = tx_total;
    part_ms += dt;
    while (part_ms >= 60000) {   // a minute ended, or more if the loop stalled
      rx[head] = (uint16_t)(part_rx < 60000 ? part_rx : 60000);
      tx[head] = (uint16_t)(part_tx < 60000 ? part_tx : 60000);
      head = (head + 1) % MINUTES;
      if (n < MINUTES) n++;
      part_rx = part_tx = 0;
      part_ms -= 60000;
    }
  }
  // Millis on the air in the minute going on and the mins - 1 before it: all of it, or only ours. 'span': the time that covers
  uint32_t air(int mins, bool ours, uint32_t& span) const {
    uint32_t a = part_tx + (ours ? 0 : part_rx);
    span = part_ms;
    for (int i = 0, k = head; i < mins - 1 && i < n; i++) {
      k = (k ? k : MINUTES) - 1;
      a += tx[k] + (ours ? 0 : rx[k]);
      span += 60000;
    }
    return a;
  }
  // Tenths of a percent of the last 10 minutes that the channel carried packets, heard or sent; -1 while too new to say
  int busy() const {
    uint32_t span, a = air(10, false, span);
    if (span < 10000) return -1;
    return (int)((a < span ? a : span) * 1000 / span);
  }
  uint32_t txHour() const { uint32_t span; return air(60, true, span); }   // millis we sent in the last hour
  uint32_t upSecs() const { return (uint32_t)(up_ms / 1000); }
};

inline void uptimeText(char* b, size_t size, uint32_t s) {
  if (s < 60) snprintf(b, size, "%us", (unsigned)s);
  else if (s < 3600) snprintf(b, size, "%um", (unsigned)(s / 60));
  else if (s < 86400) snprintf(b, size, "%uh %um", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
  else snprintf(b, size, "%ud %uh", (unsigned)(s / 86400), (unsigned)(s / 3600 % 24));
}

// ---- the status screen: what's going on, in rows, as on a tool

struct Status {
  const char* clock = "";     // empty if the time isn't known
  const char* date = "";
  int batt = -1;              // percent
  int batt_mv = 0;
  Battery::State charge = Battery::UNKNOWN;
  float hours = -1;           // until empty, or full if charging
  int unread = 0;
  const char* from = "";      // of the newest unread message
  uint32_t from_ago = 0;      // seconds
  int nodes = 0;              // heard in the last day
  int hour = 0;               // of them, in the last hour
  const char* near = "";      // the closest with a position
  float near_km = -1, near_deg = 0;
  bool miles = false;
  int noise = 0;              // dBm
  bool heard = false;         // any packet since it started
  float snr = 0;
  int8_t gps = -1;            // -1: none, 0: no fix, 1: a fix
  int sats = 0;
  float lat = 0, lon = 0;
  uint8_t page = 0;             // 0: the device, 1: the air
  const AirLog* air = nullptr;  // uptime and airtime, if known
};

inline void statusRow(MapCanvas& c, int y, const char* label, const char* value) {
  c.text(font_tiny, 0, y - 1, label);
  char b[48];
  snprintf(b, sizeof(b), "%s", value);
  fitText(font_small, b, 106);
  c.text(font_small, 21, y, b);
}

inline int barPx(uint32_t v, uint32_t full) { return v >= full ? 22 : (int)((v * 22 + full - 1) / full); }

// The second page: since when, how busy the channel is, how much we sent, and the last hour of it, a minute a bar
inline void drawStatusAir(MapCanvas& c, const AirLog* a) {
  char b[32], t[24];
  const char* row[3] = { "-", "-", "-" };
  if (a) {
    uptimeText(b, sizeof(b), a->upSecs());
    row[0] = b;
    const int busy = a->busy();   // tenths of a percent
    if (busy >= 0) snprintf(t, sizeof(t), "%d.%d%% in 10m", busy / 10, busy % 10);
    if (busy >= 0) row[1] = t;
  }
  statusRow(c, 19, "UP", row[0]);
  statusRow(c, 28, "BUSY", row[1]);
  if (a) {
    const uint32_t ms = a->txHour(), pm = (ms + 1800) / 3600;   // and per mille of the hour, as duty cycles go
    snprintf(b, sizeof(b), "%u.%us in 1h, %u.%u%%", (unsigned)(ms / 1000), (unsigned)(ms / 100 % 10), (unsigned)(pm / 10), (unsigned)(pm % 10));
    row[2] = b;
  }
  statusRow(c, 37, "TX", row[2]);
  // the chart: 22 px for 10, 25, 50 or 100 % (the number on the left), whichever the busiest minute fits; ours dotted
  for (int x = 8; x < 128; x += 2) c.pixel(x, 63);
  if (!a || !a->n) return;
  uint32_t peak = 0;
  for (int i = 0; i < a->n; i++) if ((uint32_t)a->rx[i] + a->tx[i] > peak) peak = a->rx[i] + a->tx[i];   // kept from 0 up
  const int pm = peak <= 6000 ? 100 : peak <= 15000 ? 250 : peak <= 30000 ? 500 : 1000;
  const uint32_t full = 60UL * pm;
  for (int i = 0, k = a->head; i < a->n; i++) {
    k = (k ? k : AirLog::MINUTES) - 1;
    const int x = 126 - 2 * i, h = barPx(a->rx[k] + a->tx[k], full), ht = barPx(a->tx[k], full);
    c.rect(x, 64 - h, 2, h - ht);
    for (int y = 64 - ht; y < 64; y++) c.pixel(x + (y & 1), y);
  }
  for (int x = 8; x < 128; x += 4) c.pixel(x, 41);
  snprintf(t, sizeof(t), "%d", pm / 10);   // the tiny font has no %
  c.rect(0, 41, 8, 7, MapCanvas::CLEAR);
  c.text(font_tiny, 0, 46, t);
}

inline void drawStatus(MapCanvas& c, const Status& s) {
  c.clear();
  char b[48], t[24];
  // the time, the date and the battery
  int x = c.text(font_bold, 0, 8, s.clock[0] ? s.clock : "Status");
  if (s.clock[0]) c.text(font_small, x + 4, 8, s.date);
  const bool plugged = s.charge == Battery::CHARGING || s.charge == Battery::FULL || s.charge == Battery::NOT_CHARGING;
  if (s.batt >= 0) {
    snprintf(b, sizeof(b), plugged ? "%d%%+" : "%d%%", s.batt);
    c.textRight(font_bold, 127, 8, b);
  }
  for (int i = 0; i < 128; i += 2) c.pixel(i, 10);
  c.rect(s.page ? 66 : 56, 10, 6, 1);   // which page
  if (s.page) return drawStatusAir(c, s.air);

  if (s.batt >= 0) {
    x = snprintf(b, sizeof(b), "%d.%02dV", s.batt_mv / 1000, (s.batt_mv % 1000) / 10);
    if (s.charge == Battery::FULL) snprintf(b + x, sizeof(b) - x, "  full");
    else if (s.hours >= 0) {
      hoursText(t, sizeof(t), s.hours);
      snprintf(b + x, sizeof(b) - x, s.charge == Battery::CHARGING ? "  full in %s" : "  %s left", t);
    } else if (s.charge == Battery::CHARGING) snprintf(b + x, sizeof(b) - x, "  charging");
    else if (s.charge == Battery::NOT_CHARGING) snprintf(b + x, sizeof(b) - x, "  draining, on usb");
  } else {
    snprintf(b, sizeof(b), "-");
  }
  statusRow(c, 19, "BAT", b);

  if (s.unread) {
    age(t, sizeof(t), s.from_ago);
    snprintf(b, sizeof(b), "%d new, %s %s", s.unread, s.from, t);
  } else {
    snprintf(b, sizeof(b), "none new");
  }
  statusRow(c, 28, "MSG", b);

  snprintf(b, sizeof(b), "%d today, %d in 1h", s.nodes, s.hour);
  statusRow(c, 37, "MESH", b);

  if (s.near_km >= 0) {
    distance(t, sizeof(t), s.near_km, s.miles);
    snprintf(b, sizeof(b), "%s %s %s", t, compassPoint(s.near_deg), s.near);
  } else {
    snprintf(b, sizeof(b), "-");
  }
  statusRow(c, 46, "NEAR", b);

  x = snprintf(b, sizeof(b), "floor %d", s.noise);
  if (s.heard) {   // of the last packet
    const int t10 = abs((int)lroundf(s.snr * 10));
    snprintf(b + x, sizeof(b) - x, "  snr %s%d.%d", s.snr < 0 && t10 ? "-" : "", t10 / 10, t10 % 10);
  }
  statusRow(c, 55, "RF", b);

  if (s.gps < 0) snprintf(b, sizeof(b), "none");
  else if (s.gps == 0) snprintf(b, sizeof(b), "searching, %d sats", s.sats);
  else snprintf(b, sizeof(b), "%.4f %.4f", s.lat, s.lon);
  statusRow(c, 63, "GPS", b);
}

}  // namespace ui2
