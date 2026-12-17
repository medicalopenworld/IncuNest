/*
 * Confirmation before switching a therapy off (stage D1, decision A6 of the
 * plan, approved by Alex on 2026-12-14). Since 2026-12-15 only the
 * phototherapy asks: Alex withdrew it for the temperature for now (one touch,
 * as the current display; no standard asks for it).
 *
 * In the current display one touch switches the temperature control or the
 * phototherapy off (UITask.cpp, TempToggleBtn_cb and PhotoToggleBtn_cb). A
 * stray touch would leave a neonate without heat, so here a two-button dialog
 * asks first: CANCEL keeps the therapy, TURN OFF sends the intent. Humidity
 * off needs none (decision A6). Whether this stays a dialog or becomes a 1 s
 * press is decided by Alex on the bench.
 */
#pragma once

#include "lvgl.h"

#include "disp_command.h"
#include "ui/ui_root.h"

void ConfirmOff_Create(lv_obj_t *screen);

// what: DispIntentKind::PhototherapyOff (TemperatureOff is still taken);
// anything else is ignored.
void ConfirmOff_Show(DispIntentKind what);

void ConfirmOff_Refresh(const UiFrame &frame);

// Closes the question without an answer (as CANCEL). The alarm list calls it
// when it opens, so the question is never left under the list.
void ConfirmOff_Hide(void);
