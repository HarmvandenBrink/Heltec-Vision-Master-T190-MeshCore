// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 Harm van den Brink
#include "T190Display.h"
#include <Arduino.h>
#include <driver/rtc_io.h>
#include <soc/soc_memory_layout.h>

#ifndef DISPLAY_ROTATION
  #define DISPLAY_ROTATION 1
#endif

static const int SCREEN_W = 320;
static const int SCREEN_H = 170;
static const uint32_t SLEEP_CMD_GAP_MS = 120;   // ST7789: time between sleep in and sleep out

static constexpr ColorVal rgb(uint32_t c) {     // 0xRRGGBB to RGB565
  return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}

// Color scheme
ColorVal UIColor::window_bkg = rgb(0x0A0E14);
ColorVal UIColor::title_bkg = rgb(0x151C26);
ColorVal UIColor::title_txt = rgb(0xF2F6FA);
ColorVal UIColor::primary_txt = rgb(0xF2F6FA);
ColorVal UIColor::secondary_txt = rgb(0x8FA3B8);
ColorVal UIColor::warning_txt = rgb(0xFFB054);
ColorVal UIColor::popup_bkg = rgb(0x243140);
ColorVal UIColor::popup_txt = rgb(0xF2F6FA);
ColorVal UIColor::corp_blue = rgb(0x3EA6FF);

T190Panel::T190Panel() {
  auto b = _bus_spi.config();
  // LoRa has SPI2 (FSPI in Arduino). LovyanGFX restarts Arduino's SPI object when it gets
  // SPI2, so the panel must stay on SPI3.
  b.spi_host = SPI3_HOST;
  b.spi_mode = 0;
  b.freq_write = 40000000;
  b.freq_read = 16000000;
  b.spi_3wire = true;
  b.use_lock = true;
  b.dma_channel = SPI_DMA_CH_AUTO;
  b.pin_sclk = PIN_TFT_SCL;
  b.pin_mosi = PIN_TFT_SDA;
  b.pin_miso = -1;
  b.pin_dc = PIN_TFT_DC;
  _bus_spi.config(b);
  _panel_st7789.setBus(&_bus_spi);

  auto p = _panel_st7789.config();
  p.pin_cs = PIN_TFT_CS;
  p.pin_rst = PIN_TFT_RST;
  p.pin_busy = -1;
  p.panel_width = SCREEN_H;        // the controller has 240 columns, the glass 170
  p.panel_height = SCREEN_W;
  p.offset_x = 35;
  p.offset_y = 0;
  p.readable = false;
  p.invert = true;
  p.rgb_order = true;
  p.dlen_16bit = false;
  p.bus_shared = false;
  _panel_st7789.config(p);
  setPanel(&_panel_st7789);
}

T190Display::T190Display()
  : DisplayDriver(SCREEN_W, SCREEN_H), _canvas(&_lcd), _font(&fonts::FreeSans9pt7b), _color(0xFFFF) {
}

void T190Display::setLight(bool on) {
  digitalWrite(PIN_TFT_LEDA_CTL, on ? PIN_TFT_LEDA_CTL_ACTIVE : !PIN_TFT_LEDA_CTL_ACTIVE);
}

void T190Display::powerUp() {
  setLight(false);                 // dark until there is a picture
  pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
  digitalWrite(PIN_TFT_VDD_CTL, LOW);
  pinMode(PIN_TFT_VDD_CTL, OUTPUT);
  // powerDown() froze these pins, also across deep sleep
  rtc_gpio_hold_dis((gpio_num_t)PIN_TFT_LEDA_CTL);
  rtc_gpio_hold_dis((gpio_num_t)PIN_TFT_VDD_CTL);
  delay(20);
  _lcd.init();                     // resets the panel, wakes it and fills it with black
  _lcd.setRotation(DISPLAY_ROTATION);
  _sleepCmdAt = millis();
  _powered = true;
}

void T190Display::powerDown() {
  if (!_powered) return;
  digitalWrite(PIN_TFT_RST, LOW);
  digitalWrite(PIN_TFT_VDD_CTL, HIGH);
  // Pins float in deep sleep. Hold them, so power and backlight really stay off.
  rtc_gpio_hold_en((gpio_num_t)PIN_TFT_VDD_CTL);
  rtc_gpio_hold_en((gpio_num_t)PIN_TFT_LEDA_CTL);
  _powered = false;
}

void T190Display::waitSleepCmd() {
  uint32_t since = millis() - _sleepCmdAt;
  if (since < SLEEP_CMD_GAP_MS) delay(SLEEP_CMD_GAP_MS - since);
}

bool T190Display::begin() {
  if (_canvas.getBuffer() != nullptr) {
    turnOn();
    return true;
  }
  // The canvas takes 109 KB. Internal memory is needed for Bluetooth, so PSRAM only.
  _canvas.setColorDepth(16);
  _canvas.setPsram(true);
  // Look where the canvas really is: without PSRAM psramFound() still says yes in this Arduino core, and
  // LovyanGFX then takes internal memory.
  if (_canvas.createSprite(SCREEN_W, SCREEN_H) == nullptr || !esp_ptr_external_ram(_canvas.getBuffer())) {
    _canvas.deleteSprite();
    Serial.println("T190Display: no PSRAM, screen not used");
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    setLight(false);
    return false;
  }
  powerUp();
  _isOn = true;
  _lightPending = true;
  _boot = true;
  return true;
}

void T190Display::turnOn() {
  if (_isOn || _canvas.getBuffer() == nullptr) return;
  if (_powered) {
    waitSleepCmd();
    _lcd.wakeup();
    _sleepCmdAt = millis();
    delay(5);                      // the panel accepts no commands right after sleep out
  } else {
    powerUp();
  }
  _isOn = true;
  _lightPending = true;
}

void T190Display::turnOff() {
  if (!_isOn) return;
  setLight(false);
  waitSleepCmd();
  _lcd.sleep();
  _sleepCmdAt = millis();
  _isOn = false;
  _lightPending = false;
}

void T190Display::turnOff(bool power_down) {
  turnOff();
  if (power_down) powerDown();
}

void T190Display::push() {
  if (!_isOn) return;
  _lcd.startWrite();
  _canvas.pushSprite(&_lcd, 0, 0);
  _lcd.endWrite();                 // waits until the last byte is out
  if (_lightPending) {
    _lightPending = false;
    setLight(true);
  }
}

// ---- DisplayDriver ----

void T190Display::useFont() {
  // The screen code uses the same canvas, so set everything again each time
  _canvas.setFont(_font);
  _canvas.setTextSize(1);
  _canvas.setTextDatum(lgfx::textdatum_t::top_left);
  _canvas.setTextColor(_color);
}

void T190Display::clear() {
  _canvas.fillScreen(UIColor::window_bkg);
}

void T190Display::startFrame(ColorVal bkg) {
  _canvas.fillScreen(bkg);
  setTextSize(1);
  setColor(UIColor::primary_txt);
  setCursor(0, 0);
}

void T190Display::setTextSize(int sz) {
  if (sz <= 1) {
    _font = &fonts::FreeSans9pt7b;
  } else if (sz == 2) {
    _font = &fonts::FreeSansBold12pt7b;
  } else {
    _font = &fonts::FreeSansBold18pt7b;
  }
}

void T190Display::setColor(ColorVal c) {
  _color = c;
}

void T190Display::setCursor(int x, int y) {
  _x = x;
  _y = y;
}

void T190Display::print(const char* str) {
  useFont();
  _x += _canvas.drawString(str, _x, _y);
}

void T190Display::printWordWrap(const char* str, int max_width) {
  useFont();
  const int line_height = _canvas.fontHeight();
  char line[128];
  while (*str && _y < height()) {
    // take what fits on this line, and remember the last space
    int n = 0, space = 0;
    while (str[n] && str[n] != '\n' && n < (int)sizeof(line) - 1) {
      line[n] = str[n];
      line[n + 1] = 0;
      if (_canvas.textWidth(line) > max_width) break;
      if (str[n] == ' ') space = n;
      n++;
    }
    int len = n;
    if (str[n] && str[n] != '\n') {
      if (space > 0) len = space;
      while (len > 1 && ((uint8_t)str[len] & 0xC0) == 0x80) len--;   // do not cut a UTF-8 character
      if (len == 0) len = 1;
    }
    memcpy(line, str, len);
    line[len] = 0;
    _canvas.drawString(line, _x, _y);
    _y += line_height;
    str += len;
    if (*str == ' ' || *str == '\n') str++;
  }
}

void T190Display::fillRect(int x, int y, int w, int h) {
  _canvas.fillRect(x, y, w, h, _color);
}

void T190Display::drawRect(int x, int y, int w, int h) {
  _canvas.drawRect(x, y, w, h, _color);
}

void T190Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  _canvas.drawBitmap(x, y, bits, w, h, _color);
}

uint16_t T190Display::getTextWidth(const char* str) {
  useFont();
  return _canvas.textWidth(str);
}

void T190Display::drawTextCentered(int mid_x, int y, const char* str) {
  if (_boot) {
    drawBoot(str);
  } else {
    DisplayDriver::drawTextCentered(mid_x, y, str);
  }
}

// main.cpp shows one line of text while it starts. Make a start screen of it.
void T190Display::drawBoot(const char* status) {
  _canvas.fillScreen(UIColor::window_bkg);
  _canvas.setTextSize(1);
  _canvas.setTextDatum(lgfx::textdatum_t::middle_center);
  _canvas.setFont(&fonts::FreeSansBold18pt7b);
  _canvas.setTextColor(UIColor::primary_txt);
  _canvas.drawString("MeshCore", width() / 2, 70);
  _canvas.fillRoundRect(width() / 2 - 24, 96, 48, 4, 2, UIColor::corp_blue);
  _canvas.setFont(&fonts::FreeSans9pt7b);
  _canvas.setTextColor(UIColor::secondary_txt);
  _canvas.drawString(status, width() / 2, 122);
  // Then MeshCore formats its part of the flash. Nobody should think that it hangs.
  _canvas.setFont(&fonts::FreeSans9pt7b);
  _canvas.drawString("The first start can take a few minutes", width() / 2, 152);
}

void T190Display::endFrame() {
  push();
  _boot = false;
}
