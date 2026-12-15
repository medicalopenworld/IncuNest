/*
 * Ring of 10 s slots with six int16 series (see disp_trend_types.h), the
 * store of the 24 h trend of the display. Pure logic.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_store.h), stage D7.
 */
#pragma once
// The storage is provided by the caller (a single block, in PSRAM in the
// firmware): this module allocates no memory. Planar layout: series s
// occupies data[s*capacity .. (s+1)*capacity).
//
// The slots are absolute (int64): the caller decides the time base
// (esp_timer or epoch, see disp_trend_clock.h). The ring only requires that
// they grow.

#include "disp_trend_types.h"

struct TrendStore {
  int16_t *data;     // TREND_SERIES * capacity values
  int capacity;      // slots per series
  int writeIdx;      // next position to write
  int count;         // valid slots (the "no data" ones included)
  int64_t lastSlot;  // slot of the last sample written (if count > 0)
  // Generation counter: it goes up with ANY change of the visible content
  // (new sample, shift, prepend, clear). The jobs that are spread over
  // several passes (serializer, restore) compare it to detect that the ring
  // changed underneath and start again instead of reading/writing on a ring
  // that is no longer the one they saw when they began.
  uint32_t gen;
};

// Bytes of the block that a ring of `capacity` slots needs.
size_t trend_store_bytes(int capacity);

// Binds the block and leaves it empty. `block` must have trend_store_bytes().
void trend_store_init(TrendStore *s, int16_t *block, int capacity);

// Empties without touching the block.
void trend_store_clear(TrendStore *s);

// Writes the sample at `slot`. Fills with "no data" the slots missing between
// the last one and this one, in the six series: the index is still the time
// and the trace does not join two measurements with a straight line that
// would imply a continuity that did not exist. A gap larger than the capacity
// leaves the whole ring at "no data" except the new sample.
// Returns false (modifying nothing) if slot <= lastSlot.
bool trend_store_record(TrendStore *s, int64_t slot, const TrendSample *sample);

// Reads the slot `slot`. false if it is outside [first, last].
bool trend_store_get(const TrendStore *s, int64_t slot, TrendSample *out);

// Value of one series at `slot`, or TREND_NO_DATA if the slot does not exist.
int16_t trend_store_value(const TrendStore *s, int series, int64_t slot);

// First readable slot (lastSlot - count + 1), or 0 if it is empty.
int64_t trend_store_first_slot(const TrendStore *s);

// Relabels everything stored: lastSlot += delta. The data keep their relative
// spacing (transition esp_timer -> epoch).
void trend_store_shift(TrendStore *s, int64_t delta);

// Not ported: TrendJobStatus, trend_store_prepend, TrendPrependJob and
// trend_prepend_begin/_step. They come with the persistence stage (D7b).
