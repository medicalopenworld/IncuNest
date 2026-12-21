/*
 * Ring of alarm events (raise/clear edges) to draw the vertical marks of the
 * 24 h trend of the display. Pure logic.
 *
 * Ported from the current display firmware
 * (Firmware/Display_HMI/src/modules/trend/trend_events.h), stage D7; the prepend
 * of the restore, stage D7b.
 */
#pragma once

#include "disp_trend_types.h"

constexpr int TREND_MAX_EVENTS = 64;

struct TrendEvent {
  int64_t slot;      // slot of the edge (same base as TrendStore)
  uint8_t id;        // id of the alarm
  uint8_t priority;  // 0 low, 1 medium, 2 high (CTRL,ALM of the protocol)
  bool raised;       // true = raise (the condition appears), false = clear
};

struct TrendEvents {
  TrendEvent ev[TREND_MAX_EVENTS];
  int head;   // position of the oldest
  int count;  // events stored
};

void trend_events_init(TrendEvents *e);

// Adds at the end (the most recent). With the ring full it discards the
// oldest. It does not reorder: the caller adds in chronological order.
void trend_events_add(TrendEvents *e, int64_t slot, uint8_t id, uint8_t priority,
                      bool raised);

// i-th event in chronological order (0 = the oldest). false if i is out of
// range.
bool trend_events_get(const TrendEvents *e, int i, TrendEvent *out);

// Copies to `out` (up to `max`) the events with loSlot <= slot <= hiSlot, in
// chronological order. Returns how many it copied.
int trend_events_in_window(const TrendEvents *e, int64_t loSlot, int64_t hiSlot,
                           TrendEvent *out, int max);

// Relabels all the events: slot += delta.
void trend_events_shift(TrendEvents *e, int64_t delta);

// Puts `n` earlier (chronological) events before the ones already stored
// (restore of a file, stage D7b). Only the ones with slot >= minSlot and with
// slot strictly earlier than the first event already stored go in (the live
// ones win: the same edge is not duplicated). If not all of them fit, the
// oldest of `older` are dropped: the stored ones are never lost. Returns how
// many go in.
int trend_events_prepend(TrendEvents *e, const TrendEvent *older, int n,
                         int64_t minSlot);
