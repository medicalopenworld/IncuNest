/*
 * User-interface task: owns the panel, LVGL and the touch screen.
 *
 * LVGL is not thread-safe: any call to it from outside the task must be made
 * between LVGL_Lock() and LVGL_Unlock().
 */
#pragma once

#include <cstdint>

struct UiStatus {
  bool panel_ok;
  bool backlight_ok;
  bool touch_ok;
  int bounce_lines;
  // Screen refreshes measured by LVGL (monitor_cb): how many, the last one,
  // the slowest since the start, and running totals so that two reads of
  // /debug/state give the average over the time between them. A bench aid
  // added after the screen was seen to draw slowly (2026-12-14).
  uint32_t refr_count;
  uint32_t refr_last_ms;
  uint32_t refr_last_px;
  uint32_t refr_max_ms;
  uint32_t refr_max_px;
  uint32_t refr_sum_ms;
  uint32_t refr_sum_kpx;
  // Time spent copying drawn pixels to the frame buffer (my_disp_flush), in
  // microseconds, in total: what is left of sum_ms is LVGL's own drawing.
  uint32_t flush_sum_us;
};

// Starts the task: backlight, panel, LVGL, touch and the first screen.
void UI_Start(void);

// true once the panel has taken its bounce buffers (or has failed to).
// WiFi must not start before: it would fragment the internal RAM they need.
bool UI_IsLcdPanelReady(void);

// true once the screen exists and the task is running.
bool UI_IsReady(void);

UiStatus UI_Status(void);

// Counts the loops of the user-interface task. The link task sends it in its
// heartbeat (HMI,HB,<n>): if it stops moving, the interface is frozen even
// though the link is alive.
uint32_t UI_LoopCount(void);

// Bench aids (POST /debug/act on the bench network only, see app_main.cpp).
// A touch at (x, y) held for ms, in place of the controller's reading.
void UI_BenchTouch(uint16_t x, uint16_t y, uint32_t ms);
// Bench: a finger moved in a straight line from (x0, y0) to (x1, y1) in ms.
void UI_BenchDrag(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint32_t ms);
// Stops the interface loop for ms, outside the LVGL lock, as a hung
// interface would: the loop count of HMI,HB stops moving meanwhile.
void UI_BenchFreeze(uint32_t ms);
// Shows or hides a mark in each corner of the panel, flush with its edges:
// what a person looks at to tell whether the picture is in its place.
void UI_BenchMarks(bool on);
// Bench: writes `kb` kB to a file of the filesystem in blocks of 4 kB, one
// every `gap_ms`, renames it into place and removes it (the cost of the
// writes of the trend to the picture of the panel, PRB-97). In the log.
void UI_BenchFsWrite(uint32_t kb, uint32_t gap_ms);

void LVGL_Lock(void);
void LVGL_Unlock(void);
