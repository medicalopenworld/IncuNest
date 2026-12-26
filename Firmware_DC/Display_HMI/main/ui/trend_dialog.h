/*
 * TREND view of the display (stage D7): air temperature, skin temperature
 * and humidity over the last 4 h (default), 12 h or 24 h, with the set point
 * of each (while that magnitude is under control) and a vertical mark for
 * every alarm that appears or goes. After ui/TelemetryHistory.cpp of the
 * current display, with its model (components/incunest_dc_display_logic,
 * disp_trend_*).
 *
 * One sample every 10 s of clock, 24 h, in PSRAM. The X axis is always the
 * whole window with "now" at the right edge. Without the time it counts from
 * the start of the display ("-h:mm"); once the board gives the time, what was
 * stored is relabelled with its real time.
 *
 * Unlike the current display:
 *  - the trend is emptied whenever the baby in charge changes (decision of
 *    Alex, 2026-12-15): a baby does not see the curves of the one before;
 *  - it is kept in flash (system/trend_persist.h, D7b) only for the baby it
 *    was recorded for: the files go when another baby takes charge, and a
 *    restart restores them only if the same baby is in charge;
 *  - hours without a known time zone are marked "UTC" (as the clock, D6);
 *  - the alarm marks come from the alarm mask of CTRL,STATE.
 *
 * It is a view to look at, not a safety function: it never opens over an
 * alarm or over the link-lost notice, and closes by itself when one appears
 * or when the screen locks. It opens from the TREND button of the alarm
 * list.
 *
 * Every function runs in the user-interface task with the LVGL lock held,
 * except the two of the persistence (same task, outside the lock) and the
 * two of the bench.
 */
#pragma once

#include <stdint.h>

#include "lvgl.h"

#include "system/trend_persist.h"
#include "ui/ui_root.h"

void TrendDialog_Create(lv_obj_t *screen);

// Every pass, open or not: feeds the model with the sample and the alarm
// marks of now, empties it when the baby in charge changes, and keeps the
// view current while it is open.
void TrendDialog_Refresh(const UiFrame &frame);

// Opens the view. Nothing when it may not open (TrendDialog_CanOpen()).
void TrendDialog_Open(void);
void TrendDialog_Close(void);
bool TrendDialog_IsOpen(void);

// No alarm present or latched and a current state of the board, as of the
// last refresh: the TREND button is greyed otherwise.
bool TrendDialog_CanOpen(void);

// ---- Persistence (system/trend_persist.h) ------------------------------------
// User-interface task only, outside the LVGL lock (the storage pass).

// The model, the I/O rule and the owner of the content, as of the last
// refresh.
TrendPersistInput TrendDialog_PersistInput(void);
// The persistence restored the files into the model: the view is redrawn on
// the next refresh, under the lock.
void TrendDialog_NoteRestored(void);

// ---- Bench (any task) -------------------------------------------------------

struct TrendBenchStatus {
  bool model;           // the PSRAM block was reserved
  bool open;
  bool synced;          // the slots are epoch / 10
  int32_t count;        // slots stored (those without data too)
  int32_t events;       // alarm marks stored
  int32_t window;       // 0: 4 h, 1: 12 h, 2: 24 h
  int64_t newest_slot;
  int16_t last[6];      // newest sample, tenths (INT16_MIN: no data)
  uint32_t clears;      // times it was emptied for a change of baby
  uint32_t redraws;
  uint32_t redraw_us;   // preparing the last redraw
  uint32_t redraw_max_us;
};
void TrendDialog_BenchStatus(TrendBenchStatus *out);

// "trendsim <hours>": at the next refresh the model is emptied and filled
// with <hours> (1..24) of made-up curves and a few alarm marks ending now,
// so that the three windows can be looked at without waiting a day. Only on
// the display; real samples go on after it.
bool TrendDialog_BenchFill(unsigned hours);
