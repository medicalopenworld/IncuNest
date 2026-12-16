/*
 * Exit dialog of the display (stage D5), as the current one
 * (Firmware/Display_HMI/src/ui/BabyExitDialog.cpp): when the last therapy
 * goes off after running for a baby, it asks why the baby came out. WITH THE
 * MOTHER counts a kangaroo outing and keeps the baby active; DISCHARGE asks
 * the outcome (and the cause, if the baby did not survive) and archives it.
 *
 * When it is offered is in DispExitWatch (disp_wizard.h). Unlike the current
 * display, it waits for the answer of the board before it says the baby was
 * discharged: there, a line lost on the wire left the baby active on the
 * board and forgotten by the display.
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void BabyExit_Create(lv_obj_t *screen);
bool BabyExit_IsOpen(void);

// The automatic lock came down on the dialog. It is not closed, because the
// offer is made once per switching off; it goes back to its first question,
// so that no single touch after the unlock discharges the baby. An order
// already sent keeps waiting for its answer.
void BabyExit_NoteLocked(void);

// Watches the therapies going off and opens the dialog; then waits for the
// answers of the board (every refresh of ui_root).
void BabyExit_Refresh(const UiFrame &frame);
