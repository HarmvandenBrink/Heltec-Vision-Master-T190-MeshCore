// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
// Navigation of the T190 colour screen: which page, which message, screen on or off, and what a button does.
// Pure C++ without Arduino, so it is tested on a computer.
//
//   every loop:      act(nav.handle(Event::Tick, nowMs));
//   button down:     nav.buttonDown(nowMs);
//   button event:    act(nav.handle(Event::Btn1Click, nowMs));
//   new message:     nav.handle(Event::NewMessage, nowMs, store.add(m));
//   after all that:  make the display match nav.screenOn(), and when nav.revision() changed or a second has
//                    passed: nav.fill(view, nowMs), add the other fields, fillClocks(), draw.
//
// Rules that are easy to miss:
// - The first press while the screen is off only wakes it.
// - A new message takes the whole screen for 12 s and then everything is exactly as before. The first button
//   press in those 12 s keeps it on the screen and marks it read. It never goes to an older message; it only
//   shows the next part of a long text. Holding a button closes the message.
// - A press that began just before the screen changed by itself was meant for what was there before, so it
//   only counts as "the user is here". Without this, holding BOOT to close a message that leaves at that
//   very moment could switch the device off from the Power page below it.
// - A button press on the Messages page marks ALL messages as read: somebody saw the list and the number of
//   new messages. Otherwise the number would only grow for a user who reads on the phone.
#pragma once

#include "t190_model.h"

namespace t190 {

enum class Event : uint8_t { Btn1Click, Btn1Double, Btn1Long, Btn2Click, Btn2Long, NewMessage, Tick };

// What the caller has to do. ScreenOff is also visible as screenOn() == false.
enum class Action : uint8_t {
  None,
  SendAdvert,
  ToggleBluetooth,
  NextScreenTimeout,  // save nextScreenTimeout(old) in the prefs and pass it to setScreenTimeout()
  PowerOff,           // wait until BOOT is released first
  ScreenOff,
  CliRescue           // BOOT held in the first 8 s after start
};

constexpr uint32_t kAutoShowMs = 12000;     // a new message is full screen this long
constexpr uint32_t kBannerMs = 4000;        // or in a banner this long
constexpr uint32_t kUserBusyMs = 10000;     // after a press the screen is not taken over
constexpr uint32_t kHintMs = 6000;          // after a press the screen tells what the buttons do
constexpr uint32_t kCliRescueMs = 8000;
// Time between the start of a press and its event: hold time, or multi-click window of MomentaryButton.
constexpr uint32_t kClickLagMs = 500;
constexpr uint32_t kDoubleLagMs = 900;
constexpr uint32_t kLongLagMs = 1500;       // the long press time of the buttons must be below this

class Nav {
public:
  // Number of screenfuls that a message needs in Reading. Called once each time a message is opened.
  typedef int (*PartsFn)(void* ctx, const Message& m);

  explicit Nav(MessageStore& messages, const NodeStore* nodes = nullptr) : _messages(messages), _nodes(nodes) {}

  // Call at start, with the screen on.
  void begin(uint64_t nowMs, uint32_t screenTimeoutS) {
    _now = _startMs = _activeMs = nowMs;
    _timeoutS = screenTimeoutS;
    _spot = _before = Spot();
    _screenOn = true;
    _autoShow = _pressed = _shifted = _kept = _hints = false;
    _bannerId = 0;
    _revision++;
  }

  void setPartsFn(PartsFn fn, void* ctx = nullptr) {
    _partsFn = fn;
    _partsCtx = ctx;
  }

  // 0 = always on. May be called every loop, so that a change made with the phone works at once.
  void setScreenTimeout(uint32_t seconds) {
    if (seconds == _timeoutS) return;
    _timeoutS = seconds;
    _revision++;
  }

  // A button goes down. What it does is only known later, but the user is here from now on: a message that
  // came by itself does not leave any more, and a new one does not take the screen.
  void buttonDown(uint64_t nowMs) {
    if (nowMs > _now) _now = nowMs;
    repair();
    if (!_screenOn) return;  // the event of this press wakes the screen
    if (_autoShow) {
      keep();
      _kept = true;
      _revision++;
    } else if (_now - _pressMs > kLongLagMs) {
      _kept = false;  // that press never gave an event
    }
    userIsHere();
  }

  // messageId is only used for NewMessage: the id from MessageStore::add().
  Action handle(Event e, uint64_t nowMs, uint32_t messageId = 0) {
    if (nowMs > _now) _now = nowMs;  // time never runs back
    repair();
    if (e == Event::Tick) return tick();
    if (e == Event::NewMessage) {
      newMessage(messageId);
      return Action::None;
    }
    return button(e);
  }

  bool screenOn() const { return _screenOn; }
  Page page() const { return _spot.page; }
  Mode mode() const { return _spot.mode; }
  uint32_t readingId() const { return _spot.mode == Mode::Reading ? _spot.id : 0; }
  int part() const { return _spot.part; }    // 0 .. parts() - 1
  int parts() const { return _spot.parts; }
  bool autoShown() const { return _autoShow; }
  uint32_t bannerId() const { return _bannerId; }  // 0 = no banner
  bool hints() const { return _hints; }
  int nodePart() const { return _spot.nodePart; }
  uint32_t screenTimeout() const { return _timeoutS; }
  uint32_t revision() const { return _revision; }  // changes when the screen must be drawn again

  // Sets every field of v that is marked (nav) in t190_model.h.
  void fill(View& v, uint64_t nowMs) {
    if (nowMs > _now) _now = nowMs;
    repair();
    v.nowMs = _now;
    v.page = _spot.page;
    v.mode = _spot.mode;

    v.cardCount = 0;
    for (int i = 0; i < kCardRows; i++) {
      v.cards[i] = _messages.at(i);
      if (v.cards[i] != nullptr) v.cardCount++;
    }
    v.messageCount = (uint16_t)_messages.count();
    v.unreadCount = (uint16_t)_messages.unread();

    bool reading = _spot.mode == Mode::Reading;
    v.reading = reading ? _messages.find(_spot.id) : nullptr;
    v.readIndex = reading ? (uint16_t)_messages.indexOf(_spot.id) : 0;
    v.readTotal = v.messageCount;
    v.readPart = _spot.part;
    v.readParts = _spot.parts;
    v.autoShown = _autoShow;
    v.autoLeftMs = _autoShow && _autoUntilMs > _now ? (uint32_t)(_autoUntilMs - _now) : 0;
    v.banner = _messages.find(_bannerId);
    v.hints = _hints;

    int first = _spot.nodePart * kNodeRows;
    v.nodeCount = 0;
    for (int i = 0; i < kNodeRows; i++) {
      v.nodes[i] = _nodes != nullptr ? _nodes->at(first + i) : nullptr;
      if (v.nodes[i] != nullptr) v.nodeCount++;
    }
    v.nodeTotal = (uint8_t)nodeTotal();
    v.nodePart = _spot.nodePart;
    v.nodeParts = (uint8_t)nodeParts();

    v.screenTimeoutS = _timeoutS;
  }

private:
  // Where the user is. A copy of this is all that is needed to go back.
  struct Spot {
    Page page = Page::Messages;
    Mode mode = Mode::List;
    uint32_t id = 0;       // message in Reading
    uint8_t part = 0;
    uint8_t parts = 1;
    uint8_t nodePart = 0;  // rows on the Nodes page
  };

  int nodeTotal() const { return _nodes != nullptr ? _nodes->count() : 0; }
  int nodeParts() const { return nodeTotal() > kNodeRows ? (nodeTotal() + kNodeRows - 1) / kNodeRows : 1; }

  void toList() {
    _spot = Spot();  // Messages page, List
  }

  // Full screen, at the first part or (when stepping back) at the last part.
  void open(const Message& m, bool atLastPart = false) {
    int parts = _partsFn != nullptr ? _partsFn(_partsCtx, m) : 1;
    _spot = Spot();
    _spot.mode = Mode::Reading;
    _spot.id = m.id;
    _spot.parts = (uint8_t)(parts < 1 ? 1 : parts > 255 ? 255 : parts);
    _spot.part = atLastPart ? _spot.parts - 1 : 0;
  }

  // The user pressed something to get here, so the message counts as read.
  void openForUser(const Message* m, bool atLastPart = false) {
    if (m == nullptr) {
      toList();
      return;
    }
    open(*m, atLastPart);
    _messages.markRead(m->id);
  }

  // The ring may have dropped the message on the screen. An automatic one just ends. Somebody who was
  // reading gets the oldest message that is left, which is the nearest one.
  void repair() {
    if (_bannerId != 0 && _messages.indexOf(_bannerId) < 0) {
      _bannerId = 0;
      _revision++;
    }
    if (_spot.mode == Mode::Reading && _messages.indexOf(_spot.id) < 0) {
      if (_autoShow) {
        endAutoShow();  // comes back here for the message below it
        repair();
        return;
      }
      const Message* oldest = _messages.at(_messages.count() - 1);
      if (oldest != nullptr) {
        open(*oldest);
      } else {
        toList();
      }
      dropBanner();
      shifted();
    }
    if (_spot.nodePart >= nodeParts()) _spot.nodePart = 0;
  }

  // The screen changed without a button.
  void shifted() {
    _shifted = true;
    _shiftMs = _now;
    _revision++;
  }

  void endAutoShow() {
    _autoShow = false;
    _spot = _before;
    shifted();
  }

  Action tick() {
    if (_autoShow && _now >= _autoUntilMs) {
      endAutoShow();
      repair();
    }
    if (_bannerId != 0 && _now >= _bannerUntilMs) {
      _bannerId = 0;
      _revision++;
    }
    if (_hints && _now - _pressMs >= kHintMs) {
      _hints = false;
      _revision++;
    }
    if (_screenOn && !_autoShow && _timeoutS != 0 && _now - _activeMs >= (uint64_t)_timeoutS * 1000) {
      _screenOn = _hints = false;
      _bannerId = 0;
      _revision++;
      return Action::ScreenOff;
    }
    return Action::None;
  }

  void newMessage(uint32_t id) {
    const Message* m = _messages.find(id);
    if (m == nullptr) return;
    _activeMs = _cameMs = _now;
    // An automatic message on the screen means that nobody pressed anything since it came: newest wins.
    bool userBusy = _screenOn && !_autoShow && _pressed && _now - _pressMs < kUserBusyMs;
    if (userBusy) {
      _bannerId = id;
      _bannerUntilMs = _now + kBannerMs;
      dropBanner();
      _revision++;
      return;
    }
    if (!_autoShow) _before = _spot;  // in a burst, keep the place from before the first one
    _autoShow = true;
    _autoUntilMs = _now + kAutoShowMs;
    _bannerId = 0;
    _screenOn = true;
    _hints = false;
    open(*m);
    shifted();
  }

  // The new message is already on the screen: as the first card, or because it is being read.
  void dropBanner() {
    if (_spot.mode == Mode::Reading ? _spot.id == _bannerId : _spot.page == Page::Messages) _bannerId = 0;
  }

  void userIsHere() {
    if (!_hints) _revision++;  // no new picture for every press, that would only delay the buttons
    _pressed = _hints = true;
    _pressMs = _activeMs = _now;
  }

  // The message that came by itself stays on the screen.
  void keep() {
    _autoShow = false;
    _messages.markRead(_spot.id);
  }

  Action button(Event e) {
    bool wasOn = _screenOn, wasAuto = _autoShow || _kept;
    _screenOn = true;
    _kept = false;
    if (_autoShow) keep();
    userIsHere();
    _revision++;
    if (e == Event::Btn1Long && _now - _startMs < kCliRescueMs) return Action::CliRescue;
    if (!wasOn) return Action::None;

    // What is on the screen now has been seen, unless it came during this press.
    if (_spot.mode == Mode::Reading) {
      _messages.markRead(_spot.id);
    } else if (_spot.page == Page::Messages && _now - _cameMs >= lagOf(e)) {
      _messages.markAllRead();
    }
    Action action = wasAuto ? pressOnAutomatic(e) : press(e);
    dropBanner();
    return action;
  }

  // The first press on a message that came by itself. When it was very soon after the message came, it was
  // meant for what was on the screen before.
  Action pressOnAutomatic(Event e) {
    if (_now - _shiftMs < kLongLagMs) return Action::None;
    if (e == Event::Btn1Long || e == Event::Btn2Long) {
      toList();
    } else if (e != Event::Btn1Double && _spot.part + 1 < _spot.parts) {
      _spot.part++;
    }
    return Action::None;
  }

  // How long ago the button may have gone down when its event comes.
  static uint32_t lagOf(Event e) {
    if (e == Event::Btn1Long || e == Event::Btn2Long) return kLongLagMs;
    return e == Event::Btn1Double ? kDoubleLagMs : kClickLagMs;
  }

  Action press(Event e) {
    if (_shifted && _now - _shiftMs < lagOf(e)) return Action::None;

    if (e == Event::Btn2Long) {
      toList();
      return Action::None;
    }
    if (_spot.mode == Mode::Reading) {
      if (e == Event::Btn1Long) {
        toList();
      } else if (e == Event::Btn1Double) {
        back();
      } else {
        forward();
      }
      return Action::None;
    }
    if (e == Event::Btn2Click) {
      openForUser(_messages.at(0));
      return Action::None;
    }
    if (e == Event::Btn1Long) return pageAction();
    int step = e == Event::Btn1Double ? kPageCount - 1 : 1;
    Page next = (Page)(((int)_spot.page + step) % kPageCount);
    _spot = Spot();
    _spot.page = next;
    return Action::None;
  }

  // Next part of this message, else the next older message, else back to the list.
  void forward() {
    if (_spot.part + 1 < _spot.parts) {
      _spot.part++;
    } else {
      openForUser(_messages.at(_messages.indexOf(_spot.id) + 1));
    }
  }

  // The same steps the other way.
  void back() {
    if (_spot.part > 0) {
      _spot.part--;
    } else {
      openForUser(_messages.at(_messages.indexOf(_spot.id) - 1), true);
    }
  }

  // BOOT held in List mode.
  Action pageAction() {
    switch (_spot.page) {
      case Page::Messages:
        openForUser(_messages.at(0));
        return Action::None;
      case Page::Nodes:
        _spot.nodePart = (uint8_t)((_spot.nodePart + 1) % nodeParts());
        return Action::None;
      case Page::Radio:
        return Action::None;
      case Page::Phone:
        return Action::ToggleBluetooth;
      case Page::Advert:
        return Action::SendAdvert;
      case Page::Screen:
        return Action::NextScreenTimeout;
      case Page::Power:
        return Action::PowerOff;
    }
    return Action::None;
  }

  MessageStore& _messages;
  const NodeStore* _nodes;
  PartsFn _partsFn = nullptr;
  void* _partsCtx = nullptr;

  Spot _spot;
  Spot _before;  // where to go back to after an automatic message
  bool _screenOn = true;
  bool _autoShow = false;
  bool _kept = false;     // the button that is down now is the first press on an automatic message
  bool _hints = false;
  bool _pressed = false;  // _pressMs is valid
  bool _shifted = false;  // _shiftMs is valid
  uint32_t _bannerId = 0;
  uint32_t _timeoutS = 60;
  uint32_t _revision = 0;

  uint64_t _now = 0;
  uint64_t _startMs = 0;
  uint64_t _activeMs = 0;  // last press or message, for the screen timeout
  uint64_t _pressMs = 0;
  uint64_t _shiftMs = 0;
  uint64_t _cameMs = 0;    // last message
  uint64_t _autoUntilMs = 0;
  uint64_t _bannerUntilMs = 0;
};

}  // namespace t190
