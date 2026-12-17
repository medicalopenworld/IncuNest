/*
 * Menu of the heading of the main screen (stage D4), as MenuDialog.cpp of the
 * current display: four options in a card, DATE AND TIME, REGISTERED BABIES,
 * SETTINGS and HELP. HELP is drawn greyed out and takes no touch until its
 * stage. The symbol of DATE AND TIME is the clock of the heading, and the
 * menu closes by itself after kMenuIdleMs without a touch (stage D6).
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

constexpr uint32_t kMenuIdleMs = 60000; // MENU_IDLE_TIMEOUT_MS of the current display

void MenuDialog_Create(lv_obj_t *screen);
void MenuDialog_Open(void);
void MenuDialog_Close(void);
bool MenuDialog_IsOpen(void);
void MenuDialog_Refresh(const UiFrame &frame);
