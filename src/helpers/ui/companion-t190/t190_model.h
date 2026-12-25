// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
// Data behind the T190 colour screen: messages, heard nodes, small text helpers and the View that
// t190::draw() gets. Pure C++ without Arduino, MeshCore or LovyanGFX, so it is tested on a computer.
//
// All times named ...Ms are 64-bit milliseconds since start. On the ESP32 use esp_timer_get_time() / 1000,
// not millis(), which starts again at 0 after 49 days.
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace t190 {

constexpr int kMaxMessages = 100;  // size of the message ring
constexpr int kMaxNodes = 20;      // heard nodes that are remembered
constexpr int kCardRows = 3;       // cards on the Messages page
constexpr int kNodeRows = 5;       // rows on the Nodes page; hold BOOT for the next rows
constexpr int kAvatarColors = 10;  // colours in the avatar palette
constexpr int kMaxSenderBytes = 32;
constexpr uint8_t kHopsDirect = 0xFF;                   // Message.hops: came over a known route, hops not known
constexpr uint32_t kClockValidFrom = 1735689600UL;      // 2025-01-01, before this the clock is not set

// ---------------------------------------------------------------------------------------------------
// UTF-8
// ---------------------------------------------------------------------------------------------------

namespace model_detail {

// Bytes of the character that starts with this byte. 1 for ASCII and for bytes that cannot start one.
inline size_t charBytes(uint8_t lead) {
  if (lead >= 0xC2 && lead <= 0xDF) return 2;
  if (lead >= 0xE0 && lead <= 0xEF) return 3;
  if (lead >= 0xF0 && lead <= 0xF4) return 4;
  return 1;
}

// Shortens len so that s[0..len) does not end in the middle of a character.
inline size_t wholeChars(const char* s, size_t len) {
  for (size_t back = 1; back <= 4 && back <= len; back++) {
    uint8_t c = (uint8_t)s[len - back];
    if ((c & 0xC0) == 0x80) continue;  // continuation byte, look further back for the start
    return charBytes(c) > back ? len - back : len;
  }
  return len;  // not UTF-8 at all, cut anywhere
}

// Next code point; 0 at the end, 0xFFFD for broken bytes. Never moves past the terminating zero.
inline uint32_t nextChar(const char*& p) {
  const uint8_t* s = (const uint8_t*)p;
  if (s[0] == 0) return 0;
  size_t n = charBytes(s[0]);
  if (n == 1) {
    p++;
    return s[0] < 0x80 ? s[0] : 0xFFFD;
  }
  uint32_t cp = s[0] & (0xFFu >> (n + 1));
  for (size_t i = 1; i < n; i++) {
    if ((s[i] & 0xC0) != 0x80) {
      p += i;
      return 0xFFFD;
    }
    cp = (cp << 6) | (s[i] & 0x3Fu);
  }
  p += n;
  if ((n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
    return 0xFFFD;
  }
  return cp;
}

// Writes the code point at out + pos when it fits together with a terminating zero. Returns the new length.
inline size_t putChar(char* out, size_t size, size_t pos, uint32_t cp) {
  char b[4];
  size_t n;
  if (cp < 0x80) {
    b[0] = (char)cp;
    n = 1;
  } else if (cp < 0x800) {
    b[0] = (char)(0xC0 | (cp >> 6));
    b[1] = (char)(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    b[0] = (char)(0xE0 | (cp >> 12));
    b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    b[2] = (char)(0x80 | (cp & 0x3F));
    n = 3;
  } else {
    b[0] = (char)(0xF0 | (cp >> 18));
    b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    b[3] = (char)(0x80 | (cp & 0x3F));
    n = 4;
  }
  if (pos + n + 1 > size) return pos;
  memcpy(out + pos, b, n);
  out[pos + n] = 0;
  return pos + n;
}

inline bool isRegionalIndicator(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }

inline bool isEmoji(uint32_t cp) {
  if (cp >= 0x1F3FB && cp <= 0x1F3FF) return false;  // skin tone, belongs to the emoji before it
  return (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) || cp == 0x231A || cp == 0x231B ||
         (cp >= 0x23E9 && cp <= 0x23FA) || cp == 0x2B50 || cp == 0x2B55 || cp == 0x2B1B || cp == 0x2B1C;
}

inline bool isLetterOrDigit(uint32_t cp) {
  if (cp < 0x80) return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
  if (cp < 0xC0) return cp == 0xAA || cp == 0xB5 || cp == 0xBA;
  if (cp == 0xD7 || cp == 0xF7) return false;        // multiply and divide signs
  if (cp >= 0x300 && cp <= 0x36F) return false;      // loose accents
  if (cp >= 0x2000 && cp <= 0x2BFF) return false;    // punctuation, currency, arrows, symbols
  if (cp >= 0x3000 && cp <= 0x303F) return false;    // CJK punctuation
  if (cp >= 0xE000 && cp <= 0xF8FF) return false;    // private use
  if (cp >= 0xFE00 && cp <= 0xFE0F) return false;    // variation selectors
  if (cp >= 0xFFF0 && cp <= 0xFFFF) return false;    // includes the mark for broken bytes
  if (cp == 0xFEFF || cp >= 0x1F000) return false;
  return true;
}

// Capital for ASCII, Latin-1 and Latin Extended-A, which is what the fonts have. The rest stays as it is.
inline uint32_t toCapital(uint32_t cp) {
  if (cp >= 'a' && cp <= 'z') return cp - 32;
  if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return cp - 32;
  if (cp == 0xFF) return 0x178;
  if (cp == 0x131) return 'I';
  if (cp == 0x17F) return 'S';
  bool evenIsCapital = (cp >= 0x100 && cp <= 0x12F) || (cp >= 0x132 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177);
  bool oddIsCapital = (cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E);
  if (evenIsCapital && (cp & 1)) return cp - 1;
  if (oddIsCapital && !(cp & 1)) return cp - 1;
  return cp;
}

// Makes a fixed text field safe to show: always terminated, no half character at the end and no control
// characters. A newline stays when keepNewline is set, otherwise it becomes a space.
inline void tidy(char* s, size_t size, bool keepNewline) {
  s[size - 1] = 0;
  size_t len = wholeChars(s, strlen(s));
  size_t w = 0;
  for (size_t r = 0; r < len; r++) {
    uint8_t c = (uint8_t)s[r];
    if (c == '\r' && keepNewline) continue;  // "\r\n" becomes "\n"
    if ((c < 0x20 && !(c == '\n' && keepNewline)) || c == 0x7F) c = ' ';
    s[w++] = (char)c;
  }
  s[w] = 0;
}

}  // namespace model_detail

// Copies at most srcLen bytes and always terminates. When it does not fit it is cut between two characters,
// never inside one. Returns the length of the copy. src and dst may overlap.
inline size_t copyUtf8(char* dst, size_t dstSize, const char* src, size_t srcLen) {
  if (dst == nullptr || dstSize == 0) return 0;
  size_t n = 0;
  if (src != nullptr) {
    while (n < srcLen && n < dstSize - 1 && src[n] != 0) n++;
    n = model_detail::wholeChars(src, n);
    memmove(dst, src, n);
  }
  dst[n] = 0;
  return n;
}

inline size_t copyUtf8(char* dst, size_t dstSize, const char* src) { return copyUtf8(dst, dstSize, src, (size_t)-1); }

// Channel texts arrive as "Sender: message". Splits at the first ": ". Without a usable name in front (no
// ": ", nothing before it, or more than a node name can hold) sender stays empty and body gets the whole
// text. Returns true when a sender was found. text must not overlap sender or body.
inline bool splitSender(const char* text, char* sender, size_t senderSize, char* body, size_t bodySize) {
  if (text == nullptr) text = "";
  const char* sep = strstr(text, ": ");
  size_t nameLen = sep != nullptr ? (size_t)(sep - text) : 0;
  if (nameLen == 0 || nameLen > (size_t)kMaxSenderBytes || memchr(text, '\n', nameLen) != nullptr) {
    copyUtf8(sender, senderSize, "");
    copyUtf8(body, bodySize, text);
    return false;
  }
  copyUtf8(sender, senderSize, text, nameLen);
  copyUtf8(body, bodySize, sep + 2);
  return true;
}

// ---------------------------------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------------------------------

enum : uint8_t { kKindDirect = 0, kKindChannel = 1, kKindRoom = 2 };

struct Message {
  uint32_t id = 0;         // set by MessageStore::add(), never 0 for a stored message
  uint64_t arrivedMs = 0;  // for the age
  uint32_t time = 0;       // our own clock when it arrived (UTC epoch); below kClockValidFrom = not known
  char sender[33] = {0};
  char channel[33] = {0};  // channel or room name, empty for a direct message
  char text[176] = {0};
  uint8_t kind = kKindDirect;
  uint8_t hops = kHopsDirect;
  float snr = 0;
  float rssi = 0;
  bool unread = false;     // set by MessageStore::add()
};

// Ring with the latest messages. The memory comes from the caller (PSRAM on the board). Without memory the
// store is simply always empty. Pointers from at() and find() are valid until the next add().
class MessageStore {
public:
  explicit MessageStore(Message* storage = nullptr, int capacity = 0) { begin(storage, capacity); }

  void begin(Message* storage, int capacity) {
    _slots = storage;
    _capacity = (storage != nullptr && capacity > 0) ? capacity : 0;
    _head = 0;
    _count = 0;
  }

  // Stores a copy as the newest, unread message; the oldest one goes when the ring is full.
  // Returns its id, or 0 when there is no memory.
  uint32_t add(const Message& in) {
    if (_capacity == 0) return 0;
    Message m = in;  // copy first, 'in' may live in the slot that is reused
    if (++_lastId == 0) _lastId = 1;
    m.id = _lastId;
    m.unread = true;
    model_detail::tidy(m.sender, sizeof(m.sender), false);
    model_detail::tidy(m.channel, sizeof(m.channel), false);
    model_detail::tidy(m.text, sizeof(m.text), true);
    _head = (_head + 1) % _capacity;
    _slots[_head] = m;
    if (_count < _capacity) _count++;
    return m.id;
  }

  int count() const { return _count; }
  int capacity() const { return _capacity; }

  // 0 is the newest. nullptr when out of range.
  const Message* at(int i) const { return (i < 0 || i >= _count) ? nullptr : &_slots[slot(i)]; }

  // Position from the newest, or -1 when the message is no longer (or never was) in the ring.
  int indexOf(uint32_t id) const {
    if (id == 0) return -1;
    for (int i = 0; i < _count; i++) {
      if (_slots[slot(i)].id == id) return i;
    }
    return -1;
  }

  const Message* find(uint32_t id) const { return at(indexOf(id)); }

  int unread() const {
    int n = 0;
    for (int i = 0; i < _count; i++) n += _slots[slot(i)].unread ? 1 : 0;
    return n;
  }

  // Returns true when the message was still unread.
  bool markRead(uint32_t id) {
    int i = indexOf(id);
    if (i < 0 || !_slots[slot(i)].unread) return false;
    _slots[slot(i)].unread = false;
    return true;
  }

  void markAllRead() {
    for (int i = 0; i < _count; i++) _slots[slot(i)].unread = false;
  }

private:
  int slot(int i) const { return (_head - i + _capacity) % _capacity; }

  Message* _slots = nullptr;
  int _capacity = 0;
  int _head = 0;
  int _count = 0;
  uint32_t _lastId = 0;
};

// ---------------------------------------------------------------------------------------------------
// Heard nodes
// ---------------------------------------------------------------------------------------------------

// Same numbers as MeshCore's ADV_TYPE_*.
enum : uint8_t { kNodeUnknown = 0, kNodePerson = 1, kNodeRepeater = 2, kNodeRoom = 3, kNodeSensor = 4 };

struct NodeHeard {
  char name[33] = {0};
  uint8_t type = kNodeUnknown;
  uint8_t hops = 0;
  uint64_t arrivedMs = 0;
  float snr = 0;
  uint8_t key[8] = {0};  // first bytes of the public key
  bool hasKey = false;
};

// The last distinct nodes, most recent first. Hearing a node again moves it to the top.
class NodeStore {
public:
  void heard(const NodeHeard& in) {
    NodeHeard n = in;  // copy first, 'in' may be one of our own rows
    model_detail::tidy(n.name, sizeof(n.name), false);
    int from = 0;
    while (from < _count && !same(_nodes[from], n)) from++;
    if (from == _count) {  // new: takes a free row, or the row of the node that was silent longest
      if (_count < kMaxNodes) _count++;
      from = _count - 1;
    }
    for (int i = from; i > 0; i--) _nodes[i] = _nodes[i - 1];
    _nodes[0] = n;
  }

  int count() const { return _count; }
  const NodeHeard* at(int i) const { return (i < 0 || i >= _count) ? nullptr : &_nodes[i]; }

private:
  // The key decides when both have one, so a renamed node stays one row and two nodes that happen to have
  // the same name stay two rows. Otherwise the name decides.
  static bool same(const NodeHeard& a, const NodeHeard& b) {
    if (a.hasKey && b.hasKey) return memcmp(a.key, b.key, sizeof(a.key)) == 0;
    return strcmp(a.name, b.name) == 0;
  }

  NodeHeard _nodes[kMaxNodes];
  int _count = 0;
};

// ---------------------------------------------------------------------------------------------------
// Texts for on the screen
// ---------------------------------------------------------------------------------------------------

// "now", "5m", "2h", "3d". Give out at least 8 bytes.
inline void formatAge(char* out, size_t size, uint64_t nowMs, uint64_t thenMs) {
  uint64_t minutes = nowMs > thenMs ? (nowMs - thenMs) / 60000 : 0;
  if (minutes < 1) {
    snprintf(out, size, "now");
  } else if (minutes < 60) {
    snprintf(out, size, "%um", (unsigned)minutes);
  } else if (minutes < 24 * 60) {
    snprintf(out, size, "%uh", (unsigned)(minutes / 60));
  } else {
    uint64_t days = minutes / (24 * 60);
    snprintf(out, size, "%ud", (unsigned)(days > 9999 ? 9999 : days));
  }
}

// Time zone. A fixed offset (prefs tz_offset) wins from the POSIX string (UI_TZ) unless it is 0.
struct Zone {
  const char* posixTz = nullptr;  // like "CET-1CEST,M3.5.0,M10.5.0/3"; nullptr or "" = UTC
  float offsetHours = 0;
};

// False when the clock is not set yet.
inline bool localTime(uint32_t epoch, const Zone& zone, struct tm& out) {
  if (epoch < kClockValidFrom) return false;
  // time_t has 32 bits in Arduino core 2.x, later dates do not fit.
  if (sizeof(time_t) == 4 && epoch > 0x7FFFFFFFUL - 24 * 3600) return false;
  time_t t = (time_t)epoch;
  bool fixedOffset = zone.offsetHours >= -14.0f && zone.offsetHours <= 14.0f && zone.offsetHours != 0;
  if (fixedOffset) {
    t += (time_t)lroundf(zone.offsetHours * 60.0f) * 60;
    return gmtime_r(&t, &out) != nullptr;
  }
  if (zone.posixTz == nullptr || zone.posixTz[0] == 0) return gmtime_r(&t, &out) != nullptr;
  const char* current = getenv("TZ");
  if (current == nullptr || strcmp(current, zone.posixTz) != 0) {
    setenv("TZ", zone.posixTz, 1);
    tzset();
  }
  return localtime_r(&t, &out) != nullptr;
}

// "14:05", or "--:--" when the clock is not set. Give out at least 6 bytes.
inline void formatClock(char* out, size_t size, uint32_t epoch, const Zone& zone) {
  struct tm t;
  if (size == 0) return;
  if (!localTime(epoch, zone, t) || strftime(out, size, "%H:%M", &t) == 0) copyUtf8(out, size, "--:--");
}

// When a message arrived: "14:05" today, "3 Dec 14:05" on another day. A message from before the clock was
// set gets its time from its age. Empty when the time is not known. Give out at least 13 bytes.
inline void formatMessageTime(char* out, size_t size, const Message& m, uint32_t nowEpoch, uint64_t nowMs,
                              const Zone& zone) {
  if (size == 0) return;
  out[0] = 0;
  uint32_t then = m.time;
  if (then < kClockValidFrom) {
    uint64_t ageS = nowMs > m.arrivedMs ? (nowMs - m.arrivedMs) / 1000 : 0;
    if (nowEpoch < kClockValidFrom || ageS >= nowEpoch) return;
    then = nowEpoch - (uint32_t)ageS;
  }
  struct tm at, now;
  if (!localTime(then, zone, at)) return;
  bool today = !localTime(nowEpoch, zone, now) || (at.tm_yday == now.tm_yday && at.tm_year == now.tm_year);
  char buf[24];
  if (strftime(buf, sizeof(buf), today ? "%H:%M" : "%d %b %H:%M", &at) == 0) return;
  copyUtf8(out, size, !today && buf[0] == '0' ? buf + 1 : buf);
}

// "direct" = heard straight from the sender, "1 hop", "2 hops". A message over a known route does not tell
// how many repeaters passed it on. Give out at least 12 bytes.
inline void formatHops(char* out, size_t size, uint8_t hops) {
  if (hops == kHopsDirect) {
    snprintf(out, size, "known route");
  } else if (hops == 0) {
    snprintf(out, size, "direct");
  } else {
    snprintf(out, size, hops == 1 ? "%u hop" : "%u hops", (unsigned)hops);
  }
}

// Text of the channel pill: "private", "room" or the name of the channel, exactly as it is stored. In MeshCore
// "test" is a channel with a secret key and "#test" is one that everybody can read, so never add a "#".
// Give out at least 33 bytes.
inline void formatChannel(char* out, size_t size, const Message& m) {
  copyUtf8(out, size, m.kind == kKindDirect ? "private" : m.kind == kKindRoom ? "room" : m.channel);
}

// Screen timeouts the user can step through; 0 = always on.
inline uint32_t nextScreenTimeout(uint32_t seconds) {
  if (seconds == 0) return 30;
  if (seconds < 30) return 30;
  if (seconds < 60) return 60;
  if (seconds < 300) return 300;
  return 0;
}

// "30 s", "1 min", "Always on". Give out at least 16 bytes.
inline void formatTimeout(char* out, size_t size, uint32_t seconds) {
  if (seconds == 0) {
    snprintf(out, size, "Always on");
  } else if (seconds % 60 != 0) {
    snprintf(out, size, "%lu s", (unsigned long)seconds);
  } else {
    snprintf(out, size, "%lu min", (unsigned long)(seconds / 60));
  }
}

// Charge of a LiPo cell from its voltage. A LiPo stays near 3.8 V for most of its charge and then drops
// fast, so a straight line from 3.0 to 4.2 V would still show about 50 percent when it is nearly empty.
inline uint8_t batteryPercent(uint16_t milliVolts) {
  static const uint16_t mv[] = {3270, 3610, 3690, 3730, 3770, 3800, 3840, 3870, 3950, 4020, 4110, 4200};
  static const uint8_t pct[] = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
  const int n = sizeof(mv) / sizeof(mv[0]);
  if (milliVolts <= mv[0]) return 0;
  for (int i = 1; i < n; i++) {
    if (milliVolts < mv[i]) {
      return (uint8_t)(pct[i - 1] + (milliVolts - mv[i - 1]) * (pct[i] - pct[i - 1]) / (mv[i] - mv[i - 1]));
    }
  }
  return 100;
}

// Always the same colour for the same name, 0 .. colors - 1.
inline uint8_t avatarColor(const char* name, uint8_t colors = kAvatarColors) {
  uint32_t h = 2166136261u;  // FNV-1a
  for (const char* p = name != nullptr ? name : ""; *p != 0; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  h ^= h >> 16;  // the low bits of FNV are weak for short names
  return colors > 0 ? (uint8_t)(h % colors) : 0;
}

// What goes in the round avatar: the first emoji of the name (a flag is two code points), else the first
// letter or digit as a capital, else "?". Returns true for an emoji. Give out at least 9 bytes.
inline bool avatarInitial(const char* name, char* out, size_t size) {
  using namespace model_detail;
  if (size == 0) return false;
  out[0] = 0;
  uint32_t letter = 0;
  const char* p = name != nullptr ? name : "";
  while (uint32_t cp = nextChar(p)) {
    if (isRegionalIndicator(cp)) {
      const char* q = p;
      uint32_t second = nextChar(q);
      if (!isRegionalIndicator(second)) continue;  // half a flag
      putChar(out, size, putChar(out, size, 0, cp), second);
      return true;
    }
    if (isEmoji(cp)) {
      putChar(out, size, 0, cp);
      return true;
    }
    if (letter == 0 && isLetterOrDigit(cp)) letter = cp;
  }
  putChar(out, size, 0, letter != 0 ? toCapital(letter) : '?');
  return false;
}

// ---------------------------------------------------------------------------------------------------
// What the screen shows
// ---------------------------------------------------------------------------------------------------

enum class Page : uint8_t { Messages, Nodes, Radio, Phone, Advert, Screen, Power };
constexpr int kPageCount = 7;

enum class Mode : uint8_t { List, Reading };  // Reading = one message full screen, only on Messages

// Everything draw() needs for one frame. Nav::fill() sets the fields marked (nav), fillClocks() the ones
// marked (clock), the caller sets the rest. Pointers are valid until a message or node is added, so fill
// the View again before every draw.
struct View {
  uint64_t nowMs = 0;  // (nav) ages are nowMs - arrivedMs

  // Status bar, on every page
  char nodeName[33] = {0};
  char clock[6] = {0};  // (clock) "14:05" or "--:--"
  bool btEnabled = false;
  bool btConnected = false;
  uint8_t batteryPercent = 0;
  uint16_t batteryMv = 0;

  // Where the user is
  Page page = Page::Messages;  // (nav) also for the page dots
  Mode mode = Mode::List;      // (nav)

  // Messages page, Mode::List. No cards: "No messages yet", with the PIN when no phone is connected.
  const Message* cards[kCardRows] = {nullptr, nullptr, nullptr};  // (nav) newest first
  uint8_t cardCount = 0;                                          // (nav)
  uint16_t messageCount = 0;                                      // (nav) all stored messages
  uint16_t unreadCount = 0;                                       // (nav)

  // Messages page, Mode::Reading
  const Message* reading = nullptr;  // (nav) never nullptr in Mode::Reading
  uint16_t readIndex = 0;            // (nav) 0 = newest; show readIndex + 1 "/" readTotal
  uint16_t readTotal = 0;            // (nav)
  uint8_t readPart = 0;              // (nav) screenful of a long text, 0 .. readParts - 1
  uint8_t readParts = 1;             // (nav) from the function given to Nav::setPartsFn()
  bool autoShown = false;            // (nav) popped up by itself and leaves again by itself
  uint32_t autoLeftMs = 0;           // (nav) time until it leaves
  char readTime[16] = {0};           // (clock) "14:05", "3 Dec 14:05" or empty

  bool hints = false;  // (nav) somebody just pressed a button: show what the buttons do here
  bool rescue = false;  // CLI rescue mode: MeshCore does not talk to the phone until a restart

  // Over the top of any page
  const Message* banner = nullptr;  // (nav) new message while the user is busy, nullptr = none
  char alert[80] = {0};             // short result like "Advert sent", empty = none

  // Nodes page. No rows: "No nodes heard yet".
  const NodeHeard* nodes[kNodeRows] = {nullptr, nullptr, nullptr, nullptr, nullptr};  // (nav)
  uint8_t nodeCount = 0;  // (nav) rows in nodes[]
  uint8_t nodeTotal = 0;  // (nav) all known nodes
  uint8_t nodePart = 0;   // (nav) which rows, 0 .. nodeParts - 1
  uint8_t nodeParts = 1;  // (nav) above 1: hold BOOT for more

  // Radio page
  float freqMhz = 0;
  float bwKhz = 0;
  uint8_t sf = 0;
  uint8_t cr = 0;
  int8_t txDbm = 0;
  int16_t noiseFloor = 0;
  uint32_t packetsRecv = 0;
  uint32_t packetsSent = 0;

  // Phone page (with btEnabled and btConnected)
  uint32_t pin = 0;        // 0 = no PIN known
  char btName[48] = {0};   // name to look for on the phone, empty = do not show

  // Advert page
  uint64_t lastAdvertMs = 0;  // 0 = none sent since start

  // Screen page
  uint32_t screenTimeoutS = 0;  // (nav) 0 = always on

  // Power page (with batteryPercent and batteryMv)
  bool poweringOff = false;       // "Switching off", waiting until BOOT is released
  const char* version = nullptr;  // firmware version, nullptr = do not show
};

// Sets the clock texts. Call after Nav::fill(), because it needs the message that is read.
inline void fillClocks(View& v, uint32_t nowEpoch, const Zone& zone) {
  formatClock(v.clock, sizeof(v.clock), nowEpoch, zone);
  v.readTime[0] = 0;
  if (v.reading != nullptr) formatMessageTime(v.readTime, sizeof(v.readTime), *v.reading, nowEpoch, v.nowMs, zone);
}

}  // namespace t190
