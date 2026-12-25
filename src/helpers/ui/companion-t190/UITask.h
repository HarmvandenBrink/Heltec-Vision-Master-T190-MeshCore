// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 AND MIT
// Copyright (c) 2026 Harm van den Brink
// Contains parts of MeshCore, Copyright (c) 2025 Scott Powell / rippleradios.com, MIT License (t190/licenses/MeshCore.txt)
// UI of the companion radio on the colour screen of the Heltec Vision Master T190.
//
// This class is the link between MeshCore and the screen. It gets the messages, buttons, battery, clock
// and Bluetooth state from MeshCore and passes them on:
//   t190_model.h  the stored messages and nodes, and the View with everything that is on the screen
//   t190_nav.h    decides what is on the screen
//   t190_draw.h   draws it
//
// Everything here runs in the main loop, also the calls from the mesh. So no locks are needed, but every
// frame also stops the radio code for a moment: that is why it only draws when something changed.
#pragma once

#include <MeshCore.h>
#include <Arduino.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/CompanionNodePrefs.h>
#include <helpers/MultiSerialInterface.h>
#include <helpers/SensorManager.h>
#include <helpers/ui/AbstractUITask.h>
#include <helpers/ui/DisplayDriver.h>

#include "t190_model.h"
#include "t190_nav.h"

class UITask : public AbstractUITask {
  DisplayDriver* _display;            // NULL: no screen, then only the CLI rescue works
  SensorManager* _sensors = NULL;
  BaseChatMesh* the_mesh = NULL;
  NodePrefs* _node_prefs = NULL;
  uint32_t _ble_pin = 0;
  char _ble_name[48] = {0};           // name that the phone sees
  char _version[16] = {0};
  int _msgcount = 0;                  // messages waiting for the phone

  t190::MessageStore _messages;       // its memory is in PSRAM, see begin()
  t190::NodeStore _nodes;
  t190::Nav _nav;

  uint64_t _started_at = 0;
  uint64_t _next_button_check = 0;
  bool _button_down = false;

  // What is on the screen now
  bool _redraw = true;
  uint32_t _drawn_revision = 0;
  uint32_t _drawn_look = 0;
  uint64_t _look_checked_at = 0;

  char _alert[80] = {0};
  uint64_t _alert_until = 0;          // 0 = no alert

  float _batt_avg = 0;
  uint16_t _batt_mv = 0;              // what is shown
  uint64_t _batt_read_at = 0;         // 0 = never
#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  uint64_t _next_batt_check = 0;
#endif

  bool _clock_known = false;          // somebody set the clock since start
  int64_t _clock_start_us = 0;
  uint32_t _clock_start_rtc = 0;
  uint64_t _next_clock_check = 0;

  bool _rescue = false;               // until a restart
  uint64_t _last_advert = 0;
  uint64_t _save_prefs_at = 0;        // 0 = nothing to save
  uint64_t _power_off_at = 0;         // 0 = stay on

  // Direct messages that came in last, to recognise a sender that tries again
  struct Received {
    uint32_t hash;
    uint64_t at;
  };
  Received _received[8] = {};
  uint8_t _next_received = 0;

  void addMessage(t190::Message& m, mesh::Packet* pkt);
  bool isRepeat(const ContactInfo& from, uint32_t sender_timestamp, const char* text);
  uint32_t clockTime();
  void watchClock(uint64_t now);
  void readBattery(uint64_t now);
  void checkLowBattery(uint64_t now);
  void pollButtons(uint64_t now);
  void press(t190::Event e, uint64_t now);
  void perform(t190::Action action, uint64_t now);
  void sendAdvert(uint64_t now);
  void startPowerOff(uint64_t now, uint32_t delay_millis);
  void savePrefsIfNeeded();
  void updateScreen(uint64_t now);
  void fillView(t190::View& v, uint64_t now);

public:
  UITask(mesh::MainBoard* board, DisplayDriver* display = NULL)
    : AbstractUITask(board), _display(display), _nav(_messages, &_nodes) { }

  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
             BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

  void showAlert(const char* text, int duration_millis);
  int  getMsgCount() const { return _msgcount; }
  bool hasDisplay() const { return _display != NULL; }
  bool isButtonPressed() const;

  // MeshEventListener
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int offline_queue_size) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;

  // from AbstractUITask
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;

  void shutdown(bool restart = false);
};
