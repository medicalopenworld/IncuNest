/*
 * Pure decisions of the 24 h trend of the display: which setpoints govern
 * something, which pixel a slot falls on and how an alarm mark is classified.
 * No LVGL.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_policy.h), stage D7.
 */
#pragma once

#include "disp_trend_types.h"

// Which setpoints it makes sense to record, according to the ECHO of the
// board (CTRL,STATE: actuation and controlMode). A setpoint that governs
// nothing is stored as "no data": drawing a setpoint line with the control
// off would suggest a target the device is not pursuing.
struct TrendSetpointValidity {
  bool air;
  bool skin;
  bool hum;
};

// actuation: ActuationMode (0 off, 1 temperature, 2 humidity, 3 both).
// airMode:   true = air control, false = skin control (CONTROL_AIR).
// A value of actuation out of range validates no setpoint.
TrendSetpointValidity trend_setpoint_validity(int actuation, bool airMode);

// Column (0..widthPx-1) of the data area of a chart whose X axis covers
// `totalSlots` slots from `startSlot`. -1 if the slot falls outside the
// window or the parameters are not valid.
int trend_slot_to_px(int64_t slot, int64_t startSlot, int64_t totalSlots,
                     int widthPx);

// Visual class of an alarm mark. An unknown priority is treated as HIGH: when
// in doubt, the most severe mark.
enum TrendMarkKind : int {
  TREND_MARK_HIGH = 0,
  TREND_MARK_MEDIUM = 1,
  TREND_MARK_LOW = 2,
  TREND_MARK_CLEARED = 3,
};
TrendMarkKind trend_mark_kind(uint8_t priority, bool raised);

// Not ported: the dump and I/O policy (TREND_DUMP_*, TREND_CHUNK_*,
// TrendDumpState, trend_dump_*, trend_chunk_due, trend_io_allowed,
// TREND_REJECT_GRACE_MS). It comes with the persistence stage (D7b).
