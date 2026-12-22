#pragma once

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>
#include <helpers/sensors/LPPDataHelpers.h>

#ifndef LED_STATE_ON
  #define LED_STATE_ON 1
#endif

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif
#ifdef PIN_VIBRATION
  #include <helpers/ui/GenericVibration.h>
#endif

#ifdef UI_HAS_TAP_INPUT
  #include <helpers/ui/LIS3DHTap.h>
#endif

#include <helpers/ui/AbstractUITask.h>
#include <helpers/CompanionNodePrefs.h>

#ifdef UI_NO_DISCOVER_SCREEN
  #error "UI_NO_DISCOVER_SCREEN is obsolete - use -D UI_DISCOVER_SCREEN=0 instead"
#endif

#ifndef UI_DISCOVER_SCREEN
  #define UI_DISCOVER_SCREEN  1
#endif

#if UI_DISCOVER_SCREEN
  #ifdef UI_RECENT_LIST_SIZE
    #define DISCOVERED_NODES_TABLE_SIZE UI_RECENT_LIST_SIZE
  #else
    #define DISCOVERED_NODES_TABLE_SIZE 4
  #endif

struct DiscoveredNode {
  float snr_in;
  float snr_out;
  uint8_t pubkey_prefix[9];
  uint8_t type;
  char name[32];
};
#endif

// Map page and idle show, for monochrome displays of 128 x 64 pixels. Needs MAP_FLASH_ADDR and MAP_FLASH_SIZE,
// an area of the flash that isn't used by the firmware
#ifndef UI_MAP_PAGE
  #define UI_MAP_PAGE  0
#endif

#if UI_MAP_PAGE
class MapView;
#endif

// MeshCore 2.0 style screens (Ui2.h): home glance, action ring, inbox with quick replies, SOS. Needs UI_MAP_PAGE
#ifndef UI_V2
  #define UI_V2  0
#endif
#if UI_V2
#include "UITaskLogic.h"
namespace ui2 { class Inbox; struct Sos; struct Msg; struct Here; class Motion; struct Target; class Replies; struct Status; }
class MapCanvas;
#endif

class UITask : public AbstractUITask {
  DisplayDriver* _display;
  SensorManager* _sensors;
  BaseChatMesh* the_mesh;
  uint32_t _ble_pin;
#ifdef PIN_BUZZER
  genericBuzzer buzzer;
#endif
#ifdef PIN_VIBRATION
  GenericVibration vibration;
#endif
  unsigned long _next_refresh, _auto_off;
  NodePrefs* _node_prefs;
  char _alert[80];
  unsigned long _alert_expiry;
  int _msgcount;
  unsigned long ui_started_at, next_batt_chck;
  unsigned long next_backlight_btn_check = 0;
  unsigned long _backlight_off = 0;
#ifdef PIN_STATUS_LED
  int led_state = 0;
  int next_led_change = 0;
  int last_led_increment = 0;
#endif

#ifdef PIN_USER_BTN_ANA
  unsigned long _analogue_pin_read_millis = millis();
#endif
#ifdef UI_HAS_TAP_INPUT
  LIS3DHTap tap_input;
  unsigned long _last_btn_down = 0;
#endif
#if UI_HAS_JOYSTICK
  bool _locked = false;
  unsigned long _unlock_until = 0;
#endif

  UIScreen* splash;
  UIScreen* home;
  UIScreen* msg_preview;
  UIScreen* curr;
#if UI_MAP_PAGE
  MapView* map_view;
  UIScreen* idle;
  UIScreen* before_idle;
  // The map lights up by itself for a while, and then it's as before
  unsigned long _peek_until = 0;      // 0 = it doesn't
  unsigned long _peek_start = 0;
  bool _peek_trace = false;           // it's for a ping or trace
  UIScreen* _peek_back;
  int _peek_page = 0;
  unsigned long _preview_at = 0;      // when to show the text of a message, after its way on the map. 0 = there's none
  bool _preview_over_map = false;     // back to the map after that
  unsigned long _last_lit = 0;        // when the screen was last on
  unsigned long _status_lit = 0, _status_dark = 0;   // the status screensaver: when it came on, and went off
  bool _was_lit = false;
  unsigned long _next_map_update = 0;
  uint32_t _trace_tag = 0;   // of the last trace that the app started
  bool _trace_sent = false;

  unsigned long _last_motion = 0, _next_accel = 0;
  void updateMap();
  void updateHeading();
  bool isLowForIdle();
  bool isWatchingMap();
  bool wantsHeading();
  void idleLoop();
  void peekMap(unsigned long duration_millis, bool for_trace = false);
  void endPeek();
  bool showMessageOnMap();
#endif

#if UI_V2
  UIScreen* v2_screen;
  UIScreen* tools_screen;
  UIScreen* hello_screen = NULL;
  UIScreen* settings_screen = NULL;
  ui2::Inbox* _inbox;
  ui2::Replies* _replies;           // the quick replies, also those learned from what was sent
  uint16_t _saved_changes = 0;      // the inbox as it was when kept in flash
  unsigned long _inbox_saved = 0;
  void loadInbox();
  void saveInbox();
  ui2::Sos* _sos;
  ui2::Motion* _motion;
  bool _presented = false;          // the last frame went through the motion
  unsigned long _alert_start = 0;
  bool _open_new_msg = false;   // show the next message that arrives
  int _shown_taps = 0;          // taps counted so far, shown in the corner
  void addToInbox(bool channel, const uint8_t* key, const char* name, const char* text, uint8_t hops);
  void sosSend();
  ui2::UnreadBlink _unread_blink;
  ui2::LowBattery _low_batt;
  unsigned long _batt_checked = 0;
  void unreadLed();      // flashes now and then while messages are unread and the screen is off
  void checkBattery();   // a warning at 15 % and at 5 %
#endif

  void userLedHandler();

  // Button action handlers
  char checkDisplayOn(char c);
  char handleLongPress(char c);
  char handleDoubleClick(char c);
  char handleTripleClick(char c);
#if UI_HAS_JOYSTICK
  int handleLocked(int ev, char key);
  void lockButtons(bool lock);
#endif

  void setCurrScreen(UIScreen* c);

public:

  UITask(mesh::MainBoard* board, DisplayDriver* display = NULL) : AbstractUITask(board), _display(display), _sensors(NULL) {
    next_batt_chck = _next_refresh = 0;
    ui_started_at = 0;
    curr = NULL;
  }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
             BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

  void gotoHomeScreen() {
#if UI_V2
    if (hello_screen && !_node_prefs->ui_hello) { setCurrScreen(hello_screen); return; }   // the first time
#endif
    setCurrScreen(home);
  }
  void showAlert(const char* text, int duration_millis);
#if UI_MAP_PAGE
  int renderMap(DisplayDriver& display, int page, int num_pages, bool radar);
  bool hasMapHere();
  int renderIdle(DisplayDriver& display);
  bool handleMapInput(char c);
  void startIdle();
#if UI_V2
  ui2::Status status(uint32_t now, const char* clock, const char* date);
  bool statusCycles() const;
  bool liveCycles() const;
  int32_t utcOffset(uint32_t now);
  float autoZone(uint32_t now = 0);   // hours ahead of UTC where we are
  bool mapInstalled() const;
#endif
  void stopIdle();
#endif
#if UI_V2
  int renderHome2(DisplayDriver& display);
  void openHomeRing();
  void showScreen(UIScreen* s) { setCurrScreen(s); }
  UIScreen* homeScreen() const { return home; }
  ui2::Inbox& inbox() { return *_inbox; }
  ui2::Replies& replies() { return *_replies; }
  ui2::Sos& sos() { return *_sos; }
  void motion(uint8_t kind);   // the next frames move from what is on the screen now to what comes
  bool moving();
  void present(DisplayDriver& display, const MapCanvas& c);   // puts a frame on the screen, with the motion
  bool isCurrent(const UIScreen* s) const { return curr == s; }
  void redraw() { _next_refresh = 0; }
  void openTools(UIScreen* back);
  void openSettings(UIScreen* back);
  void applySettings();
  void startSaver(uint8_t saver);
  int renderCompass(DisplayDriver& display);
  void markCoverage(bool hit, float snr);
  void mapSpot(double lat, double lon);
  bool externalPower() { return _board->isExternalPowered(); }
  bool tapping() const {   // taps being counted, not yet a gesture
#ifdef UI_HAS_TAP_INPUT
    return tap_input.isCounting();
#else
    return false;
#endif
  }
  int repeaters(ui2::Target* out, int max);   // the most recently heard first
  bool pingTarget(const ui2::Target& t, uint32_t& tag, uint32_t& timeout, uint8_t* sent = NULL, int* sent_len = NULL);
  void nameOf(const uint8_t* hash, int size, char* out, int len);
  void targetFor(const uint8_t* hash, int size, ui2::Target& t);
  NodePrefs* getNodePrefs() { return _node_prefs; }
  BaseChatMesh* mesh() { return the_mesh; }
  bool sendText(const ui2::Msg& chat, const char* text);   // to that conversation
  int sosTargets(const char* text);   // favorites, or the first channel. Sends 'text' to them unless it's NULL
  void startSos();
  void loadChannels();   // into the inbox, to list channels nothing was said in yet
  ui2::Here here();   // our position and heading, to show where others are
  bool canFind(const ui2::Msg& chat);   // they are on the map or radar
  void findOnMap(const ui2::Msg& chat);
  bool getPosition(double& lat, double& lon);
  void sendAdvert();
  void onACKRecv(uint32_t ack_crc) override;
  void onTextSent(bool channel, const uint8_t* key, const char* name, const char* text, uint32_t ack, uint32_t est_timeout) override;
#endif
  int  getMsgCount() const { return _msgcount; }
  bool hasDisplay() const { return _display != NULL; }
  bool isButtonPressed() const;
#if UI_HAS_JOYSTICK
  bool isLocked() const { return _locked; }
#endif

  BaseChatMesh* getMesh() const { return the_mesh; }
  uint32_t getBLEPin() const  { return _ble_pin; }

  bool isBuzzerQuiet() { 
#ifdef PIN_BUZZER
    return buzzer.isQuiet();
#else
    return true;
#endif
  }

  void toggleBuzzer();
  bool getGPSState();
  void toggleGPS();
  void triggerGPS();

  // MeshEventListener
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int offline_queue_size) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;
#if UI_MAP_PAGE
  void onPacketRecv(const mesh::Packet* pkt) override;
  void onTraceSent(uint32_t tag, uint8_t flags, const uint8_t* path_hashes, uint8_t path_len, uint32_t est_timeout) override;
  void showTrace();
  void onTraceRecv(mesh::Packet* pkt, uint32_t tag, uint32_t auth_code, uint8_t flags, const uint8_t* path_snrs,
                   const uint8_t* path_hashes, uint8_t path_len) override;
#endif

  // from AbstractUITask
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;

  void shutdown(bool restart = false);
};
