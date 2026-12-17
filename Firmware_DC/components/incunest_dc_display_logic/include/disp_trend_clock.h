/*
 * Slot clock of the 24 h trend of the display: from esp_timer (it restarts at
 * 0 on every boot) to UTC epoch once the motherBoard has given the time. Pure
 * logic.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_clock.h), stage D7.
 */
#pragma once
//   slot = monoMs / TREND_SLOT_MS + offsetSlots
//
// Without time offsetSlots = 0 (the usual "monotonic" base). With time,
// offsetSlots = epoch/10 - monoSlot, so that slot == epoch/10: the same
// number a file is aligned with after a restart.
//
// The transition loses no data: update() returns how many slots what is
// already stored (TrendStore/TrendEvents) has to be shifted, which thus keeps
// its relative spacing and is only relabelled with its real time.

#include "disp_trend_types.h"

// A difference of one slot or less between the offset in force and the one
// the current time would give is rounding (millis() against esp_timer,
// truncated to 10 s): it is not a time correction and does not move the axis.
constexpr int64_t TREND_CLOCK_HYSTERESIS_SLOTS = 1;

struct TrendClock {
  int64_t offsetSlots;
  bool synced;
};

void trend_clock_init(TrendClock *c);

// Slot that corresponds to `monoMs` (ms since boot) with the offset in force.
// It does not modify the clock.
int64_t trend_clock_slot(const TrendClock *c, int64_t monoMs);

// Takes in the time. epoch = UTC seconds (0 = no time, it does nothing).
// Returns the shift to apply to the data already stored: the whole offset on
// the first synchronisation, the correction if it changes by more than the
// hysteresis, 0 in any other case. It can be negative.
int64_t trend_clock_update(TrendClock *c, int64_t monoMs, uint32_t epoch);
