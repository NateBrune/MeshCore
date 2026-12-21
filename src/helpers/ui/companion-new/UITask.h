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
  unsigned long _next_map_update = 0;
  uint32_t _trace_tag = 0;   // of the last trace that the app started
  bool _trace_sent = false;

  unsigned long _last_motion = 0, _next_accel = 0;
  void updateMap();
  void updateHeading();
  bool isLowForIdle();
  bool isWatchingMap();
  void idleLoop();
  void peekMap(unsigned long duration_millis, bool for_trace = false);
  void endPeek();
  bool showMessageOnMap();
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

  void gotoHomeScreen() { setCurrScreen(home); }
  void showAlert(const char* text, int duration_millis);
#if UI_MAP_PAGE
  int renderMap(DisplayDriver& display, int page, int num_pages, bool radar);
  bool hasMapHere();
  int renderIdle(DisplayDriver& display);
  bool handleMapInput(char c);
  void startIdle();
  void stopIdle();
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
