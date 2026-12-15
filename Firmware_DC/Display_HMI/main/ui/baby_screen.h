/*
 * Babies screen of the IncuNest-DC display (stage D4), as the "Registered
 * babies" screen of the current display (Firmware/Display_HMI/src/ui:
 * BabyHistory.cpp, InputKeypad.cpp, SexPicker.cpp), reached from the menu.
 *
 * What it does: the active babies (3 at most) with their therapy minutes, the
 * history of discharged babies 10 a page, a new baby in four steps (name,
 * sex, gestational weeks, admission weight) sent at the end, the discharge of
 * an active baby (outcome, and cause when deceased) and the weight chart of
 * any baby. It never acts on the therapy: no selection of a baby for a
 * therapy, no set point (the wizard, stage D5).
 *
 * After registering a baby while another one is in charge of a running
 * therapy, it selects the one in charge again (PROFILE_SELECT of activeSeq of
 * CTRL,STATE), as the current display does, so that the next therapy is not
 * credited to the newcomer.
 *
 * Differences from the current display, on purpose:
 *   - the air temperature stays in the heading of the card, as in the alarm
 *     list (IEC 60601-2-19 201.12.1.105): the card covers the main screen;
 *   - each answer is the first one after the order (counts of
 *     Communication_ProfileReplies), not a flag shared with other screens;
 *   - time limits survive the wrap of the clock.
 * A HIGH alarm closes it (as the current one).
 *
 * The name of a baby is only in RAM and never logged (decision A8).
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void BabyScreen_Create(lv_obj_t *screen);
void BabyScreen_Open(void);
void BabyScreen_Close(void);
bool BabyScreen_IsOpen(void);
void BabyScreen_Refresh(const UiFrame &frame);
