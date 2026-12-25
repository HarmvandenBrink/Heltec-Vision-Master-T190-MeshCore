// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
// Colour screen of the Heltec Vision Master T190: ST7789, 320 x 170.
//
// Two ways to draw:
// - DisplayDriver, the upstream interface. main.cpp uses it for "Loading...".
// - canvas() + push(): the new screen code draws on the sprite, then sends it.
#pragma once

#include <helpers/ui/DisplayDriver.h>

#ifndef LGFX_USE_V1
  #define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>

class T190Panel : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel_st7789;
  lgfx::Bus_SPI _bus_spi;

public:
  T190Panel();
};

class T190Display : public DisplayDriver {
  T190Panel _lcd;
  LGFX_Sprite _canvas;             // whole screen, RGB565, in PSRAM
  bool _isOn = false;
  bool _powered = false;           // panel has power and is initialised
  bool _lightPending = false;      // backlight goes on after the next push()
  bool _boot = false;              // first frame: draw the start screen
  uint32_t _sleepCmdAt = 0;        // last sleep in / sleep out command
  const lgfx::IFont* _font;
  ColorVal _color;
  int _x = 0, _y = 0;

  void setLight(bool on);
  void powerUp();
  void powerDown();
  void waitSleepCmd();
  void useFont();
  void drawBoot(const char* status);

public:
  T190Display();

  bool begin();                    // false: no screen (then MeshCore runs without one)

  // The whole screen in memory. Draw here, then call push().
  LGFX_Sprite& canvas() { return _canvas; }
  // Send the canvas to the panel, blocks for about 25 ms. Does nothing when the screen is off.
  // The first push after turnOn() also switches the backlight on.
  void push();

  bool isOn() override { return _isOn; }
  using DisplayDriver::turnOn;
  // Wake the panel. It stays dark until the next push(), so old content never shows.
  void turnOn() override;
  // Backlight off, panel asleep but still initialised.
  void turnOff() override;
  // true: also cut the panel's power and keep it off in deep sleep. Call this before
  // powering off the board. turnOn() still works afterwards, it is only slower.
  void turnOff(bool power_down) override;

  void clear() override;
  void startFrame(ColorVal bkg = UIColor::window_bkg) override;
  void setTextSize(int sz) override;
  void setColor(ColorVal c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void printWordWrap(const char* str, int max_width) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  uint16_t getTextWidth(const char* str) override;
  void drawTextCentered(int mid_x, int y, const char* str) override;
  void endFrame() override;
};
