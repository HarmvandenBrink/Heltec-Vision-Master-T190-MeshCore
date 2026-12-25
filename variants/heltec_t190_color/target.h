// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 AND MIT
// Copyright (c) 2026 Harm van den Brink
// Contains parts of MeshCore, Copyright (c) 2025 Scott Powell / rippleradios.com, MIT License (t190/licenses/MeshCore.txt)
#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/radiolib/RadioLibWrappers.h>
#include <HeltecT190Board.h>
#include <helpers/radiolib/CustomSX1262Wrapper.h>
#include <helpers/AutoDiscoverRTCClock.h>
#include <helpers/SensorManager.h>
#ifdef DISPLAY_CLASS
#include "T190Display.h"
#include <helpers/ui/MomentaryButton.h>
#include <UITask.h>
#endif

class T190ColorBoard : public HeltecT190Board {
public:
  // Used by the Power page and by the "poweroff" text command.
  void powerOff() override;
};

extern T190ColorBoard board;
extern WRAPPER_CLASS radio_driver;
extern AutoDiscoverRTCClock rtc_clock;
extern SensorManager sensors;

#ifdef DISPLAY_CLASS
extern DISPLAY_CLASS display;
extern MomentaryButton user_btn;    // BOOT button: click (280 ms late), double click, long press
extern MomentaryButton user_btn2;   // USER button: click (at once), long press
extern UITask ui_task;
#endif

bool radio_init();
mesh::LocalIdentity radio_new_identity();
