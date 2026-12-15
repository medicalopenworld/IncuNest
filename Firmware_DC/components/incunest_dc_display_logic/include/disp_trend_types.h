/*
 * Types and constants of the 24 h trend model of the display. Pure logic: no
 * LVGL, no hardware, no RTOS, so it also builds and is tested on a PC.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_types.h), stage D7.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

// One slot = 10 s of clock. The index of a ring IS the time.
constexpr int TREND_SLOT_SECONDS = 10;
constexpr int64_t TREND_SLOT_MS = (int64_t)TREND_SLOT_SECONDS * 1000;

// Capacity of the ring of the firmware: 24 h of 10 s slots per series.
constexpr int TREND_CAPACITY = 8640;

// Series of the model, all in tenths (36.7 C -> 367; 55 %RH -> 550). The
// chart of the current display already rounded to tenths, so int16 loses
// nothing visible and the file shares its representation with the ring.
enum TrendSeries : int {
  TREND_AIR = 0,
  TREND_SKIN = 1,
  TREND_HUM = 2,
  TREND_SP_AIR = 3,
  TREND_SP_SKIN = 4,
  TREND_SP_HUM = 5,
  TREND_SERIES = 6,
};

// "No data": measurement not available (PROTO_TEL_* sentinel), link down,
// slot without telemetry or setpoint that governs nothing. The raw sentinel of
// the board is never stored nor drawn as if it were a reading.
constexpr int16_t TREND_NO_DATA = INT16_MIN;

struct TrendSample {
  int16_t v[TREND_SERIES];
};

// Sample with the six series at "no data".
TrendSample trend_empty_sample(void);

// Value -> tenths, rounded to the nearest. TREND_NO_DATA if !ok or NaN.
// Saturates to [-32767, 32767] so that it never collides with TREND_NO_DATA.
int16_t trend_tenths(float value, bool ok);
