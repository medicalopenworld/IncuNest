/*
 * ACTUATOR SERVICE view of the display (stage D6): hours of use of the
 * heater, the fan, the humidifier and the phototherapy lamp since their last
 * service, as the board counts them (CTRL,SERVICE), with DONE for each. After
 * the service view of ui/MaintenanceDialog.cpp of the current display.
 *
 * It is not an alarm: no buzzer, and it gives way to any alarm. It opens
 * from SETTINGS > MAINTENANCE, and by itself after an unlock when something
 * is due and the SERVICE REMINDER setting is on (LATER: quiet for 24 h, in
 * RAM only).
 *
 * DONE takes two touches (DONE, CONFIRM) and, unlike the current display,
 * "Service recorded" is said only when the board confirms it: a report with
 * the hours of that actuator at zero. Without it the screen says the service
 * was not recorded.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void ServiceDialog_Create(lv_obj_t *screen);
void ServiceDialog_Open(void);
void ServiceDialog_Close(void);
bool ServiceDialog_IsOpen(void);
// The screen has just been unlocked: the reminder may open at the next
// refresh.
void ServiceDialog_NoteUnlocked(void);
void ServiceDialog_Refresh(const UiFrame &frame);
