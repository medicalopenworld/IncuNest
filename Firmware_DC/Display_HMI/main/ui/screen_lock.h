/*
 * Lock screen of the display (stage D3), as the current one (ScreenLock of
 * Firmware/Display_HMI/src/ui/ElementsCreation.cpp): dark, large readings of
 * air, baby and humidity, the set point that rules with the heater power,
 * the status (check, or the alarm button with its count), the phototherapy
 * countdown, and at the bottom the PPG waveform (5 s, 250 points at 50 Hz,
 * sweep with a gap) with PR, SpO2 and PI.
 *
 * It shows; it never acts on the therapy. A touch opens the unlock prompt and
 * holding it unlocks (disp_autolock, owned by ui_root). The alarm band of the
 * alarm layer stays above it (top layer, IEC 60601-1-8 6.3.2), and the air
 * temperature is always shown here (IEC 60601-2-19 201.12.1.105).
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include <cstdint>

#include "disp_autolock.h"
#include "lvgl.h"
#include "ui/ui_root.h"

lv_obj_t *ScreenLock_Create(void);

// Readings, set points, status, vitals (every refresh of ui_root).
void ScreenLock_Refresh(const UiFrame &frame);

// Prompt and its progress bars (every pass of the lock timer of ui_root).
void ScreenLock_ShowPrompt(DispAutolock::Mode mode, uint32_t hold_permille);

// Moves the CTRL,PPG samples queued since the last call into the chart.
// show: the probe is on the baby (otherwise the samples are dropped and the
// chart is cleared once).
void ScreenLock_DrainPpg(bool show);
