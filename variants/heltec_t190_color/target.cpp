// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 AND MIT
// Copyright (c) 2026 Harm van den Brink
// Contains parts of MeshCore, Copyright (c) 2025 Scott Powell / rippleradios.com, MIT License (t190/licenses/MeshCore.txt)
#include "target.h"
#include <Arduino.h>

T190ColorBoard board;

void T190ColorBoard::powerOff() {
#ifdef DISPLAY_CLASS
  display.turnOff(true);   // also cuts the power of the panel and keeps the backlight off in deep sleep
#endif
  HeltecT190Board::powerOff();
}

#if defined(P_LORA_SCLK)
  // FSPI is SPI2 on the ESP32-S3. The screen uses SPI3, see T190Display.cpp.
  static SPIClass spi(FSPI);
  RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, spi);
#else
  RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY);
#endif

WRAPPER_CLASS radio_driver(radio, board);

ESP32RTCClock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);

SensorManager sensors;

#ifdef DISPLAY_CLASS
DISPLAY_CLASS display;
// Arguments: pin, long press ms, active low, pull-up, wait for double clicks.
// With the last one on, a click is only reported 280 ms after release.
MomentaryButton user_btn(PIN_USER_BTN, 1000, true, true, true);
// The pull-up keeps this one idle on a board without a second button.
MomentaryButton user_btn2(PIN_USER_BTN2, 1000, true, true, false);
UITask ui_task(&board, &display);
#endif

bool radio_init() {
  fallback_clock.begin();
  rtc_clock.begin(Wire);

#if defined(P_LORA_SCLK)
  return radio.std_init(&spi);
#else
  return radio.std_init();
#endif
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng); // create new random identity
}
