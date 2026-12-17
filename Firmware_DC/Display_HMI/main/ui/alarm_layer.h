/*
 * Alarm band of the display, on every screen (stage D1).
 *
 * The board owns the alarm system; the display presents it (P-8 of the plan:
 * no alarm policy on the display). A band on lv_layer_top() shows the head
 * alarm (the highest priority, then the oldest: DispAlarmList), its title as
 * the board sends it (with its priority mark already in front), how many are
 * present, and the button of the head alarm (silence, resume or reset). A
 * touch on the band opens a short list with every alarm and its button.
 *
 * Being on the top layer, the band stays visible on every screen and above
 * any dialog (IEC 60601-1-8 6.3.2). Colour by priority and flashing as
 * Table 2 of 6.3.2.2.1 asks (dispAlarmFlashOn()): HIGH red at 2 Hz, MEDIUM
 * yellow at 0.67 Hz, LOW cyan steady.
 *
 * Audio is paused condition by condition (HMI,ALM_SILENCE, 6.8), never all at
 * once; latched alarms are reset one by one (HMI,ALM_RESET).
 */
#pragma once

#include "ui/ui_root.h"

void AlarmLayer_Create(void);

void AlarmLayer_Refresh(const UiFrame &frame);

// AlarmPriority of the alarm at the head of the list, -1 when there is none
// (the colour of the badge of the alarm button of the main screen).
int AlarmLayer_HighestPriority(void);

// Opens the list (the alarm button of the main screen). With no alarm it says
// so.
void AlarmLayer_OpenList(void);

// Closes the list. The dialogs of the main screen call it when they open:
// the list lives on the top layer and would cover them, so their buttons
// would be out of reach while their transparent overlay took the touches.
void AlarmLayer_CloseList(void);

// The list is open: the screen does not lock over it (stage D3).
bool AlarmLayer_ListOpen(void);
