/*
 * Eye protection warning before switching the phototherapy lamp on (stage D1).
 *
 * The ISO 7010 M025 sign ("wear eye protection") with the text of the
 * catalogue, as the current display shows it as the last step before the
 * lamp (create_photo_safety_popup() of ElementsCreation.cpp). The lamp is
 * asked for only from its TURN ON button; CANCEL, or a touch outside the
 * card, closes it and nothing is sent. IEC 60601-2-50 201.7.2.101 (marking
 * about eye protection of the patient).
 */
#pragma once

#include "lvgl.h"

#include "ui/ui_root.h"

void PhotoWarning_Create(lv_obj_t *screen);

// Opens the warning, with - and + for the minutes of the session (*minutes,
// kept by the caller for the next time). TURN ON then submits PhototherapyOn
// with them.
void PhotoWarning_Show(int *minutes);

void PhotoWarning_Refresh(const UiFrame &frame);

// Closes the warning without turning anything on (as CANCEL). The alarm list
// calls it when it opens.
void PhotoWarning_Hide(void);
