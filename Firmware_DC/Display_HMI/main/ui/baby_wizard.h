/*
 * The baby wizard of the display (stage D5), as the current one
 * (Firmware/Display_HMI/src/ui/BabyWizard.cpp): TURN ON of a therapy asks
 * first which baby it is for (one of the active babies, a new one, or nobody
 * with SKIP); for the temperature it then asks the weight and shows the air
 * temperature the board proposes for that baby, which APPLY takes.
 *
 * The steps, what is sent and what is waited for are in disp_wizard (pure
 * logic, tested on a PC). This file draws the step and switches the therapy
 * on when the wizard is done. Differences from the current display:
 * Firmware_DC/docs/diferencias_ard_dc.md.
 *
 * The wizard never switches anything on by itself: only APPLY and SKIP do,
 * and the X, CANCEL or a HIGH alarm close it with nothing started.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "disp_wizard.h"
#include "lvgl.h"

#include "ui/ui_root.h"

void BabyWizard_Create(lv_obj_t *screen);

// What the TURN ON of the main screen would switch on.
struct BabyWizardStart {
  DispWizTarget target;
  int air_tenths;     // air set point in manual (the last one used)
  int humidity_pct;   // humidity set point
  int *photo_minutes; // minutes of the session, kept by the main screen
};

// TURN ON of a therapy that is off, with a current state of the board. Opens
// the wizard, or starts at once when it has nothing to ask: a baby already in
// charge (humidity and phototherapy), or a HIGH alarm on screen.
void BabyWizard_TurnOn(const BabyWizardStart &start);

// Closes the wizard with nothing started (as its X).
void BabyWizard_Close(void);
bool BabyWizard_IsOpen(void);
// DispWizard::Step as a number (0: closed), for the bench.
int BabyWizard_Step(void);

void BabyWizard_Refresh(const UiFrame &frame);
