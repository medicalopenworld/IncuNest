/*
 * ADJUST TIME dialog of the display (stage D6): the operator types the date
 * and the time, DD/MM/YY HH:MM, and the board takes them (HMI,SET_TIME).
 * Layout, digits and checks of the current display (ui/TimeDialog.cpp).
 *
 * The board owns the time; this dialog only asks. Unlike the current
 * display the wait for the answer ends: APPLY stays blocked while it waits,
 * and after DispTimeRequest::kTimeoutMs the screen says the board did not
 * answer. The answer is told also when the dialog was closed meanwhile.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void TimeDialog_Create(lv_obj_t *screen);
void TimeDialog_Open(void);
void TimeDialog_Close(void);
bool TimeDialog_IsOpen(void);
void TimeDialog_Refresh(const UiFrame &frame);
