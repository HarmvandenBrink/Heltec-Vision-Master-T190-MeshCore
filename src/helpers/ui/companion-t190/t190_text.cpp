// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
#include "t190_text.h"

#include <string.h>

#include "t190_emoji.h"
#include "t190_fonts.h"

namespace t190 {
namespace {

using fontdata::Bitmap;
using fontdata::FontData;

const FontData& data(Font f) {
  int i = (int)f;
  const int n = sizeof(fontdata::kFonts) / sizeof(fontdata::kFonts[0]);
  return fontdata::kFonts[i < n ? i : 0];
}

// ---------------------------------------------------------------- UTF-8

const uint32_t BAD = 0xFFFFFFFF;  // bytes that are not UTF-8
const uint32_t CUT = 0xFFFFFFFE;  // the text ends in the middle of a character

const uint32_t ZWJ = 0x200D, VS_TEXT = 0xFE0E, VS_EMOJI = 0xFE0F, KEYCAP = 0x20E3;

// Reads one character and moves p past it. Needs p < end. Never reads at or after end.
uint32_t decode(const char*& p, const char* end) {
  uint8_t b = (uint8_t)*p++;
  if (b < 0x80) return b;
  int more;
  uint32_t cp;
  uint8_t lo = 0x80, hi = 0xBF;  // allowed range of the second byte (rejects overlong forms and surrogates)
  if (b >= 0xC2 && b <= 0xDF) {
    more = 1;
    cp = b & 0x1F;
  } else if (b >= 0xE0 && b <= 0xEF) {
    more = 2;
    cp = b & 0x0F;
    if (b == 0xE0) lo = 0xA0;
    if (b == 0xED) hi = 0x9F;
  } else if (b >= 0xF0 && b <= 0xF4) {
    more = 3;
    cp = b & 0x07;
    if (b == 0xF0) lo = 0x90;
    if (b == 0xF4) hi = 0x8F;
  } else {
    return BAD;
  }
  while (more-- > 0) {
    if (p >= end) return CUT;
    uint8_t c = (uint8_t)*p;
    if (c < lo || c > hi) return BAD;
    lo = 0x80;
    hi = 0xBF;
    cp = cp << 6 | (c & 0x3F);
    ++p;
  }
  return cp;
}

// The next character without moving, 0 at the end.
uint32_t peek(const char* p, const char* end) { return p < end ? decode(p, end) : 0; }

const char* endOf(const char* s) { return s + strnlen(s, 0xFFFF); }

// ---------------------------------------------------------------- characters

bool in(uint32_t c, uint32_t first, uint32_t last) { return c >= first && c <= last; }

bool isSkinTone(uint32_t c) { return in(c, 0x1F3FB, 0x1F3FF); }
bool isRegional(uint32_t c) { return in(c, 0x1F1E6, 0x1F1FF); }

bool isSpace(uint32_t c) {
  return c == ' ' || c == '\t' || in(c, 0x2000, 0x200A) || c == 0x205F || c == 0x3000;
}
bool isNewline(uint32_t c) { return c == '\n' || c == 0x2028 || c == 0x2029; }

// Control codes, joiners, variation selectors, loose accents, skin tones, tags: draw nothing.
bool isInvisible(uint32_t c) {
  return c < 0x20 || in(c, 0x7F, 0x9F) || c == 0xAD || in(c, 0x300, 0x36F) || in(c, 0x1AB0, 0x1AFF) ||
         in(c, 0x1DC0, 0x1DFF) || in(c, 0x200B, 0x200F) || in(c, 0x202A, 0x202E) || in(c, 0x2060, 0x206F) ||
         in(c, 0x20D0, 0x20FF) || in(c, 0xFE00, 0xFE0F) || in(c, 0xFE20, 0xFE2F) || c == 0xFEFF || isSkinTone(c) ||
         in(c, 0xE0000, 0xE0FFF);
}

// Characters that look like one the fonts have. Also "fancy" letters that people use in names.
uint32_t fold(uint32_t c) {
  if (c < 0xA0) return c;
  if (c == 0xA0 || c == 0x202F) return ' ';  // no-break spaces
  if (c == 0x149) return 'n';
  if (c == 0x2BC || c == 0x201B) return 0x2019;
  if (c == 0x2010 || c == 0x2011) return '-';
  if (c == 0x2012) return 0x2013;
  if (c == 0x2015) return 0x2014;
  if (c == 0x212A) return 'K';
  if (c == 0x212B) return 0xC5;
  if (in(c, 0x2460, 0x2468)) return '1' + (c - 0x2460);        // circled
  if (in(c, 0x24B6, 0x24CF)) return 'A' + (c - 0x24B6);
  if (in(c, 0x24D0, 0x24E9)) return 'a' + (c - 0x24D0);
  if (in(c, 0xFF01, 0xFF5E)) return c - 0xFEE0;                // full width
  if (in(c, 0x1D400, 0x1D6A3)) {                               // mathematical bold, script and so on
    uint32_t i = (c - 0x1D400) % 52;
    return i < 26 ? 'A' + i : 'a' + i - 26;
  }
  if (in(c, 0x1D7CE, 0x1D7FF)) return '0' + (c - 0x1D7CE) % 10;
  if (in(c, 0x1F130, 0x1F149)) return 'A' + (c - 0x1F130);     // squared and circled
  if (in(c, 0x1F150, 0x1F169)) return 'A' + (c - 0x1F150);
  if (in(c, 0x1F170, 0x1F189)) return 'A' + (c - 0x1F170);
  return c;
}

const int ASCII = 95;  // the first 95 glyphs of every font are 0x20 to 0x7E

// Position in the sorted array, -1 when it is not there.
template <typename T>
int search(const T* sorted, int count, uint32_t value) {
  int lo = 0, hi = count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (sorted[mid] == value) return mid;
    if (sorted[mid] < value) lo = mid + 1;
    else hi = mid - 1;
  }
  return -1;
}

int findGlyph(const FontData& f, uint32_t c) {
  if (in(c, 0x20, 0x7E)) return c - 0x20;
  return search(f.codes, f.count, c);
}

int findPicture(uint32_t key) { return search(emojidata::kKeys, emojidata::kCount, key); }

uint32_t compose(uint32_t base, uint32_t mark) {
  for (const auto& c : fontdata::kCompose)
    if (c.base == base && c.mark == mark) return c.out;
  return 0;
}

// A joined emoji that starts with base, of which p is the rest. Moves p past it when found.
int findSequence(uint32_t base, const char*& p, const char* end) {
  const uint32_t* s = emojidata::kSequences;
  for (int i = 0; i < emojidata::kSequenceCount; ++i, s += 1 + s[0]) {
    if (s[1] != base) continue;
    const char* q = p;
    uint32_t n = 2;
    while (n <= s[0] && q < end) {
      uint32_t c = decode(q, end);
      if (c == VS_EMOJI || isSkinTone(c)) continue;
      if (c != s[n]) break;
      ++n;
    }
    if (n > s[0]) {
      p = q;
      return findPicture(emojidata::kKeySequence | i);
    }
  }
  return -1;
}

// ---------------------------------------------------------------- text to drawable items

struct Item {
  enum Kind : uint8_t { Nothing, Space, Newline, Glyph, Letters, Emoji, Unknown } kind;
  int16_t a, b;  // glyph or picture number; Letters has two glyphs
  uint32_t cp;   // the character of a Glyph
};

// Skips what belongs to the emoji before p: selectors, skin tones, gender and other parts we cannot draw.
const char* skipModifiers(const FontData& f, const char* p, const char* end) {
  while (p < end) {
    const char* q = p;
    uint32_t c = decode(q, end);
    if (c == ZWJ) {
      uint32_t part = q < end ? decode(q, end) : 0;
      bool minor = part == 0x2640 || part == 0x2642 || part == 0x27A1;
      if (!minor && (part < 0x2000 || part >= CUT || isRegional(part) || findPicture(part) >= 0 ||
                     findGlyph(f, part) >= 0))
        return p;
    } else if (c != VS_TEXT && c != VS_EMOJI && c != KEYCAP && !isSkinTone(c) && !in(c, 0xE0020, 0xE007F)) {
      return p;
    }
    p = q;
  }
  return p;
}

// Reads what is drawn as one thing: a letter, or an emoji with everything that belongs to it.
// Returns the start of the next item. Needs p < end, always moves at least one byte.
const char* next(const FontData& f, const char* p, const char* end, Item& it) {
  it.kind = Item::Nothing;
  it.a = it.b = 0;
  uint32_t c = it.cp = decode(p, end);
  if (in(c, 0x21, 0x7E) && (p >= end || (uint8_t)*p < 0x80)) {  // plain text, the usual case
    it.kind = Item::Glyph;
    it.a = c - 0x20;
    return p;
  }
  if (c == CUT) return p;
  if (c == BAD) {  // one box for a run of broken bytes
    const char* q = p;
    while (q < end && decode(q, end) == BAD) p = q;
    it.kind = Item::Unknown;
    return p;
  }
  if (isNewline(c)) {
    it.kind = Item::Newline;
    return p;
  }
  if (isSpace(c)) {
    it.kind = Item::Space;
    return p;
  }
  if (isInvisible(c)) return p;

  if (isRegional(c)) {
    const char* q = p;
    uint32_t second = q < end ? decode(q, end) : 0;
    it.a = 'A' - 0x20 + (c - 0x1F1E6);
    it.kind = Item::Glyph;
    it.cp = 'A' + (c - 0x1F1E6);
    if (!isRegional(second)) return p;
    it.b = 'A' - 0x20 + (second - 0x1F1E6);
    it.kind = Item::Letters;  // a flag we do not have: show its country code
    int pic = findPicture(emojidata::kKeyFlag | it.cp << 8 | ('A' + (second - 0x1F1E6)));
    if (pic >= 0) {
      it.kind = Item::Emoji;
      it.a = pic;
    }
    return q;
  }

  uint32_t after = peek(p, end);
  if (in(c, '0', '9') || c == '#' || c == '*') {
    const char* q = p;
    uint32_t k = q < end ? decode(q, end) : 0;
    if (k == VS_EMOJI && q < end) k = decode(q, end);
    int pic = k == KEYCAP ? findPicture(emojidata::kKeyKeycap | c) : -1;
    if (pic >= 0) {
      it.kind = Item::Emoji;
      it.a = pic;
      return q;
    }
  }

  uint32_t folded = fold(c);
  int glyph = findGlyph(f, folded);
  int pic = findPicture(c);
  if (pic >= 0 && (glyph < 0 || after == VS_EMOJI)) {  // arrows and the like are text unless marked as emoji
    int joined = findSequence(c, p, end);
    it.kind = Item::Emoji;
    it.a = joined >= 0 ? joined : pic;
    return skipModifiers(f, p, end);
  }
  if (glyph < 0) {
    it.kind = Item::Unknown;
    return skipModifiers(f, p, end);
  }
  if (in(after, 0x300, 0x36F)) {  // accent sent as a separate character
    uint32_t whole = compose(folded, after);
    int g = whole ? findGlyph(f, whole) : -1;
    if (g >= 0) {
      glyph = g;
      folded = whole;
      decode(p, end);
    }
  }
  it.kind = Item::Glyph;
  it.a = glyph;
  it.cp = folded;
  return p;
}

// ---------------------------------------------------------------- pixels

const uint16_t kAlpha[16] = {0, 17, 34, 51, 68, 85, 102, 119, 137, 154, 171, 188, 205, 222, 239, 256};

uint16_t mix565(uint16_t bg, uint16_t fg, uint32_t a) {
  uint32_t b = 256 - a;
  uint32_t r = ((bg >> 11) * b + (fg >> 11) * a + 128) >> 8;
  uint32_t g = ((bg >> 5 & 63) * b + (fg >> 5 & 63) * a + 128) >> 8;
  uint32_t l = ((bg & 31) * b + (fg & 31) * a + 128) >> 8;
  return r << 11 | g << 5 | l;
}

// Goes through the pixels of an emoji: 4-bit alpha values, then a colour for every pixel that is not empty.
struct Picture {
  const uint8_t *bits, *rgb;
  int n = 0;
  uint16_t color = 0;

  Picture(const uint8_t* data, int size) : bits(data), rgb(data + (size * size + 1) / 2) {}

  // Alpha 0 .. 15 of the next pixel. Its colour is only set when that is above 0.
  uint8_t next() {
    uint8_t a = n & 1 ? bits[n >> 1] & 15 : bits[n >> 1] >> 4;
    ++n;
    if (a) {
      color = rgb[0] | rgb[1] << 8;
      rgb += 2;
    }
    return a;
  }
};

class Canvas {
 public:
  Canvas(LGFX_Sprite& sprite, int x, int baseline, uint32_t rgb)
      : g(sprite), x0(x), y0(baseline), color((rgb >> 8 & 0xF800) | (rgb >> 5 & 0x07E0) | (rgb >> 3 & 0x001F)) {
    int32_t cx, cy, cw, ch;
    g.getClipRect(&cx, &cy, &cw, &ch);
    left = cx > 0 ? cx : 0;
    top = cy > 0 ? cy : 0;
    right = cx + cw < g.width() ? cx + cw : g.width();
    bottom = cy + ch < g.height() ? cy + ch : g.height();
    if (!g.getBuffer()) right = left;  // no sprite memory: draw nothing
    // A normal 16-bit sprite is written directly, anything else goes through the library.
    if (g.getColorDepth() == lgfx::rgb565_2Byte && g.getRotation() == 0) buf = (uint16_t*)g.getBuffer();
    stride = g.width();
  }

  // 4-bit coverage in the text colour. x and y are relative to the start of the text and the baseline.
  void coverage(int x, int y, int w, int h, const uint8_t* bits) {
    x += x0;
    y += y0;
    int c0 = x < left ? left - x : 0, c1 = x + w > right ? right - x : w;
    int r0 = y < top ? top - y : 0, r1 = y + h > bottom ? bottom - y : h;
    for (int r = r0; r < r1; ++r) {
      int n = r * w + c0;
      for (int c = c0; c < c1; ++c, ++n) {
        uint8_t a = n & 1 ? bits[n >> 1] & 15 : bits[n >> 1] >> 4;
        if (a) blend(x + c, y + r, color, a);
      }
    }
  }

  void picture(int x, int y, int size, const uint8_t* bits) {
    x += x0;
    y += y0;
    if (x >= right || y >= bottom || x + size <= left || y + size <= top) return;
    Picture p(bits, size);
    for (int n = 0; n < size * size; ++n)
      if (uint8_t a = p.next()) fill(x + n % size, y + n / size, 1, 1, p.color, a);
  }

  // The 18 px picture enlarged to size x size, with smooth steps between its pixels.
  void enlarged(int x, int y, int size, const uint8_t* bits) {
    const int S = 18;
    x += x0;
    y += y0;
    if (x >= right || y >= bottom || x + size <= left || y + size <= top) return;
    uint8_t alpha[S * S];
    uint16_t colors[S * S];
    Picture p(bits, S);
    for (int n = 0; n < S * S; ++n) {
      alpha[n] = p.next();
      colors[n] = alpha[n] ? p.color : 0;
    }
    // Position in the small picture of pixel i, in 1/256 pixel.
    auto place = [&](int i) {
      int at = (2 * i + 1) * S * 128 / size - 128;
      return at < 0 ? 0 : at > (S - 1) * 256 ? (S - 1) * 256 : at;
    };
    for (int r = y < top ? top - y : 0; r < size && y + r < bottom; ++r) {
      int sy = place(r), fy = sy & 255, row = sy >> 8;
      for (int c = x < left ? left - x : 0; c < size && x + c < right; ++c) {
        int sx = place(c), fx = sx & 255, col = sx >> 8;
        uint32_t a = 0, red = 0, green = 0, blue = 0;
        for (int k = 0; k < 4; ++k) {
          uint32_t weight = (k & 1 ? fx : 256 - fx) * (k & 2 ? fy : 256 - fy);
          if (!weight) continue;  // also at the last row and column, which have no neighbour
          int n = (row + (k >> 1)) * S + col + (k & 1);
          weight = weight / 16 * alpha[n];
          a += weight;
          red += weight / 16 * (colors[n] >> 11);
          green += weight / 16 * (colors[n] >> 5 & 63);
          blue += weight / 16 * (colors[n] & 31);
        }
        uint32_t share = a / 16, level = (a + 2048) >> 12;  // level is 0 .. 15 again
        if (!level) continue;
        blend(x + c, y + r, (red + share / 2) / share << 11 | (green + share / 2) / share << 5 | (blue + share / 2) / share,
              level > 15 ? 15 : level);
      }
    }
  }

  void frame(int x, int y, int w, int h, int line) {
    x += x0;
    y += y0;
    const uint8_t a = 9;
    fill(x, y, w, line, color, a);
    fill(x, y + h - line, w, line, color, a);
    fill(x, y + line, line, h - 2 * line, color, a);
    fill(x + w - line, y + line, line, h - 2 * line, color, a);
  }

 private:
  LGFX_Sprite& g;
  int x0, y0, left, top, right, bottom, stride;
  uint16_t* buf = nullptr;
  uint16_t color;

  void fill(int x, int y, int w, int h, uint16_t c, uint8_t a) {
    for (int py = y < top ? top : y; py < y + h && py < bottom; ++py)
      for (int px = x < left ? left : x; px < x + w && px < right; ++px) blend(px, py, c, a);
  }

  // x and y are inside the sprite here. Sprite pixels have the high byte first.
  void blend(int x, int y, uint16_t c, uint8_t a) {
    if (buf) {
      uint16_t* d = buf + y * stride + x;
      *d = __builtin_bswap16(a == 15 ? c : mix565(__builtin_bswap16(*d), c, kAlpha[a]));
    } else {
      auto o = g.readPixelRGB(x, y);
      uint16_t m = mix565((o.R8() >> 3) << 11 | (o.G8() >> 2) << 5 | o.B8() >> 3, c, kAlpha[a]);
      uint32_t r5 = m >> 11, g6 = m >> 5 & 63, b5 = m & 31;
      g.drawPixel(x, y, (uint32_t)((r5 << 3 | r5 >> 2) << 16 | (g6 << 2 | g6 >> 4) << 8 | (b5 << 3 | b5 >> 2)));
    }
  }
};

// ---------------------------------------------------------------- layout of one line

// Places items one after the other. With a canvas it also draws them, so measuring and drawing always agree.
struct Pen {
  const FontData* f;
  int32_t pos;   // 1/64 px
  int inkRight;  // right edge of what was drawn
  int prev;      // previous ASCII glyph, for kerning

  explicit Pen(const FontData& font) : f(&font), pos(0), inkRight(0), prev(-1) {}

  int width() const {
    int w = (pos + 63) >> 6;
    return w > inkRight ? w : inkRight;
  }

  void glyph(int i, Canvas* c) {
    int ascii = i < ASCII ? i : -1;
    if (prev >= 0 && ascii >= 0) pos += f->kern[prev * ASCII + ascii] * f->em / 4;
    prev = ascii;
    int step = 64 / f->phases, at = pos + step / 2;
    if (at < 0) at = 0;
    int x = at >> 6;
    const Bitmap& b = f->bitmaps[i * f->phases + (at & 63) / step];
    if (b.w) {
      if (x + b.left < 0) {  // a letter like j starts left of its position: keep it inside the text
        pos -= (x + b.left) * 64;
        x = -b.left;
      }
      if (c) c->coverage(x + b.left, -b.top, b.w, b.h, f->bits + b.offset);
      if (x + b.left + b.w > inkRight) inkRight = x + b.left + b.w;
    }
    pos += f->advance[i];
  }

  // Something of w pixels with one free pixel on both sides. Returns its x.
  int block(int w) {
    int x = ((pos + 32) >> 6) + 1;
    pos = (x + w + 1) * 64;
    prev = -1;
    return x;
  }

  void add(const Item& it, Canvas* c) {
    switch (it.kind) {
      case Item::Nothing:
        break;
      case Item::Space:
      case Item::Newline:
        glyph(0, c);
        break;
      case Item::Letters:
        glyph(it.a, c);
        glyph(it.b, c);
        break;
      case Item::Glyph:
        glyph(it.a, c);
        break;
      case Item::Emoji: {
        int size = f->emojiSize, x = block(size), y = -f->emojiAscent;
        if (!c) break;
        const uint8_t* large = emojidata::kData18 + emojidata::kOffsets18[it.a];
        if (size == 15) c->picture(x, y, size, emojidata::kData15 + emojidata::kOffsets15[it.a]);
        else if (size == 18) c->picture(x, y, size, large);
        else c->enlarged(x, y, size, large);
        break;
      }
      case Item::Unknown: {
        int w = f->em / 2, x = block(w);
        if (c) c->frame(x, -f->capHeight, w, f->capHeight, f->em > 24 ? 2 : 1);
        break;
      }
    }
  }
};

int drawRange(LGFX_Sprite& g, int x, int y, const FontData& f, uint32_t rgb, const char* p, const char* end) {
  Canvas canvas(g, x, y + f.baseline, rgb);
  Pen pen(f);
  Item it;
  while (p < end) {
    p = next(f, p, end, it);
    pen.add(it, &canvas);
  }
  return x + pen.width();
}

bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

const char* trimEnd(const char* s, const char* end) {
  while (end > s && isBlank(end[-1])) --end;
  return end;
}

// ---------------------------------------------------------------- avatar letters

bool isLetterOrDigit(uint32_t c) {
  return in(c, '0', '9') || in(c, 'A', 'Z') || in(c, 'a', 'z') || (in(c, 0xC0, 0x17F) && c != 0xD7 && c != 0xF7) ||
         in(c, 0x218, 0x21B) || c == 0x386 || in(c, 0x388, 0x3CE) || in(c, 0x400, 0x45F) || in(c, 0x490, 0x491) ||
         in(c, 0x1E80, 0x1E85) || in(c, 0x1EF2, 0x1EF3);
}

uint32_t capital(uint32_t c) {
  if (in(c, 'a', 'z') || (in(c, 0xE0, 0xFE) && c != 0xF7)) return c - 32;
  if (c == 0xFF) return 0x178;
  if (c == 0x131) return 'I';
  if (c == 0x17F) return 'S';
  if (in(c, 0x139, 0x148) || in(c, 0x179, 0x17E)) return c & 1 ? c : c - 1;
  if ((in(c, 0x100, 0x137) && c != 0x130) || in(c, 0x14A, 0x177) || in(c, 0x218, 0x21B) || in(c, 0x490, 0x491) ||
      in(c, 0x1E80, 0x1E85) || in(c, 0x1EF2, 0x1EF3))
    return c & ~1u;
  if (c == 0x3AC) return 0x386;
  if (in(c, 0x3AD, 0x3AF)) return c - 37;
  if (c == 0x3C2) return 0x3A3;
  if (in(c, 0x3B1, 0x3CB)) return c - 32;
  if (c == 0x3CC) return 0x38C;
  if (in(c, 0x3CD, 0x3CE)) return c - 63;
  if (in(c, 0x430, 0x44F)) return c - 32;
  if (in(c, 0x450, 0x45F)) return c - 80;
  return c;
}

// The 18 px picture of the emoji at the start of the text, or null.
const uint8_t* firstEmoji(const char* s) {
  if (!s || !*s) return nullptr;
  Item it;
  next(data(Font::Body), s, endOf(s), it);
  return it.kind == Item::Emoji ? emojidata::kData18 + emojidata::kOffsets18[it.a] : nullptr;
}

}  // namespace

// ---------------------------------------------------------------- public

void textBegin() {}

int textHeight(Font f) { return data(f).height; }
int textBaseline(Font f) { return data(f).baseline; }
int textCapHeight(Font f) { return data(f).capHeight; }

int textCenterY(Font f, int boxY, int boxH) {
  const FontData& d = data(f);
  return boxY + (boxH - d.capHeight) / 2 - (d.baseline - d.capHeight);
}

int textWidth(Font f, const char* utf8) {
  if (!utf8) return 0;
  const FontData& d = data(f);
  const char* end = endOf(utf8);
  Pen pen(d);
  Item it;
  while (utf8 < end) {
    utf8 = next(d, utf8, end, it);
    pen.add(it, nullptr);
  }
  return pen.width();
}

int drawText(LGFX_Sprite& g, int x, int y, Font f, uint32_t rgb888, const char* utf8) {
  return utf8 ? drawRange(g, x, y, data(f), rgb888, utf8, endOf(utf8)) : x;
}

int drawTextFit(LGFX_Sprite& g, int x, int y, int maxW, Font f, uint32_t rgb888, const char* utf8) {
  if (!utf8) return x;
  const FontData& d = data(f);
  Item dots;
  dots.kind = Item::Glyph;
  dots.a = findGlyph(d, 0x2026);

  const char *end = trimEnd(utf8, endOf(utf8)), *p = utf8;
  const char* cut = nullptr;  // where the ellipsis can go
  Pen pen(d), withDots(d);
  withDots.add(dots, nullptr);
  if (withDots.width() <= maxW) cut = utf8;
  Item it;
  while (p < end) {
    p = next(d, p, end, it);
    pen.add(it, nullptr);
    if (pen.width() > maxW) break;
    if (it.kind == Item::Space || it.kind == Item::Newline) continue;
    withDots = pen;
    withDots.add(dots, nullptr);
    if (withDots.width() <= maxW) cut = p;
  }
  if (pen.width() <= maxW) return drawRange(g, x, y, d, rgb888, utf8, end);
  if (!cut) return x;

  Canvas canvas(g, x, y + d.baseline, rgb888);
  Pen out(d);
  for (p = utf8; p < cut;) {
    p = next(d, p, cut, it);
    out.add(it, &canvas);
  }
  out.add(dots, &canvas);
  return x + out.width();
}

int wrapText(Font f, const char* utf8, int maxW, Line* lines, int maxLines) {
  if (!utf8) return 0;
  const FontData& d = data(f);
  const char* end = trimEnd(utf8, endOf(utf8));
  const char* p = utf8;
  while (p < end && isBlank(*p)) ++p;

  int total = 0;
  auto emit = [&](const char* from, const char* to) {
    if (lines && total < maxLines) {
      lines[total].start = (uint16_t)(from - utf8);
      lines[total].len = (uint16_t)(to - from);
    }
    ++total;
  };

  Item it;
  while (p < end) {
    // One line. Spaces at its start are dropped, they are where the previous line broke.
    const char* start = p;
    while (p < end) {
      const char* q = next(d, p, end, it);
      if (it.kind != Item::Space) break;
      p = start = q;
    }
    Pen pen(d);
    const char* content = start;     // end of the last thing that is not a space
    const char* breakAt = nullptr;   // last place where the line may end ...
    const char* breakNext = nullptr; // ... and where the next line then starts
    uint32_t before = 0;             // previous character
    bool some = false;               // the line has something visible
    bool open = true;
    while (open) {
      if (p >= end) {
        if (some) emit(start, content);
        break;
      }
      const char* q = next(d, p, end, it);
      switch (it.kind) {
        case Item::Newline:
          emit(start, content);
          p = q;
          open = false;
          break;
        case Item::Space:
          breakAt = content;
          breakNext = q;
          pen.add(it, nullptr);
          before = 0;
          p = q;
          break;
        default: {
          bool emoji = it.kind == Item::Emoji, visible = it.kind != Item::Nothing;
          if (emoji && content == p && some) breakAt = breakNext = p;  // may break before an emoji
          pen.add(it, nullptr);
          if (visible && some && pen.width() > maxW) {
            emit(start, breakAt ? breakAt : content);
            p = breakAt ? breakNext : content;
            open = false;
            break;
          }
          // A word may break after an emoji, and after - or / between letters.
          bool joint = (it.cp == '-' || it.cp == '/') && it.kind == Item::Glyph && before && isLetterOrDigit(before) &&
                       isLetterOrDigit(peek(q, end)) && !in(peek(q, end), '0', '9');
          if (emoji || joint) breakAt = breakNext = q;
          if (visible) before = it.kind == Item::Glyph ? it.cp : 0;
          if (visible || content == p) content = q;  // does not count a space before something invisible
          some |= visible;
          p = q;
        }
      }
    }
  }
  return total;
}

void drawLine(LGFX_Sprite& g, int x, int y, Font f, uint32_t rgb888, const char* utf8, const Line& l) {
  if (!utf8) return;
  size_t size = strnlen(utf8, 0xFFFF);
  if (l.start >= size) return;
  size_t len = l.len < size - l.start ? l.len : size - l.start;
  drawRange(g, x, y, data(f), rgb888, utf8 + l.start, utf8 + l.start + len);
}

bool avatarSymbol(const char* name, char* out, size_t outSize) {
  if (!out || !outSize) return false;
  out[0] = 0;
  if (!name) return false;
  const FontData& d = data(Font::Title);
  const char* end = endOf(name);
  uint32_t letter = 0;
  Item it;
  for (const char* p = name; p < end;) {
    const char* q = next(d, p, end, it);
    if (it.kind == Item::Emoji && (size_t)(q - p) < outSize) {
      memcpy(out, p, q - p);
      out[q - p] = 0;
      return true;
    }
    if (it.kind == Item::Glyph && !letter && isLetterOrDigit(it.cp)) letter = capital(it.cp);
    p = q;
  }
  char u[4] = {0, 0, 0, 0};
  if (letter < 0x80) {
    u[0] = (char)letter;
  } else if (letter < 0x800) {
    u[0] = (char)(0xC0 | letter >> 6);
    u[1] = (char)(0x80 | (letter & 0x3F));
  } else {
    u[0] = (char)(0xE0 | letter >> 12);
    u[1] = (char)(0x80 | (letter >> 6 & 0x3F));
    u[2] = (char)(0x80 | (letter & 0x3F));
  }
  if (strlen(u) < outSize) strcpy(out, u);
  return false;
}

void drawEmoji(LGFX_Sprite& g, int x, int y, int size, const char* utf8) {
  if (const uint8_t* bits = firstEmoji(utf8)) Canvas(g, x, y, 0).enlarged(0, 0, size, bits);
}

int emojiBrightness(const char* utf8) {
  const uint8_t* bits = firstEmoji(utf8);
  if (!bits) return 255;
  Picture p(bits, 18);
  uint32_t sum = 0, weight = 0;
  for (int n = 0; n < 18 * 18; ++n) {
    uint32_t a = p.next();
    if (!a) continue;
    uint32_t r = (p.color >> 11) * 255 / 31, g = (p.color >> 5 & 63) * 255 / 63, b = (p.color & 31) * 255 / 31;
    sum += a * (r * 54 + g * 183 + b * 19) / 256;
    weight += a;
  }
  return weight ? sum / weight : 255;
}

}  // namespace t190
