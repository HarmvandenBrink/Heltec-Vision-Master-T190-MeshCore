// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
// Draws every page of the T190 colour screen into a 320 x 170 sprite. Only drawing: what is on the screen
// is decided by t190_nav.h, the data comes in a View (t190_model.h). No Arduino, no heap use, nothing is
// remembered between two calls.
//
// It also runs on a computer, for tests and preview pictures.
#pragma once

#include <LovyanGFX.hpp>

#include "t190_model.h"

namespace t190 {

// Draws the whole screen, so the sprite does not have to be cleared first.
// Works with any View, also with empty pointers and broken texts.
void draw(LGFX_Sprite& g, const View& v);

// Number of screenfuls that a message needs in Mode::Reading, at least 1. draw() uses the same line breaks.
// Give it to the navigation with: nav.setPartsFn(t190::readingParts);
int readingParts(void* ctx, const Message& m);

}  // namespace t190
