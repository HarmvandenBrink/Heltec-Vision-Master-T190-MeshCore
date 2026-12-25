// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 AND MIT
// Copyright (c) 2026 Harm van den Brink
// Contains parts of MeshCore, Copyright (c) 2025 Scott Powell / rippleradios.com, MIT License (t190/licenses/MeshCore.txt)
#include "UITask.h"

#include <esp_timer.h>
#include <helpers/TxtDataHelpers.h>
#include <new>
#include <sys/time.h>

#include "t190_draw.h"
#include "t190_text.h"
#include "target.h"

#ifndef UI_TZ
  #define UI_TZ "UTC0"
#endif
#ifndef BLE_NAME_PREFIX
  #define BLE_NAME_PREFIX "MeshCore-"   // same as in MyMesh.h
#endif

#define BUTTON_CHECK_MILLIS     20      // also skips the bouncing of the contacts
#define LOOK_CHECK_MILLIS       1000    // how often to look for changes in clock, ages, battery ...
#define BATT_READ_MILLIS        10000
#define BATT_STALE_MILLIS       60000   // after this the old average means nothing
#define BATT_STEP_MILLIVOLTS    10      // smaller changes are noise
#define SAVE_PREFS_DELAY_MILLIS 2000    // the user may press again for the next value
#define SAME_MESSAGE_MILLIS     300000
#define POWER_OFF_MILLIS        2000    // time to read "Switching off"
#define LOW_BATT_CHECK_MILLIS   8000
#define LOW_BATT_SHOW_MILLIS    3000

using t190::Action;
using t190::Event;
using t190::Message;
using t190::View;

// Milliseconds since start. Not millis(), which starts again at 0 after 49 days.
static uint64_t uptime() {
  return (uint64_t)esp_timer_get_time() / 1000;
}

// When this board was started, by the system clock. Only changes when somebody sets that clock.
static int64_t systemStartMicros() {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (int64_t)tv.tv_sec * 1000000 + tv.tv_usec - esp_timer_get_time();
}

// FNV-1a
class Hash {
  uint32_t _h = 2166136261u;

public:
  void add(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    while (len-- > 0) _h = (_h ^ *p++) * 16777619u;
  }
  void add(const char* text) { add(text, strlen(text) + 1); }
  void add(uint32_t n) { add(&n, sizeof(n)); }
  uint32_t get() const { return _h; }
};

// Changes when something on the screen changes by itself, so without a button press or a new message
// (Nav::revision() tells about those). When draw() starts to show more of such things, add them here.
static uint32_t lookOf(const View& v) {
  Hash h;
  auto age = [&](uint64_t since) { h.add((uint32_t)(v.nowMs > since ? (v.nowMs - since) / 60000 : 0)); };

  h.add(v.nodeName);
  h.add(v.clock);
  h.add(v.alert);
  h.add((uint32_t)(v.btEnabled | v.btConnected << 1 | v.poweringOff << 2 | v.rescue << 3 | v.batteryPercent << 8));
  h.add(v.autoLeftMs / 1000);
  if (v.banner) age(v.banner->arrivedMs);

  if (v.reading) {
    h.add(v.readTime);
    age(v.reading->arrivedMs);
    return h.get();
  }
  switch (v.page) {
    case t190::Page::Messages:
      for (auto card : v.cards) {
        if (card) age(card->arrivedMs);
      }
      break;
    case t190::Page::Nodes:
      h.add((uint32_t)v.nodeTotal);
      for (auto node : v.nodes) {
        if (!node) continue;
        h.add(node->name);
        h.add((uint32_t)(node->type | node->hops << 8));
        h.add((uint32_t)(int32_t)(node->snr * 4));
        age(node->arrivedMs);
      }
      break;
    case t190::Page::Radio:
      h.add(&v.freqMhz, sizeof(v.freqMhz));
      h.add(&v.bwKhz, sizeof(v.bwKhz));
      h.add((uint32_t)(v.sf | v.cr << 8 | (uint8_t)v.txDbm << 16));
      h.add((uint32_t)v.noiseFloor);
      h.add(v.packetsRecv);
      h.add(v.packetsSent);
      break;
    case t190::Page::Advert:
      if (v.lastAdvertMs) age(v.lastAdvertMs);
      break;
    case t190::Page::Power:
      h.add((uint32_t)v.batteryMv);
      break;
    case t190::Page::Phone:
    case t190::Page::Screen:
      break;
  }
  return h.get();
}

// main.cpp calls this at the end of setup(), after the mesh and Bluetooth were started and with the start
// screen still on. Nothing of this may move to the constructor: ui_task is a global object, and PSRAM and
// the other global objects may not be ready at that time.
void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date)
{
  (void)build_date;
  _display = display;
  _sensors = sensors;
  _node_prefs = node_prefs;
  _interfaceManager = serial;
  the_mesh = mesh;
  _ble_pin = ble_pin;

  user_btn.begin();
  user_btn2.begin();

  // The name that main.cpp gave to Bluetooth. A new node name is used there after a restart.
  if (node_prefs->ble_name[0]) {
    snprintf(_ble_name, sizeof(_ble_name), "%.*s", (int)sizeof(node_prefs->ble_name), node_prefs->ble_name);
  } else {
    snprintf(_ble_name, sizeof(_ble_name), "%s%.*s", BLE_NAME_PREFIX, (int)sizeof(node_prefs->node_name), node_prefs->node_name);
  }
  // e.g: v1.2.3-abcdef -> v1.2.3
  snprintf(_version, sizeof(_version), "%.*s", (int)strcspn(ver, "-"), ver);

  // Internal memory is needed for Bluetooth, so the messages are in PSRAM. Without PSRAM there is no
  // screen either, and the store stays empty.
  void* mem = _display != NULL ? ps_malloc(sizeof(Message) * t190::kMaxMessages) : NULL;
  if (mem != NULL) {
    Message* slots = (Message*)mem;
    for (int i = 0; i < t190::kMaxMessages; i++) new (&slots[i]) Message();
    _messages.begin(slots, t190::kMaxMessages);
  } else {
    MESH_DEBUG_PRINTLN("UITask: no memory for messages");
  }

  t190::textBegin();
  _nav.setPartsFn(t190::readingParts);

  // At start the clock has the time of the last contact that was saved, or a fixed date.
  _clock_start_us = systemStartMicros();
  _clock_start_rtc = rtc_clock.getCurrentTime() - (uint32_t)(uptime() / 1000);

  if (_display != NULL) _display->turnOn();
  _started_at = uptime();
  _nav.begin(_started_at, _node_prefs->ui_auto_off_delay);
}

void UITask::showAlert(const char* text, int duration_millis) {
  t190::copyUtf8(_alert, sizeof(_alert), text);
  _alert_until = uptime() + duration_millis;
  _redraw = true;
}

void UITask::notify(UIEventType t) {
  (void)t;   // the T190 has no buzzer, vibration motor or status LED
}

// ---- Clock ----

// Our clock, or 0 when it is not known. After every start MeshCore sets it to an old time, so it looks
// fine but is wrong. It is right after the phone (or something else) has set it.
uint32_t UITask::clockTime() {
  return _clock_known ? rtc_clock.getCurrentTime() : 0;
}

void UITask::watchClock(uint64_t now) {
  if (_clock_known || now < _next_clock_check) return;
  _next_clock_check = now + 1000;

  // The system clock and the uptime run on the same timer, so the difference shows every change.
  // A separate clock chip runs on its own and has whole seconds.
  int64_t moved = systemStartMicros() - _clock_start_us;
  int32_t chip_moved = (int32_t)(rtc_clock.getCurrentTime() - (uint32_t)(now / 1000) - _clock_start_rtc);
  _clock_known = llabs(moved) > 20000 || abs(chip_moved) > 5;
}

// ---- Battery ----

// One reading blocks for 10 ms and is not very exact, so read rarely and take the average.
void UITask::readBattery(uint64_t now) {
  bool stale = _batt_read_at == 0 || now - _batt_read_at > BATT_STALE_MILLIS;
  if (!stale && now - _batt_read_at < BATT_READ_MILLIS) return;

  uint16_t mv = getBattMilliVolts();
  _batt_read_at = now;
  _batt_avg = stale ? mv : _batt_avg + (mv - _batt_avg) / 4;
  if (stale || fabsf(_batt_avg - _batt_mv) >= BATT_STEP_MILLIVOLTS) _batt_mv = (uint16_t)lroundf(_batt_avg);
}

void UITask::checkLowBattery(uint64_t now) {
#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (now < _next_batt_check) return;
  _next_batt_check = now + LOW_BATT_CHECK_MILLIS;
  uint16_t mv = getBattMilliVolts();
  if (mv > 0 && mv < AUTO_SHUTDOWN_MILLIVOLTS && !board.isExternalPowered()) {
    showAlert("Battery is empty", LOW_BATT_SHOW_MILLIS * 2);
    startPowerOff(now, LOW_BATT_SHOW_MILLIS);
  }
#else
  (void)now;
#endif
}

// ---- Messages and nodes, called from the mesh ----

// pkt and all texts are only valid during the call, so everything is copied. Drawing is done later in
// loop(), then the mesh can first do its own work for this packet.
void UITask::addMessage(Message& m, mesh::Packet* pkt) {
  uint64_t now = uptime();
  m.arrivedMs = now;
  m.time = clockTime();
  m.hops = pkt->isRouteFlood() ? pkt->getPathHashCount() : t190::kHopsDirect;
  m.snr = pkt->getSNR();
  // The packet has no RSSI. The radio knows the one of the last packet, which is this one unless MeshCore
  // held it back for a while (rxdelay setting). 0 = not known.
  if (fabsf(radio_driver.getLastSNR() - m.snr) < 0.3f) m.rssi = radio_driver.getLastRSSI();

  uint32_t id = _messages.add(m);
  if (id != 0 && _power_off_at == 0) _nav.handle(Event::NewMessage, now, id);
}

// A sender that misses our confirmation sends the message again. MeshCore passes that on as a new one.
bool UITask::isRepeat(const ContactInfo& from, uint32_t sender_timestamp, const char* text) {
  Hash h;
  h.add(from.id.pub_key, PUB_KEY_SIZE);
  h.add(sender_timestamp);
  h.add(text);
  uint64_t now = uptime();
  for (auto& r : _received) {
    if (r.at != 0 && r.hash == h.get() && now - r.at < SAME_MESSAGE_MILLIS) return true;
  }
  _received[_next_received] = { h.get(), now };
  _next_received = (_next_received + 1) % (sizeof(_received) / sizeof(_received[0]));
  return false;
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  // we only want to show text messages on display, not cli data
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  if (!isRepeat(from, sender_timestamp, text)) {
    Message m;
    t190::copyUtf8(m.sender, sizeof(m.sender), from.name, sizeof(from.name));
    if (from.type == ADV_TYPE_ROOM) {
      m.kind = t190::kKindRoom;
      t190::copyUtf8(m.channel, sizeof(m.channel), from.name, sizeof(from.name));
    }
    t190::copyUtf8(m.text, sizeof(m.text), text);
    addMessage(m, pkt);
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  Message m;
  m.kind = t190::kKindChannel;
  t190::copyUtf8(m.channel, sizeof(m.channel), channel_details.name, sizeof(channel_details.name));
  t190::splitSender(text, m.sender, sizeof(m.sender), m.text, sizeof(m.text));
  addMessage(m, pkt);

  if (!hasConnection()) {
    notify(UIEventType::channelMessage);
  }
}

// The phone has fetched messages. They stay on our screen.
void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
}

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  (void)is_new;
  (void)path;
  t190::NodeHeard n;
  t190::copyUtf8(n.name, sizeof(n.name), contact.name, sizeof(contact.name));
  n.type = contact.type;
  n.hops = path_len & 63;    // the upper bits are the hash size, see Packet::getPathHashCount()
  n.arrivedMs = uptime();
  n.snr = radio_driver.getLastSNR();
  memcpy(n.key, contact.id.pub_key, sizeof(n.key));
  n.hasKey = true;
  _nodes.heard(n);

  if (!hasConnection()) {
    notify(UIEventType::newContactMessage);
  }
}

// ---- Buttons ----

bool UITask::isButtonPressed() const {
  return user_btn.isPressed();
}

void UITask::pollButtons(uint64_t now) {
  if (now < _next_button_check) return;
  _next_button_check = now + BUTTON_CHECK_MILLIS;

  int ev = user_btn.check();
  int ev2 = user_btn2.check();

  if (_display == NULL) {      // nobody can see what a button would do, so only keep the rescue
    if (ev == BUTTON_EVENT_LONG_PRESS && now - _started_at < t190::kCliRescueMs) the_mesh->enterCLIRescue();
    return;
  }

  // The first press only wakes the screen. Do that when the button goes down, not after it is released.
  bool was_down = _button_down;
  _button_down = user_btn.isPressed() || user_btn2.isPressed();
  if (!_nav.screenOn() && _button_down && !was_down) {
    user_btn.cancelClick();
    user_btn2.cancelClick();
    press(Event::Btn1Click, now);
    return;
  }
  if (_button_down && !was_down) _nav.buttonDown(now);

  if (ev == BUTTON_EVENT_CLICK) {
    press(Event::Btn1Click, now);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    press(Event::Btn1Double, now);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {   // somebody in a hurry
    for (int i = 0; i < 3; i++) press(Event::Btn1Click, now);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    press(Event::Btn1Long, now);
  }

  if (ev2 == BUTTON_EVENT_CLICK) {
    press(Event::Btn2Click, now);
  } else if (ev2 == BUTTON_EVENT_LONG_PRESS) {
    press(Event::Btn2Long, now);
  }
}

void UITask::press(Event e, uint64_t now) {
  perform(_nav.handle(e, now), now);
}

void UITask::perform(Action action, uint64_t now) {
  switch (action) {
    case Action::None:
    case Action::ScreenOff:    // updateScreen() follows Nav::screenOn()
      break;
    case Action::SendAdvert:
      sendAdvert(now);
      break;
    case Action::ToggleBluetooth:
      if (_rescue) break;        // the page says that only RST helps
      if (isBluetoothEnabled()) {
        disableBluetooth();      // the page shows the new state
      } else {
        enableBluetooth();
      }
      break;
    case Action::NextScreenTimeout:
      _node_prefs->ui_auto_off_delay = t190::nextScreenTimeout(_node_prefs->ui_auto_off_delay);
      _nav.setScreenTimeout(_node_prefs->ui_auto_off_delay);
      _save_prefs_at = now + SAVE_PREFS_DELAY_MILLIS;
      break;
    case Action::PowerOff:
      showAlert("Press RST to start again", POWER_OFF_MILLIS * 100);
      startPowerOff(now, POWER_OFF_MILLIS);
      break;
    case Action::CliRescue:
      the_mesh->enterCLIRescue();
      _rescue = true;
      showAlert("Rescue mode: the app does not work. Press RST to leave", 10000);
      break;
  }
}

void UITask::sendAdvert(uint64_t now) {
  notify(UIEventType::ack);

  mesh::Packet* pkt;
  if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name);
  } else {
    pkt = the_mesh->createSelfAdvert(_node_prefs->node_name, _sensors->node_lat, _sensors->node_lon);
  }
  if (pkt) {
    the_mesh->sendZeroHop(pkt);
    _last_advert = now;
    showAlert("Advert sent", 1500);
  } else {
    showAlert("Advert failed", 1500);
  }
}

// ---- Switching off ----

void UITask::startPowerOff(uint64_t now, uint32_t delay_millis) {
  _power_off_at = now + delay_millis;
  _redraw = true;
}

void UITask::savePrefsIfNeeded() {
  if (_save_prefs_at == 0) return;
  _save_prefs_at = 0;
  the_mesh->savePrefs();
}

// The board only starts again with its RST button (or new power): ESP32Board::enterDeepSleep() switches
// off every other way to wake it.
void UITask::shutdown(bool restart) {
  savePrefsIfNeeded();
  if (restart) {
    _board->reboot();
  } else {
    // Power off board including radio, display (see T190ColorBoard), GPS and components
    _board->powerOff();
  }
}

// ---- Screen ----

void UITask::fillView(View& v, uint64_t now) {
  _nav.fill(v, now);

  const NodePrefs& p = *_node_prefs;
  t190::copyUtf8(v.nodeName, sizeof(v.nodeName), p.node_name, sizeof(p.node_name));
  v.btEnabled = isBluetoothEnabled();
  v.btConnected = v.btEnabled && hasConnection();
  v.batteryMv = _batt_mv;
  v.batteryPercent = t190::batteryPercent(_batt_mv);
  if (_alert_until != 0) t190::copyUtf8(v.alert, sizeof(v.alert), _alert);

  v.freqMhz = p.freq;
  v.bwKhz = p.bw;
  v.sf = p.sf;
  v.cr = p.cr;
  v.txDbm = p.tx_power_dbm;
  v.noiseFloor = (int16_t)radio_driver.getNoiseFloor();
  v.packetsRecv = radio_driver.getPacketsRecv();
  v.packetsSent = radio_driver.getPacketsSent();

  v.pin = _ble_pin;
  t190::copyUtf8(v.btName, sizeof(v.btName), _ble_name);
  v.lastAdvertMs = _last_advert;
  v.rescue = _rescue;
  v.version = _version;

  if (_power_off_at != 0) {
    v.poweringOff = true;
    v.page = t190::Page::Power;
    v.mode = t190::Mode::List;
    v.reading = nullptr;
    v.banner = nullptr;
    v.autoShown = false;
    v.autoLeftMs = 0;
  }

  t190::Zone zone;
  zone.posixTz = UI_TZ;
  zone.offsetHours = p.tz_offset;
  t190::fillClocks(v, clockTime(), zone);
}

void UITask::updateScreen(uint64_t now) {
  if (!_nav.screenOn() && _power_off_at == 0) {
    if (_display->isOn()) _display->turnOff();
    return;
  }
  if (!_display->isOn()) {
    _display->turnOn();        // stays dark until push(), so the old picture is never seen
    _redraw = true;
  }
  if (_alert_until != 0 && now >= _alert_until) {
    _alert_until = 0;
    _redraw = true;
  }

  bool must = _redraw || _nav.revision() != _drawn_revision;
  if (!must && now - _look_checked_at < LOOK_CHECK_MILLIS) return;
  _look_checked_at = now;
  readBattery(now);

  View v;
  fillView(v, now);
  uint32_t look = lookOf(v);
  if (!must && look == _drawn_look) return;
  _redraw = false;
  _drawn_revision = _nav.revision();
  _drawn_look = look;

  int64_t t0 = esp_timer_get_time();
  t190::draw(display.canvas(), v);
  int64_t t1 = esp_timer_get_time();
  display.push();
  MESH_DEBUG_PRINTLN("UITask: draw %d us, push %d us", (int)(t1 - t0), (int)(esp_timer_get_time() - t1));
  (void)t0;
  (void)t1;
}

void UITask::loop() {
  uint64_t now = uptime();

  if (_display == NULL) {
    pollButtons(now);
    return;
  }

  if (_power_off_at != 0) {
    updateScreen(now);
    if (now >= _power_off_at && !isButtonPressed()) shutdown();   // must wait for the button to be released
    return;
  }

  watchClock(now);
  _nav.setScreenTimeout(_node_prefs->ui_auto_off_delay);          // may be changed with a CLI command
  pollButtons(now);
  perform(_nav.handle(Event::Tick, now), now);
  checkLowBattery(now);
  updateScreen(now);

  // after the screen, because writing to flash can take a while
  if (_save_prefs_at != 0 && now >= _save_prefs_at) savePrefsIfNeeded();
}
