/*
 * User-interface task: owns the panel, LVGL and the touch screen.
 *
 * LVGL is not thread-safe: any call to it from outside the task must be made
 * between LVGL_Lock() and LVGL_Unlock().
 */
#pragma once

struct UiStatus {
  bool panel_ok;
  bool backlight_ok;
  bool touch_ok;
  int bounce_lines;
};

// Starts the task: backlight, panel, LVGL, touch and the first screen.
void UI_Start(void);

// true once the panel has taken its bounce buffers (or has failed to).
// WiFi must not start before: it would fragment the internal RAM they need.
bool UI_IsLcdPanelReady(void);

// true once the screen exists and the task is running.
bool UI_IsReady(void);

UiStatus UI_Status(void);

void LVGL_Lock(void);
void LVGL_Unlock(void);
