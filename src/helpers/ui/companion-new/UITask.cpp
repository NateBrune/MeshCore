#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include "target.h"
#include <time.h>
#include <RTClib.h>
#ifdef ENABLE_WIFI_INTERFACE
  #include <WiFi.h>
#endif

#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS     15000   // 15 seconds
#endif
#define BOOT_SCREEN_MILLIS   3000   // 3 seconds

#ifdef PIN_STATUS_LED
#define LED_ON_MILLIS     20
#define LED_ON_MSG_MILLIS 200
#define LED_CYCLE_MILLIS  4000
#endif

#define LONG_PRESS_MILLIS   1200

// Used both for recent adverts and discovered nodes
#ifndef UI_RECENT_LIST_SIZE
  #define UI_RECENT_LIST_SIZE 4
#endif

#if UI_HAS_JOYSTICK || UI_HAS_ROTARY_INPUT
  #define PRESS_LABEL "press Enter"
#else
  #define PRESS_LABEL "long press"
#endif

// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

#include "icons.h"
#if UI_V2 && defined(NRF52_PLATFORM)   // the inbox is kept in flash, where there's most room
  #include <InternalFileSystem.h>
  #if defined(EXTRAFS) && !defined(QSPIFLASH)
    #include <CustomLFS.h>
    extern CustomLFS ExtraFS;
    #define UI2_FS ExtraFS
  #else
    #define UI2_FS InternalFS
  #endif
  #define UI2_INBOX_FILE "/ui2_inbox"
  #define UI2_INBOX_SAVE_MILLIS (10 * 60000UL)   // at most so often: flash wears
#endif
#if UI_MAP_PAGE
  // some platforms build with -Ofast, which makes this several times larger
  #pragma GCC push_options
  #pragma GCC optimize ("Os")
  #include "MapView.h"
  #if UI_V2
    #include "Ui2.h"
#include "RfTools.h"
  #endif
  #pragma GCC pop_options
#endif
#if UI_V2 && !UI_MAP_PAGE
  #error "UI_V2 needs UI_MAP_PAGE"
#endif

// 2.0: the LED that flashes for unread messages while the screen is off. -D UI_UNREAD_LED=<pin>, or -1 for none.
// Not where the stock status LED (PIN_STATUS_LED) already shows them
#if UI_V2 && !defined(PIN_STATUS_LED)
  #if defined(UI_UNREAD_LED)
    #if UI_UNREAD_LED >= 0
      #define UI_UNREAD_LED_PIN  UI_UNREAD_LED
    #endif
  #elif defined(LED_GREEN)
    #define UI_UNREAD_LED_PIN  LED_GREEN     // RAK4631: the green one. The blue one is Bluetooth's
  #elif defined(LED_BUILTIN)
    #define UI_UNREAD_LED_PIN  LED_BUILTIN   // Heltec T114: its only one, also lit while sending
  #endif
#endif

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long dismiss_after;
  char _version_info[12];
  const char* _build_date;

public:
  SplashScreen(UITask* task, const char* ver, const char* build_date) : _task(task) {
    // strip off dash and commit hash by changing dash to null terminator
    // e.g: v1.2.3-abcdef -> v1.2.3
    const char *dash = strchr(ver, '-');

    int len = dash ? dash - ver : strlen(ver);
    if (len >= sizeof(_version_info)) len = sizeof(_version_info) - 1;
    memcpy(_version_info, ver, len);
    _version_info[len] = 0;

    _build_date = build_date;

    dismiss_after = millis() + BOOT_SCREEN_MILLIS;
  }

  int render(DisplayDriver& display) override {
    // meshcore logo
    display.setColor(UIColor::corp_blue);
    int logoWidth = 128;
    display.drawXbm((display.width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);

    // meshcore website
    const char* website = "https://meshcore.io";
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    uint16_t websiteWidth = display.getTextWidth(website);
    display.setCursor((display.width() - websiteWidth) / 2, 22);
    display.print(website);

    // version info
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 35, _version_info);

    display.setColor(UIColor::secondary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 48, _build_date);

    return 1000;
  }

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

#if ENV_INCLUDE_GPS == 1
// exact period with the largest unit that divides it: "30s", "5m", "2h"
static void formatGpsPeriod(char* buf, size_t size, uint32_t seconds) {
  if (seconds % 3600 == 0) {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  } else if (seconds % 60 == 0) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  }
}

// age of the last fix, rounded down to a single unit: "45s", "12m", "3h"
static void formatFixAge(char* buf, size_t size, uint32_t seconds) {
  if (seconds < 60) {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  } else if (seconds < 3600) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  }
}
#endif

struct AdvertPath {
  char    name[32];
  uint32_t recv_timestamp;
};

class HomeScreen : public UIScreen {
  enum HomePage {
    FIRST,
#if UI_MAP_PAGE
    MAP, RADAR,
#endif
    RECENT,
    RADIO,
#ifdef BLE_PIN_CODE
    BLUETOOTH,
#endif
    ADVERT,
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#if UI_SENSORS_PAGE == 1
    SENSORS,
#endif
#if UI_DISCOVER_SCREEN
    DISCOVERY,
#endif
#ifndef UI_NO_HIBERNATE
    SHUTDOWN,
#endif
    Count    // keep as last
  };

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page;
  bool _shutdown_init;
  int recent_next_idx;
  AdvertPath recent[UI_RECENT_LIST_SIZE];
#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE]; // not circular, latest discovered nodes are not kept
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
#endif

  void renderBatteryIndicator(DisplayDriver& display, uint16_t batteryMilliVolts) {
    // Convert millivolts to percentage
#ifndef BATT_MIN_MILLIVOLTS
  #define BATT_MIN_MILLIVOLTS 3000
#endif
#ifndef BATT_MAX_MILLIVOLTS
  #define BATT_MAX_MILLIVOLTS 4200
#endif
    const int minMilliVolts = BATT_MIN_MILLIVOLTS;
    const int maxMilliVolts = BATT_MAX_MILLIVOLTS;
    int batteryPercentage = ((batteryMilliVolts - minMilliVolts) * 100) / (maxMilliVolts - minMilliVolts);
    if (batteryPercentage < 0) batteryPercentage = 0; // Clamp to 0%
    if (batteryPercentage > 100) batteryPercentage = 100; // Clamp to 100%

    // battery icon
    int iconWidth = 24;
    int iconHeight = 10;
    int iconX = display.width() - iconWidth - 5; // Position the icon near the top-right corner
    int iconY = 0;
    display.setColor(UIColor::title_txt);

    // battery outline
    display.drawRect(iconX, iconY, iconWidth, iconHeight);

    // battery "cap"
    display.fillRect(iconX + iconWidth, iconY + (iconHeight / 4), 3, iconHeight / 2);

    // fill the battery based on the percentage
    int fillWidth = (batteryPercentage * (iconWidth - 4)) / 100;
    display.fillRect(iconX + 2, iconY + 2, fillWidth, iconHeight - 4);

    // while charging, show a bolt (or a plug once full) just left of the battery,
    // keeping the fill bar itself clean and uninterrupted
    bool charging = board.isExternalPowered();
    if (charging) {
      // There's no charge-complete signal on most boards, so "full" is a high
      // voltage band rather than an exact 100% (a real pack rarely reads 4.2V).
      const int BATT_FULL_PCT = 95;
      const uint8_t* symbol = (batteryPercentage >= BATT_FULL_PCT) ? plug_icon : charging_icon;
      display.setColor(UIColor::title_txt);
      display.drawXbm(iconX - 9, iconY + 1, symbol, 8, 8);
    }

    // show muted icon if buzzer is muted (shifted further left when the charging
    // icon already occupies the slot immediately left of the battery)
#ifdef PIN_BUZZER
    if (_task->isBuzzerQuiet()) {
      display.setColor(UIColor::warning_txt);
      display.drawXbm(iconX - (charging ? 18 : 9), iconY + 1, muted_icon, 8, 8);
    }
#endif

#if UI_HAS_JOYSTICK
    // show lock icon left of the other icons when buttons are locked
    if (_task->isLocked()) {
      int x = iconX - (charging ? 18 : 9);
  #ifdef PIN_BUZZER
      if (_task->isBuzzerQuiet()) x -= 9;
  #endif
      display.setColor(UIColor::title_txt);
      display.drawXbm(x, iconY + 1, lock_icon, 8, 8);
    }
#endif
  }

  CayenneLPP sensors_lpp;
  int sensors_nb = 0;
  bool sensors_scroll = false;
  int sensors_scroll_offset = 0;
  int next_sensors_refresh = 0;

  void refresh_sensors() {
    if (millis() > next_sensors_refresh) {
      sensors_lpp.reset();
      sensors_nb = 0;
      sensors_lpp.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      sensors.querySensors(0xFF, sensors_lpp);
      LPPReader reader (sensors_lpp.getBuffer(), sensors_lpp.getSize());
      uint8_t channel, type;
      while(reader.readHeader(channel, type)) {
        reader.skipData(type);
        sensors_nb ++;
      }
      sensors_scroll = sensors_nb > UI_RECENT_LIST_SIZE;
      if (display.isEink()) // preserve eink displays
        next_sensors_refresh = millis() + 60000; // refresh sensor values every 1 min
      else
        next_sensors_refresh = millis() + 5000; // refresh sensor values every 5 sec
    }
  }

public:
  HomeScreen(UITask* task, mesh::RTCClock* rtc, SensorManager* sensors, NodePrefs* node_prefs)
     : _task(task), _rtc(rtc), _sensors(sensors), _node_prefs(node_prefs), _page(0),
       _shutdown_init(false), sensors_lpp(200)
  {
    memset(recent, 0, sizeof(recent));
    recent_next_idx = 0;
  }

#ifdef UI_HAS_TAP_INPUT
  bool isShutdownPage() const {
  #ifndef UI_NO_HIBERNATE
    return _page == HomePage::SHUTDOWN;
  #else
    return false;
  #endif
  }
#endif

#if UI_MAP_PAGE
  int openMapPage() {   // returns the page before
    const int before = _page;
    if (!isMapPage()) _page = HomePage::MAP;   // or the radar, if there's no map here
    return before;
  }
  void setPage(int page) { _page = page; }
  bool isMapPage() const { return _page == HomePage::MAP || _page == HomePage::RADAR; }
  bool isHidden(int page) const {
  #if UI_V2
    if (page == HomePage::RADAR) return true;   // it's the compass, in Tools
  #endif
    return page == HomePage::MAP && !_task->hasMapHere();
  }
  int shownIndex(int page) const { int k = 0; for (int p = 0; p < page; p++) k += !isHidden(p); return k; }
  int shownCount() const { return shownIndex(HomePage::Count); }
#endif

  // Pages drawn on the canvas slide from one to the next, like pages should
  bool onCanvas(int page) const {
  #if UI_V2 && UI_MAP_PAGE
    return page == HomePage::FIRST || page == HomePage::MAP || page == HomePage::RADAR;
  #else
    return false;
  #endif
  }
  void slide(int was, bool forward) {
  #if UI_V2 && UI_MAP_PAGE
    if (onCanvas(was) && onCanvas(_page) && was != _page) _task->motion(forward ? ui2::M_PAGE_NEXT : ui2::M_PAGE_PREV);
  #endif
  }

  void addToRecents(ContactInfo &contact) {
    auto p = &recent[recent_next_idx];
    recent_next_idx = (recent_next_idx + 1) % UI_RECENT_LIST_SIZE;

    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    p->recv_timestamp = _rtc->getCurrentTime();
  }

#if UI_DISCOVER_SCREEN
  bool sendDiscoverRequest() {
    uint8_t cmd_bytes[6];
    cmd_bytes[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1; // DISCOVER_REQ | prefix only
    cmd_bytes[1] = 0xFF;     // Repeaters
    _task->getMesh()->getRNG()->random((uint8_t *) &disc_node_req_tag, 4);  // generate random tag
    memcpy(&cmd_bytes[2], &disc_node_req_tag, 4);
    disc_nodes_count = 0;
    mesh::Packet* req = _task->getMesh()->createControlData(cmd_bytes, sizeof(cmd_bytes));
    if (req) {
      _task->getMesh()->sendZeroHop(req);
      discovery_req_time = millis();
      return true;
    }
    return false;
  }

  void handleDiscoverResponse(const mesh::Packet* packet) {
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0;
      d->snr_in = radio_driver.getLastSNR();
      ContactInfo* c = _task->getMesh()->lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) {
        strncpy(d->name, c->name, 32);
      } else {
        d->name[0] = 0;
      }
    }
  }
#endif

  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {  // must wait for USR button to be released
      _task->shutdown();
    }
  }

  int render(DisplayDriver& display) override {
#if UI_MAP_PAGE
    if (isHidden(HomePage::MAP) && _page == HomePage::MAP) _page = HomePage::RADAR;   // shown for packets, also when not in the row
    if (isMapPage()) return _task->renderMap(display, shownIndex(_page), shownCount(), _page == HomePage::RADAR);
#endif
#if UI_V2
    if (_page == HomePage::FIRST) return _task->renderHome2(display);
#endif
    display.setColor(UIColor::title_bkg);
    display.fillRect(0, 0, display.width(), 12);
    char tmp[80];
    // node name
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    char filtered_name[sizeof(_node_prefs->node_name)];
    display.translateUTF8ToBlocks(filtered_name, _node_prefs->node_name, sizeof(filtered_name));
    display.setCursor(0, 2);
    display.print(filtered_name);

    // battery voltage
    renderBatteryIndicator(display, _task->getBattMilliVolts());

    // curr page indicator
    if (UIColor::title_bkg == UIColor::window_bkg) {
      display.setColor(UIColor::title_txt);
    } else {
      display.setColor(UIColor::title_bkg);
    }
    int y = 14;
    int x = display.width() / 2 - 5 * (HomePage::Count-1);
#if UI_MAP_PAGE
    x += 5 * (HomePage::Count - shownCount());
#endif
    for (uint8_t i = 0; i < HomePage::Count; i++, x += 10) {
#if UI_MAP_PAGE
      if (isHidden(i)) { x -= 10; continue; }
#endif
      if (i == _page) {
        display.fillRect(x-1, y-1, 4, 4);
      } else {
        display.fillRect(x, y, 2, 2);
      }
    }

    if (_page == HomePage::FIRST) {
      static constexpr uint32_t MIN_VALID_RTC_EPOCH = 1735689600UL; // 2025-01-01 00:00:00 UTC
      uint32_t raw_now = _rtc->getCurrentTime();
      bool rtc_valid = (raw_now >= MIN_VALID_RTC_EPOCH);
      const bool compact_screen = (display.height() < 120);

      char time_str[8] = "--:--";
      char date_str[12] = "";
      if (_node_prefs->ui_show_clock) {
        if (rtc_valid) {
          uint32_t local_now = (uint32_t)((int64_t)raw_now + (int64_t)(_node_prefs->tz_offset * 3600.0f));
          DateTime dt (local_now);
          snprintf(time_str, sizeof(time_str), "%02d:%02d", dt.hour(), dt.minute());
          if (compact_screen) {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%02d", dt.day(), dt.month(), dt.year() % 100);
          } else {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%d", dt.day(), dt.month(), dt.year());
          }
        } else {
          strcpy(date_str, compact_screen ? "--/--/--" : "--/--/----");
        }
      }

      if (_node_prefs->ui_show_clock && compact_screen) {
        display.setColor(UIColor::primary_txt);
        display.setTextSize(1);
        snprintf(tmp, sizeof(tmp), "MSG:%d", _task->getMsgCount());
        display.drawTextLeftAlign(0, 19, tmp);
        display.setColor(UIColor::secondary_txt);
        display.drawTextRightAlign(display.width() - 1, 19, date_str);

        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        display.setTextSize(1);
        display.drawTextCentered(display.width() / 2, 29, time_str);
        IPAddress ip = WiFi.localIP();
        snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        display.drawTextCentered(display.width() / 2, 40, tmp);
        #else
        display.setTextSize(2);
        display.drawTextCentered(display.width() / 2, 30, time_str);
        #endif

        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 51, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          snprintf(tmp, sizeof(tmp), "Pin:%lu", (unsigned long)_task->getBLEPin());
          display.drawTextCentered(display.width() / 2, 51, tmp);
        }
      } else {
        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        // smaller unread message ui for wifi variants
        display.setTextSize(1);
        sprintf(tmp, "Unread Msg: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #else
        // larger unread message ui for non wifi variants
        display.setTextSize(2);
        sprintf(tmp, "MSG: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #endif
        if (_node_prefs->ui_show_clock) {
          display.setTextSize(3);
          display.drawTextCentered(display.width() / 2, 60, time_str);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 80, date_str);
        }
        #ifdef ENABLE_WIFI_INTERFACE
          IPAddress ip = WiFi.localIP();
          snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 32, tmp);
        #endif
        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          if (_node_prefs->ui_show_clock)
            display.drawTextCentered(display.width() / 2, 110, "< Connected >");
          else
            display.drawTextCentered(display.width() / 2, 43, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          sprintf(tmp, "Pin:%lu", (unsigned long)_task->getBLEPin());
          if (_node_prefs->ui_show_clock) {
            display.setTextSize(1);
            display.drawTextCentered(display.width() / 2, 110, tmp);
          } else {
            display.setTextSize(2);
            display.drawTextCentered(display.width() / 2, 43, tmp);
          }
        }
      }
    } else if (_page == HomePage::RECENT) {
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0, k = recent_next_idx; i < UI_RECENT_LIST_SIZE; i++, k = (k + 1) % UI_RECENT_LIST_SIZE) {
        auto a = &recent[k];
        if (a->name[0] == 0) continue;  // empty slot
        int secs = _rtc->getCurrentTime() - a->recv_timestamp;
        if (secs < 60) {
          sprintf(tmp, "%ds", secs);
        } else if (secs < 60*60) {
          sprintf(tmp, "%dm", secs / 60);
        } else {
          sprintf(tmp, "%dh", secs / (60*60));
        }

        int timestamp_width = display.getTextWidth(tmp);
        int max_name_width = display.width() - timestamp_width - 1;

        char filtered_recent_name[sizeof(a->name)];
        display.translateUTF8ToBlocks(filtered_recent_name, a->name, sizeof(filtered_recent_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_recent_name);
        display.setCursor(display.width() - timestamp_width - 1, y);
        display.print(tmp);
        y += 11;
      }
      if (y == 20) {
        display.drawTextCentered(display.width() / 2, 32, "No recent adverts");
      }
    } else if (_page == HomePage::RADIO) {
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      // freq / sf
      display.setCursor(0, 20);
      sprintf(tmp, "FQ: %06.3f   SF: %d", _node_prefs->freq, _node_prefs->sf);
      display.print(tmp);

      display.setCursor(0, 31);
      sprintf(tmp, "BW: %03.2f     CR: %d", _node_prefs->bw, _node_prefs->cr);
      display.print(tmp);

      // tx power,  noise floor
      display.setCursor(0, 42);
      sprintf(tmp, "TX: %ddBm", _node_prefs->tx_power_dbm);
      display.print(tmp);
      display.setCursor(0, 53);
      sprintf(tmp, "Noise floor: %d", radio_driver.getNoiseFloor());
      display.print(tmp);
#ifdef BLE_PIN_CODE
    } else if (_page == HomePage::BLUETOOTH) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18,
          _task->isBluetoothEnabled() ? bluetooth_on : bluetooth_off,
          32, 32);
      display.setColor(UIColor::secondary_txt);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, 64 - 11, "toggle: " PRESS_LABEL);
#endif
    } else if (_page == HomePage::ADVERT) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18, advert_icon, 32, 32);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, 64 - 11, "advert: " PRESS_LABEL);
#if ENV_INCLUDE_GPS == 1
    } else if (_page == HomePage::GPS) {
      LocationProvider* nmea = sensors.getLocationProvider();
      char buf[50];
      int y = 18;
      bool gps_state = _task->getGPSState();
      bool hw_gps_state = nmea != NULL && nmea->isHardwareEnabled();
      uint32_t period = nmea != NULL ? nmea->getGpsPeriod() : 0;
      char fix_buf[12] = "";
      bool hasFix = false;
      if (nmea != NULL) {
        uint32_t fix_age = nmea->getLastFixAge();
        if (fix_age == UINT32_MAX) {
          strcpy(fix_buf, "no fix");
        } else {
          formatFixAge(fix_buf, sizeof(fix_buf), fix_age);
          hasFix = true;
        }
      }
      if (nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state) {
        strcpy(buf, gps_state ? "gps off(hw)" : "gps off(sw)");
      } else if (!gps_state) {
        strcpy(buf, "gps off");
      } else if (period == 0) {
        strcpy(buf, "gps on");
      } else {
        char per[12];
        formatGpsPeriod(per, sizeof(per), period);
        snprintf(buf, sizeof(buf), "%s (%s)", nmea != NULL && nmea->isActive() ? "active" : "sleep", per);
      }
      display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0, y, buf);
      if (nmea == NULL) {
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "Can't access GPS");
      } else {
        display.setColor(UIColor::primary_txt);
        display.drawTextRightAlign(display.width()-1, y, fix_buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "sat");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%d", nmea->satellitesCount());
        display.drawTextRightAlign(display.width()-1, y, buf);
        if (!hasFix) return 5000;
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "pos");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.4f %.4f",
          nmea->getLatitude()/1000000., nmea->getLongitude()/1000000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "alt");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.2f", nmea->getAltitude()/1000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
      }
#endif
#if UI_SENSORS_PAGE == 1
    } else if (_page == HomePage::SENSORS) {
      int y = 18;
      refresh_sensors();
      if (sensors_nb == 0) {
        display.setColor(UIColor::primary_txt);
        display.drawTextCentered(display.width() / 2, 32, "No sensor readings");
        return 5000;
      }
      char buf[30];
      char name[30];
      LPPReader r(sensors_lpp.getBuffer(), sensors_lpp.getSize());

      for (int i = 0; i < sensors_scroll_offset; i++) {
        uint8_t channel, type;
        r.readHeader(channel, type);
        r.skipData(type);
      }

      for (int i = 0; i < (sensors_scroll?UI_RECENT_LIST_SIZE:sensors_nb); i++) {
        uint8_t channel, type;
        if (!r.readHeader(channel, type)) { // reached end, reset
          r.reset();
          r.readHeader(channel, type);
        }

        display.setCursor(0, y);
        float v;
        switch (type) {
          case LPP_GPS: // GPS
            float lat, lon, alt;
            r.readGPS(lat, lon, alt);
            strcpy(name, "gps"); sprintf(buf, "%.4f %.4f", lat, lon);
            break;
          case LPP_VOLTAGE:
            r.readVoltage(v);
            strcpy(name, "voltage"); sprintf(buf, "%6.2f", v);
            break;
          case LPP_CURRENT:
            r.readCurrent(v);
            strcpy(name, "current"); sprintf(buf, "%.3f", v);
            break;
          case LPP_TEMPERATURE:
            r.readTemperature(v);
            strcpy(name, "temperature"); sprintf(buf, "%.2f", v);
            break;
          case LPP_RELATIVE_HUMIDITY:
            r.readRelativeHumidity(v);
            strcpy(name, "humidity"); sprintf(buf, "%.2f", v);
            break;
          case LPP_BAROMETRIC_PRESSURE:
            r.readPressure(v);
            strcpy(name, "pressure"); sprintf(buf, "%.2f", v);
            break;
          case LPP_ALTITUDE:
            r.readAltitude(v);
            strcpy(name, "altitude"); sprintf(buf, "%.0f", v);
            break;
          case LPP_POWER:
            r.readPower(v);
            strcpy(name, "power"); sprintf(buf, "%6.2f", v);
            break;
          default:
            r.skipData(type);
            strcpy(name, "unk"); sprintf(buf, "");
        }
        display.setCursor(0, y);
        display.setColor(UIColor::secondary_txt);
        display.print(name);
        display.setColor(UIColor::primary_txt);
        display.setCursor(
          display.width()-display.getTextWidth(buf)-1, y
        );
        display.print(buf);
        y = y + 12;
      }
      if (sensors_scroll) sensors_scroll_offset = (sensors_scroll_offset+1)%sensors_nb;
      else sensors_scroll_offset = 0;
#endif
#if UI_DISCOVER_SCREEN
    } else if (_page == HomePage::DISCOVERY) {
      int count = disc_nodes_count;
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0; i < count; i++, y += 11) {
        char name[32];
        auto a = &discovered[i];
        if ((a->name[0] == 0) || !_node_prefs->ui_nd_name) {
          mesh::Utils::toHex(name, a->pubkey_prefix, 4);
        } else {
          strncpy(name, a->name, 32);
        }
        char filtered_name[sizeof(name)];
        char snr_s[12];
        if (strlen(name) <= 8) { // display snr_o
          sprintf(snr_s, "%02.1f>%02.1f", a->snr_out, a->snr_in);
        } else {
          sprintf(snr_s, "%02.1f", a->snr_in);
        }
        int snr_width = display.getTextWidth(snr_s);
        int max_name_width = display.width() - snr_width - 1;
        display.translateUTF8ToBlocks(filtered_name, name, sizeof(filtered_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_name);
        display.setCursor(display.width() - snr_width - 1, y);
        display.print(snr_s);
      }
      if (millis() < discovery_req_time + 5000) {
        return 1000; // more frequent updates just after req
      } else if (count < DISCOVERED_NODES_TABLE_SIZE -1) { // show only 5 sec after last disc
        y = 10 + 11 * DISCOVERED_NODES_TABLE_SIZE;
        display.drawTextCentered(display.width() / 2, y, "discover: " PRESS_LABEL);
      }
#endif
#ifndef UI_NO_HIBERNATE
    } else if (_page == HomePage::SHUTDOWN) {
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      if (_shutdown_init) {
        display.setColor(UIColor::warning_txt);
        display.drawTextCentered(display.width() / 2, 34, "hibernating...");
      } else {
        display.setColor(UIColor::secondary_txt);
        display.drawXbm((display.width() - 32) / 2, 18, power_icon, 32, 32);
        display.drawTextCentered(display.width() / 2, 64 - 11, "hibernate:" PRESS_LABEL);
      }
#endif
    }
    return 5000;   // next render after 5000 ms
  }

  bool handleInput(char c) override {
#if UI_MAP_PAGE
    if (isMapPage() && _task->handleMapInput(c)) return true;
    if (c == KEY_ENTER && _page == HomePage::FIRST) {
  #if UI_V2
      _task->openHomeRing();
  #else
      _task->startIdle();
  #endif
      return true;
    }
#endif
    if (c == KEY_LEFT || c == KEY_PREV) {
      const int was = _page;
      _page = (_page + HomePage::Count - 1) % HomePage::Count;
#if UI_MAP_PAGE
      while (isHidden(_page)) _page = (_page + HomePage::Count - 1) % HomePage::Count;
#endif
      slide(was, false);
      return true;
    }
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      const int was = _page;
      _page = (_page + 1) % HomePage::Count;
#if UI_MAP_PAGE
      while (isHidden(_page)) _page = (_page + 1) % HomePage::Count;
#endif
      slide(was, true);
      if (_page == HomePage::RECENT) {
        _task->showAlert("Recent adverts", 800);
      }
#if UI_DISCOVER_SCREEN
      if (_page == HomePage::DISCOVERY) {
        _task->showAlert("Repeater disc", 800);
      }
#endif
      return true;
    }
#ifdef BLE_PIN_CODE
    if (c == KEY_ENTER && _page == HomePage::BLUETOOTH) {
      if (_task->isBluetoothEnabled()) {  // toggle Bluetooth on/off
        _task->disableBluetooth();
      } else {
        _task->enableBluetooth();
      }
      return true;
    }
#endif
    if (c == KEY_ENTER && _page == HomePage::ADVERT) {
      _task->notify(UIEventType::ack);

      mesh::Packet* pkt;
      if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name);
      } else {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        _task->getMesh()->sendZeroHop(pkt);
        _task->showAlert("Advert sent!", 1000);
      } else {
        _task->showAlert("Advert failed..", 1000);
      }
      return true;
    }
#if ENV_INCLUDE_GPS == 1
    if (c == KEY_ENTER && _page == HomePage::GPS) {
      if (_node_prefs->ui_gps_action == 1) _task->triggerGPS(); else _task->toggleGPS();
      return true;
    }
#endif
#if UI_SENSORS_PAGE == 1
    if (c == KEY_ENTER && _page == HomePage::SENSORS) {
      _task->toggleGPS();
      next_sensors_refresh=0;
      return true;
    }
#endif
#if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::DISCOVERY) {
      if (millis() > discovery_req_time + 5000) { // rate limiter
        sendDiscoverRequest();
      }
      return true;
    }
    if (c == KEY_SELECT && _page == HomePage::DISCOVERY) {
      _node_prefs->ui_nd_name = !_node_prefs->ui_nd_name;
      return true;
    }
#endif
#ifndef UI_NO_HIBERNATE
    if (c == KEY_ENTER && _page == HomePage::SHUTDOWN) {
      _shutdown_init = true;  // need to wait for button to be released
      return true;
    }
#endif
    return false;
  }
};

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 78
#endif

class MsgPreviewScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;

  struct MsgEntry {
    uint32_t timestamp;
    char origin[62];
    char msg[UI_MSG_PREVIEW_SIZE];
  };
  #define MAX_UNREAD_MSGS   32
  int num_unread;
  int head = MAX_UNREAD_MSGS - 1; // index of latest unread message
  MsgEntry unread[MAX_UNREAD_MSGS];

public:
  MsgPreviewScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { num_unread = 0; }

  void addPreview(uint8_t path_count, const char* from_name, const char* msg) {
    head = (head + 1) % MAX_UNREAD_MSGS;
    if (num_unread < MAX_UNREAD_MSGS) num_unread++;

    auto p = &unread[head];
    p->timestamp = _rtc->getCurrentTime();
    if (path_count == 0xFF) {
      snprintf(p->origin, sizeof(p->origin), "(D) %s:", from_name);
    } else {
      snprintf(p->origin, sizeof(p->origin), "(%d) %s:", (uint32_t) path_count, from_name);
    }
    StrHelper::strncpy(p->msg, msg, sizeof(p->msg));
  }

  int render(DisplayDriver& display) override {
    char tmp[16];
    display.setCursor(0, 0);
    display.setTextSize(1);
    display.setColor(UIColor::corp_blue);
    sprintf(tmp, "Unread: %d", num_unread);
    display.print(tmp);

    auto p = &unread[head];

    int secs = _rtc->getCurrentTime() - p->timestamp;
    if (secs < 60) {
      sprintf(tmp, "%ds", secs);
    } else if (secs < 60*60) {
      sprintf(tmp, "%dm", secs / 60);
    } else {
      sprintf(tmp, "%dh", secs / (60*60));
    }
    display.setCursor(display.width() - display.getTextWidth(tmp) - 2, 0);
    display.print(tmp);

    display.drawRect(0, 11, display.width(), 1);  // horiz line

    display.setCursor(0, 14);
    display.setColor(UIColor::secondary_txt);
    char filtered_origin[sizeof(p->origin)];
    display.translateUTF8ToBlocks(filtered_origin, p->origin, sizeof(filtered_origin));
    display.print(filtered_origin);

    display.setCursor(0, 25);
    display.setColor(UIColor::primary_txt);
    char filtered_msg[sizeof(p->msg)];
    display.translateUTF8ToBlocks(filtered_msg, p->msg, sizeof(filtered_msg));
    display.printWordWrap(filtered_msg, display.width());

    return display.isEink() ? 10000 : 1000; // 10 s for eink
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      head = (head + MAX_UNREAD_MSGS - 1) % MAX_UNREAD_MSGS;
      num_unread--;
      if (num_unread == 0) {
        _task->gotoHomeScreen();
      }
      return true;
    }
    if (c == KEY_ENTER) {
      num_unread = 0;  // clear unread queue
      _task->gotoHomeScreen();
      return true;
    }
    return false;
  }
};

#if UI_V2
// The 2.0 screens other than home: action rings, inbox, conversation feed, quick replies, SOS
class Ui2Screen : public UIScreen {
public:
  enum Mode { RING, INBOX, CHAT, CHAT_RING, PICK, SENDING, SOS, TYPE };
  enum RingItem { R_INBOX, R_SOS, R_TOOLS, R_SETTINGS };

private:
  UITask* _task;
  MapCanvas _c;
  Mode _mode = INBOX;
  ui2::Ring _ring;
  ui2::Msg _chat;        // stands for the conversation that is open
  char _ring_title[28];
  char _pending[UI2_TEXT_LEN];   // what is about to be sent
  unsigned long _send_at = 0;
  static const unsigned long UNDO_MILLIS = 2500;
  int _row = 0, _scroll = 0, _pick = 0;
  UIScreen* _back = NULL;
  bool _from_new = false;   // opened for a new message: Done goes back to where we were
  unsigned long _touched = 0;

  // things that glide: the inbox highlight, the reply wheel, the ring pointer and highlight, the feed
  ui2::Glide _hl, _wheel, _turn, _pop, _shift;
  int _wheel_at = 0, _turn_at = 0;   // they count on past the end, so they always move forward
  int _view = 0;                     // the message at the bottom of the feed while it moves
  ui2::Keyboard _kb;
  ui2::Msg _kb_chat = ui2::Msg();   // who the draft in it is for
  ui2::Glide _kb_row, _kb_key;
  int _kb_was_row = 0, _kb_was_key = 0;
  bool _kb_was_in = false;

  void openKeyboard() {
    const uint32_t ms = millis();
    if (_kb.len > 0 && _kb_chat.sameChat(_chat)) _kb.resume(ms);   // what was typed for them before
    else _kb.begin(ms);
    _kb_chat = _chat;
    auto& in = _task->inbox();
    for (int i = in.count() - 1; i >= 0; i--) if (in.at(i).sameChat(_chat)) _kb.learn(in.at(i).text);   // their words
    _kb_row.jump(0); _kb_key.jump(0);
    kbMoved();
    go(TYPE, ui2::M_PUSH);
  }
  void kbMoved() {   // the highlights glide to where the keyboard is now
    const uint32_t ms = millis();
    if (_kb.in_row != _kb_was_in) _kb_key.jump(_kb.key);
    else if (_kb.key != _kb_was_key) _kb_key.run(_kb_key.value(ms), _kb.key, ms, _kb.key == 0 ? 260 : 160);
    if (_kb.row != _kb_was_row) _kb_row.run(_kb_row.value(ms), _kb.row, ms, _kb.row == 0 ? 300 : 180);
    _kb_was_row = _kb.row; _kb_was_key = _kb.key; _kb_was_in = _kb.in_row;
  }

  // Changes what shows, with a motion if it's on the screen
  void go(Mode m, uint8_t motion) {
    if (_task->isCurrent(this)) _task->motion(motion);
    _mode = m;
    _touched = millis();
  }
  void leave(uint8_t motion = ui2::M_POP) {
    _task->motion(motion);
    _task->showScreen(_back && _back != this ? _back : _task->homeScreen());
  }
  void open(Mode m, UIScreen* back) {
    _mode = m;
    if (back != this) _back = back;
    _row = _scroll = _pick = 0;
    _from_new = false;
    _touched = millis();
  }
  void resetRing() {
    _turn_at = 0;
    _turn.jump(0);
    _pop.jump(1);
  }
  void openInbox(uint8_t motion) {
    _task->loadChannels();
    go(INBOX, motion);
    _row = 0;
    _hl.jump(0);
  }
  void openChat(const ui2::Msg& chat, uint8_t motion) {
    _chat = chat;
    _task->inbox().readChat(_chat);
    go(CHAT, motion);
    _scroll = 0;
    _shift.jump(0);
  }
  void done() {
    if (_from_new) leave();
    else openInbox(ui2::M_POP);
  }
  void send(const char* text) {   // after a moment to take it back
    StrHelper::strncpy(_pending, text, sizeof(_pending));
    _send_at = millis() + UNDO_MILLIS;
    go(SENDING, ui2::M_PUSH);
  }
  void sendNow() {
    if (_kb.len > 0 && strcmp(_pending, _kb.text) == 0) _kb.clear();   // the draft went
    go(CHAT, ui2::M_POP);
    if (_task->sendText(_chat, _pending)) rise();
    _scroll = 0;
  }
  // The newest message comes up from below
  void rise() {
    _view = 0;
    _shift.run(ui2::chatStep(_task->inbox(), _chat, 0), 0, millis(), 380);
  }

public:
  Ui2Screen(UITask* task) : _task(task) { memset(&_chat, 0, sizeof(_chat)); }

  void openRing(UIScreen* back) {
    _task->motion(ui2::M_PRESENT);
    _ring.clear("Home");
    _ring.add("Inbox", R_INBOX);
    _ring.add("SOS", R_SOS);
    _ring.add("Tools", R_TOOLS);
    _ring.add("Settings", R_SETTINGS);
    resetRing();
    open(RING, back);
  }
  void openNewest(UIScreen* back) {
    auto& in = _task->inbox();
    if (in.count() == 0) return;
    if (back == this) {
      if (_mode == SOS || _mode == PICK || _mode == CHAT_RING || _mode == SENDING || _mode == TYPE) return;   // don't get in the way
      if (_mode == CHAT && in.at(0).sameChat(_chat)) {   // already looking at it
        if (_scroll > 0) _scroll++;   // keeps the same message in view
        else rise();
        in.readChat(_chat);
        return;
      }
    }
    _task->motion(ui2::M_SHEET_UP);
    open(CHAT, back);
    _chat = in.at(0);
    in.readChat(_chat);
    _shift.jump(0);
    _from_new = true;
  }

  int render(DisplayDriver& display) override {
    auto& in = _task->inbox();
    const uint32_t now = rtc_clock.getCurrentTime();
    const uint32_t ms = millis();
    bool gliding = false;
    switch (_mode) {
      case RING: case CHAT_RING:
        ui2::drawRing(_c, _ring, _turn.value(ms), _pop.value(ms));
        gliding = _turn.moving(ms) || _pop.moving(ms);
        break;
      case INBOX:
        ui2::drawInbox(_c, in, _row, now, _hl.value(ms));
        gliding = _hl.moving(ms);
        break;
      case CHAT:
        gliding = _shift.moving(ms);
        if (gliding) ui2::drawChat(_c, in, _chat, _view, now, _task->here(), (int)lroundf(_shift.value(ms)), _scroll, _from_new);
        else ui2::drawChat(_c, in, _chat, _scroll, now, _task->here(), 0, -1, _from_new);
        break;
      case PICK:
        ui2::drawPicker(_c, _ring_title, _task->replies(), _pick, _wheel.value(ms));
        gliding = _wheel.moving(ms);
        break;
      case TYPE: {
        ui2::drawKeyboard(_c, _kb, _ring_title, ms, _kb_row.value(ms), _kb_key.value(ms));
        gliding = _kb_row.moving(ms) || _kb_key.moving(ms);
        break;
      }
      case SENDING: {
        long left = (long)(_send_at - ms);
        ui2::drawSending(_c, _ring_title, _pending, left > 0 ? left : 0, UNDO_MILLIS);
        break;
      }
      case SOS: {
        double lat, lon;
        ui2::drawSos(_c, _task->sos(), ms, _task->sosTargets(NULL), _task->getPosition(lat, lon));
        break;
      }
    }
    _task->present(display, _c);
    if (gliding) return 15;
    if (_mode == SENDING) return 40;
    if (_mode == TYPE) return 100;   // the cursor, and the highlight moving on
    if (_mode == SOS) return _task->sos().state == ui2::Sos::COUNTDOWN ? 40 : 500;
    return 1000;
  }

  // Called from the main loop, also when another screen is showing, so a message goes out on time
  void tick() {
    if (_mode == SENDING && (long)(millis() - _send_at) >= 0) sendNow();
    if (_mode == TYPE && _task->isCurrent(this) && _kb.tick(millis(), _task->tapping())) { kbMoved(); _task->redraw(); }
  }
  bool typing() const { return _mode == TYPE; }

  void poll() override {
    if (_mode == SENDING) return;
    if (_mode == SOS) {
      if (_task->sos().state == ui2::Sos::OFF) leave(ui2::M_DISMISS);
      return;
    }
    if ((_mode == CHAT_RING || _mode == PICK) && millis() - _touched > 10000) {   // back to the conversation
      go(CHAT, _mode == PICK ? ui2::M_POP : ui2::M_DISMISS);
      return;
    }
    if (_mode == TYPE) {
      if (_kb.paused && _kb.len == 0) {   // round twice and nothing typed: not wanted after all
        go(PICK, ui2::M_POP);
      } else if (millis() - _touched > 45000) {   // a while untouched: put away, kept for next time
        go(CHAT, ui2::M_POP);
        _task->showAlert("Draft kept", 1200);
      }
      return;
    }
    if (millis() - _touched > 30000) leave();   // BACK is also just waiting
  }

  bool handleInput(char c) override {
    _touched = millis();
    const uint32_t ms = millis();
    auto& in = _task->inbox();
    const bool next = c == KEY_NEXT || c == KEY_RIGHT, back = c == KEY_PREV || c == KEY_LEFT, act = c == KEY_ENTER;
    switch (_mode) {
      case RING: case CHAT_RING:
        if (next) {
          _ring.next();
          _turn.set(++_turn_at, ms);
          _pop.run(0, 1, ms, 200);
          break;
        }
        if (_mode == RING) {
          if (back) leave(ui2::M_DISMISS);
          else if (act) {
            switch (_ring.chosen()) {
              case R_INBOX: openInbox(ui2::M_PUSH); break;
              case R_SOS: if (_task->sos().state == ui2::Sos::OFF) _task->startSos(); go(SOS, ui2::M_SHEET_UP); break;
              case R_SETTINGS: _task->openSettings(_back); break;
              case R_TOOLS: _task->openTools(_back); break;
            }
          }
          break;
        }
        if (back) go(CHAT, ui2::M_DISMISS);
        else if (act) {
          switch (_ring.chosen()) {
            case ui2::CHAT_REPLY:
              go(PICK, ui2::M_PUSH);
              _pick = _wheel_at = 0;
              _wheel.jump(0);
              break;
            case ui2::CHAT_OK: send("OK"); break;
            case ui2::CHAT_DONE: done(); break;
            case ui2::CHAT_FIND: _task->motion(ui2::M_PRESENT); _task->findOnMap(_chat); break;
            case ui2::CHAT_POS: {
              double lat, lon;
              char text[48];
              if (_task->getPosition(lat, lon)) {
                ui2::positionText(text, sizeof(text), "My position", lat, lon);
                send(text);
              } else {
                go(CHAT, ui2::M_DISMISS);
                _task->showAlert("No position yet", 1500);
              }
              break;
            }
          }
        }
        break;
      case INBOX: {
        ui2::Inbox::Row rows[UI2_MAX_ROWS];
        int n = in.rows(rows, UI2_MAX_ROWS);
        if (next) {
          _row = (_row + 1) % (n + 1);
          if (_row == 0) _hl.run(_hl.value(ms), 0, ms, 320);   // all the way up
          else _hl.run(_hl.value(ms), _row, ms, 200);
        } else if (back) {
          leave();
        } else if (act) {
          if (_row >= n) leave();
          else openChat(in.chatOf(rows[_row]), ui2::M_PUSH);
        }
        break;
      }
      case CHAT: {
        const int total = in.chatSize(_chat);
        if (next && _from_new) {   // it came in by itself: two taps put it away
          done();
        } else if (next && total > 1) {
          if (_scroll + 1 < total) {   // one older: everything moves down by its height
            const float at = _shift.moving(ms) ? _shift.value(ms) : 0;
            if (!_shift.moving(ms)) _view = _scroll;
            int to = 0;
            for (int k = _view; k <= _scroll; k++) to += ui2::chatStep(in, _chat, k);
            _shift.run(at, to, ms, 260);
            _scroll++;
          } else {   // past the oldest: all the way back to the newest
            int from = 0;
            for (int k = 0; k < _scroll; k++) from += ui2::chatStep(in, _chat, k);
            _view = 0;
            _shift.run(from, 0, ms, 420);
            _scroll = 0;
          }
        } else if (back) {
          done();
        } else if (act) {
          ui2::chatTitle(_ring_title, sizeof(_ring_title), _chat.channel, _chat.name);
          ui2::chatRing(_ring, _ring_title, _task->canFind(_chat));
          resetRing();
          go(CHAT_RING, ui2::M_PRESENT);
        }
        break;
      }
      case PICK:
        if (next) {
          _pick = ++_wheel_at % _task->replies().count();
          _wheel.set(_wheel_at, ms);
        } else if (back) {
          go(CHAT, ui2::M_POP);
        } else if (act) {
          const ui2::Replies& r = _task->replies();
          if (r.isType(_pick)) openKeyboard();
          else if (r.isBack(_pick)) go(CHAT, ui2::M_POP);
          else send(r.at(_pick));
        }
        break;
      case TYPE:
        if (next) {
          _kb.step(ms);
        } else if (back) {
          go(CHAT, ui2::M_POP);
        } else if (act) {
          switch (_kb.pick(ms)) {
            case ui2::Keyboard::SEND: send(_kb.text); break;
            case ui2::Keyboard::QUIT: _kb.clear(); go(CHAT, ui2::M_POP); break;
            default: break;
          }
        }
        kbMoved();
        break;
      case SENDING:
        if (act) sendNow();
        else { go(CHAT, ui2::M_POP); _task->showAlert("Not sent", 1000); }   // undo
        break;
      case SOS:
        if (_task->sos().state == ui2::Sos::COUNTDOWN) {   // any input cancels it
          _task->sos().stop();
          leave(ui2::M_DISMISS);
          _task->showAlert("SOS cancelled", 1500);
        } else if (act) {
          _task->sos().stop();
          leave(ui2::M_DISMISS);
          _task->showAlert("SOS stopped", 1500);
        } else {
          leave(ui2::M_DISMISS);   // it stays on
        }
        break;
    }
    _task->redraw();
    return true;
  }
};
#endif

#if UI_V2
// RF tools: scope, sniffer, fox hunt, range test, spot, link, light. Double tap does the tool's
// thing, triple tap goes back
class ToolsScreen : public UIScreen {
public:
  enum Mode { MENU, PICK, SCOPE, SNIFF, FOX, RANGE, SPOT, SPOT_ASK, LINK, LIGHT, NEAR, TRACE, BATTERY, COMPASS };
  enum Item { T_SCOPE, T_SNIFF, T_NEAR, T_TRACE, T_FOX, T_RANGE, T_SPOT, T_LINK, T_BATTERY, T_LIGHT, T_SHOW, T_COMPASS,
              T_RADAR, T_TOUR, T_LIVE, T_NAMES, T_RCLOCK, T_STATUS, T_LIVER, G_RADIO, G_FIND, G_VIEWS, T_COUNT };
  enum { MENU_ROOM = T_COUNT };   // the most entries a menu list (a group) may have: the size it is copied into

private:
  UITask* _task;
  MapCanvas _c;
  Mode _mode = MENU, _pick_for = FOX, _trace_back = MENU;
  UIScreen* _back = NULL;
  int _sel = 0, _pick = 0, _num_targets = 0, _link_page = 0, _light = 0;
  bool _stats = false;
  ui2::Glide _hl, _pick_hl, _slide_in;
  unsigned long _touched = 0, _last_sample = 0, _fox_ping_at = 0;
  uint32_t _shown_total = 0;
  ui2::Scope _scope;
  ui2::Sniffer _sniff;
  ui2::Fox _fox;
  ui2::RangeTest _range;
  ui2::Spot _spot;
  ui2::Route _route;
  ui2::Neighbours _near;
  ui2::Battery _battery;
  int _battery_page = 0;
  int _near_sel = 0;
  ui2::Glide _near_hl;
  char _route_names[ui2::Route::MAX / 2 + 1][8];
  ui2::Target _target;
  enum { MAX_TARGETS = 12 };
  ui2::Target _targets[MAX_TARGETS + 1];   // the first may be "any signal"
  float _start_lat = 0, _start_lon = 0;
  bool _has_start = false;

  static const ui2::MenuItem* items() {
    static ui2::MenuItem it[] = {
      { "Scope", ui2::I_SCOPE, "" }, { "Sniffer", ui2::I_SNIFF, "" }, { "Nearby", ui2::I_NEAR, "" },
      { "Trace", ui2::I_TRACE, "" }, { "Fox hunt", ui2::I_FOX, "" },
      { "Range test", ui2::I_RANGE, "" }, { "Spot", ui2::I_SPOT, "" }, { "Link", ui2::I_LINK, "" }, { "Battery", ui2::I_BATTERY, "" },
      { "Light", ui2::I_LIGHT, "" }, { "Show", ui2::I_SHOW, "" }, { "Compass", ui2::I_FOX, "" },
      { "Radar", ui2::I_SCOPE, "" }, { "Node tour", ui2::I_NEAR, "" }, { "Live map", ui2::I_TRACE, "" },
      { "Radar names", ui2::I_SCOPE, "" }, { "Radar clock", ui2::I_SCOPE, "" }, { "Status", ui2::I_BATTERY, "" }, { "Live radar", ui2::I_TRACE, "" },
      { "Radio", ui2::I_LINK, "" }, { "Find", ui2::I_FOX, "" }, { "Views", ui2::I_SHOW, "" },
    };
    static_assert(sizeof(it) / sizeof(it[0]) == T_COUNT, "a label for every Tools entry");   // else NULL ones
    return it;
  }
  // The menus: Tools, and in it Radio, Find and Views. Each tool in one place
  int _group = -1;   // -1: the top
  static const uint8_t* groupItems(int g, int& n) {
    static constexpr uint8_t top[] = { G_RADIO, G_FIND, G_VIEWS, T_BATTERY };
    static constexpr uint8_t radio[] = { T_NEAR, T_TRACE, T_SCOPE, T_SNIFF, T_LINK };
    static constexpr uint8_t find[] = { T_FOX, T_RANGE, T_SPOT, T_COMPASS };
    static constexpr uint8_t views[] = { T_STATUS, T_LIVE, T_LIVER, T_RADAR, T_RCLOCK, T_NAMES, T_SHOW, T_TOUR, T_LIGHT };
    // each list fits the buffer render() copies it into, and names entries of items()
    static_assert(sizeof(top) <= MENU_ROOM && sizeof(radio) <= MENU_ROOM && sizeof(find) <= MENU_ROOM
                  && sizeof(views) <= MENU_ROOM, "a Tools group is longer than MENU_ROOM");
    static_assert(ui2::entriesBelow(top, T_COUNT) && ui2::entriesBelow(radio, T_COUNT) && ui2::entriesBelow(find, T_COUNT)
                  && ui2::entriesBelow(views, T_COUNT), "a Tools group names an entry that isn't one");
    static_assert(sizeof(radio) + sizeof(find) + sizeof(views) + sizeof(top) - 3 == G_RADIO, "every tool in one place");
    switch (g) {
      case 0: n = sizeof(radio); return radio;
      case 1: n = sizeof(find); return find;
      case 2: n = sizeof(views); return views;
      default: n = sizeof(top); return top;
    }
  }
  static const char* groupTitle(int g) { return g == 0 ? "Radio" : g == 1 ? "Find" : g == 2 ? "Views" : "Tools"; }
  ui2::MenuItem* liveItems(uint32_t ms) {   // with what each one knows right now
    ui2::MenuItem* it = (ui2::MenuItem*) items();
    for (int i = 0; i < T_COUNT; i++) it[i].detail[0] = 0;
    snprintf(it[T_SCOPE].detail, 16, "%d", radio_driver.getNoiseFloor());
    snprintf(it[T_SNIFF].detail, 16, "%d/min", _sniff.perMinute(ms));
    const int fresh = _near.fresh(ms, 15 * 60);
    if (fresh) { snprintf(it[T_NEAR].detail, 16, "%d", fresh); snprintf(it[G_RADIO].detail, 16, "%d near", fresh); }
    if (_route.answered) snprintf(it[T_TRACE].detail, 16, "%lums", (unsigned long)_route.rtt_ms);
    if (_range.sent) snprintf(it[T_RANGE].detail, 16, "%d/%d", _range.got, _range.sent);
    if (_spot.set) {
      ui2::Here h = _task->here();
      if (h.valid) {
        float km, deg;
        ui2::vectorTo(h, _spot.lat, _spot.lon, km, deg);
        ui2::distance(it[T_SPOT].detail, 16, km, h.miles);
      } else {
        strcpy(it[T_SPOT].detail, "set");
      }
    }
    NodePrefs* p = _task->getNodePrefs();
    snprintf(it[T_LINK].detail, 16, "SF%d", p->sf);
    if (_battery.n) {
      const float h = _battery.hoursLeft();
      char hl[12] = "";
      if (h >= 0 && (_battery.state == ui2::Battery::DRAINING || _battery.state == ui2::Battery::NOT_CHARGING)) { ui2::hoursText(hl, sizeof(hl), h); }
      if (hl[0]) snprintf(it[T_BATTERY].detail, 16, "%s", hl);   // how long it lasts, or how full it is
      else snprintf(it[T_BATTERY].detail, 16, "%d%%", (int)lroundf(_battery.percent()));
    }
    return it;
  }

  void go(Mode m, uint8_t motion) {
    if (_task->isCurrent(this)) _task->motion(motion);
    _mode = m;
    _touched = millis();
  }
  void toMenu() {   // back to the menu it came from
    if (_mode == RANGE) _range.pause();
    _fox.waiting = false;
    go(_mode == TRACE ? _trace_back : MENU, ui2::M_POP);
  }
  void trace() {   // there and back along the known way
    uint8_t path[ui2::Route::MAX];
    int n = 0;
    uint32_t tag, timeout;
    if (_task->pingTarget(_target, tag, timeout, path, &n)) {
      _route.sent(tag, path, n, millis(), timeout);
      for (int i = 0; i <= _route.hops(); i++) _task->nameOf(&_route.hash[i], 1, _route_names[i], sizeof(_route_names[i]));
    } else {
      _task->showAlert("Radio busy", 1000);
    }
  }
  void pickTarget(Mode m) {
    _pick_for = m;
    int k = 0;
    if (m == FOX) {   // the first: any signal at all
      memset(&_targets[0], 0, sizeof(_targets[0]));
      _targets[0].any = true;
      // not strcpy: drawFox (built -Os) has the same text, and GCC keeps one copy, placed unaligned as
      // -Os does, while strcpy here (-O2) copies it 8 bytes at a time with ldm, which needs it aligned:
      // a fault, and the board reset, as Fox hunt opened
      StrHelper::strncpy(_targets[0].name, "Any signal", sizeof(_targets[0].name));
      k = 1;
    }
    _num_targets = k + _task->repeaters(&_targets[k], MAX_TARGETS);
    _trace_back = MENU;
    _pick = 0;
    _pick_hl.jump(0);
    go(PICK, ui2::M_PUSH);
  }
  void startWith(const ui2::Target& t) {
    _target = t;
    if (_pick_for == TRACE) {
      _route = ui2::Route();
      trace();
      go(TRACE, ui2::M_PUSH);
    } else if (_pick_for == FOX) {
      _fox.clear();
      _fox_ping_at = millis();   // the first ping right away
      go(FOX, ui2::M_PUSH);
    } else {
      double lat, lon;
      _has_start = _task->getPosition(lat, lon);
      _start_lat = lat; _start_lon = lon;
      _range.start(millis());
      go(RANGE, ui2::M_PUSH);
    }
  }
  bool ping(uint32_t& tag, uint32_t& timeout) { return _target.repeater && _task->pingTarget(_target, tag, timeout); }

public:
  ToolsScreen(UITask* task) : _task(task) { memset(&_target, 0, sizeof(_target)); }

  void open(UIScreen* back) {
    if (back != this) _back = back;
    _task->motion(ui2::M_PUSH);
    _mode = MENU;
    _group = -1;
    _sel = 0;
    _hl.jump(0);
    _touched = millis();
  }
  bool keepAwake() const { return _mode != MENU && _mode != PICK && _mode != BATTERY; }   // a lit screen would skew it
  const ui2::Battery& battery() const { return _battery; }
  bool compassOpen() const { return _mode == COMPASS; }

  // ---- what the radio hears, also when this isn't showing
  void onPacket(const mesh::Packet* pkt, float rssi, float snr) {
    ui2::Sniffed s;
    s.ms = millis();
    switch (pkt->getPayloadType()) {
      case PAYLOAD_TYPE_ADVERT: s.kind = ui2::K_ADVERT; break;
      case PAYLOAD_TYPE_TXT_MSG: s.kind = ui2::K_DM; break;
      case PAYLOAD_TYPE_GRP_TXT: case PAYLOAD_TYPE_GRP_DATA: s.kind = ui2::K_CHANNEL; break;
      case PAYLOAD_TYPE_ACK: s.kind = ui2::K_ACK; break;
      case PAYLOAD_TYPE_TRACE: s.kind = ui2::K_TRACE; break;
      case PAYLOAD_TYPE_REQ: case PAYLOAD_TYPE_ANON_REQ: s.kind = ui2::K_REQ; break;
      case PAYLOAD_TYPE_RESPONSE: s.kind = ui2::K_RESP; break;
      case PAYLOAD_TYPE_PATH: s.kind = ui2::K_PATH; break;
      case PAYLOAD_TYPE_MULTIPART: case PAYLOAD_TYPE_RAW_CUSTOM: s.kind = ui2::K_DATA; break;
      default: s.kind = ui2::K_OTHER;
    }
    s.flood = pkt->isRouteFlood();
    const int count = s.flood ? pkt->getPathHashCount() : 0, size = pkt->getPathHashSize();
    s.hops = count;
    s.from = count > 0 ? pkt->path[(count - 1) * size] : 0;
    s.len = pkt->payload_len > 255 ? 255 : pkt->payload_len;
    s.air = radio_driver.getEstAirtimeFor(pkt->payload_len + count * size + 2);
    s.rssi = (int8_t)(rssi < -128 ? -128 : rssi > 0 ? 0 : rssi);
    s.snr4 = (int8_t)(snr * 4);
    _sniff.add(s);
    _scope.packet = true;
    // who passed it on to us; or a repeater's own advert, from next door
    if (count > 0) {
      _near.heard(&pkt->path[(count - 1) * size], size, snr, rssi, s.ms);
    } else if (s.flood && s.kind == ui2::K_ADVERT && pkt->payload_len > PUB_KEY_SIZE + 4 + SIGNATURE_SIZE) {
      const uint8_t type = pkt->payload[PUB_KEY_SIZE + 4 + SIGNATURE_SIZE] & 0x0F;
      if (type == ADV_TYPE_REPEATER || type == ADV_TYPE_ROOM) _near.heard(pkt->payload, size, snr, rssi, s.ms);
    }
    // the fox: any signal, or theirs: their advert, or a flood they passed on to us
    if (_mode == FOX) {
      bool theirs = _target.any;
      if (!theirs && pkt->getPayloadType() == PAYLOAD_TYPE_ADVERT && pkt->payload_len >= 6) theirs = memcmp(pkt->payload, _target.key, 6) == 0;
      if (!theirs && count > 0) theirs = memcmp(&pkt->path[(count - 1) * size], _target.key, size) == 0;
      if (theirs) _fox.add(rssi, snr, millis());
    }
    if (_task->isCurrent(this)) _task->redraw();
  }

  // A ping came back: true if it was one of ours
  bool onTrace(uint32_t tag, const uint8_t* snrs, int count, float rssi, float snr) {
    if (_route.answer(tag, snrs, count, snr, millis())) { _task->redraw(); return true; }
    const float up_snr = count > 0 ? (int8_t)snrs[count / 2] / 4.0f : 0;   // how the target heard us
    if (_fox.answer(tag, up_snr, rssi, snr, millis())) { _task->redraw(); return true; }
    float km = 0;
    double lat, lon;
    if (_has_start && _task->getPosition(lat, lon)) {
      ui2::Here h;
      h.valid = true; h.lat = _start_lat; h.lon = _start_lon;
      float deg;
      ui2::vectorTo(h, lat, lon, km, deg);
    }
    if (_range.answer(tag, snr, km)) { _task->markCoverage(true, snr); _task->redraw(); return true; }
    return false;
  }

  // From the main loop, every time
  void tick() {
    const unsigned long ms = millis();
    _battery.tick(ms, rtc_clock.getCurrentTime(), _task->getBattMilliVolts(), _task->externalPower());
    if (_mode == SCOPE && _task->isCurrent(this) && ms - _last_sample >= _scope.every()) {
      _last_sample = ms;
      if (radio_driver.isInRecvMode()) _scope.add((int)radio_driver.getCurrentRSSI());
      _task->redraw();
    }
    if (_fox.timedOut(ms) || _route.timedOut(ms)) _task->redraw();
    if (_route.waiting && _mode == TRACE && _task->isCurrent(this)) _task->redraw();   // the dot on its way
    if (_mode == FOX && _target.repeater && !_fox.waiting && _task->isCurrent(this) && (long)(ms - _fox_ping_at) >= 0) {   // a ping now and then, while watched
      uint32_t tag, timeout;
      if (ping(tag, timeout)) _fox.sent(tag, ms, timeout);
      _fox_ping_at = ms + 15000;
      _task->redraw();
    }
    if (_range.tick(ms)) { _task->markCoverage(false, 0); _task->redraw(); }
    if (_range.due(ms)) {
      uint32_t tag, timeout;
      if (ping(tag, timeout)) _range.didSend(tag, ms, timeout);
      else _range.next_at = ms + 2000;   // no packet free: soon again
      _task->redraw();
    }
  }

  int render(DisplayDriver& display) override {
    if (_mode == COMPASS) return _task->renderCompass(display);   // the radar, to pick someone and go there
    const uint32_t ms = millis(), now = rtc_clock.getCurrentTime();
    bool gliding = false;
    int wait = 1000;
    switch (_mode) {
      case MENU: {
        int n;
        const uint8_t* g = groupItems(_group, n);
        ui2::MenuItem* all = liveItems(ms);
        ui2::MenuItem it[MENU_ROOM];   // room for any group: checked in groupItems()
        for (int i = 0; i < n && i < MENU_ROOM; i++) it[i] = all[g[i]];
        ui2::drawMenu(_c, groupTitle(_group), it, n, _sel, _hl.value(ms));
        gliding = _hl.moving(ms);
        break;
      }
      case COMPASS: break;   // not here
      case PICK: {
        ui2::MenuItem it[MAX_TARGETS + 1];
        for (int i = 0; i < _num_targets; i++) {
          it[i].label = _targets[i].name;
          it[i].icon = _targets[i].any ? ui2::I_SCOPE : _pick_for == FOX ? ui2::I_FOX : _pick_for == TRACE ? ui2::I_TRACE : ui2::I_RANGE;
          it[i].detail[0] = 0;
          if (!_targets[i].any && _targets[i].heard) ui2::age(it[i].detail, 16, now > _targets[i].heard ? now - _targets[i].heard : 0);
        }
        if (_num_targets == 0) {
          _c.clear();
          ui2::header(_c, _pick_for == FOX ? "Hunt whom?" : _pick_for == TRACE ? "Trace to" : "Test with");
          _c.textCentered(font_small, 64, 30, "No repeaters known yet");
          _c.textCentered(font_small, 64, 41, "they show up as they advert");
          ui2::hintBar(_c, NULL, "back");
        } else {
          ui2::drawMenu(_c, _pick_for == FOX ? "Hunt whom?" : _pick_for == TRACE ? "Trace to" : "Test with", it, _num_targets, _pick, _pick_hl.value(ms));
        }
        gliding = _pick_hl.moving(ms);
        break;
      }
      case NEAR: {
        int order[ui2::Neighbours::N];
        _near.ranked(order);
        ui2::MenuItem it[ui2::Neighbours::N];
        static char names[ui2::Neighbours::N][12];
        for (int i = 0; i < _near.n; i++) {
          const ui2::Neighbours::Nb& nb = _near.nb[order[i]];
          _task->nameOf(nb.hash, nb.size, names[i], sizeof(names[i]));
          it[i].label = names[i];
          it[i].icon = ui2::I_BARS0 + ui2::barsFor(_near.snr(order[i]));
          char a[8];
          ui2::age(a, sizeof(a), (ms - nb.ms) / 1000);
          snprintf(it[i].detail, 16, "%+d %s", (int)lroundf(_near.snr(order[i])), a);
        }
        if (_near.n == 0) {
          _c.clear();
          ui2::header(_c, "Nearby");
          _c.textCentered(font_bold, 64, 28, "Listening...");
          _c.textCentered(font_small, 64, 41, "repeaters show up as they relay");
          ui2::hintBar(_c, NULL, "back");
        } else {
          char title[16];
          snprintf(title, sizeof(title), "Nearby %d", _near.n);
          ui2::drawMenu(_c, title, it, _near.n, _near_sel, _near_hl.value(ms));
          if (_near_sel < _near.n) {   // in place of the menu's own
            _c.rect(0, 54, 128, 10, MapCanvas::CLEAR);
            ui2::hintBar(_c, "next", "trace");
          }
        }
        gliding = _near_hl.moving(ms);
        wait = 2000;
        break;
      }
      case TRACE: {
        const char* names[ui2::Route::MAX / 2 + 1];
        for (int i = 0; i <= _route.hops(); i++) names[i] = _route_names[i];
        ui2::drawRoute(_c, _route, _target.name, names, ms);
        if (_route.waiting) gliding = true;
        break;
      }
      case SCOPE:
        ui2::drawScope(_c, _scope, radio_driver.getNoiseFloor());
        wait = _scope.every();
        break;
      case SNIFF:
        if (_sniff.total != _shown_total) {   // a new one slides in
          _slide_in.run(1, 0, ms, 260);
          _shown_total = _sniff.total;
        }
        ui2::drawSniffer(_c, _sniff, ms, _stats, _slide_in.value(ms));
        gliding = _slide_in.moving(ms);
        break;
      case FOX:
        ui2::drawFox(_c, _fox, _target, ms, now, _target.repeater);
        wait = 500;
        break;
      case RANGE:
        ui2::drawRange(_c, _range, _target, ms, _task->getNodePrefs()->ui_miles);
        wait = 250;
        break;
      case SPOT: case SPOT_ASK: {
        ui2::Here h = _task->here();
        if (_mode == SPOT_ASK) {
          _c.clear();
          ui2::header(_c, "Spot");
          _c.textCentered(font_bold, 64, 30, "Move it here?");
          _c.textCentered(font_small, 64, 42, "the old spot is forgotten");
          ui2::hintBar(_c, "no", "yes");
        } else {
          ui2::drawSpot(_c, _spot, h, now);
        }
        wait = 500;
        break;
      }
      case BATTERY:
        ui2::drawBattery(_c, _battery, _battery_page, ms, now);
        wait = 5000;
        break;
      case LINK: {
        ui2::LinkInfo l;
        NodePrefs* p = _task->getNodePrefs();
        l.freq = p->freq; l.bw = p->bw; l.sf = p->sf; l.cr = p->cr; l.tx_dbm = p->tx_power_dbm;
        l.noise = radio_driver.getNoiseFloor();
        l.air_short = radio_driver.getEstAirtimeFor(30);
        l.air_long = radio_driver.getEstAirtimeFor(180);
        l.recv = radio_driver.getPacketsRecv();
        l.errors = radio_driver.getPacketsRecvErrors();
        l.tx_share = _task->mesh()->getTotalAirTime() / (float)(ms ? ms : 1);
        l.rx_share = _task->mesh()->getReceiveAirTime() / (float)(ms ? ms : 1);
        ui2::drawLink(_c, l, _link_page, p->ui_miles);
        break;
      }
      case LIGHT: {   // the whole screen lit, or less of it
        _c.clear();
        const float level = _light == 0 ? 1 : _light == 1 ? 0.5f : 0.25f;
        for (int y = 0; y < MapCanvas::H; y++) for (int x = 0; x < MapCanvas::W; x++) if (ui2::dither(x, y, level)) _c.pixel(x, y);
        if (ms - _touched < 2500) {   // how to use it, for a moment
          _c.rect(14, 24, 100, 16, MapCanvas::CLEAR);
          _c.textCentered(font_small, 64, 35, "2 taps dimmer, 3 off");
        }
        wait = ms - _touched < 2500 ? 300 : 5000;
        break;
      }
    }
    _task->present(display, _c);
    return gliding ? 15 : wait;
  }

  void poll() override {
    if ((_mode == MENU || _mode == PICK) && millis() - _touched > 60000) { _task->motion(ui2::M_POP); _task->showScreen(_back ? _back : _task->homeScreen()); }
  }

  bool handleInput(char c) override {
    _touched = millis();
    const uint32_t ms = millis();
    const bool next = c == KEY_NEXT || c == KEY_RIGHT, back = c == KEY_PREV || c == KEY_LEFT, act = c == KEY_ENTER;
    switch (_mode) {
      case MENU: {
        int n;
        const uint8_t* g = groupItems(_group, n);
        if (next) {
          _sel = (_sel + 1) % (n + 1);
          _hl.run(_hl.value(ms), _sel, ms, _sel == 0 ? 320 : 200);
        } else if ((back || (act && _sel == n)) && _group >= 0) {   // up to Tools, on the group we were in
          int tn;
          const uint8_t* top = groupItems(-1, tn);
          for (int i = 0; i < tn; i++) if (top[i] == G_RADIO + _group) _sel = i;
          _group = -1;
          _hl.jump(_sel);
          _task->motion(ui2::M_POP);
        } else if (back || (act && _sel == n)) {
          _task->motion(ui2::M_POP);
          _task->showScreen(_back ? _back : _task->homeScreen());
        } else if (act) {
          switch (g[_sel]) {
            case G_RADIO: case G_FIND: case G_VIEWS:
              _group = g[_sel] - G_RADIO;
              _sel = 0;
              _hl.jump(0);
              _task->motion(ui2::M_PUSH);
              break;
            case T_COMPASS: go(COMPASS, ui2::M_PUSH); break;
            case T_RADAR: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_RADAR); break;
            case T_TOUR: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_TOUR); break;
            case T_LIVE: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_LIVE); break;
            case T_NAMES: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_NAMES); break;
            case T_RCLOCK: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_CLOCK); break;
            case T_STATUS: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_STATUS); break;
            case T_LIVER: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_LIVE_RADAR); break;
            case T_SCOPE: _scope.clear(); go(SCOPE, ui2::M_PUSH); break;
            case T_SNIFF: _shown_total = _sniff.total; go(SNIFF, ui2::M_PUSH); break;
            case T_FOX: pickTarget(FOX); break;
            case T_TRACE: pickTarget(TRACE); break;
            case T_NEAR: _near_sel = 0; _near_hl.jump(0); go(NEAR, ui2::M_PUSH); break;
            case T_RANGE: pickTarget(RANGE); break;
            case T_SPOT: go(SPOT, ui2::M_PUSH); break;
            case T_LINK: _link_page = 0; go(LINK, ui2::M_PUSH); break;
            case T_BATTERY: _battery_page = 0; go(BATTERY, ui2::M_PUSH); break;
            case T_LIGHT: _light = 0; go(LIGHT, ui2::M_PRESENT); break;
            case T_SHOW: _task->motion(ui2::M_DISMISS); _task->startSaver(MapView::SAVER_SHOW); break;
          }
        }
        break;
      }
      case COMPASS:
        if (!_task->handleMapInput(c)) toMenu();   // two taps all the way out: back
        break;
      case PICK:
        if (next && _num_targets) {
          _pick = (_pick + 1) % (_num_targets + 1);
          _pick_hl.run(_pick_hl.value(ms), _pick, ms, _pick == 0 ? 320 : 200);
        } else if (back || (act && (_pick >= _num_targets))) {
          go(MENU, ui2::M_POP);
        } else if (act) {
          startWith(_targets[_pick]);
        }
        break;
      case NEAR:
        if (next && _near.n) {
          _near_sel = (_near_sel + 1) % (_near.n + 1);
          _near_hl.run(_near_hl.value(ms), _near_sel, ms, _near_sel == 0 ? 320 : 200);
        } else if (back || (act && _near_sel >= _near.n)) {
          go(MENU, ui2::M_POP);
        } else if (act) {   // a trace to it, straight there
          int order[ui2::Neighbours::N];
          _near.ranked(order);
          const ui2::Neighbours::Nb& nb = _near.nb[order[_near_sel]];
          ui2::Target t;
          memset(&t, 0, sizeof(t));
          _task->targetFor(nb.hash, nb.size, t);
          _pick_for = TRACE;
          startWith(t);
          _trace_back = NEAR;
        }
        break;
      case TRACE:
        if (next) { if (!_route.waiting) trace(); }
        else toMenu();
        break;
      case SCOPE:
        if (next) { _scope.span = (_scope.span + 1) % 3; _scope.clear(); }
        else toMenu();
        break;
      case SNIFF:
        if (next) _stats = !_stats;
        else toMenu();
        break;
      case FOX:
        if (next) {
          if (_target.repeater) _fox_ping_at = ms;   // now
          else _fox.clear();
        } else {
          toMenu();
        }
        break;
      case RANGE:
        if (next) {
          if (_range.running) _range.pause(); else _range.resume(ms);
        } else {
          toMenu();
        }
        break;
      case SPOT:
        if (!_spot.set) {
          double lat, lon;
          if (act && _task->getPosition(lat, lon)) {
            _spot.set = true; _spot.lat = lat; _spot.lon = lon; _spot.when = rtc_clock.getCurrentTime();
            _task->mapSpot(lat, lon);
            _task->showAlert("Spot marked", 1200);
          } else {
            toMenu();
          }
        } else if (next) {
          go(SPOT_ASK, ui2::M_PRESENT);
        } else {
          toMenu();
        }
        break;
      case SPOT_ASK: {
        double lat, lon;
        if (act && _task->getPosition(lat, lon)) {
          _spot.lat = lat; _spot.lon = lon; _spot.when = rtc_clock.getCurrentTime();
          _task->mapSpot(lat, lon);
          go(SPOT, ui2::M_DISMISS);
          _task->showAlert("Spot moved", 1200);
        } else {
          go(SPOT, ui2::M_DISMISS);
        }
        break;
      }
      case LINK:
        if (next) _link_page = (_link_page + 1) % 3;
        else toMenu();
        break;
      case BATTERY:
        if (next) _battery_page = (_battery_page + 1) % 4;
        else toMenu();
        break;
      case LIGHT:
        if (next) _light = (_light + 1) % 3;
        else go(MENU, ui2::M_DISMISS);
        break;
    }
    _task->redraw();
    return true;
  }
};
#endif

#if UI_V2
// The first time: learning the two taps by doing them
class HelloScreen : public UIScreen {
  UITask* _task;
  MapCanvas _c;
  int _step = 0;
  unsigned long _no_at = 0, _step_at = 0;

  void step(int s) {
    _task->motion(ui2::M_PUSH);
    _step = s;
    _step_at = millis();
  }
  void no() { _no_at = millis(); }   // that wasn't it: a shake

public:
  HelloScreen(UITask* task) : _task(task) {}

  int render(DisplayDriver& display) override {
    const unsigned long ms = millis();
#ifdef UI_HAS_TAP_INPUT
    ui2::drawHello(_c, _step, ms, true);
#else
    ui2::drawHello(_c, _step, ms, false);   // the button alone
#endif
    ui2::shiftX(_c, ui2::shake(ms - _no_at));
    _task->present(display, _c);
    return 50;   // the dots breathe
  }

  bool handleInput(char c) override {
    const bool next = c == KEY_NEXT || c == KEY_RIGHT, act = c == KEY_ENTER;
    if (millis() - _step_at < 400) return true;   // the taps of the step before
    switch (_step) {
      case 0: if (next) step(1); else no(); break;
      case 1: if (act) step(2); else no(); break;
      default:
        if (next || act) {
          _task->getNodePrefs()->ui_hello = 1;
          _task->mesh()->savePrefs();
          _task->motion(ui2::M_PRESENT);
          _task->showScreen(_task->homeScreen());
        }
    }
    _task->redraw();
    return true;
  }
};
#endif

#if UI_V2
// The few things worth changing on the device, in groups as the Tools are. Two taps: the next one,
// three taps: open a group, or the next value of a setting
class SettingsScreen : public UIScreen {
  enum Item { S_IDLE, S_SAVER, S_LIVE, S_OFF, S_UNITS, S_CLOCK, S_ZONE, S_LED, G_DISPLAY, G_TIME, G_IDLE, S_COUNT };
  enum { MENU_ROOM = S_COUNT };   // the most entries a menu list (a group) may have: the size it is copied into
  UITask* _task;
  MapCanvas _c;
  UIScreen* _back = NULL;
  ui2::GroupNav _nav;
  ui2::Glide _hl;
  unsigned long _touched = 0;
  static const uint16_t OFF_SECS[5];

  // The menus: Settings, and in it Display, Time and Idle. Each setting in one place
  static const uint8_t* groupItems(int g, int& n) {
    static constexpr uint8_t top[] = { G_DISPLAY, G_TIME, G_IDLE };
#ifdef UI_UNREAD_LED_PIN
    static constexpr uint8_t g_display[] = { S_OFF, S_UNITS, S_LED };
#else
    static constexpr uint8_t g_display[] = { S_OFF, S_UNITS };   // no LED to flash
#endif
    static constexpr uint8_t g_time[] = { S_CLOCK, S_ZONE };
    static constexpr uint8_t g_idle[] = { S_IDLE, S_SAVER, S_LIVE };
    // each list fits the buffer render() copies it into, and names entries of render()'s list
    static_assert(sizeof(top) <= MENU_ROOM && sizeof(g_display) <= MENU_ROOM && sizeof(g_time) <= MENU_ROOM
                  && sizeof(g_idle) <= MENU_ROOM, "a Settings group is longer than MENU_ROOM");
    static_assert(ui2::entriesBelow(top, S_COUNT) && ui2::entriesBelow(g_display, S_COUNT) && ui2::entriesBelow(g_time, S_COUNT)
                  && ui2::entriesBelow(g_idle, S_COUNT), "a Settings group names an entry that isn't one");
#ifdef UI_UNREAD_LED_PIN
    static_assert(sizeof(g_display) + sizeof(g_time) + sizeof(g_idle) == G_DISPLAY, "every setting in one place");
#else
    static_assert(sizeof(g_display) + sizeof(g_time) + sizeof(g_idle) == G_DISPLAY - 1, "every setting in one place");
#endif
    switch (g) {
      case 0: n = sizeof(g_display); return g_display;
      case 1: n = sizeof(g_time); return g_time;
      case 2: n = sizeof(g_idle); return g_idle;
      default: n = sizeof(top); return top;
    }
  }
  static const char* groupTitle(int g) { return g == 0 ? "Display" : g == 1 ? "Time" : g == 2 ? "Idle" : "Settings"; }

  void change(int item) {
    NodePrefs* p = _task->getNodePrefs();
    switch (item) {
      case S_IDLE: p->ui_idle = (p->ui_idle + 1) % 3; break;
      case S_SAVER:
        p->ui_saver = (p->ui_saver + 1) % MapView::SAVER_COUNT;
        if (p->ui_saver == MapView::SAVER_LIVE && !_task->mapInstalled()) p->ui_saver++;   // Live radar it is then
        break;
      case S_CLOCK: p->ui_clock12 = !p->ui_clock12; break;
      case S_ZONE: {   // Auto, then each zone from the one Auto has, and back to Auto
        const int here = (int)lroundf(_task->autoZone());
        if (p->ui_tz_auto) { p->ui_tz_auto = 0; p->tz_offset = here + 1 > 14 ? -12 : here + 1; }
        else {
          int z = (int)floorf(p->tz_offset) + 1;
          if (z > 14) z = -12;
          if (z == here) p->ui_tz_auto = 1; else p->tz_offset = z;
        }
        break;
      }
      case S_OFF: {
        int k = 0;
        while (k < 5 && OFF_SECS[k] <= p->ui_auto_off_delay) k++;
        p->ui_auto_off_delay = OFF_SECS[k % 5];
        break;
      }
      case S_UNITS: p->ui_miles = !p->ui_miles; break;
      case S_LED: p->ui_unread_led = !p->ui_unread_led; break;
      case S_LIVE: p->ui_live = (p->ui_live + 1) % 3; break;   // MapView's filter: all, PKT_MESSAGE, PKT_ADVERT
    }
    _task->applySettings();
  }
  void leave() {
    _task->motion(ui2::M_POP);
    _task->showScreen(_back ? _back : _task->homeScreen());
  }

public:
  SettingsScreen(UITask* task) : _task(task) { }
  void open(UIScreen* back) {
    if (back != this) _back = back;
    _nav.reset();
    _hl.jump(0);
    _touched = millis();
    _task->motion(ui2::M_PUSH);
  }

  int render(DisplayDriver& display) override {
    static const char* const idle[3] = { "Off", "Wake up", "Saver" };
    static const char* const savers[MapView::SAVER_COUNT] = { "Show", "Radar", "Node tour", "Live map", "Names", "Clock", "Status", "Live radar" };
    const uint32_t ms = millis();
    NodePrefs* p = _task->getNodePrefs();
    ui2::MenuItem all[] = {
      { "When idle", ui2::I_LIGHT, "" }, { "Saver", ui2::I_SHOW, "" }, { "Live shows", ui2::I_TRACE, "" }, { "Screen off", ui2::I_SCOPE, "" },
      { "Distances", ui2::I_RANGE, "" },
      { "Clock", ui2::I_SHOW, "" }, { "Time zone", ui2::I_SPOT, "" }, { "Unread LED", ui2::I_ADVERT, "" },
      { "Display", ui2::I_LIGHT, "" }, { "Time", ui2::I_SPOT, "" }, { "Idle", ui2::I_SHOW, "" },
    };
    static_assert(sizeof(all) / sizeof(all[0]) == S_COUNT, "a label for every Settings entry");   // else NULL ones
    int n;
    const uint8_t* g = groupItems(_nav.group, n);
    for (int i = 0; i < n; i++) {   // the values, of those shown
      char* d = all[g[i]].detail;
      switch (g[i]) {
        case S_CLOCK: snprintf(d, 16, "%s", p->ui_clock12 ? "12h" : "24h"); break;
        case S_ZONE: {
          const float z = p->ui_tz_auto ? _task->autoZone() : p->tz_offset;
          char zt[10];
          if (z == (int)z) snprintf(zt, sizeof(zt), "%+d", (int)z); else snprintf(zt, sizeof(zt), "%+.1f", z);
          snprintf(d, 16, p->ui_tz_auto ? "auto %s" : "UTC%s", zt);
          break;
        }
        case S_IDLE: snprintf(d, 16, "%s", idle[p->ui_idle % 3]); break;
        case S_SAVER: snprintf(d, 16, "%s", savers[p->ui_saver % MapView::SAVER_COUNT]); break;
        case S_OFF:
          if (p->ui_auto_off_delay == 0) snprintf(d, 16, "never");
          else if (p->ui_auto_off_delay < 60) snprintf(d, 16, "%lus", (unsigned long)p->ui_auto_off_delay);
          else snprintf(d, 16, "%lum", (unsigned long)p->ui_auto_off_delay / 60);
          break;
        case S_UNITS: snprintf(d, 16, "%s", p->ui_miles ? "miles" : "km"); break;
        case S_LED: snprintf(d, 16, "%s", p->ui_unread_led ? "on" : "off"); break;
        case S_LIVE: snprintf(d, 16, "%s", p->ui_live == 1 ? "messages" : p->ui_live == 2 ? "adverts" : "all"); break;
      }
    }
    ui2::MenuItem it[MENU_ROOM];   // room for any group: checked in groupItems()
    for (int i = 0; i < n && i < MENU_ROOM; i++) it[i] = all[g[i]];
    ui2::drawMenu(_c, groupTitle(_nav.group), it, n, _nav.sel, _hl.value(ms));
    if (!_nav.onBack(n) && g[_nav.sel] < G_DISPLAY) {   // what three taps do on a setting
      _c.rect(0, 54, 128, 10, MapCanvas::CLEAR);
      ui2::hintBar(_c, "next", "change");
    }
    _task->present(display, _c);
    return _hl.moving(ms) ? 15 : 1000;
  }

  void poll() override {
    if (millis() - _touched > 30000) leave();
  }

  bool handleInput(char c) override {
    _touched = millis();
    const uint32_t ms = millis();
    const bool next = c == KEY_NEXT || c == KEY_RIGHT, back = c == KEY_PREV || c == KEY_LEFT, act = c == KEY_ENTER;
    int n;
    const uint8_t* g = groupItems(_nav.group, n);
    if (next) {
      _nav.next(n);
      _hl.run(_hl.value(ms), _nav.sel, ms, _nav.sel == 0 ? 320 : 200);
    } else if ((back || (act && _nav.onBack(n))) && _nav.group >= 0) {   // up to Settings, on the group we were in
      int tn;
      const uint8_t* top = groupItems(-1, tn);
      _nav.up(top, tn, G_DISPLAY + _nav.group);
      _hl.jump(_nav.sel);
      _task->motion(ui2::M_POP);
    } else if (back || (act && _nav.onBack(n))) {
      leave();
    } else if (act) {
      if (g[_nav.sel] >= G_DISPLAY) {
        _nav.enter(g[_nav.sel] - G_DISPLAY);
        _hl.jump(0);
        _task->motion(ui2::M_PUSH);
      } else {
        change(g[_nav.sel]);
      }
    }
    _task->redraw();
    return true;
  }
};
const uint16_t SettingsScreen::OFF_SECS[5] = { 15, 30, 60, 120, 300 };
#endif

#if UI_MAP_PAGE
class IdleScreen : public UIScreen {
  UITask* _task;
public:
  IdleScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& display) override { return _task->renderIdle(display); }
};

#define MAP_UPDATE_MILLIS    10000
#define PEEK_PACKET_MILLIS    9000   // how long a packet lights up the map
#define PEEK_MAX_MILLIS      30000   // the longest time if more of them follow
#define PEEK_PAUSE_MILLIS    10000   // and the pause after that
#define STATUS_LIT_MILLIS    12000   // the status screensaver: on for this long every minute
#define STATUS_DARK_MILLIS   48000
#define LIVE_QUIET_MILLIS    1500    // Live: dark again this long after a packet was shown
#define PEEK_TRACE_MILLIS    60000   // the answer to a ping or trace
#ifndef IDLE_MIN_MILLIVOLTS
  #define IDLE_MIN_MILLIVOLTS 3550   // the idle show doesn't run the battery down
#endif

#if UI_V2
  #define drawMapView(display, view) present(display, (view).canvas())
#else
static void drawMapView(DisplayDriver& display, const MapView& view) {
  static uint8_t bits[MapCanvas::W * MapCanvas::H / 8];
  view.canvas().copyTo(bits);
  display.setColor(UIColor::primary_txt);
  display.drawXbm((display.width() - MapCanvas::W) / 2, (display.height() - MapCanvas::H) / 2, bits, MapCanvas::W, MapCanvas::H);
}
#endif

void UITask::updateMap() {
  // position, also moves with GPS
  bool valid = _sensors != NULL && (_sensors->node_lat != 0 || _sensors->node_lon != 0);
  map_view->setPosition(valid, valid ? _sensors->node_lat : 0, valid ? _sensors->node_lon : 0, millis());
  map_view->setMiles(_node_prefs->ui_miles);
  map_view->setRadio(_node_prefs->tx_power_dbm, _node_prefs->freq, _node_prefs->bw, _node_prefs->sf);

  if (_next_map_update != 0 && (long)(millis() - _next_map_update) < 0) return;
  _next_map_update = millis() + MAP_UPDATE_MILLIS;
  map_view->clearNodes();
  ContactInfo contact;
  ContactsIterator iter = the_mesh->startContactsIterator();
  while (iter.hasNext(the_mesh, contact)) {
    if (contact.gps_lat == 0 && contact.gps_lon == 0) continue;
    map_view->addNode(contact.id.pub_key, contact.name, contact.gps_lat / 1000000.0f, contact.gps_lon / 1000000.0f, contact.lastmod,
                      contact.type == ADV_TYPE_REPEATER || contact.type == ADV_TYPE_ROOM, contact.isFav());
  }
}

// GPS measures how we move, and the accelerometer tells if we walk
void UITask::updateHeading() {
#if ENV_INCLUDE_GPS == 1
  LocationProvider* gps = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  map_view->setGpsOn(gps != NULL && gps->isActive());
  if (gps != NULL) {
    const LocationProvider::Motion m = gps->getMotion();
    if (m.valid && m.measuredAt != _last_motion && millis() - m.measuredAt < 2000) {
      _last_motion = m.measuredAt;
      map_view->onMotion(m.speed, m.course, millis());
    }
  }
#else
  map_view->setGpsOn(false);
#endif
#ifdef UI_HAS_TAP_INPUT
  if ((long)(millis() - _next_accel) < 0) return;
  _next_accel = millis() + 40;
  int x, y, z;
  if (tap_input.readAcceleration(x, y, z)) map_view->onAccel(x, y, z, millis());
#endif
}

bool UITask::hasMapHere() {
  updateMap();
  return map_view->hasMapHere();
}

// The map and the radar keep the screen on, unless the battery is low
bool UITask::isWatchingMap() {
  return curr == home && ((HomeScreen *) home)->isMapPage() && !isLowForIdle();
}

// The map, the radar or the compass tool: they turn with us
bool UITask::wantsHeading() {
#if UI_V2
  if (curr == tools_screen && ((ToolsScreen *) tools_screen)->compassOpen()) return true;
#endif
  return isWatchingMap();
}

int UITask::renderMap(DisplayDriver& display, int page, int num_pages, bool radar) {
  updateMap();
  int next = map_view->renderPage(millis(), rtc_clock.getCurrentTime(), page, num_pages, radar);
  drawMapView(display, *map_view);
  return next;
}

int UITask::renderIdle(DisplayDriver& display) {
  static const char* const days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
  static const char* const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
  updateMap();
  uint32_t now = rtc_clock.getCurrentTime();
  char clock[10] = "", date[16] = "";
  if (_node_prefs->ui_show_clock && now > 1735689600UL) {   // 2025-01-01, else the clock isn't set
#if UI_V2
    DateTime dt((uint32_t)((int64_t)now + utcOffset(now)));
    ui2::clockText(clock, sizeof(clock), dt.hour(), dt.minute(), _node_prefs->ui_clock12);
#else
    DateTime dt((uint32_t)((int64_t)now + (int64_t)(_node_prefs->tz_offset * 3600.0f)));
    snprintf(clock, sizeof(clock), "%02d:%02d", dt.hour(), dt.minute());
#endif
    snprintf(date, sizeof(date), "%s %d %s", days[dt.dayOfTheWeek() % 7], dt.day(), months[(dt.month() - 1) % 12]);
  }
#if UI_V2
  if (map_view->getSaver() == MapView::SAVER_STATUS) {
    MapCanvas& c = map_view->canvas();
    ui2::drawStatus(c, status(now, clock, date));
    present(display, c);
    return 1000;
  }
#endif
  int next = map_view->renderIdle(millis(), now, clock, date, before_idle == msg_preview);
  drawMapView(display, *map_view);
  return next;
}

bool UITask::handleMapInput(char c) {
  MapView::Key k = c == KEY_NEXT || c == KEY_RIGHT ? MapView::NEXT : c == KEY_PREV || c == KEY_LEFT ? MapView::PREV
                 : c == KEY_ENTER ? MapView::ENTER : MapView::KEY_NONE;
  return k != MapView::KEY_NONE && map_view->onKey(k, millis());
}

void UITask::startIdle() {
  if (curr != idle) before_idle = curr;
  setCurrScreen(idle);
  _status_lit = millis();
#if UI_V2
  map_view->liveReset(millis());
#endif
}

#if UI_V2
static ui2::AirLog air_log;   // uptime and the last hour of airtime, for the status screen
static void statusTick(const BaseChatMesh* mesh) {   // from the loop: it keeps the time itself, a sample a second
  if (mesh) air_log.tick(millis(), (uint32_t)mesh->getReceiveAirTime(), (uint32_t)mesh->getTotalAirTime());
}

// What the status screen shows
ui2::Status UITask::status(uint32_t now, const char* clock, const char* date) {
  ui2::Status s;
  s.clock = clock;
  s.date = date;
  s.page = (millis() - _status_lit) / 6000 % 2;   // two pages, 6 s each, from the first each time it lights
  s.air = &air_log;
  const ui2::Battery& b = ((ToolsScreen *) tools_screen)->battery();
  if (b.n) {
    s.batt = (int)lroundf(b.percent());
    s.batt_mv = b.at(0);
    s.charge = b.state;
    s.hours = b.hoursLeft();
  }
  s.unread = _inbox->unread();
  for (int i = 0; i < _inbox->count(); i++) {   // newest first
    const ui2::Msg& m = _inbox->at(i);
    if (!m.unread) continue;
    s.from = m.name;
    s.from_ago = now > m.time ? now - m.time : 0;
    break;
  }
  double lat = 0, lon = 0;
  const bool pos = getPosition(lat, lon);
  ui2::Here h;
  h.valid = pos; h.lat = lat; h.lon = lon;
  static char near[32];
  near[0] = 0;
  ContactsIterator it = the_mesh->startContactsIterator();
  ContactInfo ci;
  while (it.hasNext(the_mesh, ci)) {
    const uint32_t ago = now > ci.lastmod ? now - ci.lastmod : 0;
    if (ago < 86400) s.nodes++;
    if (ago < 3600) s.hour++;
    if (!pos || (ci.gps_lat == 0 && ci.gps_lon == 0)) continue;
    float km, deg;
    ui2::vectorTo(h, ci.gps_lat / 1e6f, ci.gps_lon / 1e6f, km, deg);
    if (s.near_km < 0 || km < s.near_km) {
      s.near_km = km; s.near_deg = deg;
      strncpy(near, ci.name, sizeof(near) - 1); near[sizeof(near) - 1] = 0;
    }
  }
  s.near = near;
  s.miles = _node_prefs->ui_miles;
  s.noise = radio_driver.getNoiseFloor();
  s.heard = map_view->packetCount() > 0;
  s.snr = radio_driver.getLastSNR();
  LocationProvider* loc = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (loc != NULL) {
    s.gps = loc->isValid() ? 1 : 0;
    s.sats = (int)loc->satellitesCount();
    s.lat = lat; s.lon = lon;
  }
  return s;
}

// Seconds ahead of UTC here
int32_t UITask::utcOffset(uint32_t now) {
  if (!_node_prefs->ui_tz_auto) return (int32_t)(_node_prefs->tz_offset * 3600);
  return (int32_t)(autoZone(now) * 3600);
}
float UITask::autoZone(uint32_t now) {
  double lat, lon;
  if (!getPosition(lat, lon)) return _node_prefs->tz_offset;
  return ui2::autoZone((float)lat, (float)lon, now ? now : rtc_clock.getCurrentTime());
}
bool UITask::mapInstalled() const { return map_view->mapInstalled(); }

// The Live screensaver is dark until a packet comes, shows its way, and goes dark again
bool UITask::liveCycles() const {
  const uint8_t s = _node_prefs->ui_saver;
  return _node_prefs->ui_idle == 2 && (s == MapView::SAVER_LIVE || s == MapView::SAVER_LIVE_RADAR) && map_view->getSaver() == s
         && !map_view->liveTool();
}

// The status screensaver comes on for a while every minute, and is dark in between
bool UITask::statusCycles() const {
  return _node_prefs->ui_idle == 2 && _node_prefs->ui_saver == MapView::SAVER_STATUS && map_view->getSaver() == MapView::SAVER_STATUS;
}
#endif

void UITask::stopIdle() {
  if (curr == idle) setCurrScreen(before_idle);
#if UI_V2
  map_view->setSaver(_node_prefs->ui_saver);
  map_view->setLiveTool(false);
#endif
}

bool UITask::isLowForIdle() {
  static unsigned long next_check = 0;
  static bool low = false;
  if ((long)(millis() - next_check) >= 0) {
    uint16_t mv = getBattMilliVolts();
    // the voltage recovers a bit when the screen is off, that's not enough to start again
    low = mv > 0 && mv < IDLE_MIN_MILLIVOLTS + (low ? 100 : 0) && !board.isExternalPowered();
    next_check = millis() + 30000;
  }
  return low;
}

void UITask::idleLoop() {
  if (_display == NULL) return;
  if (_preview_at != 0 && (long)(millis() - _preview_at) >= 0) {   // now the text of the message
    _preview_at = 0;
    _preview_over_map = _peek_until == 0;
    if (_peek_until != 0) endPeek();
    setCurrScreen(msg_preview);
    if (!_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  }
  if (_peek_until != 0) {
    _auto_off = millis() + 1000;
    if (_peek_trace && map_view->traceState() == MapView::NO_TRACE) {   // there was no answer, or it's closed
      _peek_trace = false;
      if ((long)(_peek_until - millis()) > 3000) _peek_until = millis() + 3000;
    }
    if ((long)(millis() - _peek_until) >= 0) {
      endPeek();
      _display->turnOff();
    }
  }
  if (_node_prefs->ui_idle == 2 && curr != splash) {
    bool resting = false;
#if UI_V2
    resting = curr == idle && ((statusCycles() && millis() - _status_dark < STATUS_DARK_MILLIS) || (liveCycles() && !map_view->livePending()));
#endif
    if (!_display->isOn() && !isLowForIdle() && !resting) {
      if (!isWatchingMap()) startIdle();
      _display->turnOn(_node_prefs->ui_max_partial);
      _next_refresh = 0;
    }
  }
  if (_display->isOn() && !_was_lit) _status_lit = millis();   // also when a tap woke it
  _was_lit = _display->isOn();
  if (!_display->isOn()) return;
  _last_lit = millis();
#if UI_V2
  if (curr == idle && ((statusCycles() && millis() - _status_lit >= STATUS_LIT_MILLIS)
                     || (liveCycles() && !map_view->livePending() && map_view->liveQuietFor(millis()) >= LIVE_QUIET_MILLIS))) {
    _display->turnOff();
    _was_lit = false;
    _status_dark = millis();
    return;
  }
#endif
#if !UI_V2
  if (_peek_until == 0 && isWatchingMap()) _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
#endif
  if (curr == idle) {
    if (isLowForIdle()) {
      stopIdle();
      _display->turnOff();
    }
  } else if (_node_prefs->ui_idle == 2 && curr != splash && _node_prefs->ui_auto_off_delay == 0) {
    if (millis() > _auto_off + 60000 && !isLowForIdle()) startIdle();   // the screen never turns off, so after a minute
  }
}

void UITask::onTraceSent(uint32_t tag, uint8_t flags, const uint8_t* path_hashes, uint8_t path_len, uint32_t est_timeout) {
  const int hash_size = 1 << (flags & 3);
  if (path_len < hash_size) return;
  _trace_tag = tag;
  _trace_sent = true;
  updateMap();
  map_view->onTraceSent(path_hashes, hash_size, path_len / hash_size, est_timeout, millis());
  ContactInfo contact;
  ContactsIterator iter = the_mesh->startContactsIterator();
  while (iter.hasNext(the_mesh, contact)) {
    if (contact.type == ADV_TYPE_REPEATER || contact.type == ADV_TYPE_ROOM) map_view->addTraceName(contact.id.pub_key, contact.name);
  }
  showTrace();
}

void UITask::onTraceRecv(mesh::Packet* pkt, uint32_t tag, uint32_t auth_code, uint8_t flags, const uint8_t* path_snrs,
                         const uint8_t* path_hashes, uint8_t path_len) {
  const int hash_size = 1 << (flags & 3);
#if UI_V2
  if (((ToolsScreen *) tools_screen)->onTrace(tag, path_snrs, path_len / hash_size, radio_driver.getLastRSSI(), pkt->getSNR())) return;
#endif
  if (!_trace_sent || tag != _trace_tag || path_len < hash_size) return;   // others' traces can end here too
  _trace_sent = false;
  updateMap();
  map_view->onTraceAnswer(path_hashes, hash_size, path_len / hash_size, path_snrs, radio_driver.getLastRSSI(), pkt->getSNR(), millis());
  if (map_view->traceState() != MapView::NO_TRACE) showTrace();
}

// Shows the map for a while, or the radar if that's where we were. Doesn't shorten the time
void UITask::peekMap(unsigned long duration_millis, bool for_trace) {
  if (_display == NULL || curr == splash) return;
  if (_peek_until == 0) {
    if (curr == idle) stopIdle();
    _peek_back = curr;
    _peek_page = ((HomeScreen *) home)->openMapPage();
    _peek_start = _peek_until = millis();
    map_view->hideTrace(true);   // an earlier one
    setCurrScreen(home);
  }
  if (for_trace) {
    map_view->hideTrace(false);
    _peek_trace = true;
  }
  const unsigned long until = millis() + duration_millis;
  if ((long)(until - _peek_until) > 0) _peek_until = until;
  if (_peek_until == 0) _peek_until = 1;
  if (!_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
  _next_refresh = 0;
}

// Everything as before
void UITask::endPeek() {
  _peek_until = 0;
  _peek_trace = false;
  ((HomeScreen *) home)->setPage(_peek_page);
  map_view->hideTrace(false);
  setCurrScreen(_peek_back);
}

// Pings and traces from the app
void UITask::showTrace() {
  if (_display == NULL) return;
  const bool on_map = curr == home && ((HomeScreen *) home)->isMapPage();
  if (_peek_until == 0 && on_map && (_display->isOn() || _node_prefs->ui_idle == 0)) {
    if (!_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
    _next_refresh = 0;
  } else if (_node_prefs->ui_idle != 0) {
    peekMap(PEEK_TRACE_MILLIS, true);
  }
}

// Returns true if the way of a message is on the map now, so its text has to wait
bool UITask::showMessageOnMap() {
  if (_display == NULL || curr == splash || isLowForIdle()) return false;
  const bool watching = _peek_until == 0 && _display->isOn() && isWatchingMap();
  if (!watching) {
    if (_node_prefs->ui_idle != 1 || (_peek_until == 0 && _display->isOn())) return false;
    peekMap(PEEK_PACKET_MILLIS);
    _peek_back = msg_preview;
  }
  if (!hasConnection() && _preview_at == 0) {   // else it's on the phone
    _preview_at = millis() + map_view->packetTime() + 1500;
    if (_preview_at == 0) _preview_at = 1;
  }
  return true;
}

void UITask::onPacketRecv(const mesh::Packet* pkt) {
#if UI_V2
  if (pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG || pkt->getPayloadType() == PAYLOAD_TYPE_GRP_TXT) {
    uint8_t hash[MAX_HASH_SIZE];   // one of ours, passed on by a repeater?
    pkt->calculatePacketHash(hash);
    if (_inbox->heardRepeat(hash)) _next_refresh = 0;
  }
#endif
  const char* label;
  const uint8_t* source = NULL;
  switch (pkt->getPayloadType()) {
    case PAYLOAD_TYPE_ADVERT:
      label = "Advert";
      // others only have a short hash of their sender
      if (pkt->payload_len >= PUB_KEY_SIZE && (pkt->isRouteFlood() || pkt->getPathHashCount() == 0)) source = pkt->payload;
      break;
    case PAYLOAD_TYPE_GRP_TXT:
    case PAYLOAD_TYPE_GRP_DATA:
      label = "Channel message";
      break;
    case PAYLOAD_TYPE_TXT_MSG:
      label = "Private message";
      break;
    case PAYLOAD_TYPE_ACK:
      label = "Receipt";
      break;
    case PAYLOAD_TYPE_TRACE:
      label = "Trace";
      break;
    case PAYLOAD_TYPE_REQ:
    case PAYLOAD_TYPE_ANON_REQ:
      label = "Request";
      break;
    case PAYLOAD_TYPE_RESPONSE:
      label = "Response";
      break;
    case PAYLOAD_TYPE_PATH:
      label = "Path";
      break;
    default:
      label = "Data";
  }
#if UI_V2
  ((ToolsScreen *) tools_screen)->onPacket(pkt, radio_driver.getLastRSSI(), pkt->getSNR());
#endif
  updateMap();   // the screen may have been off for long
  // only flood packets have the way they came, others the way they still have to go
#if UI_V2
  const uint8_t type = pkt->getPayloadType();   // for what Live shows
  const uint8_t kind = type == PAYLOAD_TYPE_ADVERT ? MapView::PKT_ADVERT
                     : type == PAYLOAD_TYPE_TXT_MSG || type == PAYLOAD_TYPE_GRP_TXT ? MapView::PKT_MESSAGE : MapView::PKT_OTHER;
  map_view->setLiveFilter(_node_prefs->ui_live);
#else
  const uint8_t kind = MapView::PKT_OTHER;
#endif
  map_view->onPacket(label, source, pkt->path, pkt->isRouteFlood() ? pkt->getPathHashCount() : 0, pkt->getPathHashSize(), millis(),
                     radio_driver.getLastRSSI(), pkt->getSNR(), kind);

  if (_node_prefs->ui_idle != 1 || _display == NULL || curr == splash || isLowForIdle()) return;
  if (_peek_until != 0 ? millis() - _peek_start < PEEK_MAX_MILLIS - PEEK_PACKET_MILLIS
                       : !_display->isOn() && (_last_lit == 0 || millis() - _last_lit >= PEEK_PAUSE_MILLIS)) {
    peekMap(PEEK_PACKET_MILLIS);
  }
}
#endif

#if UI_V2
void UITask::addToInbox(bool channel, const uint8_t* key, const char* name, const char* text, uint8_t hops) {
  ui2::Msg& m = _inbox->add(channel, key, name, text, rtc_clock.getCurrentTime(), hops, ui2::RECEIVED);
  _open_new_msg = true;
  if (curr == v2_screen) _next_refresh = 0;
  if (m.flags & ui2::MSG_SOS) {   // somebody needs help: always loud, even with the app connected
    if (_display != NULL && !_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 4000;
    notify(UIEventType::contactMessage);
  }
}

ui2::Here UITask::here() {
  ui2::Here h;
  double lat, lon;
  if (getPosition(lat, lon)) { h.valid = true; h.lat = lat; h.lon = lon; }
  float heading;
  if (map_view->getHeading(millis(), heading)) h.heading = fmodf(heading * 57.2958f + 360, 360);
  h.miles = _node_prefs->ui_miles;
  return h;
}

bool UITask::canFind(const ui2::Msg& chat) {
  return !chat.channel && map_view->hasNode(chat.key);
}

void UITask::findOnMap(const ui2::Msg& chat) {
  if (!map_view->selectNode(chat.key, millis())) return;
  ((HomeScreen *) home)->openMapPage();
  setCurrScreen(home);
}

// A range test ping on the map, where we are
void UITask::markCoverage(bool hit, float snr) {
#if UI_MAP_PAGE
  double lat, lon;
  if (getPosition(lat, lon)) map_view->addMark(lat, lon, hit, snr);
#endif
}

void UITask::mapSpot(double lat, double lon) {
#if UI_MAP_PAGE
  map_view->setSpot(true, lat, lon);
#endif
}

void UITask::openSettings(UIScreen* back) {
  ((SettingsScreen *) settings_screen)->open(back);
  setCurrScreen(settings_screen);
}

// After a setting changed: kept, and in use from now on
void UITask::applySettings() {
  map_view->setSaver(_node_prefs->ui_saver);
#if UI_V2
  map_view->setLiveFilter(_node_prefs->ui_live);   // the Live tool too, not only from the next packet
#endif
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  the_mesh->savePrefs();
}

void UITask::unreadLed() {
#ifdef UI_UNREAD_LED_PIN
  const bool want = _node_prefs->ui_unread_led && (_display == NULL || !_display->isOn()) && _inbox->unread() > 0;
  const int led = _unread_blink.tick(millis(), want);
  if (led != ui2::UnreadBlink::NOTHING) digitalWrite(UI_UNREAD_LED_PIN, led == ui2::UnreadBlink::ON ? LED_STATE_ON : !LED_STATE_ON);
#endif
}

void UITask::checkBattery() {
  const unsigned long ms = millis();
  if (ms - _batt_checked < 10000) return;
  _batt_checked = ms;
  const ui2::Battery& b = ((ToolsScreen *) tools_screen)->battery();
  const int level = _low_batt.update(b.n, b.n > 0 ? ui2::lipoPercent(b.at(0)) : -1, b.n > 1 ? ui2::lipoPercent(b.at(1)) : -1, b.ext);
  if (level == 0 || _display == NULL) return;
  const bool was_off = !_display->isOn();
  checkDisplayOn(0);   // lit for a few seconds, then as before
  if (was_off && _node_prefs->ui_auto_off_delay > 6) _auto_off = ms + 6000;
  showAlert(level == ui2::LowBattery::CRITICAL ? "Battery low 5%" : "Battery 15%", 5000);
}

// A screensaver, until a tap
void UITask::startSaver(uint8_t saver) {
  map_view->setSaver(saver);
  map_view->setLiveTool(true);   // opened to look at: Live replays when it's quiet
  startIdle();
}

int UITask::renderCompass(DisplayDriver& display) {
  updateMap();
  int next = map_view->renderPage(millis(), rtc_clock.getCurrentTime(), 0, 1, true);
  drawMapView(display, *map_view);
  return next;
}

void UITask::openTools(UIScreen* back) {
  ((ToolsScreen *) tools_screen)->open(back);
  setCurrScreen(tools_screen);
}

// The repeaters we know, the most recently heard first
int UITask::repeaters(ui2::Target* out, int max) {
  int n = 0;
  ContactInfo ci;
  ContactsIterator iter = the_mesh->startContactsIterator();
  while (iter.hasNext(the_mesh, ci)) {
    if (ci.type != ADV_TYPE_REPEATER && ci.type != ADV_TYPE_ROOM) continue;
    ui2::Target t;
    memset(&t, 0, sizeof(t));
    memcpy(t.key, ci.id.pub_key, 6);
    StrHelper::strncpy(t.name, ci.name, sizeof(t.name));
    t.repeater = true;
    t.heard = ci.lastmod;
    t.lat = ci.gps_lat / 1e6f; t.lon = ci.gps_lon / 1e6f;
    int at = n < max ? n++ : max - 1;   // full: it replaces the oldest, if it's newer
    if (at == max - 1 && n == max && out[at].heard > t.heard) continue;
    out[at] = t;
    while (at > 0 && out[at - 1].heard < out[at].heard) { ui2::Target x = out[at]; out[at] = out[at - 1]; out[at - 1] = x; at--; }
  }
  return n;
}

// A short name for a path hash: the contact's, or the hash in hex
void UITask::nameOf(const uint8_t* hash, int size, char* out, int len) {
  ContactInfo* ci = the_mesh->lookupContactByPubKey(hash, size);
  if (ci) { StrHelper::strncpy(out, ci->name, len); return; }
  char hex[8] = "";
  for (int i = 0; i < size && i < 3; i++) sprintf(&hex[i * 2], "%02x", hash[i]);
  StrHelper::strncpy(out, hex, len);
}

// Something to ping, from a path hash: the contact if we know it
void UITask::targetFor(const uint8_t* hash, int size, ui2::Target& t) {
  memset(&t, 0, sizeof(t));
  ContactInfo* ci = the_mesh->lookupContactByPubKey(hash, size);
  if (ci) {
    memcpy(t.key, ci->id.pub_key, 6);
    t.heard = ci->lastmod;
  } else {
    memcpy(t.key, hash, size > 6 ? 6 : size);
  }
  nameOf(hash, size, t.name, sizeof(t.name));
  t.repeater = true;
}

// A ping, the way the app does it: there and back along the known way, or to a neighbour
bool UITask::pingTarget(const ui2::Target& t, uint32_t& tag, uint32_t& timeout, uint8_t* sent, int* sent_len) {
  uint8_t path[MAX_PATH_SIZE];
  int n = 0;
  ContactInfo* ci = the_mesh->lookupContactByPubKey(t.key, 6);
  const int hops = ci && ci->out_path_len != OUT_PATH_UNKNOWN && (ci->out_path_len >> 6) == 0 ? (ci->out_path_len & 63) : 0;
  if (hops > 0 && hops * 2 + 1 <= (sent ? (int)ui2::Route::MAX : MAX_PATH_SIZE)) {
    for (int i = 0; i < hops; i++) path[n++] = ci->out_path[i];
    path[n++] = t.key[0];
    for (int i = hops - 1; i >= 0; i--) path[n++] = ci->out_path[i];
  } else {
    path[n++] = t.key[0];
  }
  if (sent) { memcpy(sent, path, n > ui2::Route::MAX ? ui2::Route::MAX : n); *sent_len = n > ui2::Route::MAX ? ui2::Route::MAX : n; }
  return the_mesh->sendTracePath(path, n, tag, timeout);
}

// The channels and the favourite contacts, to start a conversation with
void UITask::loadChannels() {
  _inbox->clearFavs();
  ContactsIterator it = the_mesh->startContactsIterator();
  ContactInfo c;
  while (it.hasNext(the_mesh, c)) {
    if (c.isFav() && c.type == ADV_TYPE_CHAT) _inbox->addFav(c.id.pub_key, c.name);
  }
  _inbox->clearChannels();
#ifdef MAX_GROUP_CHANNELS
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    ChannelDetails ch;
    if (the_mesh->getChannel(i, ch) && ch.name[0]) _inbox->addChannel(i, ch.name);
  }
#endif
}

bool UITask::getPosition(double& lat, double& lon) {
  if (_sensors != NULL && (_sensors->node_lat != 0 || _sensors->node_lon != 0)) {
    lat = _sensors->node_lat; lon = _sensors->node_lon;
    return true;
  }
  if (_node_prefs->node_lat != 0 || _node_prefs->node_lon != 0) {   // set in the app
    lat = _node_prefs->node_lat; lon = _node_prefs->node_lon;
    return true;
  }
  return false;
}

void UITask::openHomeRing() {
  ((Ui2Screen *) v2_screen)->openRing(curr);
  setCurrScreen(v2_screen);
}

void UITask::sendAdvert() {
  notify(UIEventType::ack);
  mesh::Packet* pkt;
  if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name);
  } else {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name, sensors.node_lat, sensors.node_lon);
  }
  if (pkt) {
    the_mesh->sendZeroHop(pkt);
    showAlert("Advert sent!", 1000);
  } else {
    showAlert("Advert failed..", 1000);
  }
}

bool UITask::sendText(const ui2::Msg& chat, const char* text) {
  uint32_t ts = rtc_clock.getCurrentTimeUnique();
  if (chat.channel) {
    ChannelDetails ch;
    if (!the_mesh->getChannel(chat.key[0], ch)
        || !the_mesh->sendGroupMessage(ts, ch.channel, _node_prefs->node_name, text, strlen(text))) {
      showAlert("Not sent", 1200);
      return false;
    }
    ui2::Msg& m = _inbox->add(true, chat.key, chat.name, text, ts, 0xFF, ui2::SENT);
    memcpy(m.hash, the_mesh->last_text_hash, 4);
    m.flags |= ui2::MSG_HASHED;
  } else {
    ContactInfo* contact = the_mesh->lookupContactByPubKey(chat.key, 6);
    uint32_t ack = 0, timeout = 0;
    if (contact == NULL || the_mesh->sendMessage(*contact, ts, 0, text, ack, timeout) == MSG_SEND_FAILED) {
      showAlert("Not sent", 1200);
      return false;
    }
    ui2::Msg& m = _inbox->add(false, chat.key, chat.name, text, ts, 0xFF, ui2::SENDING);
    m.ack = ack;
    m.ack_until = millis() + timeout + 5000;
    memcpy(m.hash, the_mesh->last_text_hash, 4);
    m.flags |= ui2::MSG_HASHED;
  }
  _replies->learn(text);
  notify(UIEventType::ack);
  _next_refresh = 0;
  return true;
}

// Sent from the app: in the conversation here too, and the quick replies learn it
void UITask::onTextSent(bool channel, const uint8_t* key, const char* name, const char* text, uint32_t ack, uint32_t est_timeout) {
  ui2::Msg& m = _inbox->add(channel, key, name, text, rtc_clock.getCurrentTime(), 0xFF, channel || !ack ? ui2::SENT : ui2::SENDING);
  if (!channel && ack) {
    m.ack = ack;
    m.ack_until = millis() + est_timeout + 5000;
  }
  memcpy(m.hash, the_mesh->last_text_hash, 4);
  m.flags |= ui2::MSG_HASHED;
  _inbox->readChat(m);   // answered on the phone: read
  _replies->learn(text);
  _next_refresh = 0;
}

void UITask::loadInbox() {
#ifdef UI2_FS
  File f = UI2_FS.open(UI2_INBOX_FILE, FILE_O_READ);
  if (!f) return;
  struct Reader { File& f; int read(void* p, size_t n) { return f.read(p, n); } } rd = { f };
  if (!ui2::store::load(rd, *_inbox, *_replies)) _inbox->clear();
  f.close();
  _saved_changes = _inbox->changes;
#endif
}

// Written beside the old one, then put in its place, so a restart half way loses nothing
void UITask::saveInbox() {
#ifdef UI2_FS
  _saved_changes = _inbox->changes;
  _inbox_saved = millis();
  UI2_FS.remove(UI2_INBOX_FILE ".new");
  File f = UI2_FS.open(UI2_INBOX_FILE ".new", FILE_O_WRITE);
  if (!f) return;
  struct Writer { File& f; size_t write(const void* p, size_t n) { return f.write((const uint8_t*)p, n); } } w = { f };
  const bool ok = ui2::store::save(w, *_inbox, *_replies);
  f.close();
  if (ok) UI2_FS.rename(UI2_INBOX_FILE ".new", UI2_INBOX_FILE);
  else UI2_FS.remove(UI2_INBOX_FILE ".new");   // full: not half of it
#endif
}

void UITask::onACKRecv(uint32_t ack_crc) {
  ui2::Msg* m = _inbox->findAck(ack_crc);
  if (m) {
    m->status = ui2::DELIVERED;
    _inbox->changes++;
    _next_refresh = 0;
    notify(UIEventType::ack);   // a chirp: it got there
  }
}

int UITask::sosTargets(const char* text) {
  int n = 0;
  ContactsIterator it = the_mesh->startContactsIterator();
  ContactInfo c;
  while (it.hasNext(the_mesh, c)) {
    if (!c.isFav() || c.type != ADV_TYPE_CHAT) continue;
    n++;
    if (text) {
      ContactInfo* contact = the_mesh->lookupContactByPubKey(c.id.pub_key, PUB_KEY_SIZE);
      uint32_t ack, timeout;
      if (contact) the_mesh->sendMessage(*contact, rtc_clock.getCurrentTimeUnique(), 0, text, ack, timeout);
    }
  }
  if (n == 0) {   // nobody chosen: the first channel, usually the public one
    ChannelDetails ch;
    if (text && the_mesh->getChannel(0, ch)) {
      the_mesh->sendGroupMessage(rtc_clock.getCurrentTimeUnique(), ch.channel, _node_prefs->node_name, text, strlen(text));
    }
    n = 1;
  }
  return n;
}

void UITask::startSos() {
  _sos->start(millis());
  notify(UIEventType::ack);
}

void UITask::sosSend() {
  char text[80];
  double lat, lon;
  if (getPosition(lat, lon)) {
    ui2::positionText(text, sizeof(text), "SOS! Need help at", lat, lon);
  } else {
    strcpy(text, "SOS! Need help. No position known");
  }
  sosTargets(text);
  notify(UIEventType::contactMessage);
  if (_display != NULL && !_display->isOn()) _display->turnOn(_node_prefs->ui_max_partial);
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _next_refresh = 0;
}

void UITask::motion(uint8_t kind) {
  if (_display == NULL || !_display->isOn()) _motion->shown_valid = false;   // it comes out of the dark
  _motion->begin(kind, millis());
  _next_refresh = 0;
}

bool UITask::moving() { return _motion->active(millis()); }

void UITask::present(DisplayDriver& display, const MapCanvas& c) {
  static uint8_t bits[MapCanvas::W * MapCanvas::H / 8];
  _motion->frame(c, millis()).copyTo(bits);
  _presented = true;
  display.setColor(UIColor::primary_txt);
  display.drawXbm((display.width() - MapCanvas::W) / 2, (display.height() - MapCanvas::H) / 2, bits, MapCanvas::W, MapCanvas::H);
}

int UITask::renderHome2(DisplayDriver& display) {
  static MapCanvas c;
  static char date[20];
  ui2::HomeInfo h;
  h.name = _node_prefs->node_name;
  const uint32_t now = rtc_clock.getCurrentTime();
  date[0] = 0;
  if (now > 1700000000) {   // the time is known
    static const char* const DAYS[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char* const MONTHS[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    DateTime t(now + utcOffset(now));
    h.h12 = _node_prefs->ui_clock12;
    h.hour = t.hour();
    h.minute = t.minute();
    snprintf(date, sizeof(date), "%s %d %s", DAYS[t.dayOfTheWeek() % 7], t.day(), MONTHS[(t.month() + 11) % 12]);
  }
  h.date = date;
  uint16_t mv = getBattMilliVolts();
  if (mv > 0) {
    int pct = ((int)mv - BATT_MIN_MILLIVOLTS) * 100 / (BATT_MAX_MILLIVOLTS - BATT_MIN_MILLIVOLTS);
    h.batt = pct < 0 ? 0 : pct > 100 ? 100 : pct;
  }
  LocationProvider* loc = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  h.gps = loc != NULL && loc->isValid();
  h.ble = hasConnection();
  h.quiet = isBuzzerQuiet();
  h.miles = _node_prefs->ui_miles;
  h.unread = _inbox->unread();
  h.sos = _sos->state == ui2::Sos::ON ? 2 : _sos->state == ui2::Sos::COUNTDOWN ? 1 : 0;

  // nodes heard today, and the closest favorite
  double lat, lon;
  const bool pos = getPosition(lat, lon);
  static char fav[32];
  float best = 1e9f;
  ContactsIterator it = the_mesh->startContactsIterator();
  ContactInfo ci;
  while (it.hasNext(the_mesh, ci)) {
    if (now - ci.lastmod < 86400) h.nodes++;
    if (!pos || !ci.isFav() || (ci.gps_lat == 0 && ci.gps_lon == 0)) continue;
    const float dy = (ci.gps_lat / 1e6f - (float)lat) * 110.574f;
    const float dx = (ci.gps_lon / 1e6f - (float)lon) * 111.320f * cosf((float)lat * 0.0174533f);
    const float km = sqrtf(dx * dx + dy * dy);
    if (km < best) {
      best = km;
      StrHelper::strncpy(fav, ci.name, sizeof(fav));
      h.fav_deg = atan2f(dx, dy) * 57.2958f;
    }
  }
  if (best < 1e9f) {
    h.fav = fav;
    h.fav_km = best;
    float heading;
    if (map_view->getHeading(millis(), heading)) h.fav_deg -= heading * 57.2958f;
  }
  ui2::drawHome(c, h);
  present(display, c);
  return _sos->state == ui2::Sos::OFF ? 5000 : 1000;
}
#endif

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date)
{
  _display = display;
  _sensors = sensors;
  _interfaceManager = serial;
  the_mesh = mesh;
  _ble_pin = ble_pin;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#if defined(PIN_USER_BTN_ANA)
  analog_btn.begin();
#endif
#if defined(BACKLIGHT_BTN)
  backlight_btn.begin();
#endif

  _node_prefs = node_prefs;
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;

  if (_display != NULL) {
    _display->turnOn(_node_prefs->ui_max_partial);
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif

#ifdef PIN_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  _alert_expiry = 0;

  splash = new SplashScreen(this, ver, build_date);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
#if UI_V2
  static ui2::Inbox inbox;   // static, so the build shows the memory it takes
  _inbox = &inbox;
  static ui2::Replies replies;
  _replies = &replies;
  loadInbox();
  static ui2::Motion motion;
  _motion = &motion;
  _sos = new ui2::Sos();
  v2_screen = new Ui2Screen(this);
  tools_screen = new ToolsScreen(this);
  hello_screen = new HelloScreen(this);
  settings_screen = new SettingsScreen(this);
  msg_preview = v2_screen;
#ifdef UI_UNREAD_LED_PIN
  pinMode(UI_UNREAD_LED_PIN, OUTPUT);
  digitalWrite(UI_UNREAD_LED_PIN, !LED_STATE_ON);
#endif
#else
  msg_preview = new MsgPreviewScreen(this, &rtc_clock);
#endif
#if UI_MAP_PAGE
  map_view = new MapView();
  map_view->openMap((const uint8_t *) MAP_FLASH_ADDR, MAP_FLASH_SIZE);
#if UI_V2
  map_view->setSaver(_node_prefs->ui_saver);   // now that there's a map_view
  map_view->setLiveFilter(_node_prefs->ui_live);
#endif
  idle = new IdleScreen(this);
  before_idle = home;
#endif
  setCurrScreen(splash);
}

void UITask::showAlert(const char* text, int duration_millis) {
  strcpy(_alert, text);
#if UI_V2
  if (millis() >= _alert_expiry) _alert_start = millis();   // a new one grows, a changed one doesn't
  _next_refresh = 0;
#endif
  _alert_expiry = millis() + duration_millis;
}

void UITask::notify(UIEventType t) {
#if defined(PIN_BUZZER)
switch(t){
  case UIEventType::contactMessage:
    // gemini's pick
    buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7");
    break;
  case UIEventType::channelMessage:
    buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#");
    break;
  case UIEventType::ack:
    buzzer.play("ack:d=32,o=8,b=120:c");
    break;
  case UIEventType::roomMessage:
  case UIEventType::newContactMessage:
  case UIEventType::none:
  default:
    break;
}
#endif

#ifdef PIN_VIBRATION
  // Trigger vibration for all UI events except none
  if (t != UIEventType::none) {
    vibration.trigger();
  }
#endif
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  // we only want to show text messages on display, not cli data
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#if UI_V2
  addToInbox(false, from.id.pub_key, from.name, text, path_count);
#else
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, from.name, text);
#endif
#if UI_MAP_PAGE
  const bool on_map = showMessageOnMap();
  if (!on_map) _preview_over_map = false;
#else
  const bool on_map = false;
#endif
  if (!on_map) setCurrScreen(msg_preview);

  if (_display != NULL && !on_map) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
      _next_refresh = 100;  // trigger refresh
      if (_node_prefs->ui_backlight_on_msgs) {
        _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
      }
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
#if UI_V2
  uint8_t idx = (uint8_t) the_mesh->findChannelIdx(channel_details.channel);
  addToInbox(true, &idx, channel_details.name, text, path_count);
#else
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, channel_details.name, text);
#endif
#if UI_MAP_PAGE
  const bool on_map = showMessageOnMap();
  if (!on_map) _preview_over_map = false;
#else
  const bool on_map = false;
#endif
  if (!on_map) setCurrScreen(msg_preview);

  if (_display != NULL && !on_map) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
    }
    if (_display->isOn()) {
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
    _next_refresh = 100;  // trigger refresh
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::channelMessage);
  }
}

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
  if (msgcount == 0) {
#if UI_V2
    _inbox->readAll();   // read on the phone
    _open_new_msg = false;
    if (curr == v2_screen) return;   // somebody is using it
#endif
#if UI_MAP_PAGE
    _preview_at = 0;   // it was read on the phone
    if (_peek_until != 0) {
      _peek_back = home;
      return;
    }
    if (curr == idle) {   // don't interrupt it
      before_idle = home;
      return;
    }
#endif
    gotoHomeScreen();
  }
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  if (!hasConnection()) {
    notify(UIEventType::newContactMessage);
  }

  ((HomeScreen *) home)->addToRecents(contact);
}

void UITask::onControlDataRecv(const mesh::Packet* packet) {
#if UI_DISCOVER_SCREEN
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP) {
    ((HomeScreen *) home)->handleDiscoverResponse(packet);
  }
#endif
}

void UITask::userLedHandler() {
#ifdef PIN_STATUS_LED
  int cur_time = millis();
  if (cur_time > next_led_change) {
    if (led_state == 0) {
      led_state = 1;
      if (_msgcount > 0) {
        last_led_increment = LED_ON_MSG_MILLIS;
      } else {
        last_led_increment = LED_ON_MILLIS;
      }
      next_led_change = cur_time + last_led_increment;
    } else {
      led_state = 0;
      next_led_change = cur_time + LED_CYCLE_MILLIS - last_led_increment;
    }
    digitalWrite(PIN_STATUS_LED, led_state == LED_STATE_ON);
  }
#endif
}

void UITask::setCurrScreen(UIScreen* c) {
#if UI_MAP_PAGE
  if (curr == idle && c != idle) map_view->leaveIdle();
#endif
#if UI_V2
  if (c == v2_screen && _open_new_msg) {
    _open_new_msg = false;
    ((Ui2Screen *) v2_screen)->openNewest(curr);
  }
#endif
  curr = c;
  _next_refresh = 100;
}

/*
  hardware-agnostic pre-shutdown activity should be done here
*/
void UITask::shutdown(bool restart){
#if UI_V2
  if (_inbox->changes != _saved_changes) saveInbox();   // the last messages too
#endif

  #ifdef UI_HAS_TAP_INPUT
  tap_input.check(false);   // power down the accelerometer
  #endif

  #ifdef PIN_BUZZER
  /* note: we have a choice here -
     we can do a blocking buzzer.loop() with non-deterministic consequences
     or we can set a flag and delay the shutdown for a couple of seconds
     while a non-blocking buzzer.loop() plays out in UITask::loop()
  */
  buzzer.shutdown();
  uint32_t buzzer_timer = millis(); // fail-safe shutdown
  while (buzzer.isPlaying() && (millis() - 2500) < buzzer_timer)
    buzzer.loop();

  #endif // PIN_BUZZER

  if (restart) {
    _board->reboot();
  } else {
    if (_display->isEink()) {
      _display->turnOff(true);
    }
    // Power off board including radio, display, GPS and components
    _board->powerOff();
  }
}

bool UITask::isButtonPressed() const {
#ifdef PIN_USER_BTN
  return user_btn.isPressed();
#else
  return false;
#endif
}

void UITask::loop() {
  char c = 0;
#if UI_HAS_JOYSTICK
  int ev = user_btn.check();
  if (_locked) ev = handleLocked(ev, KEY_ENTER);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);  // REVISIT: could be mapped to different key code
  }
  ev = joystick_left.check();
  if (_locked) ev = handleLocked(ev, KEY_LEFT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_LEFT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_LEFT);
  }
  ev = joystick_right.check();
  if (_locked) ev = handleLocked(ev, KEY_RIGHT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_RIGHT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_RIGHT);
  }
  ev = back_btn.check();
  if (_locked && ev != BUTTON_EVENT_NONE
      && ev != BUTTON_EVENT_TRIPLE_CLICK) {   // buzzer toggle still works while locked
    checkDisplayOn(0);
    if (ev == BUTTON_EVENT_DOUBLE_CLICK) {   // unlock needs a joystick press within 3 sec
      _unlock_until = millis() + 3000;
      showAlert("Now press joystick", 3000);
    } else {
      showAlert("Locked: Menu x2", 1200);
    }
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    lockButtons(true);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
#elif defined(PIN_USER_BTN)
  int ev = user_btn.check();
  #ifdef UI_HAS_NAV_INPUT
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    display.turnOff(true);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_SELECT);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #else
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_NEXT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_PREV);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #endif  
#endif
#if defined(UI_HAS_ROTARY_INPUT)
  RotaryInputEvent rotaryEv = rotary_input.poll();
  if (c == 0 && _display != NULL) {
    if (rotaryEv == RotaryInputEvent::Next) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (rotaryEv == RotaryInputEvent::Prev) {
      c = checkDisplayOn(KEY_PREV);
    }
  }
#endif
#if defined(PIN_USER_BTN_ANA)
  if (abs(millis() - _analogue_pin_read_millis) > 10) {
    int ev = analog_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      c = handleLongPress(KEY_ENTER);
    } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
      c = handleDoubleClick(KEY_PREV);
    } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
      c = handleTripleClick(KEY_SELECT);
    }
#ifdef UI_HAS_TAP_INPUT
    if (analog_btn.isPressed()) _last_btn_down = millis();
#endif
    _analogue_pin_read_millis = millis();
  }
#endif
#ifdef UI_HAS_TAP_INPUT
  if (isButtonPressed()) _last_btn_down = millis();
  bool disp_on = _display != NULL && _display->isOn();
  bool use_accel = _node_prefs->ui_double_tap || _node_prefs->ui_triple_tap;
#if UI_MAP_PAGE
  use_accel = use_accel || wantsHeading();   // also for the compass
#endif
  int taps = tap_input.check(use_accel, disp_on && _node_prefs->ui_triple_tap);
#if UI_MAP_PAGE
  if (wantsHeading()) updateHeading();
#endif
  if (c == 0 && millis() - _last_btn_down > 750) {   // pressing a button also shakes the device
    if (taps == 2 && _node_prefs->ui_double_tap) {
      c = checkDisplayOn(KEY_NEXT);   // same as a button click
    } else if (taps == 3) {
      c = checkDisplayOn(KEY_ENTER);   // same as a long press, but never enters CLI rescue or hibernates
      if (curr == home && ((HomeScreen *) home)->isShutdownPage()) {
        c = 0;
        showAlert("Use the button", 1000);
      }
    }
  }
#endif
#if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
#if defined(BACKLIGHT_BTN)
  if (millis() > next_backlight_btn_check) {
    if (backlight_btn.isPressed()) {
      if (!_display->isOn()) {
        _display->turnOn(_node_prefs->ui_max_partial);
        _next_refresh = 0;
      }
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000; // extend auto_off for backlight
    }
    next_backlight_btn_check = millis() + 100;
  }
  int bev = backlight_btn.check();
  if (bev == BUTTON_EVENT_DOUBLE_CLICK) {
    _display->forceFullRefresh();
  } else if (bev == BUTTON_EVENT_TRIPLE_CLICK) {
    _display->turnOff(true);
    _backlight_off = 0;
  }
#endif

  bool backlight_state;
  if (_node_prefs->ui_backlight_delay == -1) {
    backlight_state = true;
  } else if (_node_prefs->ui_backlight_delay < -1) {
    backlight_state = false;
  } else if (_node_prefs->ui_backlight_delay == 0) {
    backlight_state = false;
    #ifdef BACKLIGHT_BTN
      backlight_state = backlight_btn.isPressed();
    #endif
  } else {
    backlight_state = (millis() < _backlight_off);
  }

#if defined(DISP_BACKLIGHT)
  digitalWrite(DISP_BACKLIGHT, backlight_state);
#elif defined(EXP_PIN_BACKLIGHT)
  expander.digitalWrite(EXP_PIN_BACKLIGHT, backlight_state);
#endif
#endif

#if UI_MAP_PAGE
  if (c != 0 && _peek_until != 0) {
    if (!map_view->isTraceShown()) {         // stay on the map, and consume the event. Else it closes the trace
      _peek_until = 0;
      _peek_trace = false;
      map_view->hideTrace(false);
      c = 0;
    }
  }
  if (c != 0 && curr == idle) {
    stopIdle();   // consumes the event
    c = 0;
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  }
  idleLoop();
#endif

  if (c != 0 && curr) {
    curr->handleInput(c);
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    _next_refresh = 100;  // trigger refresh
  }

  userLedHandler();

#if UI_V2
  if (_sos->due(millis())) sosSend();
  ((Ui2Screen *) v2_screen)->tick();
  ((ToolsScreen *) tools_screen)->tick();
  statusTick(the_mesh);
  if (_inbox->expire(millis())) { _next_refresh = 0; _inbox->changes++; }
  unreadLed();
  checkBattery();
#ifdef UI2_FS
  if (_inbox->changes != _saved_changes && millis() - _inbox_saved >= UI2_INBOX_SAVE_MILLIS) saveInbox();
#endif
#endif

#ifdef PIN_BUZZER
  if (buzzer.isQuiet() != (bool)_node_prefs->buzzer_quiet) buzzer.quiet(_node_prefs->buzzer_quiet);
  if (buzzer.isPlaying())  buzzer.loop();
#endif

  if (curr) curr->poll();

  if (_display != NULL && _display->isOn()) {
    bool can_draw = true, show_taps = false;
#ifdef UI_HAS_TAP_INPUT
    can_draw = !tap_input.isCounting();   // animations would hide taps
  #if UI_V2
    // only where drawing is quick: the map takes long enough to miss a tap
    const bool quick = curr == v2_screen || (curr == home && !isWatchingMap());
    const int taps = quick ? tap_input.tapsSoFar() : 0;
    if (taps != _shown_taps) {   // one quick frame per tap, so it's clear that it was felt
      _shown_taps = taps;
      show_taps = can_draw = true;
    }
  #endif
#endif
    if ((millis() >= _next_refresh || show_taps) && curr && can_draw) {
      _display->startFrame();
#if UI_V2
      _presented = false;
#endif
      int delay_millis = curr->render(*_display);
#if UI_V2
      if (!_presented) _motion->shown_valid = false;   // drawn some other way: motion can't start from it
      else if (moving() && delay_millis > 15) delay_millis = 15;
#endif
#if UI_V2 && defined(UI_HAS_TAP_INPUT)
      if (_shown_taps > 0) {   // dots in the top right corner
        const int w = _shown_taps * 4 + 3;
        _display->setColor(UIColor::primary_txt);
        _display->fillRect(_display->width() - w, 0, w, 6);
        _display->setColor(UIColor::window_bkg);
        for (int i = 0; i < _shown_taps; i++) _display->fillRect(_display->width() - w + 2 + i * 4, 2, 2, 2);
      }
#endif
#if UI_V2
      if (millis() < _alert_expiry) {   // a pill at the top that grows out of its middle
        _display->setTextSize(1);
        const int tw = _display->getTextWidth(_alert);
        const float g = ui2::settle((millis() - _alert_start) / 220.0f);
        const int w = (int)(16 + (tw + 14 - 16) * g), h = 13, x = (_display->width() - w) / 2, y = 1;
        _display->setColor(UIColor::window_bkg);
        _display->fillRect(x - 2, 0, w + 4, h + 3);
        _display->setColor(UIColor::primary_txt);
        _display->fillRect(x + 1, y, w - 2, h);
        _display->fillRect(x, y + 1, w, h - 2);
        if (g > 0.85f) {
          _display->setColor(UIColor::window_bkg);
          _display->setCursor(x + (w - tw) / 2, y + 3);
          _display->print(_alert);
        }
        _next_refresh = g < 1 ? millis() + 15 : _alert_expiry;
      } else
#endif
      if (millis() < _alert_expiry) {  // render alert popup
        _display->setTextSize(1);
        int y = _display->height() / 3;
        int p = _display->height() / 32;
        _display->setColor(UIColor::popup_bkg);
        _display->fillRect(p, y, _display->width() - p*2, y);
        _display->setColor(UIColor::popup_txt);  // draw box border
        _display->drawRect(p, y, _display->width() - p*2, y);
        _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
        _next_refresh = _alert_expiry;   // will need refresh when alert is dismissed
      } else {
        _next_refresh = millis() + delay_millis;
      }
#ifdef UI_HAS_TAP_INPUT
      tap_input.poll();
#endif
      _display->endFrame();
    }
    bool auto_off = _node_prefs->ui_auto_off_delay > 0;
#if UI_MAP_PAGE
    if (curr == idle) auto_off = false;
#endif
#if UI_V2
    if (curr == tools_screen && ((ToolsScreen *) tools_screen)->keepAwake()) auto_off = false;
    if (curr == v2_screen && ((Ui2Screen *) v2_screen)->typing()) auto_off = false;
#endif
    if (auto_off) {
#ifdef KEEP_DISPLAY_ON_USB
      // Opt-in: refresh the auto-off deadline while externally powered, so the
      // timer counts from the moment external power is removed. Off by default
      // because OLED panels burn in quickly; only enable for LCD targets or
      // where the display is replaceable.
      if (board.isExternalPowered()) {
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
      }
#endif
      bool expired = millis() > _auto_off;
#if UI_MAP_PAGE
      if (expired && curr == msg_preview && _preview_over_map) {   // back to watching it
        _preview_over_map = false;
        setCurrScreen(home);
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
        expired = false;
      }
      if (expired && _node_prefs->ui_idle == 2 && curr != splash && !isLowForIdle()) {
        startIdle();   // instead of turning it off
        expired = false;
      }
#endif
      if (expired) {
        if (_node_prefs->ui_auto_off_blank &&
              !(_node_prefs->ui_auto_off_keep_msgs 
                          && curr == msg_preview)) { 
            // don't blank if messages are waiting
            _display->turnOff(true);
        } else {
          _display->turnOff();
        }
      }
    }
  }

#ifdef PIN_VIBRATION
  vibration.loop();
#endif

#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (millis() > next_batt_chck) {
    uint16_t milliVolts = getBattMilliVolts();
    if (milliVolts > 0 && milliVolts < AUTO_SHUTDOWN_MILLIVOLTS) {
      if(!board.isExternalPowered()) {
        if (_display != NULL) {
          _display->startFrame();
          _display->setTextSize(2);
          _display->setColor(UIColor::warning_txt);
          _display->drawTextCentered(_display->width() / 2, 20, "Low Battery.");
          _display->drawTextCentered(_display->width() / 2, 40, "Shutting Down!");
          _display->endFrame();
          if (_display->isEink() == false) { delay(3000); }
        }
        shutdown();
      }
    }
    next_batt_chck = millis() + 8000;
  }
#endif
}

char UITask::checkDisplayOn(char c) {
  if (_display != NULL) {
#if UI_V2
    if (!_display->isOn() && curr == idle && (statusCycles() || liveCycles())) stopIdle();   // a dark screensaver: back to work
#endif
    if (!_display->isOn()) {
      _display->turnOn(_node_prefs->ui_max_partial);   // turn display on and consume event
      c = 0;
    }
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    if (_node_prefs->ui_backlight_on_keys) {
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
    }
    _next_refresh = 0;  // trigger refresh
  }
  return c;
}

char UITask::handleLongPress(char c) {
  if (millis() - ui_started_at < 8000) {   // long press in first 8 seconds since startup -> CLI/rescue
    the_mesh->enterCLIRescue();
    c = 0;   // consume event
  }
  return c;
}

char UITask::handleDoubleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: double-click triggered");
  checkDisplayOn(c);
  return c;
}

char UITask::handleTripleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: triple click triggered");
  checkDisplayOn(c);
  toggleBuzzer();
  c = 0;
  return c;
}

#if UI_HAS_JOYSTICK
// buttons locked: ignore the joystick, except a press just after Menu double-click (unlock)
int UITask::handleLocked(int ev, char key) {
  if (ev == BUTTON_EVENT_NONE) return ev;
  if (ev == BUTTON_EVENT_LONG_PRESS && millis() - ui_started_at < 8000) return ev;  // keep CLI/rescue

  if (_display != NULL && _display->isOn()) {   // if screen is off, leave it off
    if (key == KEY_ENTER && ev == BUTTON_EVENT_CLICK && millis() < _unlock_until) {
      lockButtons(false);
    } else {
      checkDisplayOn(0);
      showAlert("Locked: Menu x2", 1200);
    }
  }
  return BUTTON_EVENT_NONE;
}

void UITask::lockButtons(bool lock) {
  _locked = lock;
  _unlock_until = 0;
  checkDisplayOn(0);
  showAlert(lock ? "Keys locked" : "Unlocked", 800);
}
#endif

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        return !strcmp(_sensors->getSettingValue(i), "1");
      }
    }
  }
  return false;
}

void UITask::toggleGPS() {
    if (_sensors != NULL) {
    // toggle GPS on/off
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        if (strcmp(_sensors->getSettingValue(i), "1") == 0) {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, false);
          notify(UIEventType::ack);
        } else {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, true);
          notify(UIEventType::ack);
        }
        the_mesh->savePrefs();
        showAlert(_node_prefs->getGpsPrefs()->isGpsEnabled() ? "GPS: Enabled" : "GPS: Disabled", 800);
        _next_refresh = 0;
        break;
      }
    }
  }
}

void UITask::triggerGPS() {
  LocationProvider* location = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (location != NULL && !(location->hasHardwareEnableState() && !location->isHardwareEnabled())
      && location->startOnce()) {
    notify(UIEventType::ack);
  }
  _next_refresh = 0;
}

void UITask::toggleBuzzer() {
    // Toggle buzzer quiet mode
  #ifdef PIN_BUZZER
    if (buzzer.isQuiet()) {
      buzzer.quiet(false);
      notify(UIEventType::ack);
    } else {
      buzzer.quiet(true);
    }
    _node_prefs->buzzer_quiet = buzzer.isQuiet();
    the_mesh->savePrefs();
    showAlert(buzzer.isQuiet() ? "Buzzer: OFF" : "Buzzer: ON", 800);
    _next_refresh = 0;  // trigger refresh
  #endif
}
