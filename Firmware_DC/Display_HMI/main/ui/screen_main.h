/*
 * Main therapy screen of the display (stage D1).
 *
 * Same layout and colours as the main screen of the current display
 * (Firmware/Display_HMI/src/ui/ElementsCreation.cpp, ui_ScreenMain_screen_init):
 * temperature on the left (air and skin panels, set point with its arrows),
 * phototherapy and humidity on the right, a toggle button in the header of
 * each control.
 *
 * What it shows comes only from the board (UiFrame): measurements of
 * CTRL,TEL, set points, mode and actuation of CTRL,STATE, heater power of
 * CTRL,DUTY and the minutes of phototherapy left, counted by the board. What
 * the operator touches becomes an intent (UiRoot_Submit); nothing here
 * changes the therapy by itself.
 *
 * Differences with the current display, on purpose:
 *   - the air temperature is shown always, with the control on or off and
 *     with any alarm (IEC 60601-2-19 201.12.1.105); the current display hides
 *     the temperatures with a fan or heater alarm;
 *   - the set point arrows stop at 37.0 degrees C (decision A5);
 *   - switching phototherapy off asks for confirmation (decision A6,
 *     confirm_off); temperature and humidity off do not (temperature: Alex,
 *     2026-12-15, as the current display);
 *   - the countdown of the phototherapy is the board's, not the display's.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

// Creates the screen (not loaded) and returns it.
lv_obj_t *ScreenMain_Create(void);

void ScreenMain_Refresh(const UiFrame &frame);

// The air set point the main screen would switch the temperature on with, in
// tenths of a degree C: the last one used in air mode.
int ScreenMain_AirProposal(void);
