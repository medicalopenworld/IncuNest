/*
 * Windows of the 24 h trend of the display and min/max decimation. Pure
 * logic.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_decimate.h), stage D7.
 */
#pragma once
// LVGL cannot draw 8640 useful points in ~670 px. Each window (4 h, 12 h,
// 24 h) is reduced to TREND_BUCKETS buckets and each bucket emits two points:
// its minimum and its maximum, in the order in which they happened (it keeps
// the shape of the trace and the peaks are not averaged). The chart always
// has TREND_CHART_POINTS points, so changing window does not reallocate the
// series.

#include "disp_trend_store.h"
#include "disp_trend_types.h"

constexpr int TREND_WINDOW_COUNT = 3;                // 4 h, 12 h, 24 h
constexpr int TREND_BASE_BUCKETS = 720;              // buckets of the exact window
constexpr int TREND_BUCKETS = TREND_BASE_BUCKETS + 1;  // +1: partial bucket on the right
constexpr int TREND_CHART_POINTS = TREND_BUCKETS * 2;

// Slots of the window idx (0: 1440 = 4 h, 1: 4320 = 12 h, 2: 8640 = 24 h).
// An idx out of range is treated as 0.
int trend_window_slots(int idx);

struct TrendWindow {
  int64_t startSlot;     // first slot of the first bucket (multiple of slotsPerBucket)
  int slotsPerBucket;    // 2 / 6 / 12
  int buckets;           // TREND_BUCKETS
  int64_t totalSlots;    // buckets * slotsPerBucket: width of the X axis in slots
};

// Window that ends at `nowSlot`. The bucket boundaries are aligned to
// ABSOLUTE multiples of slotsPerBucket (not to "now"): otherwise each new slot
// would move the boundaries and the min/max of each bucket would flicker on
// redraw. The price: a partial bucket on the right and up to slotsPerBucket-1
// slots of offset of the right edge. startSlot + totalSlots > nowSlot always
// holds.
TrendWindow trend_window_plan(int64_t nowSlot, int idx);

// Fills out[0 .. 2*buckets) with (min, max) per bucket, in time order within
// the bucket. A bucket without any data emits TREND_NO_DATA in both.
// A slot outside the ring counts as no data.
void trend_decimate(const TrendStore *s, int series, const TrendWindow *w,
                    int16_t *out);
