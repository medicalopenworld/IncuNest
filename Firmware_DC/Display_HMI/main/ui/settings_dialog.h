/*
 * Settings card of the display (stages D5 and D6): the sections of the
 * current display's settings screen in a column on the left, and the pane of
 * the one chosen on the right.
 *
 *   INFO      versions of the display and of the board, serial number and
 *             connectivity, as the board reports them.
 *   LANGUAGE  the four languages, each in its own name. The language is the
 *             display's own setting (NVS); the link task tells the board.
 *   MODES     SKIN MODE: what the board reports (CTRL,STATE field
 *             skinModeEnabled); a touch only asks for the change, refused
 *             without a valid skin probe.
 *             HUMIDITY CONTROL: the display's own setting; disabled, the
 *             humidity panel is not shown. It cannot be disabled while the
 *             humidity runs.
 *
 *   MAINTENANCE  SERVICE REMINDER, the display's own setting, and the way
 *             into the ACTUATOR SERVICE view (ui/service_dialog). The
 *             cleaning and weighing reminders come with their stage.
 *
 * WIFI, HARDWARE TEST and DARK MODE of the current display are not here yet.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void SettingsDialog_Create(lv_obj_t *screen);
void SettingsDialog_Open(void);
void SettingsDialog_Close(void);
bool SettingsDialog_IsOpen(void);
void SettingsDialog_Refresh(const UiFrame &frame);
