// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
// Text for the T190 colour screen: UTF-8, anti-aliased fonts and colour emoji, drawn into an LGFX_Sprite.
//
// Everything is const data in flash. There is nothing to load and no heap is used, so all fonts are
// always available. Works on any text: broken or cut UTF-8 never reads past the terminating zero.
//
// x, y is always the top left corner. The ink of a text stays inside
// [x, x + textWidth()) by [y, y + textHeight()), so lines can be stacked with textHeight() as pitch.
// The clip rectangle of the sprite is respected. Colours are 0xRRGGBB. Tabs and newlines draw as a space.
// A null pointer counts as an empty text.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <LovyanGFX.hpp>

namespace t190 {

// Small: message previews, ages, pills. Body: reading. Title: headings. Large: short messages.
// Big: numbers (frequency, PIN).
// All have Latin, punctuation, currency and arrows; Greek and Cyrillic in all but Big. Emoji are 15 px in
// Small and 18 px in Body and Title; Large and Big enlarge those of 18 px to 27 and 36 px.
// Use textHeight() and friends, not fixed numbers.
enum class Font : uint8_t { Small, Body, BodyBold, Title, Large, Big };

// Nothing needs loading, so this may be called any number of times, or not at all.
void textBegin();

int textHeight(Font f);     // line height in pixels
int textBaseline(Font f);   // pixels from the top of the line to the baseline
int textCapHeight(Font f);  // height of a capital letter

// The y to pass to drawText() so that capitals and digits are centred in a box (pill, avatar, tile).
int textCenterY(Font f, int boxY, int boxH);

int textWidth(Font f, const char* utf8);

// Returns the x after the text.
int drawText(LGFX_Sprite& g, int x, int y, Font f, uint32_t rgb888, const char* utf8);

// One line in at most maxW pixels, with an ellipsis when it is too long. Draws nothing when not even
// the ellipsis fits. Returns the x after the text.
int drawTextFit(LGFX_Sprite& g, int x, int y, int maxW, Font f, uint32_t rgb888, const char* utf8);

// Part of a text, in bytes.
struct Line {
  uint16_t start, len;
};

// Word wrap. Honours \n, breaks words that are wider than maxW, never splits a character or emoji.
// Fills at most maxLines lines and returns the TOTAL number of lines the text needs (0 for an empty
// text), so a result above maxLines means there is more. lines may be null when maxLines is 0.
// Every line is at most maxW wide, except when a single character is already wider than maxW.
//
// Preview of two lines with an ellipsis when there is more:
//   Line l[2]; int n = wrapText(f, text, w, l, 2);
//   if (n > 0) drawLine(g, x, y, f, color, text, l[0]);
//   if (n > 1) drawTextFit(g, x, y + textHeight(f), w, f, color, text + l[1].start);
int wrapText(Font f, const char* utf8, int maxW, Line* lines, int maxLines);

void drawLine(LGFX_Sprite& g, int x, int y, Font f, uint32_t rgb888, const char* utf8, const Line& l);

// Symbol for a round avatar: the first emoji in the name, else its first letter or digit as a capital.
// Writes a short UTF-8 text to out (empty when the name has neither). Returns true when it is an emoji.
bool avatarSymbol(const char* name, char* out, size_t outSize);

// The emoji at the start of the text, size x size pixels (18 or more). Draws nothing when there is none.
void drawEmoji(LGFX_Sprite& g, int x, int y, int size, const char* utf8);

// Average brightness, 0 .. 255, of the emoji at the start of the text. 255 when there is none.
int emojiBrightness(const char* utf8);

}  // namespace t190
