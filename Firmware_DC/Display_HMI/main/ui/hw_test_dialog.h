/*
 * HARDWARE TEST (E1.5), opened from Settings -> MAINTENANCE. First the
 * question of the current firmware: the unit must be empty, no patient.
 * Then the steps of the board as they come, the question of the buzzer
 * (heard or not) and the count at the end. Closing the view during a run
 * aborts it; so does the link lost (the board ends it by itself).
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void HwTestDialog_Create(lv_obj_t *screen);
void HwTestDialog_Open(void);
void HwTestDialog_Close(void);
bool HwTestDialog_IsOpen(void);
void HwTestDialog_Refresh(const UiFrame &frame);
