/*
 * Menu of the heading of the main screen (stage D4), as MenuDialog.cpp of the
 * current display: four options in a card, DATE AND TIME, REGISTERED BABIES,
 * SETTINGS and HELP. In this stage only REGISTERED BABIES works; the other
 * three are drawn greyed out and take no touch (they come with D6 and later),
 * so that the nurse already finds the menu where it will stay.
 */
#pragma once

#include "lvgl.h"

void MenuDialog_Create(lv_obj_t *screen);
void MenuDialog_Open(void);
void MenuDialog_Close(void);
bool MenuDialog_IsOpen(void);
