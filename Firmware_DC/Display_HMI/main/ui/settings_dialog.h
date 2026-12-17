/*
 * Settings card of the display. In stage D5 it holds one row only, MODES >
 * SKIN MODE, the switch that allows regulating by the skin probe; the rest
 * of the settings of the current display come in stage D6.
 *
 * The switch shows what the board reports (CTRL,STATE field skinModeEnabled)
 * and a touch only asks for the change. It is refused without a valid skin
 * probe, as in the current display.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void SettingsDialog_Create(lv_obj_t *screen);
void SettingsDialog_Open(void);
void SettingsDialog_Close(void);
void SettingsDialog_Refresh(const UiFrame &frame);
