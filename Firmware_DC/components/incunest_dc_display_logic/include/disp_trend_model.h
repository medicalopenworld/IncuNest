/*
 * Complete model of the 24 h trend of the display: ring + events + clock.
 * Pure logic; the display only provides the PSRAM block and the thread.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_model.h), stage D7.
 */
#pragma once
// Thread: the WHOLE model belongs to the UI task. The link task does not touch
// it: its alarm edges arrive through a queue and are applied here with the
// instant at which they happened.

#include "disp_trend_clock.h"
#include "disp_trend_events.h"
#include "disp_trend_store.h"
#include "disp_trend_types.h"

struct TrendModel {
  TrendStore store;
  TrendEvents events;
  TrendClock clock;
  // How many times the time has forced what is stored to be relabelled (the
  // first synchronisation counts). Persistence uses it to know that the clock
  // has been corrected since it rejected a file.
  uint32_t clockShifts;
};

// Binds the block (trend_store_bytes(capacity)) and leaves everything empty
// and without time.
void trend_model_init(TrendModel *m, int16_t *block, int capacity);

// Takes in the time and returns the slot of "now". If the time forces a
// relabelling (first synchronisation or correction larger than the
// hysteresis), it shifts the ring and the events by the same number of slots.
// epoch = 0 (no time) changes nothing. Call it at least once per UI pass: that
// way the transition to epoch happens as soon as there is time, whether or not
// there are samples.
int64_t trend_model_tick(TrendModel *m, int64_t monoMs, uint32_t epoch);

// tick() + record the sample in the slot of "now". false if that slot was
// already written (one sample per slot: the first of each 10 s rules).
bool trend_model_record(TrendModel *m, int64_t monoMs, uint32_t epoch,
                        const TrendSample *sample);

// Alarm edge that happened at `monoMs` (it does not tick: it uses the offset
// in force).
void trend_model_edge(TrendModel *m, int64_t monoMs, uint8_t id,
                      uint8_t priority, bool raised);

// Slot of the last sample, or 0 if there is none.
int64_t trend_model_newest_slot(const TrendModel *m);
