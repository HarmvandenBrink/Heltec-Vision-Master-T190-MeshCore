// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
#include "t190_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "t190_text.h"

namespace t190 {
namespace {

// ---------------------------------------------------------------- look

// The screen has 5 or 6 bits per colour, these values stay blue-grey after rounding.
const uint32_t kBg = 0x0A0E14, kCard = 0x141C28, kRaised = 0x1C2A3A, kLine = 0x2A394A, kDot = 0x3A4B5E;
const uint32_t kText = 0xF2F6FA, kMuted = 0x8FA3B8;
const uint32_t kAccent = 0x3EA6FF, kGreen = 0x35C46A, kAmber = 0xFFB054, kRed = 0xFF5C5C;

// White letters are readable on all of these (contrast at least 4.5).
const uint32_t kAvatar[kAvatarColors] = {0x2F6FDB, 0x0E7C86, 0x23804A, 0x66751B, 0x94690F,
                                         0xB5541C, 0xC23F49, 0xB43A7C, 0x8650C9, 0x5A60D2};

const uint32_t kLightCircle = 0xB9C7D6;  // behind an emoji that is darker than kDarkEmoji
const int kDarkEmoji = 100;

const int kW = 320, kH = 170;
const int kBar = 24;                // status bar
const int kLeft = 6, kRight = 306;  // content; the page dots are right of it
const int kBottom = 166;
const int kPad = 8;
const int kAvatarSize = 32;

// Mode::Reading uses the whole screen
const int kReadLeft = 10, kReadWidth = 296;
const int kReadTop = 48, kReadHeight = 96;

// ---------------------------------------------------------------- shapes

uint32_t mix(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int s = 0; s <= 16; s += 8) {
    float v = (a >> s & 255) * (1 - t) + (b >> s & 255) * t;
    out |= (uint32_t)(v + 0.5f) << s;
  }
  return out;
}

// Blends single pixels into the sprite. Everything outside the sprite is skipped.
class Pixels {
 public:
  Pixels(LGFX_Sprite& sprite, uint32_t rgb) : g(sprite), color(rgb), w(sprite.width()), h(sprite.height()) {
    if (g.getColorDepth() == lgfx::rgb565_2Byte && g.getRotation() == 0) buf = (uint16_t*)g.getBuffer();
    r = rgb >> 19 & 31;
    gr = rgb >> 10 & 63;
    b = rgb >> 3 & 31;
  }

  // coverage 0 .. 1
  void put(int x, int y, float coverage) {
    if (coverage <= 0.02f || x < 0 || y < 0 || x >= w || y >= h) return;
    uint32_t a = coverage >= 1 ? 256 : (uint32_t)(coverage * 256);
    if (!buf) {
      g.fillRectAlpha(x, y, 1, 1, a > 255 ? 255 : a, color);
      return;
    }
    uint16_t* p = buf + y * w + x;
    uint32_t o = __builtin_bswap16(*p), k = 256 - a;  // sprite pixels have the high byte first
    uint32_t nr = ((o >> 11) * k + r * a + 128) >> 8;
    uint32_t ng = ((o >> 5 & 63) * k + gr * a + 128) >> 8;
    uint32_t nb = ((o & 31) * k + b * a + 128) >> 8;
    *p = __builtin_bswap16((uint16_t)(nr << 11 | ng << 5 | nb));
  }

  // Anti-aliased shape from a function that gives the distance of a point to its edge (negative inside).
  template <typename Distance>
  void shape(float x0, float y0, float x1, float y1, Distance distance) {
    int left = (int)floorf(x0 - 0.5f), right = (int)ceilf(x1 + 0.5f);
    int top = (int)floorf(y0 - 0.5f), bottom = (int)ceilf(y1 + 0.5f);
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > w) right = w;
    if (bottom > h) bottom = h;
    for (int y = top; y < bottom; y++)
      for (int x = left; x < right; x++) put(x, y, 0.5f - distance(x + 0.5f, y + 0.5f));
  }

 private:
  LGFX_Sprite& g;
  uint32_t color, r, gr, b;
  int w, h;
  uint16_t* buf = nullptr;
};

float length(float x, float y) { return sqrtf(x * x + y * y); }

void roundRect(LGFX_Sprite& g, int x, int y, int w, int h, int r, uint32_t rgb) {
  if (w <= 0 || h <= 0) return;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;
  g.fillRect(x + r, y, w - 2 * r, h, rgb);
  g.fillRect(x, y + r, r, h - 2 * r, rgb);
  g.fillRect(x + w - r, y + r, r, h - 2 * r, rgb);
  Pixels p(g, rgb);
  for (int j = 0; j < r; j++)
    for (int i = 0; i < r; i++) {
      float c = r + 0.5f - length(r - i - 0.5f, r - j - 0.5f);
      p.put(x + i, y + j, c);
      p.put(x + w - 1 - i, y + j, c);
      p.put(x + i, y + h - 1 - j, c);
      p.put(x + w - 1 - i, y + h - 1 - j, c);
    }
}

// ---------------------------------------------------------------- symbols

// Draws lines with round ends on a grid of 24 x 24 units, scaled to any size.
class Symbol {
 public:
  Symbol(LGFX_Sprite& sprite, float left, float top, float size, uint32_t rgb, float strokePx)
      : p(sprite, rgb), ox(left), oy(top), k(size / 24), half(strokePx / 2) {}

  void line(float x0, float y0, float x1, float y1) {
    float ax = ox + x0 * k, ay = oy + y0 * k, bx = ox + x1 * k, by = oy + y1 * k, r = half;
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    p.shape(fminf(ax, bx) - r, fminf(ay, by) - r, fmaxf(ax, bx) + r, fmaxf(ay, by) + r, [=](float x, float y) {
      float t = len2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / len2 : 0;
      t = t < 0 ? 0 : t > 1 ? 1 : t;
      return length(x - ax - t * dx, y - ay - t * dy) - r;
    });
  }

  void path(const float* xy, int points) {
    for (int i = 0; i + 1 < points; i++) line(xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3]);
  }

  void ring(float cx, float cy, float radius) { arc(cx, cy, radius, 0, 180); }

  void dot(float cx, float cy, float radius) {
    float x0 = ox + cx * k, y0 = oy + cy * k, r = radius * k;
    p.shape(x0 - r, y0 - r, x0 + r, y0 + r, [=](float x, float y) { return length(x - x0, y - y0) - r; });
  }

  // Part of a circle around the direction 'middle' (degrees, 0 = up, clockwise), 'spread' degrees to both sides.
  void arc(float cx, float cy, float radius, float middle, float spread) {
    const float rad = 0.01745329f;
    float x0 = ox + cx * k, y0 = oy + cy * k, r = radius * k, w = half, out = r + w;
    float ux = sinf(middle * rad), uy = -cosf(middle * rad);
    float ex = sinf(spread * rad), ey = cosf(spread * rad);
    bool full = spread >= 180;
    p.shape(x0 - out, y0 - out, x0 + out, y0 + out, [=](float x, float y) {
      float dx = x - x0, dy = y - y0;
      if (!full) {
        float along = dx * ux + dy * uy, side = fabsf(dx * uy - dy * ux);
        if (ey * side > ex * along) return length(side - ex * r, along - ey * r) - w;  // round end
      }
      return fabsf(length(dx, dy) - r) - w;
    });
  }

  // Outline of a rectangle with round corners.
  void box(float x, float y, float w, float h, float radius) {
    float cx = ox + (x + w / 2) * k, cy = oy + (y + h / 2) * k, r = radius * k, s = half;
    float hw = w / 2 * k, hh = h / 2 * k;
    p.shape(cx - hw - s, cy - hh - s, cx + hw + s, cy + hh + s, [=](float px, float py) {
      float qx = fabsf(px - cx) - hw + r, qy = fabsf(py - cy) - hh + r;
      float d = length(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
      return fabsf(d) - s;
    });
  }

 private:
  Pixels p;
  float ox, oy, k, half;
};

enum class Icon : uint8_t { Bluetooth, Person, Tower, Bubble, Pulse, Unknown, Display, Power };

void icon(LGFX_Sprite& g, Icon what, float x, float y, float size, uint32_t rgb, float stroke) {
  Symbol s(g, x, y, size, rgb, stroke);
  switch (what) {
    case Icon::Bluetooth: {
      static const float p[] = {6.5f, 7, 17.5f, 17, 12, 22, 12, 2, 17.5f, 7, 6.5f, 17};
      s.path(p, 6);
      break;
    }
    case Icon::Person:
      s.ring(12, 7.5f, 4.5f);
      s.arc(12, 21.5f, 8, 0, 85);
      break;
    case Icon::Tower:
      s.dot(12, 9, 2.2f);
      s.line(12, 10, 12, 22);
      s.arc(12, 9, 5.5f, 90, 42);
      s.arc(12, 9, 5.5f, 270, 42);
      s.arc(12, 9, 9.8f, 90, 42);
      s.arc(12, 9, 9.8f, 270, 42);
      break;
    case Icon::Bubble: {
      static const float p[] = {18, 17.5f, 11.5f, 17.5f, 7, 21.5f, 7, 17.5f, 6, 17.5f};
      s.path(p, 5);
      s.arc(6, 14, 3.5f, 225, 45);
      s.line(2.5f, 14, 2.5f, 7);
      s.arc(6, 7, 3.5f, 315, 45);
      s.line(6, 3.5f, 18, 3.5f);
      s.arc(18, 7, 3.5f, 45, 45);
      s.line(21.5f, 7, 21.5f, 14);
      s.arc(18, 14, 3.5f, 135, 45);
      break;
    }
    case Icon::Pulse: {
      static const float p[] = {2, 12, 6.5f, 12, 9.5f, 4, 14.5f, 20, 17.5f, 12, 22, 12};
      s.path(p, 6);
      break;
    }
    case Icon::Unknown:
      s.ring(12, 12, 8);
      s.dot(12, 12, 2);
      break;
    case Icon::Display:
      s.box(2.5f, 4, 19, 12.5f, 2.5f);
      s.line(12, 16.5f, 12, 20.5f);
      s.line(8, 20.5f, 16, 20.5f);
      break;
    case Icon::Power:
      s.arc(12, 13, 8.5f, 180, 142);
      s.line(12, 3, 12, 12);
      break;
  }
}

// Large symbol in a tinted circle, for the pages with one subject.
void hero(LGFX_Sprite& g, Icon what, int cx, int cy, uint32_t rgb) {
  roundRect(g, cx - 34, cy - 34, 68, 68, 34, rgb == kMuted ? kRaised : mix(kBg, rgb, 0.16f));
  icon(g, what, cx - 20, cy - 20, 40, rgb, 3);
}

// Small round mark at the lower right of a hero: a tick or a cross.
void heroMark(LGFX_Sprite& g, int cx, int cy, bool tick) {
  cx += 25;
  cy += 25;
  roundRect(g, cx - 13, cy - 13, 26, 26, 13, kBg);
  roundRect(g, cx - 10, cy - 10, 20, 20, 10, tick ? kGreen : kMuted);
  static const float ok[] = {6.5f, 12.5f, 10.5f, 16.5f, 17.5f, 8};
  Symbol s(g, cx - 10, cy - 10, 20, kBg, 2.2f);
  if (tick) {
    s.path(ok, 3);
  } else {
    s.line(8, 8, 16, 16);
    s.line(8, 16, 16, 8);
  }
}

// ---------------------------------------------------------------- small parts

void textRight(LGFX_Sprite& g, int right, int y, Font f, uint32_t rgb, const char* s) {
  drawText(g, right - textWidth(f, s), y, f, rgb, s);
}

// Wrapped text of at most maxLines lines, the last one with an ellipsis when there is more. Returns the y below.
int paragraph(LGFX_Sprite& g, int x, int y, int w, Font f, uint32_t rgb, const char* s, int maxLines) {
  Line l[8];
  if (maxLines > 8) maxLines = 8;
  int n = wrapText(f, s, w, l, maxLines), h = textHeight(f);
  for (int i = 0; i < n && i < maxLines; i++, y += h) {
    if (i == maxLines - 1 && n > maxLines) {
      drawTextFit(g, x, y, w, f, rgb, s + l[i].start);
    } else {
      drawLine(g, x, y, f, rgb, s, l[i]);
    }
  }
  return y;
}

// Number with a fixed number of decimals. No float printf, that uses the heap on the ESP32.
void formatNumber(char* out, size_t size, float value, int decimals, bool trimZeros) {
  int32_t scale = decimals == 3 ? 1000 : decimals == 2 ? 100 : decimals == 1 ? 10 : 1;
  if (!(value > -99999)) value = 0;  // also not-a-number
  if (value > 99999) value = 99999;
  long v = lroundf(value * scale);
  bool minus = v < 0;
  if (minus) v = -v;
  if (trimZeros) {
    while (decimals > 0 && v % 10 == 0) {
      v /= 10;
      scale /= 10;
      decimals--;
    }
  }
  if (decimals == 0) {
    snprintf(out, size, "%s%ld", minus ? "-" : "", v);
  } else {
    snprintf(out, size, "%s%ld.%0*ld", minus ? "-" : "", v / scale, decimals, v % scale);
  }
}

// "950", "12 345", "1.2 M"
void formatCount(char* out, size_t size, uint32_t n) {
  if (n >= 1000000) {
    snprintf(out, size, "%lu.%lu M", (unsigned long)(n / 1000000), (unsigned long)(n / 100000 % 10));
  } else if (n >= 1000) {
    snprintf(out, size, "%lu %03lu", (unsigned long)(n / 1000), (unsigned long)(n % 1000));
  } else {
    snprintf(out, size, "%lu", (unsigned long)n);
  }
}

// Who a message is from. Without a sender the channel is the best we have.
const char* senderName(const Message& m) {
  if (m.sender[0]) return m.sender;
  return m.channel[0] ? m.channel : "Unknown sender";
}

void avatar(LGFX_Sprite& g, int x, int y, const char* name) {
  char symbol[32];
  bool emoji = avatarSymbol(name, symbol, sizeof(symbol));
  uint32_t color = kAvatar[avatarColor(name) % kAvatarColors];
  // The colours of an emoji stand out on a darker circle, a dark emoji needs a light one.
  if (emoji) color = emojiBrightness(symbol) < kDarkEmoji ? kLightCircle : mix(kBg, color, 0.35f);
  if (!symbol[0]) strcpy(symbol, "?");
  roundRect(g, x, y, kAvatarSize, kAvatarSize, kAvatarSize / 2, color);
  if (emoji) {
    const int size = 24, edge = (kAvatarSize - size) / 2;
    drawEmoji(g, x + edge, y + edge, size, symbol);
    return;
  }
  int w = textWidth(Font::Title, symbol);
  drawText(g, x + (kAvatarSize - w + 1) / 2, textCenterY(Font::Title, y, kAvatarSize), Font::Title, 0xFFFFFF, symbol);
}

const int kPillH = 16;

// Width that drawTextFit() will use.
int fitWidth(LGFX_Sprite& g, Font f, const char* s, int maxW) {
  const int outside = 10000;  // draws nothing there
  return drawTextFit(g, outside, 0, maxW, f, 0, s) - outside;
}

// Small label with round ends. Returns the x after it.
int pill(LGFX_Sprite& g, int x, int y, int maxW, uint32_t back, uint32_t ink, const char* s) {
  int w = fitWidth(g, Font::Small, s, maxW - 14) + 14;
  if (w < 20) return x;
  roundRect(g, x, y, w, kPillH, kPillH / 2, back);
  drawTextFit(g, x + 7, textCenterY(Font::Small, y, kPillH), maxW - 14, Font::Small, ink, s);
  return x + w;
}

// Where the message came from: a private message stands out, channels and rooms are quiet.
int channelPill(LGFX_Sprite& g, int x, int y, int maxW, const Message& m) {
  char s[36];
  formatChannel(s, sizeof(s), m);
  if (!s[0]) return x;
  bool isPrivate = m.kind == kKindDirect;
  return pill(g, x, y, maxW, isPrivate ? mix(kCard, kAccent, 0.22f) : kLine, isPrivate ? kAccent : 0xB4C3D2, s);
}

int channelPillWidth(const Message& m) {
  char s[36];
  formatChannel(s, sizeof(s), m);
  return s[0] ? textWidth(Font::Small, s) + 14 : 0;
}

// Name and channel next to each other. When both are long, the channel gives way first.
void nameAndChannel(LGFX_Sprite& g, int x, int y, int maxW, const Message& m) {
  const char* name = senderName(m);
  bool showChannel = m.sender[0] || m.kind != kKindChannel;
  int pillW = showChannel ? channelPillWidth(m) : 0;
  int pillMin = pillW < 78 ? pillW : 78;
  int nameW = maxW - (pillMin ? pillMin + 6 : 0);
  int end = drawTextFit(g, x, y, nameW, Font::BodyBold, kText, name);
  if (showChannel) channelPill(g, end + 6, y + 2, x + maxW - end - 6, m);
}

// Four bars from the signal to noise ratio. LoRa still works far below 0 dB.
void signalBars(LGFX_Sprite& g, int x, int y, float snr) {
  int level = snr > 5 ? 4 : snr > -3 ? 3 : snr > -10 ? 2 : 1;
  for (int i = 0; i < 4; i++) {
    int h = 3 + 2 * i;
    g.fillRect(x + i * 4, y + 9 - h, 3, h, i < level ? kMuted : kLine);
  }
}

const int kKeyH = 18, kKeyGap = 5;

int bootKeyWidth() { return textWidth(Font::Small, "BOOT") + 12; }

// The BOOT button as a key, and what it does. Returns the x after it.
int bootKey(LGFX_Sprite& g, int x, int y, const char* what) {
  int w = bootKeyWidth(), ty = textCenterY(Font::Small, y, kKeyH);
  roundRect(g, x, y, w, kKeyH, 5, kLine);
  roundRect(g, x + 1, y + 1, w - 2, kKeyH - 3, 4, kRaised);
  drawText(g, x + 6, ty, Font::Small, kText, "BOOT");
  return drawText(g, x + w + kKeyGap, ty, Font::Small, kMuted, what);
}

// "Hold BOOT to ..."
void holdHint(LGFX_Sprite& g, int x, int y, const char* what) {
  bootKey(g, drawText(g, x, textCenterY(Font::Small, y, kKeyH), Font::Small, kMuted, "Hold") + kKeyGap, y, what);
}

int holdHintWidth(const char* what) {
  return textWidth(Font::Small, "Hold") + kKeyGap + bootKeyWidth() + kKeyGap + textWidth(Font::Small, what);
}

// ---------------------------------------------------------------- on every page

void battery(LGFX_Sprite& g, int x, int y, int percent) {
  const int w = 21, h = 11;
  uint32_t color = percent < 15 ? kRed : percent < 30 ? kAmber : kText;
  roundRect(g, x, y, w, h, 3, percent < 15 ? kRed : kMuted);
  roundRect(g, x + 1, y + 1, w - 2, h - 2, 2, kBg);
  g.fillRect(x + w, y + 3, 2, h - 6, percent < 15 ? kRed : kMuted);
  int fill = (percent * (w - 6) + 50) / 100;
  if (fill < 1) fill = 1;
  roundRect(g, x + 3, y + 3, fill, h - 6, 1, color);
}

void statusBar(LGFX_Sprite& g, const View& v) {
  char s[16];
  int percent = v.batteryPercent > 100 ? 100 : v.batteryPercent;
  int right = 314;
  battery(g, right - 23, 7, percent);
  snprintf(s, sizeof(s), "%d%%", percent);
  right -= 23 + 5 + textWidth(Font::Small, s);
  drawText(g, right, textCenterY(Font::Small, 0, 25), Font::Small, percent < 15 ? kRed : kMuted, s);

  right -= 8 + 14;
  icon(g, Icon::Bluetooth, right - 1, 4, 17, v.btConnected && v.btEnabled ? kAccent : kMuted, 1.6f);
  if (!v.btEnabled) {  // a cross at its lower right
    roundRect(g, right + 7, 12, 11, 11, 5, kBg);
    Symbol cross(g, right + 7, 12, 11, kAmber, 1.6f);
    cross.line(6, 6, 18, 18);
    cross.line(6, 18, 18, 6);
  }
  right -= 7 + textWidth(Font::BodyBold, v.clock);
  drawText(g, right, textCenterY(Font::BodyBold, 0, 25), Font::BodyBold, kText, v.clock);

  if (v.unreadCount > 0) {
    snprintf(s, sizeof(s), v.unreadCount > 99 ? "99+" : "%u", (unsigned)v.unreadCount);
    int w = textWidth(Font::Small, s) + 10;
    if (w < kPillH) w = kPillH;
    right -= 10 + w;
    roundRect(g, right, 4, w, kPillH, kPillH / 2, kAccent);
    drawText(g, right + (w - textWidth(Font::Small, s) + 1) / 2, textCenterY(Font::Small, 4, kPillH), Font::Small, kBg, s);
  }
  if (v.hints && v.page == Page::Messages && v.messageCount > 0 && !v.rescue) {  // for a moment instead of the name
    const char* what = kLeft + holdHintWidth("to read") + 5 <= right ? "to read" : "read";
    holdHint(g, kLeft, 3, what);
    return;
  }
  drawTextFit(g, kLeft + 4, textCenterY(Font::BodyBold, 0, 25), right - 10 - kLeft - 4, Font::BodyBold, v.rescue ? kAmber : kText,
              v.rescue ? "Rescue mode" : v.nodeName);
}

void pageDots(LGFX_Sprite& g, Page page) {
  const int pitch = 10, x = 311;
  int y = (kBar + kBottom - (kPageCount - 1) * pitch) / 2;
  for (int i = 0; i < kPageCount; i++, y += pitch) {
    bool here = i == (int)page;
    roundRect(g, x, y - (here ? 5 : 2), 4, here ? 10 : 4, 2, here ? kAccent : kDot);
  }
}

// Centred symbol, title and one line of text, for a page without content.
void emptyPage(LGFX_Sprite& g, Icon what, uint32_t rgb, const char* title, const char* text) {
  const int mid = (kLeft + kRight) / 2;
  hero(g, what, mid, 69, rgb);
  drawText(g, mid - textWidth(Font::Title, title) / 2, 110, Font::Title, kText, title);
  drawText(g, mid - textWidth(Font::Body, text) / 2, 136, Font::Body, kMuted, text);
}

// ---------------------------------------------------------------- Messages

void card(LGFX_Sprite& g, int y, int h, int contentH, const Message& m, uint64_t nowMs, Font f, int lines) {
  const int w = kRight - kLeft;
  if (m.unread) {
    roundRect(g, kLeft, y, 20, h, 8, kAccent);
    roundRect(g, kLeft + 3, y, w - 3, h, 7, kCard);
  } else {
    roundRect(g, kLeft, y, w, h, 8, kCard);
  }
  y += (h - contentH) / 2;
  avatar(g, kLeft + kPad, y + 4, senderName(m));

  int x = kLeft + kPad + kAvatarSize + kPad, right = kRight - 9;
  char age[8];
  formatAge(age, sizeof(age), nowMs, m.arrivedMs);
  int ageW = textWidth(Font::Small, age);
  drawText(g, right - ageW, y + 7, Font::Small, m.unread ? kAccent : kMuted, age);
  nameAndChannel(g, x, y + 3, right - ageW - 8 - x, m);
  paragraph(g, x, y + 22, right - x, f, m.unread ? kText : kMuted, m.text, lines);
}

void messagesPage(LGFX_Sprite& g, const View& v) {
  const Message* m[kCardRows];
  int n = 0;
  for (int i = 0; i < kCardRows && i < v.cardCount; i++)
    if (v.cards[i] != nullptr) m[n++] = v.cards[i];

  if (n == 0) {
    char s[64];
    if (v.btConnected || !v.btEnabled || v.rescue) {
      snprintf(s, sizeof(s), "New messages appear here");
    } else if (v.pin != 0) {
      snprintf(s, sizeof(s), "PIN for the MeshCore app: %03lu %03lu", (unsigned long)v.pin / 1000, (unsigned long)v.pin % 1000);
    } else {
      snprintf(s, sizeof(s), "Connect with the MeshCore app");
    }
    emptyPage(g, Icon::Bubble, kAccent, "No messages yet", s);
    return;
  }

  // Every card gets one line of text. What is left goes to the newest messages that need more lines.
  const int gap = 4, total = kBottom + 1 - kBar;
  Font f = n < 3 ? Font::Body : Font::Small;
  int lineH = textHeight(f), base = n < 3 ? 47 : 40;
  int free = total - n * base - (n - 1) * gap;
  int want[kCardRows], lines[kCardRows];
  for (int i = 0; i < n; i++) {
    want[i] = wrapText(f, m[i]->text, kRight - 9 - (kLeft + 2 * kPad + kAvatarSize), nullptr, 0);
    lines[i] = 1;
  }
  for (int round = 0; round < 5; round++)
    for (int i = 0; i < n; i++)
      if (want[i] > lines[i] && free >= lineH) {
        lines[i]++;
        free -= lineH;
      }
  int y = kBar;
  for (int i = 0; i < n; i++) {
    int content = base + (lines[i] - 1) * lineH, extra = n == 3 ? free / (n - i) : 0;
    free -= extra;
    card(g, y, content + extra, content, *m[i], v.nowMs, f, lines[i]);
    y += content + extra + gap;
  }
}

struct ReadingLayout {
  Font font;
  int perPart, total;
};

bool letterOrDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

// The largest size in which the whole text fits without breaking a word: a new message must be readable from
// a distance. Longer texts get the normal size, and more screenfuls when needed.
ReadingLayout readingLayout(const char* text) {
  Line l[4];
  for (Font f : {Font::Large, Font::Title}) {
    int fits = kReadHeight / textHeight(f), n = wrapText(f, text, kReadWidth, l, 4);
    bool good = n <= fits;
    for (int i = 1; good && i < n; i++) {
      int end = l[i - 1].start + l[i - 1].len;
      good = end < l[i].start || end == 0 || !letterOrDigit(text[end - 1]) || !letterOrDigit(text[end]);
    }
    if (good) return {f, fits, n};
  }
  return {Font::Body, kReadHeight / textHeight(Font::Body), wrapText(Font::Body, text, kReadWidth, nullptr, 0)};
}

void readingPage(LGFX_Sprite& g, const View& v) {
  static const Message none;
  const Message& m = v.reading != nullptr ? *v.reading : none;
  const int right = 310;

  // Who, where, when
  avatar(g, kReadLeft, 8, senderName(m));
  int x = kReadLeft + kAvatarSize + 10;
  int newW = v.autoShown ? textWidth(Font::Small, "New") + 14 : 0;
  if (newW) pill(g, right - newW, 7, newW, kAccent, kBg, "New");
  drawTextFit(g, x, 5, right - (newW ? newW + 10 : 0) - x, Font::BodyBold, kText, senderName(m));
  int timeW = textWidth(Font::Small, v.readTime);
  drawText(g, right - timeW, textCenterY(Font::Small, 26, kPillH), Font::Small, kMuted, v.readTime);
  channelPill(g, x, 26, right - timeW - 10 - x, m);

  // The text
  ReadingLayout r = readingLayout(m.text);
  Line lines[sizeof(m.text)];
  int n = wrapText(r.font, m.text, kReadWidth, lines, (int)sizeof(m.text));
  int first = v.readPart * r.perPart;
  if (first >= n) first = 0;
  for (int i = 0; i < r.perPart && first + i < n; i++)
    drawLine(g, kReadLeft, kReadTop + i * textHeight(r.font), r.font, kText, m.text, lines[first + i]);
  if (n == 0) drawText(g, kReadLeft, kReadTop, Font::Body, kMuted, "Message without text");

  // Scroll bar
  if (v.readParts > 1) {
    int h = kReadHeight / v.readParts;
    if (h < 8) h = 8;
    int part = v.readPart < v.readParts ? v.readPart : v.readParts - 1;
    roundRect(g, 313, kReadTop, 3, kReadHeight, 1, kLine);
    roundRect(g, 313, kReadTop + (kReadHeight - h) * part / (v.readParts - 1), 3, h, 1, kAccent);
  }

  // How it got here
  g.fillRect(kReadLeft, 148, right - kReadLeft, 1, kLine);
  const int y = 152;
  char s[24], num[12];
  snprintf(s, sizeof(s), "%u/%u", v.readIndex + 1u, (unsigned)v.readTotal);
  x = drawText(g, kReadLeft, y, Font::Small, kText, s);
  bool parts = v.readParts > 1;
  if (parts) {
    snprintf(s, sizeof(s), "part %u/%u", v.readPart + 1u, (unsigned)v.readParts);
    x = drawText(g, x + 12, y, Font::Small, kAccent, s);
  }
  if (v.hints) {  // somebody is pressing buttons: what they do comes first
    const char* next = v.readPart + 1 < v.readParts ? "more" : v.readIndex + 1 < v.readTotal ? "older" : "list";
    const char* back = "hold: back";
    int bx = right - textWidth(Font::Small, back);
    drawText(g, bx, y, Font::Small, kMuted, back);
    bootKey(g, bx - 14 - textWidth(Font::Small, next) - kKeyGap - bootKeyWidth(), 151, next);
  } else {
    if (m.rssi != 0) {
      formatNumber(num, sizeof(num), m.rssi, 0, false);
      snprintf(s, sizeof(s), "%s dBm", num);
      int rx = right - textWidth(Font::Small, s);
      drawText(g, rx, y, Font::Small, kMuted, s);
      if (!parts) {  // else there is no room for it
        formatNumber(num, sizeof(num), m.snr, 1, false);
        snprintf(s, sizeof(s), "SNR %s", num);
        rx -= 14 + textWidth(Font::Small, s);
        drawText(g, rx, y, Font::Small, kMuted, s);
      }
      signalBars(g, rx - 21, y + 3, m.snr);
    }
    formatHops(s, sizeof(s), m.hops);
    drawText(g, x + 12, y, Font::Small, kMuted, s);
  }

  // Time until an automatic message leaves
  if (v.autoShown) {
    uint32_t left = v.autoLeftMs > 12000 ? 12000 : v.autoLeftMs;
    g.fillRect(0, 0, kW, 2, kLine);
    g.fillRect(0, 0, kW * left / 12000, 2, kAccent);
  }
}

// ---------------------------------------------------------------- Nodes

void nodesPage(LGFX_Sprite& g, const View& v) {
  if (v.nodeCount == 0) {
    emptyPage(g, Icon::Tower, kAccent, "No nodes heard yet", "Other radios appear when heard");
    return;
  }
  char s[40];
  const int top = 43, rowH = 24;
  if (v.nodeParts > 1) {
    // Older ones are forgotten when the list is full
    snprintf(s, sizeof(s), "%u-%u of %s%u nodes", v.nodePart * kNodeRows + 1u, v.nodePart * kNodeRows + (unsigned)v.nodeCount,
             v.nodeTotal >= kMaxNodes ? "last " : "", (unsigned)v.nodeTotal);
    const char* what = v.nodePart + 1 < v.nodeParts ? "for more" : "for first";
    holdHint(g, kRight - 4 - holdHintWidth(what), 24, what);
  } else {
    snprintf(s, sizeof(s), v.nodeTotal == 1 ? "%u node heard" : "%u nodes heard", (unsigned)v.nodeTotal);
  }
  drawText(g, kLeft + 4, 26, Font::Small, kMuted, s);
  for (int i = 0; i < kNodeRows; i++) {
    const NodeHeard* n = i < v.nodeCount ? v.nodes[i] : nullptr;
    if (n == nullptr) continue;
    int y = top + i * rowH;
    g.fillRect(kLeft + 4, y, kRight - kLeft - 8, 1, kCard);
    Icon what = n->type == kNodePerson     ? Icon::Person
                : n->type == kNodeRepeater ? Icon::Tower
                : n->type == kNodeRoom     ? Icon::Bubble
                : n->type == kNodeSensor   ? Icon::Pulse
                                           : Icon::Unknown;
    uint32_t color = n->type == kNodePerson ? kAccent : n->type == kNodeRepeater ? kGreen : n->type == kNodeRoom ? kAmber : kMuted;
    icon(g, what, kLeft + 5, y + 4, 17, color, 1.6f);
    int ty = textCenterY(Font::Small, y + 1, rowH - 1);
    formatAge(s, sizeof(s), v.nowMs, n->arrivedMs);
    textRight(g, kRight - 4, ty, Font::Small, kMuted, s);
    formatHops(s, sizeof(s), n->hops);
    textRight(g, kRight - 42, ty, Font::Small, kMuted, s);
    signalBars(g, kRight - 112, y + 8, n->snr);
    drawTextFit(g, kLeft + 32, textCenterY(Font::Body, y + 1, rowH - 1), kRight - 122 - kLeft - 32, Font::Body, kText, n->name);
  }
}

// ---------------------------------------------------------------- Radio

void tile(LGFX_Sprite& g, int x, int y, int w, const char* label, const char* value, const char* unit) {
  roundRect(g, x, y, w, 40, 8, kCard);
  drawTextFit(g, x + kPad, y + 3, w - 2 * kPad, Font::Small, kMuted, label);
  int unitW = unit[0] ? textWidth(Font::Small, unit) + 4 : 0;
  int end = drawTextFit(g, x + kPad, y + 18, w - 2 * kPad - unitW, Font::BodyBold, kText, value);
  drawText(g, end + 4, y + 18 + textBaseline(Font::BodyBold) - textBaseline(Font::Small), Font::Small, kMuted, unit);
}

void radioPage(LGFX_Sprite& g, const View& v) {
  char s[24];
  formatNumber(s, sizeof(s), v.freqMhz, 3, false);
  int x = drawText(g, kLeft + 4, 28, Font::Big, kText, s);
  drawText(g, x + 6, 28 + textBaseline(Font::Big) - textBaseline(Font::Title), Font::Title, kMuted, "MHz");
  icon(g, Icon::Tower, kRight - 42, 30, 34, kAccent, 2.6f);

  int y = 78;
  snprintf(s, sizeof(s), "SF%u", (unsigned)v.sf);
  tile(g, kLeft, y, 64, "Spread", s, "");
  formatNumber(s, sizeof(s), v.bwKhz, 2, true);
  tile(g, kLeft + 68, y, 88, "Bandwidth", s, "kHz");
  snprintf(s, sizeof(s), "4/%u", (unsigned)v.cr);
  tile(g, kLeft + 160, y, 66, "Coding", s, "");
  snprintf(s, sizeof(s), "%d", (int)v.txDbm);
  tile(g, kLeft + 230, y, 70, "Power", s, "dBm");

  y += 44;
  snprintf(s, sizeof(s), "%d", (int)v.noiseFloor);
  tile(g, kLeft, y, 104, "Noise floor", v.noiseFloor ? s : "-", v.noiseFloor ? "dBm" : "");
  formatCount(s, sizeof(s), v.packetsRecv);
  tile(g, kLeft + 108, y, 94, "Received", s, "");
  formatCount(s, sizeof(s), v.packetsSent);
  tile(g, kLeft + 206, y, 94, "Sent", s, "");
}

// ---------------------------------------------------------------- Phone, Advert, Screen, Power

const int kHeroX = 46, kHeroY = 92, kTextX = 96, kTextW = 204;
const int kTitleY = 32, kInfoY = 58, kExtraY = 104, kHintY = 146;

void phonePage(LGFX_Sprite& g, const View& v) {
  if (v.rescue) {
    hero(g, Icon::Bluetooth, kHeroX, kHeroY, kMuted);
    heroMark(g, kHeroX, kHeroY, false);
    drawText(g, kTextX, kTitleY, Font::Title, kText, "Rescue mode");
    paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "The app cannot connect, only USB commands work", 2);
    drawText(g, kTextX, kExtraY, Font::Small, kText, "Press RST to leave");
    return;
  }
  if (!v.btEnabled) {
    hero(g, Icon::Bluetooth, kHeroX, kHeroY, kMuted);
    heroMark(g, kHeroX, kHeroY, false);
    drawText(g, kTextX, kTitleY, Font::Title, kText, "Bluetooth is off");
    paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "The app on your phone cannot connect now", 2);
    holdHint(g, kTextX, kHintY, "to start Bluetooth");
    return;
  }
  hero(g, Icon::Bluetooth, kHeroX, kHeroY, v.btConnected ? kAccent : kMuted);
  if (v.btConnected) {
    heroMark(g, kHeroX, kHeroY, true);
    drawText(g, kTextX, kTitleY, Font::Title, kText, "Phone connected");
    paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "Messages also go to the app on your phone", 2);
    drawTextFit(g, kTextX, kExtraY, kTextW, Font::Small, kMuted, v.btName);
  } else {
    drawText(g, kTextX, kTitleY, Font::Title, kText, "Pair your phone");
    drawTextFit(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, v.btName);
    if (v.pin != 0) {
      char s[16];
      snprintf(s, sizeof(s), "%03lu %03lu", (unsigned long)v.pin / 1000, (unsigned long)v.pin % 1000);
      drawTextFit(g, kTextX - 1, 77, kTextW, Font::Big, kText, s);
      drawText(g, kTextX, 119, Font::Small, kMuted, "PIN for the MeshCore app");
    }
  }
  holdHint(g, kTextX, kHintY, "to stop Bluetooth");
}

void advertPage(LGFX_Sprite& g, const View& v) {
  hero(g, Icon::Tower, kHeroX, kHeroY, kGreen);
  drawText(g, kTextX, kTitleY, Font::Title, kText, "Send advert");
  paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "Tells nearby nodes that you are here", 2);
  char s[32] = "Not sent since start";
  if (v.lastAdvertMs != 0) {
    char age[8];
    formatAge(age, sizeof(age), v.nowMs, v.lastAdvertMs);
    bool now = strcmp(age, "now") == 0;
    snprintf(s, sizeof(s), now ? "Last sent just now" : "Last sent %s ago", age);
  }
  drawText(g, kTextX, kExtraY, Font::Small, kMuted, s);
  holdHint(g, kTextX, kHintY, "to send");
}

void screenPage(LGFX_Sprite& g, const View& v) {
  hero(g, Icon::Display, kHeroX, kHeroY, kAccent);
  drawText(g, kTextX, kTitleY, Font::Title, kText, "Screen timeout");
  char s[64], t[24];
  formatTimeout(t, sizeof(t), v.screenTimeoutS);
  snprintf(s, sizeof(s), "Goes off after %s without a button press", t);
  paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, v.screenTimeoutS ? s : "The screen stays on all the time", 2);

  // The choices, in the order in which BOOT goes through them
  static const uint16_t seconds[] = {30, 60, 300, 0};
  static const char* const names[] = {"30 s", "1 min", "5 min", "Always"};
  static const uint8_t widths[] = {45, 49, 50, 60};
  roundRect(g, kTextX, kExtraY, kTextW, 24, 7, kCard);
  for (int i = 0, x = kTextX; i < 4; x += widths[i++]) {
    bool here = v.screenTimeoutS == seconds[i];
    if (here) roundRect(g, x + 2, kExtraY + 2, widths[i] - 4, 20, 6, kAccent);
    drawText(g, x + (widths[i] - textWidth(Font::Small, names[i])) / 2, textCenterY(Font::Small, kExtraY, 24), Font::Small,
             here ? kBg : kMuted, names[i]);
  }
  holdHint(g, kTextX, kHintY, "to change");
}

void powerPage(LGFX_Sprite& g, const View& v) {
  hero(g, Icon::Power, kHeroX, kHeroY, kRed);
  if (v.poweringOff) {
    drawText(g, kTextX, kTitleY, Font::Title, kText, "Switching off");
    paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "Let go of the button", 2);
    return;
  }
  drawText(g, kTextX, kTitleY, Font::Title, kText, "Switch off");
  paragraph(g, kTextX, kInfoY, kTextW, Font::Body, kMuted, "Messages are not received while it is off", 2);
  drawText(g, kTextX, kExtraY, Font::Small, kText, "Press RST to start it again");  // no other button can
  char s[48], volts[12];
  formatNumber(volts, sizeof(volts), v.batteryMv / 1000.0f, 2, false);
  snprintf(s, sizeof(s), "Battery %s V%s%.24s", volts, v.version ? ", firmware " : "", v.version ? v.version : "");
  drawTextFit(g, kTextX, kExtraY + 17, kTextW, Font::Small, kMuted, s);
  holdHint(g, kTextX, kHintY, "to switch off");
}

// ---------------------------------------------------------------- over the page

// Lets the page fade into the background from row y0 (nothing left) to row y1.
void fade(LGFX_Sprite& g, int y0, int y1) {
  Pixels p(g, kBg);
  int step = y1 > y0 ? 1 : -1, rows = (y1 - y0) * step;
  for (int i = 0; i < rows; i++)
    for (int x = 0; x < kW; x++) p.put(x, y0 + i * step, 1 - (i + 0.5f) / rows);
}

void banner(LGFX_Sprite& g, const Message& m) {
  const int x = 4, y = 4, w = 312, tx = x + 7 + kAvatarSize + 8, right = x + w - 10;
  int lines = wrapText(Font::Body, m.text, right - tx, nullptr, 0) > 1 ? 2 : 1;
  int h = 27 + lines * textHeight(Font::Body);
  g.fillRect(0, 0, kW, y + h + 2, kBg);
  fade(g, y + h + 2, y + h + 14);
  roundRect(g, x, y, w, h, 10, kAccent);
  roundRect(g, x + 1, y + 1, w - 2, h - 2, 9, kRaised);
  avatar(g, x + 7, y + 7, senderName(m));
  int newW = textWidth(Font::Small, "New");
  drawText(g, right - newW, y + 7, Font::Small, kAccent, "New");
  nameAndChannel(g, tx, y + 3, right - newW - 8 - tx, m);
  paragraph(g, tx, y + 23, right - tx, Font::Body, kText, m.text, lines);
}

void alert(LGFX_Sprite& g, const char* text) {
  const Font f = Font::BodyBold;
  const int x = 4, w = 312, maxW = w - 32;
  int rows = wrapText(f, text, maxW, nullptr, 0);
  if (rows == 0) return;
  if (rows > 2) rows = 2;
  int h = rows * textHeight(f) + 17, y = kBottom - h;
  g.fillRect(0, y - 4, kW, kH - y + 4, kBg);
  fade(g, y - 5, y - 11);
  roundRect(g, x, y, w, h, 10, kAccent);
  roundRect(g, x + 1, y + 1, w - 2, h - 2, 9, kRaised);
  int left = rows == 1 ? (kW - fitWidth(g, f, text, maxW)) / 2 : x + 16;
  paragraph(g, left, y + 7, maxW, f, kText, text, 2);
}

}  // namespace

// ---------------------------------------------------------------- public

int readingParts(void*, const Message& m) {
  ReadingLayout r = readingLayout(m.text);
  return r.total > r.perPart ? (r.total + r.perPart - 1) / r.perPart : 1;
}

void draw(LGFX_Sprite& g, const View& v) {
  if (g.getBuffer() == nullptr) return;
  g.fillScreen(kBg);
  if (v.mode == Mode::Reading) {
    readingPage(g, v);
  } else {
    statusBar(g, v);
    pageDots(g, v.page);
    switch (v.page) {
      case Page::Messages: messagesPage(g, v); break;
      case Page::Nodes: nodesPage(g, v); break;
      case Page::Radio: radioPage(g, v); break;
      case Page::Phone: phonePage(g, v); break;
      case Page::Advert: advertPage(g, v); break;
      case Page::Screen: screenPage(g, v); break;
      case Page::Power: powerPage(g, v); break;
    }
  }
  if (v.banner != nullptr) banner(g, *v.banner);
  if (v.alert[0]) alert(g, v.alert);
}

}  // namespace t190
